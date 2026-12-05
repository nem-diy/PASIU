#include "nativeprinter.hpp"

#include <QPrinterInfo>
#include <algorithm>
#include <windows.h>
#include <winspool.h>
#include <vector>

namespace pasiu {

QString nativePrinterScheme() { return QStringLiteral("winspool"); }

QSize nativePrinterDpi(const QString &name, int fallback)
{
    QSize dpi(fallback, fallback);
    if (const HDC context = CreateICW(L"WINSPOOL", reinterpret_cast<LPCWSTR>(name.utf16()), nullptr, nullptr)) {
        const QSize native(GetDeviceCaps(context, LOGPIXELSX), GetDeviceCaps(context, LOGPIXELSY));
        DeleteDC(context);
        if (!native.isEmpty()) dpi = native;
    }
    return dpi;
}

bool NativeQueue::isUsb() const
{
    for (const auto &value : port.split(u',')) {
        const auto upper = value.trimmed().toUpper();
        const int prefix = upper.startsWith(QStringLiteral("DOT4_")) ? 5 : upper.startsWith(QStringLiteral("USB")) ? 3 : 0;
        if (prefix && upper.size() > prefix && std::all_of(upper.cbegin() + prefix, upper.cend(), [](QChar c) { return c.isDigit(); })) return true;
    }
    return false;
}

QList<NativeQueue> nativePrinterQueues()
{
    DWORD bytes = 0, count = 0;
    EnumPrintersW(PRINTER_ENUM_LOCAL, nullptr, 5, nullptr, 0, &bytes, &count);
    std::vector<BYTE> buffer(bytes);
    QHash<QString, QString> ports;
    if (bytes && EnumPrintersW(PRINTER_ENUM_LOCAL, nullptr, 5, buffer.data(), bytes, &bytes, &count)) {
        const auto *entries = reinterpret_cast<const PRINTER_INFO_5W *>(buffer.data());
        for (DWORD i = 0; i < count; ++i) {
            ports.insert(QString::fromWCharArray(entries[i].pPrinterName), QString::fromWCharArray(entries[i].pPortName));
        }
    }
    QList<NativeQueue> queues;
    const QString defaultName = QPrinterInfo::defaultPrinterName();
    for (const auto &name : QPrinterInfo::availablePrinterNames()) {
        queues.append({name, ports.value(name), name == defaultName});
    }
    return queues;
}

} // namespace pasiu
