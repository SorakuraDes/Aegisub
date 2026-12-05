#include "../../ass_file.h" // agi::signal before Qt headers
#include "../../ass_dialogue.h"
#include "../../ass_style.h"
#include "visual_tools_vm.h"

#include "../ass_tag_utils.h"
#include "../commit_bridge.h"
#include "subtitle_grid_model.h"
#include "undo_manager.h"
#include "video_vm.h"

#include <QFont>
#include <QFontMetricsF>
#include <QPointF>
#include <QVariantMap>
#include <QScopedValueRollback>
#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

namespace {

double length(const aegisub_qt::Vec2 &vector) {
    return std::hypot(vector.x, vector.y);
}

aegisub_qt::Vec2 unit(const aegisub_qt::Vec2 &vector) {
    const double magnitude = length(vector);
    if (magnitude <= 0)
        return {1, 0};
    return {vector.x / magnitude, vector.y / magnitude};
}

QVariantMap curveMap(const aegisub_qt::VectorClipCurve &curve, int index) {
    QVariantMap map;
    map.insert(QStringLiteral("index"), index);
    map.insert(QStringLiteral("type"), int(curve.type));
    map.insert(QStringLiteral("p1x"), curve.p1.x);
    map.insert(QStringLiteral("p1y"), curve.p1.y);
    map.insert(QStringLiteral("p2x"), curve.p2.x);
    map.insert(QStringLiteral("p2y"), curve.p2.y);
    map.insert(QStringLiteral("p3x"), curve.p3.x);
    map.insert(QStringLiteral("p3y"), curve.p3.y);
    map.insert(QStringLiteral("p4x"), curve.p4.x);
    map.insert(QStringLiteral("p4y"), curve.p4.y);
    return map;
}

QVariantMap nodeMap(size_t curve, int point, const aegisub_qt::Vec2 &pos, int shape) {
    QVariantMap map;
    map.insert(QStringLiteral("curve"), int(curve));
    map.insert(QStringLiteral("point"), point);
    map.insert(QStringLiteral("x"), pos.x);
    map.insert(QStringLiteral("y"), pos.y);
    // 0 = round anchor handle, 1 = square bezier control handle.
    map.insert(QStringLiteral("shape"), shape);
    return map;
}

/// Concatenate the line's drawing blocks and report the active \p scale, like
/// AssDialogue's block model does for GetLineBaseExtents.
void extractDrawing(std::string_view text, std::string &drawing, int &scale) {
    size_t cursor = 0;
    while (cursor < text.size()) {
        if (text[cursor] == '{') {
            const auto close = text.find('}', cursor + 1);
            if (close == std::string_view::npos)
                break;
            const auto block = text.substr(cursor + 1, close - cursor - 1);
            size_t search = 0;
            while ((search = block.find("\\p", search)) != std::string_view::npos) {
                size_t valueStart = search + 2;
                while (valueStart < block.size() && (block[valueStart] == ' ' || block[valueStart] == '\t'))
                    ++valueStart;
                size_t valueEnd = valueStart;
                while (valueEnd < block.size() && block[valueEnd] >= '0' && block[valueEnd] <= '9')
                    ++valueEnd;
                if (valueEnd > valueStart)
                    scale = std::stoi(std::string(block.substr(valueStart, valueEnd - valueStart)));
                search = valueEnd;
            }
            cursor = close + 1;
            continue;
        }
        const auto next = text.find('{', cursor);
        const auto plain = text.substr(cursor, next == std::string_view::npos ? text.size() - cursor
                                                                             : next - cursor);
        if (scale > 0)
            drawing.append(plain);
        if (next == std::string_view::npos)
            break;
        cursor = next;
    }
}

} // namespace

VisualToolsViewModel::VisualToolsViewModel(AssFile *file, SubtitleGridModel *gridModel,
                                           VideoViewModel *videoVM, UndoManager *undoManager)
: file_(file), grid_model_(gridModel), video_vm_(videoVM) {
    commit_connection_ = file_->AddCommitListener(&VisualToolsViewModel::onFileCommitted, this);
    connect(grid_model_, &SubtitleGridModel::activeRowChanged, this, &VisualToolsViewModel::syncSelection);
    connect(grid_model_, &QAbstractItemModel::modelReset, this, &VisualToolsViewModel::syncSelection);
    connect(grid_model_, &SubtitleGridModel::gridStructureUpdated, this, &VisualToolsViewModel::syncSelection);
    connect(undoManager, &UndoManager::restored, this, &VisualToolsViewModel::syncSelection);
    connect(video_vm_, &VideoViewModel::videoInfoChanged, this, &VisualToolsViewModel::handleDocumentReload);
    refresh();
}

