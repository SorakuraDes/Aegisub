#include "ass_tag_utils.h"

#include "../ass_dialogue.h"
#include "../ass_style.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <vector>

namespace aegisub_qt {
namespace {

constexpr std::string_view whitespace = " \t\r\n\f\v";

std::string_view trim(std::string_view text) {
    const auto first = text.find_first_not_of(whitespace);
    if (first == text.npos) return {};
    return text.substr(first, text.find_last_not_of(whitespace) - first + 1);
}

struct Tag {
    std::string_view name;
    std::string_view args;
    size_t begin, end;
    size_t blockBegin, blockEnd;
    bool parenthesized;
};

bool isLetter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

template<class Visit>
void scanTagRange(std::string_view text, size_t begin, size_t limit, size_t block, size_t close,
                  unsigned transformDepth, Visit& visit) {
    const auto contents = text.substr(0, limit);
    while ((begin = contents.find('\\', begin)) != text.npos) {
        const auto name = contents.find_first_not_of(whitespace, begin + 1);
        if (name == text.npos) break;
        auto nameEnd = name;
        while (nameEnd < limit && isLetter(text[nameEnd])) ++nameEnd;
        const auto tagName = text.substr(name, nameEnd - name);
        const auto separator = contents.find_first_of("(\\", nameEnd);
        if (separator != text.npos && text[separator] == '(') {
            size_t depth = 1, end = separator + 1;
            for (; end < limit && depth; ++end) {
                if (text[end] == '(') ++depth;
                else if (text[end] == ')') --depth;
            }
            if (!depth && trim(text.substr(nameEnd, separator - nameEnd)).empty()) {
                visit(Tag{tagName, text.substr(separator + 1, end - separator - 2),
                          begin, end, block, close, true});
                if (tagName == "t" && transformDepth)
                    scanTagRange(text, separator + 1, end - 1, block, close, transformDepth - 1, visit);
            }
            begin = end;
        }
        else {
            const auto end = separator == text.npos ? limit : separator;
            visit(Tag{tagName, text.substr(nameEnd, end - nameEnd), begin, end, block, close, false});
            begin = end;
        }
    }
}

template<class Visit>
void scanTags(std::string_view text, Visit visit, unsigned transformDepth = 0) {
    for (size_t block = 0; (block = text.find('{', block)) != text.npos;) {
        const auto close = text.find('}', block + 1);
        if (close == text.npos) break;
        scanTagRange(text, block + 1, close, block, close, transformDepth, visit);
        block = close + 1;
    }
}

template<class T>
bool parseNumber(std::string_view arg, T& value, bool consumeAll = true, size_t* consumed = nullptr) {
    const auto original = arg;
    arg = trim(arg);
    if (!arg.empty() && arg.front() == '+') {
        arg.remove_prefix(1);
        if (!arg.empty() && arg.front() == '-') return false;
    }
    if (arg.empty()) return false;
    const auto end = arg.data() + arg.size();
    const auto result = std::from_chars(arg.data(), end, value);
    if (result.ec != std::errc{} || (consumeAll && result.ptr != end)) return false;
    if constexpr (std::is_floating_point_v<T>) {
        if (!std::isfinite(value)) return false;
    }
    if (consumed) *consumed = result.ptr - original.data();
    return true;
}

template<class T, size_t N>
bool parseArgs(const Tag& tag, std::array<T, N>& values) {
    if (!tag.parenthesized) return false;
    auto args = tag.args;
    for (size_t i = 0; i < N; ++i) {
        const auto comma = args.find(',');
        if ((comma == args.npos) != (i == N - 1)) return false;
        if (!parseNumber(args.substr(0, comma), values[i])) return false;
        if (comma != args.npos) args.remove_prefix(comma + 1);
    }
    return true;
}

struct MoveArgs {
    std::array<double, 4> points;
    int t1 = 0, t2 = 0;
    std::string_view timing;
};

bool readMoveArgs(const Tag& tag, MoveArgs& move) {
    if (tag.name != "move" || !tag.parenthesized) return false;
    MoveArgs candidate;
    auto args = tag.args;
    for (size_t i = 0; i < candidate.points.size(); ++i) {
        const auto comma = args.find(',');
        if (!parseNumber(args.substr(0, comma), candidate.points[i])) return false;
        if (comma == args.npos) {
            if (i + 1 != candidate.points.size()) return false;
            move = candidate;
            return true;
        }
        if (i + 1 == candidate.points.size()) candidate.timing = args.substr(comma);
        args.remove_prefix(comma + 1);
    }
    const auto comma = args.find(',');
    if (comma == args.npos || !parseNumber(args.substr(0, comma), candidate.t1) ||
        !parseNumber(args.substr(comma + 1), candidate.t2)) return false;
    move = candidate;
    return true;
}

bool rotationZTag(const Tag& tag) {
    return tag.name == "frz" || tag.name == "fr";
}

bool readScalar(const Tag& tag, double& value, size_t* consumed = nullptr) {
    double candidate;
    if (tag.parenthesized || !parseNumber(tag.args, candidate, false, consumed)) return false;
    value = candidate;
    return true;
}

bool clipTag(const Tag& tag) {
    return tag.parenthesized && (tag.name == "clip" || tag.name == "iclip");
}

bool vectorClip(const Tag& tag) {
    // libass treats one or two arguments as a drawing (optionally scaled).
    const auto comma = tag.args.find(',');
    return comma == tag.args.npos || tag.args.find(',', comma + 1) == tag.args.npos;
}

struct Edit {
    Tag tag;
    std::string replacement;
};

std::string applyEdits(std::string_view text, const std::vector<Edit>& edits) {
    std::string result;
    size_t cursor = 0;
    for (size_t i = 0; i < edits.size();) {
        const auto block = edits[i].tag.blockBegin;
        const auto close = edits[i].tag.blockEnd;
        result += text.substr(cursor, block - cursor);
        auto inside = block + 1;
        const auto before = result.size();
        result += '{';
        do {
            const auto& edit = edits[i++];
            result += text.substr(inside, edit.tag.begin - inside);
            result += edit.replacement;
            inside = edit.tag.end;
        } while (i < edits.size() && edits[i].tag.blockBegin == block);
        result += text.substr(inside, close - inside);
        if (result.size() == before + 1) result.pop_back();
        else result += '}';
        cursor = close + 1;
    }
    result += text.substr(cursor);
    return result;
}

std::string insertLeadingTag(std::string text, const std::string& tag) {
    if (!text.empty() && text.front() == '{') {
        const auto close = text.find('}');
        if (close != std::string::npos) {
            const auto contents = trim(std::string_view(text).substr(1, close - 1));
            if (contents.empty() || contents.front() == '\\') {
                text.insert(1, tag);
                return text;
            }
        }
    }
    return '{' + tag + '}' + text;
}

std::string formatCoord(double value) {
    // Fixed notation keeps the ASS tag locale-independent and free of exponents.
    // This buffer also fits the shortest fixed spelling of any finite double.
    char buffer[384];
    const auto result = std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::fixed, 1);
    std::string text(buffer, result.ptr);
    if (text.size() >= 2 && text.compare(text.size() - 2, 2, ".0") == 0)
        text.resize(text.size() - 2);
    return text == "-0" ? "0" : text;
}

Tag scalarEditRange(Tag tag) {
    if (tag.parenthesized) return tag;
    double value;
    size_t consumed = 0;
    readScalar(tag, value, &consumed);
    // Bare scalar tags may be followed by override-block comments or spaces.
    tag.end = tag.end - tag.args.size() + consumed;
    return tag;
}

std::vector<Edit> rectEdits(std::string_view text, bool includeInverse, bool* hasVector = nullptr) {
    std::vector<Edit> edits;
    scanTags(text, [&](const Tag& tag) {
        if (!clipTag(tag)) return;
        std::array<int, 4> rect;
        if ((includeInverse || tag.name == "clip") && parseArgs(tag, rect)) edits.push_back({tag, {}});
        else if (hasVector && (tag.name == "iclip" || vectorClip(tag))) *hasVector = true;
    });
    return edits;
}

/// Fixed-point spelling with trailing zeros removed, mirroring the wx frontend's
/// float_to_string() so generated tags match the original tools.
std::string formatDecimal(double value, int precision) {
    if (!std::isfinite(value)) return "0";
    char buffer[384];
    const auto result = std::to_chars(buffer, buffer + sizeof buffer, value,
                                      std::chars_format::fixed, precision);
    std::string text(buffer, result.ptr);
    const auto dot = text.find('.');
    if (dot != std::string::npos) {
        auto end = text.find_last_not_of('0');
        if (end != dot) ++end;
        text.erase(end);
    }
    return text == "-0" ? std::string("0") : text;
}

struct ScalarWrite {
    std::string_view name;
    std::string replacement;
};

/// Write or remove a set of bare scalar tags in one pass. The first occurrence
/// of each name is replaced (an empty replacement removes it), later duplicates
/// are dropped, and names that did not exist are inserted in a leading block.
std::string writeScalarTags(std::string_view text, const std::vector<ScalarWrite>& writes) {
    std::vector<char> written(writes.size(), 0);
    std::vector<Edit> edits;
    scanTags(text, [&](const Tag& tag) {
        if (tag.parenthesized) return;
        for (size_t i = 0; i < writes.size(); ++i) {
            if (writes[i].name != tag.name) continue;
            edits.push_back({scalarEditRange(tag), written[i] ? std::string{} : writes[i].replacement});
            written[i] = 1;
            return;
        }
    });
    std::string missing;
    for (size_t i = 0; i < writes.size(); ++i)
        if (!written[i]) missing += writes[i].replacement;
    auto result = applyEdits(text, edits);
    if (!missing.empty()) result = insertLeadingTag(std::move(result), missing);
    return result;
}

/// Replace the first parenthesised two-argument tag in place, or add it.
std::string writePairTag(std::string_view text, std::string_view name, const std::string& replacement) {
    bool written = false;
    std::vector<Edit> edits;
    scanTags(text, [&](const Tag& tag) {
        if (tag.name != name || !tag.parenthesized) return;
        std::array<double, 2> point;
        if (!parseArgs(tag, point)) return;
        edits.push_back({tag, written ? std::string{} : replacement});
        written = true;
    });
    auto result = applyEdits(text, edits);
    if (!written) result = insertLeadingTag(std::move(result), replacement);
    return result;
}

// --- shared vector arithmetic ----------------------------------------------

Vec2 operator+(const Vec2& a, const Vec2& b) { return {a.x + b.x, a.y + b.y}; }
Vec2 operator-(const Vec2& a, const Vec2& b) { return {a.x - b.x, a.y - b.y}; }
Vec2 operator*(const Vec2& a, double s) { return {a.x * s, a.y * s}; }
Vec2 operator*(double s, const Vec2& a) { return {a.x * s, a.y * s}; }
Vec2 operator/(const Vec2& a, double s) { return {a.x / s, a.y / s}; }
double dot(const Vec2& a, const Vec2& b) { return a.x * b.x + a.y * b.y; }
double squareLength(const Vec2& a) { return dot(a, a); }

struct Vec3 {
    double x = 0, y = 0, z = 0;
};

Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(const Vec3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }

Vec3 rotateX(const Vec3& v, double angle) {
    return {v.x, v.y * std::cos(angle) - v.z * std::sin(angle),
            v.y * std::sin(angle) + v.z * std::cos(angle)};
}
Vec3 rotateY(const Vec3& v, double angle) {
    return {v.x * std::cos(angle) - v.z * std::sin(angle), v.y,
            v.x * std::sin(angle) + v.z * std::cos(angle)};
}
Vec3 rotateZ(const Vec3& v, double angle) {
    return {v.x * std::cos(angle) - v.y * std::sin(angle),
            v.x * std::sin(angle) + v.y * std::cos(angle), v.z};
}
Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

/// Pivoting 2x2 solve, as in src/visual_tool_perspective.cpp. Returns false when
/// the system is singular instead of producing infinities.
bool solve2x2(double a11, double a12, double a21, double a22, double b1, double b2,
              double& x1, double& x2) {
    if (std::abs(a11) < std::abs(a21)) {
        std::swap(b1, b2);
        std::swap(a11, a21);
        std::swap(a12, a22);
    }
    if (a11 == 0 || !std::isfinite(a11)) return false;
    a21 = a21 / a11;
    a22 = a22 - a21 * a12;
    if (a22 == 0 || !std::isfinite(a22)) return false;
    const double z1 = b1;
    const double z2 = b2 - a21 * z1;
    x2 = z2 / a22;
    x1 = (z1 - a12 * x2) / a11;
    return std::isfinite(x1) && std::isfinite(x2);
}

Vec2 quadMidpoint(const Vec2 quad[4]) {
    const Vec2 diag1 = quad[2] - quad[0];
    const Vec2 diag2 = quad[1] - quad[3];
    const Vec2 b = quad[3] - quad[0];
    double la1 = 0.5, la2 = 0.5;
    if (solve2x2(diag1.x, diag2.x, diag1.y, diag2.y, b.x, b.y, la1, la2))
        return quad[0] + diag1 * la1;
    return (quad[0] + quad[1] + quad[2] + quad[3]) / 4;
}

} // namespace

