// ass_file.h first: agi::signal has a member named `slots`, which Qt's macros
// would mangle if a Qt header were parsed first (see docs/qt6-frontend.md #2).
#include "ass_file.h"

#include "ass_attachment.h"
#include "ass_dialogue.h"

#include "subtitle_grid_model.h"
#include "undo_manager.h"

// config::path (for the ffms2 index cache directory) and the same config.json
// the wxWidgets frontend uses.
#include "../../options.h"

#include "video_vm.h"

#include "audio_vm.h"

#include "../video_bridge.h"
#include "../commit_bridge.h"
#include "../qt_path.h"
#include "../aegisub_core.h"
#include "../ffmpegsource_common_qt.h"

#include <QRegularExpression>
#include <limits>

#include <libaegisub/ass/time.h>
#include <libaegisub/exception.h>
#include <libaegisub/fs.h>
#include <libaegisub/keyframe.h>
#include <libaegisub/log.h>
#include <libaegisub/path.h>
#include <libaegisub/vfr.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QVariantMap>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <string>
#include <vector>

namespace {

/// QML-friendly track list: each entry is {id, description, label}. `label` is
/// display-ready with a 1-based ordinal ("Track 2 — pcm_s16le").
QVariantList tracksToVariantList(const std::vector<aegisub_qt::MediaTrackInfo> &tracks) {
    QVariantList list;
    list.reserve(int(tracks.size()));
    for (size_t i = 0; i < tracks.size(); ++i) {
        QVariantMap track;
        track.insert(QStringLiteral("id"), tracks[i].id);
        track.insert(QStringLiteral("description"),
                     QString::fromStdString(tracks[i].description));
        track.insert(QStringLiteral("label"),
                     QStringLiteral("Track %1 \u2014 %2")
                         .arg(int(i) + 1)
                         .arg(QString::fromStdString(tracks[i].description)));
        list.append(track);
    }
    return list;
}

} // namespace

namespace {

/// Absolute, cleaned path for the file association stored in the project.
QString absolutePath(const QString &path) {
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

/// Replace `path` with `data` through a same-directory temporary file plus an
/// explicit commit. QSaveFile never falls back to a direct write here, so a
/// locked/failed target keeps its previous bytes, and no destructor can throw.
bool writeFileAtomically(const QString &path, const QByteArray &data, QString *error) {
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = QStringLiteral("Could not open the target file for writing: ") + path;
        return false;
    }
    if (file.write(data) != data.size()) {
        file.cancelWriting();
        if (error)
            *error = QStringLiteral("Could not write the temporary file for: ") + path;
        return false;
    }
    if (!file.commit()) {
        if (error)
            *error = QStringLiteral("Could not replace the target file: ") + path;
        return false;
    }
    return true;
}

/// Number of frame entries in a VFR timecodes file, so saving can reproduce the
/// full v2 list (and extend it to the video length without truncating it).
int timecodeEntryCount(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return 0;
    auto lines = file.readAll().split('\n');
    if (lines.isEmpty())
        return 0;
    int first = 0;
    while (first < lines.size() && lines[first].trimmed().isEmpty())
        ++first;
    if (first >= lines.size())
        return 0;
    auto header = lines[first].trimmed();
    if (header.startsWith("\xEF\xBB\xBF"))
        header = header.mid(3);
    if (header.startsWith("# timecode format v2")) {
        int count = 0;
        for (int i = first + 1; i < lines.size(); ++i) {
            const auto line = lines[i].trimmed();
            if (line.isEmpty())
                continue;
            bool ok = false;
            line.toInt(&ok);
            if (ok)
                ++count;
        }
        return count;
    }
    if (header.startsWith("# timecode format v1") || header.startsWith("Assume ")) {
        int max_end = -1;
        for (int i = first + 1; i < lines.size(); ++i) {
            const auto line = lines[i].trimmed();
            if (line.isEmpty() || line.startsWith('#'))
                continue;
            const auto chunks = QString::fromLatin1(line).split(',');
            if (chunks.size() != 3)
                continue;
            bool ok = false;
            const int end = chunks[1].trimmed().toInt(&ok);
            if (ok && end > max_end)
                max_end = end;
        }
        // v1_parse pushes frames 0..end inclusive plus the final frame time.
        return max_end + 2;
    }
    return 0;
}

/// Parse the Override AR "Custom..." syntax: decimal, ratio ("16:9") or
/// resolution ("853x480"). Values outside 0.5-5.0 are rejected like the wx
/// dialog does.
bool parseAspectRatioText(const QString &text, double *value) {
    const auto trimmed = text.trimmed();
    if (trimmed.isEmpty())
        return false;

    bool ok = false;
    const double direct = trimmed.toDouble(&ok);
    double parsed = 0.0;
    if (ok)
        parsed = direct;
    else {
        const auto chunks = trimmed.split(QRegularExpression(QStringLiteral("[:/xX]")));
        if (chunks.size() != 2)
            return false;
        bool num_ok = false;
        bool den_ok = false;
        const double num = chunks[0].trimmed().toDouble(&num_ok);
        const double den = chunks[1].trimmed().toDouble(&den_ok);
        if (!num_ok || !den_ok || den == 0.0)
            return false;
        parsed = num / den;
    }

    if (!std::isfinite(parsed) || parsed < 0.5 || parsed > 5.0)
        return false;
    if (value)
        *value = parsed;
    return true;
}

/// AR presets, matching wx's AspectRatio enum.
double aspectRatioForMode(int mode, double custom) {
    switch (mode) {
        case 1: return 4.0 / 3.0;
        case 2: return 16.0 / 9.0;
        case 3: return 2.35;
        case 4: return custom;
        default: return 0.0;
    }
}

} // namespace

