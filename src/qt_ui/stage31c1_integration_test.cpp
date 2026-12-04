#include "viewmodels/audio_vm.h"
#include "viewmodels/document_vm.h"
#include "viewmodels/preferences_vm.h"
#include "viewmodels/subtitle_grid_model.h"
#include "viewmodels/video_vm.h"
#include "stage17a_attachments_test.h"

#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHoverEvent>
#include <QQuickItem>
#include <QVariantMap>

#include <algorithm>
#include <cmath>
#include <vector>

namespace {
using namespace stage17a_attachments_test;

#define CHECK(condition, message) do { if (!(condition)) { \
    qCritical() << "Stage 31C-1:" << __LINE__ << message; return 1; \
} } while (false)

constexpr auto kFixtureAss = R"ASS([Script Info]
ScriptType: v4.00+
PlayResX: 640
PlayResY: 360
[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,10,10,10,1
[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:00.50,0:00:01.00,Default,,0,0,0,,Line zero
Comment: 0,0:00:01.20,0:00:01.80,Default,,0,0,0,,Line one comment
Dialogue: 0,0:00:02.00,0:00:03.00,Default,,0,0,0,,Line two active
Dialogue: 0,0:00:03.50,0:00:04.20,Default,,0,0,0,,Line three next
)ASS";
} // namespace

