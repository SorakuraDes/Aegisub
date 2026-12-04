#include "viewmodels/visual_tools_vm.h"
#include "../options.h"
#include "visual_overlay_item.h"
#include "video_viewport_item.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QVariantMap>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace {
constexpr double hit_radius = 7;
constexpr double tool_hit_radius = 8;
constexpr double rotation_radius = 56;
constexpr double rotation_dead_zone = 5;
constexpr double radians_per_degree = 3.14159265358979323846 / 180;
constexpr double scale_inset = 10;
constexpr double scale_max_extent = 104;
constexpr double scale_max_value = 10000;
constexpr double coord_min = std::numeric_limits<int>::min();
constexpr double coord_max = std::numeric_limits<int>::max();

struct ClipHandle {
    int x;
    int y;

    QPointF center(const QRectF &rect) const {
        return {x < 0 ? rect.left() : x > 0 ? rect.right() : rect.center().x(),
                y < 0 ? rect.top() : y > 0 ? rect.bottom() : rect.center().y()};
    }
};

constexpr std::array<ClipHandle, 8> handles {{
    {-1, -1}, {0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}
}};

bool finite(const QPointF &point) {
    return std::isfinite(point.x()) && std::isfinite(point.y());
}

QPointF toScript(const QPointF &point, const QRectF &video, const QSize &res) {
    return {(point.x() - video.left()) / video.width() * res.width(),
            (point.y() - video.top()) / video.height() * res.height()};
}

QPointF fromScript(const QPointF &point, const QRectF &video, const QSize &res) {
    return {video.left() + point.x() / res.width() * video.width(),
            video.top() + point.y() / res.height() * video.height()};
}

QRectF fromScript(const QRectF &rect, const QRectF &video, const QSize &res) {
    return {fromScript(rect.topLeft(), video, res), fromScript(rect.bottomRight(), video, res)};
}

QRectF around(const QPointF &point, double radius) {
    return {point.x() - radius, point.y() - radius, radius * 2, radius * 2};
}

const ClipHandle *hitHandle(const QPointF &point, const QRectF &clip, const QRectF &video) {
    const auto region = video.adjusted(-hit_radius, -hit_radius, hit_radius, hit_radius);
    const ClipHandle *best = nullptr;
    double distance_sq = hit_radius * hit_radius;
    for (const auto &handle : handles) {
        const auto center = handle.center(clip);
        const auto delta = center - point;
        const double candidate = QPointF::dotProduct(delta, delta);
        if (region.contains(center) && candidate < distance_sq) {
            distance_sq = candidate;
            best = &handle;
        }
    }
    return best;
}

// Keep all computations in double until coordinates have been confined to the int domain.
// Translation clamps the delta, rather than the edges, so it preserves the original size.
double roundCoord(double value) {
    return std::clamp(std::round(value), coord_min, coord_max);
}

void resizeAxis(double &low, double &high, int side, double delta) {
    if (side == 0)
        return;
    const double anchor = side < 0 ? high : low;
    double edge = roundCoord((side < 0 ? low : high) + delta);
    if (edge == anchor) {
        edge = anchor + side;
        if (edge < coord_min || edge > coord_max)
            edge = anchor - side;
    }
    low = std::min(anchor, edge);
    high = std::max(anchor, edge);
}

void drawClipOutline(QPainter *painter, const QRectF &rect, const QRectF &video) {
    // Draw only the visible parts of the original edges. Intersecting and
    // drawing a rectangle would invent edges where a clip extends off-screen.
    const double x1 = std::max(rect.left(), video.left());
    const double x2 = std::min(rect.right(), video.right());
    const double y1 = std::max(rect.top(), video.top());
    const double y2 = std::min(rect.bottom(), video.bottom());
    if (x1 <= x2 && y1 <= y2) {
        for (double x : {rect.left(), rect.right()}) {
            if (x >= video.left() && x <= video.right())
                painter->drawLine(QLineF(x, y1, x, y2));
        }
        for (double y : {rect.top(), rect.bottom()}) {
            if (y >= video.top() && y <= video.bottom())
                painter->drawLine(QLineF(x1, y, x2, y));
        }
    }
}
double length(const QPointF &point) {
    return std::hypot(point.x(), point.y());
}

QPointF unit(const QPointF &point) {
    const double distance = length(point);
    return distance > 0 ? point / distance : QPointF(1, 0);
}

std::array<QPointF, 2> moveEndpoints(const VisualToolsViewModel &vm) {
    return {QPointF(vm.moveX1(), vm.moveY1()), QPointF(vm.moveX2(), vm.moveY2())};
}

std::array<QPointF, 2> moveHandles(const VisualToolsViewModel &vm, const QRectF &video, const QSize &res) {
    auto ends = moveEndpoints(vm);
    for (auto &end : ends)
        end = fromScript(end, video, res);
    const auto vector = ends[1] - ends[0];
    const double distance = length(vector);
    // Keep both endpoints independently grabbable even when the line is stationary.
    if (distance < 18) {
        const auto offset = unit(vector) * ((18 - distance) / 2);
        ends[0] -= offset;
        ends[1] += offset;
    }
    return ends;
}

template<size_t N>
int hitToolHandle(const QPointF &point, const std::array<QPointF, N> &centers,
                  const QRectF &allowed) {
    int best = -1;
    double nearest = std::numeric_limits<double>::infinity();
    for (size_t i = 0; i < N; ++i) {
        const auto &center = centers[i];
        const auto delta = point - center;
        if (!allowed.contains(center) || std::abs(delta.x()) > tool_hit_radius
            || std::abs(delta.y()) > tool_hit_radius)
            continue;
        const double distance = QPointF::dotProduct(delta, delta);
        if (distance < nearest) {
            best = int(i);
            nearest = distance;
        }
    }
    return best;
}

bool hitRotation(const QPointF &point, const QPointF &origin) {
    return std::abs(length(point - origin) - rotation_radius) <= tool_hit_radius;
}

double scriptAngle(const QPointF &vector) {
    // ASS angles increase counterclockwise; script Y still increases downward.
    return std::atan2(-vector.y(), vector.x()) / radians_per_degree;
}

QPointF rotationRay(double angle, const QRectF &video, const QSize &res) {
    const double radians = std::remainder(angle, 360.0) * radians_per_degree;
    return unit({std::cos(radians) * video.width() / res.width(),
                 -std::sin(radians) * video.height() / res.height()}) * rotation_radius;
}

struct ScaleGeometry {
    QRectF box;
    double pixels_per_doubling;

    std::array<QPointF, 3> handles() const {
        return {QPointF(box.right(), box.center().y()),
                QPointF(box.center().x(), box.bottom()), box.bottomRight()};
    }
};

