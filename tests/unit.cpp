#include "directprint.hpp"
#include "export.hpp"
#include "preview.hpp"
#include "systemscan.hpp"
#include "usb.hpp"
#include "window.hpp"
#include "zip.hpp"

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QGroupBox>
#include <QHostAddress>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QLayout>
#include <QSignalSpy>
#include <QSpinBox>
#include <QSlider>
#include <QRegularExpression>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QtEndian>
#include <QtConcurrentRun>
#include <cmath>
#ifndef Q_OS_WIN
#include <unistd.h>
#endif

using namespace pasiu;

namespace {

QImage photo()
{
    QImage image(1000, 500, QImage::Format_RGB32);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            image.setPixel(x, y, x < 500 ? qRgb(245, 40, y / 2) : qRgb(25, 180, y / 2));
        }
    }
    return image;
}

QByteArray contents(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool writeFile(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    return QDir().mkpath(QFileInfo(file).absolutePath()) && file.open(QIODevice::WriteOnly)
        && file.write(bytes) == bytes.size();
}

qsizetype pdfPageCount(const QByteArray &pdf)
{
    static const QRegularExpression page(QStringLiteral("/Type\\s*/Page\\b"));
    qsizetype count = 0;
    auto matches = page.globalMatch(QString::fromLatin1(pdf));
    while (matches.hasNext()) {
        matches.next();
        ++count;
    }
    return count;
}

Layout posterLayout()
{
    Layout layout;
    layout.paperMm = {100, 100};
    layout.imageMm = {0, 0, 146, 135};
    layout.dpi = 150;
    layout.poster = true;
    return layout;
}

QAction *action(const QList<QAction *> &actions, const QString &title)
{
    for (QAction *item : actions) {
        if (item->text() == title) {
            return item;
        }
    }
    return nullptr;
}

} // namespace

class PasiuTests : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void layoutAndOverlap();
    void centerTiledPhoto();
    void centerPosterWorkflow();
    void scaleFromLineAndSquare();
    void imageAndPdfExport();
    void posterFilesAndArchives();
    void collageGeometry();
    void automaticCollageAndPresets();
    void collageRendering();
    void collageWorkflow();
    void cropRendering();
    void cropWorkflow();
    void editorHistory();
    void photoRotationWorkflow();
    void exportDestinationErrors();
    void systemScannerOptions();
    void zipWriter();
    void printerAddresses();
    void printerAndScannerResolutions();
    void pwgRaster();
    void borderlessPrintScale();
#ifdef Q_OS_LINUX
    void usbDescriptorsAndAdvertisements();
#endif
    void layoutWithoutPrinter();
    void initialPanelWidth_data();
    void initialPanelWidth();
    void printButtonGeometry();
    void fitAfterMarginChange();
    void editorWorkflow();
};

void PasiuTests::initTestCase()
{
    QCoreApplication::setOrganizationName(QStringLiteral("PasiuTests"));
    QApplication::setApplicationDisplayName(QStringLiteral("PASIU"));
}

void PasiuTests::layoutAndOverlap()
{
    QCOMPARE(paperPresets().front().sizeMm, QSizeF(841, 1189));
    QCOMPARE(paperPresets()[4].sizeMm, QSizeF(210, 297));
    QCOMPARE(paperPresets()[10].sizeMm, QSizeF(26, 37));
    Layout layout = posterLayout();
    QCOMPARE(layout.grid(), QSize(2, 2));
    QCOMPARE(layout.printableOnSheet().size(), QSizeF(90, 90));
    QCOMPARE(layout.printableAt(1, 1).topLeft(), QPointF(81, 81));
    QVERIFY(layout.validate(photo()).isEmpty());
    layout.poster = false;
    QVERIFY(!layout.validate(photo()).isEmpty());
    layout.marginsMm = {};
    QCOMPARE(layout.printableOnSheet().size(), QSizeF(100, 100));
    layout.poster = true;
    layout.paperMm = {10, 10};
    layout.imageMm = {0, 0, 5000, 5000};
    QVERIFY(qint64(layout.grid().width()) * layout.grid().height() > MaxSheets);
    QVERIFY(!layout.validate(photo()).isEmpty());
}

void PasiuTests::centerTiledPhoto()
{
    Layout layout;
    layout.paperMm = {210, 297};
    layout.marginsMm = {3, 3, 3, 3};
    layout.imageMm = {47.56, 60.93, 300, 399.95};
    QVERIFY(!layout.centeredPhotoPosition());
    layout.poster = true;
    QCOMPARE(layout.grid(), QSize(2, 2));
    const auto center = layout.centeredPhotoPosition();
    QVERIFY(center);
    QVERIFY(qAbs(center->x() - 43.8) < 1e-8);
    QVERIFY(qAbs(center->y() - 76.475) < 1e-8);
    layout.imageMm.moveTopLeft(*center);
    QCOMPARE(layout.grid(), QSize(2, 2));
    QCOMPARE(layout.centeredPhotoPosition(), center);
    layout.imageMm.moveTopLeft({500, 500});
    QCOMPARE(layout.centeredPhotoPosition(), center);
    layout.overlapPercent = 0;
    layout.imageMm.setSize({300, 100});
    QCOMPARE(*layout.centeredPhotoPosition(), QPointF(54, 95.5));
    layout.poster = false;
    layout.imageMm.setSize({100, 100});
    QCOMPARE(*layout.centeredPhotoPosition(), QPointF(52, 95.5));
}

void PasiuTests::centerPosterWorkflow()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
    Language language(false);
    Window window(language);
    const QString file = directory.filePath(QStringLiteral("photo.png"));
    QVERIFY(photo().save(file));
    window.openImage(file);
    auto *center = window.findChild<QPushButton *>(QStringLiteral("centerPhoto"));
    auto *poster = window.findChild<QCheckBox *>(QStringLiteral("poster"));
    auto *width = window.findChild<QDoubleSpinBox *>(QStringLiteral("imageWidth"));
    auto *left = window.findChild<QDoubleSpinBox *>(QStringLiteral("photoOffsetX"));
    QVERIFY(center && poster && width && left);
    width->setValue(300);
    QCOMPARE(center->text(), QStringLiteral("Center on sheet"));
    QVERIFY(!center->isEnabled());
    poster->setChecked(true);
    QCOMPARE(center->text(), QStringLiteral("Center across sheets"));
    QVERIFY(center->isEnabled());
    center->click();
    QCOMPARE(left->value(), 40.0);
    QCOMPARE(width->value(), 300.0);
    action(window.findChildren<QAction *>(), QStringLiteral("Undo"))->trigger();
    QCOMPARE(left->value(), 0.0);
    poster->setChecked(false);
    QCOMPARE(center->text(), QStringLiteral("Center on sheet"));
}

void PasiuTests::scaleFromLineAndSquare()
{
    const QSize pixels(1000, 500);
    auto line = referenceBetween(ReferenceShape::Line, {0.2, 0.2}, {0.5, 0.8}, pixels);
    QVERIFY(std::abs(line.lengthIn(pixels) - 300 * std::sqrt(2.0)) < 1e-9);
    line.millimeters = 32.1;
    const auto scaled = line.imageSizeMm(pixels);
    QVERIFY(scaled);
    QVERIFY(std::abs(line.lengthIn(*scaled) - 32.1) < 1e-9);
    auto square = referenceBetween(ReferenceShape::Square, {0.8, 0.9}, {0.2, 0.3}, pixels);
    square.millimeters = 55.12;
    const auto size = square.imageSizeMm(pixels);
    QVERIFY(size);
    QVERIFY(std::abs(square.lengthIn(*size) - 55.12) < 1e-9);
    QVERIFY(std::abs(std::abs(square.end.y() - square.start.y()) * size->height() - 55.12) < 1e-9);
    QVERIFY(square.end.x() >= 0 && square.end.y() >= 0);
    for (const auto &reference : {line, square}) {
        auto rotated = reference.quarterTurn(true);
        QCOMPARE(rotated.shape, reference.shape);
        QCOMPARE(rotated.start, QPointF(1 - reference.start.y(), reference.start.x()));
        QCOMPARE(rotated.end, QPointF(1 - reference.end.y(), reference.end.x()));
        const auto physical = reference.imageSizeMm(pixels)->transposed();
        QVERIFY(std::abs(rotated.lengthIn(physical) - reference.millimeters) < 1e-9);
        const auto restored = rotated.quarterTurn(false);
        QCOMPARE(restored.start, reference.start);
        QCOMPARE(restored.end, reference.end);
        for (int turn = 1; turn < 4; ++turn) {
            rotated = rotated.quarterTurn(true);
        }
        QCOMPARE(rotated.start, reference.start);
        QCOMPARE(rotated.end, reference.end);
    }
    square.millimeters = MaxImageMm;
    QVERIFY(!square.imageSizeMm(pixels));
    QVERIFY(!referenceBetween(ReferenceShape::Line, {}, {}, pixels).imageSizeMm(pixels));
}

