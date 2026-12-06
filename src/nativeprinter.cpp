#include "nativeprinter.hpp"
#include "language.hpp"

#include <QPageLayout>
#include <QPainter>
#include <QPrinter>
#include <QPrinterInfo>
#include <algorithm>
#include <cmath>

namespace pasiu {
namespace {

bool samePaper(QSizeF first, QSizeF second)
{
    return std::abs(first.width() - second.width()) <= 0.3 && std::abs(first.height() - second.height()) <= 0.3;
}

QMarginsF hardwareMargins(const QPrinter &printer)
{
    auto page = printer.pageLayout();
    page.setUnits(QPageLayout::Millimeter);
    return page.minimumMargins();
}

} // namespace

QUrl nativePrinterUrl(const QString &name)
{
    if (name.isEmpty() || name.contains(QChar::Null)) {
        return {};
    }
    QUrl result;
    result.setScheme(nativePrinterScheme());
    result.setHost(QStringLiteral("localhost"));
    result.setPath(u'/' + name, QUrl::DecodedMode);
    return result;
}

QString nativePrinterName(const QUrl &url)
{
    if (!url.isValid() || url.scheme() != nativePrinterScheme() || url.host() != QStringLiteral("localhost")
        || !url.userInfo().isEmpty() || url.port() != -1 || url.hasQuery() || url.hasFragment()) {
        return {};
    }
    const auto path = url.path(QUrl::FullyDecoded);
    return path.startsWith(u'/') && !path.contains(QChar::Null) ? path.mid(1) : QString();
}

QString readNativePrinter(const QUrl &url, Printer &result)
{
    const auto name = nativePrinterName(url);
    const auto info = QPrinterInfo::printerInfo(name);
    if (name.isEmpty() || info.isNull() || info.printerName() != name) {
        return text("This printer is no longer available. Refresh the printer list.");
    }
    QPrinter probe(info, QPrinter::HighResolution);
    if (!probe.isValid()) {
        return text("Could not open the system printer.");
    }
    Printer device;
    device.name = name;
    device.uri = url;
    const QSize dpi = nativePrinterDpi(name, probe.resolution());
    if (dpi.width() >= MinOutputDpi && dpi.width() <= MaxOutputDpi && dpi.height() >= MinOutputDpi && dpi.height() <= MaxOutputDpi) {
        device.defaultResolution = dpi;
    }
    for (int supported : info.supportedResolutions()) {
        if (supported >= MinOutputDpi && supported <= MaxOutputDpi && !device.rasterDpi.contains(supported)) {
            device.rasterDpi.append(supported);
        }
    }
    std::sort(device.rasterDpi.begin(), device.rasterDpi.end());
    device.rasterResolutionReported = !device.rasterDpi.isEmpty();
    auto forms = info.supportedPageSizes();
    if (forms.isEmpty() && probe.pageLayout().pageSize().isValid()) {
        forms.append(probe.pageLayout().pageSize());
    }
    const auto defaultForm = info.defaultPageSize();
    if (defaultForm.isValid()) {
        forms.removeAll(defaultForm);
        forms.prepend(defaultForm);
    }
    probe.setPageOrientation(QPageLayout::Portrait);
    for (const auto &form : forms) {
        if (probe.setPageSize(form) && samePaper(probe.pageLayout().fullRect(QPageLayout::Millimeter).size(),
                                               form.size(QPageSize::Millimeter))) {
            device.media.append({form.size(QPageSize::Millimeter), hardwareMargins(probe),
                                 form.key().toUtf8(), form.name().toUtf8(), {}});
        }
    }
    if (info.supportsCustomPageSizes()) {
        const auto minimum = info.minimumPhysicalPageSize().size(QPageSize::Millimeter);
        const auto maximum = info.maximumPhysicalPageSize().size(QPageSize::Millimeter);
        if (!minimum.isEmpty() && !maximum.isEmpty()) {
            if (defaultForm.isValid()) {
                probe.setPageSize(defaultForm);
            }
            Media custom;
            custom.marginsMm = hardwareMargins(probe);
            device.customMedia.append({custom, minimum, maximum});
        }
    }
    result = std::move(device);
    return {};
}

QString printNativeSheets(const Printer &device, const Media &media, const Layout &layout, const QImage &image)
{
    if (const auto error = layout.validate(image); !error.isEmpty()) {
        return error;
    }
    const auto info = QPrinterInfo::printerInfo(nativePrinterName(device.uri));
    if (info.isNull() || info.printerName() != device.name) {
        return text("This printer is no longer available. Refresh the printer list.");
    }
    QPrinter printer(info, QPrinter::HighResolution);
    printer.setDocName(QStringLiteral("PASIU"));
    printer.setResolution(layout.dpi);
    printer.setColorMode(layout.grayscale ? QPrinter::GrayScale : QPrinter::Color);
    printer.setDuplex(QPrinter::DuplexNone);
    printer.setCopyCount(1);
    QPageSize form(media.sizeMm, QPageSize::Millimeter, QString(), QPageSize::ExactMatch);
    for (const auto &candidate : info.supportedPageSizes()) {
        if (candidate.key().toUtf8() == media.name && samePaper(candidate.size(QPageSize::Millimeter), media.sizeMm)) {
            form = candidate;
            break;
        }
    }
    printer.setPageOrientation(QPageLayout::Portrait);
    if (!printer.isValid() || !printer.setPageSize(form)
        || !samePaper(printer.pageLayout().fullRect(QPageLayout::Millimeter).size(), layout.paperMm)) {
        return text("The printer driver could not use the selected paper size.");
    }
    const auto margins = hardwareMargins(printer);
    if (margins.left() > layout.marginsMm.left() + 0.3 || margins.top() > layout.marginsMm.top() + 0.3
        || margins.right() > layout.marginsMm.right() + 0.3 || margins.bottom() > layout.marginsMm.bottom() + 0.3) {
        return text("The printer margins have changed. Reconnect the printer and check the layout.");
    }
    printer.setFullPage(true);
    QPainter painter;
    if (!painter.begin(&printer)) {
        return text("Could not start the system print job.");
    }
    const QString error = paintSheets(painter, printer, layout, image);
    if (!error.isEmpty()) {
        printer.abort();
        return error;
    }
    const bool ended = painter.end();
    return ended && printer.printerState() != QPrinter::Error && printer.printerState() != QPrinter::Aborted
        ? QString() : text("The print job did not finish. Check the system print queue.");
}

} // namespace pasiu
