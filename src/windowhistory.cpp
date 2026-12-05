#include "window.hpp"
#include "preview.hpp"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLineEdit>
#include <QTabWidget>
#include <QMenuBar>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QSpinBox>
#include <algorithm>

namespace pasiu {

void Window::initHistory()
{
    auto *menu = menuBar()->addMenu(QString());
    localize(menu, &QMenu::setTitle, "&Edit");
    undo_ = menu->addAction(QString(), this, [this] { stepHistory(false); });
    redo_ = menu->addAction(QString(), this, [this] { stepHistory(true); });
    localize(undo_, &QAction::setText, "Undo");
    localize(redo_, &QAction::setText, "Redo");
    undo_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Z));
    redo_->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_Y), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z)});
    updateHistoryActions();

    for (auto *box : {width_, height_, left_, top_, paperWidth_, paperHeight_, overlap_,
                      tileWidth_, tileHeight_, collageMargin_, collageGap_}) {
        historyFields_.append({box, "value"});
        connect(box, &QDoubleSpinBox::valueChanged, this, &Window::recordEdit);
    }
    for (auto *box : {rows_, columns_}) {
        historyFields_.append({box, "value"});
        connect(box, &QSpinBox::valueChanged, this, &Window::recordEdit);
    }
    for (auto *box : {keepRatio_, lockPosition_, grayscale_, poster_, offlineBorderless_, crop_, repeatSingle_}) {
        historyFields_.append({box, "checked"});
        connect(box, &QCheckBox::toggled, this, &Window::recordEdit);
    }
    historyFields_.append({collagePreset_, "currentIndex"});
    connect(collagePreset_, &QComboBox::currentIndexChanged, this, &Window::recordEdit);
    connect(collageMode_, &QCheckBox::toggled, this, &Window::recordEdit);
    connect(paper_, &QComboBox::currentIndexChanged, this, &Window::recordEdit);
    connect(dpi_, &QComboBox::activated, this, &Window::recordEdit);
    connect(dpi_->lineEdit(), &QLineEdit::editingFinished, this, &Window::recordEdit);
    connect(fit_, &QPushButton::clicked, this, &Window::recordEdit);
    connect(center_, &QPushButton::clicked, this, &Window::recordEdit);
    connect(preview_, &Preview::placementFinished, this, &Window::recordEdit);
}

bool Window::handleEditorShortcut(QObject *watched, QKeyEvent *event)
{
    if (!undo_ || (event->key() != Qt::Key_Z && event->key() != Qt::Key_Y)) return false;
    auto *field = qobject_cast<QWidget *>(watched);
    if (!field || field->window() != this || !tabs_->widget(0)->isAncestorOf(field)) return false;
    auto *line = qobject_cast<QLineEdit *>(field);
    if (!line) line = field->findChild<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
    if (!line) return false;
    const QKeySequence key(event->keyCombination());
    for (auto *action : {undo_, redo_}) {
        if (!action->isEnabled() || !action->shortcuts().contains(key)) continue;
        if (line->isModified() && (action == undo_ ? line->isUndoAvailable() : line->isRedoAvailable())) return false;
        action->trigger();
        return true;
    }
    return false;
}

Window::EditorState Window::editorState() const
{
    QVariantList fields;
    for (const auto &[control, property] : historyFields_) {
        fields.append(control->property(property));
    }
    const int paper = paper_->currentIndex();
    return {image_, thumbnail_, imagePath_, layout_.collage.additionalPhotos, collageThumbnails_, additionalPaths_,
            layout_.cropPosition, layout_.cropZoom, cropAspect_, preciseImageSize_, reference_, fittedToPage_,
            collageMode_->isChecked(), fields, paper >= 0 && paper < media_.size()
                ? std::optional<Media>(media_.at(paper)) : std::nullopt,
            layout_.dpi, outputDpiEdited_, photoList_->currentIndex()};
}

void Window::recordEdit()
{
    if (historyMuted_ || !previousEdit_) return;
    auto next = editorState();
    if (*previousEdit_ == next) return;
    while (edits_.size() > editIndex_) edits_.removeLast();
    edits_.append({*previousEdit_, next});
    // images share storage until an edit changes their pixels
    if (edits_.size() > 32) edits_.removeFirst();
    editIndex_ = edits_.size();
    previousEdit_ = std::move(next);
    updateHistoryActions();
}

void Window::updateHistoryActions()
{
    if (!undo_) return;
    undo_->setEnabled(!busy_ && editIndex_ > 0);
    redo_->setEnabled(!busy_ && editIndex_ < edits_.size());
}

void Window::stepHistory(bool redo)
{
    if (busy_ || (redo ? editIndex_ == edits_.size() : editIndex_ == 0)) return;
    QScopedValueRollback mute(historyMuted_, true);
    const auto &edit = edits_.at(redo ? editIndex_++ : --editIndex_);
    const auto &state = redo ? edit.after : edit.before;
    const auto &from = redo ? edit.before : edit.after;
    preview_->cancelReference();
    collageMode_->setChecked(state.collage);
    const bool wasGray = grayscale_->isChecked();
    for (qsizetype i = 0; i < historyFields_.size(); ++i) {
        const auto &[control, property] = historyFields_.at(i);
        if (control->property(property) == state.fields.at(i)) continue;
        const QSignalBlocker block(control);
        control->setProperty(property, state.fields.at(i));
    }
    if (state.paper != from.paper) {
        const QSignalBlocker block(paper_);
        const int index = state.paper ? media_.indexOf(*state.paper) : -1;
        paper_->setCurrentIndex(index < 0 ? media_.size() : index);
        if (state.paper && index < 0) {
            const QSignalBlocker widthBlock(paperWidth_), heightBlock(paperHeight_);
            paperWidth_->setValue(state.paper->sizeMm.width());
            paperHeight_->setValue(state.paper->sizeMm.height());
        }
    }
    if (state.dpi != from.dpi || state.dpiEdited != from.dpiEdited) {
        loadOutputDpi(state.dpi);
        outputDpiEdited_ = state.dpiEdited;
    }
    const bool photosChanged = image_.cacheKey() != state.photo.cacheKey() || imagePath_ != state.path
        || additionalPaths_ != state.paths || !collageThumbnails_.isSharedWith(state.thumbnails);
    if (photosChanged) {
        image_ = state.photo;
        imagePath_ = state.path;
        thumbnail_ = state.thumbnail;
        grayscaleThumbnail_ = {};
        layout_.collage.additionalPhotos = state.photos;
        additionalPaths_ = state.paths;
        collageThumbnails_ = state.thumbnails;
        grayCollageThumbnails_.clear();
        preview_->setReferenceSource(image_);
        updatePhotoList();
        setWindowTitle(image_.isNull() ? QStringLiteral("Pasiu") : QStringLiteral("%1 — Pasiu")
            .arg(imagePath_.isEmpty() ? text("Scan") : QFileInfo(imagePath_).fileName()));
    }
    layout_.cropPosition = state.cropPosition;
    layout_.cropZoom = state.cropZoom;
    cropAspect_ = state.cropAspect;
    preciseImageSize_ = state.preciseSize;
    reference_ = state.reference;
    fittedToPage_ = state.fitted;
    preview_->setReference(reference_, showReference_->isChecked());
    const QSignalBlocker selection(photoList_);
    photoList_->setCurrentIndex(state.selectedPhoto);
    if (wasGray != grayscale_->isChecked()) settings_.setValue(QStringLiteral("grayscaleOutput"), grayscale_->isChecked());
    updateLayout();
    previousEdit_ = editorState();
}

} // namespace pasiu
