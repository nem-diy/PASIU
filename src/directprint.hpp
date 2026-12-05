#pragma once

#include "layout.hpp"

#include <QUrl>

namespace pasiu {

enum class DirectFormat { Pdf, PostScript };

QUrl printerAddress(const QString &text);
bool isDirectPrinter(const QUrl &uri);
QString sendDirectPrint(const QUrl &uri, DirectFormat format, const Layout &layout, const QImage &image);

} // namespace pasiu
