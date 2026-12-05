#include "usb.hpp"

#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QRegularExpression>

namespace pasiu {
namespace {

QByteArray usbAttribute(const QDir &directory, const QString &name)
{
    QFile file(directory.filePath(name));
    return file.open(QIODevice::ReadOnly) ? file.read(1024).trimmed() : QByteArray();
}

bool scannerName(const QString &name)
{
    static const QRegularExpression pattern(
        QStringLiteral("\\b(?:scanner|flatbed|perfection|scansnap|canoscan|escl)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    return pattern.match(name).hasMatch();
}

} // namespace

bool isUsbPrinterFile(const QString &path)
{
    static const QRegularExpression pattern(QStringLiteral("\\A/dev/usb/lp[0-9]{1,10}\\z"));
    return pattern.match(path).hasMatch();
}

bool isIppUsbAdvertisement(const QHostAddress &address, const QList<QByteArray> &records, const QString &name)
{
    if (!address.isLoopback()) {
        return false;
    }
    static const QRegularExpression identifier(QStringLiteral("\\Ausb_hwID=[0-9a-f]{4}&[0-9a-f]{4}\\z"),
                                                 QRegularExpression::CaseInsensitiveOption);
    for (const QByteArray &record : records) {
        if (identifier.match(QString::fromLatin1(record)).hasMatch()) {
            return true;
        }
    }
    static const QRegularExpression usbName(QStringLiteral(" \\(USB(?: [0-9]+)?\\)\\z"));
    return usbName.match(name).hasMatch();
}

QList<UsbDevice> findUsbDevices(const QString &sysfs, const QString &deviceDirectory)
{
    const QDir usb(sysfs);
    const auto folders = usb.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    static const QRegularExpression hardwareId(QStringLiteral("\\A[0-9a-fA-F]{4}:[0-9a-fA-F]{4}\\z"));
    static const QRegularExpression printerNode(QStringLiteral("\\Alp[0-9]{1,10}\\z"));
    QList<UsbDevice> devices;
    for (const auto &folder : folders) {
        const QDir device(folder.absoluteFilePath());
        const QString id = QString::fromLatin1(usbAttribute(device, QStringLiteral("idVendor")) + ':'
                                            + usbAttribute(device, QStringLiteral("idProduct"))).toLower();
        if (!hardwareId.match(id).hasMatch()) {
            continue;
        }
        UsbDevice found;
        found.hardwareId = id;
        found.port = folder.fileName();
        found.deviceNumber = usbAttribute(device, QStringLiteral("devnum"));
        const QString manufacturer = QString::fromUtf8(usbAttribute(device, QStringLiteral("manufacturer")));
        const QString product = QString::fromUtf8(usbAttribute(device, QStringLiteral("product")));
        found.name = manufacturer.isEmpty() || product.startsWith(manufacturer, Qt::CaseInsensitive)
            ? product : (manufacturer + u' ' + product).trimmed();
        found.scanner = scannerName(product);
        const auto interfaces = device.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const auto &info : interfaces) {
            const QDir interface(info.absoluteFilePath());
            const QByteArray deviceClass = usbAttribute(interface, QStringLiteral("bInterfaceClass"));
            if (deviceClass.isEmpty()) {
                continue;
            }
            found.scanner |= scannerName(QString::fromUtf8(usbAttribute(interface, QStringLiteral("interface"))));
            if (deviceClass != "07") {
                continue;
            }
            found.printer = true;
            found.ippOverUsb |= usbAttribute(interface, QStringLiteral("bInterfaceSubClass")) == "01"
                && usbAttribute(interface, QStringLiteral("bInterfaceProtocol")) == "04";
            const QDir usbMisc(interface.filePath(QStringLiteral("usbmisc")));
            for (const QString &node : usbMisc.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
                const QString path = QDir(deviceDirectory).filePath(node);
                if (found.deviceFile.isEmpty() && printerNode.match(node).hasMatch() && QFileInfo(path).exists()) {
                    found.deviceFile = path;
                }
            }
        }
        if (found.printer || found.scanner) {
            if (found.name.isEmpty()) {
                found.name = id;
            }
            devices.append(found);
        }
    }
    return devices;
}

} // namespace pasiu