std::optional<ScaleGeometry> scaleGeometry(const VisualToolsViewModel &vm, const QRectF &video,
                                           const QSize &res) {
    const double limit = std::min({scale_max_extent, video.width() - 2 * scale_inset,
                                  video.height() - 2 * scale_inset});
    if (limit < 24)
        return std::nullopt;
    const auto mapped = fromScript({vm.posX(), vm.posY()}, video, res);
    if (!finite(mapped) || !std::isfinite(vm.scaleX()) || !std::isfinite(vm.scaleY()))
        return std::nullopt;
    const QPointF anchor(std::clamp(mapped.x(), video.left() + scale_inset,
                                  video.right() - scale_inset - limit),
                         std::clamp(mapped.y(), video.top() + scale_inset,
                                  video.bottom() - scale_inset - limit));
    const double base = limit * 8 / 13;
    const double pixels_per_doubling = base / 2;
    const auto extent = [=](double scale) {
        return std::clamp(base + pixels_per_doubling * std::log2(std::max(1.0, scale) / 100),
                          std::min(24.0, limit * 0.75), limit);
    };
    return ScaleGeometry{QRectF(anchor, QSizeF(extent(vm.scaleX()), extent(vm.scaleY()))),
                         pixels_per_doubling};
}

void drawLabel(QPainter *painter, const QRectF &video, QPointF point, const QString &text,
               const QColor &color) {
    auto font = painter->font();
    font.setPixelSize(12);
    painter->setFont(font);
    const auto metrics = painter->fontMetrics();
    const QSizeF size(metrics.horizontalAdvance(text) + 8, metrics.height() + 4);
    if (video.width() < size.width() || video.height() < size.height())
        return;
    point.setX(std::clamp(point.x(), video.left(), video.right() - size.width()));
    point.setY(std::clamp(point.y(), video.top(), video.bottom() - size.height()));
    const QRectF label(point, size);
    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor(0, 0, 0, 220));
    painter->drawRoundedRect(label, 3, 3);
    painter->setPen(color);
    painter->drawText(label, Qt::AlignCenter, text);
}

/// The wx tools draw their 3D grid through OpenGL.Wrapper's transform stack
/// (translate, video/script scale, rotate X/Y/Z, scale, shear, perspective
/// divide). The video/script scale cancels once the result is mapped back to
/// script coordinates, so this reproduces the projection in script space.
struct GridProjection {
    QPointF origin{};
    double zScale = 1;
    double fax = 0, fay = 0;
    double fscx = 100, fscy = 100;
    double frx = 0, fry = 0, frz = 0;
    double extraScale = 1;
    QPointF offset{};

    bool project(double gx, double gy, double gz, QPointF *out) const;
};

bool GridProjection::project(double gx, double gy, double gz, QPointF *out) const {
    double x = (gx + offset.x()) * extraScale;
    double y = (gy + offset.y()) * extraScale;
    double z = gz;
    // Shear then scale, matching SetShear -> SetScale(fsc) in object space.
    const double shearedX = x + y * fax;
    const double shearedY = x * fay + y;
    x = shearedX * fscx / 100;
    y = shearedY * fscy / 100;
    // Rotate Z, X and Y in the order the GL wrapper applies them.
    const double rz = -frz * radians_per_degree;
    double rotatedX = x * std::cos(rz) - y * std::sin(rz);
    double rotatedY = x * std::sin(rz) + y * std::cos(rz);
    const double rx = -frx * radians_per_degree;
    const double afterX = rotatedY * std::cos(rx) - z * std::sin(rx);
    const double afterXz = rotatedY * std::sin(rx) + z * std::cos(rx);
    const double ry = fry * radians_per_degree;
    const double afterYx = rotatedX * std::cos(ry) - afterXz * std::sin(ry);
    const double afterYz = rotatedX * std::sin(ry) + afterXz * std::cos(ry);
    const double depth = afterYz * 8.0 / (zScale > 0 ? zScale : 1);
    const double denominator = 2500.0 + depth;
    if (!std::isfinite(denominator) || denominator <= 1)
        return false;
    const double factor = 2500.0 / denominator;
    if (!std::isfinite(factor))
        return false;
    *out = origin + QPointF(afterYx * factor, afterX * factor);
    return finite(*out);
}

void drawProjectedLine(QPainter *painter, const GridProjection &grid, const QPointF &from,
                       const QPointF &to, double alpha, const QColor &color, double width) {
    QPointF a, b;
    if (!grid.project(from.x(), from.y(), 0, &a) || !grid.project(to.x(), to.y(), 0, &b))
        return;
    QColor stroke = color;
    stroke.setAlphaF(std::clamp(alpha, 0.0, 1.0));
    painter->setPen(QPen(stroke, width));
    painter->drawLine(a, b);
}

/// 3D reference grid + X/Y rotation indicators, ported from
/// visual_tool_rotatexy.cpp / visual_tool_perspective.cpp.
void drawRotationGrid(QPainter *painter, const GridProjection &grid, const QColor &primary,
                      const QColor &secondary) {
    constexpr int radius = 15;
    constexpr int spacing = 20;
    constexpr int halfLine = spacing * (radius + 1);
    for (int i = 0; i <= radius * 2; ++i) {
        const double pos = spacing * (i - radius);
        const double fade = 1.0 - std::abs(i - radius) * (0.9 / radius);
        const bool axis = i == radius;
        const QColor color = axis ? primary : secondary;
        const double alpha = axis ? 0.85 : 0.5 * std::max(fade, 0.05);
        const double width = axis ? 1.5 : 1.0;
        drawProjectedLine(painter, grid, {pos, -halfLine}, {pos, halfLine}, alpha, color, width);
        drawProjectedLine(painter, grid, {-halfLine, pos}, {halfLine, pos}, alpha, color, width);
    }

    // X/Y vectors with arrow heads.
    const auto axis = [&](double tx, double ty) {
        QPointF base, tip;
        if (!grid.project(0, 0, 0, &base) || !grid.project(tx, ty, 0, &tip))
            return;
        painter->setPen(QPen(QColor(Qt::black), 3.0));
        painter->drawLine(base, tip);
        painter->setPen(QPen(primary, 1.5));
        painter->drawLine(base, tip);
        painter->setBrush(primary);
        painter->setPen(QPen(Qt::black, 1.0));
        const QPointF direction = unit(tip - base);
        const QPointF normal(-direction.y(), direction.x());
        painter->drawPolygon(QPolygonF(QList<QPointF>{
            tip, tip - direction * 8 + normal * 3.5, tip - direction * 8 - normal * 3.5}));
    };
    axis(60, 0);
    axis(0, 60);
}