void PasiuTests::imageAndPdfExport()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    auto layout = posterLayout();
    layout.poster = false;
    layout.imageMm = {0, 0, 75, 37.5};
    const QImage image = photo();
    const auto png = directory.filePath(QStringLiteral("original.png"));
    const auto jpg = directory.filePath(QStringLiteral("gray.jpg"));
    const auto pdf = directory.filePath(QStringLiteral("photo.pdf"));
    QVERIFY(exportLayout(png, ExportFormat::Png, ExportMode::Document, layout, image, false).isEmpty());
    const QImage rgb(png);
    QCOMPARE(rgb.size(), QSize(591, 591));
    QCOMPARE(rgb.pixelColor(2, 2), QColor(Qt::white));
    QVERIFY(!rgb.isGrayscale());
    QVERIFY(std::abs(rgb.dotsPerMeterX() * .0254 - 150) < 0.1);
    QVERIFY(!exportLayout(png, ExportFormat::Png, ExportMode::Document, layout, image, false).isEmpty());

    layout.grayscale = true;
    QVERIFY(exportLayout(jpg, ExportFormat::Jpeg, ExportMode::Document, layout, image, false).isEmpty());
    QVERIFY(exportLayout(png, ExportFormat::Png, ExportMode::Document, layout, image, true).isEmpty());
    QVERIFY(QImage(jpg).isGrayscale());
    QVERIFY(QImage(png).isGrayscale());
    const auto jpgBytes = contents(jpg);
    const auto quantization = jpgBytes.indexOf(QByteArray::fromHex("ffdb"));
    QVERIFY(quantization >= 0);
    QCOMPARE(jpgBytes.mid(quantization + 5, 64), QByteArray(64, '\x01'));
    QVERIFY(std::abs(QImage(jpg).dotsPerMeterY() * .0254 - 150) < 0.1);

    QVERIFY(exportLayout(pdf, ExportFormat::Pdf, ExportMode::Document, layout, image, false).isEmpty());
    QVERIFY(contents(pdf).startsWith("%PDF-"));
    QCOMPARE(pdfPageCount(contents(pdf)), 1);
    QBuffer postScript;
    QVERIFY(postScript.open(QIODevice::WriteOnly));
    QVERIFY(writePostScript(postScript, layout, image).isEmpty());
    QVERIFY(postScript.data().startsWith("%!PS-Adobe-3.0"));
    QVERIFY(postScript.data().contains("/DeviceGray setcolorspace"));
    QVERIFY(postScript.data().endsWith("%%EOF\n"));
}

void PasiuTests::posterFilesAndArchives()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const Layout layout = posterLayout();
    const QImage image = photo();
    const auto document = temp.filePath(QStringLiteral("poster.pdf"));
    const auto pdfs = temp.filePath(QStringLiteral("pdf-pages"));
    QVERIFY(exportLayout(document, ExportFormat::Pdf, ExportMode::Document, layout, image, false).isEmpty());
    QCOMPARE(pdfPageCount(contents(document)), 4);
    QVERIFY(exportLayout(pdfs, ExportFormat::Pdf, ExportMode::SeparateFiles, layout, image, false).isEmpty());
    const auto pages = QDir(pdfs).entryList(QDir::Files, QDir::Name);
    QCOMPARE(pages, QStringList({QStringLiteral("1.pdf"), QStringLiteral("2.pdf"),
                                QStringLiteral("3.pdf"), QStringLiteral("4.pdf")}));
    for (const auto &page : pages) {
        QCOMPARE(pdfPageCount(contents(QDir(pdfs).filePath(page))), 1);
    }
    QVERIFY(!exportLayout(pdfs, ExportFormat::Pdf, ExportMode::SeparateFiles, layout, image, false).isEmpty());

    for (const auto format : {ExportFormat::Png, ExportFormat::Jpeg}) {
        const bool png = format == ExportFormat::Png;
        const auto archive = temp.filePath(png ? QStringLiteral("png.zip") : QStringLiteral("jpeg.zip"));
        QVERIFY(exportLayout(archive, format, ExportMode::Zip, layout, image, false).isEmpty());
        const auto bytes = contents(archive);
        QVERIFY(bytes.startsWith(QByteArray::fromHex("504b0304")));
        const auto size = qFromLittleEndian<quint32>(bytes.constData() + 18);
        const auto versionedNameSize = qFromLittleEndian<quint16>(bytes.constData() + 26);
        const auto extraSize = qFromLittleEndian<quint16>(bytes.constData() + 28);
        QCOMPARE(bytes.mid(30, versionedNameSize), png ? QByteArray("1.png") : QByteArray("1.jpg"));
        const QImage first = QImage::fromData(bytes.mid(30 + versionedNameSize + extraSize, size));
        QCOMPARE(first.size(), QSize(591, 591));
        QVERIFY(bytes.contains(png ? "4.png" : "4.jpg"));
        QVERIFY(bytes.contains(QByteArray::fromHex("504b0506")));
    }
    QVERIFY(!exportLayout(temp.filePath(QStringLiteral("invalid.png")), ExportFormat::Png,
                           ExportMode::Document, layout, image, false).isEmpty());
}

void PasiuTests::collageGeometry()
{
    Layout layout;
    layout.collage.enabled = true;
    layout.paperMm = {100, 120};
    layout.marginsMm = {5, 10, 15, 8};
    auto &options = layout.collage;
    options.marginMm = 8;
    options.gapMm = 2;
    options.tileMm = {20, 30};
    const auto geometry = [&] { return options.geometry(layout.paperMm, layout.marginsMm); };
    auto tiles = geometry();
    QCOMPARE(tiles.cells, QSize(3, 3));
    QCOMPARE(tiles.firstCell, QRectF(14.5, 14, 20, 30));
    QCOMPARE(tiles.cell(8), QRectF(58.5, 78, 20, 30));
    options.tileMm = {};
    options.grid = {2, 3};
    tiles = geometry();
    QCOMPARE(tiles.cells, QSize(2, 3));
    QCOMPARE(tiles.firstCell.topLeft(), QPointF(8, 10));
    QCOMPARE(tiles.firstCell.width(), 37.5);
    QVERIFY(std::abs(tiles.cell(5).bottom() - 112) < 1e-8);
    options.gapMm = 90;
    QVERIFY(!geometry().capacity());
    const QImage source(20, 20, QImage::Format_RGB32);
    QVERIFY(!layout.validate(source).isEmpty());
    options.gapMm = 0;
    options.grid = {65000, 65000};
    QVERIFY(!geometry().capacity());
    options.tileMm = {100, 10};
    QVERIFY(!geometry().capacity());
    options.tileMm = {77, 102};
    QCOMPARE(geometry().cells, QSize(1, 1));
    QCOMPARE(geometry().firstCell.size(), options.tileMm);
    options.marginMm = 55;
    QVERIFY(!geometry().capacity());
}

void PasiuTests::automaticCollageAndPresets()
{
    Collage options;
    QCOMPARE(options.grid, QSize(1, 2));
    QCOMPARE(options.automaticGrid({100, 100}, {}, {200, 100}), QSize(1, 1));
    options.additionalPhotos.append(QImage(200, 100, QImage::Format_RGB32));
    QCOMPARE(options.automaticGrid({100, 100}, {}, {200, 100}), QSize(1, 2));
    QCOMPARE(options.automaticGrid({400, 100}, {}, {200, 100}), QSize(2, 1));
    QCOMPARE(options.automaticGrid({400, 100}, {150, 0, 150, 0}, {200, 100}), QSize(1, 2));
    options.additionalPhotos[0] = QImage(100, 200, QImage::Format_RGB32);
    QCOMPARE(options.automaticGrid({100, 100}, {}, {100, 200}), QSize(2, 1));
    options.additionalPhotos = QList<QImage>(5, QImage(200, 100, QImage::Format_RGB32));
    QCOMPARE(options.automaticGrid({100, 100}, {}, {100, 200}), QSize(2, 3));
    options.additionalPhotos = QList<QImage>(5, QImage(100, 200, QImage::Format_RGB32));
    QCOMPARE(options.automaticGrid({100, 100}, {}, {200, 100}), QSize(3, 2));
    options.gapMm = 10;
    QCOMPARE(options.automaticGrid({20, 20}, {}, {100, 200}), QSize(2, 2));
    options.marginMm = 11;
    QVERIFY(options.automaticGrid({20, 20}, {}, {100, 200}).isEmpty());

    options.marginMm = 0;
    options.gapMm = 0;
    const QMarginsF margins(5, 5, 5, 5);
    QCOMPARE(options.printOrientation({90, 130}, {180, 260}, {}, {160, 90}), QSizeF(90, 130));
    options.tileMm = options.printOrientation({100, 150}, {210, 297}, margins, {90, 60});
    auto grid = options.geometry({210, 297}, margins);
    QCOMPARE(grid.capacity(), 2);
    QCOMPARE(grid.firstCell.size(), QSizeF(150, 100));
    options.tileMm = options.printOrientation({100, 150}, {297, 210}, margins, {60, 90});
    grid = options.geometry({297, 210}, margins);
    QCOMPARE(grid.capacity(), 2);
    QCOMPARE(grid.firstCell.size(), QSizeF(100, 150));
    options.tileMm = {};
    options.grid = {1, 2};
    options.gapMm = 10;
    grid = options.geometry({100, 100}, {});
    QCOMPARE(grid.slotAt({50, 50}), -1);
    QCOMPARE(grid.slotAt({-2, 10}), -1);
    QCOMPARE(grid.slotAt({10, 82}), 1);
    options.additionalPhotos.resize(2);
    QCOMPARE(options.photoAt(grid, 1, 0), 2);
    QCOMPARE(options.photoAt(grid, 1, 1), -1);
    options.additionalPhotos.clear();
    QCOMPARE(options.photoAt(grid, 0, 1), 0);
    options.repeatSingle = false;
    QCOMPARE(options.photoAt(grid, 0, 1), -1);
}

