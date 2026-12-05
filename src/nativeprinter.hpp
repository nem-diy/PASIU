#pragma once

#include "ipp.hpp"

namespace pasiu {

QString nativePrinterScheme();
QSize nativePrinterDpi(const QString &name, int fallback);
QUrl nativePrinterUrl(const QString &name);
QString nativePrinterName(const QUrl &url);
struct NativeQueue {
    QString name;
    QString port;
    bool isDefault = false;
    bool isUsb() const;
};
QList<NativeQueue> nativePrinterQueues();
QString readNativePrinter(const QUrl &url, Printer &result);
QString printNativeSheets(const Printer &printer, const Media &media, const Layout &layout, const QImage &image);

} // namespace pasiu
