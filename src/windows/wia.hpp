#pragma once

#include "systemscan.hpp"
#include <QImage>

namespace pasiu {

struct WiaDevices {
    QList<SystemScanner> scanners;
    QString error;
};

struct WiaScan {
    QList<QImage> pages;
    QString error;
};

WiaDevices listWiaScanners();
WiaScan readWiaPages(const QStringList &paths);
WiaScan acquireWiaImage(const QString &id, quintptr parentWindow);

} // namespace pasiu
