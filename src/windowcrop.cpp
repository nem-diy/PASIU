#include "window.hpp"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSlider>
#include <QVBoxLayout>
#include <algorithm>

namespace pasiu {
namespace {

class CropView final : public QWidget
{
public:
    CropView(const QImage &preview, QSize sourceSize, const Layout &layout)
        : image_(preview), pixels_(sourceSize), draft(layout)
    {
        setMinimumSize(240, 160);
        setObjectName(QStringLiteral("cropView"));
        setMouseTracking(true);
    }

private:
    QRectF imageRect() const
    {
        QRectF bounds(QPointF(), QSizeF(pixels_).scaled(size(), Qt::KeepAspectRatio));
        bounds.moveCenter(QRectF(rect()).center());
        return bounds;
    }

    QRectF frameRect() const
    {
        const QRectF bounds = imageRect();
        const QRectF sample = draft.photoSample(pixels_);
        const double scale = bounds.width() / pixels_.width();
        return {bounds.topLeft() + sample.topLeft() * scale, sample.size() * scale};
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.fillRect(rect(), palette().window());
        painter.drawImage(imageRect(), image_);
        QPainterPath shade;
        shade.addRect(imageRect());
        shade.addRect(frameRect());
        painter.fillPath(shade, QColor(0, 0, 0, 150));
        painter.setPen(QPen(Qt::black, 3));
        painter.drawRect(frameRect());
        painter.setPen(QPen(Qt::white, 1));
        painter.drawRect(frameRect());
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && frameRect().adjusted(-3, -3, 3, 3).contains(event->position())) {
            dragOffset_ = event->position() - frameRect().topLeft();
            setCursor(Qt::ClosedHandCursor);
        }
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (!dragOffset_) {
            setCursor(frameRect().contains(event->position()) ? Qt::OpenHandCursor : Qt::ArrowCursor);
            return;
        }
        const QRectF bounds = imageRect();
        const QSizeF travel = bounds.size() - frameRect().size();
        const QPointF offset = event->position() - *dragOffset_ - bounds.topLeft();
        const auto fraction = [](double value, double range) {
            return range > 0.001 ? std::clamp(value / range, 0.0, 1.0) : 0.5;
        };
        draft.cropPosition = {fraction(offset.x(), travel.width()), fraction(offset.y(), travel.height())};
        update();
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && dragOffset_) {
            mouseMoveEvent(event);
            dragOffset_.reset();
            setCursor(frameRect().contains(event->position()) ? Qt::OpenHandCursor : Qt::ArrowCursor);
        }
    }

    QImage image_;
    QSize pixels_;
    std::optional<QPointF> dragOffset_;

public:
    Layout draft;
};
}

QSizeF Window::linkedPhotoSize() const
{
    return cropAspect_.value_or(QSizeF(image_.size()));
}

void Window::editCrop()
{
    QDialog dialog(this);
    dialog.setWindowTitle(text("Crop photo"));
    auto *column = new QVBoxLayout(&dialog);
    auto *form = new QFormLayout;
    column->addLayout(form);
    auto *ratio = new QComboBox;
    ratio->setObjectName(QStringLiteral("cropRatio"));
    ratio->addItem(text("Selected photo dimensions"), layout_.imageMm.size());
    ratio->addItem(text("Paper proportions"), layout_.paperMm);
    ratio->addItem(text("Original photo"), QSizeF(image_.size()));
    for (QSize preset : {QSize(1, 1), QSize(3, 2), QSize(2, 3), QSize(4, 3), QSize(3, 4), QSize(16, 9), QSize(9, 16)}) {
        ratio->addItem(QStringLiteral("%1:%2").arg(preset.width()).arg(preset.height()), QSizeF(preset));
    }
    ratio->addItem(text("Custom ratio…"));
    form->addRow(text("Aspect ratio"), ratio);
    auto *custom = new QWidget;
    auto *customRow = new QHBoxLayout(custom);
    customRow->setContentsMargins(0, 0, 0, 0);
    auto *numerator = new QSpinBox;
    auto *denominator = new QSpinBox;
    for (auto *field : {numerator, denominator}) {
        field->setRange(1, 10000);
        field->setValue(1);
    }
    numerator->setAccessibleName(text("Width"));
    denominator->setAccessibleName(text("Height"));
    customRow->addWidget(numerator);
    customRow->addWidget(new QLabel(QStringLiteral(":")));
    customRow->addWidget(denominator);
    form->addRow(custom);
    custom->hide();
    auto *zoom = new QSlider(Qt::Horizontal);
    zoom->setObjectName(QStringLiteral("cropZoom"));
    zoom->setRange(100, 800);
    zoom->setValue(qRound(layout_.cropZoom * 100));
    form->addRow(text("Zoom"), zoom);
    auto *hint = new QLabel(text("Drag the frame to choose the part to keep. Zoom in for a smaller frame."));
    hint->setWordWrap(true);
    column->addWidget(hint);
    auto *view = new CropView(thumbnail_, image_.size(), layout_);
    column->addWidget(view, 1);
    const auto adjustRatio = [&] {
        const bool customRatio = !ratio->currentData().isValid();
        custom->setVisible(customRatio);
        const QSizeF aspect = customRatio ? QSizeF(numerator->value(), denominator->value())
                                         : ratio->currentData().toSizeF();
        QSizeF size = aspect.scaled(layout_.imageMm.size(), Qt::KeepAspectRatio);
        if (std::min(size.width(), size.height()) < MinImageMm) {
            size *= MinImageMm / std::min(size.width(), size.height());
        }
        view->draft.imageMm.setSize(size);
        view->update();
    };
    connect(ratio, &QComboBox::currentIndexChanged, &dialog, adjustRatio);
    connect(numerator, &QSpinBox::valueChanged, &dialog, adjustRatio);
    connect(denominator, &QSpinBox::valueChanged, &dialog, adjustRatio);
    connect(zoom, &QSlider::valueChanged, view, [view](int value) {
        view->draft.cropZoom = value / 100.0;
        view->update();
    });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto *reset = buttons->addButton(text("Restore full photo"), QDialogButtonBox::ResetRole);
    connect(reset, &QPushButton::clicked, &dialog, [=] {
        ratio->setCurrentIndex(2);
        zoom->setValue(100);
        view->draft.cropPosition = {0.5, 0.5};
        view->update();
    });
    styleDialogButtons(*buttons, theme_);
    column->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.resize(640, 490);
    if (dialog.exec() == QDialog::Accepted) {
        layout_.cropPosition = view->draft.cropPosition;
        layout_.cropZoom = view->draft.cropZoom;
        cropAspect_ = view->draft.imageMm.size();
        changeSize(*cropAspect_, false);
        recordEdit();
    }
}
}