void VisualToolsViewModel::setActiveTool(int tool) {
    if (tool < Standard || tool > Perspective || tool == active_tool_)
        return;
    endDrag();
    active_tool_ = tool;
    // Switching tools must build the new tool's working state (vector path or
    // perspective quad) before the overlay paints it.
    refresh();
    emit activeToolChanged();
}

void VisualToolsViewModel::setVectorClipMode(int mode) {
    if (mode < VClipDrag || mode > VClipRemove || mode == vector_clip_mode_)
        return;
    vector_clip_mode_ = mode;
    emit vectorClipModeChanged();
    emit visualStateChanged();
}

AssDialogue *VisualToolsViewModel::activeLine() const {
    return grid_model_->getActiveDialogue();
}

const AssStyle *VisualToolsViewModel::activeStyle() const {
    const auto *line = activeLine();
    if (!line)
        return nullptr;
    return styleFor(*line);
}

const AssStyle *VisualToolsViewModel::styleFor(const AssDialogue &line) const {
    const auto *style = file_->GetStyle(line.Style);
    return style ? style : file_->GetStyle("Default");
}

std::vector<VisualToolsViewModel::Target> VisualToolsViewModel::selectedTargets() const {
    std::vector<Target> targets;
    for (const int row : grid_model_->sortedSelectedRows()) {
        auto *line = grid_model_->dialogueAt(row);
        if (!line)
            continue;
        const auto [x, y] = aegisub_qt::defaultAnchorPos(*line, styleFor(*line), play_res_x_, play_res_y_);
        const double offset = std::min(80.0, play_res_x_ / 2.0);
        Target target{line, {x, y}, {x, y},
                      {x + (x + offset <= play_res_x_ ? offset : -offset), y}, {x, y}, false, false};
        const auto &text = line->Text.get();
        target.hasMove = aegisub_qt::parseMove(text, &target.moveStart.x, &target.moveStart.y,
                                              &target.moveEnd.x, &target.moveEnd.y);
        target.hasOrigin = aegisub_qt::parseOrg(text, &target.origin.x, &target.origin.y);
        targets.push_back(target);
    }
    return targets;
}

void VisualToolsViewModel::syncSelection() {
    endDrag();
    refresh();
}

void VisualToolsViewModel::handleDocumentReload() {
    clearHoverCoord();
    syncSelection();
}

void VisualToolsViewModel::refresh() {
    // Our own drag commits keep the exact in-memory vector/perspective state:
    // re-parsing the rounded tag text would make the handles drift mid-gesture.
    // Everything else (pos, rotation, scale, rect clip) is re-read so the
    // existing tools keep updating live while dragging.
    const bool liveDrag = dragging_;

    const auto res = video_vm_->scriptResolution();
    play_res_x_ = res.width();
    play_res_y_ = res.height();
    const auto *line = activeLine();
    const auto *style = activeStyle();
    has_active_line_ = line != nullptr;
    pos_x_ = pos_y_ = 0;
    clip_x1_ = clip_y1_ = 0;
    clip_x2_ = play_res_x_;
    clip_y2_ = play_res_y_;
    has_explicit_pos_ = has_rect_clip_ = has_explicit_move_ = has_explicit_org_ = false;
    rot_z_ = rot_x_ = rot_y_ = shear_x_ = shear_y_ = 0;
    scale_x_ = scale_y_ = 100;
    if (!liveDrag)
        vector_clip_ = {};
    if (line) {
        const auto &text = line->Text.get();
        if (!aegisub_qt::parsePos(text, &pos_x_, &pos_y_, &has_explicit_pos_)) {
            const auto [x, y] = aegisub_qt::defaultAnchorPos(*line, style, play_res_x_, play_res_y_);
            pos_x_ = x;
            pos_y_ = y;
        }
        aegisub_qt::parseRotationZ(text, style, &rot_z_);
        aegisub_qt::RotationXYZ rotation;
        aegisub_qt::parseRotationXY(text, style, &rotation);
        rot_x_ = rotation.x;
        rot_y_ = rotation.y;
        aegisub_qt::parseShear(text, &shear_x_, &shear_y_);
        aegisub_qt::parseScale(text, style, &scale_x_, &scale_y_);
        bool inverse;
        has_rect_clip_ = aegisub_qt::parseRectClip(text, &clip_x1_, &clip_y1_, &clip_x2_, &clip_y2_, &inverse);
        if (!liveDrag)
            aegisub_qt::parseVectorClip(text, &vector_clip_);
    }

    move_x1_ = org_x_ = pos_x_;
    move_y1_ = move_y2_ = org_y_ = pos_y_;
    // Preview inward near the right edge so both handles remain usable.
    const double previewOffset = std::min(80.0, play_res_x_ / 2.0);
    move_x2_ = pos_x_ + (pos_x_ + previewOffset <= play_res_x_ ? previewOffset : -previewOffset);
    if (line) {
        const auto &text = line->Text.get();
        has_explicit_move_ = aegisub_qt::parseMove(text, &move_x1_, &move_y1_, &move_x2_, &move_y2_);
        has_explicit_org_ = aegisub_qt::parseOrg(text, &org_x_, &org_y_);
    }

    const int layoutHeight = video_vm_->videoHeight() > 0 ? video_vm_->videoHeight() : play_res_y_;
    grid_z_scale_ = layoutHeight > 0 ? double(play_res_y_) / layoutHeight : 1.0;

    if (active_tool_ == Perspective && !liveDrag)
        refreshPerspective();
    emit visualStateChanged();
}

