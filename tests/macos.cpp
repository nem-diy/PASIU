#include "nativeprinter.hpp"
#include "directprint.hpp"
#include "systemscanpanel.hpp"
#include "scanpages.hpp"
#include <QBuffer>
#include "window.hpp"
#include <QComboBox>
#include <QImageReader>
#include <QPushButton>
#include <QTest>

using namespace pasiu;

class MacTests : public QObject {
    Q_OBJECT
private slots:
    void printers()
    {
        const auto queue = nativePrinterUrl(QStringLiteral("Zdjęcia #1"));
        QCOMPARE(nativePrinterName(printerAddress(queue.toString(QUrl::FullyEncoded))), QStringLiteral("Zdjęcia #1"));
        QVERIFY(!printerAddress(QStringLiteral("macprint://elsewhere/queue")).isValid());
        NativeQueue usb{QStringLiteral("Photo"), QStringLiteral("usb://Example/Scanner")};
        QVERIFY(usb.isUsb());
        for (const auto &device : nativePrinterQueues()) QCOMPARE(nativePrinterName(nativePrinterUrl(device.name)), device.name);
    }
    void feederPages()
    {
        QImageReader feeder(QStringLiteral(":/tests/feeder.tiff"));
        QList<QImage> pages;
        QVERIFY(appendScanPages(feeder, pages).isEmpty());
        QCOMPARE(pages.size(), 2);
        QBuffer invalid;
        invalid.setData("invalid scan");
        invalid.open(QIODevice::ReadOnly);
        QImageReader damaged(&invalid);
        QVERIFY(!appendScanPages(damaged, pages).isEmpty());
        QCOMPARE(pages.size(), 2);
    }
    void scanner()
    {
        Language language(false);
        Window editor(language);
        auto *panel = editor.findChild<SystemScanPanel *>();
        QVERIFY(panel);
        panel->activate(false);
        QVERIFY(panel->findChild<QPushButton *>(QStringLiteral("refreshScanners")));
        QImage photo(20, 10, QImage::Format_RGB32);
        photo.fill(Qt::red);
        panel->pagesReady({photo, photo});
        QCOMPARE(editor.findChild<QComboBox *>(QStringLiteral("collagePhotos"))->count(), 2);
    }
};
QTEST_MAIN(MacTests)
#include "macos.moc"
