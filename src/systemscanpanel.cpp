#include "systemscanpanel.hpp"
#include "language.hpp"
#include "layout.hpp"

#include <QComboBox>
#include <QGroupBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QImageReader>
#include <QIcon>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace pasiu {
namespace {

constexpr qint64 MaxScanPixels = 60'000'000;

QString modeLabel(const QString &mode)
{
    if (mode.compare(QStringLiteral("Color"), Qt::CaseInsensitive) == 0) {
        return text("Color");
    }
    if (mode.compare(QStringLiteral("Gray"), Qt::CaseInsensitive) == 0
        || mode.compare(QStringLiteral("Grayscale"), Qt::CaseInsensitive) == 0) {
        return text("Grayscale");
    }
    if (mode.compare(QStringLiteral("Lineart"), Qt::CaseInsensitive) == 0) {
        return text("Black and white");
    }
    return mode;
}

} // namespace

SystemScanPanel::SystemScanPanel(QWidget *parent) : QWidget(parent)
{
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    deviceGroup_ = new QGroupBox;
    settingsGroup_ = new QGroupBox;
    column->addWidget(deviceGroup_);
    column->addWidget(settingsGroup_);
    deviceForm_ = new QFormLayout(deviceGroup_);
    form_ = new QFormLayout(settingsGroup_);
    for (auto *form : {deviceForm_, form_}) {
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    }
    const auto combo = [](const char *name) {
        auto *box = new QComboBox;
        box->setObjectName(QString::fromLatin1(name));
        box->setMinimumContentsLength(12);
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        return box;
    };
    devices_ = combo("systemScanners");
    refresh_ = new QPushButton;
    refresh_->setObjectName(QStringLiteral("refreshScanners"));
    manualId_ = new QLineEdit(QSettings().value(QStringLiteral("manualSaneDevice")).toString());
    manualId_->setObjectName(QStringLiteral("manualSaneDevice"));
    manualId_->setPlaceholderText(QStringLiteral("net:host:device"));
    connect_ = new QPushButton;
    colors_ = combo("systemScanColor");
    dpi_ = combo("systemScanDpi");
    dpi_->setEditable(true);
    dpi_->setInsertPolicy(QComboBox::NoInsert);
    auto *validator = new QIntValidator(1, 1'000'000, dpi_);
    validator->setLocale(QLocale::c());
    dpi_->setValidator(validator);
    area_ = combo("systemScanArea");
    const auto length = [] {
        auto *box = new QDoubleSpinBox;
        box->setDecimals(2);
        box->setSuffix(QStringLiteral(" mm"));
        box->setKeyboardTracking(false);
        return box;
    };
    width_ = length();
    height_ = length();
    width_->setObjectName(QStringLiteral("systemScanWidth"));
    height_->setObjectName(QStringLiteral("systemScanHeight"));
    status_ = new QLabel;
    status_->setObjectName(QStringLiteral("systemScanStatus"));
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    validation_ = new QLabel;
    validation_->setWordWrap(true);
    scan_ = new QPushButton;
    scan_->setObjectName(QStringLiteral("scanSystemPage"));
    cancel_ = new QPushButton;
    const auto addField = [](QFormLayout *form, QWidget *field) {
        auto *label = new QLabel;
        label->setBuddy(field);
        form->addRow(label, field);
    };
    addField(deviceForm_, devices_);
    deviceForm_->addRow(refresh_);
    addField(deviceForm_, manualId_);
    deviceForm_->addRow(connect_);
    deviceForm_->addRow(status_);
    for (QWidget *field : QList<QWidget *>{colors_, dpi_, area_, width_, height_})
        addField(form_, field);
    form_->addRow(validation_);
    form_->addRow(scan_);
    form_->addRow(cancel_);
    connect(refresh_, &QPushButton::clicked, this, &SystemScanPanel::refreshDevices);
    connect(connect_, &QPushButton::clicked, this, [this] { probe(); });
    connect(manualId_, &QLineEdit::returnPressed, connect_, &QPushButton::click);
    connect(manualId_, &QLineEdit::textChanged, this, [this] {
        stopProcess();
        ready_ = false;
        setStatus("");
        updateControls();
    });
    connect(devices_, &QComboBox::currentIndexChanged, this, [this] { probe(); });
    connect(colors_, &QComboBox::activated, this, [this] {
        preferredDpi_ = dpi_->currentText().toInt();
        probe(colors_->currentData().toString());
    });
    connect(dpi_, &QComboBox::currentTextChanged, this, &SystemScanPanel::updateControls);
    connect(area_, &QComboBox::currentIndexChanged, this, &SystemScanPanel::updateControls);
    connect(width_, &QDoubleSpinBox::valueChanged, this, &SystemScanPanel::updateControls);
    connect(height_, &QDoubleSpinBox::valueChanged, this, &SystemScanPanel::updateControls);
    connect(scan_, &QPushButton::clicked, this, &SystemScanPanel::scan);
    connect(cancel_, &QPushButton::clicked, this, [this] {
        stopProcess();
        scanning_ = false;
        setStatus("Scan cancelled.");
        updateControls();
        emit scanStopped();
    });
    retranslate();
    updateControls();
}

