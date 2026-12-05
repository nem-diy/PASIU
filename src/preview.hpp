#pragma once

#include "layout.hpp"
#include "reference.hpp"

#include <QTransform>
#include <QWidget>

class QIcon;
class QAction;
class QLabel;
class QPushButton;
class QToolButton;

namespace pasiu {

class Preview final : public QWidget
{
    Q_OBJECT
public:
    explicit Preview(QWidget *parent = nullptr);
    void setActionIcons(const QIcon &openIcon, const QIcon &scanIcon);
    void setReferenceEditAction(QAction *action);
    void setSheet(const Layout &layout, const QImage &image, bool lockPosition, bool showDimensions,
                  int page = 0, int selectedPhoto = -1);
    void setReferenceSource(const QImage &image);
    void setReference(std::optional<ScaleReference> reference, bool visible = true);
    void beginReference(ReferenceShape shape);
    void cancelReference();
    void retranslate();

signals:
    void placementFinished();
    void imageMoved(QPointF origin);
    void imageResized(QSizeF size);
    void openRequested();
    void scanRequested();
    void imagesDropped(const QStringList &paths);
    void collagePhotoClicked(int index);
    void referenceDrawn(ScaleReference reference);
    void referenceCancelled();

protected:
    void resizeEvent(QResizeEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    enum class Drag { None, Move, Resize };
    QTransform viewTransform() const;
    bool onResizeHandle(QPointF cursor, const QTransform &transform) const;
    QRectF referenceImageRect() const;
    QRectF collageSheetRect() const;
    int collagePhotoAt(QPointF position) const;
    void moveReferenceView(QPointF offset);
    void updateDraft(QPointF cursor);
    void positionReferenceOverlay();

    Layout layout_;
    QImage image_;
    QImage referenceSource_;
    QTransform dragTransform_;
    QRectF startingRect_;
    QPointF startingPosition_;
    Drag drag_ = Drag::None;
    bool lockPosition_ = false;
    bool showDimensions_ = false;
    bool showReference_ = true;
    int collagePage_ = 0;
    int selectedPhoto_ = -1;
    bool draggingPhoto_ = false;
    QSize sourcePixels_;
    std::optional<ScaleReference> reference_;
    std::optional<ReferenceShape> referenceTool_;
    std::optional<ScaleReference> draft_;
    std::optional<QPointF> panStart_;
    QPointF panOffset_;
    double referenceZoom_ = 1;
    QWidget *welcome_ = nullptr;
    QLabel *dropLabel_ = nullptr;
    QPushButton *open_ = nullptr;
    QPushButton *scan_ = nullptr;
    QWidget *referenceOverlay_ = nullptr;
    QLabel *referenceLabel_ = nullptr;
    QToolButton *referenceEditor_ = nullptr;
};

} // namespace pasiu
