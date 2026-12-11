#include "ipp.hpp"
#include "language.hpp"

#include <QFile>
#include <QDir>
#include <QLocale>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QtEndian>
#include <algorithm>
#include <optional>
#include <vector>

namespace pasiu {
namespace {

constexpr quint8 OperationAttributes = 0x01;
constexpr quint8 JobAttributes = 0x02;
constexpr quint8 EndAttributes = 0x03;
constexpr quint8 Integer = 0x21;
constexpr quint8 Boolean = 0x22;
constexpr quint8 Enum = 0x23;
constexpr quint8 Resolution = 0x32;
constexpr quint8 IntegerRange = 0x33;
constexpr quint8 BeginCollection = 0x34;
constexpr quint8 EndCollection = 0x37;
constexpr quint8 Name = 0x42;
constexpr quint8 Keyword = 0x44;
constexpr quint8 Uri = 0x45;
constexpr quint8 Charset = 0x47;
constexpr quint8 NaturalLanguage = 0x48;
constexpr quint8 MimeType = 0x49;
constexpr quint8 MemberName = 0x4a;

void addU16(QByteArray &data, quint16 value)
{
    char bytes[2];
    qToBigEndian(value, bytes);
    data.append(bytes, sizeof bytes);
}

QByteArray intValue(int value)
{
    QByteArray bytes(4, Qt::Uninitialized);
    qToBigEndian(qint32(value), bytes.data());
    return bytes;
}

void attribute(QByteArray &data, quint8 tag, QByteArrayView name, QByteArrayView value = {})
{
    data.append(char(tag));
    addU16(data, name.size());
    data.append(name);
    addU16(data, value.size());
    data.append(value);
}

void member(QByteArray &data, quint8 tag, QByteArrayView name, QByteArrayView value = {})
{
    attribute(data, MemberName, {}, name);
    attribute(data, tag, {}, value);
}

QByteArray requestHeader(const QUrl &uri, quint16 operation, int major, quint32 requestId)
{
    QByteArray data(8, Qt::Uninitialized);
    data[0] = char(major);
    data[1] = char(major == 2 ? 0 : 1);
    qToBigEndian(operation, data.data() + 2);
    qToBigEndian(requestId, data.data() + 4);
    data.append(char(OperationAttributes));
    attribute(data, Charset, "attributes-charset", "utf-8");
    attribute(data, NaturalLanguage, "attributes-natural-language",
              QLocale().language() == QLocale::Polish ? "pl" : "en");
    if (!uri.isEmpty()) {
        attribute(data, Uri, "printer-uri", uri.toEncoded());
    }
    return data;
}

struct Field
{
    quint8 tag;
    QByteArray name;
    QByteArray value;
    std::vector<Field> members;
    int group = 0;
};

struct IppReply
{
    quint16 status;
    std::vector<Field> fields;
};

class IppDecoder
{
public:
    explicit IppDecoder(QByteArrayView data) : data_(data) {}

    std::optional<IppReply> decode(quint32 requestId)
    {
        const auto header = take(8);
        if (header.isEmpty() || qFromBigEndian<quint32>(header.data() + 4) != requestId) {
            return std::nullopt;
        }
        IppReply reply{qFromBigEndian<quint16>(header.data() + 2), {}};
        QByteArray previousName;
        int group = 0;
        while (position_ < data_.size()) {
            const auto tag = quint8(data_[position_++]);
            if (tag == EndAttributes) {
                return reply;
            }
            if (tag < 0x10) {
                previousName.clear();
                ++group;
                continue;
            }
            auto field = readField(tag, 0);
            if (!field) {
                return std::nullopt;
            }
            if (field->name.isEmpty()) {
                if (previousName.isEmpty()) {
                    return std::nullopt;
                }
                field->name = previousName;
            }
            previousName = field->name;
            field->group = group;
            reply.fields.push_back(std::move(*field));
        }
        return std::nullopt;
    }

private:
    QByteArrayView take(qsizetype size)
    {
        if (size > data_.size() - position_) {
            truncated_ = true;
            return {};
        }
        const auto value = data_.sliced(position_, size);
        position_ += size;
        return value;
    }