SystemScanPanel::~SystemScanPanel()
{
    stopProcess();
    // the window can close while a cancelled scan process is still running
    for (auto *child : findChildren<QProcess *>(QString(), Qt::FindDirectChildrenOnly)) {
        if (child->state() != QProcess::NotRunning) {
            child->kill();
            child->waitForFinished(1000);
        }
    }
}

void SystemScanPanel::setIcons(const QIcon &refresh, const QIcon &scan, const QIcon &cancel)
{
    refresh_->setIcon(refresh);
    scan_->setIcon(scan);
    cancel_->setIcon(cancel);
}

void SystemScanPanel::setStatus(const char *message, const QString &detail)
{
    message_ = message;
    detail_ = detail;
    QString value = *message ? text(message) : QString();
    if (value.contains(QStringLiteral("%1"))) {
        value = value.arg(detail);
    }
    status_->setText(value);
    status_->setVisible(!value.isEmpty());
}

void SystemScanPanel::retranslate()
{
    deviceGroup_->setTitle(text("Scanner"));
    settingsGroup_->setTitle(text("Scan settings"));
    const auto caption = [](QFormLayout *form, QWidget *field, const char *source) {
        qobject_cast<QLabel *>(form->labelForField(field))->setText(text(source));
    };
    caption(deviceForm_, devices_, "System scanner");
    caption(deviceForm_, manualId_, "SANE device name");
    caption(form_, colors_, "Scan color");
    caption(form_, dpi_, "Resolution (DPI)");
    caption(form_, area_, "Scan area");
    caption(form_, width_, "Scan width");
    caption(form_, height_, "Scan height");
    refresh_->setText(text("Refresh scanner list"));
    connect_->setText(text("Connect scanner"));
    scan_->setText(text("Scan into editor"));
    cancel_->setText(text("Cancel scan"));
    devices_->setPlaceholderText(text("Choose a scanner…"));
    for (int i = 0; i < colors_->count(); ++i) {
        colors_->setItemText(i, modeLabel(colors_->itemData(i).toString()));
    }
    if (area_->count()) {
        area_->setItemText(0, text("Device default"));
        area_->setItemText(1, text("Full bed · %1").arg(paperLabel({options_.width.maximum, options_.height.maximum})));
        for (int i = 2; i < area_->count() - 1; ++i) {
            area_->setItemText(i, paperLabel(area_->itemData(i).toSizeF()));
        }
        area_->setItemText(area_->count() - 1, text("Custom size…"));
    }
    setStatus(message_, detail_);
    updateControls();
}

QString SystemScanPanel::deviceId() const
{
    return manual_ ? manualId_->text().trimmed() : devices_->currentData().toString();
}