std::pair<aegisub_qt::Vec2, aegisub_qt::Vec2> VisualToolsViewModel::lineBaseExtents(
    const AssDialogue &line, const AssStyle *style) const {
    const std::string &text = line.Text.get();
    std::string drawing;
    int drawingScale = 0;
    extractDrawing(text, drawing, drawingScale);
    if (drawingScale > 0 && !drawing.empty()) {
        aegisub_qt::VectorClipPath path;
        aegisub_qt::parseDrawing(drawing, drawingScale, &path);
        if (!path.curves.empty()) {
            aegisub_qt::Vec2 min{1e30, 1e30}, max{-1e30, -1e30};
            for (const auto &curve : path.curves) {
                const aegisub_qt::Vec2 points[4] = {curve.p1, curve.p2, curve.p3, curve.p4};
                const int count = curve.type == aegisub_qt::VectorClipType::Point ? 1
                                : curve.type == aegisub_qt::VectorClipType::Line ? 2 : 4;
                for (int i = 0; i < count; ++i) {
                    min.x = std::min(min.x, points[i].x);
                    min.y = std::min(min.y, points[i].y);
                    max.x = std::max(max.x, points[i].x);
                    max.y = std::max(max.y, points[i].y);
                }
            }
            if (max.x > min.x || max.y > min.y)
                return {min, max};
        }
    }

    // The wx version measures with Automation4::CalculateTextExtents (GDI). The
    // Qt port uses the same font at the same point size via QFontMetricsF, so
    // the guide quad follows the style metrics instead of libass' shaping.
    QFont font;
    if (style)
        font.setFamily(QString::fromStdString(style->font));
    else
        font.setFamily(QStringLiteral("Arial"));
    font.setPointSizeF(style && style->fontsize > 0 ? style->fontsize : 20);
    font.setBold(style && style->bold);
    font.setItalic(style && style->italic);
    const QFontMetricsF metrics(font);

    std::string stripped;
    for (size_t i = 0; i < text.size();) {
        if (text[i] == '{') {
            const auto close = text.find('}', i + 1);
            if (close == std::string::npos)
                break;
            i = close + 1;
            continue;
        }
        stripped += text[i++];
    }
    std::vector<std::string> lines;
    std::string current;
    for (size_t i = 0; i < stripped.size(); ++i) {
        if (stripped[i] == '\\' && i + 1 < stripped.size()
            && (stripped[i + 1] == 'N' || stripped[i + 1] == 'n')) {
            lines.push_back(current);
            current.clear();
            ++i;
            continue;
        }
        current += stripped[i];
    }
    lines.push_back(current);

    double width = 0, height = 0;
    for (const auto &part : lines) {
        const QString string = QString::fromStdString(part);
        width = std::max(width, metrics.horizontalAdvance(string));
        height += metrics.height();
    }
    if (width <= 0)
        width = font.pointSizeF() > 0 ? font.pointSizeF() : 1;
    if (height <= 0)
        height = font.pointSizeF() > 0 ? font.pointSizeF() : 1;
    return {{0, 0}, {width, height}};
}

