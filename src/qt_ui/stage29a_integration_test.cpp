#include "../ass_dialogue.h"
#include "../options.h"
#include "aegisub_core.h"
#include "video_viewport_item.h"
#include "viewmodels/document_vm.h"
#include "viewmodels/hotkey_vm.h"
#include "viewmodels/subtitle_grid_model.h"
#include "viewmodels/undo_manager.h"
#include "viewmodels/video_vm.h"
#include "viewmodels/visual_tools_vm.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QScreen>
#include <QSignalSpy>
#include <QTest>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace {
#define CHECK(condition) do { \
    if (!(condition)) { \
        qCritical() << "Stage 29A:" << __LINE__ << #condition; \
        return 1; \
    } \
} while (false)

constexpr auto detachCommand = "video/detach";
constexpr auto enabledKey = "Video/Detached/Enabled";
constexpr auto xKey = "Video/Detached/Last/X";
constexpr auto yKey = "Video/Detached/Last/Y";
constexpr auto maxKey = "Video/Detached/Maximized";

template<class T>
T *viewModel(QQmlApplicationEngine &engine, const char *name) {
    return qobject_cast<T *>(engine.rootContext()->contextProperty(QString::fromLatin1(name)).value<QObject *>());
}

bool writeFile(const QString &path, const QByteArray &data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

VideoViewportItem *viewport(QObject *panel) {
    return panel ? panel->findChild<VideoViewportItem *>("videoViewport") : nullptr;
}

bool activate(QQuickWindow *window) {
    window->requestActivate();
    const bool focused = QTest::qWaitFor([&] { return QGuiApplication::focusWindow() == window; });
    if (!focused)
        qWarning() << "Detached focus" << window->isVisible() << window->isExposed() << window->flags()
                   << window->geometry() << QGuiApplication::focusWindow();
    return focused;
}
} // namespace