int runStage31C1IntegrationTest(QQmlApplicationEngine &engine) {
    auto *context = engine.rootContext();
    const auto vm = [&](const char *name) { return object(context->contextProperty(QLatin1String(name))); };
    auto *prefs = qobject_cast<PreferencesViewModel *>(vm("preferencesVM"));
    auto *doc = qobject_cast<DocumentViewModel *>(vm("documentVM"));
    auto *grid = qobject_cast<SubtitleGridModel *>(vm("gridModel"));
    auto *video = qobject_cast<VideoViewModel *>(vm("videoVM"));
    auto *audio = qobject_cast<AudioViewModel *>(vm("audioVM"));
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    CHECK(prefs && doc && grid && video && audio && window, "missing production VMs or main window");
    CHECK(prefs->setOption(QStringLiteral("App/Auto/Load Linked Files"), 0), "cannot disable linked-file prompt");

    const QDir userDir(QFileInfo(prefs->configFilePath()).absolutePath());
    const QString assPath = userDir.filePath(QStringLiteral("stage31c1.ass"));
    CHECK(writeBytes(assPath, kFixtureAss), "cannot write ASS fixture");
    CHECK(doc->openLocalPath(assPath), "cannot open ASS fixture");
    CHECK(grid->lineCount() == 4, "unexpected line count:" << grid->lineCount());
    grid->setActiveRow(2);
    CHECK(grid->activeRow() == 2, "failed to select row 2");

    // 1. Live option propagation for 31C-1 audio display settings.
    CHECK(prefs->setOption(QStringLiteral("Audio/Auto/Focus"), true) &&
          prefs->setOption(QStringLiteral("Audio/Plays When Stepping Video"), true) &&
          prefs->setOption(QStringLiteral("Audio/Inactive Lines Display Mode"), 2) &&
          prefs->setOption(QStringLiteral("Audio/Display/Draw/Inactive Comments"), true) &&
          prefs->setOption(QStringLiteral("Audio/Display/Waveform Style"), 1),
          "cannot set 31C-1 audio options");
    QCoreApplication::processEvents();
    CHECK(audio->autoFocus() && audio->playsWhenSteppingVideo() &&
          audio->inactiveLinesMode() == 2 && audio->drawInactiveComments() &&
          audio->waveformStyle() == 1,
          "audio view model did not adopt 31C-1 options");

    // 2. Inactive lines display modes & comment filtering.
    CHECK(prefs->setOption(QStringLiteral("Audio/Inactive Lines Display Mode"), 0), "mode 0 failed");
    QCoreApplication::processEvents();
    CHECK(audio->inactiveLineRanges(0, 10000).empty(), "mode 0 should return no inactive lines");

    CHECK(prefs->setOption(QStringLiteral("Audio/Inactive Lines Display Mode"), 1) &&
          prefs->setOption(QStringLiteral("Audio/Display/Draw/Inactive Comments"), false),
          "mode 1 without comments failed");
    QCoreApplication::processEvents();
    auto ranges = audio->inactiveLineRanges(0, 10000);
    CHECK(ranges.size() == 1 && ranges[0].start_ms == 500 && ranges[0].end_ms == 1000,
          "mode 1 should skip comment row 1 and return row 0");

    CHECK(prefs->setOption(QStringLiteral("Audio/Display/Draw/Inactive Comments"), true),
          "enable inactive comments failed");
    QCoreApplication::processEvents();
    ranges = audio->inactiveLineRanges(0, 10000);
    CHECK(ranges.size() == 1 && ranges[0].start_ms == 1200 && ranges[0].end_ms == 1800,
          "mode 1 with comments should return comment row 1");

    CHECK(prefs->setOption(QStringLiteral("Audio/Inactive Lines Display Mode"), 2) &&
          prefs->setOption(QStringLiteral("Audio/Display/Draw/Inactive Comments"), false),
          "mode 2 without comments failed");
    QCoreApplication::processEvents();
    ranges = audio->inactiveLineRanges(0, 10000);
    CHECK(ranges.size() == 2 &&
          ranges[0].start_ms == 500 && ranges[0].end_ms == 1000 &&
          ranges[1].start_ms == 3500 && ranges[1].end_ms == 4200,
          "mode 2 should return previous and next non-comment rows");

    CHECK(prefs->setOption(QStringLiteral("Audio/Inactive Lines Display Mode"), 3) &&
          prefs->setOption(QStringLiteral("Audio/Display/Draw/Inactive Comments"), true),
          "mode 3 with comments failed");
    QCoreApplication::processEvents();
    ranges = audio->inactiveLineRanges(0, 10000);
    CHECK(ranges.size() == 3, "mode 3 with comments should return all 3 inactive rows");
    ranges = audio->inactiveLineRanges(3000, 5000);
    CHECK(ranges.size() == 1 && ranges[0].start_ms == 3500 && ranges[0].end_ms == 4200,
          "mode 3 viewport filtering should return only row 3");

    // 3. Open dummy audio, verify RMS average peaks & custom colors.
    CHECK(audio->openDummyAudio(), "cannot open dummy audio");
    std::vector<float> pmin, pmax, prms;
    audio->computePeaks(0, audio->msToSample(2000), 32, pmin, pmax, &prms);
    CHECK(prms.size() == 32, "unexpected RMS size:" << prms.size());
    bool anyNonZeroRms = false;
    for (size_t i = 0; i < prms.size(); ++i) {
        if (prms[i] > 0.0f) anyNonZeroRms = true;
        const float maxMag = std::max(std::abs(pmin[i]), std::abs(pmax[i]));
        CHECK(prms[i] >= 0.0f && prms[i] <= maxMag + 1e-4f, "RMS out of bounds at" << i);
    }
    CHECK(anyNonZeroRms, "RMS peaks should be non-zero for dummy sine audio");

    const QColor inactiveColor(QStringLiteral("#336699"));
    const QColor secondsColor(QStringLiteral("#11aa44"));
    CHECK(prefs->setColorOverridesEnabled(QStringLiteral("audio"), true) &&
          prefs->setColorOverride(QStringLiteral("audio"), QStringLiteral("Line Boundary Inactive Line"), inactiveColor) &&
          prefs->setColorOverride(QStringLiteral("audio"), QStringLiteral("Seconds Line"), secondsColor),
          "cannot set 31C-1 audio colors");
    QCoreApplication::processEvents();
    QTest::qWait(20);

    auto *waveform = visualItem(window->contentItem(), QStringLiteral("audioWaveform"));
    CHECK(waveform, "audioWaveform item missing");
    const auto colorsMap = waveform->property("colors").toMap();
    CHECK(colorsMap.value(QStringLiteral("inactive")).value<QColor>() == inactiveColor &&
          colorsMap.value(QStringLiteral("seconds")).value<QColor>() == secondsColor,
          "AudioPanel did not forward inactive/seconds colors");

    // 4. Video step frame audition (Audio/Plays When Stepping Video).
    CHECK(video->openDummyVideo(640, 360, 25, 200), "cannot open dummy video");
    video->seekFrame(10);
    QCoreApplication::processEvents();

    audio->stop();
    CHECK(prefs->setOption(QStringLiteral("Audio/Plays When Stepping Video"), false),
          "cannot disable stepping audio");
    QCoreApplication::processEvents();
    video->stepFrame(1);
    QCoreApplication::processEvents();
    CHECK(!audio->isPlaying(), "audio should not play on step when option is off");

    CHECK(prefs->setOption(QStringLiteral("Audio/Plays When Stepping Video"), true),
          "cannot enable stepping audio");
    QCoreApplication::processEvents();
    video->stepFrame(1);
    QCoreApplication::processEvents();
    CHECK(audio->isPlaying() && audio->playbackEndMs() > audio->playbackStartMs(),
          "audio did not play single-frame slice on step");
    audio->stop();

    // 5. Audio/Auto/Focus on mouse hover enter.
    auto *body = visualItem(window->contentItem(), QStringLiteral("editBoxTextArea"));
    CHECK(body, "editBoxTextArea missing");
    const QPointF local(std::max(1.0, waveform->width() / 2.0), std::max(1.0, waveform->height() / 2.0));

    CHECK(prefs->setOption(QStringLiteral("Audio/Auto/Focus"), false), "cannot disable auto focus");
    QCoreApplication::processEvents();
    body->forceActiveFocus();
    QCoreApplication::processEvents();
    CHECK(!waveform->hasActiveFocus(), "waveform unexpectedly focused");
    {
        QHoverEvent enter(QEvent::HoverEnter, local, waveform->mapToScene(local), QPointF());
        QCoreApplication::sendEvent(waveform, &enter);
    }
    QCoreApplication::processEvents();
    CHECK(!waveform->hasActiveFocus(), "waveform stole focus while Audio/Auto/Focus was off");

    CHECK(prefs->setOption(QStringLiteral("Audio/Auto/Focus"), true), "cannot enable auto focus");
    QCoreApplication::processEvents();
    {
        QHoverEvent enter(QEvent::HoverEnter, local, waveform->mapToScene(local), QPointF());
        QCoreApplication::sendEvent(waveform, &enter);
    }
    QCoreApplication::processEvents();
    CHECK(waveform->hasActiveFocus(), "waveform did not focus on hover while Audio/Auto/Focus was on");

    CHECK(prefs->setColorOverridesEnabled(QStringLiteral("audio"), false),
          "cannot reset audio color overrides");
    video->closeVideo();
    audio->closeAudio();
    qInfo() << "Stage 31C-1 passed";
    return 0;
}
