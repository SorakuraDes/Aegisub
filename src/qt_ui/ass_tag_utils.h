#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class AssDialogue;
class AssStyle;

namespace aegisub_qt {

/// Plain 2D point in script coordinates. Deliberately not QPointF: the tag
/// utilities are shared with the standalone unit test, which does not need a
/// QGuiApplication.
struct Vec2 {
    double x = 0;
    double y = 0;
};

/// 3D rotation used by the Rotate XY and Perspective tools.
struct RotationXYZ {
    double x = 0; ///< \frx in degrees
    double y = 0; ///< \fry in degrees
    double z = 0; ///< \frz (or legacy \fr) in degrees
};

// Read a top-level pos, falling back to a move start. Coordinates are left
// unchanged when neither is found. Optional outputs may be null.
bool parsePos(std::string_view text, double* x, double* y, bool* explicitPos = nullptr);
// Read the first valid top-level move. Untimed moves report zero times (ms).
// On failure, outputs are unchanged. All output pointers may be null.
bool parseMove(std::string_view text, double* x1, double* y1, double* x2, double* y2,
               int* t1 = nullptr, int* t2 = nullptr);
bool parseOrg(std::string_view text, double* x, double* y);
// Prefer frz over the legacy fr alias, and fall back to the style or 0 degrees.
// Return whether an override or a style supplied the value.
bool parseRotationZ(std::string_view text, const AssStyle* style, double* angleDeg);
// Use the style or 100% for each missing axis; return whether any override or style was found.
bool parseScale(std::string_view text, const AssStyle* style, double* x, double* y);
// Read the last valid top-level rectangular clip, ignoring vectors and iclip.
bool parseRectClip(std::string_view text, int* x1, int* y1, int* x2, int* y2,
                   bool* inverse = nullptr);
bool inverseClipPolarity(std::string_view text, bool vector);

// --- Stage 22: 3D rotation (Rotate XY) ---------------------------------------
// Read the first top-level \frx and \fry; \frz/\fr fall back to the style, and
// the X/Y components default to 0. Return whether any tag or the style supplied
// a value.
bool parseRotationXY(std::string_view text, const AssStyle* style, RotationXYZ* rotation);
// Read the first top-level \fax/\fay (shear), defaulting to 0. Returns whether
// an override was present.
bool parseShear(std::string_view text, double* fax, double* fay);
// Write \frx and \fry, normalized to [-180, 180] with at most one decimal.
// Both tags are always emitted and duplicates removed; \frz is untouched.
std::string setRotationXYTags(std::string_view text, double frx, double fry);

// --- Stage 22: vector clips (Vector Clip) -----------------------------------
// The ASS vector drawing grammar shared with src/spline.h. Coordinates are in
// script space; `scale` is the `\clip(<scale>,...)` power-of-two prefix.
enum class VectorClipType { Point = 0, Line = 1, Bicubic = 2 };

struct VectorClipCurve {
    VectorClipType type = VectorClipType::Point;
    Vec2 p1, p2, p3, p4;

    Vec2 endPoint() const;
    Vec2& endPointRef();
};

struct VectorClipPath {
    int scale = 1;          ///< 1 means the optional scale prefix is absent
    bool inverse = false;   ///< \iclip instead of \clip
    bool found = false;     ///< a vector clip tag existed on the line
    std::vector<VectorClipCurve> curves;