int runStage29AIntegrationTest(QQmlApplicationEngine &engine) {
    auto *main = qobject_cast<QQuickWindow *>(engine.rootObjects().front());
    auto *video = viewModel<VideoViewModel>(engine, "videoVM");
    auto *hotkey = viewModel<HotkeyViewModel>(engine, "hotkeyVM");
    auto *document = viewModel<DocumentViewModel>(engine, "documentVM");
    auto *grid = viewModel<SubtitleGridModel>(engine, "gridModel");
    auto *undo = viewModel<UndoManager>(engine, "undoVM");
    auto *tools = viewModel<VisualToolsViewModel>(engine, "visualToolsVM");
    CHECK(main && video && hotkey && config::opt && document && grid && undo && tools);
    auto *detached = main->findChild<QQuickWindow *>("detachedVideoWindow");
    auto *menuItem = main->findChild<QObject *>("detachVideoMenuItem");
    auto *embedded = viewport(main->findChild<QObject *>("videoPanelLoader"));
    CHECK(detached && menuItem && embedded);
    const auto checked = [&] { return menuItem->property("checked").toBool(); };
    const auto detachedPanel = [&] { return detached->property("panel").value<QObject *>(); };
    CHECK(!menuItem->property("enabled").toBool() && !checked() && !hotkey->dispatch(detachCommand));

    const auto configDir = qEnvironmentVariable("AEGISUB_QT_CONFIG_DIR");
    CHECK(!configDir.isEmpty());
    const QDir temp(configDir);
    const auto subtitles = temp.filePath("video.ass");
    CHECK(writeFile(subtitles, "[Script Info]\nScriptType: v4.00+\nPlayResX: 640\nPlayResY: 360\n\n[Events]\n"
        "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
        "Dialogue: 0,0:00:00.00,0:00:09.00,Default,,0,0,0,,{\\pos(100,100)}Detached test\n"));
    CHECK(document->openLocalPath(subtitles));
    grid->selectSingle(0);
    CHECK(video->openDummyVideo(640, 360, 24.0, 240));
    CHECK(menuItem->property("enabled").toBool() && !checked() && embedded->isVisible());
    OPT_SET(xKey)->SetInt(50000);
    OPT_SET(yKey)->SetInt(50000);
    video->seekFrame(12);
    const QImage originalFrame = embedded->frame();
    CHECK(!originalFrame.isNull());
    video->togglePlay();
    CHECK(video->isPlaying());
    CHECK(hotkey->dispatch(detachCommand));
    CHECK(video->detached() && checked() && !embedded->isEnabled());
    CHECK(detached->isVisible());
    auto *view = viewport(detachedPanel());
    CHECK(view && view != embedded && view->window() == detached && view->frame() == originalFrame);
    CHECK(!video->isPlaying() && video->currentFrame() == 12 && OPT_GET(enabledKey)->GetBool());
    CHECK(detached->title() == QStringLiteral("Video: ") + video->videoName());
    CHECK(QTest::qWaitFor([&] {
        return detached->screen()->availableGeometry().contains(detached->frameGeometry());
    }));
    CHECK(activate(detached));
    QTest::keyClick(detached, Qt::Key_Space, Qt::ControlModifier);
    CHECK(detached->activeFocusItem() && detached->activeFocusItem()->objectName() == "videoSeekSlider");

    QTest::keyClick(detached, Qt::Key_P, Qt::ControlModifier);
    CHECK(video->isPlaying());
    QTest::keyClick(detached, Qt::Key_P, Qt::ControlModifier);
    CHECK(!video->isPlaying());
    const int frame = video->currentFrame();
    QTest::keyClick(detached, Qt::Key_Right);
    CHECK(video->currentFrame() == frame + 1);
    const auto keys = temp.filePath("keyframes.txt");
    CHECK(writeFile(keys, "# keyframe format v1\nfps 0\n0\n72\n120\n"));
    CHECK(video->loadKeyframesFile(keys));
    QTest::keyClick(detached, Qt::Key_Right, Qt::ShiftModifier);
    CHECK(video->currentFrame() == 72);
    QTest::keyClick(detached, Qt::Key_S);
    CHECK(tools->activeTool() == VisualToolsViewModel::DragPos);

    const auto beforeDrag = grid->dialogueAt(0)->Text.get();
    QSignalSpy dragEnded(tools, &VisualToolsViewModel::dragEnded);
    const auto image = view->contentRect();
    const auto handle = view->mapToScene(image.topLeft() + QPointF(image.width() * 100 / 640,
                                                                 image.height() * 100 / 360)).toPoint();
    QTest::mousePress(detached, Qt::LeftButton, Qt::NoModifier, handle);
    QTest::mouseMove(detached, handle + QPoint(25, 20));
    CHECK(grid->dialogueAt(0)->Text.get() != beforeDrag);
    QTest::mouseRelease(detached, Qt::LeftButton, Qt::NoModifier, handle + QPoint(25, 20));
    CHECK(dragEnded.count() == 1);
    undo->undo();
    CHECK(grid->dialogueAt(0)->Text.get() == beforeDrag);
    QTest::mousePress(detached, Qt::LeftButton, Qt::NoModifier, handle);
    QTest::mouseMove(detached, handle + QPoint(25, 20));
    CHECK(grid->dialogueAt(0)->Text.get() != beforeDrag);
    CHECK(hotkey->dispatch(detachCommand) && dragEnded.count() == 2 && !detached->mouseGrabberItem());
    QTest::mouseRelease(main, Qt::LeftButton, Qt::NoModifier);
    undo->undo();
    CHECK(grid->dialogueAt(0)->Text.get() == beforeDrag);
    CHECK(hotkey->dispatch(detachCommand) && activate(detached));
    view = viewport(detachedPanel());
    CHECK(view);

    for (const auto *command : {"video/zoom/50", "video/zoom/100", "video/zoom/200",
                                "video/zoom/in", "video/zoom/out"})
        CHECK(!hotkey->dispatch(QString::fromLatin1(command)));
    auto *zoom = detachedPanel()->findChild<QQuickItem *>("detachedVideoZoom");
    CHECK(zoom && zoom->isVisible());
    // Stage 31B applies Video/Default Zoom when opening; start from Fit so the
    // Down key still selects the first explicit 25% step.
    video->setZoomPercent(0);
    zoom->forceActiveFocus();
    QTest::keyClick(detached, Qt::Key_Down);
    CHECK(video->zoomPercent() == 25);
    const auto wheelPoint = view->mapToScene(view->contentRect().center());
    QWheelEvent wheel(wheelPoint, detached->mapToGlobal(wheelPoint.toPoint()), {}, QPoint(0, 120),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(detached, &wheel);
    CHECK(video->zoomPercent() > 25);
    video->setZoomPercent(0);

    const auto point = (view->contentRect().topLeft() + QPointF(view->contentRect().width() / 4, view->contentRect().height() / 4)).toPoint();
    QTest::mouseClick(detached, Qt::RightButton, Qt::NoModifier, view->mapToScene(point).toPoint());
    auto *context = detachedPanel()->findChild<QObject *>("videoContextMenu");
    CHECK(context && QTest::qWaitFor([&] { return context->property("visible").toBool(); }));
    CHECK(view->hasHoverPosition());
    const auto coords = view->hoverScriptPoint(640, 360);
    QVariant triggered;
    CHECK(QMetaObject::invokeMethod(context, "triggerContextCommand", Q_RETURN_ARG(QVariant, triggered),
        Q_ARG(QVariant, QVariant(QStringLiteral("video/copy_coordinates")))) && triggered.toBool());
    const auto copied = QGuiApplication::clipboard()->text().split(',');
    CHECK(copied.size() == 2 && std::abs(copied[0].toDouble() - coords.x()) < 0.02 &&
          std::abs(copied[1].toDouble() - coords.y()) < 0.02);

    const auto work = detached->screen()->availableGeometry();
    const QPoint normalPosition = work.topLeft() + QPoint(55, 65);
    detached->setPosition(normalPosition);
    CHECK(QTest::qWaitFor([&] {
        return OPT_GET(xKey)->GetInt() == normalPosition.x() &&
               OPT_GET(yKey)->GetInt() == normalPosition.y();
    }));
    detached->showMaximized();
    CHECK(QTest::qWaitFor([&] { return OPT_GET(maxKey)->GetBool(); }));
    const QImage lastImage = view->frame();
    const int lastFrame = video->currentFrame();
    detached->close();
    CHECK(!detached->isVisible() && !checked() && !video->detached() && embedded->isVisible());
    CHECK(!OPT_GET(enabledKey)->GetBool());
    CHECK(!lastImage.isNull() && embedded->frame() == lastImage && video->currentFrame() == lastFrame);
    CHECK(hotkey->dispatch("video/zoom/100"));
    CHECK(hotkey->dispatch(detachCommand));
    CHECK(QTest::qWaitFor([&] {
        return detached->isVisible() && detached->windowStates().testFlag(Qt::WindowMaximized);
    }));
    detached->showNormal();
    CHECK(QTest::qWaitFor([&] { return !OPT_GET(maxKey)->GetBool(); }));
    const auto clientArea = work.marginsRemoved(detached->frameMargins());
    const QPoint expected(
        std::clamp(normalPosition.x(), clientArea.left(), clientArea.right() - detached->width() + 1),
        std::clamp(normalPosition.y(), clientArea.top(), clientArea.bottom() - detached->height() + 1));
    CHECK(detached->position() == expected);

    CHECK(hotkey->dispatch("video/close"));
    CHECK(!video->hasVideo() && !detached->isVisible() && !checked() && !embedded->isVisible());
    CHECK(OPT_GET(enabledKey)->GetBool());
    CHECK(video->openDummyVideoOptions(800, 450, "30", 360, "#202020", true));
    CHECK(checked() && viewport(detachedPanel()) && !viewport(detachedPanel())->frame().isNull());
    CHECK(detached->title() == QStringLiteral("Video: Dummy 800x450 @ 30 fps"));

    const auto media = temp.filePath("real-video.y4m");
    QByteArray samples("YUV4MPEG2 W64 H36 F25:1 Ip A1:1 C420jpeg\n");
    for (int i = 0; i < 8; ++i)
        samples += "FRAME\n" + QByteArray(64 * 36, '\x80') + QByteArray(64 * 36 / 2, '\x80');
    CHECK(writeFile(media, samples) && video->openLocalPath(media));
    CHECK(detached->isVisible() && detached->title() == QStringLiteral("Video: real-video.y4m"));
    CHECK(viewport(detachedPanel())->frame().size() == QSize(64, 36));

    for (int i = 0; i < 4; ++i) {
        const QImage current = video->currentImage();
        CHECK(hotkey->dispatch(detachCommand) && !checked() && embedded->frame() == current);
        CHECK(hotkey->dispatch(detachCommand) && checked() && viewport(detachedPanel())->frame() == current);
        QCoreApplication::processEvents();
    }
    CHECK(!document->dirty());
    CHECK(main->close());
    CHECK(QTest::qWaitFor([&] { return !main->isVisible() && !detached->isVisible(); }));
    CHECK(OPT_GET(enabledKey)->GetBool());
    QString error;
    CHECK(aegisub_qt::FlushOptions(&error));
    QFile options(aegisub_qt::OptionsFilePath());
    CHECK(options.open(QIODevice::ReadOnly));
    const auto stored = QJsonDocument::fromJson(options.readAll()).object()["Video"].toObject()["Detached"].toObject();
    CHECK(stored["Enabled"].toBool() && !stored["Maximized"].toBool());
    CHECK(stored["Last"].toObject()["X"].toInt() == OPT_GET(xKey)->GetInt() &&
          stored["Last"].toObject()["Y"].toInt() == OPT_GET(yKey)->GetInt());
    qInfo() << "Stage 29A integration passed on" << QGuiApplication::platformName();
    return 0;
}
