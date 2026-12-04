#include "viewmodels/document_vm.h"
#include "viewmodels/preferences_vm.h"
#include "viewmodels/properties_vm.h"
#include "viewmodels/resample_vm.h"
#include "viewmodels/styles_vm.h"
#include "viewmodels/subtitle_grid_model.h"
#include "viewmodels/video_vm.h"
#include "viewmodels/visual_tools_vm.h"
#include "stage17a_attachments_test.h"

#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHoverEvent>
#include <QQuickItem>
#include <QUrl>

namespace {
using namespace stage17a_attachments_test;

#define CHECK(condition, message) do { if (!(condition)) { \
    qCritical() << "Stage 31C-2:" << __LINE__ << message; return 1; \
} } while (false)

constexpr auto kStage31C2Ass = R"ASS([Script Info]
ScriptType: v4.00+
PlayResX: 1280
PlayResY: 720
[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,36,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,10,10,10,1
[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:00.00,0:00:02.00,Default,,0,0,0,,Line zero active
Dialogue: 0,0:00:01.00,0:00:03.00,Default,,0,0,0,,Line one colliding and in frame at 1.5s
Comment: 0,0:00:01.00,0:00:02.50,Default,,0,0,0,,Line two comment colliding
Dialogue: 0,0:00:04.00,0:00:05.00,Default,,0,0,0,,Line three later
)ASS";

bool writeTinyY4m(const QString &path, int w, int h, int frames = 4) {
    QByteArray data;
    data += QByteArray("YUV4MPEG2 W") + QByteArray::number(w)
          + QByteArray(" H") + QByteArray::number(h)
          + QByteArray(" F25:1 Ip A0:0 C420jpeg\n");
    const int frameBytes = w * h * 3 / 2;
    QByteArray frame(frameBytes, '\x80');
    for (int i = 0; i < frames; ++i) {
        data += "FRAME\n";
        data += frame;
    }
    return writeBytes(path, data);
}
} // namespace

