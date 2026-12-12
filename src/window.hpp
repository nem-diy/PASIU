#pragma once

#include "appearance.hpp"
#include "directprint.hpp"
#include "discovery.hpp"
#include "ipp.hpp"
#include "language.hpp"
#include "reference.hpp"
#include "scanner.hpp"
#include "usb.hpp"

#include <QMainWindow>
#include <QSettings>
#include <QTimer>
#include <QVariant>
#include <functional>
#include <vector>

class QAction;
class QCheckBox;
class QCloseEvent;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QMenu;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QSpinBox;
class QTabWidget;
class QToolButton;

namespace pasiu {

class Preview;
class SystemScanPanel;

class Window final : public QMainWindow
{
    Q_OBJECT
public:
    explicit Window(Language &language);
    void openImage(const QString &path);
    void openImages(const QStringList &paths);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    struct EditorState {
        QImage photo;
        QImage thumbnail;
        QString path;
        QList<QImage> photos;
        QList<QImage> thumbnails;
        QStringList paths;
        QPointF cropPosition;
        double cropZoom;
        std::optional<QSizeF> cropAspect;
        std::optional<QSizeF> preciseSize;
        std::optional<ScaleReference> reference;
        bool fitted;
        bool collage;
        QVariantList fields;
        std::optional<Media> paper;
        int dpi;
        bool dpiEdited;
        int selectedPhoto;
        bool operator==(const EditorState &) const = default;
    };
    void initHistory();
    bool handleEditorShortcut(QObject *watched, QKeyEvent *event);
    void alignPhotoButtons();
    EditorState editorState() const;
    void recordEdit();
    void stepHistory(bool redo);
    void updateHistoryActions();
    bool historyMuted_ = false;
    std::optional<EditorState> previousEdit_;
    struct Edit { EditorState before, after; };
    QList<Edit> edits_;
    qsizetype editIndex_ = 0;
    QList<std::pair<QObject *, const char *>> historyFields_;
    QAction *undo_ = nullptr;
    QAction *redo_ = nullptr;
    QWidget *editorPanel();
    QWidget *devicePanel();
    QWidget *calibrationPanel();
    void updateCalibration();
    void updateCalibrationEditor(bool loadValues);
    void refreshSavedCalibrations(const QString &preferredKey);
    void printCalibration();
    void sendSheets(const Layout &sheet, const QImage &source);
    QWidget *collagePanel();
    void readCollageControls();
    void updateCollagePreview();
    void chooseCollagePhotos();
    void loadPhotos(const QStringList &paths, bool append);
    void removeCollagePhoto();
    void updatePhotoList();
    void setPhotoIcon(int index, const QImage &thumbnail);
    void selectCollagePhoto(int index);
    void localize(std::function<void()> refresh);
    QComboBox *addPaperPicker(QFormLayout *form, const char *name);
    void addLocalizedRow(QFormLayout *form, const char *source, QWidget *field);
    template<typename Widget, typename Setter>
    void localize(Widget *widget, Setter setter, const char *source)
    {
        localize([widget, setter, source] { (widget->*setter)(text(source)); });
    }
    void changeLanguage(bool polish);
    void setTheme(Theme theme);
    void chooseImage();
    void updateWindowTitle();
    void setImage(QImage image);
    void rotatePhoto(bool clockwise);
    void editCrop();
    QSizeF linkedPhotoSize() const;
    void changeSize(QSizeF size, bool keepRatio);
    void chooseReference(ReferenceShape shape);
    void editReference(ScaleReference reference);
    void clearReference();
    void updateReferenceHint();
    void fitImage();
    void centerImage();
    void loadPaperChoices();
    void updatePaperLabels();
    void updateDeviceLabels();
    void loadOutputDpi(int dpi);
    void loadScanDpi(int preferred = 0);
    void loadScanRegions();
    QSize currentScanRegion() const;
    void updatePaperLayout();
    void updateLayout();
    void updateActions();
    void updatePrinterControls();
    void updateScannerControls();
    void connectPrinter();
    void choosePrinter(int index);
    void selectAvailablePrinter();
    void cancelPrinterProbe();
    void syncPrinterPickers();
    void applyPrinter(const Printer &printer);
    void setDirectPrinter(const QUrl &address);
    void initPrinterDiscovery();
    void requestPrinterProfile(const QUrl &address, bool automatic);
    void connectScanner();
    void addDiscoveredDevice(const QString &name, const QUrl &uri, bool scanner, bool localQueue = false,
                             bool usbQueue = false, bool isDefault = false);
    void refreshUsbDevices();
    void updateUsbStatus();
    void updateDiscoveryStatus();
    void findDevices();
    void showDeviceSetup(QWidget *focus);
    void showScanSetup();
    void updateScanMethod();
    void acceptScan(const QImage &image);
    void acceptScans(const QList<QImage> &pages);
    void showLayoutIssue(const QString &message);
    void startScan();
    void exportPhoto();
    void printPhoto();
    void startWork(std::function<QString()> work, std::function<void(QString)> finished);
    void busy(const QString &message);
    void idle(const QString &message);
    void reportError(const QString &message);