bool parsePos(std::string_view text, double* x, double* y, bool* explicitPos) {
    std::array<double, 2> pos{};
    bool hasPos = false, hasMove = false;
    scanTags(text, [&](const Tag& tag) {
        if (hasPos) return;
        if (tag.name == "pos") {
            std::array<double, 2> candidate;
            if (parseArgs(tag, candidate)) {
                pos = candidate;
                hasPos = true;
            }
        }
        else if (!hasMove) {
            MoveArgs move;
            if (readMoveArgs(tag, move)) {
                pos = {move.points[0], move.points[1]};
                hasMove = true;
            }
        }
    });
    if (explicitPos) *explicitPos = hasPos;
    if (!hasPos && !hasMove) return false;
    if (x) *x = pos[0];
    if (y) *y = pos[1];
    return true;
}

bool parseMove(std::string_view text, double* x1, double* y1, double* x2, double* y2,
               int* t1, int* t2) {
    MoveArgs move;
    bool found = false;
    scanTags(text, [&](const Tag& tag) {
        if (!found) found = readMoveArgs(tag, move);
    });
    if (!found) return false;
    if (x1) *x1 = move.points[0];
    if (y1) *y1 = move.points[1];
    if (x2) *x2 = move.points[2];
    if (y2) *y2 = move.points[3];
    if (t1) *t1 = move.t1;
    if (t2) *t2 = move.t2;
    return true;
}

