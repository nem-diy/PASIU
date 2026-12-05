#include "preview.hpp"
#include "language.hpp"

#include <QDragEnterEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMimeData>
#include <QMouseEvent>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace pasiu {
namespace {

constexpr double MinTileSpacing = 4.0;

QSize visibleGrid(const Layout &layout)
{
    const QSize grid = layout.grid();
    return qint64(grid.width()) * grid.height() > MaxSheets ? QSize(1, 1) : grid;
}

void drawTileOutlines(QPainter &painter, const QRectF &bounds, QSizeF tile, QSize grid, QPointF step)
{
    // adjacent sheets touch or overlap so each edge runs across the grid
    painter.drawRect(bounds);
    if (step.x() >= MinTileSpacing) {
        const double overlap = tile.width() - step.x();
        for (int column = 1; column < grid.width(); ++column) {
            const double x = bounds.left() + column * step.x();
            painter.drawLine(QPointF(x, bounds.top()), QPointF(x, bounds.bottom()));
            if (overlap >= 1.0) {
                painter.drawLine(QPointF(x + overlap, bounds.top()), QPointF(x + overlap, bounds.bottom()));
            }
        }
    }
    if (step.y() >= MinTileSpacing) {
        const double overlap = tile.height() - step.y();
        for (int row = 1; row < grid.height(); ++row) {
            const double y = bounds.top() + row * step.y();
            painter.drawLine(QPointF(bounds.left(), y), QPointF(bounds.right(), y));
            if (overlap >= 1.0) {
                painter.drawLine(QPointF(bounds.left(), y + overlap), QPointF(bounds.right(), y + overlap));
            }
        }
    }
}

void fillTileOverlaps(QPainter &painter, const QRectF &bounds, QSizeF tile, QSize grid, QPointF step,
                      const QColor &color)
{
    const double width = tile.width() - step.x();
    const double height = tile.height() - step.y();
    if (grid.width() > 1 && width > 0) {
        if (width >= step.x()) {
            painter.fillRect(bounds.adjusted(step.x(), 0, -step.x(), 0), color);
        } else if (step.x() >= MinTileSpacing) {
            for (int column = 1; column < grid.width(); ++column) {
                const double x = bounds.left() + column * step.x();
                painter.fillRect(QRectF(x, bounds.top(), width, bounds.height()), color);
            }
        }
    }
    if (grid.height() > 1 && height > 0) {
        if (height >= step.y()) {
            painter.fillRect(bounds.adjusted(0, step.y(), 0, -step.y()), color);
        } else if (step.y() >= MinTileSpacing) {
            for (int row = 1; row < grid.height(); ++row) {
                const double y = bounds.top() + row * step.y();
                painter.fillRect(QRectF(bounds.left(), y, bounds.width(), height), color);
            }
        }
    }
}

QRectF handleAt(QPointF corner)
{
    return QRectF(corner - QPointF(5, 5), QSizeF(10, 10));
}

QStringList droppedImages(const QMimeData &data)
{
    QStringList files;
    for (const QUrl &url : data.urls()) {
        if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile()) {
            files.append(url.toLocalFile());
        }
    }
    return files;
}

void drawDimension(QPainter &painter, const QPalette &palette, QPointF start, QPointF end,
                   QPointF offset, double millimeters, bool vertical)
{
    const QLineF base(start, end);
    if (base.length() < 2) {
        return;
    }
    const QPointF direction = (end - start) / base.length();
    const QPointF perpendicular(-direction.y(), direction.x());
    const QPointF overhang = offset / QLineF(QPointF(), offset).length() * 4;
    const QPointF first = start + offset;
    const QPointF second = end + offset;
    const auto wing = perpendicular * 3;
    const auto inset = direction * std::min(8.0, base.length() / 3);

    painter.setPen(QPen(palette.color(QPalette::Highlight), 1.15));
    painter.drawLine(start, first + overhang);
    painter.drawLine(end, second + overhang);
    painter.drawLine(first, second);
    painter.drawLine(first, first + inset + wing);
    painter.drawLine(first, first + inset - wing);
    painter.drawLine(second, second - inset + wing);
    painter.drawLine(second, second - inset - wing);

    const QString label = QStringLiteral("%1 mm").arg(QLocale().toString(millimeters, 'f', 2));
    const QFontMetricsF metrics(painter.font());
    const QSizeF labelSize(metrics.horizontalAdvance(label) + 8, metrics.height() + 3);
    const QRectF box(QPointF(-labelSize.width() / 2, -labelSize.height() / 2), labelSize);
    painter.save();
    painter.translate((first + second) / 2);
    if (vertical) {
        painter.rotate(-90);
    }
    painter.fillRect(box, palette.brush(QPalette::Base));
    painter.setPen(palette.color(QPalette::Text));
    painter.drawText(box, Qt::AlignCenter, label);
    painter.restore();
}

