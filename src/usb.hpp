#pragma once

#include <QList>
#include <QStringList>

class QHostAddress;

namespace pasiu {

struct UsbDevice
{
    QString name;
    QString hardwareId;
    QString port;
    QByteArray deviceNumber;
    QString deviceFile;
    bool printer = false;
    bool scanner = false;
    bool ippOverUsb = false;

    bool operator==(const UsbDevice &) const = default;
};

#ifdef Q_OS_WIN
QString windowsUsbPort(const QStringList &ancestors);
QList<UsbDevice> findUsbDevices();
#elif defined(Q_OS_MACOS)
QList<UsbDevice> findUsbDevices();
#else
QList<UsbDevice> findUsbDevices(const QString &sysfs = QStringLiteral("/sys/bus/usb/devices"),
                                const QString &deviceDirectory = QStringLiteral("/dev/usb"));
bool isUsbPrinterFile(const QString &path);
bool isIppUsbAdvertisement(const QHostAddress &address, const QList<QByteArray> &records, const QString &name);

#endif

} // namespace pasiu
