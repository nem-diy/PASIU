#include "mdns.hpp"
#include "nativeprinter.hpp"
#include "windows/wia.hpp"
#include "window.hpp"
#include "export.hpp"
#include "systemscanpanel.hpp"
#include "usb.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QImageReader>
#include <QImageWriter>
#include <QLabel>
#include <QPrinterInfo>
#include <QPushButton>
#include <QSslSocket>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>

using namespace pasiu;

namespace {
QByteArray wire(const QList<QByteArray> &labels)
{
    QByteArray value;
    for (const auto &label : labels) { value += char(label.size()); value += label; }
    return value + '\0';
}
void word(QByteArray &bytes, quint16 number)
{
    bytes += char(number >> 8);
    bytes += char(number);
}
void record(QByteArray &packet, const QByteArray &owner, quint16 type, const QByteArray &data)
{
    packet += owner;
    word(packet, type);
    word(packet, 1);
    packet.append("\0\0\0\x78", 4);
    word(packet, data.size());
    packet += data;
}
}

class WindowsTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void portablePlugins();
    void printerQueues();
    void discoveryPackets();
    void fileExport();
    void scannerPanel();
    void feederPages();
    void usbDevices();
private:
    QTemporaryDir settings_;
};

void WindowsTests::initTestCase()
{
    QCoreApplication::setOrganizationName(QStringLiteral("PasiuTests"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings_.path());
}

void WindowsTests::portablePlugins()
{
    const auto read = QImageReader::supportedImageFormats();
    for (const QByteArray format : {"png", "jpeg", "svg", "webp", "tiff"}) QVERIFY2(read.contains(format), format.constData());
    QVERIFY(QImageWriter::supportedImageFormats().contains("jpeg"));
    QVERIFY(!QIcon(QStringLiteral(":/assets/breeze-icons/printer.svg")).pixmap(32).isNull());
    QVERIFY(QSslSocket::supportsSsl());
    QVERIFY(QFile::exists(QStringLiteral(":/translations/qtbase_pl.qm")));
}

void WindowsTests::printerQueues()
{
    const QString name = QStringLiteral("\\\\server\\Zdjęcia A4 #1 100%");
    const auto address = nativePrinterUrl(name);
    QCOMPARE(nativePrinterName(printerAddress(address.toString(QUrl::FullyEncoded))), name);
    QVERIFY(printerAddress(QStringLiteral("winspool://other/Queue")).isEmpty());
    QVERIFY(nativePrinterName(QUrl(QStringLiteral("winspool://localhost/%00"))).isEmpty());
    Printer info;
    QVERIFY(!readNativePrinter(nativePrinterUrl(QStringLiteral("PASIU missing queue 2748")), info).isEmpty());
    NativeQueue sample;
    sample.port = QStringLiteral("IP_192.0.2.1, USB002");
    QVERIFY(sample.isUsb());
    sample.port = QStringLiteral("DOT4_001");
    QVERIFY(sample.isUsb());
    sample.port = QStringLiteral("USB-room");
    QVERIFY(!sample.isUsb());
    const QString file = qEnvironmentVariable("PASIU_TEST_PRINT_FILE");
    bool testedFileQueue = false;
    for (const auto &queue : nativePrinterQueues()) {
        QCOMPARE(nativePrinterName(nativePrinterUrl(queue.name)), queue.name);
        if (file.isEmpty() || queue.name != QStringLiteral("Pasiu QA File")) continue;
        QVERIFY2(readNativePrinter(nativePrinterUrl(queue.name), info).isEmpty(), qPrintable(queue.name));
        QCOMPARE(info.name, queue.name);
        QVERIFY(!info.media.isEmpty());
        QCOMPARE(QDir::fromNativeSeparators(queue.port), QDir::fromNativeSeparators(file));
        QVERIFY(QFileInfo(file).isAbsolute() && !QFileInfo::exists(file));
        const Media media = info.media.first();
        Layout layout;
        layout.paperMm = media.sizeMm;
        layout.marginsMm = media.marginsMm;
        layout.dpi = 72;
        layout.poster = true;
        layout.imageMm = QRectF(0, 0, layout.printableOnSheet().width() + 10, 40);
        QCOMPARE(layout.grid(), QSize(2, 1));
        QImage image(100, 20, QImage::Format_RGB32);
        image.fill(Qt::red);
        const auto error = printNativeSheets(info, media, layout, image);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(file).size() > 100, 15000);
        testedFileQueue = true;
    }
    QVERIFY(file.isEmpty() || testedFileQueue);
}

