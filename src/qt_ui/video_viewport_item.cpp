#include "video_viewport_item.h"

#include <QPainter>
#include <QtMath>

VideoViewportItem::VideoViewportItem(QQuickItem *parent)
: QQuickPaintedItem(parent)
{
    setOpaquePainting(true);
    setAntialiasing(false);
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
    }
    if (content_rect_ == destination)
        return;
    content_rect_ = destination;
    emit contentRectChanged();
}

void VideoViewportItem::paint(QPainter *painter) {
    painter->fillRect(QRectF(0, 0, width(), height()), Qt::black);
    if (!content_rect_.isEmpty()) {
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter->drawImage(content_rect_, frame_);
    }
}