void PasiuTests::collageRendering()
{
    QTemporaryDir temp;
    Layout layout;
    layout.paperMm = {50.8, 50.8};
    layout.marginsMm = {};
    layout.dpi = 100;
    auto &collage = layout.collage;
    collage.enabled = true;
    collage.grid = {2, 2};
    QImage stripes(120, 40, QImage::Format_RGB32);
    for (int x = 0; x < stripes.width(); ++x) {
        for (int y = 0; y < stripes.height(); ++y) {
            stripes.setPixelColor(x, y, x < 40 ? Qt::red : x < 80 ? Qt::green : Qt::blue);
        }
    }
    const auto render = [&](int page) {
        QBuffer buffer;
        buffer.open(QIODevice::WriteOnly);
        const QString error = writeImageSheet(buffer, layout, stripes, 0, page, "png");
        return error.isEmpty() ? QImage::fromData(buffer.data()) : QImage();
    };
    const QImage fit = render(0);
    QCOMPARE(fit.size(), QSize(200, 200));
    QCOMPARE(fit.pixelColor(10, 10), QColor(Qt::white));
    QCOMPARE(fit.pixelColor(10, 50), QColor(Qt::red));
    QCOMPARE(fit.pixelColor(150, 150), QColor(Qt::green));
    collage.crop = true;
    const QImage cropped = render(0);
    QCOMPARE(cropped.pixelColor(10, 10), QColor(Qt::green));
    QCOMPARE(cropped.pixelColor(190, 190), QColor(Qt::green));
    collage.repeatSingle = false;
    QCOMPARE(render(0).pixelColor(150, 150), QColor(Qt::white));
    collage.repeatSingle = true;
    for (Qt::GlobalColor color : {Qt::magenta, Qt::yellow, Qt::black, Qt::cyan}) {
        QImage image(20, 80, QImage::Format_RGB32);
        image.fill(color);
        collage.additionalPhotos.append(image);
    }
    QCOMPARE(layout.grid(), QSize(1, 2));
    const QImage first = render(0), second = render(1);
    QCOMPARE(first.pixelColor(150, 50), QColor(Qt::magenta));
    QCOMPARE(first.pixelColor(50, 150), QColor(Qt::yellow));
    QCOMPARE(first.pixelColor(150, 150), QColor(Qt::black));
    QCOMPARE(second.pixelColor(50, 50), QColor(Qt::cyan));
    QCOMPARE(second.pixelColor(150, 50), QColor(Qt::white));
    layout.grayscale = true;
    QVERIFY(render(1).isGrayscale());
    const QString pdf = temp.filePath(QStringLiteral("collage.pdf"));
    QVERIFY(exportLayout(pdf, ExportFormat::Pdf, ExportMode::Document, layout, stripes, false).isEmpty());
    QCOMPARE(pdfPageCount(contents(pdf)), 2);
    const QString folder = temp.filePath(QStringLiteral("collage-pages"));
    QVERIFY(exportLayout(folder, ExportFormat::Png, ExportMode::SeparateFiles, layout, stripes, false).isEmpty());
    QCOMPARE(QImage(QDir(folder).filePath(QStringLiteral("2.png"))).pixelColor(50, 50), render(1).pixelColor(50, 50));
    QBuffer ps;
    ps.open(QIODevice::WriteOnly);
    QVERIFY(writePostScript(ps, layout, stripes).isEmpty());
    QVERIFY(ps.data().contains("%%Pages: 2"));
    QBuffer pwg;
    pwg.open(QIODevice::WriteOnly);
    QVERIFY(writePwgRaster(pwg, layout, stripes, {}, {}, true).isEmpty());
    QCOMPARE(qFromBigEndian<quint32>(pwg.data().constData() + 4 + 452), 2U);
}

void PasiuTests::cropRendering()
{
    Layout layout;
    layout.paperMm = {25.4, 25.4};
    layout.marginsMm = {};
    layout.imageMm = {QPointF(), layout.paperMm};
    layout.dpi = 100;
    QImage source(200, 100, QImage::Format_RGB32);
    source.fill(Qt::red);
    QPainter painter(&source);
    painter.fillRect(100, 0, 100, 100, Qt::blue);
    painter.end();
    QCOMPARE(layout.photoSample(source.size()), QRectF(50, 0, 100, 100));
    layout.cropZoom = 2;
    layout.cropPosition = {1, 1};
    QCOMPARE(layout.photoSample(source.size()), QRectF(150, 50, 50, 50));
    QBuffer png;
    QVERIFY(png.open(QIODevice::WriteOnly));
    QCOMPARE(writeImageSheet(png, layout, source, 0, 0, "png"), QString());
    const QImage output = QImage::fromData(png.data());
    QCOMPARE(output.pixelColor(5, 5), QColor(Qt::blue));
    QCOMPARE(output.pixelColor(95, 95), QColor(Qt::blue));
}

void PasiuTests::editorHistory()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
    Language language(false);
    Window window(language);
    window.show();
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    const auto actions = window.findChildren<QAction *>();
    auto *undo = action(actions, QStringLiteral("Undo"));
    auto *redo = action(actions, QStringLiteral("Redo"));
    auto *rotate = action(actions, QStringLiteral("Rotate right"));
    QVERIFY(undo && redo && rotate);
    QVERIFY(!undo->isEnabled() && !redo->isEnabled());
    const QString file = directory.filePath(QStringLiteral("source.png"));
    QVERIFY(photo().save(file));
    window.openImage(file);
    auto *width = window.findChild<QDoubleSpinBox *>(QStringLiteral("imageWidth"));
    auto *height = window.findChild<QDoubleSpinBox *>(QStringLiteral("imageHeight"));
    auto *gray = window.findChild<QCheckBox *>(QStringLiteral("grayscaleOutput"));
    QVERIFY(width && height && gray);
    width->setValue(80);
    rotate->trigger();
    QCOMPARE(height->value(), 80.0);
    QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(width->value(), 80.0);
    QTest::keyClick(&window, Qt::Key_Y, Qt::ControlModifier);
    QCOMPARE(height->value(), 80.0);
    width->setFocus();
    QTest::keyClick(width, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(width->value(), 80.0);
    QTest::keyClick(width, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(height->value(), 80.0);
    undo->trigger();
    gray->setChecked(true);
    QVERIFY(!redo->isEnabled());
    undo->trigger();
    QVERIFY(!gray->isChecked());
    undo->trigger();
    undo->trigger();
    QVERIFY(!rotate->isEnabled() && !undo->isEnabled());
    QCOMPARE(window.windowTitle(), QStringLiteral("PASIU"));
    redo->trigger();
    QCOMPARE(window.windowTitle(), QStringLiteral("source.png - PASIU"));
    QVERIFY(rotate->isEnabled());

    window.openImages({file, file});
    auto *list = window.findChild<QComboBox *>(QStringLiteral("collagePhotos"));
    auto *remove = window.findChild<QPushButton *>(QStringLiteral("removeCollagePhoto"));
    QVERIFY(list && remove);
    list->setCurrentIndex(1);
    remove->click();
    QCOMPARE(list->count(), 1);
    undo->trigger();
    QCOMPARE(list->count(), 2);
    QCOMPARE(list->currentIndex(), 1);
    redo->trigger();
    QCOMPARE(list->count(), 1);
    undo->trigger();
    undo->trigger();
    QCOMPARE(list->count(), 1);
    QVERIFY(!window.findChild<QCheckBox *>(QStringLiteral("collageMode"))->isChecked());
}

void PasiuTests::cropWorkflow()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
    Language language(false);
    Window window(language);
    window.show();
    const QString path = directory.filePath(QStringLiteral("source.png"));
    QVERIFY(photo().save(path));
    const auto original = contents(path);
    window.openImage(path);
    auto *button = window.findChild<QPushButton *>(QStringLiteral("editCrop"));
    auto *width = window.findChild<QDoubleSpinBox *>(QStringLiteral("imageWidth"));
    auto *height = window.findChild<QDoubleSpinBox *>(QStringLiteral("imageHeight"));
    auto *preview = window.findChild<Preview *>();
    QVERIFY(button && width && height && preview);
    const auto edit = [&](const std::function<void(QDialog *)> &operation, bool accept) {
        QTimer::singleShot(0, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            operation(dialog);
            dialog->done(accept ? QDialog::Accepted : QDialog::Rejected);
        });
        button->click();
    };
    edit([](QDialog *dialog) {
        auto *ratio = dialog->findChild<QComboBox *>(QStringLiteral("cropRatio"));
        QCOMPARE(ratio->currentIndex(), 0);
        ratio->setCurrentIndex(ratio->findData(QSizeF(1, 1)));
    }, true);
    QCOMPARE(width->value(), height->value());
    const auto centered = preview->grab().toImage();
    const auto moveFrame = [](QDialog *dialog) {
        auto *view = dialog->findChild<QWidget *>(QStringLiteral("cropView"));
        dialog->findChild<QSlider *>()->setValue(200);
        QTest::mousePress(view, Qt::LeftButton, {}, view->rect().center());
        QTest::mouseMove(view, view->rect().bottomRight());
        QTest::mouseRelease(view, Qt::LeftButton, {}, view->rect().bottomRight());
    };
    edit(moveFrame, false);
    QCOMPARE(preview->grab().toImage(), centered);
    edit(moveFrame, true);
    auto *undo = action(window.findChildren<QAction *>(), QStringLiteral("Undo"));
    auto *redo = action(window.findChildren<QAction *>(), QStringLiteral("Redo"));
    undo->trigger();
    QCOMPARE(preview->grab().toImage(), centered);
    redo->trigger();
    auto *exportAction = action(window.findChildren<QAction *>(), QStringLiteral("Export…"));
    QTimer::singleShot(0, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        auto *format = dialog->findChild<QComboBox *>(QStringLiteral("exportFormat"));
        format->setCurrentIndex(format->findData(int(ExportFormat::Png)));
        dialog->findChild<QLineEdit *>(QStringLiteral("exportFolder"))->setText(directory.path());
        dialog->findChild<QLineEdit *>(QStringLiteral("exportName"))->setText(QStringLiteral("crop"));
        dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
    });
    exportAction->trigger();
    QTRY_VERIFY(exportAction->isEnabled());
    const QImage exported(directory.filePath(QStringLiteral("crop.png")));
    QVERIFY(!exported.isNull());
    const QColor sample = exported.pixelColor(exported.width() / 4, exported.height() / 6);
    QVERIFY(sample.green() > sample.red());
    edit([](QDialog *dialog) {
        QCOMPARE(dialog->findChild<QSlider *>()->value(), 200);
        dialog->findChild<QComboBox *>(QStringLiteral("cropRatio"))->setCurrentIndex(1);
    }, true);
    QVERIFY(std::abs(width->value() / height->value() - 210.0 / 297) < 0.001);
    QCOMPARE(contents(path), original);
}