void WindowsTests::discoveryPackets()
{
    MdnsBrowse search(true, 42);
    QCOMPARE(search.questions().size(), 2);
    const QByteArray type = wire({"_uscan", "_tcp", "local"});
    const QByteArray instance = wire({"Biuro.1", "_uscan", "_tcp", "local"});
    const QByteArray host = wire({"scanner", "local"});
    QByteArray packet(12, '\0'); packet[1] = 42; packet[2] = char(0x84); packet[7] = 4;
    QByteArray srv(4, '\0'); word(srv, 8080); srv += host;
    record(packet, type, 12, QByteArray("\x07" "Biuro.1", 8) + QByteArray::fromHex("c00c"));
    record(packet, instance, 33, srv);
    record(packet, instance, 16, QByteArray("\x09" "rs=desk/a", 10));
    record(packet, host, 1, QByteArray::fromHex("c0000201"));
    search.receive(packet);
    const auto devices = search.devices(1);
    QCOMPARE(devices.size(), 1);
    QCOMPARE(devices.first().name, QStringLiteral("Biuro.1"));
    QCOMPARE(devices.first().url, QUrl(QStringLiteral("http://192.0.2.1:8080/desk/a")));
    MdnsBrowse partial(true, 42);
    partial.questions();
    for (qsizetype length = 0; length < packet.size(); ++length) partial.receive(packet.left(length));
    QVERIFY(partial.devices(1).isEmpty());
    packet[1] = 15; partial.receive(packet);
    QVERIFY(partial.devices(1).isEmpty());
}

void WindowsTests::fileExport()
{
    for (const QString name : {QStringLiteral("../foto"), QStringLiteral("dir\\name"), QStringLiteral("NUL.pdf"),
             QStringLiteral("COM¹.txt"), QStringLiteral("name:stream"), QStringLiteral("folder."), QStringLiteral("A?")}) {
        QVERIFY2(!validExportName(name), qPrintable(name));
    }
    QVERIFY(validExportName(QStringLiteral("Zdjęcia - 100%")));
    QTemporaryDir dir;
    const QString base = dir.filePath(QStringLiteral("Zażółć gęślą"));
    QVERIFY(QDir().mkpath(base));
    QImage image(16, 12, QImage::Format_RGB32); image.fill(Qt::green);
    Layout layout; layout.paperMm = {100, 100}; layout.imageMm = {0, 0, 60, 45}; layout.dpi = 72;
    const auto name = QDir(base).filePath(QStringLiteral("żółty.png"));
    QVERIFY(exportLayout(name, ExportFormat::Png, ExportMode::Document, layout, image, false).isEmpty());
    QVERIFY(!QImage(name).isNull());
    QVERIFY(!exportLayout(name, ExportFormat::Png, ExportMode::Document, layout, image, false).isEmpty());
    QVERIFY(exportLayout(name, ExportFormat::Png, ExportMode::Document, layout, image, true).isEmpty());
}