QPointF inImage(QPointF normalized, const QRectF &image)
{
    return image.topLeft() + QPointF(normalized.x() * image.width(), normalized.y() * image.height());
}

QPointF normalizedPoint(QPointF point, const QRectF &image)
{
    return {std::clamp((point.x() - image.left()) / image.width(), 0.0, 1.0),
            std::clamp((point.y() - image.top()) / image.height(), 0.0, 1.0)};
}

void drawReference(QPainter &painter, const QPalette &palette, const QRectF &image, const ScaleReference &reference)
{
    const QPointF start = inImage(reference.start, image);
    const QPointF end = inImage(reference.end, image);
    const QRectF selection = QRectF(start, end).normalized();
    const QColor highlight = palette.color(QPalette::Highlight);
    painter.setBrush(Qt::NoBrush);
    for (const QPen &pen : {QPen(Qt::black, 4), QPen(highlight.lighter(130), 2)}) {
        painter.setPen(pen);
        if (reference.shape == ReferenceShape::Square) {
            painter.drawRect(selection);
        } else {
            painter.drawLine(start, end);
        }
    }
    painter.setPen(QPen(Qt::black, 1));
    painter.setBrush(highlight.lighter(130));
    painter.drawEllipse(start, 3, 3);
    painter.drawEllipse(end, 3, 3);
}

} // namespace

Preview::Preview(QWidget *parent) : QWidget(parent)
{
    setMinimumSize(260, 250);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMouseTracking(true);
    setAcceptDrops(true);
    setFocusPolicy(Qt::ClickFocus);

    auto *layout = new QVBoxLayout(this);
    welcome_ = new QWidget(this);
    auto *actions = new QVBoxLayout(welcome_);
    actions->setSpacing(10);
    dropLabel_ = new QLabel;
    dropLabel_->setAlignment(Qt::AlignCenter);
    open_ = new QPushButton;
    scan_ = new QPushButton;
    actions->addWidget(dropLabel_);
    actions->addWidget(open_);
    actions->addWidget(scan_);
    layout->addWidget(welcome_, 0, Qt::AlignCenter);
    connect(open_, &QPushButton::clicked, this, &Preview::openRequested);
    connect(scan_, &QPushButton::clicked, this, &Preview::scanRequested);
    referenceOverlay_ = new QWidget(this);
    auto *referenceRow = new QHBoxLayout(referenceOverlay_);
    referenceRow->setContentsMargins(0, 0, 0, 0);
    referenceRow->setSpacing(3);
    referenceOverlay_->setLayoutDirection(Qt::LeftToRight);
    referenceLabel_ = new QLabel;
    referenceLabel_->setObjectName(QStringLiteral("previewReferenceValue"));
    referenceLabel_->setTextFormat(Qt::PlainText);
    referenceLabel_->setAlignment(Qt::AlignCenter);
    referenceLabel_->setContentsMargins(6, 3, 6, 3);
    referenceLabel_->setBackgroundRole(QPalette::Base);
    referenceLabel_->setForegroundRole(QPalette::Text);
    referenceLabel_->setAutoFillBackground(true);
    referenceLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    referenceLabel_->setCursor(Qt::IBeamCursor);
    referenceRow->addWidget(referenceLabel_, 0, Qt::AlignVCenter);
    referenceEditor_ = new QToolButton;
    referenceEditor_->setObjectName(QStringLiteral("previewEditReference"));
    referenceEditor_->setIconSize({16, 16});
    referenceRow->addWidget(referenceEditor_, 0, Qt::AlignVCenter);
    referenceOverlay_->hide();
    retranslate();
}