void PasiuTests::collageWorkflow()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temp.path());
    QStringList paths;
    for (int i = 0; i < 5; ++i) {
        QImage image(20, 20, QImage::Format_RGB32);
        image.fill(i == 4 ? Qt::blue : Qt::red);
        paths << temp.filePath(QString::number(i) + QStringLiteral(".png"));
        QVERIFY(image.save(paths.last()));
    }
    Language language(false);
    Window window(language);
    window.show();
    window.openImages(paths);
    auto *mode = window.findChild<QCheckBox *>(QStringLiteral("collageMode"));
    auto *preset = window.findChild<QComboBox *>(QStringLiteral("collagePreset"));
    auto *list = window.findChild<QComboBox *>(QStringLiteral("collagePhotos"));
    auto *page = window.findChild<QSpinBox *>(QStringLiteral("collagePage"));
    auto *crop = window.findChild<QCheckBox *>(QStringLiteral("collageCrop"));
    auto *width = window.findChild<QDoubleSpinBox *>(QStringLiteral("collageTileWidth"));
    auto *columns = window.findChild<QSpinBox *>(QStringLiteral("collageColumns"));
    auto *preview = window.findChild<Preview *>();
    QVERIFY(mode && preset && list && page && crop && width && columns && preview);
    auto *photoGroup = qobject_cast<QGroupBox *>(mode->parentWidget());
    auto *singleWidth = window.findChild<QDoubleSpinBox *>(QStringLiteral("imageWidth"));
    QVERIFY(photoGroup && singleWidth);
    QCOMPARE(photoGroup->title(), QStringLiteral("Photo"));
    QVERIFY(photoGroup->isAncestorOf(preset) && photoGroup->isAncestorOf(singleWidth));
    QVERIFY(mode->isVisible() && preset->isVisible() && !singleWidth->isVisible());
    QVERIFY(mode->isChecked() && !crop->isChecked());
    QCOMPARE(preset->currentData().toSize(), QSize(1, 2));
    QCOMPARE(list->count(), 5);
    QCOMPARE(page->maximum(), 3);
    preset->setCurrentIndex(preset->findData(QSize(2, 2)));
    QCOMPARE(page->maximum(), 2);
    QVERIFY(page->isVisible());
    page->setValue(2);
    crop->setChecked(true);
    QImage screen = preview->grab().toImage();
    const QSizeF paper = QSizeF(210, 297).scaled(QSizeF(preview->width() - 48, preview->height() - 48), Qt::KeepAspectRatio);
    const QPoint center = preview->rect().center();
    const QPoint firstTile = center - QPoint(qRound(paper.width() / 4), qRound(paper.height() / 4));
    const auto previewColor = [&screen](QPoint position) {
        return screen.pixelColor(position * screen.devicePixelRatio());
    };
    QCOMPARE(previewColor(firstTile), QColor(Qt::blue));
    QCOMPARE(previewColor(center + QPoint(qRound(paper.width() / 4), 0)), QColor(Qt::white));
    window.findChild<QCheckBox *>(QStringLiteral("grayscaleOutput"))->setChecked(true);
    screen = preview->grab().toImage();
    const auto gray = previewColor(firstTile);
    QCOMPARE(gray.red(), gray.green());
    QCOMPARE(gray.green(), gray.blue());
    preset->setCurrentIndex(preset->findData(QSizeF(100, 150)));
    QCOMPARE(page->maximum(), 3);
    QCOMPARE(page->value(), 3);
    QVERIFY(width->isHidden() && columns->isHidden());
    preset->setCurrentIndex(preset->findData(QStringLiteral("grid")));
    QVERIFY(columns->isVisible() && width->isHidden());
    columns->setValue(3);
    QCOMPARE(page->maximum(), 1);
    preset->setCurrentIndex(preset->findData(QStringLiteral("size")));
    QVERIFY(width->isVisible() && columns->isHidden());
    list->setCurrentIndex(0);
    window.findChild<QPushButton *>(QStringLiteral("removeCollagePhoto"))->click();
    QCOMPARE(list->count(), 4);
    QCOMPARE(list->itemText(0), QStringLiteral("1.png"));
    window.openImage(paths.first());
    QVERIFY(mode->isChecked());
    QCOMPARE(list->count(), 1);
    window.findChild<QPushButton *>(QStringLiteral("removeCollagePhoto"))->click();
    QCOMPARE(list->count(), 0);
    mode->setChecked(false);
    window.openImage(paths.first());
    QVERIFY(!mode->isChecked());
    QVERIFY(mode->isVisible() && singleWidth->isVisible() && !preset->isVisible());
    mode->setChecked(true);
    QCOMPARE(preset->currentData().toSize(), QSize(1, 2));
    preset->setCurrentIndex(preset->findData(QStringLiteral("auto")));
    window.openImages(paths);
    QCOMPARE(page->maximum(), 1);
    mode->setChecked(false);
    mode->setChecked(true);
    QCOMPARE(preset->currentData().toSize(), QSize(1, 2));
    QCOMPARE(page->maximum(), 3);
    QCOMPARE(page->value(), 1);
}