    QByteArray readString()
    {
        const auto length = take(2);
        return length.isEmpty() ? QByteArray() : take(qFromBigEndian<quint16>(length.data())).toByteArray();
    }

    std::optional<Field> readField(quint8 tag, int depth)
    {
        Field field{tag, readString(), readString(), {}};
        if (truncated_ || depth >= 8) {
            return std::nullopt;
        }
        if (tag != BeginCollection) {
            return field;
        }

        QByteArray memberName;
        while (position_ < data_.size()) {
            const auto childTag = quint8(data_[position_++]);
            if (childTag < 0x10) {
                return std::nullopt;
            }
            auto child = readField(childTag, depth + 1);
            if (!child || !child->name.isEmpty()) {
                return std::nullopt;
            }
            if (childTag == EndCollection) {
                return field;
            }
            if (childTag == MemberName) {
                memberName = child->value;
            } else if (!memberName.isEmpty()) {
                child->name = memberName;
                field.members.push_back(std::move(*child));
            } else {
                return std::nullopt;
            }
        }
        return std::nullopt;
    }

    QByteArrayView data_;
    qsizetype position_ = 0;
    bool truncated_ = false;
};

const Field *first(const std::vector<Field> &fields, QByteArrayView name)
{
    const auto found = std::ranges::find_if(fields, [name](const Field &field) {
        return field.name == name;
    });
    return found == fields.end() ? nullptr : &*found;
}

QByteArray string(const std::vector<Field> &fields, QByteArrayView name)
{
    const Field *field = first(fields, name);
    return field ? field->value : QByteArray();
}

std::optional<int> number(const std::vector<Field> &fields, QByteArrayView name)
{
    const Field *field = first(fields, name);
    if (!field || field->tag != Integer || field->value.size() != 4) {
        return std::nullopt;
    }
    return qFromBigEndian<qint32>(field->value.constData());
}

QList<QByteArray> strings(const std::vector<Field> &fields, QByteArrayView name)
{
    QList<QByteArray> result;
    for (const auto &field : fields) {
        if (field.name == name && !field.value.isEmpty()) {
            result.append(field.value);
        }
    }
    return result;
}

std::optional<std::pair<int, int>> numberRange(const std::vector<Field> &fields, QByteArrayView name)
{
    const Field *field = first(fields, name);
    if (field && field->tag == IntegerRange && field->value.size() == 8) {
        const int minimum = qFromBigEndian<qint32>(field->value.constData());
        const int maximum = qFromBigEndian<qint32>(field->value.constData() + 4);
        if (minimum <= maximum) {
            return std::pair{minimum, maximum};
        }
    }
    if (const auto exact = number(fields, name)) {
        return std::pair{*exact, *exact};
    }
    return std::nullopt;
}

std::optional<MediaRange> readMedia(const Field &field)
{
    const auto &values = field.members;
    const Field *size = first(values, "media-size");
    if (!size) {
        return std::nullopt;
    }
    const auto width = numberRange(size->members, "x-dimension");
    const auto height = numberRange(size->members, "y-dimension");
    const auto left = number(values, "media-left-margin");
    const auto top = number(values, "media-top-margin");
    const auto right = number(values, "media-right-margin");
    const auto bottom = number(values, "media-bottom-margin");
    if (!width || !height || !left || !top || !right || !bottom
        || width->first < 100 || height->first < 100
        || width->second > 500'000 || height->second > 500'000
        || std::min({*left, *top, *right, *bottom}) < 0
        || qint64(*left) + *right + 100 > width->second
        || qint64(*top) + *bottom + 100 > height->second) {
        return std::nullopt;
    }
    const QSizeF minimum(width->first / 100.0, height->first / 100.0);
    const QSizeF maximum(width->second / 100.0, height->second / 100.0);
    return MediaRange{
        {maximum, {*left / 100.0, *top / 100.0, *right / 100.0, *bottom / 100.0},
         string(values, "media-size-name"), string(values, "media-type"), string(values, "media-source")},
        minimum, maximum
    };
}

QSize resolutionDpi(const Field &field)
{
    if (field.tag != Resolution || field.value.size() != 9) {
        return {};
    }
    const auto x = qFromBigEndian<qint32>(field.value.constData());
    const auto y = qFromBigEndian<qint32>(field.value.constData() + 4);
    const auto unit = quint8(field.value[8]);
    if (x <= 0 || y <= 0 || x > 1'000'000 || y > 1'000'000 || (unit != 3 && unit != 4)) {
        return {};
    }
    return unit == 3 ? QSize(x, y) : QSize(qRound(x * 2.54), qRound(y * 2.54));
}

double supportedMargin(const std::vector<Field> &fields, QByteArrayView name)
{
    // without per-paper data use the largest reported margin on this edge
    int largest = -1;
    for (const Field &field : fields) {
        if (field.name == name && field.tag == Integer && field.value.size() == 4) {
            largest = std::max(largest, int(qFromBigEndian<qint32>(field.value.constData())));
        }
    }
    return largest >= 0 ? largest / 100.0 : 5.0;
}

Printer readPrinter(const IppReply &reply, const QUrl &uri, int major)
{
    const auto &fields = reply.fields;
    Printer printer;
    printer.uri = uri;
    printer.ippMajor = major;
    const auto *accepting = first(fields, "printer-is-accepting-jobs");
    if (accepting && accepting->tag == Boolean && accepting->value.size() == 1) {
        printer.acceptingJobs = accepting->value.front() != 0;
    }
    printer.name = QString::fromUtf8(string(fields, "printer-name"));
    if (printer.name.isEmpty()) {
        printer.name = uri.host();
    }
    const auto formats = strings(fields, "document-format-supported");
    const auto rasterTypes = strings(fields, "pwg-raster-document-type-supported");
    printer.pdf = formats.contains("application/pdf");
    if (formats.contains("image/pwg-raster")) {
        printer.sRgbRaster = rasterTypes.contains("srgb_8");
        printer.sGrayRaster = rasterTypes.contains("sgray_8");
    }
    printer.noScaling = strings(fields, "print-scaling-supported").contains("none");
    printer.singleSided = strings(fields, "sides-supported").contains("one-sided");
    printer.mediaMembers = strings(fields, "media-col-supported");
    for (const auto &field : fields) {
        if (field.tag == Enum && field.value.size() == 4
            && (field.name == "print-quality-supported" || field.name == "print-quality-default")) {
            const int quality = qFromBigEndian<qint32>(field.value.constData());
            if (quality >= 3 && quality <= 5) {
                if (field.name == "print-quality-default") printer.defaultQuality = quality;
                else if (!printer.printQualities.contains(quality)) printer.printQualities.append(quality);
            }
        }
        if (field.name == "media-col-database" || field.name == "media-col-default") {
            if (const auto media = readMedia(field)) {
                if (media->minimum != media->maximum) {
                    printer.customMedia.append(*media);
                } else if (!printer.media.contains(media->prototype)) {
                    if (field.name == "media-col-default") {
                        printer.media.prepend(media->prototype);
                    } else {
                        printer.media.append(media->prototype);
                    }
                }
            }
        }
        if (field.name != "pwg-raster-document-resolution-supported"
            && field.name != "printer-resolution-supported" && field.name != "printer-resolution-default") {
            continue;
        }
        const QSize resolution = resolutionDpi(field);
        if (resolution.isEmpty()) {
            continue;
        }
        if (field.name == "printer-resolution-default") {
            printer.defaultResolution = resolution;
        }
        const int dpi = resolution.width();
        const bool usable = dpi == resolution.height() && dpi >= MinOutputDpi && dpi <= MaxOutputDpi;
        if (field.name == "pwg-raster-document-resolution-supported") {
            printer.rasterResolutionReported = true;
            if (usable && !printer.rasterDpi.contains(dpi)) {
                printer.rasterDpi.append(dpi);
            }
        } else if (usable) {
            printer.jobResolutions.insert(dpi, field.value);
        }
    }
    if (printer.media.isEmpty() && printer.customMedia.isEmpty()) {
        const auto supportedMedia = strings(fields, "media-supported");
        const auto defaultMedia = string(fields, "media-default");
        const QMarginsF margins(supportedMargin(fields, "media-left-margin-supported"),
                                supportedMargin(fields, "media-top-margin-supported"),
                                supportedMargin(fields, "media-right-margin-supported"),
                                supportedMargin(fields, "media-bottom-margin-supported"));
        for (const auto &preset : paperPresets()) {
            if (!supportedMedia.contains(preset.keyword)) {
                continue;
            }
            const Media medium{preset.sizeMm, margins, preset.keyword, {}, {}};
            if (medium.name == defaultMedia) {
                printer.media.prepend(medium);
            } else {
                printer.media.append(medium);
            }
        }
        printer.mediaByKeyword = !printer.media.isEmpty();
    }
    std::ranges::sort(printer.printQualities);
    std::ranges::sort(printer.rasterDpi);
    return printer;
}

QNetworkRequest networkRequest(const QUrl &uri, int timeoutMs)
{
    QUrl url = uri;
    url.setScheme(uri.scheme() == QStringLiteral("ipps") ? QStringLiteral("https") : QStringLiteral("http"));
    url.setPort(uri.port(631));
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/ipp"));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    request.setTransferTimeout(timeoutMs);
    return request;
}

QString ippError(const IppReply &reply)
{
    const QString message = QString::fromUtf8(string(reply.fields, "status-message"));
    return message.isEmpty() ? text("The printer returned IPP status 0x%1.").arg(reply.status, 4, 16, QLatin1Char('0'))
                             : text("The printer reported %1").arg(message);
}

QByteArray printHeader(const Printer &printer, const Media &media,
                       QByteArrayView format, int dpi, quint32 requestId, int quality)
{
    auto data = requestHeader(printer.uri, 0x0002, printer.ippMajor, requestId);
    attribute(data, Name, "requesting-user-name", "PASIU");
    attribute(data, Name, "job-name", "PASIU");
    attribute(data, Boolean, "ipp-attribute-fidelity", QByteArray(1, 1));
    attribute(data, MimeType, "document-format", format);
    data.append(char(JobAttributes));
    if (printer.printQualities.contains(quality)) {
        attribute(data, Enum, "print-quality", intValue(quality));
    }
    if (printer.noScaling) {
        attribute(data, Keyword, "print-scaling", "none");
    }
    if (printer.singleSided) {
        attribute(data, Keyword, "sides", "one-sided");
    }
    const QByteArray resolution = printer.jobResolutions.value(dpi);
    if (!resolution.isEmpty()) {
        attribute(data, Resolution, "printer-resolution", resolution);
    }
    if (printer.mediaByKeyword) {
        attribute(data, Keyword, "media", media.name);
        data.append(char(EndAttributes));
        return data;
    }
    attribute(data, BeginCollection, "media-col");
    member(data, BeginCollection, "media-size");
    member(data, Integer, "x-dimension", intValue(qRound(media.sizeMm.width() * 100)));
    member(data, Integer, "y-dimension", intValue(qRound(media.sizeMm.height() * 100)));
    attribute(data, EndCollection, {});
    const auto addMargin = [&data, &printer](const QByteArray &name, double mm) {
        if (printer.mediaMembers.isEmpty() || printer.mediaMembers.contains(name)) {
            member(data, Integer, name, intValue(qRound(mm * 100)));
        }
    };
    addMargin("media-left-margin", media.marginsMm.left());
    addMargin("media-top-margin", media.marginsMm.top());
    addMargin("media-right-margin", media.marginsMm.right());
    addMargin("media-bottom-margin", media.marginsMm.bottom());
    if (!media.type.isEmpty() && printer.mediaMembers.contains("media-type")) {
        member(data, Keyword, "media-type", media.type);
    }
    if (!media.source.isEmpty() && printer.mediaMembers.contains("media-source")) {
        member(data, Keyword, "media-source", media.source);
    }
    attribute(data, EndCollection, {});
    data.append(char(EndAttributes));
    return data;
}

} // namespace

bool Printer::acceptsRasterDpi(int dpi) const
{
    return (sRgbRaster || sGrayRaster) && ((!rasterResolutionReported && rasterDpi.isEmpty())
                                          || rasterDpi.contains(dpi));
}

QList<int> Printer::outputResolutions() const
{
    if ((!pdf && (rasterResolutionReported || !rasterDpi.isEmpty())) || jobResolutions.isEmpty()) {
        return rasterDpi;
    }
    return jobResolutions.keys();
}

int Printer::preferredOutputDpi(int current) const
{
    const auto choices = outputResolutions();
    if (defaultResolution.isEmpty() && (choices.isEmpty() || choices.contains(current))) {
        return current;
    }
    const int preferred = defaultResolution.isEmpty() ? 300
        : std::clamp(std::min(defaultResolution.width(), defaultResolution.height()), MinOutputDpi, MaxOutputDpi);
    if (choices.isEmpty()) {
        return preferred;
    }
    return *std::ranges::min_element(choices, [preferred](int first, int second) {
        return std::abs(first - preferred) < std::abs(second - preferred);
    });
}

QString Media::label() const
{
    return paperLabel(sizeMm) + (borderless() ? text(" · borderless") : QString())
        + (type.isEmpty() ? QString() : QStringLiteral(" · ") + QString::fromUtf8(type))
        + (source.isEmpty() ? QString() : QStringLiteral(" · ") + QString::fromUtf8(source));
}

std::optional<Media> customMediaFor(const Printer &printer, QSizeF size, bool borderless)
{
    const auto exact = std::ranges::find_if(printer.media, [size, borderless](const Media &medium) {
        return medium.sizeMm == size && medium.borderless() == borderless;
    });
    if (exact != printer.media.end()) {
        return *exact;
    }
    for (const MediaRange &range : printer.customMedia) {
        if (range.prototype.borderless() == borderless
            && size.width() >= range.minimum.width() && size.width() <= range.maximum.width()
            && size.height() >= range.minimum.height() && size.height() <= range.maximum.height()
            && size.width() >= range.prototype.marginsMm.left() + range.prototype.marginsMm.right() + 1
            && size.height() >= range.prototype.marginsMm.top() + range.prototype.marginsMm.bottom() + 1) {
            Media medium = range.prototype;
            medium.sizeMm = size;
            // a range of paper sizes has no single media name
            medium.name.clear();
            return medium;
        }
    }
    return std::nullopt;
}

QString preparePrint(QIODevice &output, const Printer &printer, const Media &media,
                     const Layout &layout, const QImage &image, quint32 requestId, int quality)
{
    const bool raster = printer.acceptsRasterDpi(layout.dpi);
    if (!raster && !printer.pdf) {
        if (printer.rasterDpi.isEmpty()) {
            return text("The printer cannot print this output format.");
        }
        return text("The printer cannot accept PDF or raster at this resolution. Supported raster DPI is %1.")
            .arg([&printer] {
                QStringList values;
                for (const int dpi : printer.rasterDpi) {
                    values.append(QString::number(dpi));
                }
                return values.join(QStringLiteral(", "));
            }());
    }
    const QByteArray header = printHeader(printer, media, raster ? "image/pwg-raster" : "application/pdf",
                                          layout.dpi, requestId, quality);
    if (output.write(header) != header.size()) {
        return output.errorString();
    }
    if (raster) {
        const bool grayscale = !printer.sRgbRaster || (layout.grayscale && printer.sGrayRaster);
        return writePwgRaster(output, layout, image, media.name, media.type, grayscale);
    }

    // write the pdf separately so its offsets count from the start of the pdf
    QTemporaryFile pdf;
    if (!pdf.open()) {
        return pdf.errorString();
    }
    const QString error = writePdf(pdf, layout, image);
    if (!error.isEmpty() || !pdf.flush() || !pdf.seek(0)) {
        return error.isEmpty() ? pdf.errorString() : error;
    }
    char buffer[64 * 1024];
    while (!pdf.atEnd()) {
        const qint64 size = pdf.read(buffer, sizeof buffer);
        if (size <= 0 || output.write(buffer, size) != size) {
            return text("Could not prepare the PDF for printing.");
        }
    }
    return {};
}

IppClient::IppClient(QObject *parent) : QObject(parent)
{
    network_.setProxy(QNetworkProxy::NoProxy);
}

static QString preferredCupsQueue()
{
    QString name = qEnvironmentVariable("LPDEST");
    if (name.isEmpty()) {
        name = qEnvironmentVariable("PRINTER");
        if (name == QStringLiteral("lp")) name.clear();
    }
    if (!name.isEmpty()) return name.section(u'/', 0, 0);
    for (const QString &path : {QDir::home().filePath(QStringLiteral(".cups/lpoptions")),
                                QStringLiteral("/etc/cups/lpoptions")}) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) continue;
        while (!file.atEnd()) {
            const auto line = file.readLine().simplified();
            if (line.startsWith("Default ")) {
                return QString::fromUtf8(line.split(' ').value(1)).section(u'/', 0, 0);
            }
        }
    }
    return {};
}