QPainterPath vectorClipPainterPath(const QVariantList &curves, const QRectF &video, const QSize &res) {
    QPainterPath path;
    for (const auto &entry : curves) {
        const auto curve = entry.toMap();
        const int type = curve.value(QStringLiteral("type")).toInt();
        const auto point = [&](const char *x, const char *y) {
            return fromScript({curve.value(QLatin1String(x)).toDouble(),
                               curve.value(QLatin1String(y)).toDouble()}, video, res);
        };
        const QPointF p1 = point("p1x", "p1y");
        if (type == 0) {
            path.moveTo(p1);
            continue;
        }
        if (path.elementCount() == 0)
            path.moveTo(p1);
        else
            path.lineTo(p1);
        if (type == 1)
            path.lineTo(point("p2x", "p2y"));
        else if (type == 2) {
            path.cubicTo(point("p2x", "p2y"), point("p3x", "p3y"), point("p4x", "p4y"));
        }
    }
    if (path.elementCount() > 0)
        path.closeSubpath();
    return path;
}
} // namespace

VisualOverlayItem::VisualOverlayItem(QQuickItem *parent)
: QQuickPaintedItem(parent)
{
    setAcceptedMouseButtons(Qt::LeftButton);
    setAcceptHoverEvents(true);
    setAntialiasing(true);
    connect(this, &QQuickItem::visibleChanged, this, [this] {
        if (!isVisible()) {
            finishDrag();
            setPointerPosition(std::nullopt);
        }
    });
    connect(this, &QQuickItem::enabledChanged, this, [this] {
        if (!isEnabled()) {
            finishDrag();
            setPointerPosition(std::nullopt);
        }
    });
    if (config::opt) {
        handle_radius_ = std::clamp(double(OPT_GET("Tool/Visual/Shape Handle Size")->GetInt()), 1.0, 15.0);
        handle_size_connection_ = OPT_SUB("Tool/Visual/Shape Handle Size", [this] {
            const qreal next = std::clamp(double(OPT_GET("Tool/Visual/Shape Handle Size")->GetInt()), 1.0, 15.0);
            if (next == handle_radius_) return;
            handle_radius_ = next;
            update();
            emit handleRadiusChanged();
        });
        autohide_ = OPT_GET("Tool/Visual/Autohide")->GetBool();
        last_tools_visible_ = toolsVisible();
        autohide_connection_ = OPT_SUB("Tool/Visual/Autohide", [this] {
            const bool next = OPT_GET("Tool/Visual/Autohide")->GetBool();
            if (next == autohide_) return;
            autohide_ = next;
            emit autohideChanged();
            updateToolsVisibility();
            update();
        });
    }
}

VisualOverlayItem::~VisualOverlayItem() {
    if (vm_) {
        disconnect(vm_, nullptr, this, nullptr);
        if (drag_ != Drag::None)
            vm_->endDrag();
        vm_->clearHoverCoord();
    }
}

VideoViewportItem *VisualOverlayItem::viewport() const { return viewport_.data(); }

void VisualOverlayItem::setViewport(VideoViewportItem *viewport) {
    if (viewport_ == viewport)
        return;
    if (viewport_)
        disconnect(viewport_, nullptr, this, nullptr);
    viewport_ = viewport;
    if (viewport_) {
        connect(viewport_, &VideoViewportItem::contentRectChanged,
                this, &VisualOverlayItem::geometryInvalidated);
        connect(viewport_, &QObject::destroyed, this, [this] {
            geometryInvalidated();
            emit viewportChanged();
        });
    }
    geometryInvalidated();
    emit viewportChanged();
}

VisualToolsViewModel *VisualOverlayItem::viewModel() const { return vm_.data(); }

void VisualOverlayItem::setViewModel(VisualToolsViewModel *view_model) {
    if (vm_ == view_model)
        return;
    finishDrag();
    if (vm_) {
        disconnect(vm_, nullptr, this, nullptr);
        vm_->clearHoverCoord();
    }
    vm_ = view_model;
    if (vm_) {
        connect(vm_, &VisualToolsViewModel::activeToolChanged, this, [this] {
            finishDrag();
            update();
        });
        connect(vm_, &VisualToolsViewModel::visualStateChanged, this, [this] {
            if (drag_ != Drag::None && (!vm_->hasActiveLine() || drag_res_ != playRes()))
                finishDrag();
            update();
        });
        connect(vm_, &VisualToolsViewModel::dragEnded, this, &VisualOverlayItem::clearDrag);
        connect(vm_, &QObject::destroyed, this, [this] {
            clearDrag();
            update();
            emit viewModelChanged();
        });
    }
    refreshHover();
    update();
    emit viewModelChanged();
}

void VisualOverlayItem::setAccentColor(const QColor &color) {
    if (!color.isValid() || accent_color_ == color)
        return;
    accent_color_ = color;
    update();
    emit colorsChanged();
}

void VisualOverlayItem::setHighlightColor(const QColor &color) {
    if (!color.isValid() || highlight_color_ == color)
        return;
    highlight_color_ = color;
    update();
    emit colorsChanged();
}

void VisualOverlayItem::setSecondaryColor(const QColor &color) {
    if (!color.isValid() || secondary_color_ == color)
        return;
    secondary_color_ = color;
    update();
    emit colorsChanged();
}

void VisualOverlayItem::setSecondaryHighlightColor(const QColor &color) {
    if (!color.isValid() || secondary_highlight_color_ == color)
        return;
    secondary_highlight_color_ = color;
    update();
    emit colorsChanged();
}

void VisualOverlayItem::setShadedAreaAlpha(qreal alpha) {
    if (!std::isfinite(alpha)) return;
    alpha = std::clamp(alpha, qreal(0), qreal(1));
    if (shaded_area_alpha_ == alpha) return;
    shaded_area_alpha_ = alpha;
    update();
    emit colorsChanged();
}

QSize VisualOverlayItem::playRes() const {
    return vm_ ? QSize(vm_->playResX(), vm_->playResY()) : QSize();
}

QRectF VisualOverlayItem::videoRect() const {
    if (!viewport_ || viewport_->contentRect().isEmpty())
        return {};
    return mapRectFromItem(viewport_, viewport_->contentRect());
}

QRectF VisualOverlayItem::scriptClip() const {
    if (!vm_->hasRectClip())
        return QRectF(QPointF(), QSizeF(playRes()));
    return QRectF(QPointF(vm_->clipX1(), vm_->clipY1()),
                  QPointF(vm_->clipX2(), vm_->clipY2())).normalized();
}

bool VisualOverlayItem::toolsVisible() const {
    return !autohide_ || pointer_.has_value() || drag_ != Drag::None;
}

void VisualOverlayItem::updateToolsVisibility() {
    const bool now = toolsVisible();
    if (now == last_tools_visible_)
        return;
    last_tools_visible_ = now;
    emit toolsVisibleChanged();
}

