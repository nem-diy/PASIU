#include "window.hpp"
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
#include "nativeprinter.hpp"
#include <QPlainTextEdit>
#endif
#include "export.hpp"
#include "preview.hpp"
#include "systemscanpanel.hpp"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColorSpace>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QFutureWatcher>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QImageReader>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenuBar>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QScopedValueRollback>
#include <QSplitter>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <algorithm>
#include <cmath>

namespace pasiu {
namespace {

class PaperPicker final : public QComboBox
{
public:
    void showPopup() override
    {
        auto *list = view();
        const auto metrics = list->fontMetrics();
        int longest = 0;
        for (int row = 0; row < count(); ++row) {
            longest = std::max(longest, metrics.horizontalAdvance(itemText(row)));
        }
        const int padding = list->verticalScrollBar()->sizeHint().width() + 2 * metrics.horizontalAdvance('M');
        list->setMinimumWidth(std::min(longest + padding, screen()->availableGeometry().width()));
        QComboBox::showPopup();
    }

protected:
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::ToolTip) {
            setToolTip(currentIndex() >= 0 ? currentText()
                : text("Select a printer in Layout and choose a supported paper size."));
        }
        return QComboBox::event(event);
    }
};

QDoubleSpinBox *millimeterBox(double minimum = 0)
{
    auto *box = new QDoubleSpinBox;
    box->setRange(minimum, MaxImageMm);
    box->setDecimals(2);
    box->setSuffix(QStringLiteral(" mm"));
    box->setSingleStep(1);
    box->setKeyboardTracking(false);
    return box;
}

QLabel *label(const QString &text = {})
{
    auto *result = new QLabel(text);
    result->setWordWrap(true);
    result->setTextFormat(Qt::PlainText);
    return result;
}

QScrollArea *scrollPanel(QWidget *content)
{
    auto *panel = new QScrollArea;
    panel->setFrameShape(QFrame::NoFrame);
    panel->setWidgetResizable(true);
    panel->setWidget(content);
    return panel;
}

const QMarginsF DefaultMargins(5, 5, 5, 5);

bool acceptsDpi(const Printer &printer, int dpi)
{
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    if (printer.uri.scheme() == nativePrinterScheme()) {
        return printer.rasterDpi.isEmpty() || printer.rasterDpi.contains(dpi);
    }
#endif
    return isDirectPrinter(printer.uri) || printer.pdf || printer.acceptsRasterDpi(dpi);
}

const char *scanColorName(const QString &mode)
{
    return mode == QStringLiteral("RGB24") ? "Color"
        : mode == QStringLiteral("Grayscale8") ? "Grayscale" : "Black and white";
}

QImage grayscalePreview(const QImage &source)
{
    if (!source.hasAlphaChannel()) {
        return source.convertToFormat(QImage::Format_Grayscale8);
    }
    QImage image = source.convertToFormat(QImage::Format_ARGB32);
    for (int row = 0; row < image.height(); ++row) {
        auto *pixels = reinterpret_cast<QRgb *>(image.scanLine(row));
        for (int column = 0; column < image.width(); ++column) {
            const QRgb pixel = pixels[column];
            const int gray = qGray(pixel);
            pixels[column] = qRgba(gray, gray, gray, qAlpha(pixel));
        }
    }
    return image;
}

QImage toSrgb(QImage image)
{
    const QColorSpace srgb(QColorSpace::SRgb);
    if (image.colorSpace().isValid() && image.colorSpace() != srgb) {
        QImage converted = image.convertedToColorSpace(srgb);
        if (!converted.isNull()) {
            return converted;
        }
    }
    return image;
}

QImage previewImage(const QImage &image)
{
    return image.width() > 1600 || image.height() > 1600
        ? image.scaled(1600, 1600, Qt::KeepAspectRatio, Qt::SmoothTransformation) : image;
}

bool showMessage(QWidget &parent, Theme theme, const QString &title, const QString &message, bool question = false)
{
    QMessageBox dialog(question ? QMessageBox::Question : QMessageBox::Warning, title, message,
                       question ? QMessageBox::Yes | QMessageBox::No : QMessageBox::Ok, &parent);
    dialog.setTextFormat(Qt::PlainText);
    dialog.setIconPixmap(breezeIcon(theme, question ? "dialog-question" : "dialog-warning").pixmap(32, 32));
    if (question) {
        dialog.button(QMessageBox::Yes)->setIcon(breezeIcon(theme, "dialog-ok"));
        dialog.button(QMessageBox::No)->setIcon(breezeIcon(theme, "dialog-cancel"));
        dialog.setDefaultButton(QMessageBox::No);
    } else {
        dialog.button(QMessageBox::Ok)->setIcon(breezeIcon(theme, "dialog-ok"));
    }
    return dialog.exec() == QMessageBox::Yes;
}

} // namespace

Window::Window(Language &language) : language_(language)
{
    qApp->installEventFilter(this);
    updateWindowTitle();
    setMinimumSize(720, 480);
    resize(1090, 740);

    auto *splitter = new QSplitter;
    preview_ = new Preview;
    localize([this] { preview_->retranslate(); });
    print_ = new QAction(text("Print"), this);
    print_->setShortcut(QKeySequence::Print);
    connect(print_, &QAction::triggered, this, &Window::printPhoto);
    tabs_ = new QTabWidget;
    tabs_->setMinimumWidth(310);
    tabs_->addTab(editorPanel(), text("Layout"));
    devices_ = scrollPanel(devicePanel());
    destination_->setModel(printers_->model());
    tabs_->addTab(scanTab_, text("Scan"));
    tabs_->addTab(devices_, text("Devices"));
    tabs_->addTab(scrollPanel(calibrationPanel()), text("Calibration"));
    localize([this] {
        tabs_->setTabText(0, text("Layout"));
        tabs_->setTabText(2, text("Devices"));
        tabs_->setTabText(1, text("Scan"));
        tabs_->setTabText(3, text("Calibration"));
    });
    connect(quality_, &QComboBox::currentIndexChanged, this, &Window::updateCalibration);
    connect(directFormat_, &QComboBox::currentIndexChanged, this, &Window::updateCalibration);
    usbTimer_.setInterval(2000);
    connect(&usbTimer_, &QTimer::timeout, this, &Window::refreshUsbDevices);
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int index) {
        if (tabs_->widget(index) == scanTab_) {
            updateScanMethod();
        }
        if (tabs_->widget(index) == devices_) {
#ifdef Q_OS_MACOS
            systemScan_->activate(false);
#endif
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
            findDevices();
#else
            refreshUsbDevices();
#endif
            usbTimer_.start();
        } else {
            usbTimer_.stop();
        }
    });
    splitter->addWidget(preview_);
    splitter->addWidget(tabs_);
    splitter->setStretchFactor(0, 1);
    splitter->setChildrenCollapsible(false);
    setCentralWidget(splitter);

    auto *toolbar = addToolBar(QString());
    localize(toolbar, &QWidget::setWindowTitle, "File");
    toolbar->setMovable(false);
    toolbar->setIconSize(QSize(22, 22));
    toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    auto *fileMenu = menuBar()->addMenu(QString());
    localize(fileMenu, &QMenu::setTitle, "&File");
    open_ = toolbar->addAction(text("Open photo"), this, &Window::chooseImage);
    open_->setShortcut(QKeySequence::Open);
    scanSetup_ = toolbar->addAction(text("Scan…"), this, &Window::showScanSetup);
    toolbar->addSeparator();
    save_ = toolbar->addAction(text("Export…"), this, &Window::exportPhoto);
    save_->setShortcut(QKeySequence::SaveAs);
    toolbar->addAction(print_);
    toolbar->addSeparator();
    rotateLeft_ = toolbar->addAction(QString(), this, [this] { rotatePhoto(false); });
    rotateRight_ = toolbar->addAction(QString(), this, [this] { rotatePhoto(true); });
    rotateLeft_->setObjectName(QStringLiteral("rotatePhotoLeft"));
    rotateRight_->setObjectName(QStringLiteral("rotatePhotoRight"));
    fileMenu->addActions({open_, scanSetup_, save_, print_});
    fileMenu->addSeparator();
    close_ = fileMenu->addAction(text("Close"), QKeySequence::Quit, this, &Window::close);
    localize(open_, &QAction::setText, "Open photo");
    localize(open_, &QAction::setToolTip, "Open one photo, or select several for a collage.");
    localize(scanSetup_, &QAction::setText, "Scan…");
    localize(save_, &QAction::setText, "Export…");
    localize(print_, &QAction::setText, "Print");
    localize(rotateLeft_, &QAction::setText, "Rotate left");
    localize(rotateRight_, &QAction::setText, "Rotate right");
    localize(rotateLeft_, &QAction::setToolTip, "Rotate the selected photo 90° counterclockwise");
    localize(rotateRight_, &QAction::setToolTip, "Rotate the selected photo 90° clockwise");
    localize(close_, &QAction::setText, "Close");

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    auto *licenses = new QAction(this);
    fileMenu->insertAction(close_, licenses);
    localize(licenses, &QAction::setText, "Third-party licenses…");
    connect(licenses, &QAction::triggered, this, [this] {
        QFile file(QStringLiteral(":/licenses/third-party.txt"));
        if (!file.open(QIODevice::ReadOnly)) return;
        QDialog dialog(this);
        dialog.setWindowTitle(text("Third-party licenses…"));
        auto *contents = new QPlainTextEdit(QString::fromUtf8(file.readAll()), &dialog);
        contents->setReadOnly(true);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        auto *layout = new QVBoxLayout(&dialog);
        layout->addWidget(contents);
        layout->addWidget(buttons);
        dialog.resize(640, 480);
        dialog.exec();
    });
