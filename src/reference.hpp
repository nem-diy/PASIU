#pragma once

#include <QPointF>
#include <QSizeF>
#include <optional>

namespace pasiu {

enum class ReferenceShape { Line, Square };

struct ScaleReference
{
    ReferenceShape shape;
    QPointF start;
    QPointF end;
    double millimeters = 0;

    bool operator==(const ScaleReference &) const = default;
    double lengthIn(QSizeF size) const;
    std::optional<QSizeF> imageSizeMm(QSize sourcePixels) const;
    ScaleReference quarterTurn(bool clockwise) const;
};

ScaleReference referenceBetween(ReferenceShape shape, QPointF start, QPointF end, QSize sourcePixels);

} // namespace pasiu