void VisualToolsViewModel::refreshPerspective() {
    perspective_ready_ = false;
    const auto *line = activeLine();
    if (!line)
        return;
    const auto *style = activeStyle();
    perspective_ = aegisub_qt::parsePerspectiveParams(line->Text.get(), style);
    perspective_.pos = {pos_x_, pos_y_};
    if (!perspective_.hasOrg)
        perspective_.org = perspective_.pos;
    perspective_context_ = {};
    perspective_context_.align = aegisub_qt::lineAlignment(line->Text.get(), style);
    const auto extents = lineBaseExtents(*line, style);
    perspective_context_.bboxMin = extents.first;
    perspective_context_.bboxMax = extents.second;
    const int layoutHeight = video_vm_->videoHeight() > 0 ? video_vm_->videoHeight() : play_res_y_;
    perspective_context_.screenZ = layoutHeight > 0
        ? 312.5 * play_res_y_ / layoutHeight : 312.5;
    if (style) {
        perspective_context_.styleScalex = style->scalex;
        perspective_context_.styleScaley = style->scaley;
        perspective_context_.styleAngle = style->angle;
        perspective_context_.styleOutline = style->outline_w;
        perspective_context_.styleShadow = style->shadow_w;
    }
    perspective_ready_ = aegisub_qt::perspectiveTextToQuad(
        perspective_, perspective_context_, perspective_quad_.data());
    const double bboxHeight = std::max(perspective_context_.bboxMax.y - perspective_context_.bboxMin.y, 1.0);
    perspective_grid_scale_ = bboxHeight / 20.0 / 4.0;
    if (!std::isfinite(perspective_grid_scale_) || perspective_grid_scale_ <= 0)
        perspective_grid_scale_ = 1;
}

void VisualToolsViewModel::onFileCommitted(int type, const AssDialogue *line) {
    // The grid sees core commits after us. Do not touch its old row pointers
    // on a structural commit; its modelReset will rebuild the overlay.
    if (type == AssFile::COMMIT_NEW || (type & (AssFile::COMMIT_DIAG_ADDREM | AssFile::COMMIT_ORDER)))
        return;
    if (!(type & (AssFile::COMMIT_DIAG_TEXT | AssFile::COMMIT_DIAG_META | AssFile::COMMIT_SCRIPTINFO | AssFile::COMMIT_STYLES)))
        return;
    if (!committing_)
        drag_commit_id_ = -1;
    if (line && line != activeLine() && !(type & (AssFile::COMMIT_SCRIPTINFO | AssFile::COMMIT_STYLES)))
        return;
    if (!committing_ && (type & (AssFile::COMMIT_SCRIPTINFO | AssFile::COMMIT_STYLES)))
        endDrag();
    if (type & AssFile::COMMIT_SCRIPTINFO)
        clearHoverCoord();
    refresh();
}

bool VisualToolsViewModel::beginDrag() {
    if (dragging_ || active_tool_ == Standard || !video_vm_->hasVideo() || !activeLine())
        return false;
    drag_targets_ = selectedTargets();
    if (drag_targets_.empty())
        return false;
    drag_perspective_ = perspective_;
    drag_commit_id_ = -1;
    dragging_ = true;
    return true;
}

std::string VisualToolsViewModel::displacePosition(const Target &target, std::string_view text,
                                                   double dx, double dy, bool translate) {
    auto result = target.hasMove
        ? aegisub_qt::setMoveTag(text, target.moveStart.x + dx, target.moveStart.y + dy,
                                target.moveEnd.x + (translate ? dx : 0),
                                target.moveEnd.y + (translate ? dy : 0))
        : aegisub_qt::setPosTag(text, target.position.x + dx, target.position.y + dy);
    if (translate && target.hasOrigin)
        result = aegisub_qt::setOrgTag(result, target.origin.x + dx, target.origin.y + dy);
    return result;
}

void VisualToolsViewModel::translateSelectionTo(double sx, double sy) {
    if (!activeLine() || !video_vm_->hasVideo() || !std::isfinite(sx) || !std::isfinite(sy))
        return;
    const double dx = sx - pos_x_, dy = sy - pos_y_;
    if (dx == 0 && dy == 0)
        return;
    commitBatch("position subtitle", false, [=](const Target &target, std::string_view text) {
        return displacePosition(target, text, dx, dy, true);
    });
}

