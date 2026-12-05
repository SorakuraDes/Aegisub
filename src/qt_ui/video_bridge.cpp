#include "video_bridge.h"

#include "ffmpegsource_common_qt.h"

#include "include/aegisub/subtitles_provider.h"
#include "include/aegisub/video_provider.h"

#include "qt_background_runner.h"
#include "subtitles_provider_libass.h"
#include "video_frame.h"
#include "video_provider_dummy.h"

#include <libaegisub/background_runner.h>
#include <libaegisub/color.h>
#include <libaegisub/exception.h>
#include <libaegisub/fs.h>
#include <libaegisub/log.h>
#include <libaegisub/make_unique.h>
#include <libaegisub/vfr.h>

#include <algorithm>
#include <cstring>
#include <exception>
#include <mutex>

// The original factories live in the global namespace and have no headers.
std::unique_ptr<VideoProvider> CreateFFmpegSourceVideoProvider(
    agi::fs::path const &path, std::string const &colormatrix, agi::BackgroundRunner *br);
std::unique_ptr<VideoProvider> CreateCacheVideoProvider(std::unique_ptr<VideoProvider> provider);

namespace {

/// Installs the ffms2 track selector for the duration of one provider creation.
///
/// The Qt copy of FFmpegSourceProvider::AskForTrackSelection() consults it
/// instead of popping the original wxWidgets choice dialog, so the Qt process
/// never needs a wxApp for multi-track files.
class TrackSelectorGuard {
public:
    explicit TrackSelectorGuard(int preferred_track) {
        aegisub_qt::SetTrackSelector(
            [preferred_track](aegisub_qt::MediaKind,
                              const std::vector<aegisub_qt::MediaTrackInfo> &tracks) {
                if (preferred_track >= 0)
                    return preferred_track;
                return tracks.empty() ? -1 : tracks.front().id;
            });
    }

    ~TrackSelectorGuard() { aegisub_qt::ClearTrackSelector(); }

    TrackSelectorGuard(TrackSelectorGuard const &) = delete;
    TrackSelectorGuard &operator=(TrackSelectorGuard const &) = delete;
};

/// Keyframe start times in milliseconds (agi::vfr::START semantics), ascending
/// and de-duplicated.

/// Repack a provider frame into the tightly packed BGRA layout libass assumes.
/// The original subtitles_provider_libass.cpp ignores VideoFrame::pitch, so
/// this must happen before DrawSubtitles (see docs/qt6-frontend.md #32).
void packTight(VideoFrame &frame) {
    const size_t tight_pitch = frame.width * 4;
    if (frame.pitch == tight_pitch)
        return;
    std::vector<unsigned char> packed(tight_pitch * frame.height);
    for (size_t y = 0; y < frame.height; ++y) {
        std::memcpy(packed.data() + y * tight_pitch,
                    frame.data.data() + y * frame.pitch,
                    tight_pitch);
    }
    frame.data.swap(packed);
    frame.pitch = tight_pitch;
}

} // namespace

namespace aegisub_qt {

struct VideoBridge::Impl {
    std::unique_ptr<agi::BackgroundRunner> runner;
    std::unique_ptr<VideoProvider> provider;
    std::unique_ptr<SubtitlesProvider> subtitles;
    VideoFrame frame;

    /// Frame rate reported by the video provider (unloaded when closed).
    agi::vfr::Framerate provider_fps;
    /// Frame rate every time/frame conversion must use: an external timecodes
    /// file when one is loaded, otherwise provider_fps.
    agi::vfr::Framerate effective_fps;
    bool external_timecodes = false;

    /// Raw keyframes from the provider / the loaded keyframe file.
    std::vector<int> provider_keyframe_frames;
    std::vector<int> external_keyframe_frames;
    bool external_keyframes = false;

    /// 0-based, sorted, de-duplicated keyframes inside [0, frame count).
    std::vector<int> effective_keyframe_frames;
    /// Effective keyframe start times in milliseconds (ascending, no dups).
    std::vector<int> keyframe_times_ms;