bool parseOrg(std::string_view text, double* x, double* y) {
    bool found = false;
    scanTags(text, [&](const Tag& tag) {
        std::array<double, 2> org;
        if (found || tag.name != "org" || !parseArgs(tag, org)) return;
        if (x) *x = org[0];
        if (y) *y = org[1];
        found = true;
    });
    return found;
}

bool parseRotationZ(std::string_view text, const AssStyle* style, double* angleDeg) {
    double angle = style ? style->angle : 0.0;
    bool hasFrz = false, hasFr = false;
    scanTags(text, [&](const Tag& tag) {
        if (hasFrz) return;
        if (tag.name == "frz") hasFrz = readScalar(tag, angle);
        else if (tag.name == "fr" && !hasFr) hasFr = readScalar(tag, angle);
    });
    if (angleDeg) *angleDeg = angle;
    return hasFrz || hasFr || style;
}

bool parseScale(std::string_view text, const AssStyle* style, double* x, double* y) {
    double scaleX = style ? style->scalex : 100.0;
    double scaleY = style ? style->scaley : 100.0;
    bool hasX = false, hasY = false;
    scanTags(text, [&](const Tag& tag) {
        if (tag.name == "fscx" && !hasX) hasX = readScalar(tag, scaleX);
        else if (tag.name == "fscy" && !hasY) hasY = readScalar(tag, scaleY);
    });
    if (x) *x = scaleX;
    if (y) *y = scaleY;
    return hasX || hasY || style;
}

bool parseRectClip(std::string_view text, int* x1, int* y1, int* x2, int* y2, bool* inverse) {
    bool found = false;
    scanTags(text, [&](const Tag& tag) {
        std::array<int, 4> rect;
        if (!clipTag(tag) || (!inverse && tag.name == "iclip") || !parseArgs(tag, rect)) return;
        if (inverse) *inverse = tag.name == "iclip";
        if (x1) *x1 = rect[0];
        if (y1) *y1 = rect[1];
        if (x2) *x2 = rect[2];
        if (y2) *y2 = rect[3];
        found = true;
    });
    return found;
}

bool inverseClipPolarity(std::string_view text, bool vector) {
    std::optional<bool> matching;
    bool fallback = false;
    scanTags(text, [&](const Tag& tag) {
        if (!clipTag(tag)) return;
        const bool inverse = tag.name == "iclip";
        fallback |= inverse;
        if (vectorClip(tag) == vector) matching = inverse;
    });
    return matching.value_or(fallback);
}

std::string setOrgTag(std::string_view text, double x, double y) {
    if (!std::isfinite(x) || !std::isfinite(y)) return std::string(text);
    return writePairTag(text, "org", "\\org(" + formatCoord(x) + ',' + formatCoord(y) + ')');
}

std::string setPosTag(std::string_view text, double x, double y) {
    if (!std::isfinite(x) || !std::isfinite(y)) return std::string(text);
    std::vector<Edit> edits;
    scanTags(text, [&](const Tag& tag) {
        if (tag.parenthesized && (tag.name == "pos" || tag.name == "move"))
            edits.push_back({tag, {}});
    });
    const auto position = "\\pos(" + formatCoord(x) + ',' + formatCoord(y) + ')';
    for (auto& edit : edits) {
        if (edit.tag.blockBegin == 0 && edit.tag.name == "pos") {
            edit.replacement = position;
            return applyEdits(text, edits);
        }
    }
    return insertLeadingTag(applyEdits(text, edits), position);
}

std::string setMoveTag(std::string_view text, double x1, double y1, double x2, double y2) {
    if (!std::isfinite(x1) || !std::isfinite(y1) || !std::isfinite(x2) || !std::isfinite(y2))
        return std::string(text);
    std::vector<Edit> edits;
    auto firstPos = text.npos, firstMove = text.npos;
    MoveArgs move;
    scanTags(text, [&](const Tag& tag) {
        if (!tag.parenthesized || (tag.name != "pos" && tag.name != "move")) return;
        if (tag.name == "pos" && firstPos == text.npos) firstPos = edits.size();
        if (firstMove == text.npos && readMoveArgs(tag, move)) firstMove = edits.size();
        edits.push_back({tag, {}});
    });
    auto replacement = "\\move(" + formatCoord(x1) + ',' + formatCoord(y1) + ',' +
                       formatCoord(x2) + ',' + formatCoord(y2);
    replacement += move.timing;
    replacement += ')';
    const auto index = firstMove != text.npos ? firstMove : firstPos;
    if (index == text.npos) {
        if (edits.empty()) return insertLeadingTag(std::string(text), replacement);
        edits.front().replacement = std::move(replacement);
    }
    else edits[index].replacement = std::move(replacement);
    return applyEdits(text, edits);
}

std::string setRotationZTag(std::string_view text, double angleDeg) {
    if (!std::isfinite(angleDeg)) return std::string(text);
    angleDeg = std::fmod(angleDeg, 360.0);
    if (angleDeg > 180.0) angleDeg -= 360.0;
    else if (angleDeg < -180.0) angleDeg += 360.0;
    const auto replacement = "\\frz" + formatCoord(angleDeg);
    std::vector<Edit> edits;
    scanTags(text, [&](const Tag& tag) {
        if (rotationZTag(tag)) edits.push_back({scalarEditRange(tag), edits.empty() ? replacement : std::string{}});
    });
    if (edits.empty()) return insertLeadingTag(std::string(text), replacement);
    return applyEdits(text, edits);
}

std::string setScaleTags(std::string_view text, double x, double y) {
    if (!std::isfinite(x) || !std::isfinite(y)) return std::string(text);
    const auto xTag = "\\fscx" + formatCoord(x < 1.0 ? 1.0 : x);
    const auto yTag = "\\fscy" + formatCoord(y < 1.0 ? 1.0 : y);
    std::vector<Edit> edits;
    bool hasX = false, hasY = false;
    scanTags(text, [&](const Tag& tag) {
        if (tag.name == "fscx") {
            edits.push_back({scalarEditRange(tag), hasX ? std::string{} : xTag});
            hasX = true;
        }
        else if (tag.name == "fscy") {
            edits.push_back({scalarEditRange(tag), hasY ? std::string{} : yTag});
            hasY = true;
        }
    });
    auto result = applyEdits(text, edits);
    if (hasX && hasY) return result;
    return insertLeadingTag(std::move(result), (hasX ? std::string{} : xTag) + (hasY ? std::string{} : yTag));
}

std::string setRectClipTag(std::string_view text, int x1, int y1, int x2, int y2, std::optional<bool> inverse) {
    bool hasVector = false;
    auto edits = rectEdits(text, inverse.has_value(), &hasVector);
    if (!inverse && edits.empty() && hasVector) return std::string(text);
    if (x1 > x2) std::swap(x1, x2);
    if (y1 > y2) std::swap(y1, y2);
    const auto tag = std::string(inverse.value_or(false) ? "\\iclip(" : "\\clip(") + std::to_string(x1) + ',' + std::to_string(y1) + ',' +
                     std::to_string(x2) + ',' + std::to_string(y2) + ')';
    if (edits.empty()) return insertLeadingTag(std::string(text), tag);
    edits.back().replacement = tag;
    return applyEdits(text, edits);
}

std::string removeRectClipTag(std::string_view text, bool includeInverse) {
    return applyEdits(text, rectEdits(text, includeInverse));
}