namespace {

/// agi::fs::CreateDirectory can fail-fast in this environment (see
/// docs/qt6-frontend.md pitfall 5), and FFmpegSourceProvider creates the cache
/// directory itself while opening a file. Pre-create it with QDir so the
/// original provider only ever sees an existing directory.
void ensureFfms2CacheDirectory() {
#ifdef _WIN32
    try {
        if (!config::path)
            return;
        const QString directory =
            QString::fromStdWString(config::path->Decode("?local/ffms2cache").wstring());
        if (!QDir().mkpath(directory))
            qWarning() << "[video] could not create the ffms2 cache directory" << directory;
    } catch (...) {
        // Not being able to prepare the cache only means ffms2 will index the
        // file again on the next open; it must not abort opening the video.
    }
#endif
}

} // namespace

VideoViewModel::VideoViewModel(AssFile *file, SubtitleGridModel *gridModel,
                               UndoManager *undoManager, QObject *parent)
: QObject(parent)
, file_(file)
, grid_model_(gridModel)
, undo_manager_(undoManager)
, bridge_(std::make_unique<aegisub_qt::VideoBridge>())
{
    if (config::opt) {
        ffms_log_option_ = OPT_SUB("Provider/FFmpegSource/Log Level", &aegisub_qt::ApplyFfmsLogLevel);
        auto_seek_ = OPT_GET("Video/Subtitle Sync")->GetBool();
        auto_seek_option_ = OPT_SUB("Video/Subtitle Sync", [this] {
            setAutoSeekToActiveLine(OPT_GET("Video/Subtitle Sync")->GetBool());
        });
        overscan_mask_ = OPT_GET("Video/Overscan Mask")->GetBool();
        overscan_option_ = OPT_SUB("Video/Overscan Mask", [this] {
            const bool enabled = OPT_GET("Video/Overscan Mask")->GetBool();
            if (enabled == overscan_mask_)
                return;
            overscan_mask_ = enabled;
            emit overscanMaskChanged();
        });
        show_slider_keyframes_ = OPT_GET("Video/Slider/Show Keyframes")->GetBool();
        slider_keyframes_option_ = OPT_SUB("Video/Slider/Show Keyframes", [this] {
            const bool enabled = OPT_GET("Video/Slider/Show Keyframes")->GetBool();
            if (enabled == show_slider_keyframes_)
                return;
            show_slider_keyframes_ = enabled;
            emit showSliderKeyframesChanged();
        });
    }
    playback_timer_.setTimerType(Qt::PreciseTimer);
    connect(&playback_timer_, &QTimer::timeout, this, &VideoViewModel::onPlaybackTick);

    subtitle_reload_timer_.setSingleShot(true);
    connect(&subtitle_reload_timer_, &QTimer::timeout,
            this, &VideoViewModel::reloadSubtitlesAndRedraw);

    if (file_)
        commit_connection_ = file_->AddCommitListener(&VideoViewModel::onFileCommitted, this);
    if (undo_manager_)
        connect(undo_manager_, &UndoManager::restored, this, &VideoViewModel::onRestored);
    if (grid_model_)
        connect(grid_model_, &SubtitleGridModel::activeRowChanged,
                this, &VideoViewModel::onActiveRowChanged);
}

VideoViewModel::~VideoViewModel() {
    playback_timer_.stop();
    subtitle_reload_timer_.stop();
    bridge_.reset();
}

bool VideoViewModel::hasVideo() const { return bridge_->IsOpen(); }
QString VideoViewModel::videoName() const { return video_name_; }
QString VideoViewModel::filePath() const { return file_path_; }
int VideoViewModel::frameCount() const { return bridge_->FrameCount(); }
int VideoViewModel::currentFrame() const { return current_frame_; }
bool VideoViewModel::isPlaying() const { return playing_; }
QString VideoViewModel::lastError() const { return last_error_; }
bool VideoViewModel::autoSeekToActiveLine() const { return auto_seek_; }
double VideoViewModel::fps() const { return bridge_->FPS(); }
agi::vfr::Framerate VideoViewModel::framerateSnapshot() const { return bridge_->FramerateSnapshot(); }
int VideoViewModel::videoWidth() const { return bridge_->Width(); }
double VideoViewModel::sourceDisplayAspectRatio() const { return bridge_->DisplayAspectRatio(); }
std::vector<int> VideoViewModel::sourceKeyframes() const {
    if (hasVideo())
        return keyframe_frames_;
    return external_keyframes_;
}
int VideoViewModel::videoHeight() const { return bridge_->Height(); }

double VideoViewModel::displayAspectRatio() const {
    if (!hasVideo())
        return 0.0;
    if (aspect_ratio_mode_ == 0)
        return bridge_->NativeAspectRatio();
    if (aspect_ratio_mode_ == 4)
        return aspect_ratio_value_;
    return aspectRatioForMode(aspect_ratio_mode_, aspect_ratio_value_);
}

void VideoViewModel::storeAspectRatio() {
    if (!file_)
        return;
    file_->Properties.ar_mode = aspect_ratio_mode_;
    file_->Properties.ar_value = aspect_ratio_value_;
}

void VideoViewModel::applyProviderAspectRatio() {
    if (!hasVideo())
        return;
    const double dar = bridge_->ProviderAspectRatio();
    if (dar > 0.0) {
        // The wx frontend turns a positive provider DAR into Custom mode.
        aspect_ratio_mode_ = 4;
        aspect_ratio_value_ = std::clamp(dar, 0.5, 5.0);
    } else {
        aspect_ratio_mode_ = 0;
        aspect_ratio_value_ = 0.0;
    }
    storeAspectRatio();
    emit aspectRatioChanged();
}