void VisualToolsViewModel::updatePos(double dx, double dy, bool translate) {
    if (!dragging_ || active_tool_ != DragPos || !std::isfinite(dx) || !std::isfinite(dy))
        return;
    commitBatch("position subtitle", true, [=](const Target &target, std::string_view text) {
        return displacePosition(target, text, dx, dy, translate);
    });
}

void VisualToolsViewModel::updateMoveEndpoint(bool end, double dx, double dy) {
    if (!dragging_ || active_tool_ != Move || !std::isfinite(dx) || !std::isfinite(dy))
        return;
    commitBatch("move subtitle", true, [=](const Target &target, std::string_view text) {
        auto start = target.moveStart;
        auto finish = target.moveEnd;
        auto &point = end ? finish : start;
        point.x += dx;
        point.y += dy;
        return aegisub_qt::setMoveTag(text, start.x, start.y, finish.x, finish.y);
    });
}

void VisualToolsViewModel::updateOrigin(double dx, double dy) {
    if (!dragging_ || !std::isfinite(dx) || !std::isfinite(dy))
        return;
    const bool onlyExistingOrigins = active_tool_ == DragPos;
    commitBatch("move rotation origin", true, [=](const Target &target, std::string_view text) {
        if (onlyExistingOrigins && !target.hasOrigin)
            return std::string(text);
        return aegisub_qt::setOrgTag(text, target.origin.x + dx, target.origin.y + dy);
    });
}

void VisualToolsViewModel::updateRotationZ(double angleDeg) {
    if (dragging_ && active_tool_ == RotateZ && std::isfinite(angleDeg))
        commitBatch("rotate subtitle", true, [=](const Target &, std::string_view text) {
            return aegisub_qt::setRotationZTag(text, angleDeg);
        });
}

void VisualToolsViewModel::updateRotationXY(double frx, double fry) {
    if (dragging_ && active_tool_ == RotateXY && std::isfinite(frx) && std::isfinite(fry))
        commitBatch("rotate subtitle on X/Y", true, [=](const Target &, std::string_view text) {
            return aegisub_qt::setRotationXYTags(text, frx, fry);
        });
}

void VisualToolsViewModel::updateScale(double sx, double sy) {
    if (dragging_ && active_tool_ == Scale && std::isfinite(sx) && std::isfinite(sy))
        commitBatch("scale subtitle", true, [=](const Target &, std::string_view text) {
            return aegisub_qt::setScaleTags(text, sx, sy);
        });
}

void VisualToolsViewModel::updateRectClip(int x1, int y1, int x2, int y2) {
    if (dragging_ && active_tool_ == RectClip)
        commitBatch("set rectangular clip", true, [=](const Target &, std::string_view text) {
            return aegisub_qt::setRectClipTag(text, x1, y1, x2, y2,
                                            aegisub_qt::inverseClipPolarity(text, false));
        });
}

bool VisualToolsViewModel::moveVectorNode(int curve, int point, double sx, double sy) {
    if (!dragging_ || active_tool_ != VectorClip || !std::isfinite(sx) || !std::isfinite(sy))
        return false;
    if (curve < 0 || size_t(curve) >= vector_clip_.curves.size())
        return false;
    aegisub_qt::moveVectorClipPoint(vector_clip_, size_t(curve), point, {sx, sy});
    commitVectorClip("edit vector clip", true);
    return true;
}

bool VisualToolsViewModel::insertVectorNode(double sx, double sy) {
    if (active_tool_ != VectorClip || !std::isfinite(sx) || !std::isfinite(sy))
        return false;
    if (vector_clip_.curves.empty() || !activeLine())
        return false;
    if (!aegisub_qt::insertVectorClipPoint(vector_clip_, {sx, sy}))
        return false;
    commitVectorClip("insert control point", false);
    return true;
}

bool VisualToolsViewModel::deleteVectorNode(int curve, int point) {
    if (active_tool_ != VectorClip || !activeLine())
        return false;
    if (curve < 0 || size_t(curve) >= vector_clip_.curves.size())
        return false;
    if (!aegisub_qt::deleteVectorClipPoint(vector_clip_, size_t(curve), point))
        return false;
    commitVectorClip("delete control point", false);
    return true;
}

bool VisualToolsViewModel::convertVectorSegment(int curve) {
    if (active_tool_ != VectorClip || !activeLine())
        return false;
    if (curve < 0 || size_t(curve) >= vector_clip_.curves.size())
        return false;
    if (!aegisub_qt::convertVectorClipCurve(vector_clip_, size_t(curve)))
        return false;
    commitVectorClip("convert control point", false);
    return true;
}

