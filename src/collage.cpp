#include "collage.hpp"
#include "layout.hpp"

#include <QPainter>
#include <algorithm>
#include <cmath>
#include <limits>

namespace pasiu {
namespace {

QRectF availableArea(QSizeF paper, QMarginsF printer, double margin)
{
    if (!std::isfinite(margin) || margin < 0) {
        return {};
    }
    const QMarginsF margins(std::max(margin, printer.left()), std::max(margin, printer.top()),
                            std::max(margin, printer.right()), std::max(margin, printer.bottom()));
    return QRectF(QPointF(), paper).marginsRemoved(margins);
}

QSizeF gridCellSize(QSizeF area, QSize grid, double gap)
{
    return {(area.width() - (grid.width() - 1) * gap) / grid.width(),
            (area.height() - (grid.height() - 1) * gap) / grid.height()};
}

} // namespace

QRectF CollageGrid::cell(int index) const
{
    return firstCell.translated((index % cells.width()) * (firstCell.width() + gap),
                                (index / cells.width()) * (firstCell.height() + gap));
}

int CollageGrid::slotAt(QPointF position) const
{
    if (!capacity() || !firstCell.united(cell(capacity() - 1)).contains(position)) {
        return -1;
    }
    const QPointF offset = position - firstCell.topLeft();
    const int column = std::min(int(offset.x() / (firstCell.width() + gap)), cells.width() - 1);
    const int row = std::min(int(offset.y() / (firstCell.height() + gap)), cells.height() - 1);
    const int slot = row * cells.width() + column;
    return cell(slot).contains(position) ? slot : -1;
}

CollageGrid Collage::geometry(QSizeF paper, QMarginsF printerMargins) const
{
    if (!std::isfinite(gapMm) || gapMm < 0) {
        return {};
    }
    const QRectF area = availableArea(paper, printerMargins, marginMm);
    if (area.isEmpty()) {
        return {};
    }
    QSize cells = grid;
    QSizeF size = tileMm;
    if (tileMm.isValid()) {
        if (tileMm.isEmpty()) {
            return {};
        }
        const auto fit = [this](double extent, double tile) {
            return std::floor((extent + gapMm + 1e-8) / (tile + gapMm));
        };
        const double columns = fit(area.width(), size.width());
        const double rows = fit(area.height(), size.height());
        if (!(columns >= 1 && rows >= 1 && columns * rows <= MaxSheets)) {
            return {};
        }
        cells = QSize(int(columns), int(rows));
    } else {
        if (cells.isEmpty() || qint64(cells.width()) * cells.height() > MaxSheets) {
            return {};
        }
        size = gridCellSize(area.size(), cells, gapMm);
        if (size.isEmpty()) {
            return {};
        }
    }
    const QSizeF used(cells.width() * size.width() + (cells.width() - 1) * gapMm,
                      cells.height() * size.height() + (cells.height() - 1) * gapMm);
    return {cells, QRectF(area.center() - QPointF(used.width(), used.height()) / 2, size), gapMm};
}

QSize Collage::automaticGrid(QSizeF paper, QMarginsF printerMargins, QSize firstPhoto) const
{
    const QSizeF area = availableArea(paper, printerMargins, marginMm).size();
    if (area.isEmpty() || firstPhoto.isEmpty() || !std::isfinite(gapMm) || gapMm < 0) {
        return {0, 0};
    }
    QList<double> aspects;
    aspects.reserve(1 + additionalPhotos.size());
    aspects.append(double(firstPhoto.width()) / firstPhoto.height());
    for (const QImage &photo : additionalPhotos) {
        if (!photo.isNull()) {
            aspects.append(double(photo.width()) / photo.height());
        }
    }
    std::sort(aspects.begin(), aspects.end());
    // tile coverage is the smaller aspect ratio divided by the larger
    // prefix sums avoid rescanning photos for each grid
    QList<double> aspectSum(aspects.size() + 1, 0.0), inverseSum(aspects.size() + 1, 0.0);
    for (qsizetype i = 0; i < aspects.size(); ++i) {
        aspectSum[i + 1] = aspectSum[i] + aspects[i];
        inverseSum[i + 1] = inverseSum[i] + 1.0 / aspects[i];
    }
    const int target = int(std::min<qsizetype>(1 + additionalPhotos.size(), MaxSheets));
    const auto maxCells = [&](double extent) {
        return gapMm > 0 ? int(std::min(double(target), std::ceil(extent / gapMm))) : target;
    };
    const int maxColumns = maxCells(area.width()), maxRows = maxCells(area.height());
    QSize best{0, 0};
    qsizetype bestPages = std::numeric_limits<qsizetype>::max();
    double bestScore = -1;
    for (int columns = 1; columns <= maxColumns; ++columns) {
        const int rows = std::min({(target + columns - 1) / columns, maxRows, MaxSheets / columns});
        if (rows < 1) {
            continue;
        }
        const QSize candidate(columns, rows);
        const QSizeF tile = gridCellSize(area, candidate, gapMm);
        if (tile.isEmpty()) {
            continue;
        }
        const int capacity = rows * columns;
        const qsizetype sheetCount = 1 + additionalPhotos.size() / capacity;
        if (sheetCount > bestPages) {
            continue;
        }
        const double aspect = tile.width() / tile.height();
        const auto split = std::upper_bound(aspects.cbegin(), aspects.cend(), aspect) - aspects.cbegin();
        const double coverage = aspectSum[split] / aspect + (inverseSum.last() - inverseSum[split]) * aspect;
        const double score = coverage * (tile.width() / area.width()) * (tile.height() / area.height()) / sheetCount;
        if (sheetCount < bestPages || score > bestScore + 1e-10
            || (std::abs(score - bestScore) <= 1e-10 && capacity < best.width() * best.height())) {
            best = candidate;
            bestPages = sheetCount;
            bestScore = score;
        }
    }
    return best;
}

QSizeF Collage::printOrientation(QSizeF size, QSizeF paper, QMarginsF printerMargins, QSize firstPhoto) const
{
    Collage preset = *this;
    preset.tileMm = size;
    const int upright = preset.geometry(paper, printerMargins).capacity();
    preset.tileMm.transpose();
    const int sideways = preset.geometry(paper, printerMargins).capacity();
    const bool preferSideways = !firstPhoto.isEmpty()
        && ((firstPhoto.width() > firstPhoto.height()) != (size.width() > size.height()));
    return sideways > upright || (sideways == upright && preferSideways) ? preset.tileMm : size;
}

int Collage::pages(const CollageGrid &tiles) const
{
    return tiles.capacity() ? int(std::min<qsizetype>(1 + additionalPhotos.size() / tiles.capacity(),
                                                      std::numeric_limits<int>::max())) : 0;
}

qsizetype Collage::photoAt(const CollageGrid &tiles, int page, int slot) const
{
    if (page < 0 || page >= pages(tiles) || slot < 0 || slot >= tiles.capacity()) {
        return -1;
    }
    const qsizetype index = qsizetype(page) * tiles.capacity() + slot;
    if (repeatSingle && additionalPhotos.isEmpty()) {
        return 0;
    }
    return index <= additionalPhotos.size() ? index : -1;
}

void Collage::paint(QPainter &painter, const CollageGrid &tiles, const QImage &firstPhoto,
                    int page, QRectF visibleMm) const
{
    if (page < 0 || page >= pages(tiles) || firstPhoto.isNull()) {
        return;
    }
    const qsizetype capacity = tiles.capacity();
    const qsizetype firstIndex = qsizetype(page) * capacity;
    const bool repeat = repeatSingle && additionalPhotos.isEmpty();
    const qsizetype count = repeat ? capacity : std::min(capacity, 1 + additionalPhotos.size() - firstIndex);
    const int columns = tiles.cells.width();
    const double pitch = tiles.firstCell.height() + tiles.gap;
    const auto rowAt = [&](double y) {
        return int(std::clamp(std::floor((y - tiles.firstCell.top()) / pitch), 0.0,
                              double(tiles.cells.height() - 1)));
    };
    const int end = std::min<qsizetype>(count, (rowAt(visibleMm.bottom()) + 1) * columns);
    for (int slot = rowAt(visibleMm.top()) * columns; slot < end; ++slot) {
        const qsizetype index = repeat ? 0 : firstIndex + slot;
        const QImage &image = index == 0 ? firstPhoto : additionalPhotos.at(index - 1);
        const QRectF cell = tiles.cell(slot);
        const QRectF source(QPointF(), QSizeF(image.size()));
        if (source.isEmpty() || !visibleMm.intersects(cell)) {
            continue;
        }
        QRectF destination = cell;
        QRectF sample = source;
        if (crop) {
            sample.setSize(cell.size().scaled(source.size(), Qt::KeepAspectRatio));
            sample.moveCenter(source.center());
        } else {
            destination.setSize(source.size().scaled(cell.size(), Qt::KeepAspectRatio));
            destination.moveCenter(cell.center());
        }
        painter.drawImage(destination, image, sample);
    }
}

} // namespace pasiu
