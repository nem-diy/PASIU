#include "scanner.hpp"
#include "language.hpp"

#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <algorithm>
#include <optional>

namespace pasiu {
namespace {

QUrl childUrl(QUrl url, const QString &child)
{
    QString path = url.path();
    if (!path.endsWith(u'/')) {
        path += u'/';
    }
    url.setPath(path + child);
    return url;
}

QNetworkRequest requestFor(const QUrl &url, int timeout = 15'000)
{
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    request.setTransferTimeout(timeout);
    return request;
}

int status(const QNetworkReply &reply)
{
    return reply.attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
}

void limitReply(QNetworkReply *reply, qint64 maxBytes)
{
    QObject::connect(reply, &QNetworkReply::downloadProgress, reply, [reply, maxBytes](qint64 received, qint64 total) {
        if (received > maxBytes || total > maxBytes) {
            reply->abort();
        }
    });
}

void readResolution(QXmlStreamReader &xml, QList<int> &dpi)
{
    int x = 0;
    int y = 0;
    while (xml.readNextStartElement()) {
        if (xml.name() == QLatin1String("XResolution")) {
            x = xml.readElementText().toInt();
        } else if (xml.name() == QLatin1String("YResolution")) {
            y = xml.readElementText().toInt();
        } else {
            xml.skipCurrentElement();
        }
    }
    if (x == y && x > 0 && x <= 2400 && !dpi.contains(x)) {
        dpi.append(x);
    }
}

struct AxisRange
{
    int minimum = 0;
    int maximum = 0;
    int step = 1;

    bool contains(int value) const
    {
        return minimum > 0 && value >= minimum && value <= maximum && (value - minimum) % step == 0;
    }
};

AxisRange readAxisRange(QXmlStreamReader &xml)
{
    AxisRange result;
    while (xml.readNextStartElement()) {
        if (xml.name() == QLatin1String("Min")) {
            result.minimum = xml.readElementText().toInt();
        } else if (xml.name() == QLatin1String("Max")) {
            result.maximum = xml.readElementText().toInt();
        } else if (xml.name() == QLatin1String("Step")) {
            result.step = std::max(1, xml.readElementText().toInt());
        } else {
            xml.skipCurrentElement();
        }
    }
    return result;
}

void readRange(QXmlStreamReader &xml, QList<int> &dpi)
{
    AxisRange horizontal;
    AxisRange vertical;
    while (xml.readNextStartElement()) {
        if (xml.name() == QLatin1String("XResolutionRange")) {
            horizontal = readAxisRange(xml);
        } else if (xml.name() == QLatin1String("YResolutionRange")) {
            vertical = readAxisRange(xml);
        } else {
            xml.skipCurrentElement();
        }
    }
    const int maximum = std::min({horizontal.maximum, vertical.maximum, 2400});
    for (int value = std::max({horizontal.minimum, vertical.minimum, 1}); value <= maximum; ++value) {
        if (horizontal.contains(value) && vertical.contains(value) && !dpi.contains(value)) {
            dpi.append(value);
        }
    }
}

struct ProfileFields
{
    QList<int> dpi;
    QStringList formats;
    QStringList formatsExt;
    QStringList colors;
};

void readProfileValue(QXmlStreamReader &xml, ProfileFields &profile)
{
    if (xml.name() == QLatin1String("DiscreteResolution")) {
        readResolution(xml, profile.dpi);
    } else if (xml.name() == QLatin1String("ResolutionRange")) {
        readRange(xml, profile.dpi);
    } else if (xml.name() == QLatin1String("DocumentFormat")) {
        profile.formats.append(xml.readElementText().trimmed());
    } else if (xml.name() == QLatin1String("DocumentFormatExt")) {
        profile.formatsExt.append(xml.readElementText().trimmed());
    } else if (xml.name() == QLatin1String("ColorMode")) {
        profile.colors.append(xml.readElementText().trimmed());
    }
}

ProfileFields readProfile(QXmlStreamReader &xml)
{
    ProfileFields profile;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isEndElement() && xml.name() == QLatin1String("SettingProfile")) {
            break;
        }
        if (xml.isStartElement()) {
            readProfileValue(xml, profile);
        }
    }
    return profile;
}

std::optional<Scanner> readPlaten(QXmlStreamReader &xml, const QUrl &uri)
{
    Scanner scanner;
    scanner.uri = uri;
    ProfileFields shared;
    QList<ProfileFields> profiles;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isEndElement() && xml.name() == QLatin1String("PlatenInputCaps")) {
            break;
        }
        if (!xml.isStartElement()) {
            continue;
        }
        if (xml.name() == QLatin1String("MaxWidth")) {
            scanner.bed.setWidth(xml.readElementText().toInt());
        } else if (xml.name() == QLatin1String("MaxHeight")) {
            scanner.bed.setHeight(xml.readElementText().toInt());
        } else if (xml.name() == QLatin1String("MinWidth")) {
            scanner.minimum.setWidth(std::max(1, xml.readElementText().toInt()));
        } else if (xml.name() == QLatin1String("MinHeight")) {
            scanner.minimum.setHeight(std::max(1, xml.readElementText().toInt()));
        } else if (xml.name() == QLatin1String("SettingProfile")) {
            profiles.append(readProfile(xml));
        } else {
            readProfileValue(xml, shared);
        }
    }
    if (profiles.isEmpty()) {
        profiles.append(shared);
    }
    for (const auto &profile : profiles) {
        const bool inheritsFormat = profile.formats.isEmpty() && profile.formatsExt.isEmpty();
        const auto &formats = inheritsFormat ? shared.formats : profile.formats;
        const auto &formatsExt = inheritsFormat ? shared.formatsExt : profile.formatsExt;
        const auto &colors = profile.colors.isEmpty() ? shared.colors : profile.colors;
        const auto &resolutions = profile.dpi.isEmpty() ? shared.dpi : profile.dpi;
        if (resolutions.isEmpty()) {
            continue;
        }
        for (const auto &format : {QStringLiteral("image/png"), QStringLiteral("image/jpeg")}) {
            if (formats.contains(format) || formatsExt.contains(format)) {
                for (const auto &mode : colors) {
                    scanner.profiles.append({resolutions, format, mode, formatsExt.contains(format)});
                }
                break;
            }
        }
    }
    if (xml.hasError() || !scanner.supportsRegion(scanner.bed) || scanner.colorModes().isEmpty()) {
        return std::nullopt;
    }
    return scanner;
}