int VisualToolsViewModel::closestVectorCurve(double sx, double sy) const {
    if (vector_clip_.curves.empty() || !std::isfinite(sx) || !std::isfinite(sy))
        return -1;
    size_t curve = vector_clip_.curves.size();
    aegisub_qt::closestVectorClipPoint(vector_clip_, {sx, sy}, &curve, nullptr, nullptr);
    return curve < vector_clip_.curves.size() ? int(curve) : -1;
}

bool VisualToolsViewModel::appendVectorNode(double sx, double sy, bool cubic) {
    if (active_tool_ != VectorClip || !activeLine())
        return false;
    if (!std::isfinite(sx) || !std::isfinite(sy))
        return false;
    aegisub_qt::VectorClipCurve curve;
    if (vector_clip_.curves.empty()) {
        curve.type = aegisub_qt::VectorClipType::Point;
        curve.p1 = {sx, sy};
    }
    else {
        const aegisub_qt::Vec2 start = vector_clip_.curves.back().endPoint();
        curve.type = cubic ? aegisub_qt::VectorClipType::Bicubic : aegisub_qt::VectorClipType::Line;
        curve.p1 = start;
        curve.p4 = {sx, sy};
        curve.p2 = cubic ? aegisub_qt::Vec2{start.x + (sx - start.x) / 3,
                                            start.y + (sy - start.y) / 3} : aegisub_qt::Vec2{};
        curve.p3 = cubic ? aegisub_qt::Vec2{start.x + 2 * (sx - start.x) / 3,
                                            start.y + 2 * (sy - start.y) / 3} : aegisub_qt::Vec2{};
        if (!cubic)
            curve.p2 = {sx, sy};
    }
    vector_clip_.curves.push_back(curve);
    vector_clip_.found = true;
    if (vector_clip_.scale < 1)
        vector_clip_.scale = 1;
    commitVectorClip("draw vector clip", false);
    return true;
}