void PasiuTests::photoRotationWorkflow()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temp.path());
    const auto writeStripes = [&](const QString &name, QColor left, QColor right) {
        QImage image(160, 80, QImage::Format_RGB32);
        image.fill(left);
        QPainter painter(&image);
        painter.fillRect(80, 0, 80, 80, right);
        painter.end();
        return image.save(temp.filePath(name));
    };
    QVERIFY(writeStripes(QStringLiteral("first.png"), Qt::red, Qt::blue));
    QVERIFY(writeStripes(QStringLiteral("second.png"), Qt::yellow, Qt::darkBlue));
    const QString first = temp.filePath(QStringLiteral("first.png"));
    const QString second = temp.filePath(QStringLiteral("second.png"));
    const QByteArray firstBytes = contents(first), secondBytes = contents(second);
    Language language(false);
    Window window(language);
    window.show();
    auto *left = window.findChild<QAction *>(QStringLiteral("rotatePhotoLeft"));
    auto *right = window.findChild<QAction *>(QStringLiteral("rotatePhotoRight"));
    auto *save = action(window.findChildren<QAction *>(), QStringLiteral("Export…"));
    auto *width = window.findChild<QDoubleSpinBox *>(QStringLiteral("imageWidth"));
    auto *height = window.findChild<QDoubleSpinBox *>(QStringLiteral("imageHeight"));
    auto *paper = window.findChild<QComboBox *>(QStringLiteral("paperSize"));
    auto *paperHeight = window.findChild<QDoubleSpinBox *>(QStringLiteral("paperHeight"));
    QVERIFY(left && right && save && width && height && paper && paperHeight);
    QVERIFY(!left->isEnabled() && !right->isEnabled());
    paper->setCurrentIndex(paper->count() - 1);
    window.findChild<QDoubleSpinBox *>(QStringLiteral("paperWidth"))->setValue(110);
    paperHeight->setValue(160);
    window.findChild<QComboBox *>(QStringLiteral("outputDpi"))->setEditText(QStringLiteral("100"));
    window.openImage(first);
    QVERIFY(left->isEnabled() && right->isEnabled());
    QVERIFY(!left->icon().isNull() && !right->icon().isNull());
    const auto physicalSize = [&] { return QSizeF(width->value(), height->value()); };
    QCOMPARE(physicalSize(), QSizeF(100, 50));
    right->trigger();
    QCOMPARE(physicalSize(), QSizeF(75, 150));
    left->trigger();
    QCOMPARE(physicalSize(), QSizeF(100, 50));
    width->setValue(80);
    right->trigger();
    QCOMPARE(physicalSize(), QSizeF(40, 80));

    const auto exportPng = [&](const QString &name) {
        QTimer::singleShot(0, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            auto *format = dialog->findChild<QComboBox *>(QStringLiteral("exportFormat"));
            format->setCurrentIndex(format->findData(int(ExportFormat::Png)));
            dialog->findChild<QLineEdit *>(QStringLiteral("exportFolder"))->setText(temp.path());
            dialog->findChild<QLineEdit *>(QStringLiteral("exportName"))->setText(name);
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
        save->trigger();
        QTRY_VERIFY(save->isEnabled());
        QVERIFY(QFile::exists(temp.filePath(name + QStringLiteral(".png"))));
    };
    const auto atMm = [](const QImage &page, double x, double y) {
        return page.pixelColor(qRound(x * 100 / 25.4), qRound(y * 100 / 25.4));
    };
    exportPng(QStringLiteral("clockwise"));
    const QImage clockwise(temp.filePath(QStringLiteral("clockwise.png")));
    QCOMPARE(atMm(clockwise, 25, 25), QColor(Qt::red));
    QCOMPARE(atMm(clockwise, 25, 65), QColor(Qt::blue));
    left->trigger();
    left->trigger();
    exportPng(QStringLiteral("counterclockwise"));
    const QImage counterclockwise(temp.filePath(QStringLiteral("counterclockwise.png")));
    QCOMPARE(atMm(counterclockwise, 25, 25), QColor(Qt::blue));
    QCOMPARE(atMm(counterclockwise, 25, 65), QColor(Qt::red));

    paperHeight->setValue(110);
    window.openImages({first, second});
    auto *list = window.findChild<QComboBox *>(QStringLiteral("collagePhotos"));
    auto *preset = window.findChild<QComboBox *>(QStringLiteral("collagePreset"));
    auto *gray = window.findChild<QCheckBox *>(QStringLiteral("grayscaleOutput"));
    auto *preview = window.findChild<Preview *>();
    QVERIFY(list && preset && gray && preview);
    QCOMPARE(preset->currentData().toSize(), QSize(1, 2));
    window.findChild<QCheckBox *>(QStringLiteral("collageCrop"))->setChecked(true);
    QCoreApplication::processEvents();
    const auto onSheet = [&](double x, double y) {
        const double scale = (std::min(preview->width(), preview->height()) - 48) / 110.0;
        return (QRectF(preview->rect()).center() + QPointF(x - 55, y - 55) * scale).toPoint();
    };
    QTest::mouseMove(window.windowHandle(), preview->mapTo(&window, onSheet(55, 2)));
    QCOMPARE(preview->cursor().shape(), Qt::ArrowCursor);
    QTest::mouseMove(window.windowHandle(), preview->mapTo(&window, onSheet(55, 80)));
    QCOMPARE(preview->cursor().shape(), Qt::PointingHandCursor);
    QTest::mouseClick(preview, Qt::LeftButton, Qt::NoModifier, onSheet(55, 80));
    QCOMPARE(list->currentIndex(), 1);
    const auto thumbnailSize = [&](int index) { return list->itemIcon(index).actualSize({32, 32}); };
    QCOMPARE(thumbnailSize(0), QSize(32, 16));
    QCOMPARE(thumbnailSize(1), QSize(32, 16));
    gray->setChecked(true);
    right->trigger();
    QCOMPARE(list->currentIndex(), 1);
    QCOMPARE(thumbnailSize(0), QSize(32, 16));
    QCOMPARE(thumbnailSize(1), QSize(16, 32));
    const QPixmap screen = preview->grab();
    const QImage grayPreview = screen.toImage();
    const QColor upper = grayPreview.pixelColor(onSheet(55, 68) * screen.devicePixelRatio());
    const QColor lower = grayPreview.pixelColor(onSheet(55, 92) * screen.devicePixelRatio());
    QCOMPARE(upper.red(), upper.blue());
    QCOMPARE(lower.green(), lower.blue());
    QVERIFY(upper.red() > lower.red());
    gray->setChecked(false);
    exportPng(QStringLiteral("collage"));
    const QImage collage(temp.filePath(QStringLiteral("collage.png")));
    QCOMPARE(atMm(collage, 30, 30), QColor(Qt::red));
    QCOMPARE(atMm(collage, 80, 30), QColor(Qt::blue));
    QCOMPARE(atMm(collage, 55, 68), QColor(Qt::yellow));
    QCOMPARE(atMm(collage, 55, 92), QColor(Qt::darkBlue));

    left->trigger();
    preset->setCurrentIndex(preset->findData(QStringLiteral("auto")));
    QTest::mouseClick(preview, Qt::LeftButton, Qt::NoModifier, onSheet(30, 25));
    QCOMPARE(list->currentIndex(), 0);
    right->trigger();
    list->setCurrentIndex(1);
    right->trigger();
    QTest::mouseClick(preview, Qt::LeftButton, Qt::NoModifier, onSheet(30, 80));
    QCOMPARE(list->currentIndex(), 0);
    QTest::mouseClick(preview, Qt::LeftButton, Qt::NoModifier, onSheet(80, 25));
    QCOMPARE(list->currentIndex(), 1);
    QCOMPARE(contents(first), firstBytes);
    QCOMPARE(contents(second), secondBytes);
}

void PasiuTests::exportDestinationErrors()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    Layout layout;
    layout.paperMm = {30, 30};
    layout.imageMm = {0, 0, 10, 10};
    layout.dpi = 72;
    const QImage image = photo();
    const auto save = [&](const QString &path) {
        return exportLayout(path, ExportFormat::Png, ExportMode::SeparateFiles, layout, image, false);
    };
    const QString absent = temp.filePath(QStringLiteral("missing"));
    QVERIFY(save(absent + "/pages").contains(absent + " does not exist"));
    const QString existingFile = temp.filePath(QStringLiteral("file"));
    QVERIFY(writeFile(existingFile, "untouched"));
    QVERIFY(save(existingFile + "/pages").contains(existingFile + " is not a folder"));
    const QString existingDir = temp.filePath(QStringLiteral("pages"));
    QVERIFY(QDir().mkdir(existingDir));
    QVERIFY(save(existingDir).contains(existingDir + " already exists"));
    QVERIFY(QDir(existingDir).isEmpty());
    QVERIFY(save(existingFile).contains("already exists"));
    QCOMPARE(contents(existingFile), QByteArray("untouched"));
