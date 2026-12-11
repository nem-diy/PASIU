#import <AppKit/AppKit.h>
#import <ImageCaptureCore/ImageCaptureCore.h>
#import <Quartz/Quartz.h>

#include "systemscanpanel.hpp"
#include "language.hpp"
#include "scanpages.hpp"
#include <QBuffer>
#include <QComboBox>
#include <QGroupBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QImageReader>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWindow>

@interface PasiuScanDelegate : NSObject <ICDeviceBrowserDelegate, IKScannerDeviceViewDelegate>
@property (nonatomic, copy) void (^devicesChanged)(void);
@property (nonatomic, copy) void (^received)(NSURL *, NSData *, NSError *);
@end

@implementation PasiuScanDelegate
- (void)deviceBrowser:(ICDeviceBrowser *)browser didAddDevice:(ICDevice *)device moreComing:(BOOL)more
{
    if (!more && self.devicesChanged) self.devicesChanged();
}
- (void)deviceBrowser:(ICDeviceBrowser *)browser didRemoveDevice:(ICDevice *)device moreGoing:(BOOL)more
{
    if (!more && self.devicesChanged) self.devicesChanged();
}
- (void)scannerDeviceView:(IKScannerDeviceView *)view didScanToURL:(NSURL *)url fileData:(NSData *)data error:(NSError *)error
{
    if (self.received) self.received(url, data, error);
}
- (void)scannerDeviceView:(IKScannerDeviceView *)view didEncounterError:(NSError *)error
{
    if (self.received) self.received(nil, nil, error);
}
@end

namespace pasiu {

class SystemScanPanel::MacScanner {
public:
    ICDeviceBrowser *browser = [[ICDeviceBrowser alloc] init];
    PasiuScanDelegate *delegate = [[PasiuScanDelegate alloc] init];
    bool started = false;
};

SystemScanPanel::SystemScanPanel(QWidget *parent) : QWidget(parent), mac_(std::make_unique<MacScanner>())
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
    status_->setWordWrap(true);
    status_->setTextFormat(Qt::PlainText);
    for (QWidget *widget : QList<QWidget *>{devices_, refresh_, status_, scan_}) layout->addWidget(widget);
    mac_->browser.delegate = mac_->delegate;
    mac_->browser.browsedDeviceTypeMask = static_cast<ICDeviceTypeMask>(int(ICDeviceTypeMaskScanner) | int(ICDeviceLocationTypeMaskLocal)
        | int(ICDeviceLocationTypeMaskShared) | int(ICDeviceLocationTypeMaskBonjour));
    mac_->delegate.devicesChanged = ^{ refreshList(); };
    connect(refresh_, &QPushButton::clicked, this, [this] {
        if (mac_->started) [mac_->browser stop];
        mac_->started = false;
        activate(false);
    });
    connect(scan_, &QPushButton::clicked, this, &SystemScanPanel::scan);
    retranslate();
}

SystemScanPanel::~SystemScanPanel()
{
    mac_->delegate.devicesChanged = nil;
    mac_->browser.delegate = nil;
    if (mac_->started) [mac_->browser stop];
}

void SystemScanPanel::activate(bool)
{
    if (!mac_->started) {
        mac_->started = true;
        [mac_->browser start];
    }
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
    scan_->setToolTip(text("Choose the resolution and scan area in Image Capture."));
    refreshList();
}

void SystemScanPanel::refreshList()
{
    const QString selected = devices_->currentData().toString();
    const auto preferred = selected.isEmpty() ? QSettings().value(QStringLiteral("icaScanner")).toString() : selected;
    const QSignalBlocker block(devices_);
    devices_->clear();
    for (ICDevice *device in mac_->browser.devices) {
        if ([device isKindOfClass:ICScannerDevice.class] && device.UUIDString.length) {
            devices_->addItem(QString::fromNSString(device.name ?: device.UUIDString), QString::fromNSString(device.UUIDString));
        }
    }
    if (devices_->count()) devices_->setCurrentIndex(std::max(0, devices_->findData(preferred)));
    scan_->setEnabled(!scanning_ && devices_->count() > 0);
    status_->setText(devices_->count() ? QString() : text("No system scanners found. Connect a scanner or use the network options."));
    emit devicesChanged();
}

QStringList SystemScanPanel::usbScannerLabels() const
{
    QStringList names;
    for (ICDevice *device in mac_->browser.devices) {
        if ([device isKindOfClass:ICScannerDevice.class] && [device.transportType isEqual:ICTransportTypeUSB]) {
            names.append(QStringLiteral("%1 · %2").arg(QString::fromNSString(device.name ?: device.UUIDString), text("Scanner")));
        }
    }
    return names;
}

void SystemScanPanel::scan()
{
    const QString id = devices_->currentData().toString();
    ICScannerDevice *scanner = nil;
    for (ICDevice *device in mac_->browser.devices) {
        if ([device isKindOfClass:ICScannerDevice.class] && QString::fromNSString(device.UUIDString) == id) scanner = (ICScannerDevice *)device;
    }
    if (!scanner || scanning_) return;
    QDialog dialog(this);
    dialog.setWindowTitle(text("Scan…"));
    dialog.resize(780, 560);
    auto *view = [[IKScannerDeviceView alloc] initWithFrame:NSMakeRect(0, 0, 760, 500)];
    view.transferMode = IKScannerDeviceViewTransferModeMemoryBased;
    view.displaysDownloadsDirectoryControl = NO;
    view.displaysPostProcessApplicationControl = NO;
    view.mode = IKScannerDeviceViewDisplayModeAdvanced;
    auto *nativeWindow = QWindow::fromWinId(reinterpret_cast<WId>((__bridge void *)view));
    if (!nativeWindow) { status_->setText(text("Scanning failed. %1").arg(QStringLiteral("Image Capture"))); return; }
    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(QWidget::createWindowContainer(nativeWindow, &dialog), 1);
    auto *message = new QLabel;
    message->setTextFormat(Qt::PlainText);
    message->setWordWrap(true);
    layout->addWidget(message);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    buttons->button(QDialogButtonBox::Close)->setText(text("Finish scanning"));
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::accept);
    layout->addWidget(buttons);
    QList<QImage> pages;
    auto append = [&](NSURL *url, NSData *data, NSError *error) {
        if (error) { message->setText(QString::fromNSString(error.localizedDescription)); return; }
        QImageReader reader;
        QBuffer buffer;
        if (data.length) {
            buffer.setData(QByteArray::fromRawNSData(data));
            buffer.open(QIODevice::ReadOnly);
            reader.setDevice(&buffer);
        } else if (url.fileURL && url.path.length) {
            reader.setFileName(QString::fromNSString(url.path));
        } else {
            return;
        }
        const auto errorText = appendScanPages(reader, pages);
        if (!errorText.isEmpty()) { message->setText(errorText); return; }
        message->setText(text("Scanned pages: %1").arg(pages.size()));
    };
    mac_->delegate.received = ^(NSURL *url, NSData *data, NSError *error) { append(url, data, error); };
    view.delegate = mac_->delegate;
    view.scannerDevice = scanner;
    scanning_ = true;
    emit scanStarted();
    dialog.exec();
    view.delegate = nil;
    mac_->delegate.received = nil;
    view.scannerDevice = nil;
    scanning_ = false;
    emit scanStopped();
    refreshList();
    if (!pages.isEmpty()) {
        QSettings().setValue(QStringLiteral("icaScanner"), id);
        emit pagesReady(pages);
    }
}

} // namespace pasiu