void SystemScanPanel::activate(bool manual)
{
    if (manual_ != manual) {
        stopProcess();
        manual_ = manual;
        ready_ = false;
        setStatus("");
    }
    updateControls();
    if (!manual_ && !process_) {
        if (!listed_) {
            refreshDevices();
        } else if (!ready_ && !deviceId().isEmpty()) {
            probe();
        }
    }
}

void SystemScanPanel::deactivate()
{
    if (!scanning_ && process_) {
        stopProcess();
        setStatus("");
        updateControls();
    }
}

void SystemScanPanel::refreshDevices()
{
    listed_ = false;
    ready_ = false;
    setStatus("Looking for system scanners…");
    run(Job::List, {QStringLiteral("-f"), QStringLiteral("%d\t%v\t%m\t%t%n")});
}

void SystemScanPanel::probe(const QString &mode)
{
    ready_ = false;
    if (deviceId().isEmpty()) {
        stopProcess();
        updateControls();
        return;
    }
    if (mode.isEmpty()) {
        preferredDpi_ = 300;
    }
    setStatus("Reading scanner capabilities…");
    auto args = systemScanArguments(deviceId(), mode, 0, {});
    args << QStringLiteral("-A");
    run(Job::Options, args);
}

QSizeF SystemScanPanel::selectedArea() const
{
    if (!options_.hasArea() || area_->currentIndex() <= 0) {
        return {};
    }
    return area_->currentData().isValid() ? area_->currentData().toSizeF() : QSizeF(width_->value(), height_->value());
}

void SystemScanPanel::scan()
{
    if (!ready_ || process_ || !scan_->isEnabled()) {
        return;
    }
    output_ = std::make_unique<QTemporaryDir>();
    if (!output_->isValid()) {
        setStatus("Could not create the scan file. %1", output_->errorString());
        return;
    }
    scanning_ = true;
    setStatus("Scanning…");
    emit scanStarted();
    run(Job::Scan, systemScanArguments(deviceId(), colors_->currentData().toString(),
        options_.dpi.available() ? dpi_->currentText().toInt() : 0, selectedArea()));
}

void SystemScanPanel::run(Job job, const QStringList &args)
{
    if (process_) {
        stopProcess();
    }
    const QString program = QStandardPaths::findExecutable(QStringLiteral("scanimage"));
    if (program.isEmpty()) {
        finish(job, {}, text("System scanning needs scanimage. You can connect directly to a network scanner in Advanced options."));
        return;
    }
    auto *process = new QProcess(this);
    process_ = process;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    if (env.contains(QStringLiteral("PASIU_HOST_LD_LIBRARY_PATH"))) {
        const auto host = env.value(QStringLiteral("PASIU_HOST_LD_LIBRARY_PATH"));
        if (host.isEmpty()) {
            env.remove(QStringLiteral("LD_LIBRARY_PATH"));
        } else {
            env.insert(QStringLiteral("LD_LIBRARY_PATH"), host);
        }
    }
    process->setProcessEnvironment(env);
    process->setStandardInputFile(QProcess::nullDevice());
    if (job == Job::Scan) {
        process->setStandardOutputFile(output_->filePath(QStringLiteral("scan.pnm")));
        auto *sizeCheck = new QTimer(process);
        connect(sizeCheck, &QTimer::timeout, this, [this, process] {
            if (process_ == process && QFileInfo(output_->filePath(QStringLiteral("scan.pnm"))).size() > MaxScanPixels * 6 + 65536) {
                stopProcess();
                finish(Job::Scan, {}, text("The scan exceeds 60 million pixels. Lower the DPI or choose a smaller area."));
            }
        });
        sizeCheck->start(400);
    }
    connect(process, &QProcess::finished, this, [this, process, job](int code, QProcess::ExitStatus status) {
        if (process_ != process) {
            return;
        }
        process_ = nullptr;
        const QByteArray data = job == Job::Scan ? QByteArray() : process->readAllStandardOutput();
        const QString reason = QString::fromLocal8Bit(process->readAllStandardError()).trimmed();
        process->deleteLater();
        const bool ok = status == QProcess::NormalExit && code == 0;
        finish(job, data, ok ? QString() : (reason.isEmpty() ? text("The scanner did not complete the request.") : reason));
    });
    connect(process, &QProcess::errorOccurred, this, [this, process, job](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || process_ != process) {
            return;
        }
        const auto reason = process->errorString();
        stopProcess();
        finish(job, {}, reason);
    });
    QTimer::singleShot(job == Job::Scan ? 300'000 : 30'000, process, [this, process, job] {
        if (process_ == process) {
            stopProcess();
            finish(job, {}, text("The scanner timed out. Check its connection and try again."));
        }
    });
    updateControls();
    process->start(program, args);
}

