#pragma once

#include <QImage>
#include <QList>

class QImageReader;

namespace pasiu {

QString appendScanPages(QImageReader &reader, QList<QImage> &pages);

} // namespace pasiu