#ifndef Q_OS_WIN
    if (geteuid() != 0) {
        QVERIFY(QFile::setPermissions(existingDir, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        const auto message = save(existingDir + "/sheets");
        QVERIFY(QFile::setPermissions(existingDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY2(message.contains("permission") && message.contains(existingDir), qPrintable(message));
    }
#endif
    const QString contested = temp.filePath(QStringLiteral("simultaneous"));
    auto first = QtConcurrent::run([&] { return save(contested); });
    auto second = QtConcurrent::run([&] { return save(contested); });
    const auto a = first.result(), b = second.result();
    QVERIFY(a.isEmpty() != b.isEmpty());
    QVERIFY((a + b).contains("already exists"));
    QVERIFY(!QImage(QDir(contested).filePath(QStringLiteral("1.png"))).isNull());
    QVERIFY(QDir(temp.path()).entryList({QStringLiteral(".pasiu-*")}, QDir::AllEntries | QDir::Hidden).isEmpty());
}

void PasiuTests::systemScannerOptions()
{
    const auto devices = parseSystemScanners("airscan:w0:Office\tAcme\tOffice scanner\tWSD\n"
                                             "usb:1\t\t\tUSB\nairscan:w0:Office\tAcme\tOffice scanner\tWSD\n");
    QCOMPARE(devices.size(), 2);
    QCOMPARE(devices.at(0).id, QStringLiteral("airscan:w0:Office"));
    QCOMPARE(devices.at(0).name, QStringLiteral("Acme Office scanner"));
    QCOMPARE(devices.at(1).name, QStringLiteral("usb:1"));
    const auto options = parseSystemScanOptions("  --mode Gray|Color [Gray]\n"
        "    --resolution 50..600dpi (in steps of 5) [100]\n"
        "    -x 1..220mm (in steps of 0.1) [210]\n    -y 1..320mm [297]\n");
    QCOMPARE(options.modes.size(), 2);
    QCOMPARE(options.mode, QStringLiteral("Gray"));
    QVERIFY(options.dpi.accepts(355) && !options.dpi.accepts(356));
    QVERIFY(options.suggestedDpi().contains(300));
    QVERIFY(options.fits({210, 297}) && !options.fits({297, 420}));
    const auto discrete = parseSystemScanOptions(" --resolution 75|150|300|1200dpi [150]\n    --mode Gray|Color [inactive]\n");
    QCOMPARE(discrete.suggestedDpi(), QList<int>({75, 150, 300, 1200}));
    QVERIFY(!discrete.dpi.accepts(600));
    QVERIFY(discrete.modes.isEmpty() && !discrete.hasArea());
    const auto args = systemScanArguments("net:server:scanner", "High quality color", 355, {35, 45});
    QCOMPARE(args, QStringList({"-d","net:server:scanner","--format=pnm","--mode","High quality color",
                                "--resolution","355","-x","35.000","-y","45.000"}));
    QCOMPARE(systemScanArguments("test:0", {}, 0, {}), QStringList({"-d","test:0","--format=pnm"}));
}

void PasiuTests::zipWriter()
{
    QBuffer file;
    QBuffer output;
    file.setData("123456789");
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY(output.open(QIODevice::WriteOnly));
    ZipWriter zip(output);
    for (int number = 0; number < MaxSheets; ++number) {
        QVERIFY(zip.add(QByteArray::number(number) + ".txt", file).isEmpty());
    }
    QVERIFY(zip.finish().isEmpty());
    const auto &bytes = output.data();
    QCOMPARE(qFromLittleEndian<quint32>(bytes.constData() + 14), 0xcbf43926u);
    const qsizetype zip64 = bytes.lastIndexOf(QByteArray::fromHex("504b0606"));
    QVERIFY(zip64 >= 0);
    QCOMPARE(qFromLittleEndian<quint64>(bytes.constData() + zip64 + 32), quint64(MaxSheets));
}

void PasiuTests::printerAddresses()
{
    QCOMPARE(printerAddress(QStringLiteral("printer.local")), QUrl(QStringLiteral("ipp://printer.local/ipp/print")));
    QVERIFY(printerAddress(QStringLiteral("ipps://printer.local")).isValid());
    QCOMPARE(printerAddress(QStringLiteral("raw://printer.local:9100")).scheme(), QStringLiteral("socket"));
    QVERIFY(isDirectPrinter(printerAddress(QStringLiteral("lpd://printer.local/office"))));
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    QVERIFY(printerAddress(QStringLiteral("usblp:///dev/usb/lp0")).isEmpty());
#else
    QVERIFY(isDirectPrinter(printerAddress(QStringLiteral("usblp:///dev/usb/lp0"))));
#endif
    QVERIFY(printerAddress(QStringLiteral("lpd://printer.local/job%0a")).isEmpty());
    QVERIFY(printerAddress(QStringLiteral("raw://printer.local/path")).isEmpty());
    QVERIFY(printerAddress(QStringLiteral("usblp:///dev/null")).isEmpty());
    QVERIFY(printerAddress(QStringLiteral("usblp://remote/dev/usb/lp0")).isEmpty());
    QVERIFY(!sendDirectPrint(QUrl(QStringLiteral("usblp:///dev/null")), DirectFormat::Pdf, {}, {}).isEmpty());
    QCOMPARE(scannerAddress(QStringLiteral("scanner.local")).path(), QStringLiteral("/eSCL"));
    QVERIFY(scannerAddress(QStringLiteral("http://user@example.com/eSCL")).isEmpty());
}

void PasiuTests::printerAndScannerResolutions()
{
    Printer printer;
    printer.pdf = true;
    printer.defaultResolution = {600, 600};
    printer.jobResolutions.insert(300, QByteArray("test"));
    printer.jobResolutions.insert(600, QByteArray("test"));
    QCOMPARE(printer.preferredOutputDpi(300), 600);
    printer.pdf = false;
    printer.sRgbRaster = true;
    printer.rasterResolutionReported = true;
    printer.rasterDpi = {150, 300};
    QCOMPARE(printer.preferredOutputDpi(150), 300);
    QVERIFY(printer.acceptsRasterDpi(150));
    QVERIFY(!printer.acceptsRasterDpi(600));

    Scanner scanner;
    scanner.bed = scanRegionUnits({215.9, 297});
    scanner.profiles = {
        {{300, 400}, QStringLiteral("image/jpeg"), QStringLiteral("RGB24")},
        {{300, 600}, QStringLiteral("image/png"), QStringLiteral("RGB24"), true},
        {{200, 300}, QStringLiteral("image/png"), QStringLiteral("Grayscale8")},
    };
    QCOMPARE(scanner.resolutions(QStringLiteral("RGB24")), QList<int>({300, 400, 600}));
    QCOMPARE(scanner.resolutions(QStringLiteral("Grayscale8")), QList<int>({200, 300}));
    QVERIFY(scanner.validate(scanRegionUnits({148, 210}), 300, QStringLiteral("Grayscale8")).isEmpty());
    QVERIFY(!scanner.validate(scanner.bed, 400, QStringLiteral("Grayscale8")).isEmpty());
    QVERIFY(!scanner.supportsRegion(scanRegionUnits({420, 594})));
    QCOMPARE(scanner.profileFor(QStringLiteral("RGB24"), 300)->format, QStringLiteral("image/png"));
}

void PasiuTests::borderlessPrintScale()
{
    Layout layout;
    layout.paperMm = {100, 100};
    layout.imageMm = {0, 0, 100, 100};
    layout.dpi = 254;
    layout.marginsMm = {};
    layout.printScale = {100.0 / 102.25, 1.0};
    QImage source(100, 100, QImage::Format_RGB32);
    source.fill(Qt::black);
    QBuffer png;
    QVERIFY(png.open(QIODevice::WriteOnly));
    QVERIFY(writeImageSheet(png, layout, source, 0, 0, "png").isEmpty());
    const QImage sheet = QImage::fromData(png.data());
    QCOMPARE(sheet.size(), QSize(1000, 1000));
    for (int i : {0, 10, 989, 999}) {
        QCOMPARE(sheet.pixelColor(i, 500), QColor(Qt::white));
        QCOMPARE(sheet.pixelColor(500, i), QColor(Qt::black));
    }
    for (int i : {11, 500, 988}) {
        QCOMPARE(sheet.pixelColor(i, 500), QColor(Qt::black));
        QCOMPARE(sheet.pixelColor(500, i), QColor(Qt::black));
    }
}

void PasiuTests::pwgRaster()
{
    auto layout = posterLayout();
    layout.grayscale = true;
    layout.marginsMm = {};
    Printer printer;
    printer.uri = QUrl(QStringLiteral("ipp://printer.local/ipp/print"));
    printer.sRgbRaster = true;
    printer.sGrayRaster = true;
    printer.rasterDpi = {150};
    const Media medium{layout.paperMm, {}, "custom_100x100mm", {}, {}};
    QBuffer spool;
    QVERIFY(spool.open(QIODevice::WriteOnly));
    QVERIFY(preparePrint(spool, printer, medium, layout, photo(), 1).isEmpty());
    const auto offset = spool.data().indexOf("RaS2PwgRaster");
    QVERIFY(offset >= 0);
    const char *header = spool.data().constData() + offset + 4;
    QCOMPARE(qFromBigEndian<quint32>(header + 276), 150u);
    QCOMPARE(qFromBigEndian<quint32>(header + 372), 591u);
    QCOMPARE(qFromBigEndian<quint32>(header + 400), 18u);
    QCOMPARE(qFromBigEndian<quint32>(header + 452), 4u);
}

#ifdef Q_OS_LINUX
void PasiuTests::usbDescriptorsAndAdvertisements()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const auto root = temp.filePath(QStringLiteral("bus"));
    const auto nodes = temp.filePath(QStringLiteral("dev"));
    auto descriptor = [&](const QString &device, const QString &product, const QByteArray &deviceClass,
                          const QByteArray &protocol) {
        const QString path = QDir(root).filePath(device);
        const QString interface = QDir(path).filePath(device + QStringLiteral(":1.0/"));
        return writeFile(path + QStringLiteral("/idVendor"), "0482\n")
            && writeFile(path + QStringLiteral("/idProduct"), "069d\n")
            && writeFile(path + QStringLiteral("/product"), product.toUtf8())
            && writeFile(interface + QStringLiteral("bInterfaceClass"), deviceClass)
            && writeFile(interface + QStringLiteral("bInterfaceSubClass"), "01\n")
            && writeFile(interface + QStringLiteral("bInterfaceProtocol"), protocol);
    };
    QVERIFY(descriptor(QStringLiteral("1-1"), QStringLiteral("USB Laser"), "07\n", "02\n"));
    QVERIFY(QDir(root).mkpath(QStringLiteral("1-1/1-1:1.0/usbmisc/lp2")));
    QVERIFY(writeFile(QDir(nodes).filePath(QStringLiteral("lp2")), ""));
    QVERIFY(descriptor(QStringLiteral("1-2"), QStringLiteral("USB Flatbed Scanner"), "ff\n", "00\n"));
    QVERIFY(descriptor(QStringLiteral("2-1"), QStringLiteral("USB IPP MFP"), "07\n", "04\n"));
    QVERIFY(descriptor(QStringLiteral("2-2"), QStringLiteral("PTP camera"), "06\n", "01\n"));
    const auto devices = findUsbDevices(root, nodes);
    QCOMPARE(devices.size(), 3);
    QVERIFY(devices[0].printer && !devices[0].ippOverUsb);
    QCOMPARE(devices[0].deviceFile, QDir(nodes).filePath(QStringLiteral("lp2")));
    QVERIFY(devices[1].scanner && !devices[1].printer);
    QVERIFY(devices[2].ippOverUsb && devices[2].printer);
    QCOMPARE(devices[2].hardwareId, QStringLiteral("0482:069d"));
    const QList<QByteArray> txt{"rp=ipp/print", "usb_HWID=0482&069d"};
    QVERIFY(isIppUsbAdvertisement(QHostAddress::LocalHost, txt, {}));
    QVERIFY(isIppUsbAdvertisement(QHostAddress::LocalHostIPv6, {}, QStringLiteral("Office (USB 1)")));
    QVERIFY(!isIppUsbAdvertisement(QHostAddress(QStringLiteral("192.0.2.1")), txt, QStringLiteral("Office (USB)")));
    QVERIFY(!isIppUsbAdvertisement(QHostAddress::LocalHost, {"usb_HWID=invalid"}, {}));
}

#endif

void PasiuTests::layoutWithoutPrinter()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
    Language language(false);
    Window window(language);
    window.show();
    auto *picker = window.findChild<QComboBox *>(QStringLiteral("layoutPrinter"));
    auto *print = window.findChild<QPushButton *>(QStringLiteral("layoutPrint"));
    auto *refresh = window.findChild<QPushButton *>(QStringLiteral("refreshPrinters"));
    QVERIFY(picker && print && refresh);
    QCOMPARE(picker->currentIndex(), -1);
    QVERIFY(!picker->isEnabled() && !print->isEnabled() && refresh->isEnabled());
    const QString file = directory.filePath(QStringLiteral("photo.png"));
    QVERIFY(photo().save(file));
    window.openImage(file);
    QVERIFY(print->isEnabled());
    print->click();
    QVERIFY(!print->isVisible());
    auto *manual = window.findChild<QLineEdit *>(QStringLiteral("printerAddress"));
    QVERIFY(manual && manual->isVisible());
}

void PasiuTests::initialPanelWidth_data()
{
    QTest::addColumn<bool>("polish");
    QTest::addColumn<int>("height");
    QTest::newRow("english") << false << 740;
    QTest::newRow("polish") << true << 740;
    QTest::newRow("short english") << false << 480;
    QTest::newRow("short polish") << true << 480;
}

void PasiuTests::initialPanelWidth()
{
    QFETCH(bool, polish);
    QFETCH(int, height);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
    Language language(polish);
    Window window(language);
    QFont font = window.font();
    font.setPixelSize(19);
    window.setFont(font);
    window.resize(980, height);
    window.show();
    auto *tabs = window.findChild<QTabWidget *>();
    auto *panel = qobject_cast<QScrollArea *>(tabs->currentWidget());
    QVERIFY(panel);
    QCoreApplication::processEvents();
    QCOMPARE(panel->horizontalScrollBar()->maximum(), 0);
    QVERIFY(panel->viewport()->width() >= panel->widget()->minimumSizeHint().width());
    if (height == 480) QVERIFY(panel->verticalScrollBar()->isVisible());
    const QString file = directory.filePath(QStringLiteral("photo.png"));
    QVERIFY(photo().save(file));
    window.openImage(file);
    QCoreApplication::processEvents();
    QCOMPARE(panel->horizontalScrollBar()->maximum(), 0);

    auto *paper = panel->findChild<QComboBox *>(QStringLiteral("paperSize"));
    QVERIFY(paper);
    auto *form = paper->parentWidget()->layout();
    QCOMPARE(paper->width(), form->contentsRect().width());
    const QString longName = QStringLiteral("A4 · 210 × 297 mm · borderless · photographic-glossy · photo-tray");
    paper->setItemText(paper->currentIndex(), longName);
    paper->showPopup();
    QCoreApplication::processEvents();
    auto *list = paper->view();
    const int textWidth = list->fontMetrics().horizontalAdvance(longName);
    const int screenWidth = paper->screen()->availableGeometry().width();
    QVERIFY(list->viewport()->width() >= std::min(textWidth, screenWidth - list->verticalScrollBar()->width()));
    paper->hidePopup();
    QCOMPARE(panel->horizontalScrollBar()->maximum(), 0);

    auto *splitter = window.findChild<QSplitter *>();
    splitter->setSizes({400, 560});
    const auto manual = splitter->sizes();
    window.hide();
    window.show();
    QCoreApplication::processEvents();
    QCOMPARE(splitter->sizes(), manual);

    tabs->setCurrentIndex(3);
    // keep the narrow sidebar readable with wide fallback glyphs in headless builds
    const int sidebarWidth = window.fontInfo().family().isEmpty()
        ? std::max(320, 24 * window.fontMetrics().horizontalAdvance(QLatin1Char('0'))) : 320;
    splitter->setSizes({splitter->width() - splitter->handleWidth() - sidebarWidth, sidebarWidth});
    auto *calibration = qobject_cast<QScrollArea *>(tabs->currentWidget());
    QVERIFY(calibration);
    for (const auto name : {"calibrationPaper", "savedCalibrations"}) {
        auto *combo = calibration->findChild<QComboBox *>(QString::fromLatin1(name));
        QVERIFY(combo);
        combo->addItem(QString(160, QLatin1Char('W')));
        combo->setCurrentIndex(combo->count() - 1);
    }
    QCoreApplication::processEvents();
    QCOMPARE(calibration->horizontalScrollBar()->maximum(), 0);
    for (const auto *field : calibration->widget()->findChildren<QWidget *>()) {
        if (!field->isVisible() || field->isWindow()) continue;
        const int right = field->mapTo(calibration->viewport(), field->rect().topRight()).x();
        QVERIFY2(right < calibration->viewport()->width(), field->metaObject()->className());
    }
}

void PasiuTests::printButtonGeometry()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
    Language language(false);
    Window window(language);
    window.show();
    auto *picker = window.findChild<QComboBox *>(QStringLiteral("layoutPrinter"));
    auto *refresh = window.findChild<QPushButton *>(QStringLiteral("refreshPrinters"));
    auto *settings = window.findChild<QPushButton *>(QStringLiteral("printerSettings"));
    auto *print = window.findChild<QPushButton *>(QStringLiteral("layoutPrint"));
    auto *tabs = window.findChild<QTabWidget *>();
    QVERIFY(picker && refresh && settings && print && tabs);
    auto *panel = qobject_cast<QScrollArea *>(tabs->widget(0));
    QVERIFY(panel && panel->widget()->isAncestorOf(print));
    QCOMPARE(print->parentWidget(), settings->parentWidget());
    auto *destinationLayout = settings->parentWidget()->layout();
    QCOMPARE(destinationLayout->indexOf(print), destinationLayout->indexOf(settings) + 1);
    for (const int height : {990, 530, 950}) {
        window.resize(980, height);
        QCoreApplication::processEvents();
        QTRY_COMPARE(print->mapTo(&window, QPoint()).x(), settings->mapTo(&window, QPoint()).x());
        QTRY_COMPARE(print->width(), settings->width());
        QTRY_COMPARE(refresh->mapTo(&window, QPoint()).y(), picker->mapTo(&window, QPoint()).y());
        QTRY_COMPARE(refresh->size(), QSize(picker->height(), picker->height()));
        QVERIFY(refresh->width() > refresh->iconSize().width());
        QVERIFY(print->geometry().top() > settings->geometry().bottom());
        QTRY_VERIFY(panel->viewport()->rect().contains(print->mapTo(panel->viewport(), print->rect().bottomRight())));
    }
}