#endif

    initHistory();
    auto *appearanceMenu = menuBar()->addMenu(QString());
    localize(appearanceMenu, &QMenu::setTitle, "&Appearance");
    auto *themes = new QActionGroup(this);
    auto *dark = appearanceMenu->addAction(text("Dark"));
    auto *light = appearanceMenu->addAction(text("Light"));
    localize(dark, &QAction::setText, "Dark");
    localize(light, &QAction::setText, "Light");
    for (auto *action : {dark, light}) {
        action->setCheckable(true);
        themes->addAction(action);
    }
    const bool lightTheme = settings_.value(QStringLiteral("theme")).toString() == QStringLiteral("light");
    (lightTheme ? light : dark)->setChecked(true);
    setTheme(lightTheme ? Theme::Light : Theme::Dark);
    connect(themes, &QActionGroup::triggered, this, [this, light](QAction *selected) {
        const bool lightTheme = selected == light;
        settings_.setValue(QStringLiteral("theme"), lightTheme ? QStringLiteral("light") : QStringLiteral("dark"));
        setTheme(lightTheme ? Theme::Light : Theme::Dark);
    });

    languageMenu_ = menuBar()->addMenu(QString());
    localize(languageMenu_, &QMenu::setTitle, "&Language");
    auto *languages = new QActionGroup(this);
    auto *english = languageMenu_->addAction(QStringLiteral("English"), this, [this] { changeLanguage(false); });
    auto *polish = languageMenu_->addAction(QStringLiteral("Polski"), this, [this] { changeLanguage(true); });
    for (auto *action : {english, polish}) {
        action->setCheckable(true);
        languages->addAction(action);
    }
    (language_.isPolish() ? polish : english)->setChecked(true);

    progress_ = new QProgressBar;
    progress_->setRange(0, 0);
    progress_->setTextVisible(false);
    progress_->setFixedWidth(105);
    statusBar()->addPermanentWidget(progress_);
    progress_->hide();
    connect(preview_, &Preview::openRequested, open_, &QAction::trigger);
    connect(preview_, &Preview::scanRequested, scanSetup_, &QAction::trigger);
    connect(preview_, &Preview::imagesDropped, this, [this](const QStringList &paths) {
        if (!busy_) {
            loadPhotos(paths, collageMode_->isChecked());
        }
    });
    connect(preview_, &Preview::collagePhotoClicked, this, [this](int index) {
        if (!busy_) {
            photoList_->setCurrentIndex(index);
        }
    });
    connect(preview_, &Preview::imageMoved, this, [this](QPointF position) {
        const QSignalBlocker leftBlock(left_);
        const QSignalBlocker topBlock(top_);
        left_->setValue(position.x());
        top_->setValue(position.y());
        updateLayout();
    });
    connect(preview_, &Preview::imageResized, this, [this](QSizeF size) { changeSize(size, keepRatio_->isChecked()); });
    connect(preview_, &Preview::referenceDrawn, this, [this](ScaleReference reference) {
        referenceTool_.reset();
        editReference(reference);
        updateReferenceHint();
    });
    connect(preview_, &Preview::referenceCancelled, this, [this] {
        referenceTool_.reset();
        updateReferenceHint();
    });

    connect(&ipp_, &IppClient::jobAccepted, this, &Window::idle);
    connect(&ipp_, &IppClient::failed, this, &Window::reportError);
    connect(&airScan_, &ScannerClient::scannerReady, this, [this](const Scanner &scanner) {
        scanner_ = scanner;
        settings_.setValue(QStringLiteral("scanner"), scanner.uri.toString());
        const QSignalBlocker colorBlock(scanColor_);
        scanColor_->clear();
        for (const QString &mode : scanner.colorModes()) {
            scanColor_->addItem(text(scanColorName(mode)), mode);
        }
        loadScanDpi();
        const QSignalBlocker widthBlock(scanWidth_);
        const QSignalBlocker heightBlock(scanHeight_);
        const auto minimum = scanRegionMm(scanner.minimum);
        const auto maximum = scanRegionMm(scanner.bed);
        scanWidth_->setRange(std::max(0.01, minimum.width()), maximum.width());
        scanHeight_->setRange(std::max(0.01, minimum.height()), maximum.height());
        scanWidth_->setValue(maximum.width());
        scanHeight_->setValue(maximum.height());
        loadScanRegions();
        idle(text("Scanner capabilities loaded."));
    });
    connect(&airScan_, &ScannerClient::imageReady, this, &Window::acceptScan);
    connect(&airScan_, &ScannerClient::failed, this, &Window::reportError);

    initPrinterDiscovery();
    connect(&scannerDiscovery_, &Discovery::deviceFound, this, [this](const QString &name, const QUrl &url) {
        addDiscoveredDevice(name, url, true);
    });
    connect(&scannerDiscovery_, &Discovery::finished, this, &Window::updateScannerControls);
    QTimer::singleShot(0, this, &Window::findDevices);
    loadOutputDpi(layout_.dpi);
    loadPaperChoices();
    previousEdit_ = editorState();
    const auto geometry = settings_.value(QStringLiteral("windowGeometry")).toByteArray();
    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
    }
}

void Window::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    if (initialPanelSized_) return;
    initialPanelSized_ = true;

    auto *splitter = qobject_cast<QSplitter *>(centralWidget());
    auto *panel = qobject_cast<QScrollArea *>(tabs_->currentWidget());
    const int frame = tabs_->width() - panel->width() + 2 * panel->frameWidth();
    const int content = panel->widget()->minimumSizeHint().width();
    const int scrollBarWidth = panel->verticalScrollBar()->sizeHint().width();
    const int panelWidth = std::max(tabs_->minimumWidth(), content + frame + scrollBarWidth);
    const int available = splitter->contentsRect().width() - splitter->handleWidth();
    splitter->setSizes({std::max(preview_->minimumWidth(), available - panelWidth), panelWidth});
}