void Preview::setReferenceEditAction(QAction *action)
{
    referenceEditor_->setDefaultAction(action);
}

void Preview::positionReferenceOverlay()
{
    if (!reference_ || !showReference_ || referenceTool_ || layout_.collage.enabled || image_.isNull()) {
        referenceOverlay_->hide();
        return;
    }
    const auto transform = drag_ == Drag::None ? viewTransform() : dragTransform_;
    const QRectF image = transform.mapRect(layout_.imageMm);
    const QRectF selection(inImage(reference_->start, image), inImage(reference_->end, image));
    referenceLabel_->setText(QStringLiteral("%1 mm").arg(QLocale().toString(reference_->millimeters, 'f', 3)));
    const QSize size = referenceOverlay_->sizeHint();
    const int left = qRound(selection.center().x() - referenceLabel_->sizeHint().width() / 2.0);
    const int top = qRound(selection.normalized().top()) - size.height() - 6;
    referenceOverlay_->setGeometry(std::clamp(left, 0, std::max(0, width() - size.width())),
                                   std::clamp(top, 0, std::max(0, height() - size.height())),
                                   size.width(), size.height());
    referenceOverlay_->show();
}

void Preview::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    positionReferenceOverlay();
}

void Preview::setActionIcons(const QIcon &openIcon, const QIcon &scanIcon)
{
    open_->setIcon(openIcon);
    scan_->setIcon(scanIcon);
}

void Preview::retranslate()
{
    setAccessibleName(text("Print preview"));
    dropLabel_->setText(text("Drop a photo here"));
    open_->setText(text("Open photo"));
    scan_->setText(text("Scan a page"));
}

void Preview::setSheet(const Layout &layout, const QImage &image, bool lockPosition, bool showDimensions,
                       int page, int selectedPhoto)
{
    layout_ = layout;
    collagePage_ = page;
    selectedPhoto_ = selectedPhoto;
    image_ = image;
    sourcePixels_ = referenceSource_.isNull() ? image.size() : referenceSource_.size();
    lockPosition_ = lockPosition;
    showDimensions_ = showDimensions;
    positionReferenceOverlay();
    welcome_->setVisible(image_.isNull());
    update();
}

void Preview::setReferenceSource(const QImage &image)
{
    referenceSource_ = image;
}

void Preview::setReference(std::optional<ScaleReference> reference, bool visible)
{
    reference_ = reference;
    showReference_ = visible;
    positionReferenceOverlay();
    update();
}

void Preview::beginReference(ReferenceShape shape)
{
    if (image_.isNull()) {
        return;
    }
    drag_ = Drag::None;
    referenceTool_ = shape;
    positionReferenceOverlay();
    draft_.reset();
    panStart_.reset();
    panOffset_ = {};
    referenceZoom_ = 1;
    setCursor(Qt::CrossCursor);
    setFocus(Qt::OtherFocusReason);
    QTimer::singleShot(0, this, [this] {
        if (referenceTool_) {
            setFocus(Qt::OtherFocusReason);
        }
    });
    update();
}

void Preview::cancelReference()
{
    if (!referenceTool_) {
        return;
    }
    referenceTool_.reset();
    draft_.reset();
    positionReferenceOverlay();
    panStart_.reset();
    unsetCursor();
    update();
    emit referenceCancelled();
}

QRectF Preview::referenceImageRect() const
{
    const QSizeF size = QSizeF(sourcePixels_).scaled(QSizeF(width() - 28, height() - 28), Qt::KeepAspectRatio)
        * referenceZoom_;
    return {QPointF(width() / 2.0, height() / 2.0) + panOffset_ - QPointF(size.width(), size.height()) / 2, size};
}

void Preview::moveReferenceView(QPointF offset)
{
    const QSizeF size = referenceImageRect().size();
    panOffset_.setX(std::clamp(offset.x(), -size.width() / 2, size.width() / 2));
    panOffset_.setY(std::clamp(offset.y(), -size.height() / 2, size.height() / 2));
    update();
}