    Language &language_;
    QSettings settings_;
    std::vector<std::function<void()>> localized_;
    Layout layout_;
    Theme theme_ = Theme::Dark;
    QImage image_;
    QImage thumbnail_;
    QImage grayscaleThumbnail_;
    QStringList additionalPaths_;
    QList<QImage> collageThumbnails_;
    QList<QImage> grayCollageThumbnails_;
    std::optional<ScaleReference> reference_;
    std::optional<ReferenceShape> referenceTool_;
    std::optional<QSizeF> preciseImageSize_;
    std::optional<QSizeF> cropAspect_;
    bool fittedToPage_ = false;
    QString imagePath_;
    QList<Media> media_;
    std::optional<Media> printMedia_;
    IppClient ipp_;
    ScannerClient airScan_;
    Discovery printerDiscovery_;
    Discovery scannerDiscovery_;
    IppClient *printerProbe_ = nullptr;
    QSet<QUrl> attemptedPrinters_;
    QUrl probingAddress_;
    bool chooseAutomatically_ = true;
    bool outputDpiEdited_ = false;
    QTimer usbTimer_;
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    bool usbSearchRunning_ = false;
#endif
    QList<UsbDevice> usbDevices_;
    std::optional<UsbDevice> activeUsbPrinter_;
    Printer printer_;
    Scanner scanner_;
    bool busy_ = false;
    bool localQueuesSearching_ = false;
    bool localQueuesAvailable_ = false;
    bool discoveryAvailable_ = false;

