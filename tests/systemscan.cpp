#include "systemscanpanel.hpp"
#include "window.hpp"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>

using namespace pasiu;

class SystemScanTests final : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void noSystemScanner();
    void virtualScanner();
    void emptyListAndCancel();
private:
    QTemporaryDir config_;
};

void SystemScanTests::initTestCase()
{
    QVERIFY(config_.isValid());
    QCoreApplication::setOrganizationName(QStringLiteral("PasiuTests"));
    QCoreApplication::setApplicationName(QStringLiteral("systemscan"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config_.path());
    qputenv("SANE_CONFIG_DIR", QFile::encodeName(config_.path()));
    QFile file(config_.filePath(QStringLiteral("dll.conf")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write("test\n"), 5);
}

void SystemScanTests::noSystemScanner()
{
    const auto original = qgetenv("PATH");
    const auto restore = qScopeGuard([&] { qputenv("PATH", original); });
    qputenv("PATH", QFile::encodeName(config_.path()));
    Language lang(false);
    Window window(lang);
    window.show();
    for (auto *action : window.findChildren<QAction *>()) {
        if (action->text() == QStringLiteral("Scan…")) {
            action->trigger();
            break;
        }
    }
    auto *system = window.findChild<SystemScanPanel *>();
    auto *tabs = window.findChild<QTabWidget *>();
    QCOMPARE(tabs->currentWidget()->objectName(), QStringLiteral("scanTab"));
    auto *advanced = window.findChild<QCheckBox *>(QStringLiteral("advancedScan"));
    auto *method = window.findChild<QComboBox *>(QStringLiteral("scanMethod"));
    auto *manual = window.findChild<QLineEdit *>(QStringLiteral("manualSaneDevice"));
    auto *network = window.findChild<QLineEdit *>(QStringLiteral("scannerAddress"));
    QVERIFY(system->isVisible() && method->isHidden() && !advanced->isChecked());
    QVERIFY(!network->isVisible() && !manual->isVisible());
    QVERIFY(system->findChild<QLabel *>(QStringLiteral("systemScanStatus"))->text().contains("scanimage"));
    advanced->setChecked(true);
    QVERIFY(method->isVisible());
    method->setCurrentIndex(1);
    QVERIFY(!system->isVisible() && network->isVisible());
    QVERIFY(!window.findChild<QComboBox *>(QStringLiteral("scanDpi"))->isVisible());
    method->setCurrentIndex(2);
    QVERIFY(system->isVisible() && manual->isVisible() && !network->isVisible());
    advanced->setChecked(false);
    QVERIFY(!manual->isVisible() && !network->isVisible() && method->isHidden());
}

void SystemScanTests::virtualScanner()
{
    const QString frontend = QStandardPaths::findExecutable(QStringLiteral("scanimage"));
    if (frontend.isEmpty()) {
        QSKIP("scanimage is unavailable");
    }
    QProcess test;
    test.start(frontend, {QStringLiteral("-f"), QStringLiteral("%d%n")});
    QVERIFY(test.waitForFinished(5000));
    if (!test.readAllStandardOutput().split('\n').contains("test:0")) {
        QSKIP("The optional SANE virtual test backend is unavailable");
    }
    Language lang(false);
    Window window(lang);
    window.show();
    auto *tabs = window.findChild<QTabWidget *>();
    auto *tab = window.findChild<QWidget *>(QStringLiteral("scanTab"));
    auto *panel = window.findChild<SystemScanPanel *>();
    auto *devices = panel->findChild<QComboBox *>(QStringLiteral("systemScanners"));
    auto *dpi = panel->findChild<QComboBox *>(QStringLiteral("systemScanDpi"));
    auto *mode = panel->findChild<QComboBox *>(QStringLiteral("systemScanColor"));
    auto *area = panel->findChild<QComboBox *>(QStringLiteral("systemScanArea"));
    auto *scan = panel->findChild<QPushButton *>(QStringLiteral("scanSystemPage"));
    QSettings().setValue(QStringLiteral("systemScanner"), QStringLiteral("test:1"));
    tabs->setCurrentWidget(tab);
    QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), 7000);
    QCOMPARE(devices->currentData().toString(), QStringLiteral("test:1"));
    QCOMPARE(dpi->currentText(), QStringLiteral("300"));
    QVERIFY(devices->isVisible() && devices->count() >= 2 && mode->findData(QStringLiteral("Color")) >= 0);
    const int color = mode->findData(QStringLiteral("Color"));
    mode->setCurrentIndex(color);
    QVERIFY(QMetaObject::invokeMethod(mode, "activated", Q_ARG(int, color)));
    QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), 7000);
    QCOMPARE(mode->currentData().toString(), QStringLiteral("Color"));
    dpi->setEditText(QStringLiteral("2500"));
    QVERIFY(!scan->isEnabled());
    dpi->setEditText(QStringLiteral("100"));
    area->setCurrentIndex(area->count() - 1);
    auto *width = panel->findChild<QDoubleSpinBox *>(QStringLiteral("systemScanWidth"));
    auto *height = panel->findChild<QDoubleSpinBox *>(QStringLiteral("systemScanHeight"));
    QVERIFY(width->isVisible() && height->isVisible());
    width->setValue(50);
    height->setValue(20);
    QSignalSpy images(panel, &SystemScanPanel::imageReady);
    QVERIFY(scan->isEnabled());
    QTest::mouseClick(scan, Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(images.count(), 1, 7000);
    const QImage image = images.first().first().value<QImage>();
    QVERIFY(image.width() >= 195 && image.width() <= 198);
    QVERIFY(image.height() >= 77 && image.height() <= 80);
    QCOMPARE(tabs->currentIndex(), 0);
    auto *imageWidth = window.findChild<QDoubleSpinBox *>(QStringLiteral("imageWidth"));
    auto *imageHeight = window.findChild<QDoubleSpinBox *>(QStringLiteral("imageHeight"));
    auto *rotate = window.findChild<QAction *>(QStringLiteral("rotatePhotoRight"));
    QVERIFY(rotate->isEnabled() && imageWidth->isEnabled());
    imageWidth->setValue(50);
    const QSizeF scanSize(imageWidth->value(), imageHeight->value());
    rotate->trigger();
    QCOMPARE(QSizeF(imageWidth->value(), imageHeight->value()), scanSize.transposed());

    auto *collage = window.findChild<QCheckBox *>(QStringLiteral("collageMode"));
    collage->setChecked(true);
    tabs->setCurrentWidget(tab);
    window.findChild<QCheckBox *>(QStringLiteral("advancedScan"))->setChecked(true);
    window.findChild<QComboBox *>(QStringLiteral("scanMethod"))->setCurrentIndex(2);
    auto *manual = panel->findChild<QLineEdit *>(QStringLiteral("manualSaneDevice"));
    manual->setText(QStringLiteral("test:0"));
    QMetaObject::invokeMethod(manual, "returnPressed");
    QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), 7000);
    QCOMPARE(QSettings().value(QStringLiteral("manualSaneDevice")).toString(), QStringLiteral("test:0"));
    dpi->setEditText(QStringLiteral("75"));
    scan->click();
    QTRY_COMPARE_WITH_TIMEOUT(images.count(), 2, 7000);
    auto *photos = window.findChild<QComboBox *>(QStringLiteral("collagePhotos"));
    QCOMPARE(photos->count(), 2);
    QCOMPARE(photos->currentIndex(), 1);
    const QSize thumbnailSize = photos->itemIcon(1).actualSize({32, 32});
    rotate->trigger();
    QCOMPARE(photos->itemIcon(1).actualSize({32, 32}), thumbnailSize.transposed());
    QCOMPARE(QSizeF(imageWidth->value(), imageHeight->value()), scanSize.transposed());
    QCOMPARE(tabs->currentIndex(), 0);
}