void VisualOverlayItem::paint(QPainter *painter) {
    if (!toolsVisible())
        return;
    const QRectF video = videoRect();
    const QSize res = playRes();
    if (!vm_ || !vm_->hasActiveLine() || video.isEmpty() || res.isEmpty())
        return;
    painter->setRenderHint(QPainter::Antialiasing);
    const auto &outline = accent_color_;
    const auto &selected = highlight_color_;
    const auto tool = vm_->activeTool();
    if (tool == VisualToolsViewModel::DragPos) {
        const QPointF center = fromScript(QPointF(vm_->posX(), vm_->posY()), video, res);
        if (!video.adjusted(-hit_radius, -hit_radius, hit_radius, hit_radius).contains(center))
            return;
        const bool highlighted = drag_ == Drag::Position
            || (pointer_ && around(center, hit_radius).contains(*pointer_));
        const QColor color = highlighted ? selected : outline;
        const QLineF horizontal(center - QPointF(9, 0), center + QPointF(9, 0));
        const QLineF vertical(center - QPointF(0, 9), center + QPointF(0, 9));
        painter->setPen(QPen(Qt::black, 3.5));
        painter->drawLines({horizontal, vertical});
        painter->setPen(QPen(color, 1.5));
        painter->drawLines({horizontal, vertical});
        painter->setBrush(vm_->hasExplicitPos() ? QBrush(color) : QBrush(Qt::black));
        painter->drawRect(around(center, handle_radius_));
        const auto origin = fromScript({vm_->orgX(), vm_->orgY()}, video, res);
        if (vm_->hasExplicitOrg() && length(origin - center) > 2 * hit_radius)
            painter->drawEllipse(around(origin, handle_radius_));
    }
    else if (tool == VisualToolsViewModel::Move) {
        const auto ends = moveHandles(*vm_, video, res);
        if (!finite(ends[0]) || !finite(ends[1]))
            return;
        const auto allowed = video.adjusted(-tool_hit_radius, -tool_hit_radius,
                                            tool_hit_radius, tool_hit_radius);
        const int hovered = pointer_ ? hitToolHandle(*pointer_, ends, allowed) : -1;
        const QLineF segment(ends[0], ends[1]);
        // Match dash spacing between the contrasting underlay and the accent stroke.
        for (bool underlay : {true, false}) {
            QPen pen(underlay ? QColor(Qt::black) : accent_color_, underlay ? 3.5 : 1.5);
            pen.setDashPattern({6 / pen.widthF(), 4 / pen.widthF()});
            pen.setCapStyle(Qt::FlatCap);
            painter->setPen(pen);
            painter->drawLine(segment);
        }
        if (allowed.contains(ends[1])) {
            const auto direction = unit(ends[1] - ends[0]);
            const QPointF normal(-direction.y(), direction.x());
            const auto tip = ends[1] - direction * 5;
            const auto back = tip - direction * 8;
            painter->setPen(QPen(Qt::black, 1.25));
            painter->setBrush(accent_color_);
            painter->drawPolygon(QPolygonF(QList<QPointF>{tip, back + normal * 4, back - normal * 4}));
        }
        for (int i = 0; i < 2; ++i) {
            if (!allowed.contains(ends[i]))
                continue;
            const auto color = drag_ == (i == 0 ? Drag::MoveStart : Drag::MoveEnd)
                ? secondary_highlight_color_
                : hovered == i ? highlight_color_ : accent_color_;
            painter->setPen(QPen(Qt::black, 3.5));
            painter->setBrush(vm_->hasExplicitMove() ? QBrush(color) : QBrush(Qt::black));
            const auto draw = [&] {
                if (i == 0)
                    painter->drawRect(around(ends[i], 4));
                else
                    painter->drawEllipse(around(ends[i], 4));
            };
            draw();
            painter->setPen(QPen(color, 1.5));
            draw();
        }
    }
    else if (tool == VisualToolsViewModel::RotateZ) {
        const auto origin = fromScript({vm_->orgX(), vm_->orgY()}, video, res);
        const double angle = vm_->rotZ();
        if (!finite(origin) || !std::isfinite(angle)
            || !video.intersects(around(origin, rotation_radius + tool_hit_radius)))
            return;
        const auto color = drag_ == Drag::Rotation || drag_ == Drag::Origin
            ? secondary_highlight_color_
            : (pointer_ && (hitRotation(*pointer_, origin) || around(origin, hit_radius).contains(*pointer_)))
                ? highlight_color_ : accent_color_;
        const auto ray = rotationRay(angle, video, res);
        painter->setBrush(Qt::NoBrush);
        for (bool underlay : {true, false}) {
            painter->setPen(QPen(underlay ? QColor(Qt::black) : color, underlay ? 3.5 : 1.5));
            painter->drawEllipse(around(origin, rotation_radius));
            painter->drawLine(QLineF(origin, origin + ray));
        }
        painter->setPen(QPen(Qt::black, 1.25));
        painter->setBrush(color);
        painter->drawEllipse(around(origin + ray, 4.5));
        if (!vm_->hasExplicitOrg())
            painter->setBrush(Qt::black);
        painter->setPen(QPen(color, 1.5));
        painter->drawEllipse(around(origin, handle_radius_));
        drawLabel(painter, video, origin + QPointF(8, 8),
                  QString::number(angle, 'g', 5) + QChar(0x00b0), Qt::white);
    }
    else if (tool == VisualToolsViewModel::Scale) {
        const auto geometry = scaleGeometry(*vm_, video, res);
        if (!geometry)
            return;
        const auto centers = geometry->handles();
        const auto &box = geometry->box;
        const int hovered = pointer_ ? hitToolHandle(*pointer_, centers, video) : -1;
        painter->setBrush(Qt::NoBrush);
        painter->setPen(QPen(Qt::black, 3.5));
        painter->drawRect(box);
        painter->setPen(QPen(accent_color_, 1.5));
        painter->drawRect(box);
        const auto sx = QString::number(vm_->scaleX(), 'g', 5);
        const auto sy = QString::number(vm_->scaleY(), 'g', 5);
        const QPointF label(box.left() + 4, box.top() + 4);
        drawLabel(painter, video, label, QStringLiteral("X %1%  Y %2%").arg(sx, sy), Qt::white);
        const std::array<Drag, 3> parts{Drag::ScaleX, Drag::ScaleY, Drag::ScaleCorner};
        for (int i = 0; i < 3; ++i) {
            const auto &center = centers[i];
            painter->setPen(QPen(Qt::black, 1.5));
            painter->setBrush(drag_ == parts[i] ? secondary_highlight_color_
                                                : hovered == i ? highlight_color_ : accent_color_);
            if (i == 2)
                painter->drawPolygon(QPolygonF(QList<QPointF>{center + QPointF(0, -5), center + QPointF(5, 0),
                                                              center + QPointF(0, 5), center + QPointF(-5, 0)}));
            else
                painter->drawRect(around(center, 4));
        }
    }
    else if (tool == VisualToolsViewModel::RectClip) {
        const QRectF clip = fromScript(scriptClip(), video, res);
        QPainterPath outside;
        outside.addRect(video);
        const auto inside = clip.intersected(video);
        if (!inside.isEmpty())
            outside.addRect(inside); // Odd-even fill leaves the clip interior unshaded.
        painter->fillPath(outside, QColor::fromRgbF(0, 0, 0, float(shaded_area_alpha_)));
        QPen pen(outline, 1.5, vm_->hasRectClip() ? Qt::SolidLine : Qt::DashLine);
        painter->setPen(pen);
        drawClipOutline(painter, clip, video);
        const auto hovered = pointer_ ? hitHandle(*pointer_, clip, video) : nullptr;
        for (const auto &handle : handles) {
            const auto center = handle.center(clip);
            if (!video.adjusted(-hit_radius, -hit_radius, hit_radius, hit_radius).contains(center))
                continue;
            painter->setPen(QPen(Qt::black, 1.25));
            painter->setBrush(&handle == hovered ? selected : outline);
            painter->drawRect(around(center, handle_radius_));
        }
    }
    else if (tool == VisualToolsViewModel::RotateXY) {
        const QPointF origin = fromScript({vm_->orgX(), vm_->orgY()}, video, res);
        if (!finite(origin))
            return;
        GridProjection grid;
        grid.origin = origin;
        grid.zScale = vm_->gridZScale();
        grid.fax = vm_->shearX();
        grid.fay = vm_->shearY();
        grid.fscx = vm_->scaleX();
        grid.fscy = vm_->scaleY();
        grid.frx = vm_->rotX();
        grid.fry = vm_->rotY();
        grid.frz = vm_->rotZ();
        painter->setBrush(Qt::NoBrush);
        // The wx tool draws inside the GL video viewport, so the guide grid is
        // clipped to the frame instead of bleeding into the letterbox.
        painter->save();
        painter->setClipRect(video);
        drawRotationGrid(painter, grid, accent_color_, secondary_color_);
        painter->restore();
        painter->setPen(QPen(Qt::black, 3.5));
        painter->setBrush(highlight_color_);
        painter->drawEllipse(around(origin, handle_radius_ + 1));
        painter->setPen(QPen(accent_color_, 1.5));
        painter->setBrush(vm_->hasExplicitOrg() ? accent_color_ : QBrush(Qt::black));
        painter->drawEllipse(around(origin, handle_radius_));
        drawLabel(painter, video, origin + QPointF(8, 8),
                  QStringLiteral("X %1°  Y %2°").arg(vm_->rotX(), 0, 'f', 1).arg(vm_->rotY(), 0, 'f', 1),
                  Qt::white);
    }
    else if (tool == VisualToolsViewModel::VectorClip) {
        const auto curves = vm_->vectorClipPath();
        if (curves.isEmpty())
            return;
        const QPainterPath path = vectorClipPainterPath(curves, video, res);
        // Shade the clipped-out area, like the wx tool's DrawMultiPolygon.
        QPainterPath shade;
        shade.addRect(video);
        shade.addPath(path);
        shade.setFillRule(Qt::OddEvenFill);
        if (vm_->vectorClipInverse()) {
            painter->fillPath(shade, QColor(0, 0, 0, int(shaded_area_alpha_ * 255)));
        }
        else {
            painter->fillPath(path, QColor(0, 0, 0, int(shaded_area_alpha_ * 255)));
        }
        painter->setBrush(Qt::NoBrush);
        painter->setPen(QPen(Qt::black, 3.0));
        painter->drawPath(path);
        painter->setPen(QPen(accent_color_, 1.5));
        painter->drawPath(path);

        // Dashed handles for cubic control points.
        for (const auto &entry : curves) {
            const auto curve = entry.toMap();
            if (curve.value(QStringLiteral("type")).toInt() != 2)
                continue;
            const auto script = [&](const char *x, const char *y) {
                return fromScript({curve.value(QLatin1String(x)).toDouble(),
                                   curve.value(QLatin1String(y)).toDouble()}, video, res);
            };
            const QPointF p1 = script("p1x", "p1y");
            const QPointF p2 = script("p2x", "p2y");
            const QPointF p3 = script("p3x", "p3y");
            const QPointF p4 = script("p4x", "p4y");
            QPen dashed(accent_color_, 1.0, Qt::DashLine);
            painter->setPen(dashed);
            painter->drawLine(p1, p2);
            painter->drawLine(p3, p4);
        }

        const auto nodes = vm_->vectorClipNodes();
        int hovered = -1;
        double nearest = hit_radius * hit_radius;
        for (int i = 0; i < nodes.size() && pointer_; ++i) {
            const auto node = nodes[i].toMap();
            const auto center = fromScript({node.value(QStringLiteral("x")).toDouble(),
                                            node.value(QStringLiteral("y")).toDouble()}, video, res);
            const double distance = QPointF::dotProduct(*pointer_ - center, *pointer_ - center);
            if (distance < nearest) {
                nearest = distance;
                hovered = i;
            }
        }
        for (int i = 0; i < nodes.size(); ++i) {
            const auto node = nodes[i].toMap();
            const auto center = fromScript({node.value(QStringLiteral("x")).toDouble(),
                                            node.value(QStringLiteral("y")).toDouble()}, video, res);
            const bool square = node.value(QStringLiteral("shape")).toInt() != 0;
            const bool active = hovered == i || (drag_ == Drag::VectorNode
                && vector_curve_ == node.value(QStringLiteral("curve")).toInt()
                && vector_point_ == node.value(QStringLiteral("point")).toInt());
            const QColor color = active ? highlight_color_ : accent_color_;
            painter->setPen(QPen(Qt::black, 1.5));
            painter->setBrush(color);
            if (square)
                painter->drawRect(around(center, handle_radius_));
            else
                painter->drawEllipse(around(center, handle_radius_));
        }
    }
    else if (tool == VisualToolsViewModel::Perspective) {
        const auto quadValues = vm_->perspectiveQuad();
        if (quadValues.size() != 4)
            return;
        std::array<QPointF, 4> quadScript;
        std::array<QPointF, 4> quad;
        for (int i = 0; i < 4; ++i) {
            quadScript[i] = quadValues[i].toPointF();
            quad[i] = fromScript(quadScript[i], video, res);
        }
        const QPointF center = (quad[0] + quad[1] + quad[2] + quad[3]) / 4;
        GridProjection grid;
        grid.origin = fromScript({vm_->orgX(), vm_->orgY()}, video, res);
        grid.zScale = vm_->gridZScale();
        grid.fax = vm_->shearX();
        grid.fay = vm_->shearY();
        grid.fscx = vm_->scaleX();
        grid.fscy = vm_->scaleY();
        grid.frx = vm_->rotX();
        grid.fry = vm_->rotY();
        grid.frz = vm_->rotZ();
        grid.extraScale = vm_->perspectiveGridScale();
        const QPointF midpointScript = (quadScript[0] + quadScript[1] + quadScript[2] + quadScript[3]) / 4;
        if (grid.extraScale > 0) {
            grid.offset = (midpointScript - QPointF(vm_->orgX(), vm_->orgY())) / grid.extraScale;
        }
        painter->setBrush(Qt::NoBrush);
        painter->save();
        painter->setClipRect(video);
        drawRotationGrid(painter, grid, accent_color_, secondary_color_);
        painter->restore();

        // Quad outline (dashed like the wx tool's surrounding plane).
        painter->setPen(QPen(Qt::black, 3.0, Qt::DashLine));
        for (int i = 0; i < 4; ++i)
            painter->drawLine(quad[i], quad[(i + 1) % 4]);
        painter->setPen(QPen(accent_color_, 1.5, Qt::DashLine));
        for (int i = 0; i < 4; ++i)
            painter->drawLine(quad[i], quad[(i + 1) % 4]);

        painter->setPen(QPen(Qt::black, 1.0));
        painter->setBrush(QColor(0, 0, 0, 60));
        painter->drawPolygon(QPolygonF(QList<QPointF>{quad[0], quad[1], quad[2], quad[3]}));

        // Centre handle: moving it translates the whole quad.
        painter->setPen(QPen(Qt::black, 3.5));
        painter->setBrush(Qt::black);
        painter->drawEllipse(around(center, handle_radius_ + 1));
        painter->setPen(QPen(highlight_color_, 1.5));
        painter->setBrush(accent_color_);
        painter->drawEllipse(around(center, handle_radius_));
        painter->drawLine(center - QPointF(6, 0), center + QPointF(6, 0));
        painter->drawLine(center - QPointF(0, 6), center + QPointF(0, 6));

        for (int i = 0; i < 4; ++i) {
            const bool hovered = pointer_ && around(quad[i], hit_radius).contains(*pointer_);
            const QColor color = hovered || (drag_ == Drag::PerspectiveCorner && perspective_index_ == i)
                ? highlight_color_ : accent_color_;
            painter->setPen(QPen(Qt::black, 1.5));
            painter->setBrush(color);
            painter->drawEllipse(around(quad[i], handle_radius_ + 1));
        }
    }
}

