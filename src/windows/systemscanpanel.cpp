#include "systemscanpanel.hpp"
#include "language.hpp"
#include "wia.hpp"

#include <QComboBox>
#include <QGroupBox>
#include <QFutureWatcher>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <algorithm>

namespace pasiu {

SystemScanPanel::SystemScanPanel(QWidget *parent) : QWidget(parent)
{
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    deviceGroup_ = new QGroupBox;
    column->addWidget(deviceGroup_);
    auto *layout = new QVBoxLayout(deviceGroup_);
    devices_ = new QComboBox;
    devices_->setObjectName(QStringLiteral("systemScanners"));
    refresh_ = new QPushButton;
    refresh_->setObjectName(QStringLiteral("refreshScanners"));
    scan_ = new QPushButton;
    scan_->setObjectName(QStringLiteral("scanSystemPage"));
    status_ = new QLabel;
    status_->setObjectName(QStringLiteral("systemScanStatus"));
    status_->setWordWrap(true);
    status_->setTextFormat(Qt::PlainText);
    layout->addWidget(devices_);
    layout->addWidget(refresh_);
    layout->addWidget(status_);
    layout->addWidget(scan_);
    connect(refresh_, &QPushButton::clicked, this, &SystemScanPanel::refreshDevices);
    connect(scan_, &QPushButton::clicked, this, &SystemScanPanel::scan);
    retranslate();
}

SystemScanPanel::~SystemScanPanel() = default;

void SystemScanPanel::activate(bool)
{
    if (!listed_ && !searching_) refreshDevices();
}

void SystemScanPanel::deactivate() {}

void SystemScanPanel::setIcons(const QIcon &refresh, const QIcon &scan, const QIcon &)
{
    refresh_->setIcon(refresh);
    scan_->setIcon(scan);
}

void SystemScanPanel::retranslate()
{
    deviceGroup_->setTitle(text("Scanner"));
    devices_->setAccessibleName(text("System scanner"));
    devices_->setPlaceholderText(text("Choose a scanner…"));
    refresh_->setText(text("Refresh scanner list"));
    scan_->setText(text("Scan into editor…"));
    scan_->setToolTip(text("Choose the resolution, color and scan area in the Windows scanning dialog."));
    updateControls();
}

void SystemScanPanel::updateControls()
{
    const bool available = !scanning_ && !searching_;
    devices_->setEnabled(available && devices_->count());
    refresh_->setEnabled(available);
    scan_->setEnabled(available && devices_->currentIndex() >= 0);
    QString status = text(message_);
    if (!detail_.isEmpty()) status = status.arg(detail_);
    status_->setText(status);
    status_->setVisible(!status.isEmpty());
}

void SystemScanPanel::refreshDevices()
{
    if (scanning_ || searching_) return;
    searching_ = true;
    const auto selected = devices_->currentData().toString();
    const auto preferred = selected.isEmpty() ? QSettings().value(QStringLiteral("wiaScanner")).toString() : selected;
    message_ = "Looking for system scanners…";
    detail_.clear();
    updateControls();
    auto *watcher = new QFutureWatcher<WiaDevices>(this);
    connect(watcher, &QFutureWatcher<WiaDevices>::finished, this, [this, watcher, preferred] {
        const auto found = watcher->result();
        watcher->deleteLater();
        devices_->clear();
        for (const auto &device : found.scanners) devices_->addItem(device.name, device.id);
        if (!found.scanners.isEmpty()) devices_->setCurrentIndex(std::max(0, devices_->findData(preferred)));
        listed_ = true;
        searching_ = false;
        detail_ = found.error;
        message_ = !found.error.isEmpty() ? "Windows scanning is unavailable. %1"
            : found.scanners.isEmpty() ? "No Windows scanners found. Connect a scanner and refresh the list." : "";
        updateControls();
    });
    watcher->setFuture(QtConcurrent::run(listWiaScanners));
}

void SystemScanPanel::scan()
{
    if (scanning_ || searching_ || devices_->currentIndex() < 0) return;
    scanning_ = true;
    detail_.clear();
    message_ = "Scanning…";
    updateControls();
    emit scanStarted();
    const auto id = devices_->currentData().toString();
    const auto result = acquireWiaImage(id, quintptr(window()->winId()));
    scanning_ = false;
    detail_ = result.error;
    message_ = !result.error.isEmpty() ? "Scanning failed. %1" : result.pages.isEmpty() ? "Scan cancelled." : "";
    updateControls();
    emit scanStopped();
    if (!result.pages.isEmpty()) {
        QSettings().setValue(QStringLiteral("wiaScanner"), id);
        emit pagesReady(result.pages);
    }
}

} // namespace pasiu
