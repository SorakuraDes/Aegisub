// Stage 19A integration test: external timecodes/keyframes I/O, unified
// effective timecodes, slider keyframe ticks, Snap to Scene, Override AR and the
// overscan mask. Runs against the real QML window and the real view models.
#include "../ass_dialogue.h"

#include "viewmodels/audio_vm.h"
#include "viewmodels/document_vm.h"
#include "viewmodels/mru_vm.h"
#include "viewmodels/preferences_vm.h"
#include "viewmodels/subtitle_grid_model.h"
#include "viewmodels/theme_vm.h"
#include "viewmodels/undo_manager.h"
#include "viewmodels/video_vm.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>
#include <QVariantList>
#include <QVariantMap>

#include <libaegisub/ass/time.h>

#include <cmath>
#include <vector>

namespace {

#define CHECK(condition, message) do { \
    if (!(condition)) { \
        qCritical() << "Stage 19A:" << __LINE__ << message; \
        return 1; \
    } \
} while (false)

constexpr int kFrameCount = 240;
constexpr double kBaseFps = 24.0;
constexpr auto kAssFixture = R"ASS([Script Info]
ScriptType: v4.00+
PlayResX: 640
PlayResY: 360
ScaledBorderAndShadow: yes
[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,10,10,10,1
[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:00.10,0:00:01.10,Default,,0,0,0,,First line
Dialogue: 0,0:00:02.00,0:00:03.00,Default,,0,0,0,,Second line
Dialogue: 0,0:00:04.00,0:00:05.00,Default,,0,0,0,,Third line
)ASS";

QObject *object(const QVariant &value) {
    return value.value<QObject *>();
}

template <typename T>
T *vm(QQmlApplicationEngine &engine, const char *name) {
    return qobject_cast<T *>(object(engine.rootContext()->contextProperty(QLatin1String(name))));
}

QQuickItem *visualItem(QQuickItem *root, const QString &name) {
    if (!root)
        return nullptr;
    if (root->objectName() == name)
        return root;
    for (auto *child : root->childItems()) {
        if (auto *found = visualItem(child, name))
            return found;
    }
    return nullptr;
}

void settle(int ms = 20) {
    QCoreApplication::processEvents();
    QTest::qWait(ms);
    QCoreApplication::processEvents();
}

QByteArray readAll(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

bool writeAll(const QString &path, const QByteArray &data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size();
}

/// VFR v2 timecodes: 25 fps for the first 120 frames, then 20 fps.
QByteArray vfrTimecodes() {
    QByteArray data("# timecode format v2\n");
    int time = 0;
    for (int frame = 0; frame < kFrameCount; ++frame) {
        data += QByteArray::number(time);
        data += '\n';
        time += frame < 120 ? 40 : 50;
    }
    return data;
}

int vfrTimeAtFrame(int frame) {
    return frame < 120 ? frame * 40 : 4800 + (frame - 120) * 50;
}

QByteArray keyframeFile(const std::vector<int> &frames) {
    QByteArray data("# keyframe format v1\nfps 0\n");
    for (int frame : frames) {
        data += QByteArray::number(frame);
        data += '\n';
    }
    return data;
}

QString assTime(int ms) {
    return QString::fromStdString(agi::Time(ms).GetAssFormatted());
}

QString startText(SubtitleGridModel *grid) {
    return grid->data(grid->index(0, 0), SubtitleGridModel::StartTimeRole).toString();
}

QString endText(SubtitleGridModel *grid) {
    return grid->data(grid->index(0, 0), SubtitleGridModel::EndTimeRole).toString();
}

bool containsLine(const QByteArray &data, const QByteArray &needle) {
    return data.contains(needle);
}

} // namespace

int runStage19AIntegrationTest(QQmlApplicationEngine &engine) {
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    CHECK(window, "no main window");
    auto *video = vm<VideoViewModel>(engine, "videoVM");
    auto *audio = vm<AudioViewModel>(engine, "audioVM");
    auto *grid = vm<SubtitleGridModel>(engine, "gridModel");
    auto *undo = vm<UndoManager>(engine, "undoVM");
    auto *document = vm<DocumentViewModel>(engine, "documentVM");
    auto *mru = vm<MruViewModel>(engine, "mruVM");
    auto *prefs = vm<PreferencesViewModel>(engine, "preferencesVM");
    auto *theme = vm<ThemeViewModel>(engine, "themeVM");
    CHECK(video && audio && grid && undo && document && mru && prefs && theme,
          "missing view model");

    QTemporaryDir temp;
    CHECK(temp.isValid(), "cannot create the temporary directory");
    const QString root = temp.path();
    const QString unicodeDir = root + QStringLiteral("/中文 目录");
    CHECK(QDir().mkpath(unicodeDir), "cannot create the unicode working directory");

    // ---- Fixtures -----------------------------------------------------
    const QString assPath = root + QStringLiteral("/stage19a.ass");
    CHECK(writeAll(assPath, QByteArray(kAssFixture)), "cannot write the ASS fixture");
    const QString timecodesVfr = unicodeDir + QStringLiteral("/时码 vfr.txt");
    CHECK(writeAll(timecodesVfr, vfrTimecodes()), "cannot write the VFR timecodes fixture");
    const QString keyframesAgi = unicodeDir + QStringLiteral("/关键帧 aegisub.txt");
    CHECK(writeAll(keyframesAgi, keyframeFile({0, 24, 120, 239})),
          "cannot write the keyframe fixture");

    CHECK(document->openLocalPath(assPath), "cannot open the ASS fixture");
    settle();
    CHECK(grid->lineCount() == 3, "unexpected line count" << grid->lineCount());
    CHECK(!video->hasVideo(), "a video was opened unexpectedly");

    // ---- Effective timecodes + keyframes ------------------------------
    CHECK(video->openDummyVideo(640, 360, kBaseFps, kFrameCount), "cannot open the dummy video");
    settle();
    CHECK(video->hasVideo() && video->frameCount() == kFrameCount, "dummy video not open");
    CHECK(std::abs(video->fps() - kBaseFps) < 0.01, "unexpected provider fps" << video->fps());
    CHECK(video->keyframeCount() == 0, "dummy video reports keyframes");
    CHECK(!video->hasExternalTimecodes() && !video->hasExternalKeyframes(),
          "external overrides active after opening a video");

    CHECK(video->loadKeyframesFile(keyframesAgi), "cannot load the Aegisub keyframes");
    settle();
    CHECK(video->hasExternalKeyframes(), "external keyframes not active");
    CHECK(video->keyframesFilePath() == QFileInfo(keyframesAgi).absoluteFilePath(),
          "keyframes path not stored" << video->keyframesFilePath());
    CHECK(video->keyframeCount() == 4, "unexpected keyframe count" << video->keyframeCount());
    CHECK(mru->keyframes().contains(QFileInfo(keyframesAgi).absoluteFilePath()),
          "keyframes file missing from the MRU");

    video->seekFrame(24);
    settle();
    CHECK(video->currentFrameIsKeyframe(), "frame 24 not reported as a keyframe");
    video->seekFrame(25);
    settle();
    CHECK(!video->currentFrameIsKeyframe(), "frame 25 reported as a keyframe");

    const int keyframeMsBefore = video->keyframeTimesMs().at(2).toInt();
    CHECK(keyframeMsBefore == 4979, "unexpected CFR keyframe time" << keyframeMsBefore);

    CHECK(video->loadTimecodesFile(timecodesVfr), "cannot load the VFR timecodes");
    settle();
    CHECK(video->hasExternalTimecodes(), "external timecodes not active");
    CHECK(video->timecodesFilePath() == QFileInfo(timecodesVfr).absoluteFilePath(),
          "timecodes path not stored" << video->timecodesFilePath());
    const double expectedAverage = 1000.0 * (kFrameCount - 1) / vfrTimeAtFrame(kFrameCount - 1);
    CHECK(std::abs(video->fps() - expectedAverage) < 0.05,
          "effective fps did not follow the timecodes" << video->fps() << expectedAverage);
    // 120 -> START semantics: 4780 ms under the VFR file, 4979 ms under CFR.
    CHECK(video->timeAtFrameMs(120, false) == 4780,
          "timeAtFrameMs did not use the effective timecodes"
              << video->timeAtFrameMs(120, false));
    CHECK(video->timeAtFrameMs(120, true) == 4825,
          "timeAtFrameMs(END) did not use the effective timecodes"
              << video->timeAtFrameMs(120, true));
    // FrameAtTimeStart(5000) is 120 under CFR and 124 under these timecodes;
    // Shift Times' frame mode uses the same mapping.
    CHECK(video->frameAtTimeMs(5000, false) == 124,
          "frameAtTimeMs did not use the effective timecodes"
              << video->frameAtTimeMs(5000, false));
    const int keyframeMsAfter = video->keyframeTimesMs().at(2).toInt();
    CHECK(keyframeMsAfter == 4780, "keyframe milliseconds not recomputed" << keyframeMsAfter);
    CHECK(audio->keyframeTimesMs() == video->keyframeTimesMsVector(),
          "audio keyframe times were not refreshed with the effective timecodes");

    // Seeking uses the effective timecodes as well.
    video->seekToTimeMs(4800);
    settle();
    CHECK(video->currentFrame() == 120, "seek ignored the effective timecodes"
                                        << video->currentFrame());

    // Close falls back to the provider's own timecodes.
    video->closeTimecodesFile();
    settle();
    CHECK(!video->hasExternalTimecodes(), "timecodes override not cleared");
    CHECK(std::abs(video->fps() - kBaseFps) < 0.01, "fps did not fall back" << video->fps());
    CHECK(video->timeAtFrameMs(120, false) == 4979, "CFR mapping not restored"
                                                    << video->timeAtFrameMs(120, false));

    // ---- Safe save: unicode paths, v2 length, locked target -----------
    CHECK(video->loadTimecodesFile(timecodesVfr), "cannot reload the VFR timecodes");
    settle();
    const QString savedTimecodes = unicodeDir + QStringLiteral("/保存 的时码.txt");
    CHECK(video->saveTimecodesFile(savedTimecodes), "cannot save the timecodes: "
                                                    << video->lastError());
    const auto savedBytes = readAll(savedTimecodes);
    CHECK(savedBytes.startsWith("# timecode format v2\n"), "wrong timecodes header");
    CHECK(savedBytes.count('\n') == kFrameCount + 1,
          "saved timecodes do not cover every video frame" << savedBytes.count('\n'));
    CHECK(video->loadTimecodesFile(savedTimecodes), "cannot reload the saved timecodes");
    settle();
    CHECK(std::abs(video->fps() - expectedAverage) < 0.05, "saved timecodes changed the fps");

    const QString lockedTarget = unicodeDir + QStringLiteral("/锁定 目标.txt");
    CHECK(writeAll(lockedTarget, "ORIGINAL"), "cannot prepare the locked target");
    QFile locked(lockedTarget);
    CHECK(locked.setPermissions(QFileDevice::ReadOwner | QFileDevice::ReadUser),
          "cannot make the target read-only");
    CHECK(!video->saveTimecodesFile(lockedTarget), "saving over a read-only target succeeded");
    CHECK(!video->lastError().isEmpty(), "no error reported for the failed save");
    locked.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner
                          | QFileDevice::ReadUser | QFileDevice::WriteUser);
    CHECK(readAll(lockedTarget) == "ORIGINAL", "failed save damaged the existing target");

    // ---- Keyframe formats, rejected files and MRU ---------------------
    const QString wwxd = unicodeDir + QStringLiteral("/wwxd.log");
    CHECK(writeAll(wwxd, "# WWXD log file, using qpfile format\n0 I\n1 P\n2 I\n"),
          "cannot write the WWXD fixture");
    CHECK(video->loadKeyframesFile(wwxd), "cannot load the WWXD keyframes");
    settle();
    CHECK(video->keyframeCount() == 2, "WWXD keyframes mis-parsed" << video->keyframeCount());
    CHECK(mru->keyframes().contains(QFileInfo(wwxd).absoluteFilePath()),
          "WWXD file missing from the keyframes MRU");

    const QString badKeyframes = unicodeDir + QStringLiteral("/bad keys.txt");
    CHECK(writeAll(badKeyframes, "# not a keyframe file\n1\n2\n"),
          "cannot write the bad keyframes fixture");
    const int framesBeforeFailure = video->keyframeCount();
    CHECK(!video->loadKeyframesFile(badKeyframes), "a bogus keyframes file was accepted");
    CHECK(!video->lastError().isEmpty(), "no error reported for the bogus keyframes file");
    CHECK(video->keyframeCount() == framesBeforeFailure,
          "failed keyframes load replaced the current list");
    CHECK(!mru->keyframes().contains(QFileInfo(badKeyframes).absoluteFilePath()),
          "failed keyframes path stayed in the MRU");

    const QString savedKeyframes = unicodeDir + QStringLiteral("/保存 的帧.txt");
    CHECK(video->saveKeyframesFile(savedKeyframes), "cannot save the keyframes: "
                                                    << video->lastError());
    const auto savedKeyBytes = readAll(savedKeyframes);
    CHECK(savedKeyBytes.startsWith("# keyframe format v1\nfps 0\n"), "wrong keyframe header");
    CHECK(savedKeyBytes.count('\n') == 4, "unexpected saved keyframe lines");
    CHECK(mru->keyframes().contains(QFileInfo(savedKeyframes).absoluteFilePath()),
          "saved keyframes missing from the MRU");

    // ---- Snap to Scene ------------------------------------------------
    video->closeTimecodesFile();
    CHECK(video->loadKeyframesFile(keyframesAgi), "cannot reload the keyframe fixture");
    settle();
    CHECK(video->keyframeCount() == 4, "keyframe fixture not active");

    struct SnapCase { int frame; int start; int end; const char *label; };
    const SnapCase snapCases[] = {
        {10, 0, 979, "before the first keyframe"},
        {24, 979, 4979, "exactly on a keyframe"},
        {25, 979, 4979, "between keyframes"},
        {239, 9937, 9979, "on the last keyframe"},
    };
    for (const auto &testCase : snapCases) {
        grid->selectSingle(0);
        video->seekFrame(testCase.frame);
        settle();
        const QString startBefore = startText(grid);
        const QString endBefore = endText(grid);
        video->snapToScene();
        settle();
        CHECK(startText(grid) == assTime(testCase.start),
              "Snap to Scene start wrong (" << testCase.label << ")"
                  << startText(grid) << assTime(testCase.start));
        CHECK(endText(grid) == assTime(testCase.end),
              "Snap to Scene end wrong (" << testCase.label << ")"
                  << endText(grid) << assTime(testCase.end));
        CHECK(undo->canUndo(), "Snap to Scene did not create an undo step");
        undo->undo();
        settle();
        CHECK(startText(grid) == startBefore && endText(grid) == endBefore,
              "a single undo did not restore the snapped line" << testCase.label);
    }

    // ---- Override AR ---------------------------------------------------
    // DummyVideoProvider reports no DAR, so opening it keeps Default; a real
    // provider with a positive DAR selects Custom (see applyProviderAspectRatio).
    CHECK(video->aspectRatioMode() == 0,
          "dummy video without a provider DAR should keep Default"
              << video->aspectRatioMode() << video->aspectRatioValue());
    CHECK(std::abs(video->displayAspectRatio() - 640.0 / 360.0) < 0.001,
          "Default display AR is not the decoded picture ratio");
    video->setAspectRatio(1);
    CHECK(std::abs(video->displayAspectRatio() - 4.0 / 3.0) < 0.001, "4:3 AR wrong");
    video->setAspectRatio(2);
    CHECK(std::abs(video->displayAspectRatio() - 16.0 / 9.0) < 0.001, "16:9 AR wrong");
    video->setAspectRatio(3);
    CHECK(std::abs(video->displayAspectRatio() - 2.35) < 0.001, "2.35 AR wrong");
    CHECK(video->setCustomAspectRatio(QStringLiteral("16:9")), "custom 16:9 rejected");
    CHECK(std::abs(video->displayAspectRatio() - 16.0 / 9.0) < 0.001, "custom 16:9 AR wrong");
    CHECK(video->setCustomAspectRatio(QStringLiteral("2.35")), "custom decimal rejected");
    CHECK(std::abs(video->displayAspectRatio() - 2.35) < 0.001, "custom decimal AR wrong");
    CHECK(video->setCustomAspectRatio(QStringLiteral("853x480")), "custom resolution rejected");
    CHECK(std::abs(video->displayAspectRatio() - 853.0 / 480.0) < 0.001,
          "custom resolution AR wrong");
    CHECK(!video->setCustomAspectRatio(QStringLiteral("0.1")), "out-of-range AR accepted");
    CHECK(!video->setCustomAspectRatio(QStringLiteral("16:0")), "zero denominator accepted");
    CHECK(!video->setCustomAspectRatio(QStringLiteral("abc")), "garbage AR accepted");
    CHECK(video->aspectRatioMode() == 4, "rejected custom AR changed the mode");
    video->setAspectRatio(0);
    CHECK(std::abs(video->displayAspectRatio() - 640.0 / 360.0) < 0.001,
          "Default AR is not the decoded picture ratio");
    video->setAspectRatio(2);

    // The viewport and the visual overlay share contentRect.
    auto *viewport = visualItem(window->contentItem(), QStringLiteral("videoViewport"));
    CHECK(viewport, "videoViewport item missing");
    settle(60);
    auto rect = viewport->property("contentRect").toRectF();
    CHECK(!rect.isEmpty() && std::abs(rect.width() / rect.height() - 16.0 / 9.0) < 0.01,
          "fit contentRect does not use the override AR" << rect);
    CHECK(std::abs(rect.center().x() - viewport->width() / 2.0) < 1.0
              && std::abs(rect.center().y() - viewport->height() / 2.0) < 1.0,
          "contentRect is not centered");

    video->setZoomPercent(200);
    settle(60);
    rect = viewport->property("contentRect").toRectF();
    CHECK(std::abs(rect.height() - 720.0) < 0.5,
          "200% zoom height is not 2x the native height" << rect);
    CHECK(std::abs(rect.width() - 1280.0) < 0.5,
          "200% zoom width does not follow the override AR" << rect);

    // ---- Overscan mask and slider ticks -------------------------------
    auto *overscan = visualItem(window->contentItem(), QStringLiteral("overscanOverlay"));
    CHECK(overscan, "overscanOverlay item missing");
    CHECK(!video->overscanMask(), "overscan mask on by default");
    CHECK(!overscan->isVisible(), "overscan overlay visible while disabled");
    video->setOverscanMask(true);
    settle(60);
    CHECK(video->overscanMask(), "overscan mask did not turn on");
    CHECK(overscan->isVisible(), "overscan overlay did not become visible");
    CHECK(std::abs(overscan->width() - viewport->width()) < 0.5
              && std::abs(overscan->height() - viewport->height()) < 0.5,
          "overscan overlay does not cover the full viewport");
    // It stays anchored to the full contentRect at 200%: the painted mask uses
    // the unclipped rect and the viewport clips it.
    CHECK(std::abs(rect.width() - 1280.0) < 0.5 && rect.width() > viewport->width(),
          "overscan is expected to be clipped by the viewport at 200%");

    auto *ticks = visualItem(window->contentItem(), QStringLiteral("keyframeTicks"));
    CHECK(ticks, "keyframeTicks item missing");
    CHECK(video->showSliderKeyframes(), "slider keyframes on by default expected");
    settle(60);
    CHECK(ticks->isVisible(), "keyframe ticks not visible with keyframes loaded");
    video->setShowSliderKeyframes(false);
    settle(60);
    CHECK(!ticks->isVisible(), "keyframe ticks ignore Video/Slider/Show Keyframes");
    video->setShowSliderKeyframes(true);
    settle(60);
    CHECK(ticks->isVisible(), "keyframe ticks did not come back");

    // ---- ASS association and reopen -----------------------------------
    CHECK(video->loadTimecodesFile(savedTimecodes), "cannot reload the saved timecodes");
    CHECK(video->loadKeyframesFile(savedKeyframes), "cannot reload the saved keyframes");
    settle();
    video->setZoomPercent(0);
    video->setOverscanMask(false);
    const QString assSaved = unicodeDir + QStringLiteral("/字幕 关联.ass");
    CHECK(document->saveLocalPath(assSaved), "cannot save the ASS with linked timecodes: "
                                             << document->lastError());
    const auto assBytes = readAll(assSaved);
    CHECK(containsLine(assBytes, "Timecodes File: "), "timecodes association not written");
    CHECK(containsLine(assBytes, QFileInfo(savedTimecodes).fileName().toUtf8()),
          "timecodes association is not relative to the subtitle file");
    CHECK(containsLine(assBytes, "Keyframes File: "), "keyframes association not written");
    CHECK(!containsLine(assBytes, "Video File:"), "a dummy video path was written");

    CHECK(prefs->setOption(QStringLiteral("App/Auto/Load Linked Files"), 1),
          "cannot switch linked-file loading to Always");
    settle();
    CHECK(document->openLocalPath(assSaved), "cannot reopen the saved ASS");
    settle(80);
    CHECK(!video->hasVideo(), "the dummy video survived the linked-file reload");
    CHECK(video->hasExternalTimecodes(), "linked timecodes were not restored");
    CHECK(video->timecodesFilePath() == QFileInfo(savedTimecodes).absoluteFilePath(),
          "restored timecodes path wrong" << video->timecodesFilePath());
    CHECK(video->hasExternalKeyframes(), "linked keyframes were not restored");
    CHECK(video->keyframesFilePath() == QFileInfo(savedKeyframes).absoluteFilePath(),
          "restored keyframes path wrong" << video->keyframesFilePath());

    // ---- Screenshots --------------------------------------------------
    const auto shots = qEnvironmentVariable("AEGISUB_STAGE19A_SCREENSHOTS");
    if (!shots.isEmpty()) {
        CHECK(QDir().mkpath(shots), "cannot create the screenshot directory");
        CHECK(video->openDummyVideo(640, 360, kBaseFps, kFrameCount),
              "cannot reopen the dummy video for screenshots");
        settle();
        CHECK(video->loadKeyframesFile(keyframesAgi), "cannot reload keyframes for screenshots");
        video->setAspectRatio(2);
        video->setOverscanMask(true);
        video->seekFrame(120);
        settle(150);
        theme->setDarkMode(true);
        settle(150);
        const auto dark = window->grabWindow();
        CHECK(!dark.isNull(), "dark screenshot grab failed");
        CHECK(dark.save(QDir(shots).filePath(QStringLiteral("stage19a-dark.png"))),
              "cannot save the dark screenshot");
        theme->setDarkMode(false);
        settle(150);
        const auto light = window->grabWindow();
        CHECK(!light.isNull(), "light screenshot grab failed");
        CHECK(light.save(QDir(shots).filePath(QStringLiteral("stage19a-light.png"))),
              "cannot save the light screenshot");
        theme->setDarkMode(true);
    }

    qInfo() << "Stage 19A integration test passed";
    return 0;
}