bool VisualToolsViewModel::updatePerspectiveHandle(int index, double sx, double sy,
                                                   bool shift, bool ctrl, bool alt) {
    if (!dragging_ || active_tool_ != Perspective || !perspective_ready_)
        return false;
    if (!std::isfinite(sx) || !std::isfinite(sy) || index < 0 || index > 4)
        return false;
    auto *line = activeLine();
    if (!line)
        return false;

    const auto previous = perspective_quad_;
    auto quad = previous;
    if (index == 4) {
        const aegisub_qt::Vec2 midpoint{aegisub_qt::quadMidpointX(previous.data()),
                                        aegisub_qt::quadMidpointY(previous.data())};
        const aegisub_qt::Vec2 delta{sx - midpoint.x, sy - midpoint.y};
        for (auto &corner : quad) {
            corner.x += delta.x;
            corner.y += delta.y;
        }
    } else {
        quad[index] = {sx, sy};
        // Alt disables the perspective-axis snap (the wx tool's ctrl+alt path).
        if (shift && !alt) {
            // Snap to the quad's own perspective axes, as the wx tool does.
            const aegisub_qt::Vec2 start = previous[index];
            const aegisub_qt::Vec2 desired{sx, sy};
            aegisub_qt::Vec2 uv;
            aegisub_qt::Vec2 axisX, axisY, helper;
            if (!aegisub_qt::quadToUV(previous.data(), start, &uv)
                || !aegisub_qt::quadFromUV(previous.data(), {uv.x + 1, uv.y}, &helper)
                || !aegisub_qt::quadFromUV(previous.data(), {uv.x, uv.y + 1}, &axisY)) {
                return false;
            }
            axisX = unit({helper.x - start.x, helper.y - start.y});
            axisY = unit({axisY.x - start.x, axisY.y - start.y});
            const aegisub_qt::Vec2 delta{desired.x - start.x, desired.y - start.y};
            const auto project = [&](const aegisub_qt::Vec2 &axis) {
                const double amount = delta.x * axis.x + delta.y * axis.y;
                return aegisub_qt::Vec2{axis.x * amount, axis.y * amount};
            };
            const auto snapX = project(axisX);
            const auto snapY = project(axisY);
            const auto distance = [&](const aegisub_qt::Vec2 &value) {
                const double dx = value.x - delta.x, dy = value.y - delta.y;
                return dx * dx + dy * dy;
            };
            const auto snapped = distance(snapX) <= distance(snapY) ? snapX : snapY;
            quad[index] = {start.x + snapped.x, start.y + snapped.y};
        }
        if (ctrl) {
            // Mirror the dragged corner through the quad centre in UV space.
            aegisub_qt::Vec2 uv;
            if (!aegisub_qt::quadToUV(previous.data(), {sx, sy}, &uv))
                return false;
            const double relX = uv.x - 0.5, relY = uv.y - 0.5;
            const int flipIX = (index == 1 || index == 2) ? -1 : 1;
            const int flipIY = index >= 2 ? -1 : 1;
            for (int j = 0; j < 4; ++j) {
                const int flipJX = (j == 1 || j == 2) ? -1 : 1;
                const int flipJY = j >= 2 ? -1 : 1;
                aegisub_qt::Vec2 mapped;
                if (!aegisub_qt::quadFromUV(previous.data(),
                                            {0.5 + relX * flipIX * flipJX,
                                             0.5 + relY * flipIY * flipJY}, &mapped))
                    return false;
                quad[j] = mapped;
            }
        }
        else if (!aegisub_qt::quadIsConvex(quad.data()))
            return false;
    }

    const auto solution = aegisub_qt::perspectiveQuadToParams(quad.data(), perspective_context_);
    if (!solution.valid)
        return false;
    auto params = solution.params;
    const double scaleX = drag_perspective_.fscx != 0 ? params.fscx / drag_perspective_.fscx : 1;
    const double scaleY = drag_perspective_.fscy != 0 ? params.fscy / drag_perspective_.fscy : 1;
    params.outline = {drag_perspective_.outline.x * scaleX, drag_perspective_.outline.y * scaleY};
    params.shadow = {drag_perspective_.shadow.x * scaleX, drag_perspective_.shadow.y * scaleY};
    if (!std::isfinite(params.outline.x) || !std::isfinite(params.outline.y)
        || !std::isfinite(params.shadow.x) || !std::isfinite(params.shadow.y))
        return false;
    perspective_ = params;
    perspective_quad_ = quad;
    // Keep the properties the overlay reads for the guide grid in sync with the
    // solved transform; a later refresh() re-derives them from the tags.
    rot_x_ = perspective_.rotation.x;
    rot_y_ = perspective_.rotation.y;
    rot_z_ = perspective_.rotation.z;
    shear_x_ = perspective_.fax;
    shear_y_ = perspective_.fay;
    scale_x_ = perspective_.fscx;
    scale_y_ = perspective_.fscy;
    org_x_ = perspective_.org.x;
    org_y_ = perspective_.org.y;
    commitBatch("apply perspective", true, [this](const Target &target, std::string_view text) {
        auto context = perspective_context_;
        const auto *style = styleFor(*target.line);
        context.styleScalex = style ? style->scalex : 100.0;
        context.styleScaley = style ? style->scaley : 100.0;
        context.styleAngle = style ? style->angle : 0.0;
        context.styleOutline = style ? style->outline_w : 0.0;
        context.styleShadow = style ? style->shadow_w : 0.0;
        return aegisub_qt::setPerspectiveTags(text, perspective_, context);
    });
    emit visualStateChanged();
    return true;
}

void VisualToolsViewModel::endDrag() {
    if (!dragging_)
        return;
    dragging_ = false;
    drag_targets_.clear();
    drag_commit_id_ = -1;
    video_vm_->flushVisualSubtitleRefresh();
    // Re-read the committed (rounded) tags so the overlay matches the document.
    refresh();
    emit dragEnded();
}

void VisualToolsViewModel::clearRectClip() {
    endDrag();
    commitBatch("clear rectangular clip", false, [](const Target &, std::string_view text) {
        return aegisub_qt::removeRectClipTag(text, true);
    });
}

void VisualToolsViewModel::clearVectorClip() {
    endDrag();
    commitBatch("clear vector clip", false, [](const Target &, std::string_view text) {
        return aegisub_qt::removeVectorClip(text);
    });
}