bool Window::eventFilter(QObject *watched, QEvent *event)
{
    const auto type = event->type();
    if (type == QEvent::KeyPress && handleEditorShortcut(watched, static_cast<QKeyEvent *>(event))) return true;
    if (watched == destination_ && type == QEvent::Resize && refreshPrinters_) {
        refreshPrinters_->setFixedWidth(destination_->height());
    }
    if (event->type() == QEvent::Show || event->type() == QEvent::EnabledChange) {
        if (auto *button = qobject_cast<QAbstractButton *>(watched)) {
            button->setCursor(button->isEnabled() ? Qt::PointingHandCursor : Qt::ArrowCursor);
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void Window::closeEvent(QCloseEvent *event)
{
    settings_.setValue(QStringLiteral("windowGeometry"), saveGeometry());
    settings_.setValue(QStringLiteral("showDimensions"), showDimensions_->isChecked());
    settings_.setValue(QStringLiteral("showReference"), showReference_->isChecked());
    settings_.setValue(QStringLiteral("showPosition"), positionToggle_->isChecked());
    QMainWindow::closeEvent(event);
}

void Window::localize(std::function<void()> refresh)
{
    refresh();
    localized_.push_back(std::move(refresh));
}

QComboBox *Window::addPaperPicker(QFormLayout *form, const char *name)
{
    auto *picker = new PaperPicker;
    picker->setObjectName(QString::fromLatin1(name));
    picker->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    picker->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    auto *caption = new QLabel;
    localize(caption, &QLabel::setText, "Paper size");
    caption->setBuddy(picker);
    form->addRow(caption);
    form->addRow(picker);
    return picker;
}

void Window::addLocalizedRow(QFormLayout *form, const char *source, QWidget *field)
{
    auto *caption = new QLabel;
    caption->setBuddy(field);
    localize(caption, &QLabel::setText, source);
    form->addRow(caption, field);
}

void Window::changeLanguage(bool polish)
{
    language_.setPolish(polish);
    settings_.setValue(QStringLiteral("language"), polish ? QStringLiteral("pl") : QStringLiteral("en"));
    setLocale(QLocale());
    for (const auto &refresh : localized_) {
        refresh();
    }
    alignPhotoButtons();
    updatePaperLabels();
    updateDeviceLabels();
    loadScanRegions();
    updatePhotoList();
    systemScan_->retranslate();
    updateUsbStatus();
    for (int index = 0; index < printers_->count(); ++index) {
        const QString queue = printers_->itemData(index, Qt::UserRole + 1).toString();
        if (!queue.isEmpty()) {
            const bool usb = printers_->itemData(index, Qt::UserRole + 2).toBool();
            printers_->setItemText(index, text(usb ? "%1 · USB system queue" : "%1 · System queue").arg(queue));
        }
    }
    const auto discoveryMessage = discoveryStatus_->property("message").toByteArray();
    if (!discoveryMessage.isEmpty()) {
        discoveryStatus_->setText(text(discoveryMessage.constData()));
    }
    updateWindowTitle();
    syncPrinterPickers();
    statusBar()->clearMessage();
    updateLayout();
}

void Window::setTheme(Theme theme)
{
    theme_ = theme;
    QApplication::setPalette(breezePalette(theme));
    const QIcon openIcon = breezeIcon(theme, "document-open-folder");
    const QIcon scanIcon = breezeIcon(theme, "document-scan");
    open_->setIcon(openIcon);
    scanSetup_->setIcon(scanIcon);
    save_->setIcon(breezeIcon(theme, "document-export"));
    print_->setIcon(breezeIcon(theme, "document-print"));
    rotateLeft_->setIcon(breezeIcon(theme, "object-rotate-left"));
    rotateRight_->setIcon(breezeIcon(theme, "object-rotate-right"));
    close_->setIcon(breezeIcon(theme, "dialog-close"));
    findDevices_->setIcon(breezeIcon(theme, "edit-find"));
    refreshPrinters_->setIcon(findDevices_->icon());
    findScanners_->setIcon(breezeIcon(theme, "edit-find"));
    systemScan_->setIcons(breezeIcon(theme, "edit-find"), scanIcon, breezeIcon(theme, "dialog-cancel"));
    scan_->setIcon(scanIcon);
    referenceButton_->setIcon(breezeIcon(theme, "tool-measure"));
    alignPhotoButtons();
    drawLine_->setIcon(breezeIcon(theme, "draw-line"));
    drawSquare_->setIcon(breezeIcon(theme, "draw-rectangle"));
    editReference_->setIcon(breezeIcon(theme, "document-edit"));
    clearReference_->setIcon(breezeIcon(theme, "edit-clear"));
    positionToggle_->setIcon(breezeIcon(theme, positionToggle_->isChecked() ? "go-down" : "go-next"));
    preview_->setActionIcons(openIcon, scanIcon);
    addPhotos_->setIcon(openIcon);
    removePhoto_->setIcon(breezeIcon(theme, "edit-clear"));
}

void Window::alignPhotoButtons()
{
    const auto buttons = {fit_, center_, referenceButton_, editCrop_};
    QSize size;
    for (auto *button : buttons) size = size.expandedTo(button->sizeHint());
    for (auto *button : buttons) {
        button->setMinimumWidth(size.width());
        button->setFixedHeight(size.height());
    }
}

QWidget *Window::editorPanel()
{
    auto *container = new QWidget;
    auto *column = new QVBoxLayout(container);
    auto *destinationGroup = new QGroupBox;
    localize(destinationGroup, &QGroupBox::setTitle, "Destination");
    auto *destinationForm = new QVBoxLayout(destinationGroup);
    destination_ = new QComboBox;
    destination_->setObjectName(QStringLiteral("layoutPrinter"));
    destination_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    localize(destination_, &QWidget::setAccessibleName, "Printer");
    auto *destinationRow = new QHBoxLayout;
    destinationRow->addWidget(destination_, 1);
    destination_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    refreshPrinters_ = new QPushButton;
    refreshPrinters_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Minimum);
    refreshPrinters_->setFixedWidth(destination_->sizeHint().height());
    refreshPrinters_->setObjectName(QStringLiteral("refreshPrinters"));
    localize(refreshPrinters_, &QWidget::setToolTip, "Refresh printers");
    localize(refreshPrinters_, &QWidget::setAccessibleName, "Refresh printers");
    destinationRow->addWidget(refreshPrinters_);
    destinationForm->addLayout(destinationRow);
    connect(refreshPrinters_, &QPushButton::clicked, this, [this] { findDevices_->click(); });
    auto *printerSettings = new QPushButton;
    printerSettings->setObjectName(QStringLiteral("printerSettings"));
    localize(printerSettings, &QPushButton::setText, "Printer connection settings…");
    destinationForm->addWidget(printerSettings);
    connect(printerSettings, &QPushButton::clicked, this, [this] { showDeviceSetup(printerAddress_); });
    connect(destination_, &QComboBox::activated, this, &Window::choosePrinter);

    auto *layoutPrint = new QPushButton;
    layoutPrint->setObjectName(QStringLiteral("layoutPrint"));
    const auto syncPrintButton = [action = print_, layoutPrint] {
        layoutPrint->setText(action->text());
        layoutPrint->setIcon(action->icon());
        layoutPrint->setToolTip(action->toolTip());
        layoutPrint->setEnabled(action->isEnabled());
    };
    syncPrintButton();
    connect(print_, &QAction::changed, layoutPrint, syncPrintButton);
    connect(layoutPrint, &QPushButton::clicked, print_, &QAction::trigger);
    destinationForm->addWidget(layoutPrint);
    column->addWidget(destinationGroup);

    auto *photoGroup = new QGroupBox;
    localize(photoGroup, &QGroupBox::setTitle, "Photo");
    auto *photoLayout = new QVBoxLayout(photoGroup);
    collageMode_ = new QCheckBox;
    collageMode_->setObjectName(QStringLiteral("collageMode"));
    localize(collageMode_, &QCheckBox::setText, "Photo collage");
    photoLayout->addWidget(collageMode_);
    auto *collageOptions = collagePanel();
    collageOptions->hide();
    photoLayout->addWidget(collageOptions);
    auto *singlePhotoOptions = new QWidget;
    auto *imageForm = new QFormLayout(singlePhotoOptions);
    imageForm->setContentsMargins(0, 0, 0, 0);
    photoLayout->addWidget(singlePhotoOptions);
    width_ = millimeterBox(0.01);
    height_ = millimeterBox(0.01);
    width_->setObjectName(QStringLiteral("imageWidth"));
    height_->setObjectName(QStringLiteral("imageHeight"));
    width_->setValue(layout_.imageMm.width());
    height_->setValue(layout_.imageMm.height());
    left_ = millimeterBox();
    left_->setObjectName(QStringLiteral("photoOffsetX"));
    top_ = millimeterBox();
    keepRatio_ = new QCheckBox;
    keepRatio_->setChecked(true);
    lockPosition_ = new QCheckBox;
    showDimensions_ = new QCheckBox;
    showDimensions_->setObjectName(QStringLiteral("showDimensions"));
    showDimensions_->setChecked(settings_.value(QStringLiteral("showDimensions"), false).toBool());
    showReference_ = new QCheckBox;
    showReference_->setObjectName(QStringLiteral("showReference"));
    showReference_->setChecked(settings_.value(QStringLiteral("showReference"), true).toBool());
    fit_ = new QPushButton;
    fit_->setObjectName(QStringLiteral("fitToSheet"));
    center_ = new QPushButton;
    center_->setObjectName(QStringLiteral("centerPhoto"));
    referenceButton_ = new QPushButton;
    referenceButton_->setObjectName(QStringLiteral("scaleReference"));
    referenceHint_ = label();
    referenceHint_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    referenceHint_->setCursor(Qt::IBeamCursor);
    referenceHint_->hide();
    auto *referenceMenu = new QMenu(referenceButton_);
    drawLine_ = referenceMenu->addAction(QString(), this, [this] { chooseReference(ReferenceShape::Line); });
    drawSquare_ = referenceMenu->addAction(QString(), this, [this] { chooseReference(ReferenceShape::Square); });
    referenceMenu->addSeparator();
    editReference_ = referenceMenu->addAction(QString(), this, [this] {
        if (reference_) {
            preview_->cancelReference();
            editReference(*reference_);
        }
    });
    clearReference_ = referenceMenu->addAction(QString(), this, &Window::clearReference);
    referenceButton_->setMenu(referenceMenu);
    localize(referenceButton_, &QPushButton::setText, "Scale from reference");
    localize(drawLine_, &QAction::setText, "Draw a line");
    localize(drawSquare_, &QAction::setText, "Draw a square");
    localize(editReference_, &QAction::setText, "Edit reference length…");
    localize(clearReference_, &QAction::setText, "Remove reference");
    positionToggle_ = new QToolButton;
    positionToggle_->setObjectName(QStringLiteral("positionOptions"));
    positionToggle_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    positionToggle_->setCheckable(true);
    positionToggle_->setAutoRaise(true);
    localize(keepRatio_, &QCheckBox::setText, "Keep aspect ratio");
    localize(lockPosition_, &QCheckBox::setText, "Lock position");
    localize(showDimensions_, &QCheckBox::setText, "Show dimension lines");
    localize(showReference_, &QCheckBox::setText, "Show reference on preview");
    localize(fit_, &QPushButton::setText, "Fit to sheet");
    center_->setText(text("Center on sheet"));
    localize(positionToggle_, &QToolButton::setText, "Position and offsets");
    addLocalizedRow(imageForm, "&Width", width_);
    addLocalizedRow(imageForm, "&Height", height_);
    imageForm->addRow(keepRatio_);
    editCrop_ = new QPushButton;
    editCrop_->setObjectName(QStringLiteral("editCrop"));
    localize(editCrop_, &QPushButton::setText, "Crop photo…");
    connect(editCrop_, &QPushButton::clicked, this, &Window::editCrop);
    auto *placementActions = new QGridLayout;
    placementActions->setColumnStretch(0, 1);
    placementActions->setColumnStretch(1, 1);
    placementActions->addWidget(fit_, 0, 0);
    placementActions->addWidget(center_, 0, 1);
    placementActions->addWidget(referenceButton_, 1, 0);
    placementActions->addWidget(editCrop_, 1, 1);
    imageForm->addRow(placementActions);
    auto *referenceRow = new QHBoxLayout;
    editReferenceButton_ = new QToolButton;
    editReferenceButton_->setObjectName(QStringLiteral("editReferenceButton"));
    editReferenceButton_->setDefaultAction(editReference_);
    preview_->setReferenceEditAction(editReference_);
    localize(editReferenceButton_, &QWidget::setAccessibleName, "Edit reference length…");
    editReferenceButton_->hide();
    referenceRow->addWidget(referenceHint_, 1);
    referenceRow->addWidget(editReferenceButton_);
    imageForm->addRow(referenceRow);
    imageForm->addRow(showReference_);
    imageForm->addRow(showDimensions_);
    imageForm->addRow(positionToggle_);
    auto *positionOptions = new QWidget;
    auto *positionForm = new QFormLayout(positionOptions);
    positionForm->setContentsMargins(0, 0, 0, 0);
    addLocalizedRow(positionForm, "From left", left_);
    addLocalizedRow(positionForm, "From top", top_);
    positionForm->addRow(lockPosition_);
    imageForm->addRow(positionOptions);
    const auto showPosition = [this, positionOptions](bool visible) {
        positionOptions->setVisible(visible);
        positionToggle_->setIcon(breezeIcon(theme_, visible ? "go-down" : "go-next"));
    };
    connect(positionToggle_, &QToolButton::toggled, this, showPosition);
    positionToggle_->setChecked(settings_.value(QStringLiteral("showPosition"), false).toBool());
    showPosition(positionToggle_->isChecked());
    column->addWidget(photoGroup);

    auto *paperGroup = new QGroupBox;
    localize(paperGroup, &QGroupBox::setTitle, "Paper and output");
    paperForm_ = new QFormLayout(paperGroup);
    paperForm_->setRowWrapPolicy(QFormLayout::WrapLongRows);
    paper_ = addPaperPicker(paperForm_, "paperSize");
    margins_ = label();
    paperWidth_ = millimeterBox(1);
    paperHeight_ = millimeterBox(1);
    paperWidth_->setValue(layout_.paperMm.width());
    paperHeight_->setValue(layout_.paperMm.height());
    paperWidth_->setObjectName(QStringLiteral("paperWidth"));
    paperHeight_->setObjectName(QStringLiteral("paperHeight"));
    offlineBorderless_ = new QCheckBox;
    grayscale_ = new QCheckBox;
    grayscale_->setObjectName(QStringLiteral("grayscaleOutput"));
    grayscale_->setChecked(settings_.value(QStringLiteral("grayscaleOutput"), false).toBool());
    quality_ = new QComboBox;
    quality_->setObjectName(QStringLiteral("printQuality"));
    dpi_ = new QComboBox;
    dpi_->setObjectName(QStringLiteral("outputDpi"));
    dpi_->setEditable(true);
    dpi_->setInsertPolicy(QComboBox::NoInsert);
    auto *outputDpiValidator = new QIntValidator(MinOutputDpi, MaxOutputDpi, dpi_);
    outputDpiValidator->setLocale(QLocale::c());
    dpi_->setValidator(outputDpiValidator);
    poster_ = new QCheckBox;
    poster_->setObjectName(QStringLiteral("poster"));
    overlap_ = new QDoubleSpinBox;
    overlap_->setRange(0, 99.9);
    overlap_->setDecimals(1);
    overlap_->setValue(layout_.overlapPercent);
    overlap_->setSuffix(QStringLiteral(" %"));
    localize(offlineBorderless_, &QCheckBox::setText, "Borderless");
    localize(grayscale_, &QCheckBox::setText, "Grayscale output");
    localize(poster_, &QCheckBox::setText, "Tile across sheets");
    localize(overlap_, &QWidget::setToolTip, "Percentage of the printable width and height on each sheet.");
    overlap_->setKeyboardTracking(false);
    addLocalizedRow(paperForm_, "Paper width", paperWidth_);
    addLocalizedRow(paperForm_, "Paper height", paperHeight_);
    paperForm_->addRow(margins_);
    paperForm_->addRow(offlineBorderless_);
    addLocalizedRow(paperForm_, "Output resolution (DPI)", dpi_);
    addLocalizedRow(paperForm_, "Print quality", quality_);
    paperForm_->addRow(grayscale_);
    paperForm_->addRow(poster_);
    addLocalizedRow(paperForm_, "Overlap", overlap_);
    summary_ = label();
    validation_ = label();
    paperForm_->addRow(summary_);
    paperForm_->addRow(validation_);
    column->addWidget(paperGroup);
    column->addStretch();

    connect(width_, &QDoubleSpinBox::valueChanged, this, [this](double width) {
        const double height = keepRatio_->isChecked() && !image_.isNull()
            ? width * linkedPhotoSize().height() / linkedPhotoSize().width() : height_->value();
        changeSize({width, height}, keepRatio_->isChecked());
    });
    connect(height_, &QDoubleSpinBox::valueChanged, this, [this](double height) {
        const double width = keepRatio_->isChecked() && !image_.isNull()
            ? height * linkedPhotoSize().width() / linkedPhotoSize().height() : width_->value();
        changeSize({width, height}, keepRatio_->isChecked());
    });
    connect(keepRatio_, &QCheckBox::toggled, this, [this](bool keep) {
        changeSize({width_->value(), height_->value()}, keep);
    });
    connect(fit_, &QPushButton::clicked, this, &Window::fitImage);
    connect(center_, &QPushButton::clicked, this, &Window::centerImage);
    connect(left_, &QDoubleSpinBox::valueChanged, this, &Window::updateLayout);
    connect(top_, &QDoubleSpinBox::valueChanged, this, &Window::updateLayout);
    connect(lockPosition_, &QCheckBox::toggled, this, &Window::updateLayout);
    connect(showDimensions_, &QCheckBox::toggled, this, &Window::updateLayout);
    connect(showReference_, &QCheckBox::toggled, this, [this](bool visible) {
        preview_->setReference(reference_, visible);
    });
    connect(paper_, &QComboBox::currentIndexChanged, this, &Window::updatePaperLayout);
    connect(paperWidth_, &QDoubleSpinBox::valueChanged, this, &Window::updatePaperLayout);
    connect(paperHeight_, &QDoubleSpinBox::valueChanged, this, &Window::updatePaperLayout);
    connect(offlineBorderless_, &QCheckBox::toggled, this, &Window::updatePaperLayout);
    connect(dpi_, &QComboBox::currentTextChanged, this, [this] {
        outputDpiEdited_ = true;
        updateLayout();
    });
    connect(dpi_->lineEdit(), &QLineEdit::editingFinished, this, [this] {
        dpi_->setEditText(QString::number(layout_.dpi));
    });
    connect(grayscale_, &QCheckBox::toggled, this, [this](bool enabled) {
        settings_.setValue(QStringLiteral("grayscaleOutput"), enabled);
        updateLayout();
    });
    connect(poster_, &QCheckBox::toggled, this, &Window::updateLayout);
    connect(overlap_, &QDoubleSpinBox::valueChanged, this, &Window::updateLayout);
    connect(collageMode_, &QCheckBox::toggled, this, [this, singlePhotoOptions, collageOptions](bool enabled) {
        if (enabled) {
            preview_->cancelReference();
            const QSignalBlocker presetBlock(collagePreset_), pageBlock(collagePage_), photoBlock(photoList_);
            collagePreset_->setCurrentIndex(collagePreset_->findData(DefaultCollageGrid));
            collagePage_->setValue(1);
            if (photoList_->count()) {
                photoList_->setCurrentIndex(0);
            }
        }
        singlePhotoOptions->setVisible(!enabled);
        collageOptions->setVisible(enabled);
        updateLayout();
    });
    return scrollPanel(container);
}

QWidget *Window::devicePanel()
{
    auto *container = new QWidget;
    auto *column = new QVBoxLayout(container);
    findDevices_ = new QPushButton;
    localize(findDevices_, &QPushButton::setText, "Find printers");
    discoveryStatus_ = label();
    discoveryStatus_->hide();
    column->addWidget(findDevices_);
    column->addWidget(discoveryStatus_);
    connect(findDevices_, &QPushButton::clicked, this, [this] {
        chooseAutomatically_ = printer_.uri.isEmpty();
        findDevices();
    });

    auto *usbGroup = new QGroupBox;
    localize(usbGroup, &QGroupBox::setTitle, "USB devices");
    auto *usbLayout = new QVBoxLayout(usbGroup);
    usbStatus_ = label(text("No USB printers or scanners found."));
    usbStatus_->setObjectName(QStringLiteral("usbDevices"));
    usbLayout->addWidget(usbStatus_);
    column->addWidget(usbGroup);

    auto *printerGroup = new QGroupBox;
    localize(printerGroup, &QGroupBox::setTitle, "Printer");
    printerForm_ = new QFormLayout(printerGroup);
    printers_ = new QComboBox;
    printers_->setObjectName(QStringLiteral("discoveredPrinters"));
    printers_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    printers_->setMinimumContentsLength(12);
    localize(printers_, &QComboBox::setPlaceholderText, "Choose a printer…");
    printerForm_->addRow(printers_);
    printerAddress_ = new QLineEdit(settings_.value(QStringLiteral("printer")).toString());
    printerAddress_->setObjectName(QStringLiteral("printerAddress"));
    localize(printerAddress_, &QLineEdit::setPlaceholderText, "ipp://printer.local/ipp/print");
    localize(printerAddress_, &QLineEdit::setToolTip,
        "Use ipp:// or ipps:// for IPP, socket://host:9100 for RAW, or lpd://host/queue for LPD.");
    directFormat_ = new QComboBox;
    directFormat_->setObjectName(QStringLiteral("directPrintFormat"));
    directFormat_->addItem(QStringLiteral("PostScript"), int(DirectFormat::PostScript));
    directFormat_->addItem(QStringLiteral("PDF"), int(DirectFormat::Pdf));
    directFormat_->setCurrentIndex(std::max(0, directFormat_->findData(
        settings_.value(QStringLiteral("directFormat"), int(DirectFormat::PostScript)))));
    connectPrinter_ = new QPushButton;
    localize(connectPrinter_, &QPushButton::setText, "Connect printer");
    printerLabel_ = label();
    addLocalizedRow(printerForm_, "Manual address", printerAddress_);
    addLocalizedRow(printerForm_, "Direct print format", directFormat_);
    printerForm_->addRow(connectPrinter_);
    printerForm_->addRow(printerLabel_);
    column->addWidget(printerGroup);

    auto *scanContainer = new QWidget;
    auto *scanColumn = new QVBoxLayout(scanContainer);
    advancedScan_ = new QCheckBox;
    advancedScan_->setObjectName(QStringLiteral("advancedScan"));
    localize(advancedScan_, &QCheckBox::setText, "Advanced options");
    scanMethod_ = new QComboBox;
    scanMethod_->setObjectName(QStringLiteral("scanMethod"));
    scanMethod_->addItem(QString());
    scanMethod_->addItem(QString());
#ifdef Q_OS_LINUX
    scanMethod_->addItem(QString());
#endif
    localize([this] {
        scanMethod_->setAccessibleName(text("Scanner connection"));
        scanMethod_->setItemText(0, text("System scanner"));
        scanMethod_->setItemText(1, text("Network scanner (eSCL / AirScan)"));
#ifdef Q_OS_LINUX
        scanMethod_->setItemText(2, text("SANE device by name"));
#endif
    });
    scanMethod_->hide();
    systemScan_ = new SystemScanPanel;
    scanColumn->addWidget(scanMethod_);
    scanColumn->addWidget(systemScan_);
    auto *scannerGroup = new QGroupBox;
    networkScan_ = new QWidget;
    auto *networkColumn = new QVBoxLayout(networkScan_);
    networkColumn->setContentsMargins(0, 0, 0, 0);
    networkColumn->addWidget(scannerGroup);
    networkScan_->hide();
    localize(scannerGroup, &QGroupBox::setTitle, "eSCL scanner");
    auto *connection = new QFormLayout(scannerGroup);
    connection->setRowWrapPolicy(QFormLayout::WrapLongRows);
    auto *scanSettings = new QGroupBox;
    localize(scanSettings, &QGroupBox::setTitle, "Scan settings");
    networkColumn->addWidget(scanSettings);
    scannerForm_ = new QFormLayout(scanSettings);
    scannerForm_->setRowWrapPolicy(QFormLayout::WrapLongRows);
    findScanners_ = new QPushButton;
    localize(findScanners_, &QPushButton::setText, "Find network scanners");
    connection->addRow(findScanners_);
    networkSearchStatus_ = label();
    networkSearchStatus_->hide();
    connection->addRow(networkSearchStatus_);
    scanners_ = new QComboBox;
    scanners_->setObjectName(QStringLiteral("discoveredScanners"));
    scanners_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    scanners_->setMinimumContentsLength(12);
    localize(scanners_, &QComboBox::setPlaceholderText, "Choose a scanner…");
    connection->addRow(scanners_);
    scannerAddress_ = new QLineEdit(settings_.value(QStringLiteral("scanner")).toString());
    scannerAddress_->setObjectName(QStringLiteral("scannerAddress"));
    localize(scannerAddress_, &QLineEdit::setPlaceholderText, "http://scanner.local/eSCL");
    connectScanner_ = new QPushButton;
    localize(connectScanner_, &QPushButton::setText, "Connect scanner");
    scannerLabel_ = label();
    scanValidation_ = label();
    scanRegion_ = new QComboBox;
    scanRegion_->setObjectName(QStringLiteral("scanRegion"));
    scanRegion_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    scanRegion_->setMinimumContentsLength(12);
    scanWidth_ = millimeterBox(0.01);
    scanHeight_ = millimeterBox(0.01);
    scanColor_ = new QComboBox;
    scanColor_->setObjectName(QStringLiteral("scanColor"));
    scanDpi_ = new QComboBox;
    scanDpi_->setObjectName(QStringLiteral("scanDpi"));
    scanDpi_->setEditable(true);
    scanDpi_->setInsertPolicy(QComboBox::NoInsert);
    auto *dpiValidator = new QIntValidator(1, 2400, scanDpi_);
    dpiValidator->setLocale(QLocale::c());
    scanDpi_->setValidator(dpiValidator);
    scan_ = new QPushButton;
    scan_->setObjectName(QStringLiteral("scanNetworkPage"));
    localize(scan_, &QPushButton::setText, "Scan into editor");
    addLocalizedRow(connection, "Manual address", scannerAddress_);
    connection->addRow(connectScanner_);
    scannerForm_->addRow(scannerLabel_);
    addLocalizedRow(scannerForm_, "Scan area", scanRegion_);
    addLocalizedRow(scannerForm_, "Scan width", scanWidth_);
    addLocalizedRow(scannerForm_, "Scan height", scanHeight_);
    addLocalizedRow(scannerForm_, "Scan color", scanColor_);
    addLocalizedRow(scannerForm_, "Resolution (DPI)", scanDpi_);
    scannerForm_->addRow(scanValidation_);
    scannerForm_->addRow(scan_);
    scanColumn->addWidget(networkScan_);
    scanColumn->addWidget(advancedScan_);
    scanColumn->addStretch();
    scanTab_ = scrollPanel(scanContainer);
    scanTab_->setObjectName(QStringLiteral("scanTab"));
    column->addStretch();
    connect(advancedScan_, &QCheckBox::toggled, this, &Window::updateScanMethod);
    connect(scanMethod_, &QComboBox::currentIndexChanged, this, &Window::updateScanMethod);
    connect(findScanners_, &QPushButton::clicked, this, [this] {
        if (scannerDiscovery_.active()) {
            return;
        }
        scanners_->clear();
        scannerSearchStarted_ = true;
        scannerDiscovery_.start(Discovery::Kind::Scanners);
        updateActions();
    });
    connect(systemScan_, &SystemScanPanel::scanStarted, this, [this] { busy(text("Scanning…")); });
    connect(systemScan_, &SystemScanPanel::scanStopped, this, [this] { idle({}); });
#ifdef Q_OS_MACOS
    connect(systemScan_, &SystemScanPanel::devicesChanged, this, &Window::updateUsbStatus);
#endif
    connect(systemScan_, &SystemScanPanel::imageReady, this, &Window::acceptScan);
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    connect(systemScan_, &SystemScanPanel::pagesReady, this, &Window::acceptScans);
#endif

    connect(connectPrinter_, &QPushButton::clicked, this, &Window::connectPrinter);
    connect(directFormat_, &QComboBox::currentIndexChanged, this, [this] {
        settings_.setValue(QStringLiteral("directFormat"), directFormat_->currentData());
    });
    connect(connectScanner_, &QPushButton::clicked, this, &Window::connectScanner);
    connect(printerAddress_, &QLineEdit::returnPressed, this, &Window::connectPrinter);
    connect(scannerAddress_, &QLineEdit::returnPressed, this, &Window::connectScanner);
    connect(printers_, &QComboBox::activated, this, &Window::choosePrinter);
    connect(printerAddress_, &QLineEdit::textEdited, this, [this] {
        chooseAutomatically_ = false;
        cancelPrinterProbe();
        syncPrinterPickers();
    });
    connect(scanners_, &QComboBox::activated, this, [this](int index) {
        scannerAddress_->setText(scanners_->itemData(index).toUrl().toString(QUrl::FullyEncoded));
        connectScanner();
    });
    connect(scan_, &QPushButton::clicked, this, &Window::startScan);
    connect(scanRegion_, &QComboBox::currentIndexChanged, this, &Window::updateActions);
    connect(scanWidth_, &QDoubleSpinBox::valueChanged, this, &Window::updateActions);
    connect(scanHeight_, &QDoubleSpinBox::valueChanged, this, &Window::updateActions);
    connect(scanDpi_, &QComboBox::currentTextChanged, this, &Window::updateActions);
    connect(scanDpi_, &QComboBox::currentTextChanged, this, &Window::updateDeviceLabels);
    connect(scanColor_, &QComboBox::currentIndexChanged, this, [this] {
        loadScanDpi(scanDpi_->currentText().toInt());
        updateActions();
    });
    connect(printerAddress_, &QLineEdit::textChanged, this, [this] {
        if (!printer_.uri.isEmpty()) {
            printer_ = {};
            activeUsbPrinter_.reset();
            printerLabel_->clear();
            loadOutputDpi(layout_.dpi);
            loadPaperChoices();
        }
        syncPrinterPickers();
        updateActions();
    });
    connect(scannerAddress_, &QLineEdit::textChanged, this, [this] {
        scanner_ = {};
        scannerLabel_->clear();
        loadScanRegions();
        const QSignalBlocker colorBlock(scanColor_);
        scanColor_->clear();
        scanDpi_->clear();
        updateActions();
    });
    return container;
}

void Window::chooseImage()
{
    const QString folder = settings_.value(QStringLiteral("imageFolder"),
        QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).toString();
    const QStringList paths = QFileDialog::getOpenFileNames(this, text("Open photos"), folder,
        text("Images (*.jpg *.jpeg *.png *.bmp *.tif *.tiff *.webp);;All files (*)"));
    openImages(paths);
}

void Window::openImage(const QString &path)
{
    openImages({path});
}

void Window::openImages(const QStringList &paths)
{
    loadPhotos(paths, false);
}

void Window::chooseCollagePhotos()
{
    const QString folder = settings_.value(QStringLiteral("imageFolder"),
        QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).toString();
    loadPhotos(QFileDialog::getOpenFileNames(this, text("Add photos…"), folder,
        text("Images (*.jpg *.jpeg *.png *.bmp *.tif *.tiff *.webp);;All files (*)")), true);
}

void Window::loadPhotos(const QStringList &paths, bool append)
{
    if (paths.isEmpty() || busy_) {
        return;
    }
    QList<QImage> images;
    for (const QString &path : paths) {
        QImageReader reader(path);
        reader.setAutoTransform(true);
        QImage image = reader.read();
        if (image.isNull()) {
            reportError(text("Could not open %1. %2").arg(path, reader.errorString()));
            return;
        }
        images.append(toSrgb(std::move(image)));
    }
    const bool useCollage = collageMode_->isChecked() || append || paths.size() > 1;
    {
        QScopedValueRollback mute(historyMuted_, true);
        collageMode_->setChecked(useCollage);
    }
    if (!append) {
        layout_.collage.additionalPhotos.clear();
        additionalPaths_.clear();
        collageThumbnails_.clear();
        grayCollageThumbnails_.clear();
    }
    int first = 0;
    if (!append || image_.isNull()) {
        imagePath_ = QFileInfo(paths.first()).absoluteFilePath();
        setImage(images.first());
        first = 1;
    }
    for (int i = first; i < images.size(); ++i) {
        layout_.collage.additionalPhotos.append(images.at(i));
        collageThumbnails_.append(previewImage(images.at(i)));
        additionalPaths_.append(QFileInfo(paths.at(i)).absoluteFilePath());
    }
    settings_.setValue(QStringLiteral("imageFolder"), QFileInfo(paths.first()).absolutePath());
    updatePhotoList();
    updateLayout();
    if (useCollage) {
        const int firstNewPhoto = append ? photoList_->count() - int(images.size()) : 0;
        selectCollagePhoto(firstNewPhoto);
    }
    tabs_->setCurrentIndex(0);
    recordEdit();
}

void Window::updateWindowTitle()
{
    const QString name = QApplication::applicationDisplayName();
    if (image_.isNull()) {
        setWindowTitle(name);
        return;
    }
    const QString document = imagePath_.isEmpty() ? text("Scan") : QFileInfo(imagePath_).fileName();
    setWindowTitle(QStringLiteral("%1 - %2").arg(document, name));
}

void Window::setImage(QImage image)
{
    cropAspect_.reset();
    layout_.cropPosition = {0.5, 0.5};
    layout_.cropZoom = 1;
    image_ = toSrgb(std::move(image));
    preview_->setReferenceSource(image_);
    thumbnail_ = previewImage(image_);
    grayscaleThumbnail_ = {};
    preview_->cancelReference();
    reference_.reset();
    preciseImageSize_.reset();
    fittedToPage_ = false;
    preview_->setReference(std::nullopt);
    updateWindowTitle();
    if (image_.isNull()) {
        updateLayout();
        return;
    }
    const QSignalBlocker widthBlock(width_);
    const QSignalBlocker heightBlock(height_);
    const QSignalBlocker leftBlock(left_);
    const QSignalBlocker topBlock(top_);
    left_->setValue(0);
    top_->setValue(0);
    width_->setValue(image_.width() > image_.height() ? 150 : 100);
    height_->setValue(width_->value() * image_.height() / image_.width());
    fitImage();
}

void Window::acceptScan(const QImage &image)
{
    acceptScans({image});
}

void Window::acceptScans(const QList<QImage> &pages)
{
    if (pages.isEmpty()) return;
    const bool append = collageMode_->isChecked() && !image_.isNull();
    if (pages.size() > 1) {
        QScopedValueRollback mute(historyMuted_, true);
        collageMode_->setChecked(true);
    }
    if (!append) {
        layout_.collage.additionalPhotos.clear();
        additionalPaths_.clear();
        collageThumbnails_.clear();
        grayCollageThumbnails_.clear();
        imagePath_.clear();
        setImage(pages.first());
    }
    for (qsizetype index = append ? 0 : 1; index < pages.size(); ++index) {
        const QImage photo = toSrgb(pages.at(index));
        layout_.collage.additionalPhotos.append(photo);
        collageThumbnails_.append(previewImage(photo));
        additionalPaths_.append(QString());
    }
    updatePhotoList();
    updateLayout();
    if (collageMode_->isChecked()) {
        selectCollagePhoto(photoList_->count() - 1);
    }
    tabs_->setCurrentIndex(0);
    recordEdit();
    idle(text("Scan loaded into the editor."));
}

void Window::rotatePhoto(bool clockwise)
{
    const int index = collageMode_->isChecked() ? photoList_->currentIndex() : 0;
    if (busy_ || image_.isNull() || index < 0 || index > layout_.collage.additionalPhotos.size()) {
        return;
    }
    const QImage &source = index == 0 ? image_ : layout_.collage.additionalPhotos.at(index - 1);
    QImage rotated = source.transformed(QTransform().rotate(clockwise ? 90 : -90));
    if (rotated.isNull()) {
        reportError(text("There is not enough memory to rotate this photo."));
        return;
    }
    rotated.setDotsPerMeterX(source.dotsPerMeterY());
    rotated.setDotsPerMeterY(source.dotsPerMeterX());
    if (index == 0) {
        preview_->cancelReference();
        const QPointF position = layout_.cropPosition;
        layout_.cropPosition = clockwise ? QPointF(1 - position.y(), position.x())
                                         : QPointF(position.y(), 1 - position.x());
        if (cropAspect_) {
            cropAspect_->transpose();
        }
        image_ = std::move(rotated);
        preview_->setReferenceSource(image_);
        thumbnail_ = previewImage(image_);
        grayscaleThumbnail_ = {};
        if (reference_) {
            reference_ = reference_->quarterTurn(clockwise);
            preview_->setReference(reference_, showReference_->isChecked());
        }
        if (preciseImageSize_) {
            preciseImageSize_->transpose();
        }
        const QSizeF size = layout_.imageMm.size().transposed();
        const QSignalBlocker widthBlock(width_), heightBlock(height_);
        width_->setValue(size.width());
        height_->setValue(size.height());
    } else {
        layout_.collage.additionalPhotos[index - 1] = std::move(rotated);
        collageThumbnails_[index - 1] = previewImage(layout_.collage.additionalPhotos.at(index - 1));
        if (index - 1 < grayCollageThumbnails_.size()) {
            grayCollageThumbnails_[index - 1] = grayscalePreview(collageThumbnails_.at(index - 1));
        }
    }
    setPhotoIcon(index, index == 0 ? thumbnail_ : collageThumbnails_.at(index - 1));
    if (index == 0 && fittedToPage_ && !poster_->isChecked() && layout_.imageMm.topLeft().isNull()) {
        fitImage();
    } else {
        updateLayout();
    }
    recordEdit();
}

void Window::changeSize(QSizeF size, bool keepRatio)
{
    if (reference_) {
        return;
    }
    fittedToPage_ = false;
    preciseImageSize_.reset();
    if (keepRatio && !image_.isNull()) {
        const QSizeF aspect = linkedPhotoSize();
        const double ratio = aspect.width() / aspect.height();
        const double maxWidth = std::min(MaxImageMm, MaxImageMm * ratio);
        const double minWidth = std::min(maxWidth, std::max(0.01, 0.01 * ratio));
        const double width = std::clamp(size.width(), minWidth, maxWidth);
        size = {width, width / ratio};
    }
    const QSignalBlocker widthBlock(width_);
    const QSignalBlocker heightBlock(height_);
    width_->setValue(size.width());
    height_->setValue(size.height());
    updateLayout();
}

void Window::chooseReference(ReferenceShape shape)
{
    if (busy_ || image_.isNull()) {
        return;
    }
    referenceTool_ = shape;
    preview_->beginReference(shape);
    updateReferenceHint();
}

void Window::editReference(ScaleReference reference)
{
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("referenceLengthDialog"));
    dialog.setWindowTitle(text(reference.shape == ReferenceShape::Line ? "Line length" : "Square side length"));
    auto *form = new QFormLayout(&dialog);
    auto *amount = new QDoubleSpinBox;
    amount->setObjectName(QStringLiteral("referenceLength"));
    amount->setDecimals(3);
    amount->setRange(0.001, MaxImageMm);
    amount->setValue(reference.millimeters > 0 ? reference.millimeters : reference.lengthIn(layout_.imageMm.size()));
    auto *unit = new QComboBox;
    unit->setObjectName(QStringLiteral("referenceUnit"));
    unit->addItem(QStringLiteral("mm"), 1.0);
    unit->addItem(QStringLiteral("cm"), 10.0);
    auto *fields = new QHBoxLayout;
    fields->addWidget(amount, 1);
    fields->addWidget(unit);
    form->addRow(text("Length on paper"), fields);
    const QSizeF sample = layout_.photoSample(image_.size()).size();
    if (image_.width() - sample.width() > 1 || image_.height() - sample.height() > 1) {
        form->addRow(label(text("Applying a reference uses the full photo and clears the crop.")));
    }
    auto *validation = label();
    validation->hide();
    form->addRow(validation);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(text("Apply scale"));
    styleDialogButtons(*buttons, theme_);
    form->addRow(buttons);
    double unitFactor = 1;
    connect(unit, &QComboBox::currentIndexChanged, &dialog, [&] {
        const double millimeters = amount->value() * unitFactor;
        unitFactor = unit->currentData().toDouble();
        amount->setDecimals(unitFactor == 1 ? 3 : 4);
        amount->setRange(0.001 / unitFactor, MaxImageMm / unitFactor);
        amount->setValue(millimeters / unitFactor);
    });
    std::optional<QSizeF> size;
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        reference.millimeters = amount->value() * unitFactor;
        size = reference.imageSizeMm(image_.size());
        if (size) {
            dialog.accept();
        } else {
            validation->setText(text("This length puts the photo outside the supported range of %1-%2 mm.")
                .arg(QLocale().toString(MinImageMm), QLocale().toString(MaxImageMm)));
            validation->show();
        }
    });
    amount->setFocus();
    amount->selectAll();
    if (dialog.exec() != QDialog::Accepted || !size) {
        return;
    }
    cropAspect_.reset();
    layout_.cropPosition = {0.5, 0.5};
    layout_.cropZoom = 1;
    reference_ = reference;
    preciseImageSize_ = *size;
    fittedToPage_ = false;
    const QSignalBlocker ratioBlock(keepRatio_);
    const QSignalBlocker widthBlock(width_);
    const QSignalBlocker heightBlock(height_);
    keepRatio_->setChecked(true);
    width_->setValue(size->width());
    height_->setValue(size->height());
    preview_->setReference(reference_, showReference_->isChecked());
    updateLayout();
    recordEdit();
}

