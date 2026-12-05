#include "systemscan.hpp"

#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace pasiu {
namespace {

ScanOptionRange parseRange(QString spec, const QString &unit, const QString &current)
{
    ScanOptionRange range;
    range.current = current.toDouble();
    const auto stepAt = spec.indexOf(QStringLiteral(" (in steps of "));
    if (stepAt >= 0) {
        range.step = spec.mid(stepAt + 14).section(u')', 0, 0).toDouble();
        spec.truncate(stepAt);
    }
    spec.remove(unit);
    if (spec.contains(QStringLiteral(".."))) {
        bool low = false, high = false;
        range.minimum = spec.section(QStringLiteral(".."), 0, 0).toDouble(&low);
        range.maximum = spec.section(QStringLiteral(".."), 1, 1).toDouble(&high);
        if (!low || !high || range.maximum < range.minimum) {
            return {};
        }
    } else {
        for (const QString &entry : spec.split(u'|')) {
            bool ok = false;
            const double value = entry.toDouble(&ok);
            if (!ok) {
                return {};
            }
            range.choices.append(value);
        }
        std::sort(range.choices.begin(), range.choices.end());
        range.minimum = range.choices.first();
        range.maximum = range.choices.last();
    }
    return range;
}

} // namespace

bool ScanOptionRange::accepts(double value) const
{
    constexpr double tolerance = 1e-5;
    if (!available() || !std::isfinite(value) || value < minimum - tolerance || value > maximum + tolerance) {
        return false;
    }
    if (!choices.isEmpty()) {
        return std::ranges::any_of(choices, [value](double choice) { return std::abs(choice - value) < 1e-5; });
    }
    if (step <= 0) {
        return true;
    }
    const double steps = (value - minimum) / step;
    return std::abs(steps - std::round(steps)) * step < tolerance;
}

QList<int> SystemScanOptions::suggestedDpi() const
{
    QList<int> result;
    const auto add = [&](int value) {
        if (value > 0 && dpi.accepts(value) && !result.contains(value)) {
            result.append(value);
        }
    };
    if (!dpi.choices.isEmpty()) {
        for (double value : dpi.choices) {
            add(qRound(value));
        }
    } else if (dpi.available()) {
        for (int value : {qCeil(dpi.minimum), qRound(dpi.current), 50, 75, 100, 150, 200, 300,
                          400, 600, 1200, 2400, 4800, qFloor(dpi.maximum)}) {
            add(value);
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}

bool SystemScanOptions::fits(QSizeF size) const
{
    // scanners may round the paper size to a hardware step
    return hasArea() && size.width() > 0 && size.height() > 0
        && size.width() >= width.minimum && size.width() <= width.maximum + 1e-6
        && size.height() >= height.minimum && size.height() <= height.maximum + 1e-6
        && (width.choices.isEmpty() || width.accepts(size.width()))
        && (height.choices.isEmpty() || height.accepts(size.height()));
}

QList<SystemScanner> parseSystemScanners(const QByteArray &listing)
{
    QList<SystemScanner> devices;
    for (const auto &line : listing.split('\n')) {
        const auto fields = line.split('\t');
        if (fields.size() != 4 || fields.first().trimmed().isEmpty()) {
            continue;
        }
        const QString id = QString::fromUtf8(fields[0]);
        if (std::ranges::any_of(devices, [&](const auto &device) { return device.id == id; })) {
            continue;
        }
        const QString name = (QString::fromUtf8(fields[1]) + u' ' + QString::fromUtf8(fields[2])).simplified();
        devices.append({id, name.isEmpty() ? id : name});
    }
    return devices;
}

SystemScanOptions parseSystemScanOptions(const QByteArray &listing)
{
    SystemScanOptions options;
    static const QRegularExpression option(QStringLiteral(R"(^\s*(--mode|--resolution|-x|-y)\s+(.+?)\s+\[([^\]]+)\]\s*$)"));
    for (const auto &line : QString::fromUtf8(listing).split(u'\n')) {
        const auto match = option.match(line);
        if (!match.hasMatch() || match.captured(3) == QStringLiteral("inactive")) {
            continue;
        }
        const QString name = match.captured(1);
        const QString spec = match.captured(2);
        const QString current = match.captured(3);
        if (name == QStringLiteral("--mode")) {
            options.modes = spec.split(u'|', Qt::SkipEmptyParts);
            options.mode = current;
        } else if (name == QStringLiteral("--resolution")) {
            options.dpi = parseRange(spec, QStringLiteral("dpi"), current);
        } else if (spec.contains(QStringLiteral("mm"))) {
            (name == QStringLiteral("-x") ? options.width : options.height) = parseRange(spec, QStringLiteral("mm"), current);
        }
    }
    return options;
}

QStringList systemScanArguments(const QString &id, const QString &mode, int dpi, QSizeF area)
{
    QStringList args{QStringLiteral("-d"), id, QStringLiteral("--format=pnm")};
    if (!mode.isEmpty()) {
        args << QStringLiteral("--mode") << mode;
    }
    if (dpi > 0) {
        args << QStringLiteral("--resolution") << QString::number(dpi);
    }
    if (!area.isEmpty()) {
        args << QStringLiteral("-x") << QString::number(area.width(), 'f', 3)
             << QStringLiteral("-y") << QString::number(area.height(), 'f', 3);
    }
    return args;
}

} // namespace pasiu
