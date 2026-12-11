#include "directprint.hpp"
#include "window.hpp"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QLineEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTabWidget>
#include <QTest>
#include <cstdio>
#include <cstdlib>

using namespace pasiu;

namespace {

#define VERIFY(condition) do { if (!(condition)) { qCritical() << __LINE__ << #condition; std::exit(1); } } while (false)

void verifySuccess(const QString &error)
{
    if (!error.isEmpty()) {
        qCritical().noquote() << error;
        std::exit(1);
    }
}

bool waitFor(const std::function<bool()> &condition)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition() && timer.elapsed() < 6500) {
        QTest::qWait(20);
    }
    return condition();
}

void testDeviceWindow(const QUrl &printer, const QUrl &scanner)
{
    Language language(false);
    Window window(language);
    window.show();
    auto connectDevice = [&window](const QString &objectName, const QUrl &address) {
        auto *field = window.findChild<QLineEdit *>(objectName);
        VERIFY(field);
        field->setText(address.toString());
        QMetaObject::invokeMethod(field, "returnPressed");
    };
    connectDevice(QStringLiteral("printerAddress"), printer);
    auto *dpi = window.findChild<QComboBox *>(QStringLiteral("outputDpi"));
    VERIFY(waitFor([&] { return dpi->currentText() == QStringLiteral("600"); }));
    VERIFY(dpi->count() == 3 && dpi->findText(QStringLiteral("1200")) >= 0);
    auto *tabs = window.findChild<QTabWidget *>();
    tabs->setCurrentWidget(window.findChild<QWidget *>(QStringLiteral("scanTab")));
    auto *advanced = window.findChild<QCheckBox *>(QStringLiteral("advancedScan"));
    auto *method = window.findChild<QComboBox *>(QStringLiteral("scanMethod"));
    VERIFY(advanced && method && !advanced->isChecked() && method->isHidden());
    advanced->setChecked(true);
    method->setCurrentIndex(1);
    VERIFY(window.findChild<QLineEdit *>(QStringLiteral("scannerAddress"))->isVisible());
    connectDevice(QStringLiteral("scannerAddress"), scanner);
    auto *scanDpi = window.findChild<QComboBox *>(QStringLiteral("scanDpi"));
    auto *scanColor = window.findChild<QComboBox *>(QStringLiteral("scanColor"));
    VERIFY(waitFor([&] { return scanDpi->currentText() == QStringLiteral("300"); }));
    VERIFY(scanColor->count() == 2 && scanDpi->count() == 61 && scanDpi->findText(QStringLiteral("355")) >= 0);
    scanColor->setCurrentIndex(1);
    VERIFY(scanDpi->count() == 2 && scanDpi->findText(QStringLiteral("355")) < 0);
    VERIFY(scanDpi->currentText() == QStringLiteral("300"));
    auto *scan = window.findChild<QPushButton *>(QStringLiteral("scanNetworkPage"));
    VERIFY(scan && scan->isVisible() && scan->isEnabled());
    scan->click();
    auto *width = window.findChild<QDoubleSpinBox *>(QStringLiteral("imageWidth"));
    VERIFY(waitFor([&] { return width->isEnabled(); }));
    auto *height = window.findChild<QDoubleSpinBox *>(QStringLiteral("imageHeight"));
    auto *rotate = window.findChild<QAction *>(QStringLiteral("rotatePhotoLeft"));
    VERIFY(height && rotate && rotate->isEnabled());
    width->setValue(70);
    const QSizeF scanSize(width->value(), height->value());
    rotate->trigger();
    VERIFY(QSizeF(width->value(), height->value()) == scanSize.transposed());
    VERIFY(window.findChild<QComboBox *>(QStringLiteral("layoutPrinter"))->currentData().toUrl() == printer);
}

