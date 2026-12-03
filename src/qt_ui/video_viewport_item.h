#pragma once

#include <QImage>
#include <QPointF>
#include <QQuickPaintedItem>

class QHoverEvent;
class QMouseEvent;

/// QML element that paints the frame produced by VideoViewModel.
///
/// VideoViewportItem instead of Image + QQuickImageProvider: the view model owns
/// the QImage directly, and this item keeps the video's original aspect ratio
/// while letterboxing it on a pure black background. It also screenshots
/// cleanly with PrintWindow, which is how the M2a verification is captured.
///
/// Pan (middle mouse drag, like the wxVideoDisplay) is applied to contentRect_,
/// so the frame, the overscan mask and every visual tool keep sharing one
/// script-coordinate mapping with no offset.
///
/// Not `final`: qmlRegisterType derives an internal QQmlElement<T> from it.
class VideoViewportItem : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QImage frame READ frame WRITE setFrame NOTIFY frameChanged)
    Q_PROPERTY(QRectF contentRect READ contentRect NOTIFY contentRectChanged)
    Q_PROPERTY(int zoomPercent READ zoomPercent WRITE setZoomPercent NOTIFY zoomPercentChanged)
    /// Display aspect ratio to draw with (0 = use the frame's own ratio). The
    /// Override AR menu drives this without touching the decoded pixels or the
    /// script's PlayRes, and the visual overlay keeps using contentRect.
    Q_PROPERTY(qreal aspectRatio READ aspectRatio WRITE setAspectRatio NOTIFY aspectRatioChanged)
    /// Pan offset in viewport pixels, added to the centred contentRect.
    Q_PROPERTY(qreal panX READ panX WRITE setPanX NOTIFY panChanged)
    Q_PROPERTY(qreal panY READ panY WRITE setPanY NOTIFY panChanged)
    /// Last position of the mouse over this item (viewport pixels). Used by
    /// Copy coordinates and the hover read-out.
    Q_PROPERTY(QPointF hoverPosition READ hoverPosition NOTIFY hoverPositionChanged)
    Q_PROPERTY(bool hasHoverPosition READ hasHoverPosition NOTIFY hoverPositionChanged)

public:
    explicit VideoViewportItem(QQuickItem *parent = nullptr);

    QImage frame() const;
    void setFrame(const QImage &frame);
    QRectF contentRect() const;
    int zoomPercent() const { return zoom_percent_; }
    void setZoomPercent(int percent);
    qreal aspectRatio() const { return aspect_ratio_; }
    void setAspectRatio(qreal ratio);
    qreal panX() const { return pan_x_; }
    void setPanX(qreal x);
    qreal panY() const { return pan_y_; }
    void setPanY(qreal y);
    void setPan(qreal x, qreal y);
    QPointF hoverPosition() const { return hover_position_; }
    bool hasHoverPosition() const { return has_hover_position_; }

    /// Reset the pan offset (video/pan_reset).
    Q_INVOKABLE void resetPan();
    Q_INVOKABLE void finishInteraction();

    /// Map a viewport point to script coordinates with the same contentRect
    /// used by the visual tools. `playRes` comes from the current document.
    Q_INVOKABLE QPointF pointToScript(qreal x, qreal y, int playResX, int playResY) const;
    /// Map the last hover position to script coordinates.
    Q_INVOKABLE QPointF hoverScriptPoint(int playResX, int playResY) const;

    void paint(QPainter *painter) override;

signals:
    void frameChanged();
    void contentRectChanged();
    void zoomPercentChanged();
    void aspectRatioChanged();
    void panChanged();
    void hoverPositionChanged();
    /// Middle-button drag: the view model accumulates the delta into its pan.
    void panDragged(qreal dx, qreal dy);
    /// Right button pressed over the video: QML opens the video context menu at
    /// the viewport position (x, y).
    void contextMenuRequested(qreal x, qreal y);

protected:
    void geometryChange(const QRectF &new_geometry, const QRectF &old_geometry) override;
    void hoverEnterEvent(QHoverEvent *event) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseUngrabEvent() override;

private:
    void updateContentRect();
    void setHoverPosition(const QPointF &point);
    void clearHoverPosition();

    QImage frame_;
    QRectF content_rect_;
    int zoom_percent_ = 0;
    qreal aspect_ratio_ = 0.0;
    qreal pan_x_ = 0.0;
    qreal pan_y_ = 0.0;
    QPointF hover_position_;
    bool has_hover_position_ = false;
    bool panning_ = false;
    QPointF pan_last_;
};