void Preview::updateDraft(QPointF cursor)
{
    draft_ = referenceBetween(*referenceTool_, draft_->start, normalizedPoint(cursor, referenceImageRect()),
                              sourcePixels_);
    update();
}

QTransform Preview::viewTransform() const
{
    const QSize grid = visibleGrid(layout_);
    QRectF bounds = layout_.sheetAt(0, 0).united(layout_.sheetAt(grid.width() - 1, grid.height() - 1));
    if (!image_.isNull()) {
        bounds = bounds.united(layout_.imageMm);
    }
    const double padding = showDimensions_ ? 100.0 : 56.0;
    const double scale = std::min((width() - padding) / bounds.width(), (height() - padding) / bounds.height());
    QTransform transform;
    transform.translate(width() / 2.0, height() / 2.0);
    transform.scale(scale, scale);
    transform.translate(-bounds.center().x(), -bounds.center().y());
    return transform;
}

bool Preview::onResizeHandle(QPointF cursor, const QTransform &transform) const
{
    return handleAt(transform.map(layout_.imageMm.bottomRight())).adjusted(-4, -4, 4, 4).contains(cursor);
}

QRectF Preview::collageSheetRect() const
{
    const QSizeF size = layout_.paperMm.scaled(QSizeF(width() - 48, height() - 48), Qt::KeepAspectRatio);
    QRectF sheet(QPointF(), size);
    sheet.moveCenter(QRectF(rect()).center());
    return sheet;
}

int Preview::collagePhotoAt(QPointF position) const
{
    const QRectF sheet = collageSheetRect();
    if (sheet.isEmpty() || !sheet.contains(position)) {
        return -1;
    }
    const QPointF offset = position - sheet.topLeft();
    const QPointF point(offset.x() * layout_.paperMm.width() / sheet.width(),
                        offset.y() * layout_.paperMm.height() / sheet.height());
    const auto tiles = layout_.collage.geometry(layout_.paperMm, layout_.marginsMm);
    return int(layout_.collage.photoAt(tiles, collagePage_, tiles.slotAt(point)));
}

