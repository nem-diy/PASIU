#import <ApplicationServices/ApplicationServices.h>
#include "nativeprinter.hpp"

#include <QPrinterInfo>
#include <QScopeGuard>

namespace pasiu {

QString nativePrinterScheme() { return QStringLiteral("macprint"); }

bool NativeQueue::isUsb() const
{
    return QUrl(port).scheme().compare(QStringLiteral("usb"), Qt::CaseInsensitive) == 0;
}

QList<NativeQueue> nativePrinterQueues()
{
    QList<NativeQueue> result;
    const QString defaultName = QPrinterInfo::defaultPrinterName();
    for (const auto &name : QPrinterInfo::availablePrinterNames()) {
        QString uri;
        PMPrinter printer = PMPrinterCreateFromPrinterID((__bridge CFStringRef)name.toNSString());
        if (printer) {
            CFURLRef url = nullptr;
            if (PMPrinterCopyDeviceURI(printer, &url) == noErr && url) {
                uri = QUrl::fromCFURL(url).toString();
                CFRelease(url);
            }
            PMRelease(printer);
        }
        result.append({name, uri, name == defaultName});
    }
    return result;
}

QSize nativePrinterDpi(const QString &name, int fallback)
{
    PMPrinter printer = PMPrinterCreateFromPrinterID((__bridge CFStringRef)name.toNSString());
    PMPrintSession session = nullptr;
    PMPrintSettings settings = nullptr;
    const auto release = qScopeGuard([&] {
        if (settings) PMRelease(settings);
        if (session) PMRelease(session);
        if (printer) PMRelease(printer);
    });
    PMResolution dpi{};
    if (printer && PMCreateSession(&session) == noErr && PMCreatePrintSettings(&settings) == noErr
        && PMSessionSetCurrentPMPrinter(session, printer) == noErr && PMSessionDefaultPrintSettings(session, settings) == noErr
        && PMPrinterGetOutputResolution(printer, settings, &dpi) == noErr && dpi.hRes > 0 && dpi.vRes > 0) {
        return {qRound(dpi.hRes), qRound(dpi.vRes)};
    }
    return {fallback, fallback};
}

} // namespace pasiu
