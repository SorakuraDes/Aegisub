#pragma once

#include <QImage>
#include <QQuickPaintedItem>

/// QML element that paints the frame produced by VideoViewModel.
///
/// VideoViewportItem instead of Image + QQuickImageProvider: the view model owns
/// the QImage directly, and this item keeps the video's original aspect ratio
/// while letterboxing it on a pure black background. It also screenshots
/// cleanly with PrintWindow, which is how the M2a verification is captured.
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

public:
    explicit VideoViewportItem(QQuickItem *parent = nullptr);

    QImage frame() const;
    void setFrame(const QImage &frame);
    QRectF contentRect() const;
    int zoomPercent() const { return zoom_percent_; }
    void setZoomPercent(int percent);
    qreal aspectRatio() const { return aspect_ratio_; }
    void setAspectRatio(qreal ratio);

    void paint(QPainter *painter) override;

signals:
    void frameChanged();
    void contentRectChanged();
    void zoomPercentChanged();
    void aspectRatioChanged();

protected:
    void geometryChange(const QRectF &new_geometry, const QRectF &old_geometry) override;

private:
    void updateContentRect();

    QImage frame_;
    QRectF content_rect_;
    int zoom_percent_ = 0;
    qreal aspect_ratio_ = 0.0;
};