void SystemScanTests::emptyListAndCancel()
{
    QTemporaryDir tools;
    QVERIFY(tools.isValid());
    QFile script(tools.filePath(QStringLiteral("scanimage")));
    QVERIFY(script.open(QIODevice::WriteOnly));
    const QByteArray stub =
        "#!/bin/sh\n"
        "case \"$1\" in\n"
        "  -f) if [ -f \"$SANE_CONFIG_DIR/found\" ]; then printf 'usb:test\\tTest\\tScanner\\tUSB\\n'; fi;;\n"
        "  *) case \" $* \" in *' -A '*) exit 0;; *) exec /usr/bin/sleep 10;; esac;;\n"
        "esac\n";
    QCOMPARE(script.write(stub), stub.size());
    script.close();
    QVERIFY(script.setPermissions(QFileDevice::ExeOwner | QFileDevice::ReadOwner | QFileDevice::WriteOwner));
    const auto original = qgetenv("PATH");
    const auto restore = qScopeGuard([&] { qputenv("PATH", original); });
    qputenv("PATH", QFile::encodeName(tools.path()));
    SystemScanPanel panel;
    panel.show();
    panel.activate(false);
    auto *status = panel.findChild<QLabel *>(QStringLiteral("systemScanStatus"));
    auto *scan = panel.findChild<QPushButton *>(QStringLiteral("scanSystemPage"));
    QTRY_VERIFY(status->text().startsWith("No system scanners"));
    QVERIFY(!scan->isEnabled());
    QFile flag(config_.filePath(QStringLiteral("found")));
    QVERIFY(flag.open(QIODevice::WriteOnly));
    flag.close();
    panel.findChild<QPushButton *>(QStringLiteral("refreshScanners"))->click();
    QTRY_VERIFY(scan->isEnabled());
    QSignalSpy stopped(&panel, &SystemScanPanel::scanStopped);
    QSignalSpy images(&panel, &SystemScanPanel::imageReady);
    scan->click();
    QVERIFY(panel.isScanning());
    for (auto *button : panel.findChildren<QPushButton *>()) {
        if (button->text() == QStringLiteral("Cancel scan")) {
            QVERIFY(button->isVisible());
            button->click();
            break;
        }
    }
    QCOMPARE(stopped.count(), 1);
    QCOMPARE(images.count(), 0);
    QVERIFY(!panel.isScanning() && scan->isEnabled());
    QCOMPARE(status->text(), QStringLiteral("Scan cancelled."));
}

QTEST_MAIN(SystemScanTests)
#include "systemscan.moc"
