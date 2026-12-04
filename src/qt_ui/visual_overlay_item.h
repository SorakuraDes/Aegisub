#pragma once

// Pull in agi::signal (via the view model) before Qt defines the slots macro.
#include "viewmodels/visual_tools_vm.h"
#include "video_viewport_item.h"

#include <QColor>
#include <QPointer>

#include <array>
#include <optional>

/// Paints and manipulates the active visual tool in script coordinates.
class VisualOverlayItem : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(VideoViewportItem *viewport READ viewport WRITE setViewport NOTIFY viewportChanged)
    Q_PROPERTY(VisualToolsViewModel *viewModel READ viewModel WRITE setViewModel NOTIFY viewModelChanged)
    Q_PROPERTY(QColor accentColor READ accentColor WRITE setAccentColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor highlightColor READ highlightColor WRITE setHighlightColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor secondaryColor READ secondaryColor WRITE setSecondaryColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor secondaryHighlightColor READ secondaryHighlightColor WRITE setSecondaryHighlightColor NOTIFY colorsChanged)
    Q_PROPERTY(qreal shadedAreaAlpha READ shadedAreaAlpha WRITE setShadedAreaAlpha NOTIFY colorsChanged)
    Q_PROPERTY(qreal handleRadius READ handleRadius NOTIFY handleRadiusChanged)
    Q_PROPERTY(bool autohide READ autohide NOTIFY autohideChanged)
    Q_PROPERTY(bool toolsVisible READ toolsVisible NOTIFY toolsVisibleChanged)

public:
    Q_INVOKABLE void finishInteraction();
    explicit VisualOverlayItem(QQuickItem *parent = nullptr);
    ~VisualOverlayItem() override;

    VideoViewportItem *viewport() const;
    void setViewport(VideoViewportItem *viewport);
    VisualToolsViewModel *viewModel() const;
    void setViewModel(VisualToolsViewModel *view_model);
    QColor accentColor() const { return accent_color_; }
    void setAccentColor(const QColor &color);
    QColor highlightColor() const { return highlight_color_; }
    void setHighlightColor(const QColor &color);
    QColor secondaryColor() const { return secondary_color_; }
    void setSecondaryColor(const QColor &color);
    QColor secondaryHighlightColor() const { return secondary_highlight_color_; }
    void setSecondaryHighlightColor(const QColor &color);
    qreal handleRadius() const { return handle_radius_; }
    bool autohide() const { return autohide_; }
    bool toolsVisible() const;
    qreal shadedAreaAlpha() const { return shaded_area_alpha_; }
    void setShadedAreaAlpha(qreal alpha);
    void paint(QPainter *painter) override;

signals:
    void viewportChanged();
    void viewModelChanged();
    void colorsChanged();
    void handleRadiusChanged();
    void autohideChanged();
    void toolsVisibleChanged();

protected:
    void geometryChange(const QRectF &new_geometry, const QRectF &old_geometry) override;
    void hoverEnterEvent(QHoverEvent *event) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseUngrabEvent() override;

private:
    enum class Drag { None, Position, TranslateClip, ResizeClip, NewClip,
                      MoveStart, MoveEnd, Origin, Rotation, RotateXY, ScaleX, ScaleY, ScaleCorner,
                      VectorNode, PerspectiveCorner };

    QSize playRes() const;
    QRectF videoRect() const;
    QRectF scriptClip() const;
    void setPointerPosition(std::optional<QPointF> point);
    void refreshHover();
    void geometryInvalidated();
    void clearDrag();
    void finishDrag();
    void moveDrag(const QPointF &point, Qt::KeyboardModifiers modifiers);

    QPointer<VideoViewportItem> viewport_;
    QPointer<VisualToolsViewModel> vm_;
    std::optional<QPointF> pointer_;
    Drag drag_ = Drag::None;
    QRectF drag_video_;
    QSize drag_res_;
    QPointF drag_start_;
    QPointF position_offset_;
    bool position_moved_ = false;
    QRectF clip_start_;
    bool move_endpoint_moved_ = false;
    QPointF rotation_origin_;
    std::optional<double> rotation_last_ray_;
    double rotation_delta_ = 0;
    double rotation_start_ = 0;
    QPointF scale_start_;
    double scale_pixels_per_doubling_ = 0;
    QPointF drag_start_screen_;
    std::array<double, 2> rotate_xy_start_{};
    int vector_curve_ = -1;
    int vector_point_ = 0;
    int perspective_index_ = -1;
    QColor accent_color_{"#4fc3f7"};
    QColor highlight_color_{"#b4ecff"};
    QColor secondary_color_{"#4fc3f7"};
    QColor secondary_highlight_color_{"#b4ecff"};
    qreal handle_radius_ = 3.5;
    agi::signal::Connection handle_size_connection_;
    bool autohide_ = false;
    bool last_tools_visible_ = true;
    agi::signal::Connection autohide_connection_;
    void updateToolsVisibility();
    qreal shaded_area_alpha_ = 115.0 / 255;
    int resize_x_ = 0;
    int resize_y_ = 0;
};