std::string resampleLineTags(std::string_view text, double scaleX, double scaleY) {
    if (!std::isfinite(scaleX) || !std::isfinite(scaleY) || scaleX <= 0 || scaleY <= 0 ||
        (scaleX == 1 && scaleY == 1)) return std::string(text);

    // Fixed notation is understood by libass and avoids binary floating-point noise.
    const auto format = [](double value) {
        char buffer[384];
        const auto result = std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::fixed, 6);
        auto end = result.ptr;
        while (end[-1] == '0') --end;
        if (end[-1] == '.') --end;
        std::string number(buffer, end);
        return number == "-0" ? std::string("0") : number;
    };

    std::vector<Edit> edits;
    scanTags(text, [&](Tag tag) {
        if (tag.name == "fs" && scaleY != 1 && !tag.parenthesized) {
            const auto numberStart = tag.args.find_first_not_of(whitespace);
            if (numberStart == tag.args.npos || tag.args[numberStart] == '+' || tag.args[numberStart] == '-') return;
            double size;
            size_t consumed;
            if (!readScalar(tag, size, &consumed) || !std::isfinite(size * scaleY)) return;
            if (consumed < tag.args.size() && whitespace.find(tag.args[consumed]) == whitespace.npos) return;
            const auto argStart = tag.end - tag.args.size();
            tag.begin = argStart + numberStart;
            tag.end = argStart + consumed;
            edits.push_back({tag, format(size * scaleY)});
            return;
        }

        std::array<double, 4> coords;
        size_t count;
        const bool rect = clipTag(tag);
        std::string_view timing;
        if (rect) {
            std::array<int, 4> clip;
            if (!parseArgs(tag, clip)) return;
            std::copy(clip.begin(), clip.end(), coords.begin());
            count = clip.size();
        }
        else if (tag.name == "pos" || tag.name == "org") {
            std::array<double, 2> point;
            if (!parseArgs(tag, point)) return;
            std::copy(point.begin(), point.end(), coords.begin());
            count = point.size();
        }
        else if (tag.name == "move") {
            MoveArgs move;
            if (!readMoveArgs(tag, move)) return;
            coords = move.points;
            count = coords.size();
            timing = move.timing;
        }
        else return;

        std::string replacement = "\\";
        replacement += tag.name;
        replacement += '(';
        for (size_t i = 0; i < count; ++i) {
            const double value = coords[i] * (i % 2 == 0 ? scaleX : scaleY);
            if (!std::isfinite(value)) return;
            if (i) replacement += ',';
            if (rect) {
                const auto rounded = std::clamp(std::round(value), double(std::numeric_limits<int>::min()),
                                                double(std::numeric_limits<int>::max()));
                replacement += std::to_string(static_cast<int>(rounded));
            }
            else replacement += format(value);
        }
        replacement += timing;
        replacement += ')';
        edits.push_back({tag, std::move(replacement)});
    }, 16); // bound recursion for malformed or excessively nested transforms
    return applyEdits(text, edits);
}

std::pair<double, double> defaultAnchorPos(const AssDialogue& line, const AssStyle* style,
                                           int scriptWidth, int scriptHeight) {
    const std::string_view text = line.Text.get();
    double x, y;
    if (parsePos(text, &x, &y)) return {x, y};

    auto margin = line.Margin;
    if (style) {
        for (size_t i = 0; i < margin.size(); ++i)
            if (margin[i] == 0) margin[i] = style->Margin[i];
    }
    const int align = lineAlignment(text, style);

    const int hor = (align - 1) % 3;
    const int vert = (align - 1) / 3;
    const auto width = static_cast<int64_t>(scriptWidth);
    const auto height = static_cast<int64_t>(scriptHeight);
    // wx uses integer division for both centered coordinates.
    x = static_cast<double>(hor == 0 ? margin[0] : hor == 1 ? (width + margin[0] - margin[1]) / 2 : width - margin[1]);
    y = static_cast<double>(vert == 0 ? height - margin[2] : vert == 1 ? height / 2 : margin[2]);
    return {x, y};
}

int lineAlignment(std::string_view text, const AssStyle* style) {
    bool hasAn = false, hasA = false;
    int an = 0, a = 2;
    scanTags(text, [&](const Tag& tag) {
        if (!hasAn && tag.name == "an") {
            parseNumber(tag.args, an, false);
            hasAn = true;
        }
        else if (!hasA && tag.name == "a") {
            parseNumber(tag.args, a, false);
            hasA = true;
        }
    });
    int align = style ? style->alignment : 2;
    const int overrideAlign = hasAn ? an : hasA ? AssStyle::SsaToAss(a) : 0;
    if (overrideAlign >= 1 && overrideAlign <= 9) align = overrideAlign;
    if (align < 1 || align > 9) align = 2;
    return align;
}

// --- Stage 22: 3D rotation (Rotate XY) --------------------------------------

bool parseRotationXY(std::string_view text, const AssStyle* style, RotationXYZ* rotation) {
    RotationXYZ candidate;
    bool hasX = false, hasY = false, hasZ = false;
    scanTags(text, [&](const Tag& tag) {
        if (tag.parenthesized) return;
        if (tag.name == "frx" && !hasX) hasX = readScalar(tag, candidate.x);
        else if (tag.name == "fry" && !hasY) hasY = readScalar(tag, candidate.y);
        else if (tag.name == "frz" && !hasZ) hasZ = readScalar(tag, candidate.z);
        else if (tag.name == "fr" && !hasZ) hasZ = readScalar(tag, candidate.z);
    });
    if (!hasZ && style) {
        candidate.z = style->angle;
        hasZ = true;
    }
    if (rotation) *rotation = candidate;
    return hasX || hasY || hasZ;
}

bool parseShear(std::string_view text, double* fax, double* fay) {
    double x = 0, y = 0;
    bool hasX = false, hasY = false;
    scanTags(text, [&](const Tag& tag) {
        if (tag.parenthesized) return;
        if (tag.name == "fax" && !hasX) hasX = readScalar(tag, x);
        else if (tag.name == "fay" && !hasY) hasY = readScalar(tag, y);
    });
    if (fax) *fax = x;
    if (fay) *fay = y;
    return hasX || hasY;
}

namespace {

double normalizeDegrees(double angle) {
    angle = std::fmod(angle, 360.0);
    if (angle > 180.0) angle -= 360.0;
    else if (angle < -180.0) angle += 360.0;
    return angle;
}

} // namespace

std::string setRotationXYTags(std::string_view text, double frx, double fry) {
    if (!std::isfinite(frx) || !std::isfinite(fry)) return std::string(text);
    return writeScalarTags(text, {
        {"frx", "\\frx" + formatDecimal(normalizeDegrees(frx), 1)},
        {"fry", "\\fry" + formatDecimal(normalizeDegrees(fry), 1)},
    });
}

// --- Stage 22: vector clips -------------------------------------------------