std::optional<Scanner> readCapabilities(const QByteArray &response, const QUrl &uri)
{
    QXmlStreamReader xml(response);
    if (!xml.readNextStartElement() || xml.name() != QLatin1String("ScannerCapabilities")) {
        return std::nullopt;
    }
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QLatin1String("PlatenInputCaps")) {
            return readPlaten(xml, uri);
        }
    }
    return std::nullopt;
}

QByteArray scanSettings(const ScanProfile &profile, int dpi, QSize region)
{
    QByteArray body;
    QXmlStreamWriter xml(&body);
    xml.writeStartDocument();
    xml.writeStartElement(QStringLiteral("scan:ScanSettings"));
    xml.writeNamespace(QStringLiteral("http://schemas.hp.com/imaging/escl/2011/05/03"), QStringLiteral("scan"));
    xml.writeNamespace(QStringLiteral("http://schemas.hp.com/imaging/escl/2011/05/03"), QStringLiteral("escl"));
    xml.writeNamespace(QStringLiteral("http://www.pwg.org/schemas/2010/12/sm"), QStringLiteral("pwg"));
    xml.writeTextElement(QStringLiteral("pwg:Version"), QStringLiteral("2.0"));
    xml.writeStartElement(QStringLiteral("pwg:ScanRegions"));
    xml.writeStartElement(QStringLiteral("pwg:ScanRegion"));
    xml.writeTextElement(QStringLiteral("pwg:ContentRegionUnits"), QStringLiteral("escl:ThreeHundredthsOfInches"));
    xml.writeTextElement(QStringLiteral("pwg:XOffset"), QStringLiteral("0"));
    xml.writeTextElement(QStringLiteral("pwg:YOffset"), QStringLiteral("0"));
    xml.writeTextElement(QStringLiteral("pwg:Width"), QString::number(region.width()));
    xml.writeTextElement(QStringLiteral("pwg:Height"), QString::number(region.height()));
    xml.writeEndElement();
    xml.writeEndElement();
    xml.writeTextElement(QStringLiteral("pwg:InputSource"), QStringLiteral("Platen"));
    xml.writeTextElement(QStringLiteral("scan:ColorMode"), profile.colorMode);
    xml.writeTextElement(QStringLiteral("pwg:DocumentFormat"), profile.format);
    if (profile.formatExtension) {
        xml.writeTextElement(QStringLiteral("scan:DocumentFormatExt"), profile.format);
    }
    xml.writeTextElement(QStringLiteral("scan:XResolution"), QString::number(dpi));
    xml.writeTextElement(QStringLiteral("scan:YResolution"), QString::number(dpi));
    xml.writeEndDocument();
    return body;
}

bool sameOrigin(const QUrl &first, const QUrl &second)
{
    const int defaultPort = first.scheme() == QStringLiteral("https") ? 443 : 80;
    return first.scheme() == second.scheme() && first.host() == second.host()
        && first.port(defaultPort) == second.port(defaultPort);
}

} // namespace

QSize scanRegionUnits(QSizeF millimeters)
{
    return {qRound(millimeters.width() * 300 / 25.4), qRound(millimeters.height() * 300 / 25.4)};
}

QSizeF scanRegionMm(QSize units)
{
    return {units.width() * 25.4 / 300, units.height() * 25.4 / 300};
}

bool Scanner::supportsRegion(QSize region) const
{
    return region.width() >= minimum.width() && region.width() <= bed.width()
        && region.height() >= minimum.height() && region.height() <= bed.height();
}

QStringList Scanner::colorModes() const
{
    QStringList modes;
    for (const auto &mode : {QStringLiteral("RGB24"), QStringLiteral("Grayscale8"), QStringLiteral("BlackAndWhite1")}) {
        if (std::ranges::any_of(profiles, [&mode](const auto &profile) { return profile.colorMode == mode; })) {
            modes.append(mode);
        }
    }
    return modes;
}