void PasiuTests::fitAfterMarginChange()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temp.path());
    const auto source = temp.filePath(QStringLiteral("photo.png"));
    QVERIFY(photo().save(source));
    Language language(false);
    Window window(language);
    window.openImage(source);
    auto *photoWidth = window.findChild<QDoubleSpinBox *>(QStringLiteral("imageWidth"));
    QCheckBox *borderless = nullptr;
    for (auto *box : window.findChildren<QCheckBox *>()) {
        if (box->text() == QStringLiteral("Borderless")) borderless = box;
    }
    QVERIFY(photoWidth && borderless);
    QCOMPARE(photoWidth->value(), 200.0);
    borderless->setChecked(true);
    QCOMPARE(photoWidth->value(), 210.0);
    borderless->setChecked(false);
    QCOMPARE(photoWidth->value(), 200.0);
    photoWidth->setValue(130);
    borderless->setChecked(true);
    QCOMPARE(photoWidth->value(), 130.0);
    borderless->setChecked(false);
}

void PasiuTests::editorWorkflow()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temp.path());
    const auto source = temp.filePath(QStringLiteral("photo.png"));
    QVERIFY(photo().save(source));
    Language language(false);
    Window window(language);
    window.show();
    window.openImage(source);
    auto *preview = window.findChild<Preview *>();
    auto *measure = window.findChild<QPushButton *>(QStringLiteral("scaleReference"));
    auto *fit = window.findChild<QPushButton *>(QStringLiteral("fitToSheet"));
    auto *width = window.findChild<QDoubleSpinBox *>(QStringLiteral("imageWidth"));
    auto *gray = window.findChild<QCheckBox *>(QStringLiteral("grayscaleOutput"));
    auto *marker = window.findChild<QCheckBox *>(QStringLiteral("showReference"));
    QVERIFY(preview && measure && fit && width && gray && marker);
    auto *cropButton = window.findChild<QPushButton *>(QStringLiteral("editCrop"));
    QVERIFY(cropButton);
    const auto verifyPlacement = [&] {
        QVERIFY(qAbs(cropButton->width() - measure->width()) <= 1);
        QCOMPARE(cropButton->height(), measure->height());
        QCOMPARE(cropButton->y(), measure->y());
        QVERIFY(cropButton->x() > measure->geometry().right());
        QCOMPARE(measure->size(), fit->size());
        QCOMPARE(measure->mapTo(&window, QPoint()).x(), fit->mapTo(&window, QPoint()).x());
        QVERIFY(measure->mapTo(&window, QPoint()).y() > fit->mapTo(&window, QPoint()).y());
    };
    QCoreApplication::processEvents();
    verifyPlacement();
    QCOMPARE(measure->cursor().shape(), Qt::PointingHandCursor);
    QCOMPARE(fit->cursor().shape(), Qt::PointingHandCursor);
    const auto actions = window.findChildren<QAction *>();
    auto *line = action(measure->menu()->actions(), QStringLiteral("Draw a line"));
    auto *remove = action(measure->menu()->actions(), QStringLiteral("Remove reference"));
    auto *exportAction = action(actions, QStringLiteral("Export…"));
    auto *open = action(actions, QStringLiteral("Open photo"));
    auto *light = action(actions, QStringLiteral("Light"));
    auto *polish = action(actions, QStringLiteral("Polski"));
    QVERIFY(line && remove && exportAction && open && light && polish);
    const QImage darkIcon = open->icon().pixmap(22, 22).toImage();
    QVERIFY(!darkIcon.isNull());
    light->trigger();
    QVERIFY(open->icon().pixmap(22, 22).toImage() != darkIcon);
    QCoreApplication::processEvents();
    line->trigger();
    const QPoint start = preview->rect().center();
    const QPoint end = start + QPoint(100, 0);
    const double selectionWidth = std::min(double(preview->width() - 28), double((preview->height() - 28) * 2));
    QTest::mousePress(preview, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseMove(preview, end);
    QTimer::singleShot(0, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        dialog->findChild<QComboBox *>(QStringLiteral("referenceUnit"))->setCurrentIndex(1);
        dialog->findChild<QDoubleSpinBox *>(QStringLiteral("referenceLength"))->setValue(2);
        dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
    });
    QTest::mouseRelease(preview, Qt::LeftButton, Qt::NoModifier, end);
    QVERIFY(std::abs(width->value() - 20 * selectionWidth / 100) < 0.02);
    QVERIFY(!width->isEnabled() && marker->isVisible());
    auto *edit = window.findChild<QToolButton *>(QStringLiteral("editReferenceButton"));
    auto *canvasEdit = preview->findChild<QToolButton *>(QStringLiteral("previewEditReference"));
    auto *valueLabel = preview->findChild<QLabel *>(QStringLiteral("previewReferenceValue"));
    QVERIFY(edit && canvasEdit && valueLabel && edit->isVisible() && canvasEdit->isVisible() && valueLabel->isVisible());
    QCOMPARE(valueLabel->text(), QStringLiteral("20.000 mm"));
    QCOMPARE(fit->cursor().shape(), Qt::ArrowCursor);
    verifyPlacement();
    QVERIFY(window.windowHandle());
    const auto hover = [&](QWidget *target, QPoint position) {
        const QPoint onWindow = target->mapTo(&window, position);
        QTest::mouseMove(window.windowHandle(), onWindow);
        return window.childAt(onWindow);
    };
    QCOMPARE(hover(valueLabel, valueLabel->rect().center()), valueLabel);
    QCOMPARE(valueLabel->cursor().shape(), Qt::IBeamCursor);
    QSignalSpy photoMoves(preview, &Preview::imageMoved);
    const auto selectable = valueLabel->contentsRect();
    const auto from = valueLabel->mapTo(&window, QPoint(selectable.left() + 1, selectable.center().y()));
    const auto to = valueLabel->mapTo(&window, QPoint(selectable.right() - 1, selectable.center().y()));
    QTest::mousePress(window.windowHandle(), Qt::LeftButton, Qt::NoModifier, from);
    QTest::mouseMove(window.windowHandle(), to);
    QTest::mouseRelease(window.windowHandle(), Qt::LeftButton, Qt::NoModifier, to);
    QVERIFY(!valueLabel->selectedText().isEmpty());
    QCOMPARE(photoMoves.count(), 0);
    QCOMPARE(hover(canvasEdit, canvasEdit->rect().center()), canvasEdit);
    QCOMPARE(canvasEdit->cursor().shape(), Qt::PointingHandCursor);
    QCOMPARE(edit->cursor().shape(), Qt::PointingHandCursor);
    const QPoint onPhoto = valueLabel->mapTo(preview, QPoint(valueLabel->width() / 2, valueLabel->height() + 12));
    QCOMPARE(hover(preview, onPhoto), preview);
    QCOMPARE(preview->cursor().shape(), Qt::OpenHandCursor);
    QTimer::singleShot(0, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        auto *value = dialog->findChild<QDoubleSpinBox *>(QStringLiteral("referenceLength"));
        QCOMPARE(value->value(), 20);
        value->setValue(25);
        dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
    });
    QTest::mouseClick(canvasEdit, Qt::LeftButton);
    QVERIFY(std::abs(width->value() - 25 * selectionWidth / 100) < 0.02);
    QCOMPARE(valueLabel->text(), QStringLiteral("25.000 mm"));
    auto *height = window.findChild<QDoubleSpinBox *>(QStringLiteral("imageHeight"));
    const QSizeF beforeRotation(width->value(), height->value());
    window.findChild<QAction *>(QStringLiteral("rotatePhotoRight"))->trigger();
    QCOMPARE(QSizeF(width->value(), height->value()), beforeRotation.transposed());
    QVERIFY(!width->isEnabled() && valueLabel->isVisible());
    QCOMPARE(valueLabel->text(), QStringLiteral("25.000 mm"));
    window.findChild<QAction *>(QStringLiteral("rotatePhotoLeft"))->trigger();
    QCOMPARE(QSizeF(width->value(), height->value()), beforeRotation);
    QTimer::singleShot(0, [] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        QCOMPARE(dialog->findChild<QDoubleSpinBox *>(QStringLiteral("referenceLength"))->value(), 25);
        dialog->reject();
    });
    QTest::mouseClick(edit, Qt::LeftButton);
    marker->setChecked(false);
    QVERIFY(!valueLabel->isVisible() && !canvasEdit->isVisible() && edit->isVisible());
    gray->setChecked(true);
    const double calibratedWidth = width->value();
    line->trigger();
    QVERIFY(marker->isHidden());
    QTest::keyClick(preview, Qt::Key_Escape);
    QVERIFY(marker->isVisible());
    remove->trigger();
    QVERIFY(edit->isHidden() && !canvasEdit->isVisible());
    QCOMPARE(width->value(), calibratedWidth);
    QVERIFY(width->isEnabled());
    QCOMPARE(fit->cursor().shape(), Qt::PointingHandCursor);

    window.findChild<QComboBox *>(QStringLiteral("outputDpi"))->setEditText(QStringLiteral("100"));
    QTimer::singleShot(0, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        dialog->findChild<QComboBox *>(QStringLiteral("exportFormat"))->setCurrentIndex(1);
        dialog->findChild<QLineEdit *>(QStringLiteral("exportFolder"))->setText(temp.path());
        dialog->findChild<QLineEdit *>(QStringLiteral("exportName"))->setText(QStringLiteral("grayscale"));
        dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
    });
    exportAction->trigger();
    QTRY_VERIFY(exportAction->isEnabled());
    const QImage exportedGray(temp.filePath(QStringLiteral("grayscale.png")));
    QVERIFY(!exportedGray.isNull());
    QVERIFY(exportedGray.isGrayscale());
    QCOMPARE(QSettings().value(QStringLiteral("exportFolder")).toString(), temp.path());
    polish->trigger();
    window.resize(840, 620);
    QCoreApplication::processEvents();
    verifyPlacement();
    QCOMPARE(measure->text(), QStringLiteral("Ustal skalę ze zdjęcia"));
    QCOMPARE(gray->text(), QStringLiteral("Skala szarości na wyjściu"));
    QCOMPARE(exportAction->text(), QStringLiteral("Eksportuj…"));
    QCOMPARE(window.findChild<QAction *>(QStringLiteral("rotatePhotoRight"))->text(), QStringLiteral("Obróć w prawo"));
    auto *presets = window.findChild<QComboBox *>(QStringLiteral("collagePreset"));
    QCOMPARE(presets->itemText(presets->findData(QStringLiteral("auto"))), QStringLiteral("Układ automatyczny"));
}

QTEST_MAIN(PasiuTests)
#include "unit.moc"