namespace {

double vectorScaleFactor(int scale) {
    if (scale <= 1) return 1.0;
    return static_cast<double>(1u << std::min(scale - 1, 30));
}

Vec2 pointOnCurve(const VectorClipCurve& curve, double t) {
    const double u = 1 - t;
    switch (curve.type) {
        case VectorClipType::Line:
            return curve.p1 * u + curve.p2 * t;
        case VectorClipType::Bicubic: {
            const Vec2 p12 = curve.p1 * u + curve.p2 * t;
            const Vec2 p23 = curve.p2 * u + curve.p3 * t;
            const Vec2 p34 = curve.p3 * u + curve.p4 * t;
            const Vec2 p123 = p12 * u + p23 * t;
            const Vec2 p234 = p23 * u + p34 * t;
            return p123 * u + p234 * t;
        }
        case VectorClipType::Point:
        default:
            return curve.p1;
    }
}

double closestSegmentPart(const Vec2& a, const Vec2& b, const Vec2& point) {
    const Vec2 segment = b - a;
    const double length = squareLength(segment);
    if (length <= 0) return 0;
    return std::clamp(dot(point - a, segment) / length, 0.0, 1.0);
}

double closestParam(const VectorClipCurve& curve, const Vec2& reference) {
    if (curve.type == VectorClipType::Line)
        return closestSegmentPart(curve.p1, curve.p2, reference);
    if (curve.type == VectorClipType::Bicubic) {
        constexpr int steps = 100;
        double best = 0, bestDistance = std::numeric_limits<double>::infinity();
        for (int i = 0; i <= steps; ++i) {
            const double t = double(i) / steps;
            const double distance = squareLength(pointOnCurve(curve, t) - reference);
            if (distance < bestDistance) {
                bestDistance = distance;
                best = t;
            }
        }
        return best;
    }
    return 0;
}

std::string encodeVectorClip(const VectorClipPath& path) {
    const double factor = vectorScaleFactor(path.scale);
    const auto coord = [factor](double value) { return formatDecimal(value * factor, 2); };
    std::string encoded;
    char last = 0;
    for (const auto& curve : path.curves) {
        switch (curve.type) {
            case VectorClipType::Point:
                if (last != 'm') {
                    encoded += "m ";
                    last = 'm';
                }
                encoded += coord(curve.p1.x) + " " + coord(curve.p1.y);
                break;
            case VectorClipType::Line:
                if (last != 'l') {
                    encoded += "l ";
                    last = 'l';
                }
                encoded += coord(curve.p2.x) + " " + coord(curve.p2.y);
                break;
            case VectorClipType::Bicubic:
                if (last != 'b') {
                    encoded += "b ";
                    last = 'b';
                }
                encoded += coord(curve.p2.x) + " " + coord(curve.p2.y) + " ";
                encoded += coord(curve.p3.x) + " " + coord(curve.p3.y) + " ";
                encoded += coord(curve.p4.x) + " " + coord(curve.p4.y);
                break;
        }
        encoded += " ";
    }
    std::string result = "(";
    if (path.scale != 1) result += std::to_string(std::max(path.scale, 1)) + ",";
    result += encoded;
    result += ")";
    return result;
}

struct VectorClipTag {
    bool found = false;
    Tag tag;
    int scale = 1;
    std::string_view drawing;
    bool inverse = false;
};

bool findVectorClip(std::string_view text, VectorClipTag& info) {
    scanTags(text, [&](const Tag& tag) {
        if (info.found || !clipTag(tag) || !vectorClip(tag)) return;
        auto args = tag.args;
        int scale = 1;
        auto drawing = args;
        const auto comma = args.find(',');
        if (comma != args.npos) {
            int value;
            if (!parseNumber(args.substr(0, comma), value)) return;
            scale = std::max(value, 1);
            drawing = args.substr(comma + 1);
        }
        info.found = true;
        info.tag = tag;
        info.scale = scale;
        info.drawing = drawing;
        info.inverse = tag.name == "iclip";
    });
    return info.found;
}

void decodeDrawing(std::string_view drawing, int scale, VectorClipPath& path) {
    const double factor = vectorScaleFactor(scale);
    char command = 'm';
    Vec2 point;
    std::vector<double> stack;
    size_t begin = 0;
    while (begin <= drawing.size()) {
        const auto space = drawing.find(' ', begin);
        const auto token = drawing.substr(begin, space == drawing.npos ? drawing.npos : space - begin);
        begin = space == drawing.npos ? drawing.size() + 1 : space + 1;
        double number;
        if (!token.empty() && parseNumber(token, number)) {
            stack.push_back(number);
            if (stack.size() == 2 && command == 'm') {
                point = {stack[0] / factor, stack[1] / factor};
                stack.clear();
                VectorClipCurve curve;
                curve.type = VectorClipType::Point;
                curve.p1 = point;
                path.curves.push_back(curve);
            }
            else if (stack.size() == 2 && command == 'l') {
                if (path.curves.empty()) {
                    VectorClipCurve start;
                    start.type = VectorClipType::Point;
                    start.p1 = point;
                    path.curves.push_back(start);
                }
                VectorClipCurve curve;
                curve.type = VectorClipType::Line;
                curve.p1 = point;
                curve.p2 = {stack[0] / factor, stack[1] / factor};
                point = curve.p2;
                path.curves.push_back(curve);
                stack.clear();
            }
            else if (stack.size() == 6 && command == 'b') {
                if (path.curves.empty()) {
                    VectorClipCurve start;
                    start.type = VectorClipType::Point;
                    start.p1 = point;
                    path.curves.push_back(start);
                }
                VectorClipCurve curve;
                curve.type = VectorClipType::Bicubic;
                curve.p1 = point;
                curve.p2 = {stack[0] / factor, stack[1] / factor};
                curve.p3 = {stack[2] / factor, stack[3] / factor};
                curve.p4 = {stack[4] / factor, stack[5] / factor};
                point = curve.p4;
                path.curves.push_back(curve);
                stack.clear();
            }
        }
        else if (token.size() == 1) {
            command = token[0];
            stack.clear();
        }
    }
}

} // namespace

Vec2 VectorClipCurve::endPoint() const {
    switch (type) {
        case VectorClipType::Point: return p1;
        case VectorClipType::Line: return p2;
        case VectorClipType::Bicubic: return p4;
    }
    return p1;
}

Vec2& VectorClipCurve::endPointRef() {
    switch (type) {
        case VectorClipType::Line: return p2;
        case VectorClipType::Bicubic: return p4;
        case VectorClipType::Point: break;
    }
    return p1;
}

bool parseVectorClip(std::string_view text, VectorClipPath* path) {
    VectorClipTag info;
    if (!findVectorClip(text, info)) return false;
    VectorClipPath candidate;
    candidate.found = true;
    candidate.scale = info.scale;
    candidate.inverse = info.inverse;
    decodeDrawing(info.drawing, info.scale, candidate);
    if (path) *path = std::move(candidate);
    return true;
}

void parseDrawing(std::string_view drawing, int scale, VectorClipPath* path) {
    if (!path) return;
    VectorClipPath candidate;
    candidate.scale = std::max(scale, 1);
    decodeDrawing(drawing, candidate.scale, candidate);
    *path = std::move(candidate);
}

std::string setVectorClip(std::string_view text, const VectorClipPath& path) {
    const auto replacement = std::string(path.inverse ? "\\iclip" : "\\clip") + encodeVectorClip(path);
    bool written = false;
    std::vector<Edit> edits;
    scanTags(text, [&](const Tag& tag) {
        if (!clipTag(tag) || !vectorClip(tag)) return;
        edits.push_back({tag, written ? std::string{} : replacement});
        written = true;
    });
    auto result = applyEdits(text, edits);
    if (!written) result = insertLeadingTag(std::move(result), replacement);
    return result;
}

std::string removeVectorClip(std::string_view text) {
    std::vector<Edit> edits;
    scanTags(text, [&](const Tag& tag) {
        if (clipTag(tag) && vectorClip(tag)) edits.push_back({tag, {}});
    });
    return applyEdits(text, edits);
}