void Window::clearReference()
{
    preview_->cancelReference();
    reference_.reset();
    preview_->setReference(std::nullopt);
    updateLayout();
    recordEdit();
}

void Window::updateReferenceHint()
{
    editReferenceButton_->setVisible(reference_.has_value() && !referenceTool_);
    showReference_->setVisible(reference_.has_value() && !referenceTool_);
    QString hint;
    if (referenceTool_) {
        hint = text(*referenceTool_ == ReferenceShape::Line ? "Drag between the endpoints of the line."
                                                            : "Drag from one corner of the square to the opposite corner.");
        hint += u' ' + text("Scroll to zoom, middle-drag to pan, or press Esc to cancel.");
    } else if (reference_) {
        hint = text(reference_->shape == ReferenceShape::Line ? "Scale locked to a %1 mm line."
                                                              : "Scale locked to a %1 mm square side.")
            .arg(QLocale().toString(reference_->millimeters, 'f', 3));
    }
    referenceHint_->setText(hint);
    referenceHint_->setVisible(!hint.isEmpty());
}

void Window::fitImage()
{
    if (reference_) {
        return;
    }
    const QSizeF area = layout_.printableOnSheet().size();
    const QPointF origin = lockPosition_->isChecked() ? QPointF(left_->value(), top_->value()) : QPointF();
    const QSizeF available(area.width() - origin.x(), area.height() - origin.y());
    if (available.width() < 0.01 || available.height() < 0.01) {
        updateLayout();
        statusBar()->showMessage(text("The locked position is outside the printable area."));
        return;
    }
    const bool keepRatio = keepRatio_->isChecked() && !image_.isNull();
    QSizeF size = keepRatio ? linkedPhotoSize() : QSizeF(width_->value(), height_->value());
    size.scale(available, Qt::KeepAspectRatio);
    // round the width down so the linked height still fits on the sheet
    size = {std::floor(size.width() * 100 + 1e-6) / 100,
            std::floor(size.height() * 100 + 1e-6) / 100};
    const QSignalBlocker leftBlock(left_);
    const QSignalBlocker topBlock(top_);
    left_->setValue(origin.x());
    top_->setValue(origin.y());
    changeSize(size, keepRatio);
    fittedToPage_ = true;
}

