#pragma once

#include "collage.hpp"

#include <QImage>
#include <QMarginsF>
#include <QRectF>
#include <QString>
#include <optional>
#include <span>

class QIODevice;
class QPagedPaintDevice;

namespace pasiu {

inline constexpr int MaxSheets = 65'535;
inline constexpr double MinImageMm = 0.01;
inline constexpr double MaxImageMm = 5000.0;
inline constexpr int MinOutputDpi = 72;
inline constexpr int MaxOutputDpi = 2400;

struct PaperPreset
{
    const char *label;
    const char *keyword;
    QSizeF sizeMm;
};

std::span<const PaperPreset> paperPresets();
QString paperLabel(QSizeF size);

struct Layout
{
    QSizeF paperMm{210, 297};
    QMarginsF marginsMm{5, 5, 5, 5};
    QRectF imageMm{0, 0, 150, 100};
    int dpi = 300;
    double overlapPercent = 10.0;
    bool poster = false;
    bool grayscale = false;
    Collage collage;
    QPointF cropPosition{0.5, 0.5};
    double cropZoom = 1;

    QSizeF printScale{1, 1};

    QRectF photoSample(QSize pixels) const;

    QRectF printableOnSheet() const;
    QSize grid() const;
    std::optional<QPointF> centeredPhotoPosition() const;
    QRectF printableAt(int column, int row) const;
    QRectF sheetAt(int column, int row) const;
    QString validate(const QImage &image) const;
};

QString paintSheets(QPainter &painter, QPagedPaintDevice &device, const Layout &layout, const QImage &source,
                    std::optional<QPoint> sheet = std::nullopt);
QString writePdf(QIODevice &output, const Layout &layout, const QImage &source,
                 std::optional<QPoint> sheet = std::nullopt);
QString writePostScript(QIODevice &output, const Layout &layout, const QImage &source);
QString writeImageSheet(QIODevice &output, const Layout &layout, const QImage &source,
                        int column, int row, const QByteArray &format);
QString writePwgRaster(QIODevice &output, const Layout &layout, const QImage &source,
                       const QByteArray &mediaName, const QByteArray &mediaType, bool grayscale);

} // namespace pasiu