void IppClient::findLocalQueues(quint16 port)
{
    QUrl server(QStringLiteral("ipp://localhost/"));
    server.setPort(port);
    const quint32 requestId = QRandomGenerator::global()->bounded(1u, 0x7fffffffu);
    auto data = requestHeader({}, 0x4002, 1, requestId); // ask cups for its list of printers
    attribute(data, Keyword, "requested-attributes", "printer-uri-supported");
    attribute(data, Keyword, {}, "printer-name");
    attribute(data, Keyword, {}, "device-uri");
    attribute(data, Keyword, {}, "printer-type");
    data.append(char(EndAttributes));
    auto *reply = network_.post(networkRequest(server, 2400), data);
    connect(reply, &QNetworkReply::finished, this, [this, reply, server, requestId] {
        reply->deleteLater();
        const auto parsed = IppDecoder(reply->readAll()).decode(requestId);
        if (reply->error() != QNetworkReply::NoError || !parsed || parsed->status >= 0x0100) {
            emit localQueuesFinished(false);
            return;
        }
        struct Queue
        {
            QString path;
            QString name;
            bool usb = false;
            bool isDefault = false;
        };
        QMap<int, Queue> queues;
        for (const auto &field : parsed->fields) {
            if (field.name == "printer-uri-supported" && field.tag == Uri) {
                const auto path = QUrl::fromEncoded(field.value).path();
                if ((path.startsWith(QStringLiteral("/printers/")) || path.startsWith(QStringLiteral("/classes/")))
                    && path.count(u'/') == 2 && !path.endsWith(u'/')) {
                    queues[field.group].path = path;
                }
            } else if (field.name == "printer-type" && field.tag == Integer && field.value.size() == 4) {
                constexpr quint32 cupsDefaultPrinter = 0x20000;
                queues[field.group].isDefault = qFromBigEndian<quint32>(field.value.constData()) & cupsDefaultPrinter;
            } else if (field.name == "printer-name") {
                queues[field.group].name = QString::fromUtf8(field.value);
            } else if (field.name == "device-uri" && field.tag == Uri) {
                queues[field.group].usb = field.value.startsWith("usb:");
            }
        }
        const QString preferred = preferredCupsQueue();
        const auto matchesPreference = [&preferred](const Queue &queue) {
            return !queue.path.isEmpty() && !preferred.isEmpty()
                && queue.path.section(u'/', 2).compare(preferred, Qt::CaseInsensitive) == 0;
        };
        const bool hasPreference = std::any_of(queues.cbegin(), queues.cend(), matchesPreference);
        for (const Queue &item : std::as_const(queues)) {
            if (item.path.isEmpty()) {
                continue;
            }
            QUrl queue = server;
            queue.setPath(item.path, QUrl::DecodedMode);
            emit localQueueFound(item.name.isEmpty() ? item.path.section(u'/', 2) : item.name,
                                 queue, item.usb, hasPreference ? matchesPreference(item) : item.isDefault);
        }
        emit localQueuesFinished(true);
    });
}