void VisualOverlayItem::geometryChange(const QRectF &new_geometry, const QRectF &old_geometry) {
    QQuickPaintedItem::geometryChange(new_geometry, old_geometry);
    if (new_geometry != old_geometry)
        geometryInvalidated();
}

void VisualOverlayItem::geometryInvalidated() {
    finishDrag();
    // A stored local position may no longer match the cursor after layout changes.
    setPointerPosition(std::nullopt);
}

void VisualOverlayItem::setPointerPosition(std::optional<QPointF> point) {
    pointer_ = point;
    refreshHover();
    updateToolsVisibility();
    update();
}

void VisualOverlayItem::refreshHover() {
    if (!vm_)
        return;
    const QRectF video = videoRect();
    const QSize res = playRes();
    if (pointer_ && !video.isEmpty() && !res.isEmpty() && video.contains(*pointer_)) {
        const auto coord = toScript(*pointer_, video, res);
        if (finite(coord)) {
            vm_->setHoverCoord(coord.x(), coord.y());
            return;
        }
    }
    vm_->clearHoverCoord();
}

void VisualOverlayItem::hoverEnterEvent(QHoverEvent *event) {
    setPointerPosition(event->position());
}

void VisualOverlayItem::hoverMoveEvent(QHoverEvent *event) {
    setPointerPosition(event->position());
}