void SystemScanPanel::stopProcess()
{
    if (process_) {
        auto *old = process_;
        process_ = nullptr;
        old->disconnect(this);
        if (old->state() == QProcess::NotRunning) {
            old->deleteLater();
        } else {
            connect(old, &QProcess::stateChanged, old, [old](QProcess::ProcessState state) {
                if (state == QProcess::Running) {
                    old->kill();
                } else if (state == QProcess::NotRunning) {
                    old->deleteLater();
                }
            });
            old->kill();
        }
    }
    output_.reset();
}

void SystemScanPanel::finish(Job job, const QByteArray &data, const QString &error)
{
    if (job == Job::Scan) {
        scanning_ = false;
        QImage image;
        QString problem = error;
        if (problem.isEmpty() && output_) {
            QImageReader reader(output_->filePath(QStringLiteral("scan.pnm")));
            const auto size = reader.size();
            if (size.isEmpty()) {
                problem = reader.errorString();
            } else if (qint64(size.width()) * size.height() > MaxScanPixels) {
                problem = text("The scan exceeds 60 million pixels. Lower the DPI or choose a smaller area.");
            } else {
                image = reader.read();
                if (image.isNull()) {
                    problem = reader.errorString();
                }
            }
        }
        output_.reset();
        setStatus(problem.isEmpty() ? "" : "%1", problem);
        updateControls();
        if (image.isNull()) {
            emit scanStopped();
        } else {
            emit imageReady(image);
        }
        return;
    }
    if (!error.isEmpty()) {
        ready_ = false;
        if (job == Job::List) {
            const QSignalBlocker block(devices_);
            devices_->clear();
        }
        setStatus("%1", error);
        updateControls();
        return;
    }
    if (job == Job::List) {
        listed_ = true;
        const auto devices = parseSystemScanners(data);
        const QSignalBlocker block(devices_);
        devices_->clear();
        for (const auto &device : devices) {
            const bool sameName = std::ranges::count(devices, device.name, &SystemScanner::name) > 1;
            devices_->addItem(sameName ? QStringLiteral("%1 (%2)").arg(device.name, device.id) : device.name, device.id);
            devices_->setItemData(devices_->count() - 1, device.id, Qt::ToolTipRole);
        }
        if (devices.isEmpty()) {
            setStatus("No system scanners found. Connect a scanner and refresh, or open Advanced options for a network scanner.");
        } else {
            devices_->setCurrentIndex(std::max(0, devices_->findData(QSettings().value(QStringLiteral("systemScanner")))));
            probe();
            return;
        }
    } else {
        applyOptions(parseSystemScanOptions(data));
        QSettings().setValue(manual_ ? QStringLiteral("manualSaneDevice") : QStringLiteral("systemScanner"), deviceId());
        ready_ = true;
        setStatus("");
    }
    updateControls();
}