void IppClient::connectPrinter(const QUrl &uri, int major, int timeoutMs)
{
    const quint32 requestId = QRandomGenerator::global()->bounded(1u, 0x7fffffffu);
    auto data = requestHeader(uri, 0x000b, major, requestId);
    QByteArrayView name = "requested-attributes";
    for (const auto *value : {"printer-name", "printer-is-accepting-jobs", "media-col-database", "media-col-default", "media-col-supported",
                              "media-supported", "media-default", "document-format-supported",
                              "media-left-margin-supported", "media-top-margin-supported", "media-right-margin-supported", "media-bottom-margin-supported",
                              "print-scaling-supported", "print-quality-supported", "print-quality-default", "sides-supported", "printer-resolution-default",
                              "printer-resolution-supported", "pwg-raster-document-type-supported",
                              "pwg-raster-document-resolution-supported"}) {
        attribute(data, Keyword, name, value);
        name = {};
    }
    data.append(char(EndAttributes));
    auto *reply = network_.post(networkRequest(uri, timeoutMs), data);
    connect(reply, &QNetworkReply::finished, this, [this, reply, uri, major, requestId, timeoutMs] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit failed(reply->errorString());
            return;
        }
        const auto bytes = reply->readAll();
        const auto parsed = IppDecoder(bytes).decode(requestId);
        if (!parsed) {
            emit failed(text("The device did not return a valid IPP response."));
        } else if (parsed->status == 0x0503 && major == 2) {
            connectPrinter(uri, 1, timeoutMs);
        } else if (parsed->status >= 0x0100) {
            emit failed(ippError(*parsed));
        } else {
            emit printerReady(readPrinter(*parsed, uri, major));
        }
    });
}

