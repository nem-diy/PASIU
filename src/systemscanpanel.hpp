#pragma once

#include "systemscan.hpp"

#include <QImage>
#include <QWidget>
#include <memory>

class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QGroupBox;
class QLabel;
class QIcon;
class QLineEdit;
class QProcess;
class QPushButton;
class QTemporaryDir;

namespace pasiu {

class SystemScanPanel final : public QWidget
{
    Q_OBJECT
public:
    explicit SystemScanPanel(QWidget *parent = nullptr);
    ~SystemScanPanel() override;
    void activate(bool manual);
    void deactivate();
    void retranslate();
    void setIcons(const QIcon &refresh, const QIcon &scan, const QIcon &cancel);
    bool isScanning() const { return scanning_; }

#ifdef Q_OS_MACOS
    QStringList usbScannerLabels() const;
#endif

signals:
#ifdef Q_OS_MACOS
    void devicesChanged();
#endif
    void scanStarted();
    void scanStopped();
    void imageReady(const QImage &image);
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    void pagesReady(const QList<QImage> &pages);
#endif

private:
#ifdef Q_OS_MACOS
    class MacScanner;
    std::unique_ptr<MacScanner> mac_;
    QComboBox *devices_;
    QPushButton *refresh_;
    QPushButton *scan_;
    QLabel *status_;
    void refreshList();
    void scan();
#elif defined(Q_OS_WIN)
    void refreshDevices();
    void scan();
    void updateControls();
    QComboBox *devices_;
    QPushButton *refresh_;
    QPushButton *scan_;
    QLabel *status_;
    QString detail_;
    const char *message_ = "";
    bool listed_ = false;
    bool searching_ = false;
#else
    enum class Job { List, Options, Scan };
    void refreshDevices();
    void probe(const QString &mode = {});
    void scan();
    void run(Job job, const QStringList &args);
    void stopProcess();
    void finish(Job job, const QByteArray &output, const QString &error);
    void applyOptions(const SystemScanOptions &options);
    void updateControls();
    void setStatus(const char *message, const QString &detail = {});
    QString deviceId() const;
    QSizeF selectedArea() const;

    QGroupBox *settingsGroup_;
    QFormLayout *deviceForm_;
    QFormLayout *form_;
    QComboBox *devices_;
    QPushButton *refresh_;
    QLineEdit *manualId_;
    QPushButton *connect_;
    QComboBox *colors_;
    QComboBox *dpi_;
    QComboBox *area_;
    QDoubleSpinBox *width_;
    QDoubleSpinBox *height_;
    QLabel *status_;
    QLabel *validation_;
    QPushButton *scan_;
    QPushButton *cancel_;
    QProcess *process_ = nullptr;
    std::unique_ptr<QTemporaryDir> output_;
    const char *message_ = "";
    QString detail_;
    SystemScanOptions options_;
    bool manual_ = false;
    bool listed_ = false;
    bool ready_ = false;
    int preferredDpi_ = 300;
#endif
    QGroupBox *deviceGroup_;
    bool scanning_ = false;
};

} // namespace pasiu
