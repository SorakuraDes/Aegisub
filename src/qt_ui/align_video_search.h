#pragma once

#include <QColor>
#include <QImage>
#include <QPoint>

#include <array>
#include <optional>

struct VideoFrame;

namespace aegisub_qt {

QColor alignPixel(const VideoFrame &frame, QPoint point);
QImage alignPreview(const VideoFrame &frame);

/// Consume one raw frame at a time so the provider can stay on the GUI thread.
class AlignVideoSearch {
public:
    AlignVideoSearch(int frameCount, int reference, QPoint point, QColor color, int tolerance);
    bool start(const VideoFrame &referenceFrame);
    std::optional<int> nextFrame() const { return next_; }
    void inspect(const VideoFrame &frame);
    int left() const { return left_; }
    int right() const { return right_; }

private:
    std::optional<std::array<int, 4>> boundaries(const VideoFrame &frame) const;
    void scheduleProbe(int lastMatch);

    const int frameCount_;
    const int reference_;
    const QPoint point_;
    const std::array<double, 3> lab_;
    const int toleranceSquared_;
    std::array<int, 4> referenceBoundaries_{};
    std::optional<int> next_;
    int direction_ = -1;
    bool checkingMiddle_ = false;
    int lastMatch_;
    int left_;
    int right_;
};

}