void IppClient::send(const Printer &printer, quint32 requestId, std::shared_ptr<QTemporaryDir> spool)
{
    auto *file = new QFile(spool->filePath(QStringLiteral("print.ipp")));
    if (!file->open(QIODevice::ReadOnly)) {
        const auto error = file->errorString();
        delete file;
        emit failed(error);
        return;
    }
    auto request = networkRequest(printer.uri, 120'000);
    request.setHeader(QNetworkRequest::ContentLengthHeader, file->size());
    auto *reply = network_.post(request, file);
    file->setParent(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, requestId, spool] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit failed(text("No confirmation from the printer. Check its queue before retrying. %1")
                            .arg(reply->errorString()));
            return;
        }
        const auto bytes = reply->readAll();
        const auto parsed = IppDecoder(bytes).decode(requestId);
        if (!parsed) {
            emit failed(text("Invalid IPP confirmation. Check the printer queue."));
        } else if (parsed->status >= 0x0100) {
            emit failed(ippError(*parsed));
        } else {
            const auto jobId = number(parsed->fields, "job-id");
            if (parsed->status != 0) {
                emit jobAccepted(text("The printer accepted the job and reported changes to its settings."));
            } else if (jobId) {
                emit jobAccepted(text("The printer accepted job %1.").arg(*jobId));
            } else {
                emit jobAccepted(text("The printer accepted the job."));
            }
        }
    });
}

} // namespace pasiu
