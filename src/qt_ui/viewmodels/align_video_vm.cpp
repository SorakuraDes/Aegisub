#include "../../ass_file.h"
#include "../../ass_dialogue.h"
#include "../../options.h"
#include "../../video_frame.h"

#include "align_video_vm.h"
#include "subtitle_grid_model.h"
#include "video_vm.h"
#include "../aegisub_core.h"
#include "../commit_bridge.h"

#include <algorithm>

namespace {
constexpr auto toleranceOption = "Tool/Align to Video/Tolerance";
constexpr auto maximizedOption = "Tool/Align to Video/Maximized";
}

AlignVideoViewModel::AlignVideoViewModel(AssFile &file, SubtitleGridModel &grid, VideoViewModel &video)
: file_(file), grid_(grid), video_(video) {
    searchTimer_.setSingleShot(true);
    connect(&searchTimer_, &QTimer::timeout, this, &AlignVideoViewModel::stepSearch);
    connect(&grid_, &SubtitleGridModel::activeRowChanged, this, &AlignVideoViewModel::stateChanged);
    connect(&video_, &VideoViewModel::videoInfoChanged, this, [this] {
        if (open_) emit closeRequested();
    });
}

AlignVideoViewModel::~AlignVideoViewModel() {
    if (open_) saveTolerance();
}

bool AlignVideoViewModel::canApply() const {
    return !running() && preview_.rect().contains(point_) && grid_.dialogueAt(grid_.activeRow());
}

bool AlignVideoViewModel::open() {
    if (open_) return true;
    if (!video_.hasVideo() || !grid_.dialogueAt(grid_.activeRow())) return false;
    video_.stopPlayback();
    const auto stored = OPT_GET(toleranceOption)->GetInt();
    tolerance_ = stored >= 0 && stored <= 255 ? int(stored) : 20;
    maximized_ = OPT_GET(maximizedOption)->GetBool();
    open_ = true;
    reference_ = video_.currentFrame();
    if (video_.decodeRawFrame(reference_, referenceFrame_))
        preview_ = aegisub_qt::alignPreview(referenceFrame_);
    point_ = {};
    color_ = preview_.isNull() ? QColor(Qt::white) : aegisub_qt::alignPixel(referenceFrame_, point_);
    status_ = preview_.isNull() ? QStringLiteral("Could not decode the video frame.") : QString{};
    emit previewChanged();
    emit pointChanged();
    emit targetColorChanged();
    emit toleranceChanged();
    emit stateChanged();
    return true;
}

void AlignVideoViewModel::saveTolerance() {
    auto *option = OPT_SET(toleranceOption);
    if (option->GetInt() == tolerance_) return;
    option->SetInt(tolerance_);
    aegisub_qt::FlushOptions();
}

void AlignVideoViewModel::close() {
    if (!open_) return;
    saveTolerance();
    open_ = false;
    preview_ = {};
    referenceFrame_ = {};
    searchFrame_ = {};
    endSearch();
    emit previewChanged();
}

void AlignVideoViewModel::setPoint(QPoint point) {
    if (running()) return;
    if (preview_.rect().contains(point)) setTargetColor(aegisub_qt::alignPixel(referenceFrame_, point));
    if (point == point_) return;
    point_ = point;
    status_.clear();
    emit pointChanged();
    emit stateChanged();
}

void AlignVideoViewModel::setTargetColor(QColor color) {
    if (running() || !color.isValid()) return;
    color.setAlpha(255);
    if (color == color_) return;
    color_ = color;
    status_.clear();
    emit targetColorChanged();
    emit stateChanged();
}

void AlignVideoViewModel::setTolerance(int tolerance) {
    if (running() || tolerance < 0 || tolerance > 255 || tolerance == tolerance_) return;
    tolerance_ = tolerance;
    status_.clear();
    emit toleranceChanged();
    emit stateChanged();
}

void AlignVideoViewModel::applyAlign() {
    if (!canApply()) return;
    lineId_ = grid_.dialogueAt(grid_.activeRow())->Id;
    search_.emplace(video_.frameCount(), reference_, point_, color_, tolerance_);
    if (!search_->start(referenceFrame_)) {
        endSearch(QStringLiteral("Selected position and color are not within tolerance!"));
        return;
    }
    status_ = QStringLiteral("Aligning subtitle to video...");
    emit stateChanged();
    searchTimer_.start(0);
}

void AlignVideoViewModel::stepSearch() {
    if (const auto next = search_->nextFrame()) {
        if (!video_.decodeRawFrame(*next, searchFrame_)) {
            endSearch(QStringLiteral("Could not decode the video frame."));
            return;
        }
        search_->inspect(searchFrame_);
        searchTimer_.start(0);
        return;
    }
    auto line = std::find_if(file_.Events.begin(), file_.Events.end(),
                             [this](const AssDialogue &line) { return line.Id == lineId_; });
    if (line == file_.Events.end()) {
        endSearch(QStringLiteral("The document or selection has changed."));
        return;
    }
    line->Start = video_.timeAtFrameMs(search_->left(), false);
    line->End = video_.timeAtFrameMs(search_->right(), true);
    aegisub_qt::commit(&file_, "Align to video by key point", AssFile::COMMIT_DIAG_TIME);
    endSearch();
    emit closeRequested();
}

void AlignVideoViewModel::endSearch(QString status) {
    searchTimer_.stop();
    search_.reset();
    status_ = std::move(status);
    emit stateChanged();
}