#ifdef Q_OS_LINUX
void testLayoutDestination(const QUrl &server)
{
    QUrl offline = server;
    offline.setHost(QStringLiteral("localhost"));
    offline.setPath(QStringLiteral("/classes/remote"));
    QSettings().setValue(QStringLiteral("printer"), offline.toString());

    Language language(false);
    Window window(language);
    window.show();
    auto *destination = window.findChild<QComboBox *>(QStringLiteral("layoutPrinter"));
    auto *dpi = window.findChild<QComboBox *>(QStringLiteral("outputDpi"));
    auto *print = window.findChild<QPushButton *>(QStringLiteral("layoutPrint"));
    VERIFY(destination && dpi && print && print->isVisible() && !print->isEnabled());
    VERIFY(waitFor([&] {
        return destination->currentData().toUrl().path() == QStringLiteral("/printers/office")
            && dpi->currentText() == QStringLiteral("600");
    }));

    auto *tabs = window.findChild<QTabWidget *>();
    auto *length = window.findChild<QDoubleSpinBox *>(QStringLiteral("calibrationLength"));
    auto *horizontal = window.findChild<QDoubleSpinBox *>(QStringLiteral("calibrationX"));
    auto *vertical = window.findChild<QDoubleSpinBox *>(QStringLiteral("calibrationY"));
    auto *sample = window.findChild<QPushButton *>(QStringLiteral("printCalibration"));
    auto *save = window.findChild<QPushButton *>(QStringLiteral("saveCalibration"));
    VERIFY(tabs && length && horizontal && vertical && sample && save);
    VERIFY(tabs->tabText(1) == QStringLiteral("Scan") && tabs->tabText(3) == QStringLiteral("Calibration"));
    tabs->setCurrentIndex(3);
    VERIFY(sample->isVisible() && sample->isEnabled() && length->value() == 100);
    VERIFY(length->maximum() < 210 && length->maximum() >= 100);
    auto *paper = window.findChild<QComboBox *>(QStringLiteral("paperSize"));
    auto *calibrationPaper = window.findChild<QComboBox *>(QStringLiteral("calibrationPaper"));
    auto *saved = window.findChild<QComboBox *>(QStringLiteral("savedCalibrations"));
    auto *remove = window.findChild<QPushButton *>(QStringLiteral("deleteCalibration"));
    VERIFY(paper && calibrationPaper && saved && remove);
    VERIFY(calibrationPaper->count() == 2 && !remove->isEnabled());
    VERIFY(save->text() == QStringLiteral("Save measurements"));
    const int first = calibrationPaper->currentIndex();
    calibrationPaper->setCurrentIndex(1 - first);
    calibrationPaper->activated(1 - first);
    VERIFY(paper->currentIndex() == calibrationPaper->currentData().toInt());
    horizontal->setValue(104);
    save->click();
    VERIFY(saved->count() == 1 && remove->isEnabled());
    VERIFY(!saved->currentText().contains(QStringLiteral("600 DPI")));
    VERIFY(saved->currentData(Qt::ToolTipRole).toString().startsWith(saved->currentText() + QStringLiteral(" · 600 DPI")));
    const QString otherKey = saved->currentData().toString();
    paper->setCurrentIndex(calibrationPaper->itemData(first).toInt());
    VERIFY(calibrationPaper->currentIndex() == first && horizontal->value() == 100);
    length->setValue(80);
    horizontal->setValue(82);
    vertical->setValue(81);
    save->click();
    VERIFY(saved->count() == 2);
    const QString activeKey = saved->currentData().toString();
    saved->setCurrentIndex(saved->findData(otherKey));
    VERIFY(length->value() == 100 && horizontal->value() == 104 && vertical->value() == 100);
    VERIFY(save->isEnabled() && save->text() == QStringLiteral("Update measurements"));
    VERIFY(!sample->isEnabled());
    horizontal->setValue(102.5);
    vertical->setValue(101);
    save->click();
    VERIFY(saved->count() == 2 && saved->currentData().toString() == otherKey);
    saved->setCurrentIndex(saved->findData(activeKey));
    VERIFY(sample->isEnabled() && length->value() == 80 && horizontal->value() == 82 && vertical->value() == 81);
    saved->setCurrentIndex(saved->findData(otherKey));
    VERIFY(horizontal->value() == 102.5 && vertical->value() == 101);
    remove->click();
    VERIFY(saved->count() == 1 && saved->findData(otherKey) == -1 && horizontal->value() == 82);
    sample->click();
    VERIFY(waitFor([&] { return sample->isEnabled(); }));
    tabs->setCurrentIndex(0);
    QTemporaryDir directory;
    const QString file = directory.filePath(QStringLiteral("photo.png"));
    QImage photo(80, 60, QImage::Format_RGB32);
    photo.fill(Qt::cyan);
    VERIFY(photo.save(file));
    window.openImage(file);
    VERIFY(print->isEnabled());
    auto *quality = window.findChild<QComboBox *>(QStringLiteral("printQuality"));
    VERIFY(quality && quality->isVisible() && quality->count() == 3 && quality->currentData().toInt() == 4);
    quality->setCurrentIndex(quality->findData(5));
    VERIFY(length->value() == 100 && horizontal->value() == 100 && vertical->value() == 100);
    quality->setCurrentIndex(quality->findData(4));
    VERIFY(length->value() == 80 && horizontal->value() == 82 && vertical->value() == 81);
    remove->click();
    VERIFY(saved->count() == 0 && !remove->isEnabled());
    VERIFY(horizontal->value() == 100 && vertical->value() == 100);
    quality->setCurrentIndex(quality->findData(5));
    print->click();
    VERIFY(waitFor([&] { return print->isEnabled(); }));

    auto *connections = window.findChild<QPushButton *>(QStringLiteral("printerSettings"));
    VERIFY(connections && connections->isVisible());
    connections->click();
    VERIFY(!print->isVisible());
    auto *address = window.findChild<QLineEdit *>(QStringLiteral("printerAddress"));
    VERIFY(address && address->isVisible());

    Window edited(language);
    auto *editedDpi = edited.findChild<QComboBox *>(QStringLiteral("outputDpi"));
    auto *editedAddress = edited.findChild<QLineEdit *>(QStringLiteral("printerAddress"));
    VERIFY(editedDpi && editedAddress);
    editedDpi->setEditText(QStringLiteral("100"));
    VERIFY(waitFor([&] { return QUrl(editedAddress->text()).path() == QStringLiteral("/printers/office"); }));
    VERIFY(editedDpi->currentText() == QStringLiteral("100"));
}
#endif

