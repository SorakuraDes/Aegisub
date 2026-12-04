#include "viewmodels/audio_vm.h"
#include "viewmodels/preferences_vm.h"
#include "viewmodels/video_vm.h"
#include "stage17a_attachments_test.h"

#include <QColor>
#include <QQuickItem>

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
