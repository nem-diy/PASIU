#include "window.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QGroupBox>
#include <QVBoxLayout>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QIODevice>
#include <algorithm>
#include <cmath>

namespace pasiu {
namespace {

double testLineLimit(QSizeF area)
{
    // leave room for the end marks on every edge
    return std::floor(90 * std::min(area.width(), area.height())) / 100;
}

} // namespace

QWidget *Window::calibrationPanel()
{
    auto *panel = new QWidget;
    auto *column = new QVBoxLayout(panel);
    const auto section = [this, column](const char *title) {
        auto *group = new QGroupBox;
        localize(group, &QGroupBox::setTitle, title);
        column->addWidget(group);
        auto *form = new QFormLayout(group);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        return form;
    };
    auto *test = section("Test sheet");
    calibrationPaper_ = new QComboBox;
    localize(calibrationPaper_, &QComboBox::setPlaceholderText, "Choose a printer…");
    localize(calibrationPaper_, &QWidget::setToolTip, "Select a printer in Layout and choose a supported paper size.");
    calibrationPaper_->setObjectName(QStringLiteral("calibrationPaper"));
    calibrationPaper_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    calibrationPaper_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    auto *paperLabel = new QLabel;
    localize(paperLabel, &QLabel::setText, "Paper size");
    paperLabel->setBuddy(calibrationPaper_);
    test->addRow(paperLabel);
    test->addRow(calibrationPaper_);
    connect(calibrationPaper_, &QComboBox::activated, this, [this](int index) {
        paper_->setCurrentIndex(calibrationPaper_->itemData(index).toInt());
        savedCalibrations_->setCurrentIndex(savedCalibrations_->findData(calibrationKey_));
    });
    auto *instructions = new QLabel;
    instructions->setWordWrap(true);
    localize(instructions, &QLabel::setText,
             "Choose a paper size. Print a test sheet, measure between the end marks on each line and save both measurements. Test sheets always use the original scale.");
    test->addRow(instructions);
    const auto lengthBox = [](const char *name) {
        auto *box = new QDoubleSpinBox;
        box->setObjectName(QString::fromLatin1(name));
        box->setDecimals(2);
        box->setRange(0.01, 10000);
        box->setKeyboardTracking(false);
        box->setSuffix(QStringLiteral(" mm"));
        return box;
    };
    targetLength_ = lengthBox("calibrationLength");
    measuredX_ = lengthBox("calibrationX");
    measuredY_ = lengthBox("calibrationY");
    addLocalizedRow(test, "Test line length", targetLength_);
    testSheet_ = new QPushButton;
    testSheet_->setObjectName(QStringLiteral("printCalibration"));
    localize(testSheet_, &QPushButton::setText, "Print test sheet");
    test->addRow(testSheet_);
    auto *measurements = section("Measurements");
    addLocalizedRow(measurements, "Horizontal", measuredX_);
    addLocalizedRow(measurements, "Vertical", measuredY_);
    saveCalibration_ = new QPushButton;
    saveCalibration_->setObjectName(QStringLiteral("saveCalibration"));
    measurements->addRow(saveCalibration_);
    auto *saved = section("Saved calibrations");
    savedCalibrations_ = new QComboBox;
    savedCalibrations_->setObjectName(QStringLiteral("savedCalibrations"));
    savedCalibrations_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    savedCalibrations_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    localize(savedCalibrations_, &QWidget::setAccessibleName, "Saved calibrations");
    saved->addRow(savedCalibrations_);
    deleteCalibration_ = new QPushButton;
    deleteCalibration_->setObjectName(QStringLiteral("deleteCalibration"));
    localize(deleteCalibration_, &QPushButton::setText, "Delete");
    localize(deleteCalibration_, &QWidget::setToolTip, "Delete selected calibration");
    saved->addRow(deleteCalibration_);
    column->addStretch();
    connect(savedCalibrations_, &QComboBox::currentIndexChanged, this, [this] {
        updateCalibrationEditor(true);
    });
    localize([this] { updateCalibrationEditor(false); });
    connect(deleteCalibration_, &QPushButton::clicked, this, [this] {
        const QString key = savedCalibrations_->currentData().toString();
        if (key.isEmpty()) return;
        settings_.remove(key);
        // keep older borderless settings from restoring this deleted profile
        settings_.setValue(key + "/ignoreLegacy", true);
        if (key == calibrationKey_) calibrationKey_.clear();
        refreshSavedCalibrations(calibrationKey_);
        updateCalibration();
        updateCalibrationEditor(true);
    });
    refreshSavedCalibrations({});
    connect(testSheet_, &QPushButton::clicked, this, &Window::printCalibration);
    connect(targetLength_, &QDoubleSpinBox::valueChanged, this, [this](double length) {
        if (calibrationKey_.isEmpty()) return;
        settings_.setValue(calibrationKey_ + "/length", length);
        measuredX_->setValue(length / calibrationScale_.width());
        measuredY_->setValue(length / calibrationScale_.height());
    });
    connect(saveCalibration_, &QPushButton::clicked, this, [this] {
        const QString selected = savedCalibrations_->currentData().toString();
        const QString key = selected.isEmpty() ? calibrationKey_ : selected;
        if (key.isEmpty()) return;
        const double length = targetLength_->value();
        const QSizeF scale(length / measuredX_->value(), length / measuredY_->value());
        settings_.setValue(key + "/length", length);
        settings_.setValue(key + "/scale", scale);
        if (key == calibrationKey_) {
            calibrationScale_ = scale;
            settings_.setValue(key + "/label", calibrationDescription_);
        }
        refreshSavedCalibrations(key);
        statusBar()->showMessage(text("Calibration saved for this print profile."), 5000);
    });
    return panel;
}

void Window::refreshSavedCalibrations(const QString &preferredKey)
{
    const QSignalBlocker block(savedCalibrations_);
    savedCalibrations_->clear();
    static const QRegularExpression printOptions(QStringLiteral(R"( · [0-9]+ DPI(?: · .*|$))"));
    settings_.beginGroup(QStringLiteral("printCalibration"));
    for (const QString &group : settings_.childGroups()) {
        if (!settings_.contains(group + "/scale")) continue;
        const QString label = settings_.value(group + "/label").toString();
        const auto match = printOptions.match(label);
        const QString name = match.hasMatch() ? label.left(match.capturedStart()) : label;
        savedCalibrations_->addItem(name.isEmpty() ? text("Earlier calibration (%1)").arg(group.left(8)) : name,
                                    QStringLiteral("printCalibration/") + group);
        savedCalibrations_->setItemData(savedCalibrations_->count() - 1, label, Qt::ToolTipRole);
    }
    settings_.endGroup();
    const int selected = savedCalibrations_->findData(preferredKey);
    savedCalibrations_->setCurrentIndex(selected);
    savedCalibrations_->setEnabled(savedCalibrations_->count() > 0);
    updateCalibrationEditor(false);
}

void Window::updateCalibration()
{
    if (!testSheet_) return;
    const double limit = testLineLimit(layout_.printableOnSheet().size());
    const bool ready = printMedia_ && !printer_.uri.isEmpty() && limit >= 1;
    const int paperIndex = paper_->currentIndex();
    const int customIndex = media_.size();
    int customItem = calibrationPaper_->findData(customIndex);
    if (ready && paperIndex == customIndex) {
        if (customItem < 0) calibrationPaper_->addItem(printMedia_->label(), customIndex);
        else calibrationPaper_->setItemText(customItem, printMedia_->label());
    } else if (customItem >= 0) {
        calibrationPaper_->removeItem(customItem);
    }
    calibrationPaper_->setCurrentIndex(calibrationPaper_->findData(paperIndex));
    calibrationPaper_->setEnabled(!busy_ && !printerProbe_ && calibrationPaper_->count() > 0);
    if (!ready) {
        const bool changed = !calibrationKey_.isEmpty();
        calibrationKey_.clear();
        calibrationScale_ = {1, 1};
        calibrationDescription_.clear();
        updateCalibrationEditor(changed);
        return;
    }
    const Media &media = *printMedia_;
    const int quality = quality_->currentData().toInt();
    QByteArray identity;
    QDataStream id(&identity, QIODevice::WriteOnly);
    id.setVersion(QDataStream::Qt_6_4);
    id << printer_.uri.toEncoded() << media.sizeMm << media.marginsMm << media.name << media.type << media.source
       << layout_.dpi << quality << layout_.grayscale;
    if (isDirectPrinter(printer_.uri)) id << directFormat_->currentData().toInt();
    const QString key = QStringLiteral("printCalibration/") +
        QString::fromLatin1(QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex());
    QStringList profile{printer_.name, media.label(), QStringLiteral("%1 DPI").arg(layout_.dpi),
                        layout_.grayscale ? text("Grayscale output") : text("Color")};
    if (!printer_.printQualities.isEmpty()) profile << quality_->currentText();
    if (isDirectPrinter(printer_.uri)) profile << directFormat_->currentText();
    calibrationDescription_ = profile.join(QStringLiteral(" · "));
    if (key == calibrationKey_) {
        updateCalibrationEditor(false);
        return;
    }
    calibrationKey_ = key;
    if (settings_.contains(key + "/scale")) {
        settings_.setValue(key + "/label", calibrationDescription_);
    }
    QSizeF initial{1, 1};
    if (media.borderless() && !settings_.value(key + "/ignoreLegacy", false).toBool()) {
        const QString legacy = QStringLiteral("borderlessCalibration/%1/%2x%3")
            .arg(QString::fromLatin1(printer_.uri.toEncoded().toBase64(QByteArray::Base64UrlEncoding)))
            .arg(qRound(media.sizeMm.width() * 100)).arg(qRound(media.sizeMm.height() * 100));
        const double length = settings_.value(legacy, 100.0).toDouble();
        if (length >= 50 && length <= 150) initial = {100 / length, 100 / length};
    }
    calibrationScale_ = settings_.value(key + "/scale", initial).toSizeF();
    if (calibrationScale_.isEmpty()) calibrationScale_ = {1, 1};
    refreshSavedCalibrations(key);
    updateCalibrationEditor(true);
}

void Window::updateCalibrationEditor(bool loadValues)
{
    const QString selected = savedCalibrations_->currentData().toString();
    const bool saved = !selected.isEmpty();
    const bool otherProfile = saved && selected != calibrationKey_;
    const bool available = !busy_ && !printerProbe_;
    const bool canPrint = available && !calibrationKey_.isEmpty() && !otherProfile;
    targetLength_->setEnabled(canPrint);
    testSheet_->setEnabled(canPrint);
    for (QWidget *field : QList<QWidget *>{measuredX_, measuredY_, saveCalibration_})
        field->setEnabled(canPrint || (saved && available));
    deleteCalibration_->setEnabled(saved && available);
    saveCalibration_->setText(text(saved ? "Update measurements" : "Save measurements"));
    savedCalibrations_->setPlaceholderText(text(savedCalibrations_->count()
        ? "Choose a saved calibration…" : "No saved calibrations"));
    savedCalibrations_->setToolTip(savedCalibrations_->currentData(Qt::ToolTipRole).toString());
    if (!loadValues) return;

    const QString key = saved ? selected : calibrationKey_;
    const double length = key.isEmpty() ? 100.0 : settings_.value(key + "/length", 100.0).toDouble();
    const double limit = otherProfile ? length : testLineLimit(layout_.printableOnSheet().size());
    const QSignalBlocker block(targetLength_);
    targetLength_->setRange(1, std::max(1.0, limit));
    targetLength_->setValue(length);
    QSizeF scale = otherProfile ? settings_.value(key + "/scale").toSizeF() : calibrationScale_;
    if (scale.isEmpty()) scale = {1, 1};
    measuredX_->setValue(targetLength_->value() / scale.width());
    measuredY_->setValue(targetLength_->value() / scale.height());
}

void Window::printCalibration()
{
    if (calibrationKey_.isEmpty() || !testSheet_->isEnabled()) return;
    Layout sheet;
    sheet.paperMm = layout_.paperMm;
    sheet.marginsMm = layout_.marginsMm;
    sheet.dpi = layout_.dpi;
    sheet.grayscale = layout_.grayscale;
    const QSizeF area = sheet.printableOnSheet().size();
    const double side = targetLength_->value() / 0.9;
    sheet.imageMm = {(area.width() - side) / 2, (area.height() - side) / 2, side, side};
    QImage pattern(1000, 1000, QImage::Format_RGB32);
    pattern.fill(Qt::white);
    QPainter painter(&pattern);
    painter.setPen(QPen(Qt::black, std::clamp(200.0 / side, 1.0, 10.0)));
    painter.drawLine(50, 500, 950, 500);
    painter.drawLine(500, 50, 500, 950);
    for (int end : {50, 950}) {
        painter.drawLine(end, 485, end, 515);
        painter.drawLine(485, end, 515, end);
    }
    painter.end();
    sendSheets(sheet, pattern);
}

} // namespace pasiu