void VideoViewModel::applyDocumentAspectRatio() {
    if (!hasVideo() || !file_)
        return;
    const int mode = std::clamp(int(file_->Properties.ar_mode), 0, 4);
    aspect_ratio_mode_ = mode;
    if (mode == 4)
        aspect_ratio_value_ = std::clamp(double(file_->Properties.ar_value), 0.5, 5.0);
    else if (mode == 0)
        aspect_ratio_value_ = bridge_->NativeAspectRatio();
    else
        aspect_ratio_value_ = aspectRatioForMode(mode, 0.0);
    storeAspectRatio();
    emit aspectRatioChanged();
}

void VideoViewModel::setAspectRatio(int mode) {
    if (!hasVideo() || mode < 0 || mode > 4 || mode == 4)
        return;
    aspect_ratio_mode_ = mode;
    aspect_ratio_value_ = mode == 0 ? bridge_->NativeAspectRatio()
                                    : aspectRatioForMode(mode, 0.0);
    aspect_ratio_value_ = std::clamp(aspect_ratio_value_, 0.5, 5.0);
    storeAspectRatio();
    emit aspectRatioChanged();
}

bool VideoViewModel::setCustomAspectRatio(const QString &text) {
    if (!hasVideo())
        return false;
    double value = 0.0;
    if (!parseAspectRatioText(text, &value))
        return false;
    aspect_ratio_mode_ = 4;
    aspect_ratio_value_ = std::clamp(value, 0.5, 5.0);
    storeAspectRatio();
    emit aspectRatioChanged();
    return true;
}

void VideoViewModel::setOverscanMask(bool enabled) {
    if (enabled == overscan_mask_)
        return;
    overscan_mask_ = enabled;
    if (config::opt) {
        OPT_SET("Video/Overscan Mask")->SetBool(enabled);
        aegisub_qt::FlushOptions();
    }
    emit overscanMaskChanged();
}

void VideoViewModel::setShowSliderKeyframes(bool enabled) {
    if (enabled == show_slider_keyframes_)
        return;
    show_slider_keyframes_ = enabled;
    if (config::opt) {
        OPT_SET("Video/Slider/Show Keyframes")->SetBool(enabled);
        aegisub_qt::FlushOptions();
    }
    emit showSliderKeyframesChanged();
}

void VideoViewModel::snapToScene() {
    if (!hasVideo() || !grid_model_ || keyframe_frames_.empty() || current_frame_ < 0)
        return;

    const int current = current_frame_;
    int previous = 0;
    int next = 0;
    if (current < keyframe_frames_.front()) {
        previous = 0;
        next = keyframe_frames_.front();
    } else if (current >= keyframe_frames_.back()) {
        previous = keyframe_frames_.back();
        next = frameCount();
    } else {
        const auto it = std::lower_bound(keyframe_frames_.begin(), keyframe_frames_.end(), current);
        if (*it == current) {
            previous = *it;
            next = (it + 1) != keyframe_frames_.end() ? *(it + 1) : frameCount();
        } else {
            previous = *(it - 1);
            next = *it;
        }
    }

    if (next <= 0)
        return;

    grid_model_->snapSelectionToRange(bridge_->TimeAtFrameStart(previous),
                                      bridge_->TimeAtFrameEnd(next - 1));
}

void VideoViewModel::clearTimecodesOverride() {
    has_external_timecodes_ = false;
    timecodes_file_.clear();
    external_timecodes_ = agi::vfr::Framerate{};
    emit timecodesChanged();
}

void VideoViewModel::clearKeyframesOverride() {
    has_external_keyframes_ = false;
    keyframes_file_.clear();
    external_keyframes_.clear();
    emit keyframesChanged();
}

bool VideoViewModel::loadTimecodesFile(const QString &path) {
    if (path.isEmpty()) {
        setError(QStringLiteral("No timecodes file selected"));
        return false;
    }
    const QFileInfo info(path);
    if (!info.isFile()) {
        setError(QStringLiteral("Timecodes file not found: ") + path);
        emit timecodesFileRejected(path);
        return false;
    }

    try {
        const agi::vfr::Framerate framerate(
            aegisub_qt::ToNativePath(info.absoluteFilePath()));
        external_timecodes_ = framerate;
        has_external_timecodes_ = true;
        timecodes_file_ = absolutePath(path);
        if (hasVideo())
            bridge_->SetExternalTimecodes(framerate);
        resetError();
        rebuildKeyframeData();
        emit timecodesChanged();
        emit timecodesFileUsed(timecodes_file_);
        return true;
    } catch (agi::fs::FileSystemError const &e) {
        setError(QStringLiteral("Could not read the timecodes file: ")
                 + QString::fromStdString(e.GetMessage()));
    } catch (agi::vfr::Error const &e) {
        setError(QStringLiteral("Failed to parse timecodes file: ")
                 + QString::fromStdString(e.GetMessage()));
    } catch (agi::Exception const &e) {
        setError(QStringLiteral("Failed to load timecodes file: ")
                 + QString::fromStdString(e.GetMessage()));
    } catch (std::exception const &e) {
        setError(QStringLiteral("Failed to load timecodes file: ")
                 + QString::fromUtf8(e.what()));
    } catch (...) {
        setError(QStringLiteral("Failed to load timecodes file"));
    }
    emit timecodesFileRejected(path);
    return false;
}