void VisualOverlayItem::hoverLeaveEvent(QHoverEvent *) {
    setPointerPosition(std::nullopt);
}

void VisualOverlayItem::mousePressEvent(QMouseEvent *event) {
    const auto point = event->position();
    setPointerPosition(point);
    event->ignore();
    const QRectF video = videoRect();
    const QSize res = playRes();
    if (!vm_ || !vm_->hasActiveLine() || video.isEmpty() || res.isEmpty()
        || drag_ != Drag::None || event->button() != Qt::LeftButton)
        return;
    const QPointF coord = toScript(point, video, res);
    if (!finite(coord))
        return;

    const bool in_video = video.contains(point);
    Drag drag = Drag::None;
    bool reposition = false;
    QPointF position_offset;
    QRectF clip;
    QPointF rotation_origin;
    std::optional<ScaleGeometry> scale_geometry;
    const ClipHandle *handle = nullptr;
    const auto tool = vm_->activeTool();
    if (tool == VisualToolsViewModel::Standard) {
        // Accept the first press so Qt can route a double-click to this item.
        event->setAccepted(in_video);
        return;
    }
    if (tool == VisualToolsViewModel::DragPos) {
        const QPointF position(vm_->posX(), vm_->posY());
        const auto center = fromScript(position, video, res);
        const auto origin = fromScript({vm_->orgX(), vm_->orgY()}, video, res);
        const bool on_origin = vm_->hasExplicitOrg() && length(origin - center) > 2 * hit_radius
            && around(origin, hit_radius).contains(point);
        const bool on_handle = around(center, hit_radius).contains(point);
        if (on_origin)
            drag = Drag::Origin;
        else if (in_video || on_handle) {
            drag = Drag::Position;
            reposition = !on_handle;
            if (reposition)
                position_offset = coord - position;
        }
    }
    else if (tool == VisualToolsViewModel::Move) {
        const auto ends = moveHandles(*vm_, video, res);
        const int endpoint = hitToolHandle(point, ends, video.adjusted(-tool_hit_radius, -tool_hit_radius,
                                                                       tool_hit_radius, tool_hit_radius));
        if (endpoint >= 0)
            drag = endpoint == 0 ? Drag::MoveStart : Drag::MoveEnd;
        else {
            event->setAccepted(in_video);
            return;
        }
    }
    else if (tool == VisualToolsViewModel::RotateZ) {
        rotation_origin = QPointF(vm_->orgX(), vm_->orgY());
        const auto origin = fromScript(rotation_origin, video, res);
        if (in_video && around(origin, hit_radius).contains(point))
            drag = Drag::Origin;
        else if (in_video && std::isfinite(vm_->rotZ()) && hitRotation(point, origin))
            drag = Drag::Rotation;
    }
    else if (tool == VisualToolsViewModel::Scale) {
        scale_geometry = scaleGeometry(*vm_, video, res);
        if (scale_geometry) {
            const int part = hitToolHandle(point, scale_geometry->handles(), video);
            const std::array<Drag, 3> parts{Drag::ScaleX, Drag::ScaleY, Drag::ScaleCorner};
            if (part >= 0)
                drag = parts[part];
        }
    }
    else if (tool == VisualToolsViewModel::RectClip) {
        clip = scriptClip();
        handle = hitHandle(point, fromScript(clip, video, res), video);
        if (handle)
            drag = Drag::ResizeClip;
        else if (!in_video)
            return;
        // The full-frame guide for an unclipped line is not an existing clip to move.
        else if (vm_->hasRectClip() && clip.contains(coord))
            drag = Drag::TranslateClip;
        else
            drag = Drag::NewClip;
    }
    else if (tool == VisualToolsViewModel::RotateXY) {
        if (!in_video)
            return;
        drag = Drag::RotateXY;
    }
    else if (tool == VisualToolsViewModel::VectorClip) {
        const auto nodes = vm_->vectorClipNodes();
        int bestNode = -1;
        double nearest = hit_radius * hit_radius;
        for (int i = 0; i < nodes.size(); ++i) {
            const auto node = nodes[i].toMap();
            const auto center = fromScript({node.value(QStringLiteral("x")).toDouble(),
                                            node.value(QStringLiteral("y")).toDouble()}, video, res);
            const double distance = QPointF::dotProduct(point - center, point - center);
            if (distance < nearest) {
                nearest = distance;
                bestNode = i;
            }
        }
        if (bestNode >= 0) {
            const auto node = nodes[bestNode].toMap();
            vector_curve_ = node.value(QStringLiteral("curve")).toInt();
            vector_point_ = node.value(QStringLiteral("point")).toInt();
            // Alt+click (or the Remove subtool) deletes the node in one step.
            if (event->modifiers().testFlag(Qt::AltModifier)
                || vm_->vectorClipMode() == VisualToolsViewModel::VClipRemove) {
                vm_->deleteVectorNode(vector_curve_, vector_point_);
                event->accept();
                return;
            }
            drag = Drag::VectorNode;
        }
        else {
            const int mode = vm_->vectorClipMode();
            if (event->modifiers().testFlag(Qt::ControlModifier)
                || mode == VisualToolsViewModel::VClipInsert) {
                vm_->insertVectorNode(coord.x(), coord.y());
                event->accept();
                return;
            }
            if (mode == VisualToolsViewModel::VClipConvert) {
                const int curve = vm_->closestVectorCurve(coord.x(), coord.y());
                if (curve >= 0)
                    vm_->convertVectorSegment(curve);
                event->accept();
                return;
            }
            if (mode == VisualToolsViewModel::VClipLine || mode == VisualToolsViewModel::VClipBicubic) {
                vm_->appendVectorNode(coord.x(), coord.y(),
                                      mode == VisualToolsViewModel::VClipBicubic);
                event->accept();
                return;
            }
            return;
        }
    }
    else if (tool == VisualToolsViewModel::Perspective) {
        const auto quadValues = vm_->perspectiveQuad();
        if (quadValues.size() != 4)
            return;
        perspective_index_ = -1;
        double nearest = (hit_radius + 2) * (hit_radius + 2);
        QPointF midpoint;
        for (int i = 0; i < 4; ++i) {
            const auto center = fromScript(quadValues[i].toPointF(), video, res);
            midpoint += center;
            const double distance = QPointF::dotProduct(point - center, point - center);
            if (distance < nearest) {
                nearest = distance;
                perspective_index_ = i;
            }
        }
        midpoint /= 4;
        const double centerDistance = QPointF::dotProduct(point - midpoint, point - midpoint);
        if (centerDistance < nearest)
            perspective_index_ = 4;
        if (perspective_index_ < 0)
            return;
        drag = Drag::PerspectiveCorner;
    }
    if (drag == Drag::None || !vm_->beginDrag())
        return;

    drag_ = drag;
    drag_video_ = video;
    drag_res_ = res;
    drag_start_ = coord;
    drag_start_screen_ = point;
    move_endpoint_moved_ = false;
    if (drag == Drag::Rotation) {
        rotation_origin_ = rotation_origin;
        rotation_last_ray_ = scriptAngle(coord - rotation_origin_);
        rotation_delta_ = 0;
        rotation_start_ = vm_->rotZ();
    }
    if (drag == Drag::RotateXY)
        rotate_xy_start_ = {vm_->rotX(), vm_->rotY()};
    if (scale_geometry) {
        scale_start_ = QPointF(vm_->scaleX(), vm_->scaleY());
        scale_pixels_per_doubling_ = scale_geometry->pixels_per_doubling;
    }
    position_offset_ = position_offset;
    position_moved_ = reposition;
    clip_start_ = clip;
    resize_x_ = handle ? handle->x : 0;
    resize_y_ = handle ? handle->y : 0;
    setKeepMouseGrab(true);
    event->accept();
    if (reposition)
        vm_->updatePos(position_offset.x(), position_offset.y(), true);
}

