#pragma once

#include "layout.hpp"

#include <QList>
#include <QMap>
#include <QNetworkAccessManager>
#include <QUrl>
#include <memory>
#include <optional>

class QTemporaryDir;

namespace pasiu {

struct Media
{
    QSizeF sizeMm;
    QMarginsF marginsMm;
    QByteArray name;
    QByteArray type;
    QByteArray source;

    bool borderless() const { return marginsMm.isNull(); }
    QString label() const;
    bool operator==(const Media &) const = default;
};

struct MediaRange
{
    Media prototype;
    QSizeF minimum;
    QSizeF maximum;
};

struct Printer
{
    QUrl uri;
    QString name;
    QList<Media> media;
    QList<MediaRange> customMedia;
    QList<int> printQualities;
    int defaultQuality = 0;
    QList<int> rasterDpi;
    QMap<int, QByteArray> jobResolutions;
    QSize defaultResolution;
    QList<QByteArray> mediaMembers;
    int ippMajor = 2;
    bool acceptingJobs = true;
    bool pdf = false;
    bool sRgbRaster = false;
    bool sGrayRaster = false;
    bool noScaling = false;
    bool singleSided = false;
    bool rasterResolutionReported = false;
    bool mediaByKeyword = false;

    bool acceptsRasterDpi(int dpi) const;
    QList<int> outputResolutions() const;
    int preferredOutputDpi(int current) const;
};

std::optional<Media> customMediaFor(const Printer &printer, QSizeF size, bool borderless);

QString preparePrint(QIODevice &output, const Printer &printer, const Media &media,
                     const Layout &layout, const QImage &image, quint32 requestId, int quality = 0);

class IppClient final : public QObject
{
    Q_OBJECT
public:
    explicit IppClient(QObject *parent = nullptr);
    void findLocalQueues(quint16 port = 631);
    void connectPrinter(const QUrl &uri, int major = 2, int timeoutMs = 15000);
    void send(const Printer &printer, quint32 requestId, std::shared_ptr<QTemporaryDir> spool);

signals:
    void printerReady(const Printer &printer);
    void localQueueFound(const QString &name, const QUrl &uri, bool usb, bool isDefault);
    void localQueuesFinished(bool available);
    void jobAccepted(const QString &message);
    void failed(const QString &message);

private:
    QNetworkAccessManager network_;
};

} // namespace pasiu