void Window::centerImage()
{
    const auto position = layout_.centeredPhotoPosition();
    if (!position || image_.isNull() || lockPosition_->isChecked()) {
        return;
    }
    const QSignalBlocker leftBlock(left_);
    const QSignalBlocker topBlock(top_);
    left_->setValue(position->x());
    top_->setValue(position->y());
    updateLayout();
}

void Window::loadPaperChoices()
{
    const int previousIndex = paper_->currentIndex();
    const bool wasCustom = previousIndex >= 0 && previousIndex == media_.size();
    const auto previous = previousIndex >= 0 && previousIndex < media_.size()
        ? std::optional<Media>(media_.at(previousIndex)) : std::nullopt;
    quality_->clear();
    if (!printer_.printQualities.contains(printer_.defaultQuality)) quality_->addItem(QString(), 0);
    for (int quality : printer_.printQualities) quality_->addItem(QString(), quality);
    quality_->setCurrentIndex(std::max(0, quality_->findData(printer_.defaultQuality)));
    paperForm_->setRowVisible(quality_, !printer_.printQualities.isEmpty());
    media_ = printer_.media;
    for (const PaperPreset &preset : paperPresets()) {
        if (std::ranges::none_of(media_, [&preset](const Media &medium) { return medium.sizeMm == preset.sizeMm; })) {
            media_.append(Media{preset.sizeMm, DefaultMargins, preset.keyword, {}, {}});
        }
    }
    const QSignalBlocker paperBlock(paper_);
    paper_->clear();
    int chosen = previous ? media_.indexOf(*previous) : -1;
    for (qsizetype index = 0; index < media_.size(); ++index) {
        paper_->addItem(QString());
        if (chosen < 0 && media_.at(index).sizeMm == layout_.paperMm) {
            chosen = index;
        }
    }
    paper_->addItem(QString());
    updatePaperLabels();
    if (wasCustom) {
        chosen = media_.size();
    }
    paper_->setCurrentIndex(chosen < 0 ? 0 : chosen);
    updatePaperLayout();
    if (previousEdit_) {
        const auto current = editorState();
        previousEdit_->paper = current.paper;
        previousEdit_->dpi = current.dpi;
        previousEdit_->dpiEdited = current.dpiEdited;
    }
}