int runStage31C2IntegrationTest(QQmlApplicationEngine &engine) {
    auto *context = engine.rootContext();
    const auto vm = [&](const char *name) { return object(context->contextProperty(QLatin1String(name))); };
    auto *prefs = qobject_cast<PreferencesViewModel *>(vm("preferencesVM"));
    auto *doc = qobject_cast<DocumentViewModel *>(vm("documentVM"));
    auto *grid = qobject_cast<SubtitleGridModel *>(vm("gridModel"));
    auto *props = qobject_cast<PropertiesViewModel *>(vm("propertiesVM"));
    auto *styles = qobject_cast<StylesViewModel *>(vm("stylesVM"));
    auto *video = qobject_cast<VideoViewModel *>(vm("videoVM"));
    auto *visual = qobject_cast<VisualToolsViewModel *>(vm("visualToolsVM"));
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    CHECK(prefs && doc && grid && props && styles && video && visual && window,
          "missing production VMs or main window");
    CHECK(prefs->setOption(QStringLiteral("App/Auto/Load Linked Files"), 0),
          "cannot disable linked-file prompt");

    const QDir userDir(QFileInfo(prefs->configFilePath()).absolutePath());
    const QString assPath = userDir.filePath(QStringLiteral("stage31c2.ass"));
    CHECK(writeBytes(assPath, kStage31C2Ass), "cannot write ASS fixture");
    CHECK(doc->openLocalPath(assPath), "cannot open ASS fixture");
    CHECK(grid->lineCount() == 4, "unexpected line count:" << grid->lineCount());
    grid->setActiveRow(0);
    QCoreApplication::processEvents();

    // 1. Subtitle grid in-frame highlight & collision roles.
    CHECK(video->openDummyVideo(640, 360, 25, 200), "cannot open dummy video");
    video->seekFrame(38); // ~1.52s: lines 0, 1, 2 are visible; line 3 is not.
    QCoreApplication::processEvents();

    const int inFrameRole = role(grid, "inFrame");
    const int collisionRole = role(grid, "isCollision");
    CHECK(inFrameRole >= 0 && collisionRole >= 0, "missing inFrame or isCollision role");

    CHECK(prefs->setOption(QStringLiteral("Subtitle/Grid/Highlight Subtitles in Frame"), true),
          "cannot enable highlight in frame");
    QCoreApplication::processEvents();
    CHECK(grid->data(grid->index(0), inFrameRole).toBool() &&
          grid->data(grid->index(1), inFrameRole).toBool() &&
          grid->data(grid->index(2), inFrameRole).toBool() &&
          !grid->data(grid->index(3), inFrameRole).toBool(),
          "inFrame role mismatch at frame 38");

    CHECK(prefs->setOption(QStringLiteral("Subtitle/Grid/Highlight Subtitles in Frame"), false),
          "cannot disable highlight in frame");
    QCoreApplication::processEvents();
    CHECK(!grid->data(grid->index(0), inFrameRole).toBool() &&
          !grid->data(grid->index(1), inFrameRole).toBool(),
          "inFrame should be false when highlight option is off");
    CHECK(prefs->setOption(QStringLiteral("Subtitle/Grid/Highlight Subtitles in Frame"), true),
          "cannot re-enable highlight in frame");

    // Collision: row 0 is active (0-2s); row 1 (1-3s) & row 2 (1-2.5s) collide; row 0 & row 3 do not.
    CHECK(!grid->data(grid->index(0), collisionRole).toBool() &&
          grid->data(grid->index(1), collisionRole).toBool() &&
          grid->data(grid->index(2), collisionRole).toBool() &&
          !grid->data(grid->index(3), collisionRole).toBool(),
          "collision role mismatch for active row 0");

    grid->setActiveRow(3);
    QCoreApplication::processEvents();
    CHECK(!grid->data(grid->index(0), collisionRole).toBool() &&
          !grid->data(grid->index(1), collisionRole).toBool() &&
          !grid->data(grid->index(3), collisionRole).toBool(),
          "collision role should clear when active row 3 has no overlaps");

    // 2. Six grid color overrides.
    const QColor collisionColor(QStringLiteral("#ee2233"));
    const QColor inframeColor(QStringLiteral("#fff4cc"));
    const QColor selectedCommentColor(QStringLiteral("#cceeee"));
    const QColor headerColor(QStringLiteral("#99ccee"));
    const QColor leftColColor(QStringLiteral("#bbddaa"));
    const QColor linesColor(QStringLiteral("#778899"));
    CHECK(prefs->setColorOverridesEnabled(QStringLiteral("grid"), true) &&
          prefs->setColorOverride(QStringLiteral("grid"), QStringLiteral("Collision"), collisionColor) &&
          prefs->setColorOverride(QStringLiteral("grid"), QStringLiteral("Background/Inframe"), inframeColor) &&
          prefs->setColorOverride(QStringLiteral("grid"), QStringLiteral("Background/Selected Comment"), selectedCommentColor) &&
          prefs->setColorOverride(QStringLiteral("grid"), QStringLiteral("Header"), headerColor) &&
          prefs->setColorOverride(QStringLiteral("grid"), QStringLiteral("Left Column"), leftColColor) &&
          prefs->setColorOverride(QStringLiteral("grid"), QStringLiteral("Lines"), linesColor),
          "cannot set grid color overrides");
    QCoreApplication::processEvents();
    QTest::qWait(20);

    auto *gridHeader = visualItem(window->contentItem(), QStringLiteral("subtitleGridHeader"));
    auto *gridHeaderLine = visualItem(window->contentItem(), QStringLiteral("subtitleGridHeaderLine"));
    auto *gridLeftCol = visualItem(window->contentItem(), QStringLiteral("subtitleGridLeftColumn"));
    auto *gridRowLine = visualItem(window->contentItem(), QStringLiteral("subtitleGridRowLine"));
    CHECK(gridHeader && gridHeaderLine && gridLeftCol && gridRowLine, "grid color items missing");
    CHECK(gridHeader->property("color").value<QColor>() == headerColor &&
          gridHeaderLine->property("color").value<QColor>() == linesColor &&
          gridLeftCol->isVisible() && gridLeftCol->property("color").value<QColor>() == leftColColor &&
          gridRowLine->isVisible() && gridRowLine->property("color").value<QColor>() == linesColor,
          "grid color overrides did not reach header/left column/lines");

    // Select comment row 2 and verify Selected Comment background color.
    grid->setActiveRow(2);
    QCoreApplication::processEvents();
    QTest::qWait(20);
    auto *gridList = visualItem(window->contentItem(), QStringLiteral("subtitleGridList"));
    CHECK(gridList, "subtitleGridList missing");
    QQuickItem *commentRowItem = nullptr;
    for (auto *child : gridList->childItems()) {
        for (auto *grand : child->childItems()) {
            if (grand->objectName() == QLatin1String("subtitleGridRow") &&
                grand->property("docRow").toInt() == 2) {
                commentRowItem = grand;
                break;
            }
        }
        if (commentRowItem) break;
    }
    if (!commentRowItem) {
        for (auto *child : gridList->childItems()) {
            if (child->objectName() == QLatin1String("subtitleGridRow") &&
                child->property("docRow").toInt() == 2) {
                commentRowItem = child;
                break;
            }
        }
    }
    CHECK(commentRowItem && commentRowItem->property("color").value<QColor>() == selectedCommentColor,
          "selected comment row did not adopt Selected Comment color");
    CHECK(prefs->setColorOverridesEnabled(QStringLiteral("grid"), false),
          "cannot reset grid color overrides");

    // 3. Visual tools Autohide (Tool/Visual/Autohide).
    visual->setActiveTool(VisualToolsViewModel::DragPos);
    auto *overlay = visualItem(window->contentItem(), QStringLiteral("visualOverlay"));
    CHECK(overlay, "visualOverlay missing");
    CHECK(prefs->setOption(QStringLiteral("Tool/Visual/Autohide"), false), "cannot disable autohide");
    QCoreApplication::processEvents();
    CHECK(overlay->property("toolsVisible").toBool(), "tools should be visible when autohide is off");

    CHECK(prefs->setOption(QStringLiteral("Tool/Visual/Autohide"), true), "cannot enable autohide");
    QCoreApplication::processEvents();
    CHECK(!overlay->property("toolsVisible").toBool(), "tools should hide when autohide is on and not hovered");

    const QPointF overlayCenter(std::max(1.0, overlay->width() / 2.0),
                                std::max(1.0, overlay->height() / 2.0));
    {
        QHoverEvent enter(QEvent::HoverEnter, overlayCenter, overlay->mapToScene(overlayCenter), QPointF());
        QCoreApplication::sendEvent(overlay, &enter);
    }
    QCoreApplication::processEvents();
    CHECK(overlay->property("toolsVisible").toBool(), "tools should appear on hover enter");
    {
        QHoverEvent leave(QEvent::HoverLeave, QPointF(-10, -10), QPointF(-10, -10), overlayCenter);
        QCoreApplication::sendEvent(overlay, &leave);
    }
    QCoreApplication::processEvents();
    CHECK(!overlay->property("toolsVisible").toBool(), "tools should hide again on hover leave");
    CHECK(prefs->setOption(QStringLiteral("Tool/Visual/Autohide"), false), "cannot restore autohide");

    // 4. Video wheel zoom (Video/Default to Video Zoom).
    video->setZoomPercent(100);
    CHECK(prefs->setOption(QStringLiteral("Video/Disable Scroll Zoom"), false) &&
          prefs->setOption(QStringLiteral("Video/Reverse Zoom"), false) &&
          prefs->setOption(QStringLiteral("Video/Default to Video Zoom"), false),
          "cannot set default wheel zoom options");
    QCoreApplication::processEvents();
    CHECK(!video->wheelZoom(120, false, false) && video->zoomPercent() == 100,
          "plain wheel on embedded video should not zoom when Default to Video Zoom is false");
    CHECK(video->wheelZoom(120, true, false) && video->zoomPercent() > 100,
          "Ctrl+wheel on embedded video should zoom when Default to Video Zoom is false");

    video->setZoomPercent(100);
    CHECK(prefs->setOption(QStringLiteral("Video/Default to Video Zoom"), true),
          "cannot enable Default to Video Zoom");
    QCoreApplication::processEvents();
    CHECK(!video->wheelZoom(120, true, false) && video->zoomPercent() == 100,
          "Ctrl+wheel should not zoom when Default to Video Zoom is true");
    CHECK(video->wheelZoom(120, false, false) && video->zoomPercent() > 100,
          "plain wheel should zoom when Default to Video Zoom is true");

    CHECK(prefs->setOption(QStringLiteral("Video/Disable Scroll Zoom"), true),
          "cannot disable scroll zoom");
    CHECK(!video->wheelZoom(120, false, false) && !video->wheelZoom(120, true, false),
          "Disable Scroll Zoom should block both wheel modes");
    CHECK(prefs->setOption(QStringLiteral("Video/Disable Scroll Zoom"), false) &&
          prefs->setOption(QStringLiteral("Video/Default to Video Zoom"), false),
          "cannot restore wheel zoom defaults");
    video->closeVideo();

    // 5. Video/Script Resolution Mismatch (0=Never, 1=Ask, 2=Always set, 3=Always resample).
    const QString y4mPath = userDir.filePath(QStringLiteral("mismatch_300x200.y4m"));
    CHECK(writeTinyY4m(y4mPath, 300, 200), "cannot write tiny Y4M");

    // Mode 0: Never
    CHECK(doc->openLocalPath(assPath), "cannot reopen ASS for mode 0");
    CHECK(prefs->setOption(QStringLiteral("Video/Script Resolution Mismatch"), 0), "cannot set mode 0");
    CHECK(video->openLocalPath(y4mPath), "cannot open Y4M in mode 0");
    CHECK(props->playResX() == 1280 && props->playResY() == 720,
          "mode 0 should leave script resolution unchanged");
    video->closeVideo();

    // Mode 2: Always set (updates PlayRes without scaling style fontsize)
    CHECK(doc->openLocalPath(assPath), "cannot reopen ASS for mode 2");
    CHECK(prefs->setOption(QStringLiteral("Video/Script Resolution Mismatch"), 2), "cannot set mode 2");
    CHECK(video->openLocalPath(y4mPath), "cannot open Y4M in mode 2");
    CHECK(props->playResX() == 300 && props->playResY() == 200,
          "mode 2 should set script resolution to video");
    styles->handleDocumentReload();
    CHECK(qRound(styles->fontSize()) == 36, "mode 2 should not scale style font size");
    video->closeVideo();

    // Mode 3: Always resample (updates PlayRes and scales style fontsize 36 * 200 / 720 = 10)
    CHECK(doc->openLocalPath(assPath), "cannot reopen ASS for mode 3");
    CHECK(prefs->setOption(QStringLiteral("Video/Script Resolution Mismatch"), 3), "cannot set mode 3");
    CHECK(video->openLocalPath(y4mPath), "cannot open Y4M in mode 3");
    CHECK(props->playResX() == 300 && props->playResY() == 200,
          "mode 3 should resample script resolution to video");
    styles->handleDocumentReload();
    CHECK(qRound(styles->fontSize()) == 10, "mode 3 should scale style font size:" << styles->fontSize());
    video->closeVideo();

    // Mode 1: Ask (openVideo triggers resolutionMismatchDialog)
    CHECK(doc->openLocalPath(assPath), "cannot reopen ASS for mode 1");
    CHECK(prefs->setOption(QStringLiteral("Video/Script Resolution Mismatch"), 1), "cannot set mode 1");
    CHECK(video->openVideo(QUrl::fromLocalFile(y4mPath)), "cannot open Y4M via openVideo in mode 1");
    auto *mismatchDialog = qmlObject(window, QStringLiteral("resolutionMismatchDialog"));
    CHECK(mismatchDialog && QTest::qWaitFor([&] { return mismatchDialog->property("visible").toBool(); }, timeout),
          "mode 1 openVideo did not show resolutionMismatchDialog");
    auto *resampleRadio = visualItem(window->contentItem(), QStringLiteral("resolutionMismatchResampleRadio"));
    CHECK(resampleRadio && click(resampleRadio), "cannot select resample radio");
    CHECK(QMetaObject::invokeMethod(mismatchDialog, "accept"), "cannot accept resolutionMismatchDialog");
    QCoreApplication::processEvents();
    CHECK(props->playResX() == 300 && props->playResY() == 200,
          "accepting mismatch dialog did not update script resolution");
    styles->handleDocumentReload();
    CHECK(qRound(styles->fontSize()) == 10, "accepting mismatch dialog with Resample did not scale font size");

    video->closeVideo();
    qInfo() << "Stage 31C-2 passed";
    return 0;
}
