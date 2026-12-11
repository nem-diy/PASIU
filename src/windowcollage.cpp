#include "window.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QPixmap>
#include <QSignalBlocker>
#include <QSpinBox>

namespace pasiu {

QWidget *Window::collagePanel()
{
    auto *panel = new QWidget;
    collageForm_ = new QFormLayout(panel);
    collageForm_->setContentsMargins(0, 0, 0, 0);
    auto *marginHint = new QLabel;
    marginHint->setWordWrap(true);
    localize(marginHint, &QLabel::setText, "For accurate photo sizes, print collages with margins. Borderless printing may crop the edges.");
    collageForm_->addRow(marginHint);
    photoList_ = new QComboBox;
    photoList_->setObjectName(QStringLiteral("collagePhotos"));
    photoList_->setMinimumContentsLength(12);
    photoList_->setIconSize({32, 32});
    photoList_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    localize(photoList_, &QWidget::setToolTip, "To rotate one photo, select it here or click its tile in the preview.");
    addLocalizedRow(collageForm_, "Photos", photoList_);
    connect(photoList_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (previousEdit_) previousEdit_->selectedPhoto = index;
        selectCollagePhoto(index);
    });
    addPhotos_ = new QPushButton;
    removePhoto_ = new QPushButton;
    removePhoto_->setObjectName(QStringLiteral("removeCollagePhoto"));
    localize(addPhotos_, &QPushButton::setText, "Add photos…");
    localize(removePhoto_, &QPushButton::setText, "Remove selected");
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(addPhotos_);
    buttons->addWidget(removePhoto_);
    collageForm_->addRow(buttons);
    connect(addPhotos_, &QPushButton::clicked, this, &Window::chooseCollagePhotos);
    connect(removePhoto_, &QPushButton::clicked, this, &Window::removeCollagePhoto);

    collagePreset_ = new QComboBox;
    collagePreset_->setObjectName(QStringLiteral("collagePreset"));
    const auto preset = [this](const char *name, const QVariant &value) {
        const int index = collagePreset_->count();
        collagePreset_->addItem(QString(), value);
        localize([this, index, name] { collagePreset_->setItemText(index, text(name)); });
    };
    preset("Two photos (1 × 2)", DefaultCollageGrid);
    preset("Automatic layout", QStringLiteral("auto"));
    preset("Fit to sheet (1 × 1)", QSize(1, 1));
    preset("Four photos (2 × 2)", QSize(2, 2));
    preset("Print · 9 × 13 cm", QSizeF(90, 130));
    preset("Print · 10 × 15 cm", QSizeF(100, 150));
    preset("Print · 13 × 18 cm", QSizeF(130, 180));
    preset("Wallet · 5 × 7.5 cm", QSizeF(50, 75));
    preset("Contact sheet (4 × 8)", QSize(4, 8));
    preset("Custom grid…", QStringLiteral("grid"));
    preset("By tile size…", QStringLiteral("size"));
    addLocalizedRow(collageForm_, "Layout", collagePreset_);
    const auto number = [](const char *name) {
        auto *box = new QSpinBox;
        box->setObjectName(QString::fromLatin1(name));
        box->setRange(1, MaxSheets);
        box->setKeyboardTracking(false);
        box->setValue(2);
        return box;
    };
    columns_ = number("collageColumns");
    rows_ = number("collageRows");
    addLocalizedRow(collageForm_, "Columns", columns_);
    addLocalizedRow(collageForm_, "Rows", rows_);
    const auto length = [](const char *name, double minimum, double initial) {
        auto *box = new QDoubleSpinBox;
        box->setObjectName(QString::fromLatin1(name));
        box->setRange(minimum, MaxImageMm);
        box->setDecimals(2);
        box->setSuffix(QStringLiteral(" mm"));
        box->setKeyboardTracking(false);
        box->setValue(initial);
        return box;
    };
    tileWidth_ = length("collageTileWidth", 0.01, 35);
    tileHeight_ = length("collageTileHeight", 0.01, 45);
    collageMargin_ = length("collageMargin", 0, 0);
    collageGap_ = length("collageGap", 0, 0);
    addLocalizedRow(collageForm_, "Tile width", tileWidth_);
    addLocalizedRow(collageForm_, "Tile height", tileHeight_);
    addLocalizedRow(collageForm_, "Page margin", collageMargin_);
    localize(collageMargin_, &QWidget::setToolTip, "Measured from each paper edge. The printer’s minimum margins still apply.");
    addLocalizedRow(collageForm_, "Space between tiles", collageGap_);
    crop_ = new QCheckBox;
    crop_->setObjectName(QStringLiteral("collageCrop"));
    localize(crop_, &QCheckBox::setText, "Crop photos to fill tiles");
    repeatSingle_ = new QCheckBox;
    repeatSingle_->setObjectName(QStringLiteral("collageRepeat"));
    repeatSingle_->setChecked(true);
    localize(repeatSingle_, &QCheckBox::setText, "Repeat this photo in every tile");
    collageForm_->addRow(crop_);
    collageForm_->addRow(repeatSingle_);
    collagePage_ = number("collagePage");
    collagePage_->setRange(1, 1);
    addLocalizedRow(collageForm_, "Preview page", collagePage_);
    connect(collagePreset_, &QComboBox::currentIndexChanged, this, &Window::updateLayout);
    for (auto *box : {columns_, rows_}) {
        connect(box, &QSpinBox::valueChanged, this, &Window::updateLayout);
    }
    connect(collagePage_, &QSpinBox::valueChanged, this, [this](int page) {
        const int capacity = layout_.collage.geometry(layout_.paperMm, layout_.marginsMm).capacity();
        if (capacity > 0 && photoList_->currentIndex() / capacity != page - 1) {
            const QSignalBlocker block(photoList_);
            photoList_->setCurrentIndex(int(qsizetype(page - 1) * capacity));
            if (previousEdit_) previousEdit_->selectedPhoto = photoList_->currentIndex();
        }
        updateCollagePreview();
    });
    for (auto *box : {tileWidth_, tileHeight_, collageMargin_, collageGap_}) {
        connect(box, &QDoubleSpinBox::valueChanged, this, &Window::updateLayout);
    }
    connect(crop_, &QCheckBox::toggled, this, &Window::updateLayout);
    connect(repeatSingle_, &QCheckBox::toggled, this, &Window::updateLayout);
    return panel;
}