void moveVectorClipPoint(VectorClipPath& path, size_t curveIndex, int point, const Vec2& pos) {
    if (curveIndex >= path.curves.size()) return;
    const bool isFirst = curveIndex == 0;
    auto& curve = path.curves[curveIndex];
    VectorClipCurve* previous = isFirst ? nullptr : &path.curves[curveIndex - 1];
    VectorClipCurve* next = curveIndex + 1 < path.curves.size() ? &path.curves[curveIndex + 1] : nullptr;
    if (next && next->type == VectorClipType::Point) next = nullptr;

    if (point == 0) {
        curve.p1 = pos;
        if (!isFirst && curve.type != VectorClipType::Point) previous->endPointRef() = pos;
        if (next && curve.type == VectorClipType::Point) next->p1 = pos;
    }
    else if (point == 1) {
        curve.p2 = pos;
        if (next && curve.type == VectorClipType::Line) next->p1 = pos;
    }
    else if (point == 2) {
        curve.p3 = pos;
    }
    else if (point == 3) {
        curve.p4 = pos;
        if (next) next->p1 = pos;
    }
}

bool insertVectorClipPoint(VectorClipPath& path, const Vec2& reference) {
    if (path.curves.empty()) return false;
    size_t index = 0;
    double t = 0;
    closestVectorClipPoint(path, reference, &index, &t, nullptr);
    if (!std::isfinite(t)) return false;
    t = std::clamp(t, 0.0, 1.0);
    if (index >= path.curves.size()) {
        // The closest point lies on the implicit closing segment.
        VectorClipCurve closing;
        closing.type = VectorClipType::Line;
        closing.p1 = path.curves.back().endPoint();
        closing.p2 = path.curves.front().p1;
        closing.p2 = closing.p1 * (1 - t) + closing.p2 * t;
        path.curves.push_back(closing);
        return true;
    }
    auto& curve = path.curves[index];
    if (curve.type == VectorClipType::Point) return false;
    if (curve.type == VectorClipType::Line) {
        const Vec2 middle = curve.p1 * (1 - t) + curve.p2 * t;
        VectorClipCurve second;
        second.type = VectorClipType::Line;
        second.p1 = middle;
        second.p2 = curve.p2;
        curve.p2 = middle;
        path.curves.insert(path.curves.begin() + index + 1, second);
        return true;
    }
    const double u = 1 - t;
    const Vec2 p12 = curve.p1 * u + curve.p2 * t;
    const Vec2 p23 = curve.p2 * u + curve.p3 * t;
    const Vec2 p34 = curve.p3 * u + curve.p4 * t;
    const Vec2 p123 = p12 * u + p23 * t;
    const Vec2 p234 = p23 * u + p34 * t;
    const Vec2 p1234 = p123 * u + p234 * t;
    VectorClipCurve second;
    second.type = VectorClipType::Bicubic;
    second.p1 = p1234;
    second.p2 = p234;
    second.p3 = p34;
    second.p4 = curve.p4;
    curve.p2 = p12;
    curve.p3 = p123;
    curve.p4 = p1234;
    path.curves.insert(path.curves.begin() + index + 1, second);
    return true;
}

bool deleteVectorClipPoint(VectorClipPath& path, size_t curveIndex, int point) {
    if (curveIndex >= path.curves.size()) return false;
    auto& curve = path.curves[curveIndex];
    if (curve.type == VectorClipType::Bicubic && (point == 1 || point == 2)) {
        // Deleting a control handle converts the curve to a line.
        curve.type = VectorClipType::Line;
        curve.p2 = curve.p4;
        return true;
    }
    if (curveIndex + 1 < path.curves.size()) {
        auto& next = path.curves[curveIndex + 1];
        if (curve.type == VectorClipType::Point) {
            next.p1 = next.endPoint();
            next.type = VectorClipType::Point;
        }
        else next.p1 = curve.p1;
    }
    path.curves.erase(path.curves.begin() + curveIndex);
    return true;
}

bool convertVectorClipCurve(VectorClipPath& path, size_t curveIndex) {
    if (curveIndex >= path.curves.size()) return false;
    auto& curve = path.curves[curveIndex];
    if (curve.type == VectorClipType::Line) {
        curve.type = VectorClipType::Bicubic;
        curve.p4 = curve.p2;
        curve.p2 = curve.p1 * 0.75 + curve.p4 * 0.25;
        curve.p3 = curve.p1 * 0.25 + curve.p4 * 0.75;
        return true;
    }
    if (curve.type == VectorClipType::Bicubic) {
        curve.type = VectorClipType::Line;
        curve.p2 = curve.p4;
        return true;
    }
    return false;
}

void closestVectorClipPoint(const VectorClipPath& path, const Vec2& reference,
                            size_t* curve, double* t, Vec2* point) {
    if (curve) *curve = path.curves.size();
    if (t) *t = 0;
    if (point) *point = reference;
    if (path.curves.empty()) return;

    double closest = std::numeric_limits<double>::infinity();
    size_t closestCurve = path.curves.size();
    double closestT = 0;
    Vec2 closestPoint = reference;
    for (size_t i = 0; i < path.curves.size(); ++i) {
        const double candidate = closestParam(path.curves[i], reference);
        const Vec2 position = pointOnCurve(path.curves[i], candidate);
        const double distance = squareLength(position - reference);
        if (distance < closest) {
            closest = distance;
            closestCurve = i;
            closestT = candidate;
            closestPoint = position;
        }
    }
    // The path is implicitly closed: test the closing segment as well.
    const Vec2 a = path.curves.back().endPoint();
    const Vec2 b = path.curves.front().p1;
    const double candidate = closestSegmentPart(a, b, reference);
    const Vec2 position = a * (1 - candidate) + b * candidate;
    const double distance = squareLength(position - reference);
    if (distance < closest) {
        closest = distance;
        closestCurve = path.curves.size();
        closestT = candidate;
        closestPoint = position;
    }
    if (curve) *curve = closestCurve;
    if (t) *t = closestT;
    if (point) *point = closestPoint;
}

// --- Stage 22: perspective --------------------------------------------------

namespace {

constexpr double degreesToRadians = 3.14159265358979323846 / 180.0;
constexpr double radiansToDegrees = 180.0 / 3.14159265358979323846;

std::vector<Vec2> makeRect(const Vec2& a, const Vec2& b) {
    return {{a.x, a.y}, {b.x, a.y}, {b.x, b.y}, {a.x, b.y}};
}

struct RelativeQuad {
    double x1 = 0, x2 = 0, x3 = 0, x4 = 0;
    double y1 = 0, y2 = 0, y3 = 0, y4 = 0;
};

RelativeQuad unwrapQuad(const Vec2 quad[4]) {
    RelativeQuad q;
    q.x1 = quad[0].x;
    q.x2 = quad[1].x - q.x1;
    q.x3 = quad[2].x - q.x1;
    q.x4 = quad[3].x - q.x1;
    q.y1 = quad[0].y;
    q.y2 = quad[1].y - q.y1;
    q.y3 = quad[2].y - q.y1;
    q.y4 = quad[3].y - q.y1;
    return q;
}

} // namespace

double quadMidpointX(const Vec2 quad[4]) { return quadMidpoint(quad).x; }
double quadMidpointY(const Vec2 quad[4]) { return quadMidpoint(quad).y; }

