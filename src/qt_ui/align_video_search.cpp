#include "align_video_search.h"

#include "../video_frame.h"

#include <cmath>
#include <cstdint>

namespace {
QRect frameRect(const VideoFrame &frame) {
    return QRect(0, 0, int(frame.width), int(frame.height));
}

const unsigned char *displayRow(const VideoFrame &frame, int y) {
    const size_t physicalRow = frame.flipped ? frame.height - 1 - size_t(y) : size_t(y);
    return frame.data.data() + physicalRow * frame.pitch;
}

std::array<double, 3> toLab(int r, int g, int b) {
    // Use the original tool's linear RGB conversion and D65 white point.
    const double x = (0.412453 * r + 0.357580 * g + 0.180423 * b) / 255.0 / 0.950456;
    const double y = (0.212671 * r + 0.715160 * g + 0.072169 * b) / 255.0;
    const double z = (0.019334 * r + 0.119193 * g + 0.950227 * b) / 255.0 / 1.088854;
    const auto f = [](double value) {
        return value > 0.008856 ? std::pow(value, 1.0 / 3.0) : 7.787 * value + 16.0 / 116.0;
    };
    const double fy = f(y);
    return {y > 0.008856 ? 116.0 * fy - 16.0 : 903.3 * y,
            500.0 * (f(x) - fy), 200.0 * (fy - f(z))};
}
}

namespace aegisub_qt {

QColor alignPixel(const VideoFrame &frame, QPoint point) {
    if (!frameRect(frame).contains(point)) return {};
    const auto *pixel = displayRow(frame, point.y()) + size_t(point.x()) * 4;
    return QColor(pixel[2], pixel[1], pixel[0]);
}

QImage alignPreview(const VideoFrame &frame) {
    QImage image(int(frame.width), int(frame.height), QImage::Format_RGB32);
    if (image.isNull()) return {};
    for (int y = 0; y < image.height(); ++y) {
        const auto *source = displayRow(frame, y);
        auto *destination = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x, source += 4)
            destination[x] = qRgb(source[2], source[1], source[0]);
    }
    return image;
}

AlignVideoSearch::AlignVideoSearch(int frameCount, int reference, QPoint point, QColor color, int tolerance)
: frameCount_(frameCount), reference_(reference), point_(point),
  lab_(toLab(color.red(), color.green(), color.blue())), toleranceSquared_(tolerance * tolerance),
  lastMatch_(reference), left_(reference), right_(reference) {}

std::optional<std::array<int, 4>> AlignVideoSearch::boundaries(const VideoFrame &frame) const {
    const auto rect = frameRect(frame);
    const auto matches = [&](QPoint point) {
        const auto *pixel = displayRow(frame, point.y()) + size_t(point.x()) * 4;
        const auto lab = toLab(pixel[2], pixel[1], pixel[0]);
        const auto dl = lab[0] - lab_[0];
        const auto da = lab[1] - lab_[1];
        const auto db = lab[2] - lab_[2];
        return dl * dl + da * da + db * db <= toleranceSquared_;
    };
    if (!rect.contains(point_) || !matches(point_)) return {};

    const auto edge = [&](QPoint direction) {
        const auto axis = [&](QPoint point) { return direction.x() ? point.x() : point.y(); };
        for (auto point = point_ + direction; rect.contains(point); point += direction)
            if (!matches(point)) return axis(point);
        // The original tool leaves the boundary at the center if the scan
        // reaches the edge without finding an out-of-tolerance pixel.
        return axis(point_);
    };
    return std::array{edge({-1, 0}), edge({1, 0}), edge({0, -1}), edge({0, 1})};
}

bool AlignVideoSearch::start(const VideoFrame &referenceFrame) {
    const auto edges = boundaries(referenceFrame);
    if (!edges) return false;
    referenceBoundaries_ = *edges;
    scheduleProbe(reference_);
    return true;
}

void AlignVideoSearch::scheduleProbe(int lastMatch) {
    lastMatch_ = lastMatch;
    const int end = direction_ < 0 ? 0 : frameCount_ - 1;
    const int remaining = std::abs(end - lastMatch);
    checkingMiddle_ = remaining == 1;
    if (remaining > 0) {
        next_ = lastMatch + direction_ * (checkingMiddle_ ? 1 : 2);
    } else if (direction_ < 0) {
        left_ = lastMatch;
        direction_ = 1;
        scheduleProbe(reference_);
    } else {
        right_ = lastMatch;
        next_.reset();
    }
}

void AlignVideoSearch::inspect(const VideoFrame &frame) {
    const auto edges = boundaries(frame);
    bool match = edges.has_value();
    if (edges) {
        for (size_t i = 0; i < edges->size(); ++i)
            match &= std::abs((*edges)[i] - referenceBoundaries_[i]) <= 5;
    }
    if (checkingMiddle_) {
        const int limit = match ? *next_ : lastMatch_;
        if (direction_ < 0) {
            left_ = limit;
            direction_ = 1;
            scheduleProbe(reference_);
        } else {
            right_ = limit;
            next_.reset();
        }
    } else if (match) {
        scheduleProbe(*next_);
    } else {
        next_ = lastMatch_ + direction_;
        checkingMiddle_ = true;
    }
}

}