void Preview::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), palette().brush(QPalette::Base));
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    if (draggingPhoto_) {
        painter.setPen(QPen(palette().color(QPalette::Highlight), 2, Qt::DashLine));
        painter.drawRoundedRect(QRectF(rect()).adjusted(8, 8, -8, -8), 8, 8);
    }
    if (image_.isNull()) {
        return;
    }
    if (layout_.collage.enabled) {
        const QRectF sheet = collageSheetRect();
        painter.fillRect(sheet, Qt::white);
        painter.translate(sheet.topLeft());
        painter.scale(sheet.width() / layout_.paperMm.width(), sheet.height() / layout_.paperMm.height());
        const auto tiles = layout_.collage.geometry(layout_.paperMm, layout_.marginsMm);
        layout_.collage.paint(painter, tiles, image_, collagePage_, {QPointF(), layout_.paperMm});
        if (!layout_.collage.additionalPhotos.isEmpty() && selectedPhoto_ >= 0 && tiles.capacity()
            && selectedPhoto_ / tiles.capacity() == collagePage_) {
            QPen pen(palette().color(QPalette::Highlight), 2, Qt::DashLine);
            pen.setCosmetic(true);
            painter.setPen(pen);
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(tiles.cell(selectedPhoto_ % tiles.capacity()));
        }
        return;
    }
    if (referenceTool_) {
        const QRectF image = referenceImageRect();
        const QRectF visible = image.intersected(rect());
        const QImage &source = referenceSource_.isNull() ? image_ : referenceSource_;
        const QRectF sourceBounds(QPointF(), QSizeF(source.size()));
        const QRectF visibleSource(inImage(normalizedPoint(visible.topLeft(), image), sourceBounds),
                                   inImage(normalizedPoint(visible.bottomRight(), image), sourceBounds));
        painter.fillRect(visible, Qt::white);
        painter.drawImage(visible, source, visibleSource);
        if (draft_) {
            drawReference(painter, palette(), image, *draft_);
        }
        return;
    }

    const QSize grid = visibleGrid(layout_);
    const QTransform transform = drag_ == Drag::None ? viewTransform() : dragTransform_;
    const int lastColumn = grid.width() - 1;
    const int lastRow = grid.height() - 1;
    const QRectF firstSheet = transform.mapRect(layout_.sheetAt(0, 0));
    const QRectF firstPrintable = layout_.printableAt(0, 0);
    const QSizeF printableSize = transform.mapRect(firstPrintable).size();
    const QRectF printArea = transform.mapRect(firstPrintable.united(layout_.printableAt(lastColumn, lastRow)));
    const QRectF sheets = firstSheet.united(transform.mapRect(layout_.sheetAt(lastColumn, lastRow)));
    const QPointF step = transform.map(layout_.printableAt(1, 1).topLeft()) - transform.map(QPointF());
    painter.fillRect(sheets, QColor(242, 243, 244));
    const QRectF image = transform.mapRect(layout_.imageMm);
    painter.save();
    painter.setOpacity(0.22);
    painter.drawImage(image, image_, layout_.photoSample(image_.size()));
    painter.restore();
    if (firstPrintable.isValid()) {
        painter.fillRect(printArea, Qt::white);
        painter.save();
        painter.setClipRect(printArea);
        painter.drawImage(image, image_, layout_.photoSample(image_.size()));
        painter.restore();

        QColor overlapColor = palette().color(QPalette::Highlight);
        overlapColor.setAlpha(45);
        fillTileOverlaps(painter, printArea, printableSize, grid, step, overlapColor);
    }

    const QColor outline(60, 65, 72, 195);
    painter.setPen(QPen(outline, 1));
    drawTileOutlines(painter, sheets, firstSheet.size(), grid, step);
    if (!layout_.marginsMm.isNull() && firstPrintable.isValid()) {
        painter.setPen(QPen(outline, 1, Qt::DashLine));
        drawTileOutlines(painter, printArea, printableSize, grid, step);
    }

    const QColor highlight = palette().color(QPalette::Highlight);
    painter.setPen(QPen(highlight, 1.5));
    painter.drawRect(image);
    if (showDimensions_) {
        drawDimension(painter, palette(), image.topLeft(), image.topRight(), QPointF(0, -25),
                      layout_.imageMm.width(), false);
        drawDimension(painter, palette(), image.topRight(), image.bottomRight(), QPointF(27, 0),
                      layout_.imageMm.height(), true);
        const QPointF origin = transform.map(QPointF());
        if (image.left() - origin.x() > 24) {
            drawDimension(painter, palette(), QPointF(origin.x(), image.top()), image.topLeft(),
                          QPointF(0, -25), layout_.imageMm.left(), false);
        }
        if (image.top() - origin.y() > 24) {
            drawDimension(painter, palette(), QPointF(image.left(), origin.y()), image.topLeft(),
                          QPointF(-26, 0), layout_.imageMm.top(), true);
        }
        painter.setPen(QPen(highlight, 1.5));
    }
    if (reference_) {
        if (showReference_) {
            drawReference(painter, palette(), image, *reference_);
        }
    } else {
        const QRectF handle = handleAt(image.bottomRight());
        painter.fillRect(handle, palette().brush(QPalette::Base));
        painter.drawRect(handle);
    }
}

void Preview::mousePressEvent(QMouseEvent *event)
{
    if (referenceTool_) {
        const QRectF image = referenceImageRect();
        if (event->button() == Qt::LeftButton && !panStart_ && image.contains(event->position())) {
            const auto point = normalizedPoint(event->position(), image);
            draft_ = ScaleReference{*referenceTool_, point, point};
            update();
        } else if (event->button() == Qt::MiddleButton && !draft_ && referenceZoom_ > 1) {
            panStart_ = event->position() - panOffset_;
            setCursor(Qt::ClosedHandCursor);
        }
        return;
    }
    if (event->button() != Qt::LeftButton || image_.isNull()) {
        return;
    }
    if (layout_.collage.enabled) {
        const int index = collagePhotoAt(event->position());
        if (index >= 0) {
            emit collagePhotoClicked(index);
        }
        return;
    }
    const auto transform = viewTransform();
    if (!reference_ && onResizeHandle(event->position(), transform)) {
        drag_ = Drag::Resize;
    } else if (!lockPosition_ && transform.mapRect(layout_.imageMm).contains(event->position())) {
        drag_ = Drag::Move;
        setCursor(Qt::ClosedHandCursor);
    } else {
        return;
    }
    dragTransform_ = transform;
    startingPosition_ = transform.inverted().map(event->position());
    startingRect_ = layout_.imageMm;
}