void Window::updatePaperLabels()
{
    for (int i = 0; i < quality_->count(); ++i) {
        const int quality = quality_->itemData(i).toInt();
        const char *label = "Printer default";
        if (quality == 3) label = "Draft (economy)";
        if (quality == 4) label = "Normal";
        if (quality == 5) label = "High quality";
        quality_->setItemText(i, text(label));
    }
    const QSignalBlocker block(paper_);
    const QSignalBlocker calibrationBlock(calibrationPaper_);
    calibrationPaper_->clear();
    for (qsizetype index = 0; index < media_.size(); ++index) {
        const Media &medium = media_.at(index);
        QString name = medium.label();
        if (!printer_.uri.isEmpty() && !isDirectPrinter(printer_.uri) && index >= printer_.media.size()
            && !customMediaFor(printer_, medium.sizeMm, false)
            && !customMediaFor(printer_, medium.sizeMm, true)) {
            name += text(" · export only");
        } else if (!printer_.uri.isEmpty()) {
            calibrationPaper_->addItem(name, int(index));
        }
        paper_->setItemText(index, name);
    }
    paper_->setItemText(media_.size(), text("Custom size…"));
}

void Window::updateDeviceLabels()
{
    QString details = printer_.name;
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    if (printer_.uri.scheme() == nativePrinterScheme()) {
        details += text("\nSystem printer driver");
        if (!printer_.defaultResolution.isEmpty()) {
            details += text("\nDefault resolution: %1 × %2 DPI").arg(printer_.defaultResolution.width()).arg(printer_.defaultResolution.height());
        }
    } else
#endif
    if (isDirectPrinter(printer_.uri)) {
        details += text("\nChoose a format supported by the printer. Set paper, margins and DPI manually.");
    } else if (!printer_.uri.isEmpty()) {
        if (printer_.media.isEmpty() && printer_.customMedia.isEmpty()) {
            details += text("\nThe printer did not report paper sizes with margins.");
        } else if (printer_.mediaByKeyword) {
            details += text("\nPer-paper margins unavailable. Each edge uses its largest reported margin, or 5 mm if unknown.");
        }
        if (!printer_.pdf && !printer_.sRgbRaster && !printer_.sGrayRaster) {
            details += text("\nThe printer did not report PDF or compatible PWG Raster support.");
        } else if (!printer_.noScaling) {
            details += text("\nThe printer did not report a way to turn off automatic scaling.");
        }
        if (!printer_.defaultResolution.isEmpty()) {
            const QSize dpi = printer_.defaultResolution;
            const QString resolution = dpi.width() == dpi.height() ? QString::number(dpi.width())
                : QStringLiteral("%1 × %2").arg(dpi.width()).arg(dpi.height());
            details += text("\nDefault printer resolution %1 DPI.").arg(resolution);
        }
    }
    printerLabel_->setText(details);
    for (int index = 0; index < scanColor_->count(); ++index) {
        scanColor_->setItemText(index, text(scanColorName(scanColor_->itemData(index).toString())));
    }
    const ScanProfile *profile = scanner_.profileFor(scanColor_->currentData().toString(),
                                                    scanDpi_->currentText().toInt());
    scannerLabel_->setText(scanner_.uri.isEmpty() ? QString()
        : profile ? text("Flatbed scanner · %1").arg(profile->format) : text("Flatbed scanner"));
}

void Window::loadOutputDpi(int dpi)
{
    const QSignalBlocker block(dpi_);
    const auto deviceResolutions = printer_.outputResolutions();
    const auto resolutions = deviceResolutions.isEmpty() ? QList<int>{150, 300, 600, 1200} : deviceResolutions;
    dpi_->clear();
    for (int resolution : resolutions) {
        dpi_->addItem(QString::number(resolution));
    }
    const QString value = QString::number(dpi);
    dpi_->setCurrentIndex(dpi_->findText(value));
    dpi_->setEditText(value);
}

void Window::loadScanDpi(int preferred)
{
    const QSignalBlocker block(scanDpi_);
    const auto resolutions = scanner_.resolutions(scanColor_->currentData().toString());
    scanDpi_->clear();
    for (int resolution : resolutions) {
        scanDpi_->addItem(QString::number(resolution));
    }
    if (!resolutions.isEmpty()) {
        preferred = preferred > 0 ? preferred : 300;
        const int resolution = *std::ranges::min_element(resolutions, [preferred](int first, int second) {
            return std::abs(first - preferred) < std::abs(second - preferred);
        });
        scanDpi_->setCurrentIndex(resolutions.indexOf(resolution));
    }
    updateDeviceLabels();
}

void Window::loadScanRegions()
{
    const auto previous = scanRegion_->currentData();
    const bool wasCustom = scanRegion_->currentIndex() >= 0 && !previous.isValid();
    const QSignalBlocker block(scanRegion_);
    scanRegion_->clear();
    if (scanner_.uri.isEmpty()) {
        return;
    }
    scanRegion_->addItem(text("Full bed · %1").arg(paperLabel(scanRegionMm(scanner_.bed))), scanner_.bed);
    for (const auto &preset : paperPresets()) {
        const QSize region = scanRegionUnits(preset.sizeMm);
        if (scanner_.supportsRegion(region)) {
            scanRegion_->addItem(paperLabel(preset.sizeMm), region);
        }
    }
    scanRegion_->addItem(text("Custom size…"));
    const int index = wasCustom ? scanRegion_->count() - 1 : scanRegion_->findData(previous);
    scanRegion_->setCurrentIndex(std::max(0, index));
}

