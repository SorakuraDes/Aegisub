#include "../../ass_file.h"
#include "../../ass_dialogue.h"
#include "../../options.h"
#include "../commit_bridge.h"

#include "timing_processor_vm.h"
#include "subtitle_grid_model.h"
#include "video_vm.h"

#include <libaegisub/vfr.h>

#include <algorithm>
#include <limits>
#include <set>
#include <vector>

namespace {
constexpr auto prefix = "Tool/Timing Post Processor/";
constexpr auto biasOption = "Adjacent Bias";
constexpr auto keyframeOption = "Enable/Keyframe";
constexpr const char *switches[] = {
    "Only Selection", "Enable/Lead/IN", "Enable/Lead/OUT", "Enable/Adjacent", keyframeOption
};
constexpr const char *thresholds[] = {
    "Lead/IN", "Lead/OUT", "Threshold/Adjacent Gap", "Threshold/Adjacent Overlap",
    "Threshold/Key Start Before", "Threshold/Key Start After",
    "Threshold/Key End Before", "Threshold/Key End After"
};

int closestKeyframe(const std::vector<int> &frames, int frame) {
    const auto next = std::upper_bound(frames.begin(), frames.end(), frame);
    if (next == frames.end()) return frames.back();
    if (next == frames.begin() || qint64(*next) - frame < qint64(frame) - *std::prev(next))
        return *next;
    return *std::prev(next);
}
}

TimingProcessorViewModel::TimingProcessorViewModel(AssFile &file, SubtitleGridModel &grid, VideoViewModel &video)
: file_(file), grid_(grid), video_(video) {
    connect(&video_, &VideoViewModel::keyframeTimesChanged, this, &TimingProcessorViewModel::changed);
    connect(&video_, &VideoViewModel::timecodesChanged, this, &TimingProcessorViewModel::changed);
    connect(&video_, &VideoViewModel::hasVideoChanged, this, &TimingProcessorViewModel::changed);
}

bool TimingProcessorViewModel::keyframesAvailable() const {
    return video_.framerateSnapshot().IsLoaded() && video_.keyframeCount() > 0;
}

bool TimingProcessorViewModel::canApply() const {
    return checked_.contains(QVariant(true)) &&
        (options_.value("Enable/Lead/IN").toBool() || options_.value("Enable/Lead/OUT").toBool()
         || options_.value("Enable/Adjacent").toBool()
         || (keyframesAvailable() && options_.value(keyframeOption).toBool()));
}

void TimingProcessorViewModel::open() {
    styles_.clear();
    for (const auto &style : file_.GetStyles())
        styles_.append(QString::fromStdString(style));
    for (const auto *key : switches)
        options_[key] = OPT_GET(std::string(prefix) + key)->GetBool();
    for (const auto *key : thresholds)
        options_[key] = int(std::clamp<int64_t>(OPT_GET(std::string(prefix) + key)->GetInt(),
                                                0, std::numeric_limits<int>::max()));
    options_[biasOption] = int(std::clamp(OPT_GET(std::string(prefix) + biasOption)->GetDouble() * 100, 0., 100.));
    checkAll(true);
}

void TimingProcessorViewModel::checkStyle(int index, bool checked) {
    if (index < 0 || index >= checked_.size() || checked_[index].toBool() == checked) return;
    checked_[index] = checked;
    emit changed();
}

void TimingProcessorViewModel::checkAll(bool checked) {
    checked_ = QVariantList(styles_.size(), QVariant(checked));
    emit changed();
}

void TimingProcessorViewModel::setOption(const QString &key, const QVariant &value) {
    auto target = options_.find(key);
    if (target == options_.end()) return;
    QVariant normalized;
    if (target->typeId() == QMetaType::Bool)
        normalized = value.toBool();
    else
        normalized = std::clamp(value.toInt(), 0, key == biasOption ? 100 : std::numeric_limits<int>::max());
    if (*target == normalized) return;
    *target = normalized;
    emit changed();
}