void Window::readCollageControls()
{
    auto &collage = layout_.collage;
    collage.enabled = collageMode_->isChecked();
    if (!collage.enabled) {
        return;
    }
    const QVariant preset = collagePreset_->currentData();
    const bool customGrid = preset == QStringLiteral("grid");
    const bool fixedSize = preset == QStringLiteral("size");
    const bool printSize = preset.metaType().id() == QMetaType::QSizeF;
    collageForm_->setRowVisible(columns_, customGrid);
    collageForm_->setRowVisible(rows_, customGrid);
    collageForm_->setRowVisible(tileWidth_, fixedSize);
    collageForm_->setRowVisible(tileHeight_, fixedSize);
    collage.marginMm = collageMargin_->value();
    collage.gapMm = collageGap_->value();
    collage.tileMm = fixedSize ? QSizeF(tileWidth_->value(), tileHeight_->value()) : QSizeF();
    collage.grid = customGrid ? QSize(columns_->value(), rows_->value()) : preset.toSize();
    if (preset == QStringLiteral("auto")) {
        collage.grid = collage.automaticGrid(layout_.paperMm, layout_.marginsMm, image_.size());
    } else if (printSize) {
        collage.tileMm = collage.printOrientation(preset.toSizeF(), layout_.paperMm, layout_.marginsMm, image_.size());
    }
    collage.crop = crop_->isChecked();
    collage.repeatSingle = repeatSingle_->isChecked();
    const auto tiles = collage.geometry(layout_.paperMm, layout_.marginsMm);
    collageForm_->setRowVisible(repeatSingle_, collage.additionalPhotos.isEmpty() && tiles.capacity() > 1);
    const QSignalBlocker block(collagePage_);
    const int pages = std::max(1, collage.pages(tiles));
    collagePage_->setMaximum(pages);
    if (tiles.capacity() && photoList_->currentIndex() >= 0) {
        collagePage_->setValue(1 + photoList_->currentIndex() / tiles.capacity());
    }
    collagePage_->setSuffix(QStringLiteral(" / %1").arg(pages));
    collageForm_->setRowVisible(collagePage_, pages > 1);
}

void Window::setPhotoIcon(int index, const QImage &thumbnail)
{
    const auto icon = thumbnail.scaled(photoList_->iconSize(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
    photoList_->setItemIcon(index, QPixmap::fromImage(icon));
}

void Window::updatePhotoList()
{
    const QSignalBlocker block(photoList_);
    const int selected = photoList_->currentIndex();
    photoList_->clear();
    const auto add = [this](const QString &path, const QImage &thumbnail) {
        const int index = photoList_->count();
        photoList_->addItem(path.isEmpty() ? text("Scan") : QFileInfo(path).fileName());
        setPhotoIcon(index, thumbnail);
        photoList_->setItemData(index, path, Qt::ToolTipRole);
    };
    if (!image_.isNull()) {
        add(imagePath_, thumbnail_);
        for (qsizetype i = 0; i < additionalPaths_.size(); ++i) {
            add(additionalPaths_.at(i), collageThumbnails_.at(i));
        }
        photoList_->setCurrentIndex(std::clamp(selected, 0, photoList_->count() - 1));
    }
}

void Window::selectCollagePhoto(int index)
{
    if (index < 0 || index >= photoList_->count() || !layout_.collage.enabled) {
        return;
    }
    const QSignalBlocker photoBlock(photoList_), pageBlock(collagePage_);
    photoList_->setCurrentIndex(index);
    const int capacity = layout_.collage.geometry(layout_.paperMm, layout_.marginsMm).capacity();
    if (capacity) {
        collagePage_->setValue(1 + index / capacity);
    }
    updateCollagePreview();
}

void Window::removeCollagePhoto()
{
    const int selected = photoList_->currentIndex();
    if (busy_ || selected < 0) {
        return;
    }
    if (additionalPaths_.isEmpty()) {
        imagePath_.clear();
        setImage({});
        updatePhotoList();
        recordEdit();
        return;
    }
    const int index = std::max(0, selected - 1);
    const QString path = additionalPaths_.takeAt(index);
    QImage image = layout_.collage.additionalPhotos.takeAt(index);
    collageThumbnails_.removeAt(index);
    grayCollageThumbnails_.clear();
    if (selected == 0) {
        imagePath_ = path;
        setImage(std::move(image));
    }
    updatePhotoList();
    updateLayout();
    recordEdit();
}

} // namespace pasiu
