#include "viewmodels/audio_vm.h"
#include "viewmodels/preferences_vm.h"
#include "viewmodels/video_vm.h"
#include "stage17a_attachments_test.h"

#include <QColor>
#include <QQuickItem>

#include <cmath>

namespace {
using namespace stage17a_attachments_test;

#define CHECK(condition, message) do { if (!(condition)) { \
    qCritical() << "Stage 31B:" << __LINE__ << message; return 1; \
} } while (false)
}

int runStage31BIntegrationTest(QQmlApplicationEngine &engine) {
    auto *context = engine.rootContext();
    const auto vm = [&](const char *name) { return object(context->contextProperty(QLatin1String(name))); };
    auto *prefs = qobject_cast<PreferencesViewModel *>(vm("preferencesVM"));
    auto *video = qobject_cast<VideoViewModel *>(vm("videoVM"));
    auto *audio = qobject_cast<AudioViewModel *>(vm("audioVM"));
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    CHECK(prefs && video && audio && window, "missing production VMs or main window");
    CHECK(prefs->setOption(QStringLiteral("App/Auto/Load Linked Files"), 0), "cannot disable linked-file prompt");

    // Waveform options are read live by the audio view model.
    CHECK(prefs->setOption(QStringLiteral("Audio/Line Boundaries Thickness"), 5) &&
          prefs->setOption(QStringLiteral("Audio/Start Drag Sensitivity"), 12) &&
          prefs->setOption(QStringLiteral("Audio/Drag Timing"), false) &&
          prefs->setOption(QStringLiteral("Audio/Display/Draw/Keyframes in Dialogue Mode"), false) &&
          prefs->setOption(QStringLiteral("Audio/Display/Draw/Keyframes in Karaoke Mode"), true) &&
          prefs->setOption(QStringLiteral("Audio/Display/Draw/Cursor Time"), false) &&
          prefs->setOption(QStringLiteral("Audio/Display/Draw/Video Position"), false) &&
          prefs->setOption(QStringLiteral("Audio/Display/Draw/Seconds"), false),
          "cannot set waveform options");
    QCoreApplication::processEvents();
    CHECK(audio->lineThickness() == 5 && audio->dragSensitivityPx() == 12 && !audio->dragMovesEnd() &&
          !audio->showDialogueKeyframes() && audio->showKaraokeKeyframes() &&
          !audio->drawCursorTime() && !audio->drawVideoPosition() && !audio->drawSeconds(),
          "audio view model did not adopt waveform options");

    // Video/Default Zoom index 7 is the wx "100%" default, mapped to Qt Fit so
    // a smaller panel does not crop the frame; other steps stay native zoom.
    CHECK(prefs->setOption(QStringLiteral("Video/Default Zoom"), 7) &&
          video->openDummyVideo(640, 360, 25, 200), "cannot open dummy video at default zoom");
    CHECK(video->zoomPercent() == 0, "default zoom did not map to Fit:" << video->zoomPercent());
    CHECK(prefs->setOption(QStringLiteral("Video/Default Zoom"), 23) &&
          video->openDummyVideo(640, 360, 25, 200), "cannot reopen dummy video at 300%");
    CHECK(video->zoomPercent() == 300, "default zoom 300% not applied:" << video->zoomPercent());

    auto *overlay = visualItem(window->contentItem(), QStringLiteral("visualOverlay"));
    CHECK(overlay, "visual overlay item missing");
    CHECK(prefs->setOption(QStringLiteral("Tool/Visual/Shape Handle Size"), 9),
          "cannot set shape handle size");
    QCoreApplication::processEvents();
    QTest::qWait(20);
    CHECK(qRound(overlay->property("handleRadius").toDouble()) == 9,
          "overlay did not adopt shape handle size:" << overlay->property("handleRadius"));

    const QColor secondary(QStringLiteral("#112233"));
    const QColor secondaryHighlight(QStringLiteral("#445566"));
    CHECK(prefs->setColorOverridesEnabled(QStringLiteral("visual"), true) &&
          prefs->setColorOverride(QStringLiteral("visual"), QStringLiteral("Lines Secondary"), secondary) &&
          prefs->setColorOverride(QStringLiteral("visual"), QStringLiteral("Highlight Secondary"), secondaryHighlight),
          "cannot set visual secondary colours");
    QCoreApplication::processEvents();
    QTest::qWait(20);
    CHECK(overlay->property("secondaryColor").value<QColor>() == secondary &&
          overlay->property("secondaryHighlightColor").value<QColor>() == secondaryHighlight,
          "overlay did not adopt secondary colours" << overlay->property("secondaryColor"));
    CHECK(prefs->setColorOverridesEnabled(QStringLiteral("visual"), false),
          "cannot disable visual colour overrides");

    // Subtitle/Grid/Focus Allow controls whether a grid click steals focus.
    auto *gridList = visualItem(window->contentItem(), QStringLiteral("subtitleGridList"));
    auto *gridRow = gridList ? visualItem(gridList, QStringLiteral("subtitleGridRow")) : nullptr;
    auto *body = visualItem(window->contentItem(), QStringLiteral("editBoxTextArea"));
    CHECK(gridList && gridRow && body, "grid/list/EditBox items missing");
    CHECK(prefs->setOption(QStringLiteral("Subtitle/Grid/Focus Allow"), false), "cannot disable grid focus");
    body->forceActiveFocus();
    QCoreApplication::processEvents();
    CHECK(click(gridRow), "cannot click grid row");
    QTest::qWait(30);
    CHECK(!gridList->hasActiveFocus(), "grid stole focus while Focus Allow was off");
    CHECK(prefs->setOption(QStringLiteral("Subtitle/Grid/Focus Allow"), true), "cannot enable grid focus");
    CHECK(click(gridRow), "cannot click grid row after enabling focus");
    QTest::qWait(30);
    CHECK(gridList->hasActiveFocus(), "grid did not take focus when Focus Allow was on");

    video->closeVideo();

    // Waveform mouse click and drag timing regression checks (default Audio/Drag Timing = true
    // and Audio/Drag Timing = false, marker swapping, zero-duration lines, right-click, Alt+drag).
    auto *undo = qobject_cast<UndoManager *>(vm("undoVM"));
    auto *document = qobject_cast<DocumentViewModel *>(vm("documentVM"));
    CHECK(undo && document, "missing undo/document VMs");
    CHECK(document->newDocument(), "cannot reset document for waveform drag tests");
    window->resize(1120, 760);
    CHECK(audio->openDummyAudio(), "cannot open dummy audio for waveform drag tests");
    QCoreApplication::processEvents();

    auto *waveform = visualItem(window->contentItem(), QStringLiteral("audioWaveform"));
    CHECK(waveform, "audioWaveform item missing");
    window->requestActivate();
    CHECK(QTest::qWaitFor([&] {
        return window->isActive() && waveform->isVisible() &&
               waveform->width() >= 900.0 && waveform->height() > 40.0;
    }, 3000), "waveform did not become ready for interaction");

    CHECK(prefs->setOption(QStringLiteral("Audio/Start Drag Sensitivity"), 8) &&
          prefs->setOption(QStringLiteral("Audio/Drag Timing"), true),
          "cannot configure audio drag options");
    audio->setSnapToKeyframes(false);
    audio->scrollByMs(-10000);
    QCoreApplication::processEvents();

    const auto settleWaveform = [](int ms = 30) {
        QCoreApplication::processEvents();
        QTest::qWait(ms);
        QCoreApplication::processEvents();
    };
    const auto waveformPoint = [&](int ms, double dx = 0.0) {
        const double zoom = std::max(1.0, audio->zoomPxPerSec());
        const double x = (ms - audio->viewStartMs()) * zoom / 1000.0 + dx;
        return waveform->mapToScene(QPointF(x, waveform->height() * 0.65)).toPoint();
    };
    const auto dragWaveform = [&](Qt::MouseButton button, Qt::KeyboardModifiers mods,
                                  int fromMs, int toMs, double moveDx = 0.0) {
        const QPoint p1 = waveformPoint(fromMs);
        const QPoint p2 = waveformPoint(toMs, moveDx);
        QTest::mousePress(window, button, mods, p1);
        QTest::mouseMove(window, p2, 20);
        QTest::mouseRelease(window, button, mods, p2);
        settleWaveform();
    };
    const auto clickWaveform = [&](Qt::MouseButton button, int ms) {
        QTest::mouseClick(window, button, Qt::NoModifier, waveformPoint(ms));
        settleWaveform();
    };

    // 1. Default Audio/Drag Timing = true:
    audio->commitLineTiming(1000, 5000);
    settleWaveform();
    clickWaveform(Qt::LeftButton, 2000);
    CHECK(audio->activeStartMs() == 2000 && audio->activeEndMs() == 5000,
          "left-click in empty space did not set start while preserving end:"
              << audio->activeStartMs() << audio->activeEndMs());
    CHECK(undo->canUndo(), "left-click did not create an undo step");
    undo->undo();
    settleWaveform();
    CHECK(audio->activeStartMs() == 1000 && audio->activeEndMs() == 5000,
          "one undo did not restore left-click timing");

    dragWaveform(Qt::LeftButton, Qt::NoModifier, 2000, 2000, 1.0);
    CHECK(audio->activeStartMs() == 2000 && audio->activeEndMs() == 5000,
          "1px jitter on left-click collapsed end time:"
              << audio->activeStartMs() << audio->activeEndMs());
    undo->undo();
    settleWaveform();

    dragWaveform(Qt::LeftButton, Qt::NoModifier, 2000, 3500);
    CHECK(audio->activeStartMs() == 2000 && audio->activeEndMs() == 3500,
          "left-to-right drag did not set [2000, 3500]:"
              << audio->activeStartMs() << audio->activeEndMs());
    undo->undo();
    settleWaveform();
    CHECK(audio->activeStartMs() == 1000 && audio->activeEndMs() == 5000,
          "one undo did not restore left-to-right drag");

    dragWaveform(Qt::LeftButton, Qt::NoModifier, 3500, 1500);
    CHECK(audio->activeStartMs() == 1500 && audio->activeEndMs() == 3500,
          "right-to-left drag did not swap to [1500, 3500]:"
              << audio->activeStartMs() << audio->activeEndMs());

    audio->commitLineTiming(3000, 5000);
    settleWaveform();
    dragWaveform(Qt::LeftButton, Qt::NoModifier, 500, 1500);
    CHECK(audio->activeStartMs() == 500 && audio->activeEndMs() == 1500,
          "left-drag before old start did not set [500, 1500]:"
              << audio->activeStartMs() << audio->activeEndMs());

    audio->commitLineTiming(1000, 2000);
    settleWaveform();
    dragWaveform(Qt::LeftButton, Qt::NoModifier, 4000, 6000);
    CHECK(audio->activeStartMs() == 4000 && audio->activeEndMs() == 6000,
          "left-drag after old end did not set [4000, 6000]:"
              << audio->activeStartMs() << audio->activeEndMs());

    // 2. Audio/Drag Timing = false:
    CHECK(prefs->setOption(QStringLiteral("Audio/Drag Timing"), false),
          "cannot disable Audio/Drag Timing");
    settleWaveform();
    audio->commitLineTiming(1000, 4000);
    settleWaveform();
    dragWaveform(Qt::LeftButton, Qt::NoModifier, 2000, 2500);
    CHECK(audio->activeStartMs() == 2500 && audio->activeEndMs() == 4000,
          "drag with Drag Timing disabled did not move start:"
              << audio->activeStartMs() << audio->activeEndMs());
    dragWaveform(Qt::LeftButton, Qt::NoModifier, 3000, 5500);
    CHECK(audio->activeStartMs() == 4000 && audio->activeEndMs() == 5500,
          "drag past end with Drag Timing disabled did not swap:"
              << audio->activeStartMs() << audio->activeEndMs());

    // 3. Existing marker dragging & zero-duration line:
    audio->commitLineTiming(2000, 2000);
    settleWaveform();
    dragWaveform(Qt::LeftButton, Qt::NoModifier, 2000, 3200);
    CHECK(audio->activeStartMs() == 2000 && audio->activeEndMs() == 3200,
          "zero-duration line drag rightward failed:"
              << audio->activeStartMs() << audio->activeEndMs());
    dragWaveform(Qt::LeftButton, Qt::NoModifier, 3200, 3800);
    CHECK(audio->activeStartMs() == 2000 && audio->activeEndMs() == 3800,
          "grabbing end marker failed:"
              << audio->activeStartMs() << audio->activeEndMs());
    dragWaveform(Qt::LeftButton, Qt::NoModifier, 2000, 4500);
    CHECK(audio->activeStartMs() == 3800 && audio->activeEndMs() == 4500,
          "dragging start marker past end did not swap:"
              << audio->activeStartMs() << audio->activeEndMs());

    // 4. Right-click / Right-drag:
    audio->commitLineTiming(2000, 4000);
    settleWaveform();
    clickWaveform(Qt::RightButton, 5000);
    CHECK(audio->activeStartMs() == 2000 && audio->activeEndMs() == 5000,
          "right-click after start failed:"
              << audio->activeStartMs() << audio->activeEndMs());
    clickWaveform(Qt::RightButton, 1000);
    CHECK(audio->activeStartMs() == 1000 && audio->activeEndMs() == 2000,
          "right-click before start did not swap:"
              << audio->activeStartMs() << audio->activeEndMs());

    // 5. Alt + Left-drag:
    audio->commitLineTiming(1000, 2500);
    settleWaveform();
    dragWaveform(Qt::LeftButton, Qt::AltModifier, 1500, 2500);
    CHECK(audio->activeStartMs() == 2000 && audio->activeEndMs() == 3500,
          "Alt+Left-drag did not shift line range:"
              << audio->activeStartMs() << audio->activeEndMs());

    // 6. Restore default Audio/Drag Timing = true:
    CHECK(prefs->setOption(QStringLiteral("Audio/Drag Timing"), true),
          "cannot restore Audio/Drag Timing");
    audio->closeAudio();
    qInfo() << "Stage 31B passed";
    return 0;
}

#undef CHECK
#include "stage31c1_integration_test.cpp"
#undef CHECK
#include "stage31c2_integration_test.cpp"
#undef CHECK
#include "stage31c3_integration_test.cpp"
#undef CHECK
#include "stage31c4_integration_test.cpp"
#undef CHECK
#include "stage32a_integration_test.cpp"
#undef CHECK
#include "stage32b_integration_test.cpp"
#undef CHECK
#include "stage32c_integration_test.cpp"