bool quadToUV(const Vec2 quad[4], const Vec2& point, Vec2* uv) {
    const RelativeQuad q = unwrapQuad(quad);
    const double x = point.x - q.x1;
    const double y = point.y - q.y1;
    // Dumped from Mathematica; identical to XYToUV in visual_tool_perspective.cpp.
    const double denominatorU =
        q.x3 * q.x3 * (q.x4 * q.y2 * q.y2 * (-y + q.y4) + q.y4 * (x * q.y2 * (q.y2 - q.y4) + q.x2 * (y - q.y2) * q.y4))
        + q.x3 * (q.x4 * q.x4 * q.y2 * q.y2 * (y - q.y3)
                  + 2 * q.x4 * (q.x2 * y * q.y3 * (q.y2 - q.y4) + x * q.y2 * (-q.y2 + q.y3) * q.y4)
                  + q.x2 * q.y4 * (q.x2 * (-y + q.y3) * q.y4 + 2 * x * q.y2 * (-q.y3 + q.y4)))
        + q.y3 * (x * q.x4 * q.x4 * q.y2 * (q.y2 - q.y3)
                  + q.x2 * q.x4 * q.x4 * (q.y2 * q.y3 + y * (-2 * q.y2 + q.y3))
                  - q.x2 * q.x2 * (q.x4 * y * (q.y3 - 2 * q.y4) + q.x4 * q.y3 * q.y4 + x * q.y4 * (-q.y3 + q.y4)));
    const double u =
        -(((q.x3 * q.y2 - q.x2 * q.y3) * (q.x4 * y - x * q.y4)
           * (q.x4 * (-q.y2 + q.y3) + q.x3 * (q.y2 - q.y4) + q.x2 * (-q.y3 + q.y4)))
          / denominatorU);

    const double denominatorV =
        q.x3 * (q.x4 * q.x4 * q.y2 * q.y2 * (-y + q.y3)
                + q.x2 * q.y4 * (2 * x * q.y2 * (q.y3 - q.y4) + q.x2 * (y - q.y3) * q.y4)
                - 2 * q.x4 * (q.x2 * y * q.y3 * (q.y2 - q.y4) + x * q.y2 * (-q.y2 + q.y3) * q.y4))
        + q.x3 * q.x3 * (q.x4 * q.y2 * q.y2 * (y - q.y4) + q.y4 * (q.x2 * (-y + q.y2) * q.y4 + x * q.y2 * (-q.y2 + q.y4)))
        + q.y3 * (x * q.x4 * q.x4 * q.y2 * (-q.y2 + q.y3)
                  + q.x2 * q.x4 * q.x4 * (2 * y * q.y2 - y * q.y3 - q.y2 * q.y3)
                  + q.x2 * q.x2 * (q.x4 * y * (q.y3 - 2 * q.y4) + q.x4 * q.y3 * q.y4 + x * q.y4 * (-q.y3 + q.y4)));
    const double v =
        ((q.x2 * y - x * q.y2) * (q.x4 * q.y3 - q.x3 * q.y4)
         * (q.x4 * (q.y2 - q.y3) + q.x2 * (q.y3 - q.y4) + q.x3 * (-q.y2 + q.y4)))
        / denominatorV;

    if (!std::isfinite(u) || !std::isfinite(v)) return false;
    if (uv) *uv = {u, v};
    return true;
}

bool quadFromUV(const Vec2 quad[4], const Vec2& uv, Vec2* point) {
    const RelativeQuad q = unwrapQuad(quad);
    const double u = uv.x;
    const double v = uv.y;
    const double d = q.x4 * ((-1 + u + v) * q.y2 + q.y3 - v * q.y3)
        + q.x3 * (q.y2 - u * q.y2 + (-1 + v) * q.y4)
        + q.x2 * ((-1 + u) * q.y3 - (-1 + u + v) * q.y4);
    if (d == 0 || !std::isfinite(d)) return false;
    const double x = (v * q.x4 * (q.x3 * q.y2 - q.x2 * q.y3) + u * q.x2 * (q.x4 * q.y3 - q.x3 * q.y4)) / d;
    const double y = (v * q.y4 * (q.x3 * q.y2 - q.x2 * q.y3) + u * q.y2 * (q.x4 * q.y3 - q.x3 * q.y4)) / d;
    if (!std::isfinite(x) || !std::isfinite(y)) return false;
    if (point) *point = {x + q.x1, y + q.y1};
    return true;
}

PerspectiveParams parsePerspectiveParams(std::string_view text, const AssStyle* style) {
    PerspectiveParams params;
    const auto text_style = style;
    parseRotationXY(text, text_style, &params.rotation);
    parseShear(text, &params.fax, &params.fay);
    parseScale(text, style, &params.fscx, &params.fscy);
    const auto readAxes = [&](std::string_view both, std::string_view xTag,
                              std::string_view yTag, double fallback) {
        std::optional<double> combined, xAxis, yAxis;
        scanTags(text, [&](const Tag& tag) {
            auto* output = tag.name == both ? &combined : tag.name == xTag ? &xAxis
                         : tag.name == yTag ? &yAxis : nullptr;
            double value;
            if (output && !*output && readScalar(tag, value)) *output = value;
        });
        const auto base = combined.value_or(fallback);
        return Vec2{xAxis.value_or(base), yAxis.value_or(base)};
    };
    params.outline = readAxes("bord", "xbord", "ybord", style ? style->outline_w : 0.0);
    params.shadow = readAxes("shad", "xshad", "yshad", style ? style->shadow_w : 0.0);
    double x = 0, y = 0;
    if (parseOrg(text, &x, &y)) {
        params.org = {x, y};
        params.hasOrg = true;
    }
    return params;
}

bool perspectiveTextToQuad(const PerspectiveParams& params, const PerspectiveContext& context,
                           Vec2 quad[4]) {
    const double textWidth = std::max(context.bboxMax.x - context.bboxMin.x, 1.0);
    const double textHeight = std::max(context.bboxMax.y - context.bboxMin.y, 1.0);
    double shiftX = 0, shiftY = 0;
    switch ((context.align - 1) % 3) {
        case 1: shiftX = -textWidth / 2; break;
        case 2: shiftX = -textWidth; break;
        default: break;
    }
    switch ((context.align - 1) / 3) {
        case 0: shiftY = -textHeight; break;
        case 1: shiftY = -textHeight / 2; break;
        default: break;
    }

    const auto textRect = makeRect(context.bboxMin, context.bboxMax);
    const Vec2 origin = params.hasOrg ? params.org : params.pos;
    for (int i = 0; i < 4; ++i) {
        Vec2 point = textRect[i];
        point = {point.x + point.y * params.fax, point.x * params.fay + point.y};
        point = point + Vec2{shiftX, shiftY};
        point = {point.x * params.fscx / 100.0, point.y * params.fscy / 100.0};
        point = point + (params.pos - origin);
        Vec3 projected{point.x, point.y, 0};
        projected = rotateZ(projected, -params.rotation.z * degreesToRadians);
        projected = rotateX(projected, -params.rotation.x * degreesToRadians);
        projected = rotateY(projected, params.rotation.y * degreesToRadians);
        const double z = projected.z + context.screenZ;
        if (z == 0 || !std::isfinite(z)) return false;
        const double factor = context.screenZ / z;
        if (!std::isfinite(factor)) return false;
        quad[i] = {projected.x * factor + origin.x, projected.y * factor + origin.y};
    }
    return true;
}