bool VideoViewModel::saveTimecodesFile(const QString &path) {
    if (path.isEmpty()) {
        setError(QStringLiteral("No timecodes file selected"));
        return false;
    }

    int count = has_external_timecodes_ ? timecodeEntryCount(timecodes_file_) : 0;
    if (hasVideo())
        count = std::max(count, frameCount());
    if (count <= 0) {
        setError(QStringLiteral("No timecodes are loaded"));
        return false;
    }

    const agi::vfr::Framerate framerate = hasVideo()
        ? bridge_->FramerateSnapshot()
        : external_timecodes_;
    if (!framerate.IsLoaded()) {
        setError(QStringLiteral("No timecodes are loaded"));
        return false;
    }

    // Same bytes agi::vfr::Framerate::Save() writes, but through QSaveFile so
    // no destructor can throw and a locked target keeps its old contents.
    QByteArray data("# timecode format v2\n");
    for (int frame = 0; frame < count; ++frame) {
        data += QByteArray::number(framerate.TimeAtFrame(frame));
        data += '\n';
    }

    QString error;
    if (!writeFileAtomically(path, data, &error)) {
        setError(error);
        return false;
    }
    resetError();
    emit timecodesFileUsed(absolutePath(path));
    return true;
}

void VideoViewModel::closeTimecodesFile() {
    if (!has_external_timecodes_ && timecodes_file_.isEmpty())
        return;
    has_external_timecodes_ = false;
    timecodes_file_.clear();
    external_timecodes_ = agi::vfr::Framerate{};
    if (hasVideo())
        bridge_->ClearExternalTimecodes();
    rebuildKeyframeData();
    emit timecodesChanged();
}

bool VideoViewModel::loadKeyframesFile(const QString &path) {
    if (path.isEmpty()) {
        setError(QStringLiteral("No keyframes file selected"));
        return false;
    }
    const QFileInfo info(path);
    if (!info.isFile()) {
        setError(QStringLiteral("Keyframes file not found: ") + path);
        emit keyframesFileRejected(path);
        return false;
    }

    try {
        auto frames = agi::keyframe::Load(aegisub_qt::ToNativePath(info.absoluteFilePath()));
        external_keyframes_ = std::move(frames);
        has_external_keyframes_ = true;
        keyframes_file_ = absolutePath(path);
        if (hasVideo())
            bridge_->SetExternalKeyframes(external_keyframes_);
        resetError();
        rebuildKeyframeData();
        emit keyframesChanged();
        emit keyframesFileUsed(keyframes_file_);
        return true;
    } catch (agi::fs::FileSystemError const &e) {
        setError(QStringLiteral("Could not read the keyframes file: ")
                 + QString::fromStdString(e.GetMessage()));
    } catch (agi::keyframe::KeyframeFormatParseError const &e) {
        setError(QStringLiteral("Failed to parse keyframes file: ")
                 + QString::fromStdString(e.GetMessage()));
    } catch (agi::keyframe::UnknownKeyframeFormatError const &e) {
        setError(QStringLiteral("Keyframes file in unknown format: ")
                 + QString::fromStdString(e.GetMessage()));
    } catch (agi::Exception const &e) {
        setError(QStringLiteral("Failed to load keyframes file: ")
                 + QString::fromStdString(e.GetMessage()));
    } catch (std::exception const &e) {
        setError(QStringLiteral("Failed to load keyframes file: ")
                 + QString::fromUtf8(e.what()));
    } catch (...) {
        setError(QStringLiteral("Failed to load keyframes file"));
    }
    emit keyframesFileRejected(path);
    return false;
}

bool VideoViewModel::saveKeyframesFile(const QString &path) {
    if (path.isEmpty()) {
        setError(QStringLiteral("No keyframes file selected"));
        return false;
    }

    std::vector<int> frames;
    if (has_external_keyframes_)
        frames = external_keyframes_;
    else if (hasVideo())
        frames = bridge_->GetKeyframes();
    if (frames.empty()) {
        setError(QStringLiteral("No keyframes are loaded"));
        return false;
    }

    QByteArray data("# keyframe format v1\nfps 0\n");
    for (int frame : frames) {
        data += QByteArray::number(frame);
        data += '\n';
    }

    QString error;
    if (!writeFileAtomically(path, data, &error)) {
        setError(error);
        return false;
    }
    resetError();
    emit keyframesFileUsed(absolutePath(path));
    return true;
}

void VideoViewModel::closeKeyframesFile() {
    if (!has_external_keyframes_ && keyframes_file_.isEmpty())
        return;
    has_external_keyframes_ = false;
    keyframes_file_.clear();
    external_keyframes_.clear();
    if (hasVideo())
        bridge_->ClearExternalKeyframes();
    rebuildKeyframeData();
    emit keyframesChanged();
}

int VideoViewModel::currentTimeMs() const {
    if (!hasVideo() || current_frame_ < 0)
        return 0;
    return bridge_->TimeAtFrame(current_frame_);
}

QString VideoViewModel::currentTimeText() const {
    return QString::fromStdString(agi::Time(currentTimeMs()).GetAssFormatted());
}

void VideoViewModel::setZoomPercent(int percent) {
    if ((percent != 0 && percent != 50 && percent != 100 && percent != 200) ||
        zoom_percent_ == percent)
        return;
    zoom_percent_ = percent;
    emit zoomPercentChanged();
}

