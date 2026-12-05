#include "reference.hpp"
#include "layout.hpp"

#include <algorithm>
#include <cmath>

namespace pasiu {

ScaleReference referenceBetween(ReferenceShape shape, QPointF start, QPointF end, QSize sourcePixels)
{
    if (shape == ReferenceShape::Square && !sourcePixels.isEmpty()) {
        const double xDirection = end.x() < start.x() ? -1 : 1;
        const double yDirection = end.y() < start.y() ? -1 : 1;
        const double horizontalRoom = (xDirection < 0 ? start.x() : 1 - start.x()) * sourcePixels.width();
        const double verticalRoom = (yDirection < 0 ? start.y() : 1 - start.y()) * sourcePixels.height();
        const double dragWidth = std::abs(end.x() - start.x()) * sourcePixels.width();
        const double dragHeight = std::abs(end.y() - start.y()) * sourcePixels.height();
        const double side = std::min({std::max(dragWidth, dragHeight), horizontalRoom, verticalRoom});
        end = start + QPointF(xDirection * side / sourcePixels.width(), yDirection * side / sourcePixels.height());
    }
    return {shape, start, end};
}

double ScaleReference::lengthIn(QSizeF size) const
{
    const double width = (end.x() - start.x()) * size.width();
    const double height = (end.y() - start.y()) * size.height();
    return shape == ReferenceShape::Square ? std::abs(width) : std::hypot(width, height);
}

ScaleReference ScaleReference::quarterTurn(bool clockwise) const
{
    const auto turn = [clockwise](QPointF point) {
        return clockwise ? QPointF(1.0 - point.y(), point.x()) : QPointF(point.y(), 1.0 - point.x());
    };
    return {shape, turn(start), turn(end), millimeters};
}

std::optional<QSizeF> ScaleReference::imageSizeMm(QSize sourcePixels) const
{
    const double length = lengthIn(sourcePixels);
    if (length <= 0 || !std::isfinite(millimeters)) {
        return std::nullopt;
    }
    const QSizeF size = QSizeF(sourcePixels) * (millimeters / length);
    if (size.width() < MinImageMm || size.height() < MinImageMm
        || size.width() > MaxImageMm || size.height() > MaxImageMm) {
        return std::nullopt;
    }
    return size;
}

} // namespace pasiu