    bool empty() const { return curves.empty(); }
};

// Parse the first top-level vector \clip/\iclip. Rectangular clips are ignored
// and leave `path` untouched (returns false).
bool parseVectorClip(std::string_view text, VectorClipPath* path);
// Decode a bare ASS drawing (`m/l/b` commands, e.g. the text after \p<scale>).
void parseDrawing(std::string_view drawing, int scale, VectorClipPath* path);
// Replace the first vector clip in place (or insert one when absent), keeping
// rectangular clips and every other tag byte-for-byte. Serialization matches
// Spline::EncodeToAss: "m/l/b" runs with two-decimal trimmed coordinates.
std::string setVectorClip(std::string_view text, const VectorClipPath& path);
// Remove vector \clip/\iclip tags. Rectangular clips are never touched.
std::string removeVectorClip(std::string_view text);

// Spline editing mirrored from src/spline.cpp and visual_tool_vector_clip.cpp.
void moveVectorClipPoint(VectorClipPath& path, size_t curve, int point, const Vec2& pos);
// Insert a node by splitting the curve (or the implicit closing line) closest
// to `reference`. Returns false when the path is empty or the closest element
// is the start point.
bool insertVectorClipPoint(VectorClipPath& path, const Vec2& reference);
// Delete a node, matching the vector clip tool's "remove" subtool.
bool deleteVectorClipPoint(VectorClipPath& path, size_t curve, int point);
// Convert a line to a bicubic curve and back.
bool convertVectorClipCurve(VectorClipPath& path, size_t curve);
// Closest parametric point on the closed path. `curve` is `size()` when the
// closest point lies on the implicit closing segment.
void closestVectorClipPoint(const VectorClipPath& path, const Vec2& reference,
                            size_t* curve, double* t, Vec2* point);

// --- Stage 22: perspective (Perspective) ------------------------------------
// The tag-derived transform of a line, as read by VisualToolPerspective.
struct PerspectiveParams {
    RotationXYZ rotation;             ///< \frx/\fry/\frz (degrees)
    double fax = 0, fay = 0;          ///< shear
    double fscx = 100, fscy = 100;    ///< scale percentages
    Vec2 pos;                         ///< \pos or the alignment/margin anchor
    Vec2 org;                         ///< \org (equals pos when absent)
    bool hasOrg = false;
    Vec2 outline;
    Vec2 shadow;
};

/// Inputs the projection needs beyond the tags themselves.
struct PerspectiveContext {
    Vec2 bboxMin{0, 0};   ///< untransformed text extents, like GetLineBaseExtents
    Vec2 bboxMax{1, 1};
    int align = 2;        ///< ASS alignment including \an/\a overrides
    double screenZ = 312.5;
    double styleScalex = 100;
    double styleScaley = 100;
    double styleAngle = 0;
    double styleOutline = 0;
    double styleShadow = 0;
};

// Read rotation/shear/scale/org and alignment. `pos` is left zero so the caller
// can reuse the alignment/margin anchor it already knows.
PerspectiveParams parsePerspectiveParams(std::string_view text, const AssStyle* style);
// Text -> projected quad, copied from VisualToolPerspective::TextToPersp.
bool perspectiveTextToQuad(const PerspectiveParams& params, const PerspectiveContext& context,
                           Vec2 quad[4]);
/// Quad -> tags, copied from VisualToolPerspective::InnerToText (org mode center).
struct PerspectiveSolution {
    bool valid = false;
    PerspectiveParams params;
};
PerspectiveSolution perspectiveQuadToParams(const Vec2 quad[4], const PerspectiveContext& context);
// Write the perspective tag group: \pos \org \frx \fry \frz \fax \fay
// \fscx \fscy. Values equal to the style default are removed like
// WrapSetOverride does; out-of-range or nonfinite values leave the text alone.
std::string setPerspectiveTags(std::string_view text, const PerspectiveParams& params,
                               const PerspectiveContext& context, bool* changed = nullptr);

// Compute the alignment used for positioning, including \an / \a overrides.
int lineAlignment(std::string_view text, const AssStyle* style);

// --- shared arithmetic helpers ---------------------------------------------
double quadMidpointX(const Vec2 quad[4]);
double quadMidpointY(const Vec2 quad[4]);
/// Map a point into the [0,1]x[0,1] coordinate system of a quad.
bool quadToUV(const Vec2 quad[4], const Vec2& point, Vec2* uv);
/// Map quad-relative coordinates back to script coordinates.
bool quadFromUV(const Vec2 quad[4], const Vec2& uv, Vec2* point);
/// Convexity test used by the perspective tool: the diagonals must cross inside
/// the quad. Degenerate quads report false.
bool quadIsConvex(const Vec2 quad[4]);

// Set a static position, removing competing top-level pos/move tags.
// Nonfinite coordinates leave the text unchanged.
std::string setPosTag(std::string_view text, double x, double y);
std::string setOrgTag(std::string_view text, double x, double y);
// Update an existing move or convert the first position in place, removing competitors.
// The first valid existing move supplies its original optional times.
std::string setMoveTag(std::string_view text, double x1, double y1, double x2, double y2);
// Normalize to [-180, 180] degrees and write a canonical frz tag.
std::string setRotationZTag(std::string_view text, double angleDeg);
// Clamp both scale percentages to at least 1.
std::string setScaleTags(std::string_view text, double x, double y);
// Replace existing ordinary rectangles; never edit vector or inverse clips.
// Do not add a rectangle when only a vector or inverse clip is present.
// Supplying the polarity allows editing inverse rectangles and creating a
// rectangle on a line with a vector clip. The two clip shapes stay independent.
std::string setRectClipTag(std::string_view text, int x1, int y1, int x2, int y2,
                           std::optional<bool> inverse = std::nullopt);
std::string removeRectClipTag(std::string_view text, bool includeInverse = false);

// Scale positions, moves, origins, rectangular clips, and absolute font sizes
// in place, including tags in transforms. Vector clips and move times are kept.
std::string resampleLineTags(std::string_view text, double scaleX, double scaleY);

// wx visual-tool anchor: explicit pos, then move start, then alignment/margins.
std::pair<double, double> defaultAnchorPos(const AssDialogue& line, const AssStyle* style,
                                           int scriptWidth, int scriptHeight);

} // namespace aegisub_qt