void VideoViewModel::setAutoSeekToActiveLine(bool enabled) {
    if (config::opt && OPT_GET("Video/Subtitle Sync")->GetBool() != enabled) {
        OPT_SET("Video/Subtitle Sync")->SetBool(enabled);
        aegisub_qt::FlushOptions();
        return;
    }
    if (auto_seek_ == enabled)
        return;

    auto_seek_ = enabled;
    emit autoSeekToActiveLineChanged();

    if (enabled && hasVideo() && !playing_)
        seekToActiveLine();
}

bool VideoViewModel::openVideo(const QUrl &url) {
    if (url.isLocalFile())
        return openLocalPathImpl(url.toLocalFile(), -1, true);
    setError(QStringLiteral("Only local files are supported"));
    return false;
}

bool VideoViewModel::openLocalPath(const QString &path) {
    return openLocalPathImpl(path, -1, false);
}

bool VideoViewModel::openLocalPathWithTrack(const QString &path, int trackId) {
    if (trackId < 0) {
        setError(QStringLiteral("No video track selected"));
        return false;
    }
    return openLocalPathImpl(path, trackId, false);
}

void VideoViewModel::cancelPendingTrackSelection() {
    pending_track_path_.clear();
}

bool VideoViewModel::openLocalPathImpl(const QString &path, int trackId, bool interactive) {
    if (path.isEmpty()) {
        setError(QStringLiteral("No video path given"));
        return false;
    }

    const QFileInfo info(path);
    if (!info.isFile()) {
        setError(QStringLiteral("Video file not found: ") + path);
        return false;
    }

    ensureFfms2CacheDirectory();

    // Two-phase track selection: probe the container first (cheap, no index),
    // ask QML for a track if there is more than one and the caller is an
    // interactive menu action, then open with the chosen ffms2 track id. The
    // provider therefore never has to ask the user itself (no wx dialog).
    const auto native_path = aegisub_qt::ToNativePath(info.absoluteFilePath());
    std::string probe_error;
    const auto tracks = aegisub_qt::VideoBridge::ProbeVideoTracks(native_path, &probe_error);
    if (tracks.empty() && !probe_error.empty()) {
        setError(QString::fromStdString(probe_error));
        return false;
    }

    int chosen_track = trackId;
    if (chosen_track < 0) {
        if (interactive && tracks.size() > 1) {
            pending_track_path_ = info.absoluteFilePath();
            emit trackSelectionRequired(pending_track_path_, QStringLiteral("video"),
                                        tracksToVariantList(tracks));
            return false;
        }
        if (!tracks.empty())
            chosen_track = tracks.front().id;
    }
    pending_track_path_.clear();

    std::string error;
    if (!bridge_->OpenFile(native_path, &error, chosen_track)) {
        setError(QString::fromStdString(error));
        return false;
    }

    file_path_ = info.absoluteFilePath();
    onVideoOpened(info.fileName());
    applyProviderAspectRatio();

    if (audio_vm_)
        audio_vm_->updateAudioFromVideo(file_path_, !config::opt || OPT_GET("Video/Open Audio")->GetBool());

    emit fileOpened(file_path_);
    return true;
}

bool VideoViewModel::openDummyVideo(int width, int height, double fps_value, int length) {
    int resolved_width = width;
    int resolved_height = height;
    if (resolved_width <= 0 || resolved_height <= 0) {
        if (file_) {
            resolved_width = file_->GetScriptInfoAsInt("PlayResX");
            resolved_height = file_->GetScriptInfoAsInt("PlayResY");
        }
    }
    if (resolved_width <= 0 || resolved_height <= 0) {
        resolved_width = config::opt
            ? int(std::clamp<int64_t>(OPT_GET("Subtitle/Default Resolution/Width")->GetInt(), 1, 16384))
            : 1280;
        resolved_height = config::opt
            ? int(std::clamp<int64_t>(OPT_GET("Subtitle/Default Resolution/Height")->GetInt(), 1, 16384))
            : 720;
    }

    if (fps_value <= 0.0)
        fps_value = 23.976;
    if (length <= 0)
        length = 36000;

    std::string error;
    if (!bridge_->OpenDummy(resolved_width, resolved_height, fps_value, length, &error)) {
        setError(QString::fromStdString(error));
        return false;
    }

    file_path_.clear();
    onVideoOpened(QStringLiteral("Dummy %1x%2 @ %3 fps")
                      .arg(resolved_width)
                      .arg(resolved_height)
                      .arg(fps_value, 0, 'f', 3));
    // Like the wx frontend, a positive provider DAR selects Custom.
    applyProviderAspectRatio();
    if (audio_vm_)
        audio_vm_->updateAudioFromVideo({}, false);
    return true;
}

void VideoViewModel::closeVideo() {
    // Also stops a synced audio playback (see stopPlayback()).
    stopPlayback();
    subtitle_reload_timer_.stop();
    visual_reload_pending_ = false;

    bridge_->Close();

    video_name_.clear();
    file_path_.clear();
    current_frame_ = -1;
    pending_track_path_.clear();

    // External timecodes/keyframes outlive the video (the wx project keeps
    // them); provider-derived keyframes stay visible as well, matching the
    // original CloseVideo() which does not clear them.
    updateCurrentFrameIsKeyframe();

    // CloseVideo() drops the project's aspect ratio override.
    aspect_ratio_mode_ = 0;
    aspect_ratio_value_ = 0.0;
    storeAspectRatio();
    emit aspectRatioChanged();

    emit hasVideoChanged();
    emit videoNameChanged();
    emit videoInfoChanged();
    emit currentFrameChanged();
    emit frameReady(QImage());
}