void Preview::mouseMoveEvent(QMouseEvent *event)
{
    if (referenceTool_) {
        if (draft_) {
            updateDraft(event->position());
        } else if (panStart_) {
            moveReferenceView(event->position() - *panStart_);
        }
        return;
    }
    if (drag_ == Drag::None) {
        if (image_.isNull()) {
            unsetCursor();
        } else if (layout_.collage.enabled) {
            setCursor(collagePhotoAt(event->position()) >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        } else if (const auto transform = viewTransform(); !reference_ && onResizeHandle(event->position(), transform)) {
            setCursor(Qt::SizeFDiagCursor);
        } else if (!lockPosition_ && transform.mapRect(layout_.imageMm).contains(event->position())) {
            setCursor(Qt::OpenHandCursor);
        } else {
            unsetCursor();
        }
        return;
    }
    const auto delta = dragTransform_.inverted().map(event->position()) - startingPosition_;
    if (drag_ == Drag::Move) {
        emit imageMoved(startingRect_.topLeft() + delta);
    } else {
        emit imageResized(startingRect_.size() + QSizeF(delta.x(), delta.y()));
    }
}

void Preview::mouseReleaseEvent(QMouseEvent *event)
{
    if (referenceTool_) {
        if (event->button() == Qt::LeftButton && draft_) {
            updateDraft(event->position());
            const ScaleReference selection = *draft_;
            if (selection.lengthIn(sourcePixels_) >= 1 && selection.lengthIn(referenceImageRect().size()) >= 2) {
                referenceTool_.reset();
                emit referenceDrawn(selection);
                positionReferenceOverlay();
                unsetCursor();
            }
            draft_.reset();
            update();
        } else if (event->button() == Qt::MiddleButton && panStart_) {
            panStart_.reset();
            setCursor(Qt::CrossCursor);
        }
        return;
    }
    if (event->button() == Qt::LeftButton && drag_ != Drag::None) {
        drag_ = Drag::None;
        emit placementFinished();
        positionReferenceOverlay();
        unsetCursor();
        update();
    }
}

void Preview::keyPressEvent(QKeyEvent *event)
{
    if (referenceTool_ && event->key() == Qt::Key_Escape) {
        cancelReference();
        return;
    }
    QWidget::keyPressEvent(event);
}

void Preview::wheelEvent(QWheelEvent *event)
{
    if (!referenceTool_ || draft_ || panStart_ || event->angleDelta().y() == 0) {
        QWidget::wheelEvent(event);
        return;
    }
    const QRectF before = referenceImageRect();
    const QPointF anchor = inImage(normalizedPoint(event->position(), before), before);
    const double previousZoom = referenceZoom_;
    referenceZoom_ = std::clamp(previousZoom * std::pow(1.25, event->angleDelta().y() / 120.0), 1.0, 64.0);
    moveReferenceView(referenceZoom_ == 1 ? QPointF()
        : panOffset_ + (anchor - before.center()) * (1 - referenceZoom_ / previousZoom));
    event->accept();
}

void Preview::dragEnterEvent(QDragEnterEvent *event)
{
    if (!droppedImages(*event->mimeData()).isEmpty()) {
        draggingPhoto_ = true;
        event->acceptProposedAction();
        update();
    }
}

void Preview::dragLeaveEvent(QDragLeaveEvent *)
{
    draggingPhoto_ = false;
    update();
}

void Preview::dropEvent(QDropEvent *event)
{
    draggingPhoto_ = false;
    update();
    const QStringList images = droppedImages(*event->mimeData());
    if (!images.isEmpty()) {
        event->acceptProposedAction();
        emit imagesDropped(images);
    }
}

} // namespace pasiu