void SystemScanPanel::applyOptions(const SystemScanOptions &options)
{
    const QSignalBlocker colorBlock(colors_), dpiBlock(dpi_), areaBlock(area_), widthBlock(width_), heightBlock(height_);
    const QVariant previousArea = area_->currentData();
    const bool wasCustom = area_->count() && area_->currentIndex() == area_->count() - 1;
    options_ = options;
    colors_->clear();
    for (const auto &mode : options.modes) {
        colors_->addItem(modeLabel(mode), mode);
    }
    colors_->setCurrentIndex(std::max(0, colors_->findData(options.mode)));
    dpi_->clear();
    const auto values = options.suggestedDpi();
    for (int value : values) {
        dpi_->addItem(QString::number(value));
    }
    if (options.dpi.accepts(preferredDpi_)) {
        dpi_->setCurrentText(QString::number(preferredDpi_));
    } else if (!values.isEmpty()) {
        const int nearest = *std::ranges::min_element(values, {}, [this](int value) { return std::abs(value - preferredDpi_); });
        dpi_->setCurrentText(QString::number(nearest));
    }
    area_->clear();
    if (options.hasArea()) {
        area_->addItem(text("Device default"));
        const QSizeF bed(options.width.maximum, options.height.maximum);
        area_->addItem(text("Full bed · %1").arg(paperLabel(bed)), bed);
        for (const auto &preset : paperPresets()) {
            if (options.fits(preset.sizeMm)) {
                area_->addItem(paperLabel(preset.sizeMm), preset.sizeMm);
            }
        }
        area_->addItem(text("Custom size…"));
        width_->setRange(std::max(0.01, options.width.minimum), bed.width());
        height_->setRange(std::max(0.01, options.height.minimum), bed.height());
        if (!wasCustom) {
            width_->setValue(options.width.current > 0 ? options.width.current : bed.width());
            height_->setValue(options.height.current > 0 ? options.height.current : bed.height());
        }
        area_->setCurrentIndex(wasCustom ? area_->count() - 1 : std::max(0, area_->findData(previousArea)));
    }
}

void SystemScanPanel::updateControls()
{
    deviceForm_->setRowVisible(devices_, !manual_);
    deviceForm_->setRowVisible(refresh_, !manual_);
    deviceForm_->setRowVisible(manualId_, manual_);
    deviceForm_->setRowVisible(connect_, manual_);
    devices_->setEnabled(!scanning_ && devices_->count() > 0);
    manualId_->setEnabled(!scanning_);
    refresh_->setEnabled(!process_);
    connect_->setEnabled(!process_ && !deviceId().isEmpty());
    const bool options = ready_ || scanning_;
    form_->setRowVisible(colors_, options && !options_.modes.isEmpty());
    form_->setRowVisible(dpi_, options && options_.dpi.available());
    form_->setRowVisible(area_, options && options_.hasArea());
    const bool custom = options && options_.hasArea() && area_->currentIndex() == area_->count() - 1;
    form_->setRowVisible(width_, custom);
    form_->setRowVisible(height_, custom);
    for (QWidget *widget : QList<QWidget *>{colors_, dpi_, area_, width_, height_}) {
        widget->setEnabled(!process_);
    }
    const int dpi = dpi_->currentText().toInt();
    const bool validDpi = !options_.dpi.available() || options_.dpi.accepts(dpi);
    const auto area = selectedArea();
    QSizeF estimate = area;
    if (estimate.isEmpty()) {
        estimate = {options_.width.current, options_.height.current};
    }
    const bool tooLarge = !estimate.isEmpty() && dpi > 0
        && (estimate.width() * dpi / 25.4) * (estimate.height() * dpi / 25.4) > MaxScanPixels;
    const QString error = !validDpi ? text("Choose a resolution supported by this scanner.")
        : !area.isEmpty() && !options_.fits(area) ? text("Choose an area supported by this scanner.")
        : tooLarge ? text("The scan exceeds 60 million pixels. Lower the DPI or choose a smaller area.") : QString();
    validation_->setText(error);
    validation_->setVisible(ready_ && !process_ && !error.isEmpty());
    scan_->setEnabled(ready_ && !process_ && error.isEmpty());
    form_->setRowVisible(scan_, !scanning_);
    form_->setRowVisible(cancel_, scanning_);
}

} // namespace pasiu