void VideoViewModel::seekFrame(int frame) {
    if (!hasVideo())
        return;

    // A manual seek stops the transport on both sides of an A/V sync; a half
    // stopped pair (video paused while the audio still runs) must not happen.
    if (playing_)
        stopPlayback();

    const int last = frameCount() - 1;
    const int target = std::clamp(frame, 0, last);

    setCurrentFrame(target, true);
}

void VideoViewModel::stepFrame(int delta) {
    if (!hasVideo())
        return;

    stopPlayback();
    seekFrame(current_frame_ + delta);
}

void VideoViewModel::stepFrameLarge(int direction) {
    const int count = frameCount();
    if (direction == 0 || count <= 0)
        return;

    const qint64 configured = config::opt ? OPT_GET("Video/Slider/Fast Jump Step")->GetInt() : 10;
    const qint64 step = std::clamp<qint64>(configured, 1, 1000);
    const qint64 target = qint64(current_frame_) + (direction < 0 ? -step : step);
    seekFrame(int(std::clamp<qint64>(target, 0, count - 1)));
}

void VideoViewModel::seekToTimeMs(int ms) {
    if (!hasVideo())
        return;
    seekFrame(bridge_->FrameAtTime(ms));
}

bool VideoViewModel::jumpTo(const QString &value) {
    if (!hasVideo() || frameCount() <= 0)
        return false;

    const QString input = value.trimmed();
    static const QRegularExpression framePattern(QStringLiteral("\\A[0-9]+\\z"));
    if (framePattern.match(input).hasMatch()) {
        bool ok = false;
        const int frame = input.toInt(&ok);
        if (!ok || frame >= frameCount())
            return false;
        seekFrame(frame);
        return true;
    }

    static const QRegularExpression timePattern(
        QStringLiteral("\\A([0-9]+):([0-5][0-9]):([0-5][0-9])\\.([0-9]{2})\\z"));
    const auto match = timePattern.match(input);
    if (!match.hasMatch())
        return false;

    bool ok = false;
    const int hours = match.captured(1).toInt(&ok);
    if (!ok)
        return false;
    const qint64 ms = hours * 3600000LL + match.captured(2).toInt() * 60000LL
        + match.captured(3).toInt() * 1000LL + match.captured(4).toInt() * 10LL;
    if (ms > std::numeric_limits<int>::max())
        return false;
    const int frame = bridge_->FrameAtTime(int(ms));
    if (frame < 0 || frame >= frameCount())
        return false;
    seekFrame(frame);
    return true;
}

void VideoViewModel::seekToActiveLine() {
    if (!hasVideo())
        return;

    const int start_ms = activeLineStartMs();
    if (start_ms < 0)
        return;

    // START semantics: land on the first frame on which the line is visible.
    seekFrame(bridge_->FrameAtTimeStart(start_ms));
}

void VideoViewModel::seekToActiveLineEnd() {
    if (!hasVideo() || !grid_model_)
        return;
    if (const auto *line = grid_model_->getActiveDialogue())
        seekFrame(bridge_->FrameAtTimeEnd(line->End));
}

void VideoViewModel::togglePlay() {
    if (!hasVideo())
        return;

    if (playing_) {
        stopPlayback();
        return;
    }

    if (current_frame_ >= frameCount() - 1)
        seekFrame(0);

    // Prefer the audio clock: when an audio track is open, start it at the
    // current video position and let its playback position drive the frames.
    // Long playbacks then cannot drift apart (wall-clock + decode jitter would
    // accumulate on the video side).
    audio_sync_ = audio_vm_ && audio_vm_->hasAudio() && audio_vm_->playFrom(currentTimeMs());

    playing_ = true;
    playback_start_ms_ = currentTimeMs();
    playback_elapsed_.start();

    const double frames_per_second = fps() > 0.0 ? fps() : 24.0;
    playback_timer_.start(std::max(1, int(1000.0 / frames_per_second + 0.5)));
    emit isPlayingChanged();
}

void VideoViewModel::setAudioViewModel(AudioViewModel *audio) {
    if (audio_vm_ == audio)
        return;

    if (audio_vm_)
        disconnect(audio_vm_, nullptr, this, nullptr);

    audio_vm_ = audio;
    if (!audio_vm_)
        return;

    connect(audio_vm_, &AudioViewModel::audioChanged,
            this, &VideoViewModel::onAudioAvailabilityChanged);
    connect(audio_vm_, &AudioViewModel::linePlaybackStarted,
            this, &VideoViewModel::onAudioLinePlaybackStarted);
}

int VideoViewModel::frameAtTimeMs(int ms, bool end) const {
    if (!hasVideo())
        return 0;
    return end ? bridge_->FrameAtTimeEnd(ms) : bridge_->FrameAtTimeStart(ms);
}

int VideoViewModel::timeAtFrameMs(int frame, bool end) const {
    if (!hasVideo())
        return 0;
    return end ? bridge_->TimeAtFrameEnd(frame) : bridge_->TimeAtFrameStart(frame);
}

void VideoViewModel::handleDocumentReload() {
    if (!hasVideo())
        return;
    reloadSubtitlesAndRedraw();
}