void VisualToolsViewModel::toggleVectorClipInverse() {
    endDrag();
    auto *line = activeLine();
    if (!line)
        return;
    if (!vector_clip_.found) {
        // No vector clip yet: start from a full-frame rectangle so the toggle
        // produces something the user can edit.
        vector_clip_ = {};
        vector_clip_.found = true;
        vector_clip_.scale = 1;
        const double x1 = 0, y1 = 0, x2 = play_res_x_, y2 = play_res_y_;
        vector_clip_.curves = {
            {aegisub_qt::VectorClipType::Point, {x1, y1}, {}, {}, {}},
            {aegisub_qt::VectorClipType::Line, {x1, y1}, {x2, y1}, {}, {}},
            {aegisub_qt::VectorClipType::Line, {x2, y1}, {x2, y2}, {}, {}},
            {aegisub_qt::VectorClipType::Line, {x2, y2}, {x1, y2}, {}, {}},
            {aegisub_qt::VectorClipType::Line, {x1, y2}, {x1, y1}, {}, {}},
        };
    }
    commitBatch(vector_clip_.inverse ? "un-invert vector clip" : "invert vector clip", false,
                [this](const Target &, std::string_view text) {
        auto path = vector_clip_;
        path.inverse = !aegisub_qt::inverseClipPolarity(text, true);
        return aegisub_qt::setVectorClip(text, path);
    });
}

QVariantList VisualToolsViewModel::vectorClipPath() const {
    QVariantList list;
    int index = 0;
    for (const auto &curve : vector_clip_.curves)
        list.append(curveMap(curve, index++));
    return list;
}

QVariantList VisualToolsViewModel::vectorClipNodes() const {
    QVariantList list;
    for (size_t i = 0; i < vector_clip_.curves.size(); ++i) {
        const auto &curve = vector_clip_.curves[i];
        if (curve.type == aegisub_qt::VectorClipType::Point) {
            list.append(nodeMap(i, 0, curve.p1, 0));
        }
        else if (curve.type == aegisub_qt::VectorClipType::Line) {
            list.append(nodeMap(i, 1, curve.p2, 0));
        }
        else {
            list.append(nodeMap(i, 1, curve.p2, 1));
            list.append(nodeMap(i, 2, curve.p3, 1));
            list.append(nodeMap(i, 3, curve.p4, 0));
        }
    }
    return list;
}

QVariantList VisualToolsViewModel::perspectiveQuad() const {
    QVariantList list;
    if (!perspective_ready_)
        return list;
    for (const auto &corner : perspective_quad_)
        list.append(QPointF(corner.x, corner.y));
    return list;
}

void VisualToolsViewModel::commitVectorClip(const char *description, bool amend) {
    vector_clip_.found = true;
    commitBatch(description, amend, [this](const Target &, std::string_view text) {
        auto path = vector_clip_;
        path.inverse = aegisub_qt::inverseClipPolarity(text, true);
        return aegisub_qt::setVectorClip(text, path);
    });
}

void VisualToolsViewModel::commitBatch(const char *description, bool amend, const TextUpdate &update) {
    const auto immediateTargets = amend ? std::vector<Target>{} : selectedTargets();
    const auto &targets = amend ? drag_targets_ : immediateTargets;
    std::vector<std::pair<AssDialogue *, std::string>> changes;
    for (const auto &target : targets) {
        const auto &before = target.line->Text.get();
        auto after = update(target, before);
        if (before != after)
            changes.emplace_back(target.line, std::move(after));
    }
    if (changes.empty())
        return;
    for (auto &[line, text] : changes)
        line->Text = std::move(text);

    const QScopedValueRollback guard(committing_, true);
    const int id = aegisub_qt::commit(file_, description, AssFile::COMMIT_DIAG_TEXT,
                                      amend ? drag_commit_id_ : -1,
                                      changes.size() == 1 ? changes.front().first : nullptr);
    if (amend && dragging_)
        drag_commit_id_ = id;
    video_vm_->scheduleVisualSubtitleRefresh();
    if (!amend)
        video_vm_->flushVisualSubtitleRefresh();
}

void VisualToolsViewModel::setHoverCoord(double sx, double sy) {
    if (!std::isfinite(sx) || !std::isfinite(sy) || sx < 0 || sy < 0 || sx > play_res_x_ || sy > play_res_y_) {
        clearHoverCoord();
        return;
    }
    auto text = QStringLiteral("%1, %2").arg(std::llround(sx)).arg(std::llround(sy));
    if (hover_coord_text_ != text) {
        hover_coord_text_ = std::move(text);
        emit hoverCoordTextChanged();
    }
}

void VisualToolsViewModel::clearHoverCoord() {
    if (!hover_coord_text_.isEmpty()) {
        hover_coord_text_.clear();
        emit hoverCoordTextChanged();
    }
}