    Impl()
    : runner(agi::make_unique<QtBackgroundRunner>())
    {
    }
};

/// Rebuild the effective keyframe table from whichever source is active.
void VideoBridge::rebuildKeyframeData() {
    impl_->effective_keyframe_frames.clear();
    impl_->keyframe_times_ms.clear();

    if (!impl_->provider)
        return;

    const int frame_count = impl_->provider->GetFrameCount();
    const auto &source = impl_->external_keyframes
        ? impl_->external_keyframe_frames
        : impl_->provider_keyframe_frames;

    std::vector<int> frames;
    frames.reserve(source.size());
    for (int frame : source) {
        if (frame >= 0 && frame < frame_count)
            frames.push_back(frame);
    }
    std::sort(frames.begin(), frames.end());
    frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
    impl_->effective_keyframe_frames = frames;

    if (!impl_->effective_fps.IsLoaded())
        return;

    impl_->keyframe_times_ms.reserve(frames.size());
    for (int frame : frames) {
        // agi::vfr::START semantics gives the time at which a line starting on
        // this frame is first visible; for the first frame that can be slightly
        // negative, which is clamped to 0 for drawing/snapping.
        const int ms = std::max(0, impl_->effective_fps.TimeAtFrame(frame, agi::vfr::START));
        if (!impl_->keyframe_times_ms.empty() && ms <= impl_->keyframe_times_ms.back())
            continue;
        impl_->keyframe_times_ms.push_back(ms);
    }
}

/// Drop the effective frame rate back to the provider's own timecodes.
void VideoBridge::resetEffectiveFramerate() {
    impl_->effective_fps = impl_->provider ? impl_->provider_fps
                                           : agi::vfr::Framerate{};
}

VideoBridge::VideoBridge()
: impl_(agi::make_unique<Impl>())
{
}

VideoBridge::~VideoBridge() {
    // The providers store a raw pointer to the runner, so drop them first.
    impl_->subtitles.reset();
    impl_->provider.reset();
}

void VideoBridge::Initialize() {
    static std::once_flag once;
    std::call_once(once, [] {
        // Initialises the libass library and kicks off the (slow) font index
        // build on libaegisub's background dispatch thread.
        libass::CacheFonts();
    });
}

bool VideoBridge::OpenFile(agi::fs::path const &path, std::string *error,
                           int preferredTrack) {
    Close();
    Initialize();

#ifdef WITH_FFMS2
    try {
        // No colormatrix override on the first open; ffms2 converts using the
        // colour space it reads from the container, exactly like the wx
        // frontend when it has no previous provider to inherit one from.
        // The guard makes multi-track files pick a track without a wx dialog.
        TrackSelectorGuard selector(preferredTrack);
        auto provider = CreateFFmpegSourceVideoProvider(path, {}, impl_->runner.get());
        if (!provider) {
            if (error)
                *error = "Failed to create the FFmpegSource video provider";
            return false;
        }
        impl_->provider = CreateCacheVideoProvider(std::move(provider));
        impl_->provider_fps = impl_->provider->GetFPS();
        impl_->provider_keyframe_frames = impl_->provider->GetKeyFrames();
        // A new video always starts from the provider's own timecodes/frames;
        // external files are re-loaded afterwards when the project references
        // them.
        impl_->external_timecodes = false;
        impl_->external_keyframes = false;
        impl_->external_keyframe_frames.clear();
        resetEffectiveFramerate();
        rebuildKeyframeData();
        return true;
    } catch (agi::UserCancelException const &) {
        impl_->provider.reset();
        impl_->provider_fps = agi::vfr::Framerate{};
        resetEffectiveFramerate();
        rebuildKeyframeData();
        if (error)
            error->clear();
        return false;
    } catch (agi::Exception const &ex) {
        impl_->provider.reset();
        impl_->provider_fps = agi::vfr::Framerate{};
        resetEffectiveFramerate();
        rebuildKeyframeData();
        if (error)
            *error = ex.GetMessage();
        return false;
    } catch (std::exception const &ex) {
        impl_->provider.reset();
        impl_->provider_fps = agi::vfr::Framerate{};
        resetEffectiveFramerate();
        rebuildKeyframeData();
        if (error)
            *error = ex.what();
        return false;
    }
#else
    if (error)
        *error = "This build has no ffms2 support";
    return false;
#endif
}

std::vector<MediaTrackInfo> VideoBridge::ProbeVideoTracks(agi::fs::path const &path,
                                                          std::string *error) {
    std::vector<MediaTrackInfo> tracks;
    ProbeTracks(path, MediaKind::Video, &tracks, error);
    return tracks;
}

bool VideoBridge::OpenDummy(int width, int height, std::string const &fps, int frame_count,
                            int red, int green, int blue, bool pattern, std::string *error) {
    Close();
    Initialize();

    agi::vfr::Framerate framerate;
    if (!DummyVideoProvider::TryParseFramerate(fps, framerate) || !framerate.IsLoaded()) {
        if (error)
            *error = "Invalid frame rate: " + fps;
        return false;
    }
    if (width <= 0 || height <= 0 || frame_count <= 0) {
        if (error)
            *error = "Invalid dummy video parameters";
        return false;
    }

    try {
        impl_->provider = agi::make_unique<DummyVideoProvider>(
            framerate, frame_count, width, height,
            agi::Color(static_cast<unsigned char>(std::clamp(red, 0, 255)),
                       static_cast<unsigned char>(std::clamp(green, 0, 255)),
                       static_cast<unsigned char>(std::clamp(blue, 0, 255))),
            pattern);
        // The dummy provider reports no keyframes (GetKeyFrames() == {}).
        impl_->provider_fps = impl_->provider->GetFPS();
        impl_->provider_keyframe_frames.clear();
        impl_->external_timecodes = false;
        impl_->external_keyframes = false;
        impl_->external_keyframe_frames.clear();
        resetEffectiveFramerate();
        rebuildKeyframeData();
        return true;
    } catch (agi::Exception const &ex) {
        impl_->provider.reset();
        impl_->provider_fps = agi::vfr::Framerate{};
        resetEffectiveFramerate();
        rebuildKeyframeData();
        if (error)
            *error = ex.GetMessage();
        return false;
    } catch (std::exception const &ex) {
        impl_->provider.reset();
        impl_->provider_fps = agi::vfr::Framerate{};
        resetEffectiveFramerate();
        rebuildKeyframeData();
        if (error)
            *error = ex.what();
        return false;
    }
}

void VideoBridge::Close() {
    impl_->provider.reset();
    impl_->subtitles.reset();
    impl_->frame = VideoFrame{};
    impl_->provider_fps = agi::vfr::Framerate{};
    impl_->effective_fps = agi::vfr::Framerate{};
    impl_->external_timecodes = false;
    impl_->provider_keyframe_frames.clear();
    impl_->external_keyframe_frames.clear();
    impl_->external_keyframes = false;
    impl_->effective_keyframe_frames.clear();
    impl_->keyframe_times_ms.clear();
}

bool VideoBridge::IsOpen() const { return impl_->provider != nullptr; }

int VideoBridge::Width() const { return impl_->provider ? impl_->provider->GetWidth() : 0; }
int VideoBridge::Height() const { return impl_->provider ? impl_->provider->GetHeight() : 0; }
double VideoBridge::NativeAspectRatio() const {
    if (!IsOpen() || Height() <= 0) return 0.0;
    return double(Width()) / Height();
}
double VideoBridge::ProviderAspectRatio() const {
    return IsOpen() ? impl_->provider->GetDAR() : 0.0;
}
double VideoBridge::DisplayAspectRatio() const {
    if (!IsOpen() || Height() <= 0) return 0.0;
    const double dar = impl_->provider->GetDAR();
    return dar > 0.0 ? dar : NativeAspectRatio();
}
std::vector<int> VideoBridge::GetKeyframes() const {
    return IsOpen() ? impl_->provider->GetKeyFrames() : std::vector<int>{};
}
int VideoBridge::FrameCount() const { return impl_->provider ? impl_->provider->GetFrameCount() : 0; }
double VideoBridge::FPS() const {
    return impl_->effective_fps.IsLoaded() ? impl_->effective_fps.FPS() : 0.0;
}
agi::vfr::Framerate VideoBridge::FramerateSnapshot() const { return impl_->effective_fps; }
agi::vfr::Framerate VideoBridge::ProviderFramerateSnapshot() const {
    return impl_->provider ? impl_->provider_fps : agi::vfr::Framerate{};
}
bool VideoBridge::HasAudio() const { return impl_->provider && impl_->provider->HasAudio(); }

void VideoBridge::SetExternalTimecodes(agi::vfr::Framerate const &framerate) {
    impl_->external_timecodes = framerate.IsLoaded();
    impl_->effective_fps = framerate;
    rebuildKeyframeData();
}

void VideoBridge::ClearExternalTimecodes() {
    impl_->external_timecodes = false;
    resetEffectiveFramerate();
    rebuildKeyframeData();
}

bool VideoBridge::HasExternalTimecodes() const { return impl_->external_timecodes; }

void VideoBridge::SetExternalKeyframes(std::vector<int> const &frames) {
    impl_->external_keyframes = true;
    impl_->external_keyframe_frames = frames;
    rebuildKeyframeData();
}

void VideoBridge::ClearExternalKeyframes() {
    impl_->external_keyframes = false;
    impl_->external_keyframe_frames.clear();
    rebuildKeyframeData();
}

bool VideoBridge::HasExternalKeyframes() const { return impl_->external_keyframes; }

std::vector<int> const &VideoBridge::GetEffectiveKeyframeFrames() const {
    return impl_->effective_keyframe_frames;
}

std::string VideoBridge::DecoderName() const {
    return impl_->provider ? impl_->provider->GetDecoderName() : std::string();
}

std::string VideoBridge::ColorSpace() const {
    return impl_->provider ? impl_->provider->GetColorSpace() : std::string();
}

std::string VideoBridge::RealColorSpace() const {
    return impl_->provider ? impl_->provider->GetRealColorSpace() : std::string();
}

int VideoBridge::TimeAtFrame(int frame) const {
    if (!impl_->effective_fps.IsLoaded())
        return 0;
    const int last = impl_->provider ? impl_->provider->GetFrameCount() - 1 : -1;
    const int target = frame < 0 ? 0 : (last >= 0 && frame > last ? last : frame);
    return impl_->effective_fps.TimeAtFrame(target);
}

int VideoBridge::TimeAtFrameStart(int frame) const {
    if (!impl_->effective_fps.IsLoaded())
        return 0;
    return impl_->effective_fps.TimeAtFrame(frame, agi::vfr::START);
}

int VideoBridge::TimeAtFrameEnd(int frame) const {
    if (!impl_->effective_fps.IsLoaded())
        return 0;
    return impl_->effective_fps.TimeAtFrame(frame, agi::vfr::END);
}

int VideoBridge::FrameAtTime(int ms) const {
    if (!impl_->effective_fps.IsLoaded())
        return 0;
    return impl_->effective_fps.FrameAtTime(ms, agi::vfr::EXACT);
}

int VideoBridge::FrameAtTimeStart(int ms) const {
    if (!impl_->effective_fps.IsLoaded())
        return 0;
    return impl_->effective_fps.FrameAtTime(ms, agi::vfr::START);
}

int VideoBridge::FrameAtTimeEnd(int ms) const {
    if (!impl_->effective_fps.IsLoaded())
        return 0;
    return impl_->effective_fps.FrameAtTime(ms, agi::vfr::END);
}

void VideoBridge::LoadSubtitles(AssFile *file) {
    // libass's LoadSubtitles can throw (agi::InternalError etc.) and this call
    // runs on the GUI thread from a ViewModel slot; an escaping exception would
    // end in std::terminate -> abort (S14 crash class). Drop the broken
    // provider state instead so the next commit/reload can retry.
    try {
        Initialize();

        if (!impl_->subtitles)
            impl_->subtitles = libass::Create(std::string(), impl_->runner.get());

        impl_->subtitles->LoadSubtitles(file);
    } catch (agi::Exception const &ex) {
        LOG_E("qt/video") << "Failed to load subtitles: " << ex.GetMessage();
        impl_->subtitles.reset();
    } catch (std::exception const &ex) {
        LOG_E("qt/video") << "Failed to load subtitles: " << ex.what();
        impl_->subtitles.reset();
    } catch (...) {
        LOG_E("qt/video") << "Failed to load subtitles: unknown error";
        impl_->subtitles.reset();
    }
}

void VideoBridge::ClearSubtitles() { impl_->subtitles.reset(); }

bool VideoBridge::DecodeFrame(int frame, int time_ms, std::string *error) {
    if (!impl_->provider) {
        if (error)
            *error = "No video is open";
        return false;
    }

    const int last = impl_->provider->GetFrameCount() - 1;
    const int target = frame < 0 ? 0 : (frame > last ? last : frame);

    try {
        impl_->provider->GetFrame(target, impl_->frame);
        packTight(impl_->frame);

        if (impl_->subtitles)
            impl_->subtitles->DrawSubtitles(impl_->frame, time_ms / 1000.0);

        return true;
    } catch (agi::Exception const &ex) {
        if (error)
            *error = ex.GetMessage();
        return false;
    } catch (std::exception const &ex) {
        if (error)
            *error = ex.what();
        return false;
    }
}

bool VideoBridge::DecodeFrameRaw(int frame, std::string *error) {
    if (!DecodeFrameRaw(frame, impl_->frame, error)) return false;
    try {
        packTight(impl_->frame);
        return true;
    } catch (std::exception const &ex) {
        if (error)
            *error = ex.what();
        return false;
    }
}

bool VideoBridge::DecodeFrameRaw(int frame, VideoFrame &output, std::string *error) {
    if (!impl_->provider) {
        if (error)
            *error = "No video is open";
        return false;
    }

    const int last = impl_->provider->GetFrameCount() - 1;
    const int target = frame < 0 ? 0 : (frame > last ? last : frame);

    try {
        impl_->provider->GetFrame(target, output);
        return true;
    } catch (agi::Exception const &ex) {
        if (error)
            *error = ex.GetMessage();
        return false;
    } catch (std::exception const &ex) {
        if (error)
            *error = ex.what();
        return false;
    }
}

bool VideoBridge::DecodeSubtitlesOnly(int time_ms, std::string *error) {
    if (!impl_->provider) {
        if (error)
            *error = "No video is open";
        return false;
    }
    if (!impl_->subtitles) {
        if (error)
            *error = "No subtitles are loaded";
        return false;
    }

    try {
        VideoFrame black;
        black.width = impl_->provider->GetWidth();
        black.height = impl_->provider->GetHeight();
        black.pitch = black.width * 4;
        black.flipped = false;
        black.data.assign(black.pitch * black.height, 0);

        VideoFrame white = black;
        std::fill(white.data.begin(), white.data.end(), 0xFF);

        impl_->subtitles->DrawSubtitles(black, time_ms / 1000.0);
        impl_->subtitles->DrawSubtitles(white, time_ms / 1000.0);

        // Solve colour and alpha from the two renders exactly like
        // AsyncVideoProvider::GetSubtitles(). bgra8_pixel_t[0] is blue; libass
        // writes 0 into the touched alpha byte, so only the colour solve is
        // usable here.
        VideoFrame result = black;
        for (size_t i = 0; i < black.data.size(); i += 4) {
            const int a = 255 - (int(white.data[i]) - int(black.data[i]));
            if (a == 0) {
                result.data[i] = 0;
                result.data[i + 1] = 0;
                result.data[i + 2] = 0;
                result.data[i + 3] = 0;
            } else {
                const double scale = a / 255.0;
                result.data[i] = static_cast<unsigned char>(black.data[i] / scale);
                result.data[i + 1] = static_cast<unsigned char>(black.data[i + 1] / scale);
                result.data[i + 2] = static_cast<unsigned char>(black.data[i + 2] / scale);
                result.data[i + 3] = static_cast<unsigned char>(a);
            }
        }
        impl_->frame = std::move(result);
        return true;
    } catch (agi::Exception const &ex) {
        if (error)
            *error = ex.GetMessage();
        return false;
    } catch (std::exception const &ex) {
        if (error)
            *error = ex.what();
        return false;
    }
}

std::vector<unsigned char> const &VideoBridge::FrameData() const { return impl_->frame.data; }
int VideoBridge::FrameWidth() const { return int(impl_->frame.width); }
int VideoBridge::FrameHeight() const { return int(impl_->frame.height); }
bool VideoBridge::FrameFlipped() const { return impl_->frame.flipped; }

std::vector<int> const &VideoBridge::GetKeyframeTimesMs() const {
    return impl_->keyframe_times_ms;
}

} // namespace aegisub_qt