void VideoViewModel::onVideoOpened(const QString &name) {
    video_name_ = name;
    resetError();

    stopPlayback();
    current_frame_ = -1;
    pending_track_path_.clear();

    if (file_ && !file_path_.isEmpty() && config::opt &&
        OPT_GET("Subtitle/Default Resolution/Auto")->GetBool() &&
        videoWidth() > 0 && videoHeight() > 0) {
        const bool missingX = file_->GetScriptInfoAsInt("PlayResX") <= 0;
        const bool missingY = file_->GetScriptInfoAsInt("PlayResY") <= 0;
        if (missingX) file_->SetScriptInfo("PlayResX", std::to_string(videoWidth()));
        if (missingY) file_->SetScriptInfo("PlayResY", std::to_string(videoHeight()));
        if (missingX || missingY)
            aegisub_qt::commit(file_, "set script resolution from video", AssFile::COMMIT_SCRIPTINFO);
    }
    subtitle_reload_timer_.stop();
    visual_reload_pending_ = false;
    loadSubtitleTrack();

    // Opening a video resets both external overrides (the wx project drops the
    // timecodes/keyframes file associations at the same point).
    clearTimecodesOverride();
    clearKeyframesOverride();
    rebuildKeyframes();

    emit hasVideoChanged();
    emit videoNameChanged();
    emit videoInfoChanged();
    emit currentFrameChanged();

    // Open on the active line (like the wxWidgets frontend's auto-seek), or on
    // the first frame when no line is selected.
    const int start_ms = auto_seek_ ? activeLineStartMs() : -1;
    if (start_ms >= 0)
        seekFrame(bridge_->FrameAtTimeStart(start_ms));
    else
        seekFrame(0);
}

void VideoViewModel::setCurrentFrame(int frame, bool redraw) {
    if (current_frame_ == frame) {
        if (redraw)
            renderCurrentFrame();
        return;
    }

    current_frame_ = frame;
    updateCurrentFrameIsKeyframe();
    emit currentFrameChanged();

    if (redraw)
        renderCurrentFrame();
}

QVariantList VideoViewModel::keyframeTimesMs() const {
    QVariantList list;
    list.reserve(int(keyframe_times_ms_.size()));
    for (int ms : keyframe_times_ms_)
        list.append(ms);
    return list;
}

QVariantList VideoViewModel::keyframeFrames() const {
    QVariantList list;
    list.reserve(int(keyframe_frames_.size()));
    for (int frame : keyframe_frames_)
        list.append(frame);
    return list;
}

int VideoViewModel::keyframeCount() const {
    return int(keyframe_times_ms_.size());
}

bool VideoViewModel::currentFrameIsKeyframe() const { return current_frame_is_keyframe_; }

std::vector<int> const &VideoViewModel::keyframeTimesMsVector() const {
    return keyframe_times_ms_;
}

void VideoViewModel::rebuildKeyframes() { rebuildKeyframeData(); }

void VideoViewModel::rebuildKeyframeData() {
    keyframe_frames_.clear();
    keyframe_times_ms_.clear();

    if (hasVideo()) {
        keyframe_frames_ = bridge_->GetEffectiveKeyframeFrames();
        keyframe_times_ms_ = bridge_->GetKeyframeTimesMs();
    } else if (has_external_keyframes_) {
        // No provider to clamp against; keep the file's frames sorted/unique.
        keyframe_frames_ = external_keyframes_;
        std::sort(keyframe_frames_.begin(), keyframe_frames_.end());
        keyframe_frames_.erase(std::unique(keyframe_frames_.begin(), keyframe_frames_.end()),
                               keyframe_frames_.end());
        if (has_external_timecodes_ && external_timecodes_.IsLoaded()) {
            for (int frame : keyframe_frames_) {
                const int ms = std::max(0, external_timecodes_.TimeAtFrame(frame, agi::vfr::START));
                if (!keyframe_times_ms_.empty() && ms <= keyframe_times_ms_.back())
                    continue;
                keyframe_times_ms_.push_back(ms);
            }
        }
    }

    emit keyframeTimesChanged();
    updateCurrentFrameIsKeyframe();
}

void VideoViewModel::updateCurrentFrameIsKeyframe() {
    bool is_keyframe = false;
    if (hasVideo() && current_frame_ >= 0 && !keyframe_frames_.empty()) {
        // Query the raw 0-based frame list: the millisecond projection is not
        // injective (VFR can map two frames to the same ms) and clamps the
        // first frame's negative START time to 0.
        is_keyframe = std::binary_search(keyframe_frames_.begin(), keyframe_frames_.end(),
                                         current_frame_);
    }

    if (is_keyframe == current_frame_is_keyframe_)
        return;
    current_frame_is_keyframe_ = is_keyframe;
    emit currentFrameIsKeyframeChanged();
}

void VideoViewModel::renderCurrentFrame() {
    if (!hasVideo() || current_frame_ < 0)
        return;

    std::string error;
    if (!bridge_->DecodeFrame(current_frame_, currentTimeMs(), &error)) {
        setError(QString::fromStdString(error));
        return;
    }

    const int width = bridge_->FrameWidth();
    const int height = bridge_->FrameHeight();
    const size_t line_bytes = size_t(width) * 4;
    const auto &data = bridge_->FrameData();
    if (width <= 0 || height <= 0 || data.size() < line_bytes * size_t(height)) {
        setError(QStringLiteral("The decoded frame has an unexpected size"));
        return;
    }

    // Format_ARGB32 on Windows (little endian) maps straight onto the provider's
    // BGRA8 bytes, so this is a plain row copy; pitch is already width * 4.
    QImage image(width, height, QImage::Format_ARGB32);
    if (image.isNull()) {
        setError(QStringLiteral("Could not allocate the video frame image"));
        return;
    }

    for (int y = 0; y < height; ++y) {
        std::memcpy(image.scanLine(y), data.data() + size_t(y) * line_bytes, line_bytes);
    }

    // libass' blender writes 0 into the alpha byte of the pixels it touches,
    // while the preview is always opaque; force alpha back to 255. In
    // Format_ARGB32 the alpha channel is the high byte of each QRgb.
    auto *pixels = reinterpret_cast<QRgb *>(image.bits());
    const int pixel_count = width * height;
    for (int i = 0; i < pixel_count; ++i)
        pixels[i] |= 0xFF000000u;

    if (bridge_->FrameFlipped())
        image = image.mirrored(false, true);

    emit frameReady(image);
}