bool TimingProcessorViewModel::apply() {
    if (!canApply()) return false;
    const auto enabled = [this](const char *key) { return options_.value(key).toBool(); };
    const auto number = [this](const char *key) { return options_.value(key).toInt(); };
    const bool canSnap = keyframesAvailable();
    const double bias = number(biasOption) / 100.;
    for (const auto *key : switches) {
        if (key != keyframeOption || canSnap)
            OPT_SET(std::string(prefix) + key)->SetBool(enabled(key));
    }
    for (const auto *key : thresholds)
        OPT_SET(std::string(prefix) + key)->SetInt(number(key));
    OPT_SET(std::string(prefix) + biasOption)->SetDouble(bias);

    std::set<std::string> styles;
    for (qsizetype i = 0; i < styles_.size(); ++i) {
        if (checked_[i].toBool()) styles.insert(styles_[i].toStdString());
    }
    std::vector<AssDialogue *> lines;
    const bool selectionOnly = enabled("Only Selection");
    for (int row = 0; row < grid_.lineCount(); ++row) {
        auto *line = grid_.dialogueAt(row);
        if (line->Comment || !styles.count(line->Style.get())
            || (selectionOnly && !grid_.selectedRows().contains(row)))
            continue;
        if (line->Start > line->End) {
            emit notice(tr("One of the lines in the file (%1) has negative duration. Aborting.").arg(row));
            return false;
        }
        lines.push_back(line);
    }
    if (lines.empty()) return false;
    std::sort(lines.begin(), lines.end(), [](auto *a, auto *b) { return a->Start < b->Start; });

    const int leadIn = number("Lead/IN");
    if (enabled("Enable/Lead/IN") && leadIn) {
        for (auto current = lines.begin(); current != lines.end(); ++current) {
            auto *line = *current;
            int start = line->Start - leadIn;
            for (auto previous = lines.begin(); previous != current; ++previous) {
                if (!line->CollidesWith(*previous)) start = std::max(start, int((*previous)->End));
            }
            line->Start = start;
        }
    }
    const int leadOut = number("Lead/OUT");
    if (enabled("Enable/Lead/OUT") && leadOut) {
        for (auto current = lines.begin(); current != lines.end(); ++current) {
            auto *line = *current;
            int end = int(std::min<qint64>(qint64(int(line->End)) + leadOut, std::numeric_limits<int>::max()));
            for (auto next = std::next(current); next != lines.end(); ++next) {
                if (!line->CollidesWith(*next)) end = std::min(end, int((*next)->Start));
            }
            line->End = end;
        }
    }
    if (enabled("Enable/Adjacent")) {
        const auto gap = number("Threshold/Adjacent Gap");
        const auto overlap = number("Threshold/Adjacent Overlap");
        for (size_t i = 1; i < lines.size(); ++i) {
            auto *previous = lines[i - 1];
            auto *current = lines[i];
            const int dist = current->Start - previous->End;
            if ((dist < 0 && -dist <= overlap) || (dist > 0 && dist <= gap)) {
                const int joined = previous->End + int(dist * bias);
                current->Start = joined;
                previous->End = joined;
            }
        }
    }
    if (canSnap && enabled(keyframeOption)) {
        auto frames = video_.sourceKeyframes();
        if (video_.hasVideo()) frames.push_back(video_.frameCount() - 1);
        const auto fps = video_.framerateSnapshot();
        const auto snap = [&](agi::Time &endpoint, agi::vfr::Time type, int before, int after) {
            const int frame = fps.FrameAtTime(endpoint, type);
            const int closest = closestKeyframe(frames, frame) - (type == agi::vfr::END ? 1 : 0);
            const int time = fps.TimeAtFrame(closest, type);
            if ((closest > frame && time - endpoint <= before)
                || (closest < frame && endpoint - time <= after))
                endpoint = time;
        };
        for (auto *line : lines) {
            snap(line->Start, agi::vfr::START, number("Threshold/Key Start Before"), number("Threshold/Key Start After"));
            snap(line->End, agi::vfr::END, number("Threshold/Key End Before"), number("Threshold/Key End After"));
        }
    }
    aegisub_qt::commit(&file_, tr("timing processor").toStdString(), AssFile::COMMIT_DIAG_TIME);
    return true;
}