    Preview *preview_ = nullptr;
    bool initialPanelSized_ = false;
    QTabWidget *tabs_ = nullptr;
    QScrollArea *devices_ = nullptr;
    QScrollArea *scanTab_ = nullptr;
    SystemScanPanel *systemScan_ = nullptr;
    QWidget *networkScan_ = nullptr;
    QCheckBox *advancedScan_ = nullptr;
    QComboBox *scanMethod_ = nullptr;
    QPushButton *findScanners_ = nullptr;
    QLabel *networkSearchStatus_ = nullptr;
    bool scannerSearchStarted_ = false;
    QMenu *languageMenu_ = nullptr;
    QProgressBar *progress_ = nullptr;
    QComboBox *paper_ = nullptr;
    QFormLayout *paperForm_ = nullptr;
    QDoubleSpinBox *paperWidth_ = nullptr;
    QDoubleSpinBox *paperHeight_ = nullptr;
    QDoubleSpinBox *width_ = nullptr;
    QDoubleSpinBox *height_ = nullptr;
    QDoubleSpinBox *left_ = nullptr;
    QDoubleSpinBox *top_ = nullptr;
    QDoubleSpinBox *overlap_ = nullptr;
    QCheckBox *keepRatio_ = nullptr;
    QCheckBox *lockPosition_ = nullptr;
    QCheckBox *showDimensions_ = nullptr;
    QCheckBox *showReference_ = nullptr;
    QCheckBox *poster_ = nullptr;
    QComboBox *calibrationPaper_ = nullptr;
    QComboBox *savedCalibrations_ = nullptr;
    QPushButton *deleteCalibration_ = nullptr;
    QString calibrationDescription_;
    QDoubleSpinBox *targetLength_ = nullptr;
    QDoubleSpinBox *measuredX_ = nullptr;
    QDoubleSpinBox *measuredY_ = nullptr;
    QPushButton *testSheet_ = nullptr;
    QPushButton *saveCalibration_ = nullptr;
    QString calibrationKey_;
    QSizeF calibrationScale_{1, 1};
    QCheckBox *offlineBorderless_ = nullptr;
    QCheckBox *grayscale_ = nullptr;
    QComboBox *quality_ = nullptr;
    QComboBox *dpi_ = nullptr;
    QLabel *summary_ = nullptr;
    QLabel *margins_ = nullptr;
    QLabel *validation_ = nullptr;
    QPushButton *editCrop_ = nullptr;
    QPushButton *fit_ = nullptr;
    QPushButton *center_ = nullptr;
    QPushButton *referenceButton_ = nullptr;
    QLabel *referenceHint_ = nullptr;
    QToolButton *editReferenceButton_ = nullptr;
    QCheckBox *collageMode_ = nullptr;
    QComboBox *collagePreset_ = nullptr;
    QComboBox *photoList_ = nullptr;
    QPushButton *addPhotos_ = nullptr;
    QPushButton *removePhoto_ = nullptr;
    QFormLayout *collageForm_ = nullptr;
    QSpinBox *columns_ = nullptr;
    QSpinBox *rows_ = nullptr;
    QDoubleSpinBox *tileWidth_ = nullptr;
    QDoubleSpinBox *tileHeight_ = nullptr;
    QDoubleSpinBox *collageMargin_ = nullptr;
    QDoubleSpinBox *collageGap_ = nullptr;
    QCheckBox *crop_ = nullptr;
    QCheckBox *repeatSingle_ = nullptr;
    QSpinBox *collagePage_ = nullptr;
    QToolButton *positionToggle_ = nullptr;
    QPushButton *findDevices_ = nullptr;
    QLabel *discoveryStatus_ = nullptr;
    QLabel *usbStatus_ = nullptr;
    QComboBox *printers_ = nullptr;
    QComboBox *destination_ = nullptr;
    QPushButton *refreshPrinters_ = nullptr;
    QComboBox *scanners_ = nullptr;
    QLineEdit *printerAddress_ = nullptr;
    QComboBox *directFormat_ = nullptr;
    QFormLayout *printerForm_ = nullptr;
    QLabel *printerLabel_ = nullptr;
    QPushButton *connectPrinter_ = nullptr;
    QLineEdit *scannerAddress_ = nullptr;
    QLabel *scannerLabel_ = nullptr;
    QLabel *scanValidation_ = nullptr;
    QPushButton *connectScanner_ = nullptr;
    QFormLayout *scannerForm_ = nullptr;
    QComboBox *scanRegion_ = nullptr;
    QDoubleSpinBox *scanWidth_ = nullptr;
    QDoubleSpinBox *scanHeight_ = nullptr;
    QComboBox *scanColor_ = nullptr;
    QComboBox *scanDpi_ = nullptr;
    QPushButton *scan_ = nullptr;
    QAction *open_ = nullptr;
    QAction *rotateLeft_ = nullptr;
    QAction *rotateRight_ = nullptr;
    QAction *scanSetup_ = nullptr;
    QAction *save_ = nullptr;
    QAction *print_ = nullptr;
    QAction *close_ = nullptr;
    QAction *drawLine_ = nullptr;
    QAction *drawSquare_ = nullptr;
    QAction *editReference_ = nullptr;
    QAction *clearReference_ = nullptr;
};

} // namespace pasiu
