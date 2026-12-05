#pragma once

#include <QList>
#include <QSizeF>
#include <QStringList>

namespace pasiu {

struct SystemScanner
{
    QString id;
    QString name;
};

struct ScanOptionRange
{
    double minimum = 0;
    double maximum = 0;
    double step = 0;
    double current = 0;
    QList<double> choices;
    bool available() const { return maximum > 0; }
    bool accepts(double value) const;
};

struct SystemScanOptions
{
    QStringList modes;
    QString mode;
    ScanOptionRange dpi;
    ScanOptionRange width;
    ScanOptionRange height;
    bool hasArea() const { return width.available() && height.available(); }
    QList<int> suggestedDpi() const;
    bool fits(QSizeF size) const;
};

QList<SystemScanner> parseSystemScanners(const QByteArray &listing);
SystemScanOptions parseSystemScanOptions(const QByteArray &listing);
QStringList systemScanArguments(const QString &id, const QString &mode, int dpi, QSizeF area);

} // namespace pasiu
