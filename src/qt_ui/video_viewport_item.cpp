#include "video_viewport_item.h"

#include <QHoverEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QQuickWindow>
#include <QtMath>

VideoViewportItem::VideoViewportItem(QQuickItem *parent)
: QQuickPaintedItem(parent)
{
    setOpaquePainting(true);
    setAntialiasing(false);
    setAcceptHoverEvents(true);
    // Middle button pans and right button opens the video context menu, which
    // the wxWidgets VideoDisplay also handles on the same widget.
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton | Qt::MiddleButton);
}

QImage VideoViewportItem::frame() const { return frame_; }

void VideoViewportItem::setFrame(const QImage &frame) {
    if (frame_ == frame)
        return;

    frame_ = frame;
    updateContentRect();
    update();
    emit frameChanged();
}

QRectF VideoViewportItem::contentRect() const { return content_rect_; }

void VideoViewportItem::setZoomPercent(int percent) {
    if (percent < 0 || zoom_percent_ == percent)
        return;
    zoom_percent_ = percent;
    updateContentRect();
    update();
    emit zoomPercentChanged();
}

void VideoViewportItem::setAspectRatio(qreal ratio) {
    if (!(ratio >= 0.0) || ratio == aspect_ratio_)
        return;
    aspect_ratio_ = ratio;
    updateContentRect();
    update();
    emit aspectRatioChanged();
}

void VideoViewportItem::setPanX(qreal x) {
    if (qFuzzyCompare(pan_x_, x))
        return;
    pan_x_ = x;
    updateContentRect();
    update();
    emit panChanged();
}

void VideoViewportItem::setPanY(qreal y) {
    if (qFuzzyCompare(pan_y_, y))
        return;
    pan_y_ = y;
    updateContentRect();
    update();
    emit panChanged();
}

void VideoViewportItem::setPan(qreal x, qreal y) {
    if (qFuzzyCompare(pan_x_, x) && qFuzzyCompare(pan_y_, y))
        return;
    pan_x_ = x;
    pan_y_ = y;
    updateContentRect();
    update();
    emit panChanged();
}

void VideoViewportItem::resetPan() { setPan(0, 0); }

void VideoViewportItem::finishInteraction() {
    if (window() && window()->mouseGrabberItem() == this)
        ungrabMouse();
    panning_ = false;
    clearHoverPosition();
}

void VideoViewportItem::geometryChange(const QRectF &new_geometry, const QRectF &old_geometry) {
    QQuickPaintedItem::geometryChange(new_geometry, old_geometry);
    if (new_geometry.size() != old_geometry.size()) {
        updateContentRect();
        update();
    }
}

void VideoViewportItem::updateContentRect() {
    QRectF destination;
    if (!frame_.isNull() && width() > 0 && height() > 0) {
        const QSizeF native(frame_.size());
        const qreal frame_ar = native.height() > 0 ? native.width() / native.height() : 1.0;
        const qreal ar = aspect_ratio_ > 0.0 ? aspect_ratio_ : frame_ar;
        QSizeF target;
        if (zoom_percent_ == 0) {
            // Fit: keep the requested display AR inside the viewport.
            const qreal fitted_height = qMin(qreal(height()), qreal(width()) / ar);
            target = QSizeF(fitted_height * ar, fitted_height);
        } else {
            // Zoomed: native pixel height scaled by the percentage, width from
            // the display AR (matches the wx PositionVideo() behaviour).
            const qreal scaled_height = native.height() * (zoom_percent_ / 100.0);
            target = QSizeF(scaled_height * ar, scaled_height);
        }
        destination = QRectF((width() - target.width()) / 2.0,
                             (height() - target.height()) / 2.0,
                             target.width(), target.height());
        // Pan is a pure translation of the full content rectangle (the wx
        // renderer shifts its viewport origin the same way). Keeping it here
        // means the frame, overscan mask and visual tools never disagree.
        destination.translate(pan_x_, pan_y_);
    }
    if (content_rect_ == destination)
        return;
    content_rect_ = destination;
    emit contentRectChanged();
}

QPointF VideoViewportItem::pointToScript(qreal x, qreal y, int playResX, int playResY) const {
    if (content_rect_.isEmpty() || playResX <= 0 || playResY <= 0)
        return {};
    const QPointF point(x, y);
    return QPointF((point.x() - content_rect_.left()) * playResX / content_rect_.width(),
                   (point.y() - content_rect_.top()) * playResY / content_rect_.height());
}

QPointF VideoViewportItem::hoverScriptPoint(int playResX, int playResY) const {
    if (!has_hover_position_)
        return {};
    return pointToScript(hover_position_.x(), hover_position_.y(), playResX, playResY);
}

void VideoViewportItem::setHoverPosition(const QPointF &point) {
    if (has_hover_position_ && hover_position_ == point)
        return;
    hover_position_ = point;
    has_hover_position_ = true;
    emit hoverPositionChanged();
}

void VideoViewportItem::clearHoverPosition() {
    if (!has_hover_position_)
        return;
    has_hover_position_ = false;
    emit hoverPositionChanged();
}

void VideoViewportItem::hoverEnterEvent(QHoverEvent *event) {
    setHoverPosition(event->position());
    event->ignore();
}

void VideoViewportItem::hoverMoveEvent(QHoverEvent *event) {
    setHoverPosition(event->position());
    event->ignore();
}

void VideoViewportItem::hoverLeaveEvent(QHoverEvent *event) {
    if (!panning_)
        clearHoverPosition();
    event->ignore();
}

void VideoViewportItem::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::MiddleButton) {
        panning_ = true;
        pan_last_ = event->position();
        event->accept();
        return;
    }
    if (event->button() == Qt::RightButton) {
        // Remember where the menu was requested; the context menu copies this
        // point when "Copy coordinates" is used.
        setHoverPosition(event->position());
        event->accept();
        return;
    }
    QQuickPaintedItem::mousePressEvent(event);
}

void VideoViewportItem::mouseMoveEvent(QMouseEvent *event) {
    setHoverPosition(event->position());
    if (panning_) {
        const QPointF delta = event->position() - pan_last_;
        pan_last_ = event->position();
        if (!delta.isNull())
            emit panDragged(delta.x(), delta.y());
        event->accept();
        return;
    }
    QQuickPaintedItem::mouseMoveEvent(event);
}

void VideoViewportItem::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() == Qt::MiddleButton) {
        panning_ = false;
        event->accept();
        return;
    }
    if (event->button() == Qt::RightButton) {
        setHoverPosition(event->position());
        emit contextMenuRequested(event->position().x(), event->position().y());
        event->accept();
        return;
    }
    QQuickPaintedItem::mouseReleaseEvent(event);
}

void VideoViewportItem::mouseUngrabEvent() {
    panning_ = false;
    QQuickPaintedItem::mouseUngrabEvent();
}

void VideoViewportItem::paint(QPainter *painter) {
    painter->fillRect(QRectF(0, 0, width(), height()), Qt::black);
    if (!content_rect_.isEmpty()) {
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter->drawImage(content_rect_, frame_);
    }
}