QSize Window::currentScanRegion() const
{
    const auto value = scanRegion_->currentData();
    return value.isValid() ? value.toSize() : scanRegionUnits({scanWidth_->value(), scanHeight_->value()});
}

void Window::updateCollagePreview()
{
    Layout previewLayout = layout_;
    if (layout_.grayscale) {
        while (grayCollageThumbnails_.size() < collageThumbnails_.size()) {
            grayCollageThumbnails_.append(grayscalePreview(collageThumbnails_.at(grayCollageThumbnails_.size())));
        }
    }
    previewLayout.collage.additionalPhotos = layout_.grayscale ? grayCollageThumbnails_ : collageThumbnails_;
    preview_->setSheet(previewLayout, layout_.grayscale ? grayscaleThumbnail_ : thumbnail_, true, false,
                       collagePage_->value() - 1, photoList_->currentIndex());
}

void Window::updatePaperLayout()
{
    const QSizeF previous = layout_.printableOnSheet().size();
    updateLayout();
    if (fittedToPage_ && !reference_ && !image_.isNull() && !layout_.poster && !layout_.collage.enabled
        && (layout_.imageMm.topLeft().isNull() || lockPosition_->isChecked())
        && previous != layout_.printableOnSheet().size()) {
        fitImage();
    }
}

void Window::updateLayout()
{
    const int index = paper_->currentIndex();
    if (index < 0 || index > media_.size()) {
        return;
    }
    const bool custom = index == media_.size();
    const bool knownMedium = index < printer_.media.size() && !custom;
    const bool borderless = offlineBorderless_->isChecked();
    paperForm_->setRowVisible(paperWidth_, custom);
    paperForm_->setRowVisible(paperHeight_, custom);
    offlineBorderless_->setVisible(!knownMedium);
    layout_.paperMm = custom ? QSizeF(paperWidth_->value(), paperHeight_->value()) : media_.at(index).sizeMm;
    printMedia_ = knownMedium ? std::optional<Media>(media_.at(index))
                              : customMediaFor(printer_, layout_.paperMm, borderless);
    if (isDirectPrinter(printer_.uri)) {
        printMedia_ = Media{layout_.paperMm, borderless ? QMarginsF() : DefaultMargins, {}, {}, {}};
    }
    layout_.marginsMm = printMedia_ ? printMedia_->marginsMm : borderless ? QMarginsF() : DefaultMargins;
    layout_.imageMm = QRectF(QPointF(left_->value(), top_->value()),
                            preciseImageSize_.value_or(QSizeF(width_->value(), height_->value())));
    if (const int resolution = dpi_->currentText().toInt(); resolution >= MinOutputDpi && resolution <= MaxOutputDpi) {
        layout_.dpi = resolution;
    }
    layout_.overlapPercent = overlap_->value();
    readCollageControls();
    layout_.poster = !layout_.collage.enabled && poster_->isChecked();
    layout_.grayscale = grayscale_->isChecked();
    if (layout_.grayscale && !thumbnail_.isNull() && grayscaleThumbnail_.isNull()) {
        grayscaleThumbnail_ = grayscalePreview(thumbnail_);
    }
    const auto locale = QLocale();
    const auto size = layout_.printableOnSheet().size();
    margins_->setText(text("Printable area %1 × %2 mm%3")
        .arg(locale.toString(size.width(), 'f', 2), locale.toString(size.height(), 'f', 2),
             layout_.marginsMm.isNull() ? text(" · borderless") : QString()));
    paperForm_->setRowVisible(poster_, !layout_.collage.enabled);
    if (layout_.collage.enabled) {
        updateCollagePreview();
    } else {
        preview_->setSheet(layout_, layout_.grayscale ? grayscaleThumbnail_ : thumbnail_, lockPosition_->isChecked(),
                           showDimensions_->isChecked());
    }
    updateReferenceHint();
    overlap_->setEnabled(layout_.poster);
    paperForm_->setRowVisible(overlap_, layout_.poster);
    summary_->setVisible(!image_.isNull());

    if (image_.isNull()) {
        summary_->clear();
    } else if (layout_.collage.enabled) {
        const auto tiles = layout_.collage.geometry(layout_.paperMm, layout_.marginsMm);
        summary_->setText(tiles.capacity() ? text("%1 × %2 tiles per sheet · %3 × %4 mm each")
            .arg(tiles.cells.width()).arg(tiles.cells.height())
            .arg(locale.toString(tiles.firstCell.width(), 'f', 2),
                 locale.toString(tiles.firstCell.height(), 'f', 2)) : QString());
    } else {
        const auto grid = layout_.grid();
        const auto sample = layout_.photoSample(image_.size());
        QString summary = text("%1 × %2 sheets · %3 × %4 photo PPI")
            .arg(grid.width()).arg(grid.height())
            .arg(qRound64(sample.width() * 25.4 / layout_.imageMm.width()))
            .arg(qRound64(sample.height() * 25.4 / layout_.imageMm.height()));
        if (layout_.poster && (grid.width() > 1 || grid.height() > 1)) {
            summary += text("\nOverlap %1 × %2 mm")
                .arg(locale.toString(size.width() * layout_.overlapPercent / 100, 'f', 2),
                     locale.toString(size.height() * layout_.overlapPercent / 100, 'f', 2));
        }
        summary_->setText(summary);
    }
    updateActions();
}

void Window::updateActions()
{
    updateHistoryActions();
    updateCalibration();
    const bool hasImage = !image_.isNull();
    const QString error = hasImage ? layout_.validate(image_) : QString();
    const bool printDpi = acceptsDpi(printer_, layout_.dpi);
    QString message = error;
    if (!printer_.uri.isEmpty() && !printMedia_ && message.isEmpty()) {
        message = text("This paper size or margin mode is only available for export.");
    } else if (printMedia_ && !printDpi && !printer_.rasterDpi.isEmpty() && message.isEmpty()) {
        QStringList resolutions;
        for (int dpi : printer_.rasterDpi) {
            resolutions.append(QString::number(dpi));
        }
        message = text("The printer accepts raster at %1 DPI.").arg(resolutions.join(QStringLiteral(", ")));
    }
    validation_->setText(message);
    validation_->setVisible(!message.isEmpty());
    editCrop_->setEnabled(hasImage && !busy_ && !reference_);
    fit_->setEnabled(hasImage && !reference_);
    keepRatio_->setEnabled(hasImage && !reference_);
    referenceButton_->setEnabled(hasImage && !busy_);
    editReference_->setEnabled(reference_.has_value() && !busy_);
    clearReference_->setEnabled(reference_.has_value());
    const QString centerText = layout_.poster ? text("Center across sheets") : text("Center on sheet");
    if (center_->text() != centerText) {
        center_->setText(centerText);
        alignPhotoButtons();
    }
    center_->setEnabled(hasImage && !lockPosition_->isChecked() && layout_.centeredPhotoPosition().has_value());
    left_->setEnabled(hasImage && !lockPosition_->isChecked());
    top_->setEnabled(hasImage && !lockPosition_->isChecked());
    width_->setEnabled(hasImage && !reference_);
    height_->setEnabled(hasImage && !reference_);
    open_->setEnabled(!busy_);
    rotateLeft_->setEnabled(hasImage && !busy_);
    rotateRight_->setEnabled(hasImage && !busy_);
    collageMode_->setEnabled(!busy_);
    addPhotos_->setEnabled(!busy_);
    removePhoto_->setEnabled(!busy_ && hasImage);
    scanSetup_->setEnabled(!busy_);
    save_->setEnabled(hasImage && !busy_);
    print_->setEnabled(hasImage && !busy_ && !printerProbe_);
    print_->setToolTip(printer_.uri.isEmpty() ? text("Set up a printer") : text("Print"));
    languageMenu_->setEnabled(!busy_);
    updatePrinterControls();
    updateScannerControls();
}

void Window::updateScannerControls()
{
    advancedScan_->setEnabled(!busy_);
    scanMethod_->setEnabled(!busy_);
    systemScan_->setEnabled(!busy_ || systemScan_->isScanning());
    findScanners_->setEnabled(!busy_ && !scannerDiscovery_.active());
    if (scannerSearchStarted_) {
        const bool looking = scannerDiscovery_.active();
        networkSearchStatus_->setVisible(looking || scanners_->count() == 0);
        networkSearchStatus_->setText(text(looking ? "Looking for network scanners…"
            : "No network scanners found. Enter the scanner address below."));
    }
    scanners_->setVisible(scanners_->count() > 0);
    scanners_->setEnabled(!busy_);
    scannerAddress_->setEnabled(!busy_);
    connectScanner_->setEnabled(!busy_ && !scannerAddress(scannerAddress_->text()).isEmpty());
    const bool hasScanner = !scanner_.uri.isEmpty();
    scannerForm_->parentWidget()->setVisible(hasScanner);
    scannerForm_->setRowVisible(scanRegion_, hasScanner);
    scannerForm_->setRowVisible(scanDpi_, hasScanner);
    scannerForm_->setRowVisible(scan_, hasScanner);
    const bool customScan = hasScanner && scanRegion_->currentIndex() >= 0 && !scanRegion_->currentData().isValid();
    scannerForm_->setRowVisible(scanWidth_, customScan);
    scannerForm_->setRowVisible(scanHeight_, customScan);
    const QString scanError = hasScanner
        ? scanner_.validate(currentScanRegion(), scanDpi_->currentText().toInt(), scanColor_->currentData().toString())
        : QString();
    scanValidation_->setText(scanError);
    scanValidation_->setVisible(!scanError.isEmpty());
    scanRegion_->setEnabled(!busy_ && hasScanner);
    scanWidth_->setEnabled(!busy_ && customScan);
    scanHeight_->setEnabled(!busy_ && customScan);
    scannerForm_->setRowVisible(scanColor_, hasScanner);
    scanColor_->setEnabled(!busy_ && hasScanner);
    scanDpi_->setEnabled(!busy_ && hasScanner);
    scan_->setEnabled(!busy_ && hasScanner && scanError.isEmpty());
}

void Window::showDeviceSetup(QWidget *focus)
{
    tabs_->setCurrentWidget(devices_);
    devices_->ensureWidgetVisible(focus);
    focus->setFocus(Qt::OtherFocusReason);
}

void Window::showScanSetup()
{
    tabs_->setCurrentWidget(scanTab_);
}

void Window::updateScanMethod()
{
    const bool advanced = advancedScan_->isChecked();
    scanMethod_->setVisible(advanced);
    const int method = advanced ? scanMethod_->currentIndex() : 0;
    systemScan_->setVisible(method != 1);
    networkScan_->setVisible(method == 1);
    if (method == 1) {
        systemScan_->deactivate();
    } else if (tabs_->currentWidget() == scanTab_) {
        systemScan_->activate(method == 2);
    }
}

void Window::showLayoutIssue(const QString &message)
{
    tabs_->setCurrentIndex(0);
    validation_->setText(message);
    validation_->setVisible(!message.isEmpty());
    if (!message.isEmpty()) {
        auto *panel = qobject_cast<QScrollArea *>(tabs_->currentWidget());
        panel->ensureWidgetVisible(validation_);
    }
}