PerspectiveSolution perspectiveQuadToParams(const Vec2 quad[4], const PerspectiveContext& context) {
    PerspectiveSolution solution;
    Vec2 q0 = quad[0], q1 = quad[1], q2 = quad[2], q3 = quad[3];

    const Vec2 diagonal = q2 - q0;
    const Vec2 side2 = q1 - q2;
    const Vec2 side3 = q3 - q2;
    double z1 = 0, z3 = 0;
    if (!solve2x2(side2.x, side3.x, side2.y, side3.y, -diagonal.x, -diagonal.y, z1, z3))
        return solution;

    const Vec2 midpoint = quadMidpoint(quad);
    const Vec2 origin = midpoint;

    q0 = q0 - origin;
    q1 = q1 - origin;
    q2 = q2 - origin;
    q3 = q3 - origin;

    Vec3 r[4] = {
        {q0.x, q0.y, context.screenZ},
        {z1 * q1.x, z1 * q1.y, z1 * context.screenZ},
        {(z1 + z3 - 1) * q2.x, (z1 + z3 - 1) * q2.y, (z1 + z3 - 1) * context.screenZ},
        {z3 * q3.x, z3 * q3.y, z3 * context.screenZ},
    };

    // Find the z coordinate of the point projecting to the origin.
    const Vec3 side0 = r[1] - r[0];
    const Vec3 side1 = r[3] - r[0];
    double orgla0 = 0, orgla1 = 0;
    if (!solve2x2(side0.x, side1.x, side0.y, side1.y, -r[0].x, -r[0].y, orgla0, orgla1))
        return solution;
    const double orgz = (r[0] + side0 * orgla0 + side1 * orgla1).z;
    if (orgz == 0 || !std::isfinite(orgz)) return solution;

    for (auto& point : r) {
        point = point * (context.screenZ / orgz);
        point.z -= context.screenZ;
    }

    // Find the rotations.
    Vec3 normal = cross(r[1] - r[0], r[3] - r[0]);
    if (!std::isfinite(normal.x) || !std::isfinite(normal.y) || !std::isfinite(normal.z))
        return solution;
    double roty = std::atan(normal.x / normal.z);
    if (normal.z < 0) roty += 3.14159265358979323846;
    normal = rotateY(normal, roty);
    const double rotx = std::atan(normal.y / normal.z);

    for (auto& point : r)
        point = rotateX(rotateY(point, roty), rotx);

    Vec3 ab = r[1] - r[0];
    double rotz = std::atan(ab.y / ab.x);
    if (ab.x < 0) rotz += 3.14159265358979323846;
    for (auto& point : r)
        point = rotateZ(point, -rotz);

    ab = r[1] - r[0];
    const Vec3 ad = r[3] - r[0];
    const double rawfax = ad.x / ad.y;

    const double quadWidth = std::sqrt(ab.x * ab.x + ab.y * ab.y + ab.z * ab.z);
    const double quadHeight = std::abs(ad.y);
    const double bboxWidth = std::max(context.bboxMax.x - context.bboxMin.x, 1.0);
    const double bboxHeight = std::max(context.bboxMax.y - context.bboxMin.y, 1.0);
    const double scaleX = quadWidth / bboxWidth;
    const double scaleY = quadHeight / bboxHeight;

    const double shiftV = context.align <= 3 ? 1 : (context.align <= 6 ? 0.5 : 0);
    const double shiftH = context.align % 3 == 0 ? 1 : (context.align % 3 == 2 ? 0.5 : 0);

    PerspectiveParams params;
    params.rotation.x = rotx * radiansToDegrees;
    params.rotation.y = -roty * radiansToDegrees;
    params.rotation.z = -rotz * radiansToDegrees;
    params.fscx = 100 * scaleX;
    params.fscy = 100 * scaleY;
    params.fax = rawfax * scaleY / scaleX;
    params.fay = 0;
    params.org = origin;
    params.hasOrg = true;
    params.pos = origin + Vec2{r[0].x, r[0].y}
        - Vec2{context.bboxMin.x * scaleX, context.bboxMin.y * scaleY}
        + Vec2{quadWidth * shiftH, quadHeight * shiftV};

    const double values[] = {
        params.fax, params.fscx, params.fscy, params.rotation.z, params.rotation.x,
        params.rotation.y, params.org.x, params.org.y, params.pos.x, params.pos.y,
    };
    for (double value : values)
        if (!std::isfinite(value)) return solution;

    solution.valid = true;
    solution.params = params;
    return solution;
}

bool quadIsConvex(const Vec2 quad[4]) {
    const Vec2 diagonal1 = quad[2] - quad[0];
    const Vec2 diagonal2 = quad[1] - quad[3];
    const Vec2 b = quad[3] - quad[0];
    double la1 = 0, la2 = 0;
    if (!solve2x2(diagonal1.x, diagonal2.x, diagonal1.y, diagonal2.y, b.x, b.y, la1, la2))
        return false;
    return la1 >= 0 && la1 <= 1 && -la2 >= 0 && -la2 <= 1;
}

std::string setPerspectiveTags(std::string_view text, const PerspectiveParams& params,
                               const PerspectiveContext& context, bool* changed) {
    if (changed) *changed = false;
    const double values[] = {
        params.fax, params.fay, params.fscx, params.fscy, params.rotation.x,
        params.rotation.y, params.rotation.z, params.pos.x, params.pos.y,
        params.org.x, params.org.y, params.outline.x, params.outline.y,
        params.shadow.x, params.shadow.y,
    };
    for (double value : values)
        if (!std::isfinite(value)) return std::string(text);

    // WrapSetOverride: a value equal to the style default (or its negation when
    // the default is zero) is removed rather than written.
    const auto wrap = [](std::string_view name, double value, int precision, double default_value) {
        const auto formatted = formatDecimal(value, precision);
        const auto default_formatted = formatDecimal(default_value, precision);
        if (formatted == default_formatted
            || (default_value == 0 && formatDecimal(-value, precision) == default_formatted))
            return ScalarWrite{name, {}};
        return ScalarWrite{name, "\\" + std::string(name) + formatted};
    };

    std::vector<ScalarWrite> writes{
        wrap("fax", params.fax, 6, 0),
        wrap("fay", params.fay, 6, 0),
        wrap("fscx", params.fscx, 2, context.styleScalex),
        wrap("fscy", params.fscy, 2, context.styleScaley),
        wrap("frz", params.rotation.z, 4, context.styleAngle),
        wrap("frx", params.rotation.x, 4, 0),
        wrap("fry", params.rotation.y, 4, 0),
        {"fr", {}},
        {"bord", {}},
        {"shad", {}},
        wrap("xbord", params.outline.x, 2, context.styleOutline),
        wrap("ybord", params.outline.y, 2, context.styleOutline),
        wrap("xshad", params.shadow.x, 2, context.styleShadow),
        wrap("yshad", params.shadow.y, 2, context.styleShadow),
    };

    auto result = writeScalarTags(text, writes);
    result = writePairTag(result, "org",
                          "\\org(" + formatDecimal(params.org.x, 2) + ',' + formatDecimal(params.org.y, 2) + ')');
    std::vector<Edit> moves;
    scanTags(result, [&](const Tag& tag) {
        if (tag.name == "move" && tag.parenthesized) moves.push_back({tag, {}});
    });
    result = writePairTag(applyEdits(result, moves), "pos",
                          "\\pos(" + formatDecimal(params.pos.x, 2) + ',' + formatDecimal(params.pos.y, 2) + ')');
    if (changed) *changed = result != text;
    return result;
}

} // namespace aegisub_qt
