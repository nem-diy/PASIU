#pragma once

#include <QImage>
#include <QList>
#include <QMarginsF>
#include <QRectF>

class QPainter;

namespace pasiu {

inline constexpr QSize DefaultCollageGrid{1, 2};

struct CollageGrid
{
    QSize cells{0, 0};
    QRectF firstCell;
    double gap = 0;

    int capacity() const { return cells.width() * cells.height(); }
    QRectF cell(int index) const;
    int slotAt(QPointF position) const;
};

struct Collage
{
    bool enabled = false;
    bool crop = false;
    bool repeatSingle = true;
    QSize grid = DefaultCollageGrid;
    QSizeF tileMm; // fixed tile size in millimeters
    double marginMm = 0;
    double gapMm = 0;
    QList<QImage> additionalPhotos;

    CollageGrid geometry(QSizeF paper, QMarginsF printerMargins) const;
    QSize automaticGrid(QSizeF paper, QMarginsF printerMargins, QSize firstPhoto) const;
    QSizeF printOrientation(QSizeF size, QSizeF paper, QMarginsF printerMargins, QSize firstPhoto) const;
    int pages(const CollageGrid &tiles) const;
    qsizetype photoAt(const CollageGrid &tiles, int page, int slot) const;
    void paint(QPainter &painter, const CollageGrid &tiles, const QImage &firstPhoto,
               int page, QRectF visibleMm) const;
};

} // namespace pasiu