void Window::connectScanner()
{
    const QUrl address = scannerAddress(scannerAddress_->text());
    if (busy_ || address.isEmpty()) {
        return;
    }
    busy(text("Reading scanner capabilities…"));
    airScan_.connectScanner(address);
}

void Window::startScan()
{
    if (busy_ || scanner_.uri.isEmpty()) {
        return;
    }
    const QSize region = currentScanRegion();
    const int resolution = scanDpi_->currentText().toInt();
    const QString colorMode = scanColor_->currentData().toString();
    const QString error = scanner_.validate(region, resolution, colorMode);
    if (!error.isEmpty()) {
        reportError(error);
        return;
    }
    busy(text("Scanning…"));
    airScan_.scan(scanner_, resolution, region, colorMode);
}

void Window::exportPhoto()
{
    if (busy_ || image_.isNull()) {
        return;
    }
    if (const QString error = layout_.validate(image_); !error.isEmpty()) {
        showLayoutIssue(error);
        return;
    }
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("exportDialog"));
    dialog.setWindowTitle(text("Export photo"));
    dialog.setMinimumWidth(440);
    auto *form = new QFormLayout(&dialog);
    const QFileInfo photo(imagePath_);
    const QString initialFolder = imagePath_.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) : photo.absolutePath();
    auto *formatBox = new QComboBox;
    formatBox->setObjectName(QStringLiteral("exportFormat"));
    formatBox->addItem(QStringLiteral("PDF"), int(ExportFormat::Pdf));
    formatBox->addItem(text("PNG (lossless)"), int(ExportFormat::Png));
    formatBox->addItem(text("JPEG (quality 100%)"), int(ExportFormat::Jpeg));
    formatBox->setCurrentIndex(std::max(0, formatBox->findData(settings_.value(QStringLiteral("exportFormat"), 0))));
    form->addRow(text("File format"), formatBox);
    auto *modeBox = new QComboBox;
    modeBox->setObjectName(QStringLiteral("exportMode"));
    form->addRow(text("Sheets"), modeBox);
    const QSize grid = layout_.grid();
    const bool multiple = grid != QSize(1, 1);
    const auto refreshModes = [&](const QVariant &preferred) {
        const QSignalBlocker block(modeBox);
        modeBox->clear();
        const bool pdf = formatBox->currentData().toInt() == int(ExportFormat::Pdf);
        if (pdf || !multiple) {
            modeBox->addItem(text("One document"), int(ExportMode::Document));
        } else {
            modeBox->addItem(text("ZIP archive"), int(ExportMode::Zip));
        }
        if (multiple) {
            modeBox->addItem(text(pdf ? "One PDF per sheet" : "One image per sheet"), int(ExportMode::SeparateFiles));
        }
        modeBox->setCurrentIndex(std::max(0, modeBox->findData(preferred)));
        form->setRowVisible(modeBox, multiple);
    };
    refreshModes(settings_.value(QStringLiteral("exportMode")));

    auto *folderBox = new QLineEdit(settings_.value(QStringLiteral("exportFolder"),
        settings_.value(QStringLiteral("pdfFolder"), initialFolder)).toString());
    folderBox->setObjectName(QStringLiteral("exportFolder"));
    auto *browse = new QPushButton(breezeIcon(theme_, "document-open-folder"), text("Browse…"));
    auto *folderRow = new QHBoxLayout;
    folderRow->addWidget(folderBox, 1);
    folderRow->addWidget(browse);
    form->addRow(text("Save in"), folderRow);
    connect(browse, &QPushButton::clicked, &dialog, [&] {
        const QString folder = QFileDialog::getExistingDirectory(&dialog, text("Choose export folder"), folderBox->text());
        if (!folder.isEmpty()) {
            folderBox->setText(folder);
        }
    });
    auto *nameBox = new QLineEdit(imagePath_.isEmpty() ? text("Scan") : photo.completeBaseName());
    nameBox->setObjectName(QStringLiteral("exportName"));
    form->addRow(text("Name"), nameBox);
    auto *result = label();
    form->addRow(text("Result"), result);
    const auto currentMode = [modeBox] { return ExportMode(modeBox->currentData().toInt()); };
    const auto currentFormat = [formatBox] { return ExportFormat(formatBox->currentData().toInt()); };
    const auto updateResult = [&] {
        const QString name = exportName(nameBox->text().trimmed(), currentFormat(), currentMode());
        result->setText(multiple ? text("%1 · %L2 sheets").arg(name).arg(grid.width() * grid.height()) : name);
    };
    connect(formatBox, &QComboBox::currentIndexChanged, &dialog, [&] {
        refreshModes(modeBox->currentData());
        updateResult();
    });
    connect(modeBox, &QComboBox::currentIndexChanged, &dialog, updateResult);
    connect(nameBox, &QLineEdit::textChanged, &dialog, updateResult);
    updateResult();
    auto *validation = label();
    validation->hide();
    form->addRow(validation);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(text("Export"));
    styleDialogButtons(*buttons, theme_);
    form->addRow(buttons);
    QString path;
    bool replaceFile = false;
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        const QString name = nameBox->text().trimmed();
        QString folder = folderBox->text().trimmed();
        if (folder == QStringLiteral("~") || folder.startsWith(QStringLiteral("~/"))) {
            folder.replace(0, 1, QDir::homePath());
        }
        QString error;
        if (!validExportName(name)) {
            error = text("Enter a valid name.");
        } else if ((error = exportFolderError(folder)).isEmpty()) {
            const QFileInfo target(QDir(folder).absoluteFilePath(exportName(name, currentFormat(), currentMode())));
            replaceFile = target.exists() || target.isSymLink();
            if (replaceFile && (!target.isFile() || currentMode() == ExportMode::SeparateFiles)) {
                error = text("%1 already exists. Choose another name.").arg(target.absoluteFilePath());
            } else if (!replaceFile || showMessage(dialog, theme_, text("Export photo"),
                        text("A file with that name already exists. Replace it?"), true)) {
                path = target.absoluteFilePath();
                dialog.accept();
                return;
            }
        }
        validation->setText(error);
        validation->setVisible(!error.isEmpty());
    });
    nameBox->setFocus();
    nameBox->selectAll();
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const auto format = currentFormat();
    const auto mode = currentMode();
    busy(text("Exporting…"));
    startWork([image = image_, layout = layout_, path, format, mode, replaceFile] {
        return exportLayout(path, format, mode, layout, image, replaceFile);
    }, [this, path, format, mode, multiple](const QString &error) {
        if (error.isEmpty()) {
            settings_.setValue(QStringLiteral("exportFolder"), QFileInfo(path).absolutePath());
            settings_.setValue(QStringLiteral("exportFormat"), int(format));
            if (multiple) {
                settings_.setValue(QStringLiteral("exportMode"), int(mode));
            }
            idle(text("Export saved to %1").arg(path));
        } else {
            reportError(error);
        }
    });
}

void Window::printPhoto()
{
    Layout sheet = layout_;
    sheet.printScale = calibrationScale_;
    sendSheets(sheet, image_);
}

void Window::sendSheets(const Layout &sheet, const QImage &source)
{
    if (busy_ || source.isNull()) {
        return;
    }
    if (activeUsbPrinter_) {
        refreshUsbDevices();
        if (!activeUsbPrinter_) {
            return;
        }
    }
    if (printer_.uri.isEmpty()) {
        chooseAutomatically_ = false;
        cancelPrinterProbe();
        syncPrinterPickers();
        showDeviceSetup(printers_->count() > 0 ? static_cast<QWidget *>(printers_) : findDevices_);
        statusBar()->showMessage(text("Choose a printer or enter its address to print."));
        return;
    }
    if (const QString error = sheet.validate(source); !error.isEmpty()) {
        showLayoutIssue(error);
        return;
    }
    if (!printMedia_) {
        showLayoutIssue(text("This paper size or margin mode is only available for export."));
        paper_->setFocus(Qt::OtherFocusReason);
        return;
    }
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    if (printer_.uri.scheme() == nativePrinterScheme()) {
        if (!acceptsDpi(printer_, layout_.dpi)) {
            showLayoutIssue(text("Choose a resolution supported by this printer."));
            return;
        }
        busy(text("Preparing and sending the print job…"));
        startWork([device = printer_, media = *printMedia_, layout = sheet, image = source] {
            return printNativeSheets(device, media, layout, image);
        }, [this](const QString &error) {
            if (error.isEmpty()) idle(text("The job was sent to the system print queue."));
            else reportError(error);
        });
        return;
    }
#endif
    if (isDirectPrinter(printer_.uri)) {
        const QUrl uri = printer_.uri;
        const auto format = DirectFormat(directFormat_->currentData().toInt());
        busy(text("Preparing and sending the print job…"));
        startWork([uri, format, layout = sheet, image = source] {
            return sendDirectPrint(uri, format, layout, image);
        }, [this, uri](const QString &error) {
            if (!error.isEmpty()) {
                reportError(error);
            } else {
                idle(text(uri.scheme() == QStringLiteral("lpd") ? "The printer accepted the job."
                    : "The job was sent. Check the printer for its status."));
            }
        });
        return;
    }
    if (!acceptsDpi(printer_, layout_.dpi)) {
        showLayoutIssue(validation_->text().isEmpty() ? text("The printer cannot print this output format.")
                                                        : validation_->text());
        dpi_->setFocus(Qt::OtherFocusReason);
        return;
    }
    auto spool = std::make_shared<QTemporaryDir>();
    if (!spool->isValid()) {
        reportError(spool->errorString());
        return;
    }
    const auto media = *printMedia_;
    const auto requestId = QRandomGenerator::global()->bounded(1u, 0x7fffffffu);
    busy(text("Preparing the print job…"));
    const int quality = quality_->currentData().toInt();
    startWork([spool, media, requestId, quality, printer = printer_, layout = sheet, image = source] {
        QFile file(spool->filePath(QStringLiteral("print.ipp")));
        if (!file.open(QIODevice::WriteOnly)) {
            return file.errorString();
        }
        const auto error = preparePrint(file, printer, media, layout, image, requestId, quality);
        if (!error.isEmpty()) {
            return error;
        }
        return file.flush() ? QString() : file.errorString();
    }, [this, spool, requestId, printer = printer_](const QString &error) {
        if (!error.isEmpty()) {
            reportError(error);
            return;
        }
        statusBar()->showMessage(text("Sending the job to the printer…"));
        ipp_.send(printer, requestId, spool);
    });
}

void Window::startWork(std::function<QString()> work, std::function<void(QString)> finished)
{
    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [watcher, finished = std::move(finished)] {
        watcher->deleteLater();
        finished(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(std::move(work)));
}

void Window::busy(const QString &message)
{
    busy_ = true;
    progress_->show();
    statusBar()->showMessage(message);
    updateActions();
}

void Window::idle(const QString &message)
{
    busy_ = false;
    progress_->hide();
    statusBar()->showMessage(message);
    updateActions();
    selectAvailablePrinter();
}

void Window::reportError(const QString &message)
{
    idle(text("The operation failed."));
    showMessage(*this, theme_, QApplication::applicationDisplayName(), message);
}

} // namespace pasiu