void testIpp(const QUrl &uri, Layout &layout, const QImage &photo)
{
    IppClient client;
    Printer printer;
    bool jobAccepted = false;
    bool usbQueueFound = false;
    bool networkQueueFound = false;
    bool queuesFinished = false;
    QObject::connect(&client, &IppClient::failed, &client, [](const QString &error) { verifySuccess(error); });
    QObject::connect(&client, &IppClient::printerReady, &client, [&](const Printer &device) { printer = device; });
    QObject::connect(&client, &IppClient::jobAccepted, &client, [&](const QString &) { jobAccepted = true; });
    QObject::connect(&client, &IppClient::localQueueFound, &client, [&](const QString &name, const QUrl &queue, bool usb, bool isDefault) {
        VERIFY(queue.host() == QStringLiteral("localhost") && queue.port() == uri.port());
        if (name == QStringLiteral("Office USB")) {
            VERIFY(isDefault && usb && queue.path() == QStringLiteral("/printers/office"));
            usbQueueFound = true;
        } else if (name == QStringLiteral("Remote queue")) {
            VERIFY(!isDefault && !usb && queue.path() == QStringLiteral("/classes/remote"));
            networkQueueFound = true;
        } else {
            VERIFY(false);
        }
    });
    QObject::connect(&client, &IppClient::localQueuesFinished, &client, [&](bool available) { queuesFinished = available; });

    client.findLocalQueues(uri.port());
    VERIFY(waitFor([&] { return queuesFinished; }));
    VERIFY(usbQueueFound && networkQueueFound);
    client.connectPrinter(uri);
    VERIFY(waitFor([&] { return !printer.uri.isEmpty(); }));
    VERIFY(printer.mediaByKeyword && printer.defaultResolution == QSize(600, 600));
    VERIFY(printer.media.first().marginsMm == QMarginsF(3, 5, 4.4, 5));
    auto temp = std::make_shared<QTemporaryDir>();
    VERIFY(temp->isValid());
    QFile spool(temp->filePath(QStringLiteral("print.ipp")));
    VERIFY(spool.open(QIODevice::WriteOnly));
    verifySuccess(preparePrint(spool, printer, printer.media.first(), layout, photo, 123));
    spool.close();
    client.send(printer, 123, temp);
    VERIFY(waitFor([&] { return jobAccepted; }));
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("PasiuTest"));
    QApplication::setApplicationName(QStringLiteral("pasiu"));
    const auto arguments = app.arguments();
    VERIFY(arguments.size() == 4);
    QTemporaryDir settings;
    VERIFY(settings.isValid());
    qputenv("SANE_CONFIG_DIR", settings.path().toUtf8());
    QFile saneConfig(settings.filePath(QStringLiteral("dll.conf")));
    VERIFY(saneConfig.open(QIODevice::WriteOnly));
    saneConfig.close();
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    const QString host = QStringLiteral("127.0.0.1:");
    const QUrl printer = printerAddress(QStringLiteral("ipp://") + host + arguments[1] + QStringLiteral("/ipp/print"));
    const QUrl scanner = scannerAddress(QStringLiteral("http://") + host + arguments[1] + QStringLiteral("/eSCL"));
    const QUrl raw = printerAddress(QStringLiteral("raw://") + host + arguments[2]);
    const QUrl lpd = printerAddress(QStringLiteral("lpd://") + host + arguments[3] + QStringLiteral("/office"));
#ifdef Q_OS_LINUX
    qputenv("IPP_PORT", arguments[1].toLatin1());
    testLayoutDestination(printer);
#endif
    testDeviceWindow(printer, scanner);
    QImage photo(250, 125, QImage::Format_RGB32);
    photo.fill(QColor(200, 50, 150));
    Layout layout;
    layout.imageMm = {0, 0, 80, 40};
    layout.dpi = 600;
    layout.grayscale = true;
    testIpp(printer, layout, photo);
    layout.dpi = 110;
    verifySuccess(sendDirectPrint(raw, DirectFormat::Pdf, layout, photo));
    verifySuccess(sendDirectPrint(lpd, DirectFormat::PostScript, layout, photo));
    std::puts("IPP, CUPS, eSCL, RAW and LPD tests passed");
}
