#pragma once

#include <QImage>
#include <QList>
#include <QNetworkAccessManager>
#include <QUrl>

namespace pasiu {

struct ScanProfile
{
    QList<int> dpi;
    QString format;
    QString colorMode;
    bool formatExtension = false;
};

struct Scanner
{
    QUrl uri;
    QSize bed;
    QSize minimum{1, 1};
    QList<ScanProfile> profiles;

    QStringList colorModes() const;
    QList<int> resolutions(const QString &colorMode) const;
    const ScanProfile *profileFor(const QString &colorMode, int resolution) const;
    bool supportsRegion(QSize region) const;
    QString validate(QSize region, int resolution, const QString &colorMode) const;
};

QUrl scannerAddress(const QString &text);
QSize scanRegionUnits(QSizeF millimeters);
QSizeF scanRegionMm(QSize units);

class ScannerClient final : public QObject
{
    Q_OBJECT
public:
    explicit ScannerClient(QObject *parent = nullptr);
    void connectScanner(const QUrl &uri);
    void scan(const Scanner &scanner, int dpi, QSize region, const QString &colorMode);

signals:
    void scannerReady(const Scanner &scanner);
    void imageReady(const QImage &image);
    void failed(const QString &message);

private:
    void fetchImage(const QUrl &job, int retries = 30);
    QNetworkAccessManager network_;
};

} // namespace pasiu
