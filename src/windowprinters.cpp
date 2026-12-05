#include "window.hpp"
#include "systemscanpanel.hpp"
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
#include "nativeprinter.hpp"
#endif

#include <QComboBox>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QFormLayout>
#include <QPushButton>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTabWidget>
#include <QtConcurrentRun>
#include <algorithm>

namespace pasiu {

void Window::updatePrinterControls()
{
    const bool canSearch = !busy_ && !printerDiscovery_.active() && !localQueuesSearching_;
    findDevices_->setEnabled(canSearch);
    refreshPrinters_->setEnabled(canSearch);
    printers_->setVisible(printers_->count() > 0);
    printers_->setEnabled(!busy_);
    destination_->setEnabled(!busy_ && printers_->count() > 0);
    printerAddress_->setEnabled(!busy_);
    const QUrl address = printerAddress(printerAddress_->text());
    connectPrinter_->setEnabled(!busy_ && !address.isEmpty());
    printerForm_->setRowVisible(directFormat_, isDirectPrinter(address));
    directFormat_->setEnabled(!busy_);
}

void Window::initPrinterDiscovery()
{
    connect(&printerDiscovery_, &Discovery::deviceFound, this, [this](const QString &name, const QUrl &url) {
        addDiscoveredDevice(name, url, false);
    });
    connect(&printerDiscovery_, &Discovery::finished, this, [this](bool available) {
        discoveryAvailable_ = available;
        updateDiscoveryStatus();
    });
    connect(&ipp_, &IppClient::localQueueFound, this, [this](const QString &name, const QUrl &url, bool usb, bool isDefault) {
        addDiscoveredDevice(name, url, false, true, usb, isDefault);
    });
    connect(&ipp_, &IppClient::localQueuesFinished, this, [this](bool available) {
        localQueuesSearching_ = false;
        localQueuesAvailable_ = available;
        updateDiscoveryStatus();
    });
}

void Window::choosePrinter(int index)
{
    if (index < 0 || busy_) return;
    printerAddress_->setText(printers_->itemData(index).toUrl().toString(QUrl::FullyEncoded));
    connectPrinter();
}

void Window::syncPrinterPickers()
{
    const QUrl address = probingAddress_.isEmpty() ? printer_.uri : probingAddress_;
    const int index = address.isEmpty() ? -1 : printers_->findData(address);
    printers_->setCurrentIndex(index);
    destination_->setCurrentIndex(index);
    const bool searching = localQueuesSearching_ || printerDiscovery_.active();
    const char *placeholder = searching ? "Looking for printers…" :
        printers_->count() ? "Choose a printer…" : "No printers found";
    destination_->setPlaceholderText(text(placeholder));
}

void Window::cancelPrinterProbe()
{
    if (printerProbe_) printerProbe_->deleteLater();
    printerProbe_ = nullptr;
    probingAddress_.clear();
}

void Window::selectAvailablePrinter()
{
    if (!chooseAutomatically_ || busy_ || printerProbe_ || !printer_.uri.isEmpty()
        || localQueuesSearching_) return;

    const QUrl saved = printerAddress(settings_.value(QStringLiteral("printer")).toString());
    int bestRank = 100;
    QUrl candidate;
    for (int index = 0; index < printers_->count(); ++index) {
        const auto uri = printers_->itemData(index).toUrl();
        if (attemptedPrinters_.contains(uri)) continue;
        int rank = 5;
        if (uri == saved) rank = 0;
        else if (printers_->itemData(index, Qt::UserRole + 3).toBool()) rank = 1;
        else if (printers_->itemData(index, Qt::UserRole + 1).isValid()) rank = 2;
        else if (uri.scheme() == QStringLiteral("ipps")) rank = 3;
        else if (uri.scheme() == QStringLiteral("ipp")) rank = 4;
        if (rank < bestRank) {
            candidate = uri;
            bestRank = rank;
        }
    }
    const bool waitingForSaved = !saved.isEmpty() && candidate != saved && !attemptedPrinters_.contains(saved);
    if (printerDiscovery_.active() && (bestRank > 2 || waitingForSaved)) return;
    if (candidate.isEmpty() && !saved.isEmpty() && !isDirectPrinter(saved) && !attemptedPrinters_.contains(saved)) {
        candidate = saved;
    }
    if (candidate.isEmpty()) return;
    attemptedPrinters_.insert(candidate);
    if (isDirectPrinter(candidate)) {
        const QSignalBlocker block(printerAddress_);
        printerAddress_->setText(candidate.toString(QUrl::FullyEncoded));
        setDirectPrinter(candidate);
        return;
    }

    requestPrinterProfile(candidate, true);
}

void Window::requestPrinterProfile(const QUrl &address, bool automatic)
{
    auto *probe = new IppClient(this);
    printerProbe_ = probe;
    probingAddress_ = address;
    syncPrinterPickers();
    updateActions();
    const QPointer<IppClient> pending = probe;
    const auto accept = [this, pending, automatic](const Printer &printer) {
        if (!pending || printerProbe_ != pending) return;
        cancelPrinterProbe();
        if (automatic && !printer.acceptingJobs) {
            syncPrinterPickers();
            selectAvailablePrinter();
            updateActions();
            return;
        }
        applyPrinter(printer);
        if (!automatic) {
            settings_.setValue(QStringLiteral("printer"), printer.uri.toString(QUrl::FullyEncoded));
            idle(text("Printer capabilities loaded."));
        }
    };
    const auto failed = [this, pending, automatic](const QString &error) {
        if (!pending || printerProbe_ != pending) return;
        cancelPrinterProbe();
        syncPrinterPickers();
        if (automatic) {
            selectAvailablePrinter();
            updateActions();
        } else {
            reportError(error);
        }
    };
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    if (address.scheme() == nativePrinterScheme()) {
        auto result = std::make_shared<Printer>();
        startWork([address, result] { return readNativePrinter(address, *result); },
                  [result, accept, failed](const QString &error) {
            if (error.isEmpty()) accept(*result);
            else failed(error);
        });
        return;
    }
#endif
    connect(probe, &IppClient::printerReady, this, accept);
    connect(probe, &IppClient::failed, this, failed);
    probe->connectPrinter(address, 2, automatic ? 3500 : 15000);
}

void Window::findDevices()
{
    if (printerDiscovery_.active() || localQueuesSearching_) {
        return;
    }
    attemptedPrinters_.clear();
    printers_->clear();
    if (!printer_.uri.isEmpty()) {
        addDiscoveredDevice(printer_.name, printer_.uri, false);
    }
    refreshUsbDevices();
    discoveryStatus_->setProperty("message", QByteArrayLiteral("Looking for printers…"));
    discoveryStatus_->setText(text("Looking for printers…"));
    discoveryStatus_->show();
    localQueuesSearching_ = true;
    localQueuesAvailable_ = false;
    discoveryAvailable_ = false;
    printerDiscovery_.start(Discovery::Kind::Printers);
    syncPrinterPickers();
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    auto *queues = new QFutureWatcher<QList<NativeQueue>>(this);
    connect(queues, &QFutureWatcher<QList<NativeQueue>>::finished, this, [this, queues] {
        for (const auto &queue : queues->result()) {
            addDiscoveredDevice(queue.name, nativePrinterUrl(queue.name), false, true, queue.isUsb(), queue.isDefault);
        }
        queues->deleteLater();
        localQueuesSearching_ = false;
        localQueuesAvailable_ = true;
        updateDiscoveryStatus();
    });
    queues->setFuture(QtConcurrent::run(nativePrinterQueues));
#else
    const int port = qEnvironmentVariableIntValue("IPP_PORT");
    ipp_.findLocalQueues(port > 0 && port <= 65535 ? quint16(port) : 631);
#endif
    updateActions();
}

void Window::addDiscoveredDevice(const QString &name, const QUrl &uri, bool scanner, bool localQueue, bool usbQueue, bool isDefault)
{
    auto *picker = scanner ? scanners_ : printers_;
    const int existing = picker->findData(uri);
    if (existing >= 0 && !localQueue) {
        return;
    }
    const QSignalBlocker block(picker);
    const int selected = picker->currentIndex();
    const QString protocol = uri.scheme() == QStringLiteral("usblp") ? QStringLiteral("USB")
        : uri.scheme() == QStringLiteral("socket") ? QStringLiteral("RAW / JetDirect") : uri.scheme().toUpper();
    const QString title = localQueue ? text(usbQueue ? "%1 · USB system queue" : "%1 · System queue").arg(name)
                              : QStringLiteral("%1 · %2").arg(name, protocol);
    const int index = existing >= 0 ? existing : picker->count();
    if (existing >= 0) {
        picker->setItemText(index, title);
    } else {
        picker->addItem(title, uri);
    }
    if (localQueue) {
        picker->setItemData(index, name, Qt::UserRole + 1);
        picker->setItemData(index, usbQueue, Qt::UserRole + 2);
        picker->setItemData(index, isDefault, Qt::UserRole + 3);
    }
    if (scanner) {
        picker->setCurrentIndex(selected);
        updateScannerControls();
    } else {
        syncPrinterPickers();
        updatePrinterControls();
    }
}

void Window::refreshUsbDevices()
{
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    if (usbSearchRunning_) return;
    usbSearchRunning_ = true;
    auto *search = new QFutureWatcher<QList<UsbDevice>>(this);
    connect(search, &QFutureWatcher<QList<UsbDevice>>::finished, this, [this, search] {
        const auto devices = search->result();
        search->deleteLater();
        usbSearchRunning_ = false;
        const bool changed = devices != usbDevices_;
        usbDevices_ = devices;
        updateUsbStatus();
        if (changed && tabs_->currentWidget() == devices_) findDevices();
    });
    search->setFuture(QtConcurrent::run(findUsbDevices));
#else
    usbDevices_ = findUsbDevices();
    QStringList available;
    for (const UsbDevice &device : std::as_const(usbDevices_)) {
        if (device.deviceFile.isEmpty() || device.ippOverUsb || !QFileInfo(device.deviceFile).isWritable()) {
            continue;
        }
        available.append(device.deviceFile);
        QUrl uri(QStringLiteral("usblp://"));
        uri.setPath(device.deviceFile);
        if (const int index = printers_->findData(uri); index >= 0) {
            printers_->setItemText(index, QStringLiteral("%1 · USB").arg(device.name));
        } else {
            addDiscoveredDevice(device.name, uri, false);
        }
    }
    const QSignalBlocker block(printers_);
    for (int index = printers_->count() - 1; index >= 0; --index) {
        const QUrl uri = printers_->itemData(index).toUrl();
        if (uri.scheme() == QStringLiteral("usblp") && !available.contains(uri.path())) {
            printers_->removeItem(index);
        }
    }
    if (activeUsbPrinter_ && (!available.contains(activeUsbPrinter_->deviceFile)
                             || !usbDevices_.contains(*activeUsbPrinter_))) {
        activeUsbPrinter_.reset();
        printer_ = {};
        updateDeviceLabels();
        loadPaperChoices();
        statusBar()->showMessage(text("The USB printer is no longer available."));
    }
    updateUsbStatus();
    updateActions();
#endif
}

void Window::updateUsbStatus()
{
    QStringList lines;
#ifdef Q_OS_MACOS
    lines = systemScan_->usbScannerLabels();
#endif
    for (const UsbDevice &device : std::as_const(usbDevices_)) {
        const char *kind = device.ippOverUsb ? "IPP over USB" : device.scanner && device.printer
            ? "Printer and scanner" : device.scanner ? "Scanner" : "Printer";
        lines.append(QStringLiteral("%1 · %2").arg(device.name, text(kind)));
    }
    usbStatus_->setText(lines.isEmpty() ? text("No USB printers or scanners found.") : lines.join(u'\n'));
}

void Window::updateDiscoveryStatus()
{
    if (!printerDiscovery_.active() && !localQueuesSearching_) {
        const bool found = printers_->count() > 0;
        const char *message = found ? "Choose a printer below."
            : discoveryAvailable_ || localQueuesAvailable_ ? "No printers found. You can enter an address below."
                                                            : "Device discovery is unavailable. You can enter an address below.";
        discoveryStatus_->setProperty("message", QByteArray(message));
        discoveryStatus_->setText(text(message));
    }
    selectAvailablePrinter();
    syncPrinterPickers();
    updatePrinterControls();
}

void Window::applyPrinter(const Printer &printer)
{
    printer_ = printer;
    {
        const QSignalBlocker block(printerAddress_);
        printerAddress_->setText(printer.uri.toString(QUrl::FullyEncoded));
    }
    addDiscoveredDevice(printer.name, printer.uri, false);
    syncPrinterPickers();
    updateDeviceLabels();
    const int dpi = chooseAutomatically_ && outputDpiEdited_ ? layout_.dpi : printer.preferredOutputDpi(layout_.dpi);
    loadOutputDpi(dpi);
    loadPaperChoices();
}

void Window::connectPrinter()
{
    const QUrl address = printerAddress(printerAddress_->text());
    if (busy_ || address.isEmpty()) {
        return;
    }
    chooseAutomatically_ = false;
    cancelPrinterProbe();
    if (isDirectPrinter(address)) {
        setDirectPrinter(address);
        return;
    }
    busy(text("Reading printer capabilities…"));
    requestPrinterProfile(address, false);
}

void Window::setDirectPrinter(const QUrl &address)
{
    activeUsbPrinter_.reset();
    if (address.scheme() == QStringLiteral("usblp")) {
        refreshUsbDevices();
        const auto match = std::ranges::find_if(usbDevices_, [&address](const UsbDevice &device) {
            return device.deviceFile == address.path();
        });
        if (match == usbDevices_.end() || match->ippOverUsb || !QFileInfo(match->deviceFile).isWritable()) {
            if (chooseAutomatically_) selectAvailablePrinter();
            else reportError(text("The USB printer is no longer available."));
            return;
        }
        activeUsbPrinter_ = *match;
    }
    printer_ = {};
    printer_.uri = address;
    printer_.name = activeUsbPrinter_ ? QStringLiteral("%1 · USB").arg(activeUsbPrinter_->name)
        : QStringLiteral("%1 · %2").arg(address.host(), address.scheme() == QStringLiteral("lpd")
            ? QStringLiteral("LPD") : QStringLiteral("RAW / JetDirect"));
    if (!chooseAutomatically_) settings_.setValue(QStringLiteral("printer"), address.toString());
    addDiscoveredDevice(printer_.name, address, false);
    syncPrinterPickers();
    loadOutputDpi(layout_.dpi);
    updateDeviceLabels();
    loadPaperChoices();
    statusBar()->showMessage(text("Direct print address set."));
}

} // namespace pasiu