void VideoViewModel::setError(const QString &message) {
    if (last_error_ == message)
        return;
    last_error_ = message;
    LOG_E("qt/video") << message.toStdString();
    emit lastErrorChanged();
}

void VideoViewModel::resetError() {
    if (last_error_.isEmpty())
        return;
    last_error_.clear();
    emit lastErrorChanged();
}

void VideoViewModel::stopPlayback() {
    if (!playing_)
        return;

    playing_ = false;
    playback_timer_.stop();
    // A synced audio playback belongs to this transport: stop it as well so the
    // sound never keeps going while the picture is paused/stopped.
    if (audio_sync_ && audio_vm_)
        audio_vm_->stop();
    audio_sync_ = false;
    emit isPlayingChanged();
}

void VideoViewModel::onPlaybackTick() {
    if (!playing_ || !hasVideo())
        return;

    int target_ms = 0;

    if (audio_sync_ && audio_vm_) {
        // The audio player is the master clock. If it stopped on its own (end of
        // the stream, Play Line, Close Audio) the video stops where it is.
        if (!audio_vm_->isPlaying()) {
            stopPlayback();
            return;
        }
        target_ms = audio_vm_->playbackTimeMs();
    } else {
        // Wall-clock driven: a late timer tick skips a frame instead of slowing
        // the video down.
        target_ms = playback_start_ms_ + int(playback_elapsed_.elapsed());
    }

    const int last = frameCount() - 1;
    const int frame = bridge_->FrameAtTime(target_ms);

    if (frame >= last) {
        setCurrentFrame(last, true);
        stopPlayback();
        return;
    }

    setCurrentFrame(frame, true);
}

void VideoViewModel::onAudioAvailabilityChanged() {
    // Close Audio while a synced playback is running: there is no clock left to
    // follow, so stop cleanly instead of switching clocks mid-playback.
    if (playing_ && audio_sync_ && (!audio_vm_ || !audio_vm_->hasAudio()))
        stopPlayback();
}

void VideoViewModel::onAudioLinePlaybackStarted() {
    // Play Line takes over the audio device: pause the video transport instead
    // of letting the two fight over it.
    if (playing_)
        stopPlayback();
}

int VideoViewModel::activeLineStartMs() const {
    if (!grid_model_)
        return -1;

    const AssDialogue *line = grid_model_->getActiveDialogue();
    if (!line)
        return -1;

    return static_cast<int>(line->Start);
}

void VideoViewModel::onFileCommitted(int, const AssDialogue *) {
    if (!hasVideo())
        return;
    scheduleSubtitleReload();
}

void VideoViewModel::onRestored() {
    if (!hasVideo())
        return;

    // Undo/redo swaps the whole AssFile and other listeners rebuild their
    // indices after us; defer one event loop iteration before touching it.
    QTimer::singleShot(0, this, [this] {
        if (hasVideo())
            reloadSubtitlesAndRedraw();
    });
}

void VideoViewModel::onActiveRowChanged() {
    if (!hasVideo() || !auto_seek_ || playing_)
        return;
    seekToActiveLine();
}

void VideoViewModel::scheduleSubtitleReload() {
    // EditBox commits once per typed character; do not delay pending visual edits.
    if (!visual_reload_pending_)
        subtitle_reload_timer_.start(100);
}

void VideoViewModel::scheduleVisualSubtitleRefresh() {
    if (!hasVideo() || visual_reload_pending_)
        return;
    visual_reload_pending_ = true;
    subtitle_reload_timer_.start(16);
}

void VideoViewModel::flushVisualSubtitleRefresh() {
    if (visual_reload_pending_)
        reloadSubtitlesAndRedraw();
}

QSize VideoViewModel::scriptResolution() const {
    const int x = file_ ? file_->GetScriptInfoAsInt("PlayResX") : 0;
    const int y = file_ ? file_->GetScriptInfoAsInt("PlayResY") : 0;
    return {x > 0 ? x : (videoWidth() > 0 ? videoWidth() : 384),
            y > 0 ? y : (videoHeight() > 0 ? videoHeight() : 288)};
}

void VideoViewModel::loadSubtitleTrack() {
    if (!file_)
        return;
    const bool missing_x = file_->GetScriptInfoAsInt("PlayResX") <= 0;
    const bool missing_y = file_->GetScriptInfoAsInt("PlayResY") <= 0;
    if (!missing_x && !missing_y) {
        bridge_->LoadSubtitles(file_);
        return;
    }
    // Keep the libass preview and overlay in the same script space without
    // writing missing headers into the editable document or its undo history.
    const auto res = scriptResolution();
    AssFile preview(*file_);
    if (missing_x)
        preview.SetScriptInfo("PlayResX", std::to_string(res.width()));
    if (missing_y)
        preview.SetScriptInfo("PlayResY", std::to_string(res.height()));
    bridge_->LoadSubtitles(&preview);
}

void VideoViewModel::reloadSubtitlesAndRedraw() {
    subtitle_reload_timer_.stop();
    visual_reload_pending_ = false;
    if (!hasVideo() || !file_)
        return;
    loadSubtitleTrack();
    renderCurrentFrame();
}