void WindowsTests::usbDevices()
{
    const QString parent = QStringLiteral("USB\\VID_1234&PID_2020\\123");
    const QString child = QStringLiteral("USB\\VID_1234&PID_2020&MI_01\\abcdef");
    QCOMPARE(windowsUsbPort({QStringLiteral("USBPRINT\\station"), child, parent.toLower()}), parent);
    QCOMPARE(windowsUsbPort({child}), child.toUpper());
    QCOMPARE(windowsUsbPort({child, QStringLiteral("USB\\VID_9999&PID_8888\\hub")}), child.toUpper());
    QVERIFY(windowsUsbPort({QStringLiteral("SWD\\PRINTENUM\\network")}).isEmpty());
    QSet<QString> ports;
    for (const auto &device : findUsbDevices()) {
        QVERIFY(device.printer || device.scanner);
        QVERIFY(!device.name.isEmpty());
        QVERIFY(device.port.startsWith(QStringLiteral("USB\\VID_")));
        QVERIFY(!ports.contains(device.port));
        ports.insert(device.port);
    }
}

void WindowsTests::feederPages()
{
    QTemporaryDir dir;
    QImage first(15, 30, QImage::Format_RGB32);
    QImage second(30, 15, QImage::Format_RGB32);
    first.fill(Qt::red);
    second.fill(Qt::green);
    const QString one = dir.filePath(QStringLiteral("pierwsza.png"));
    const QString two = dir.filePath(QStringLiteral("druga.bmp"));
    QVERIFY(first.save(one));
    QVERIFY(second.save(two));
    const auto scan = readWiaPages({one, two});
    QVERIFY2(scan.error.isEmpty(), qPrintable(scan.error));
    QCOMPARE(scan.pages.size(), 2);
    QCOMPARE(scan.pages[0].size(), first.size());
    QCOMPARE(scan.pages[1].pixelColor(0, 0), QColor(Qt::green));
    const auto tiff = readWiaPages({QStringLiteral(":/tests/feeder.tiff")});
    QVERIFY2(tiff.error.isEmpty(), qPrintable(tiff.error));
    QCOMPARE(tiff.pages.size(), 2);
    QCOMPARE(tiff.pages[0].size(), QSize(2, 1));
    QCOMPARE(tiff.pages[1].size(), QSize(1, 2));
    const auto failed = readWiaPages({one, dir.filePath(QStringLiteral("missing"))});
    QVERIFY(!failed.error.isEmpty());
    QVERIFY(failed.pages.isEmpty());
    Language language(false);
    Window window(language);
    auto *panel = window.findChild<SystemScanPanel *>();
    auto *photos = window.findChild<QComboBox *>(QStringLiteral("collagePhotos"));
    panel->pagesReady(scan.pages);
    QCOMPARE(photos->count(), 2);
    QCOMPARE(window.findChild<QComboBox *>(QStringLiteral("collagePreset"))->currentData().toSize(), QSize(1, 2));
    panel->pagesReady({first});
    QCOMPARE(photos->count(), 3);
}

void WindowsTests::scannerPanel()
{
    Language language(false);
    Window window(language);
    window.show();
    auto *tabs = window.findChild<QTabWidget *>();
    tabs->setCurrentWidget(window.findChild<QWidget *>(QStringLiteral("scanTab")));
    auto *refresh = window.findChild<QPushButton *>(QStringLiteral("refreshScanners"));
    QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), 20000);
    const auto result = listWiaScanners();
    auto *list = window.findChild<QComboBox *>(QStringLiteral("systemScanners"));
    QCOMPARE(list->count(), result.scanners.size());
    QVERIFY(!list->count() || window.findChild<QPushButton *>(QStringLiteral("scanSystemPage"))->isEnabled());
    window.findChild<QCheckBox *>(QStringLiteral("advancedScan"))->setChecked(true);
    auto *method = window.findChild<QComboBox *>(QStringLiteral("scanMethod"));
    QCOMPARE(method->count(), 2);
    method->setCurrentIndex(1);
    QVERIFY(window.findChild<QWidget *>(QStringLiteral("scannerAddress"))->isVisible());
}

QTEST_MAIN(WindowsTests)
#include "windows.moc"