void VisualOverlayItem::mouseDoubleClickEvent(QMouseEvent *event) {
    event->ignore();
    if (!vm_ || !vm_->hasActiveLine() || event->button() != Qt::LeftButton)
        return;
    const auto tool = vm_->activeTool();
    if (tool != VisualToolsViewModel::Standard && tool != VisualToolsViewModel::DragPos
        && tool != VisualToolsViewModel::Move)
        return;

    const auto video = videoRect();
    const auto res = playRes();
    if (!video.contains(event->position()) || res.isEmpty())
        return;
    finishDrag();
    const auto coord = toScript(event->position(), video, res);
    vm_->translateSelectionTo(coord.x(), coord.y());
    event->accept();
}

void VisualOverlayItem::moveDrag(const QPointF &point, Qt::KeyboardModifiers modifiers) {
    if (drag_ == Drag::None || !vm_)
        return;
    if (!vm_->hasActiveLine() || drag_res_ != playRes() || drag_video_ != videoRect()) {
        finishDrag();
        return;
    }
    const QPointF coord = toScript(point, drag_video_, drag_res_);
    const QPointF delta = coord - drag_start_;
    if (!finite(coord) || !finite(delta))
        return;

    if (drag_ == Drag::Position) {
        if (delta.isNull() && !position_moved_)
            return;
        position_moved_ = true;
        const QPointF offset = position_offset_ + delta;
        vm_->updatePos(offset.x(), offset.y(), !position_offset_.isNull());
        return;
    }
    if (drag_ == Drag::Origin) {
        if (!delta.isNull() || position_moved_) {
            position_moved_ = true;
            vm_->updateOrigin(delta.x(), delta.y());
        }
        return;
    }

    const bool shift = modifiers.testFlag(Qt::ShiftModifier);
    const QPointF screen_delta = point - drag_start_screen_;
    if (drag_ == Drag::RotateXY) {
        QPointF offset = delta * 2.0;
        // Shift locks to a single axis, Shift+Ctrl snaps to 30 degree steps.
        if (shift) {
            if (std::abs(screen_delta.x()) >= std::abs(screen_delta.y()))
                offset.setY(0);
            else
                offset.setX(0);
        }
        double angleX = rotate_xy_start_[0] - offset.y();
        double angleY = rotate_xy_start_[1] + offset.x();
        if (modifiers.testFlag(Qt::ControlModifier)) {
            angleX = std::floor(angleX / 30 + 0.5) * 30;
            angleY = std::floor(angleY / 30 + 0.5) * 30;
        }
        if (std::isfinite(angleX) && std::isfinite(angleY))
            vm_->updateRotationXY(angleX, angleY);
        return;
    }
    if (drag_ == Drag::VectorNode) {
        vm_->moveVectorNode(vector_curve_, vector_point_, coord.x(), coord.y());
        return;
    }
    if (drag_ == Drag::PerspectiveCorner) {
        vm_->updatePerspectiveHandle(perspective_index_, coord.x(), coord.y(), shift,
                                     modifiers.testFlag(Qt::ControlModifier),
                                     modifiers.testFlag(Qt::AltModifier));
        return;
    }
    if (drag_ == Drag::MoveStart || drag_ == Drag::MoveEnd) {
        auto offset = delta;
        if (shift) {
            if (std::abs(screen_delta.x()) >= std::abs(screen_delta.y()))
                offset.setY(0);
            else
                offset.setX(0);
        }
        if (!offset.isNull() || move_endpoint_moved_) {
            move_endpoint_moved_ = true;
            vm_->updateMoveEndpoint(drag_ == Drag::MoveEnd, offset.x(), offset.y());
        }
        return;
    }
    if (drag_ == Drag::Rotation) {
        if (length(point - fromScript(rotation_origin_, drag_video_, drag_res_)) < rotation_dead_zone) {
            rotation_last_ray_.reset();
            return;
        }
        const double ray = scriptAngle(coord - rotation_origin_);
        if (rotation_last_ray_)
            rotation_delta_ += std::remainder(ray - *rotation_last_ray_, 360.0);
        rotation_last_ray_ = ray;
        double angle = rotation_start_ + rotation_delta_;
        if (shift && (!screen_delta.isNull() || rotation_delta_ != 0))
            angle = std::round(angle / 15) * 15;
        if (std::isfinite(angle) && angle != vm_->rotZ())
            vm_->updateRotationZ(angle);
        return;
    }
    if (drag_ == Drag::ScaleX || drag_ == Drag::ScaleY || drag_ == Drag::ScaleCorner) {
        const bool corner = drag_ == Drag::ScaleCorner;
        const bool proportional = corner || shift;
        const double travel = corner ? (screen_delta.x() + screen_delta.y()) / 2
                            : drag_ == Drag::ScaleX ? screen_delta.x() : screen_delta.y();
        const double exponent = std::clamp(travel / scale_pixels_per_doubling_, -100.0, 100.0);
        const double factor = std::exp2(exponent);
        // Scale from the values captured on press, not from a potentially clamped guide.
        const auto resized = [=](double initial, double limit) {
            if (initial == 0)
                return std::clamp(100 * (factor - 1), 0.0, limit);
            return std::clamp(initial * factor, 0.0, limit);
        };
        auto scale = scale_start_;
        if (proportional) {
            const double largest = std::max(scale.x(), scale.y());
            if (largest <= 0) {
                const double size = resized(0, scale_max_value);
                scale = QPointF(size, size);
            }
            else {
                // Keep one common factor at both limits for valid nonzero scales.
                const double upper = std::max(scale_max_value, largest) / largest;
                const double smallest = std::min(scale.x(), scale.y());
                const double lower = smallest > 0 ? std::min(1.0 / smallest, upper) : 0.0;
                scale *= std::clamp(factor, lower, upper);
            }
        }
        else if (drag_ == Drag::ScaleX) {
            scale.setX(resized(scale.x(), std::max(scale_max_value, scale.x())));
        }
        else {
            scale.setY(resized(scale.y(), std::max(scale_max_value, scale.y())));
        }
        if (finite(scale) && scale != QPointF(vm_->scaleX(), vm_->scaleY()))
            vm_->updateScale(scale.x(), scale.y());
        return;
    }

    double x1 = clip_start_.left(), x2 = clip_start_.right();
    double y1 = clip_start_.top(), y2 = clip_start_.bottom();
    switch (drag_) {
        case Drag::TranslateClip: {
            const double dx = std::clamp(std::round(delta.x()), coord_min - x1, coord_max - x2);
            const double dy = std::clamp(std::round(delta.y()), coord_min - y1, coord_max - y2);
            x1 += dx; x2 += dx;
            y1 += dy; y2 += dy;
            break;
        }
        case Drag::ResizeClip:
            if (std::round(delta.x()) != 0 && resize_x_ != 0)
                resizeAxis(x1, x2, resize_x_, delta.x());
            if (std::round(delta.y()) != 0 && resize_y_ != 0)
                resizeAxis(y1, y2, resize_y_, delta.y());
            break;
        case Drag::NewClip: {
            const double ax = roundCoord(drag_start_.x()), ay = roundCoord(drag_start_.y());
            const double bx = roundCoord(coord.x()), by = roundCoord(coord.y());
            x1 = std::min(ax, bx); x2 = std::max(ax, bx);
            y1 = std::min(ay, by); y2 = std::max(ay, by);
            if (x1 == x2 || y1 == y2)
                return;
            break;
        }
        default:
            return;
    }
    if (scriptClip() != QRectF(QPointF(x1, y1), QPointF(x2, y2)))
        vm_->updateRectClip(int(x1), int(y1), int(x2), int(y2));
}

void VisualOverlayItem::mouseMoveEvent(QMouseEvent *event) {
    setPointerPosition(event->position());
    if (drag_ == Drag::None) {
        event->ignore();
        return;
    }
    event->accept();
    moveDrag(event->position(), event->modifiers());
}

void VisualOverlayItem::mouseReleaseEvent(QMouseEvent *event) {
    setPointerPosition(event->position());
    if (drag_ == Drag::None || event->button() != Qt::LeftButton) {
        event->ignore();
        return;
    }
    event->accept();
    moveDrag(event->position(), event->modifiers());
    finishDrag();
}

void VisualOverlayItem::clearDrag() {
    if (drag_ == Drag::None)
        return;
    drag_ = Drag::None;
    setKeepMouseGrab(false);
    ungrabMouse();
    updateToolsVisibility();
    update();
}

void VisualOverlayItem::finishDrag() {
    if (drag_ == Drag::None)
        return;
    clearDrag();
    if (vm_)
        vm_->endDrag();
}

void VisualOverlayItem::finishInteraction() {
    finishDrag();
    setPointerPosition(std::nullopt);
}

void VisualOverlayItem::mouseUngrabEvent() {
    finishInteraction();
}