QList<int> Scanner::resolutions(const QString &colorMode) const
{
    QList<int> values;
    for (const auto &profile : profiles) {
        if (profile.colorMode == colorMode) {
            values.append(profile.dpi);
        }
    }
    std::ranges::sort(values);
    values.erase(std::unique(values.begin(), values.end()), values.end());
    return values;
}

const ScanProfile *Scanner::profileFor(const QString &colorMode, int resolution) const
{
    const ScanProfile *match = nullptr;
    for (const auto &profile : profiles) {
        if (profile.colorMode == colorMode && profile.dpi.contains(resolution)) {
            if (profile.format == QStringLiteral("image/png")) {
                return &profile;
            }
            match = &profile;
        }
    }
    return match;
}

QString Scanner::validate(QSize region, int resolution, const QString &colorMode) const
{
    if (!supportsRegion(region)) {
        return text("This scan area is outside the scanner's supported dimensions.");
    }
    if (!profileFor(colorMode, resolution)) {
        return text("The scanner does not support that DPI in this color mode.");
    }
    if (double(region.width()) * region.height() * resolution * resolution / 90'000 > 60'000'000) {
        return text("This scan exceeds 60 million pixels. Choose a smaller area or lower DPI.");
    }
    return {};
}

QUrl scannerAddress(const QString &text)
{
    const QString address = text.trimmed();
    QUrl uri(address.contains(QStringLiteral("://")) ? address : QStringLiteral("http://") + address,
             QUrl::StrictMode);
    if (!uri.isValid() || uri.host().isEmpty() || !uri.userInfo().isEmpty() || uri.hasFragment() || uri.hasQuery()
        || (uri.scheme() != QStringLiteral("http") && uri.scheme() != QStringLiteral("https"))) {
        return {};
    }
    if (uri.path().isEmpty() || uri.path() == QStringLiteral("/")) {
        uri.setPath(QStringLiteral("/eSCL"));
    }
    return uri;
}

ScannerClient::ScannerClient(QObject *parent) : QObject(parent)
{
    network_.setProxy(QNetworkProxy::NoProxy);
}

void ScannerClient::connectScanner(const QUrl &uri)
{
    auto *reply = network_.get(requestFor(childUrl(uri, QStringLiteral("ScannerCapabilities"))));
    limitReply(reply, 2 * 1024 * 1024);
    connect(reply, &QNetworkReply::finished, this, [this, reply, uri] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit failed(reply->errorString());
            return;
        }
        const auto scanner = readCapabilities(reply->readAll(), uri);
        if (scanner) {
            emit scannerReady(*scanner);
        } else {
            emit failed(text("The scanner did not report a compatible eSCL flatbed profile with JPEG or PNG."));
        }
    });
}

void ScannerClient::scan(const Scanner &scanner, int dpi, QSize region, const QString &colorMode)
{
    if (const auto error = scanner.validate(region, dpi, colorMode); !error.isEmpty()) {
        emit failed(error);
        return;
    }
    auto request = requestFor(childUrl(scanner.uri, QStringLiteral("ScanJobs")));
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("text/xml; charset=utf-8"));
    auto *reply = network_.post(request, scanSettings(*scanner.profileFor(colorMode, dpi), dpi, region));
    limitReply(reply, 2 * 1024 * 1024);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const QUrl location = QUrl::fromEncoded(reply->rawHeader("Location"), QUrl::StrictMode);
        const QUrl job = reply->url().resolved(location).adjusted(QUrl::NormalizePathSegments);
        const QString prefix = reply->url().path() + u'/';
        if (status(*reply) != 201 || location.isEmpty() || !location.isValid() || !sameOrigin(reply->url(), job)
            || !job.userInfo().isEmpty() || job.hasFragment()
            || !job.path().startsWith(prefix) || job.path().size() <= prefix.size()) {
            emit failed(text("The scanner did not return an eSCL job address (HTTP %1).").arg(status(*reply)));
            return;
        }
        fetchImage(job);
    });
}

void ScannerClient::fetchImage(const QUrl &job, int retries)
{
    auto *reply = network_.get(requestFor(childUrl(job, QStringLiteral("NextDocument")), 90'000));
    limitReply(reply, 100 * 1024 * 1024);
    connect(reply, &QNetworkReply::finished, this, [this, reply, job, retries] {
        reply->deleteLater();
        if (status(*reply) == 503 && retries > 0) {
            QTimer::singleShot(1000, this, [this, job, retries] { fetchImage(job, retries - 1); });
            return;
        }
        auto *cleanup = network_.deleteResource(requestFor(job));
        connect(cleanup, &QNetworkReply::finished, cleanup, &QObject::deleteLater);
        if (reply->error() != QNetworkReply::NoError) {
            emit failed(reply->errorString());
            return;
        }
        const QImage image = QImage::fromData(reply->readAll());
        if (image.isNull()) {
            emit failed(text("The scanner returned an unrecognized image format."));
        } else {
            emit imageReady(image);
        }
    });
}

} // namespace pasiu
