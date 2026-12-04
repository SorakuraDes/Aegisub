// Stage 20 integration test: full grid/video context menus, video pan and
// frame capture, plus the high-frequency hotkeys (keyframe/boundary seek,
// zoom steps, numpad audio audition, timing nudges and edit-box colour tags).
//
// Runs against the real QML window and view models, the ffms2 dummy provider,
// libass (composited / subtitles-only frames) and the original default hotkey
// table, so it exercises the same paths as the desktop application.
#include "../ass_dialogue.h"

#include "video_viewport_item.h"
#include "viewmodels/audio_vm.h"
#include "viewmodels/document_vm.h"
#include "viewmodels/edit_box_vm.h"
#include "viewmodels/hotkey_vm.h"
#include "viewmodels/preferences_vm.h"
#include "viewmodels/subtitle_grid_model.h"
#include "viewmodels/theme_vm.h"
#include "viewmodels/undo_manager.h"
#include "viewmodels/video_vm.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHoverEvent>
#include <QImage>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>
#include <QVariantList>

#include <cmath>

namespace {

#define CHECK(condition, message) do { \
    if (!(condition)) { \
        qCritical() << "Stage 20:" << __LINE__ << message; \
        return 1; \
    } \
} while (false)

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
Dialogue: 0,0:00:00.50,0:00:10.00,Default,,0,0,0,,{\an5\pos(320,180)\fs96\bord0\c&H0000FF&}RGB
Dialogue: 0,0:00:01.00,0:00:03.00,Default,,0,0,0,,Line Two
Dialogue: 0,0:00:03.00,0:00:05.00,Default,,0,0,0,,Line Three
Dialogue: 0,0:00:05.00,0:00:07.00,Default,,0,0,0,,Line Four
Dialogue: 0,0:00:07.00,0:00:09.00,Default,,0,0,0,,Line Five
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

QObject *namedObject(QQuickWindow *window, const QString &name) {
    if (auto *found = window->findChild<QObject *>(name))
        return found;
    for (auto *top : QGuiApplication::topLevelWindows()) {
        if (auto *found = top->findChild<QObject *>(name))
            return found;
    }
    return nullptr;
}

void settle(int ms = 40) {
    QCoreApplication::processEvents();
    QTest::qWait(ms);
    QCoreApplication::processEvents();
}

bool focusWindow(QQuickWindow *window) {
    window->requestActivate();
    return QTest::qWaitFor([&] { return window->isActive(); }, 3000);
}

bool focusItem(QQuickWindow *window, QQuickItem *item) {
    window->requestActivate();
    item->forceActiveFocus();
    return QTest::qWaitFor([&] { return window->isActive() && item->hasActiveFocus(); }, 3000);
}

bool writeAll(const QString &path, const QByteArray &data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size();
}

QByteArray keyframeFile(const std::vector<int> &frames) {
    QByteArray data("# keyframe format v1\nfps 0\n");
    for (int frame : frames)
        data += QByteArray::number(frame) + '\n';
    return data;
}

QString lineText(SubtitleGridModel *grid, int row) {
    auto *line = grid->dialogueAt(row);
    return line ? QString::fromStdString(line->Text) : QString();
}

QVariant invoke0(QObject *target, const char *method) {
    QVariant result;
    if (!target || !QMetaObject::invokeMethod(target, method, Q_RETURN_ARG(QVariant, result)))
        return {};
    return result;
}

QVariant invoke1(QObject *target, const char *method, const QVariant &arg) {
    QVariant result;
    if (!target || !QMetaObject::invokeMethod(target, method, Q_RETURN_ARG(QVariant, result),
                                             Q_ARG(QVariant, arg)))
        return {};
    return result;
}

QVariant invoke2(QObject *target, const char *method, const QVariant &a, const QVariant &b) {
    QVariant result;
    if (!target || !QMetaObject::invokeMethod(target, method, Q_RETURN_ARG(QVariant, result),
                                             Q_ARG(QVariant, a), Q_ARG(QVariant, b)))
        return {};
    return result;
}

void invokeVoidQObject(QObject *target, const char *method) {
    if (target)
        QMetaObject::invokeMethod(target, method);
}

QVariantList contextIds(QObject *menu) {
    return invoke0(menu, "contextCommandIds").toList();
}

bool triggerContext(QObject *menu, const QString &id) {
    return invoke1(menu, "triggerContextCommand", id).toBool();
}

bool isRed(QRgb pixel) {
    const int r = qRed(pixel);
    const int g = qGreen(pixel);
    const int b = qBlue(pixel);
    return r > 150 && r > g + 70 && r > b + 70;
}

int redPixels(const QImage &image) {
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (isRed(image.pixel(x, y)))
                ++count;
        }
    }
    return count;
}

int opaquePixels(const QImage &image) {
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(image.pixel(x, y)) > 16)
                ++count;
        }
    }
    return count;
}

QString joinIds(const QVariantList &ids) {
    QStringList list;
    for (const auto &id : ids)
        list << id.toString();
    return list.join(QLatin1Char(','));
}

QStringList expectedGridCommands() {
    return {
        QStringLiteral("subtitle/insert/before"),
        QStringLiteral("subtitle/insert/after"),
        QStringLiteral("subtitle/insert/before/videotime"),
        QStringLiteral("subtitle/insert/after/videotime"),
        QStringLiteral("edit/line/duplicate"),
        QStringLiteral("edit/line/split/before"),
        QStringLiteral("edit/line/split/after"),
        QStringLiteral("grid/swap"),
        QStringLiteral("edit/line/join/concatenate"),
        QStringLiteral("edit/line/join/keep_first"),
        QStringLiteral("edit/line/join/as_karaoke"),
        QStringLiteral("time/continuous/start"),
        QStringLiteral("time/continuous/end"),
        QStringLiteral("edit/line/recombine"),
        QStringLiteral("audio/save/clip"),
        QStringLiteral("grid/fold/create"),
        QStringLiteral("grid/fold/toggle"),
        QStringLiteral("grid/fold/clear"),
        QStringLiteral("edit/line/cut"),
        QStringLiteral("edit/line/copy"),
        QStringLiteral("edit/line/paste"),
        QStringLiteral("edit/line/paste/over"),
        QStringLiteral("edit/line/delete"),
    };
}

QStringList expectedVideoCommands() {
    return {
        QStringLiteral("video/frame/save"),
        QStringLiteral("video/frame/copy"),
        QStringLiteral("video/frame/save/raw"),
        QStringLiteral("video/frame/copy/raw"),
        QStringLiteral("video/frame/save/subs"),
        QStringLiteral("video/frame/copy/subs"),
        QStringLiteral("video/copy_coordinates"),
        QStringLiteral("video/pan_reset"),
    };
}

void saveScreenshot(QQuickWindow *window, const QString &directory, const QString &name) {
    if (!window)
        return;
    const QImage image = window->grabWindow();
    if (!image.isNull())
        image.save(QDir(directory).filePath(name));
}

void grabMenu(QObject *menu, const QString &directory, const QString &name) {
    if (!menu)
        return;
    if (auto *content = menu->property("contentItem").value<QQuickItem *>())
        saveScreenshot(content->window(), directory, name);
}

} // namespace

int runStage20IntegrationTest(QQmlApplicationEngine &engine) {
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    CHECK(window, "no main window");
    auto *grid = vm<SubtitleGridModel>(engine, "gridModel");
    auto *editBox = vm<EditBoxViewModel>(engine, "editBoxVM");
    auto *video = vm<VideoViewModel>(engine, "videoVM");
    auto *audio = vm<AudioViewModel>(engine, "audioVM");
    auto *undo = vm<UndoManager>(engine, "undoVM");
    auto *document = vm<DocumentViewModel>(engine, "documentVM");
    auto *theme = vm<ThemeViewModel>(engine, "themeVM");
    auto *hotkeys = vm<HotkeyViewModel>(engine, "hotkeyVM");
    auto *preferences = vm<PreferencesViewModel>(engine, "preferencesVM");
    CHECK(grid && editBox && video && audio && undo && document && theme && hotkeys
              && preferences,
          "missing view model");

    // ---- Fixture and media ------------------------------------------------
    QTemporaryDir temp;
    CHECK(temp.isValid(), "cannot create the temporary directory" << temp.errorString()
                              << "tempPath" << QDir::tempPath());
    const QString assPath = temp.path() + QStringLiteral("/stage20.ass");
    CHECK(writeAll(assPath, QByteArray(kAssFixture)), "cannot write the ASS fixture");
    CHECK(document->openLocalPath(assPath), "cannot open the ASS fixture: "
                                            << document->lastError());
    settle();
    CHECK(grid->lineCount() == 5, "unexpected line count" << grid->lineCount());

    CHECK(video->openDummyVideo(640, 360, 24.0, 600), "cannot open the dummy video");
    settle();
    CHECK(video->hasVideo() && video->frameCount() == 600, "dummy video not open");
    CHECK(focusWindow(window), "the main window did not activate");

    auto *gridRoot = qobject_cast<QQuickItem *>(visualItem(window->contentItem(), QStringLiteral("subtitleGrid")));
    auto *videoRoot = qobject_cast<QQuickItem *>(visualItem(window->contentItem(), QStringLiteral("videoPanel")));
    auto *viewport = qobject_cast<VideoViewportItem *>(visualItem(window->contentItem(), QStringLiteral("videoViewport")));
    CHECK(gridRoot && videoRoot && viewport, "grid/video QML items missing");
    CHECK(viewport->width() > 0 && viewport->height() > 0, "the video viewport has no size");

    auto *gridMenu = namedObject(window, QStringLiteral("subtitleGridRowMenu"));
    auto *videoMenu = namedObject(window, QStringLiteral("videoContextMenu"));
    CHECK(gridMenu && videoMenu, "context menus missing");

    // ---- Context menu coverage -------------------------------------------
    const auto gridIds = contextIds(gridMenu);
    CHECK(gridIds.size() == 23, "unexpected grid context item count" << gridIds.size());
    const auto expectedGrid = expectedGridCommands();
    for (int i = 0; i < expectedGrid.size(); ++i) {
        CHECK(gridIds.at(i).toString() == expectedGrid.at(i),
              "grid context item" << i << "is" << gridIds.at(i).toString()
                  << "expected" << expectedGrid.at(i));
    }
    const auto videoIds = contextIds(videoMenu);
    CHECK(videoIds.size() == 8, "unexpected video context item count" << videoIds.size());
    const auto expectedVideo = expectedVideoCommands();
    for (int i = 0; i < expectedVideo.size(); ++i) {
        CHECK(videoIds.at(i).toString() == expectedVideo.at(i),
              "video context item" << i << "is" << videoIds.at(i).toString()
                  << "expected" << expectedVideo.at(i));
    }

    // ---- Frame capture: composite / raw / subs ---------------------------
    grid->selectSingle(0);
    settle();
    video->seekFrame(video->frameAtTimeMs(2000, false));
    settle(80);
    const QString compositePath = QDir(temp.path()).filePath(QStringLiteral("composite.png"));
    const QString rawPath = QDir(temp.path()).filePath(QStringLiteral("raw.png"));
    const QString subsPath = QDir(temp.path()).filePath(QStringLiteral("subs.png"));
    CHECK(video->saveFrameSnapshotToPath(QStringLiteral("composite"), compositePath),
          "cannot save the composite frame:" << video->lastError());
    CHECK(video->saveFrameSnapshotToPath(QStringLiteral("raw"), rawPath),
          "cannot save the raw frame:" << video->lastError());
    CHECK(video->saveFrameSnapshotToPath(QStringLiteral("subs"), subsPath),
          "cannot save the subtitles-only frame:" << video->lastError());
    const QImage composite(compositePath);
    const QImage raw(rawPath);
    const QImage subs(subsPath);
    CHECK(!composite.isNull() && !raw.isNull() && !subs.isNull(), "snapshot PNG unreadable");
    CHECK(composite.size() == QSize(640, 360), "unexpected composite size" << composite.size());
    CHECK(redPixels(composite) > 100, "the composite frame has no subtitle pixels"
                                          << redPixels(composite));
    CHECK(redPixels(raw) == 0, "the raw frame contains subtitle pixels" << redPixels(raw));
    CHECK(redPixels(subs) > 100, "the subtitles-only frame has no subtitle pixels"
                                     << redPixels(subs));
    CHECK(opaquePixels(subs) > 100, "the subtitles-only frame is fully transparent");
    CHECK(opaquePixels(subs) < subs.width() * subs.height() / 2,
          "the subtitles-only frame has an opaque background");
    CHECK(qAlpha(subs.pixel(0, 0)) == 0, "the subtitles-only background is not transparent");

    const QString unicodeDir = QDir(temp.path()).filePath(QStringLiteral("中文 目录"));
    const QString unicodePath = QDir(unicodeDir).filePath(QStringLiteral("画面 截图.png"));
    CHECK(video->saveFrameSnapshotToPath(QStringLiteral("composite"), unicodePath),
          "cannot save to a Chinese path:" << video->lastError());
    CHECK(QFileInfo::exists(unicodePath), "the Chinese-path snapshot was not written");
    CHECK(redPixels(QImage(unicodePath)) > 100, "the Chinese-path snapshot is wrong");

    const QString defaultPath = video->defaultSnapshotPath(QStringLiteral("composite"));
    const QString defaultName = QFileInfo(defaultPath).fileName();
    CHECK(defaultName.startsWith(QStringLiteral("dummy_")),
          "the default snapshot name does not contain the video name" << defaultName);
    CHECK(defaultName.contains(QStringLiteral("_%1.png").arg(video->currentFrame())),
          "the default snapshot name does not contain the frame number" << defaultName);

    CHECK(video->copyFrameSnapshot(QStringLiteral("raw")), "cannot copy the raw frame");
    const QImage rawClipboard = QGuiApplication::clipboard()->image();
    CHECK(!rawClipboard.isNull(), "the raw frame was not placed on the clipboard");
    CHECK(redPixels(rawClipboard) == 0, "the raw clipboard image contains subtitles");
    CHECK(video->copyFrameSnapshot(QStringLiteral("composite")),
          "cannot copy the composite frame");
    const QImage compositeClipboard = QGuiApplication::clipboard()->image();
    CHECK(!compositeClipboard.isNull(), "the composite frame was not placed on the clipboard");
    CHECK(redPixels(compositeClipboard) > 100,
          "the composite clipboard image has no subtitles");

    // ---- Video pan and coordinate mapping --------------------------------
    const QRectF beforePan = viewport->contentRect();
    const QPoint localCenter(int(viewport->width() / 2), int(viewport->height() / 2));
    const QPointF sceneCenter = viewport->mapToScene(QPointF(localCenter));
    QTest::mousePress(window, Qt::MiddleButton, Qt::NoModifier, sceneCenter.toPoint());
    QTest::mouseMove(window, (sceneCenter + QPointF(40, 20)).toPoint(), 30);
    QTest::mouseRelease(window, Qt::MiddleButton, Qt::NoModifier,
                        (sceneCenter + QPointF(40, 20)).toPoint());
    settle(60);
    CHECK(std::abs(video->panX() - 40.0) < 1.5 && std::abs(video->panY() - 20.0) < 1.5,
          "middle drag did not pan the video" << video->panX() << video->panY());
    const QRectF afterPan = viewport->contentRect();
    CHECK(std::abs((afterPan.left() - beforePan.left()) - video->panX()) < 0.5
              && std::abs((afterPan.top() - beforePan.top()) - video->panY()) < 0.5,
          "contentRect did not follow the pan offset");

    const QPointF mappedCenter = viewport->pointToScript(afterPan.center().x(),
                                                          afterPan.center().y(), 640, 360);
    CHECK(std::abs(mappedCenter.x() - 320.0) < 1.0 && std::abs(mappedCenter.y() - 180.0) < 1.0,
          "the panned contentRect no longer maps the image centre to 320,180"
              << mappedCenter);

    // Hover at the centre of the panned image, then use the real command. The
    // synthetic hover keeps the fractional position (QTest::mouseMove rounds to
    // whole window pixels, which would report 179.32 instead of 180).
    {
        const QPointF local = afterPan.center();
        QHoverEvent hover(QEvent::HoverMove, local, viewport->mapToScene(local), QPointF());
        QCoreApplication::sendEvent(viewport, &hover);
    }
    settle();
    CHECK(viewport->hasHoverPosition(), "the synthetic hover was not delivered");
    CHECK(hotkeys->dispatch(QStringLiteral("video/copy_coordinates")),
          "video/copy_coordinates is not registered");
    settle();
    const QString coordinateText = QGuiApplication::clipboard()->text();
    CHECK(coordinateText == QStringLiteral("320,180"),
          "unexpected clipboard coordinates" << coordinateText);

    CHECK(hotkeys->dispatch(QStringLiteral("video/pan_reset")), "video/pan_reset missing");
    settle();
    CHECK(video->panX() == 0.0 && video->panY() == 0.0, "pan reset did not clear the offset");
    CHECK(viewport->contentRect() == beforePan, "pan reset did not restore contentRect");

    // An actual right click must open the video context menu (not only the
    // programmatic helper used by the screenshot path).
    QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier,
                      viewport->mapToScene(QPointF(60, 60)).toPoint());
    CHECK(QTest::qWaitFor([&] { return videoMenu->property("visible").toBool(); }, 2000),
          "right click did not open the video menu");
    invokeVoidQObject(videoMenu, "close");
    CHECK(QTest::qWaitFor([&] { return !videoMenu->property("visible").toBool(); }, 2000),
          "video menu did not close");
    settle(40);

    // ---- Grid context menu actions --------------------------------------
    grid->selectSingle(1);
    settle();
    auto *gridList = visualItem(window->contentItem(), QStringLiteral("subtitleGridList"));
    CHECK(gridList, "the subtitle grid list is missing");
    QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier,
                      gridList->mapToScene(QPointF(90, 40)).toPoint());
    CHECK(QTest::qWaitFor([&] { return gridMenu->property("visible").toBool(); }, 2000),
          "right click did not open the grid menu"
              << "gridList:" << gridList->size() << "scenePt:" << gridList->mapToScene(QPointF(90, 40)));
    invokeVoidQObject(gridMenu, "close");
    CHECK(QTest::qWaitFor([&] { return !gridMenu->property("visible").toBool(); }, 2000),
          "grid menu did not close");
    settle(40);

    const QString line1 = lineText(grid, 1);
    const QString line2 = lineText(grid, 2);
    const QString line3 = lineText(grid, 3);

    grid->selectSingle(1);
    grid->toggleSelect(2);
    settle();
    CHECK(triggerContext(gridMenu, QStringLiteral("edit/line/join/concatenate")),
          "the grid menu has no concatenate item");
    settle();
    CHECK(grid->lineCount() == 4, "concatenate did not remove a line" << grid->lineCount());
    CHECK(lineText(grid, 1).contains(QStringLiteral("\\N")),
          "concatenate did not insert a line break" << lineText(grid, 1));
    undo->undo();
    settle();
    CHECK(grid->lineCount() == 5 && lineText(grid, 1) == line1 && lineText(grid, 2) == line2,
          "one undo did not restore the concatenate");

    grid->selectSingle(1);
    grid->toggleSelect(2);
    settle();
    CHECK(triggerContext(gridMenu, QStringLiteral("grid/swap")), "the grid menu has no swap item");
    settle();
    CHECK(lineText(grid, 1) == line2 && lineText(grid, 2) == line1,
          "swap did not exchange the selected lines");
    undo->undo();
    settle();
    CHECK(lineText(grid, 1) == line1 && lineText(grid, 2) == line2, "one undo did not restore swap");

    grid->selectSingle(1);
    grid->toggleSelect(2);
    settle();
    CHECK(triggerContext(gridMenu, QStringLiteral("grid/fold/create")),
          "the grid menu has no create-fold item");
    settle();
    CHECK(grid->hasFolds(), "create fold did not add a fold");
    undo->undo();
    settle();
    CHECK(!grid->hasFolds(), "one undo did not remove the fold");

    grid->selectSingle(1);
    video->seekFrame(video->frameAtTimeMs(2000, false));
    settle();
    CHECK(triggerContext(gridMenu, QStringLiteral("edit/line/split/before")),
          "the grid menu has no split item");
    settle();
    CHECK(grid->lineCount() == 6, "split did not add a line" << grid->lineCount());
    undo->undo();
    settle();
    CHECK(grid->lineCount() == 5, "one undo did not restore the split");

    grid->selectSingle(1);
    settle();
    CHECK(triggerContext(gridMenu, QStringLiteral("edit/line/paste/over")),
          "the grid menu has no paste-over item");
    settle(80);
    auto *pasteOver = namedObject(window, QStringLiteral("pasteOverDialog"));
    CHECK(pasteOver, "paste over did not open its dialog");
    CHECK(pasteOver->property("visible").toBool(), "the paste-over dialog is not visible");
    invokeVoidQObject(pasteOver, "close");
    settle();

    grid->selectSingle(1);
    CHECK(triggerContext(gridMenu, QStringLiteral("edit/line/copy")), "grid copy item missing");
    grid->selectSingle(2);
    CHECK(triggerContext(gridMenu, QStringLiteral("edit/line/paste")), "grid paste item missing");
    settle();
    CHECK(grid->lineCount() == 6, "paste did not insert a line");
    undo->undo();
    settle();
    CHECK(grid->lineCount() == 5, "one undo did not restore paste");

    // ---- Keyframe / boundary / zoom hotkeys ------------------------------
    const QString keyframesPath = QDir(temp.path()).filePath(QStringLiteral("kf.txt"));
    CHECK(writeAll(keyframesPath, keyframeFile({0, 24, 48, 72, 96, 120})),
          "cannot write the keyframe fixture");
    CHECK(video->loadKeyframesFile(keyframesPath), "cannot load the keyframes");
    video->seekFrame(0);
    settle();
    CHECK(hotkeys->dispatch(QStringLiteral("video/frame/next/keyframe")),
          "video/frame/next/keyframe missing");
    settle();
    CHECK(video->currentFrame() == 24, "next keyframe did not land on 24"
                                           << video->currentFrame());
    hotkeys->dispatch(QStringLiteral("video/frame/next/keyframe"));
    settle();
    CHECK(video->currentFrame() == 48, "the second next keyframe did not land on 48"
                                           << video->currentFrame());
    hotkeys->dispatch(QStringLiteral("video/frame/prev/keyframe"));
    settle();
    CHECK(video->currentFrame() == 24, "previous keyframe did not land on 24"
                                           << video->currentFrame());

    grid->selectSingle(1);
    video->seekFrame(0);
    settle();
    const int startBoundary = video->frameAtTimeMs(int(grid->dialogueAt(1)->Start), false);
    const int endBoundary = video->frameAtTimeMs(int(grid->dialogueAt(1)->End), true);
    CHECK(hotkeys->dispatch(QStringLiteral("video/frame/next/boundary")),
          "video/frame/next/boundary missing");
    settle();
    CHECK(video->currentFrame() == startBoundary,
          "next boundary did not land on the line start" << video->currentFrame()
              << startBoundary);
    hotkeys->dispatch(QStringLiteral("video/frame/next/boundary"));
    settle();
    CHECK(video->currentFrame() == endBoundary,
          "next boundary did not land on the line end" << video->currentFrame() << endBoundary);
    hotkeys->dispatch(QStringLiteral("video/frame/prev/boundary"));
    settle();
    CHECK(video->currentFrame() == startBoundary,
          "previous boundary did not return to the line start" << video->currentFrame());

    video->setZoomPercent(100);
    settle();
    CHECK(hotkeys->dispatch(QStringLiteral("video/zoom/in")), "video/zoom/in missing");
    settle();
    CHECK(video->zoomPercent() > 100, "zoom in did not increase the zoom"
                                          << video->zoomPercent());
    CHECK(hotkeys->dispatch(QStringLiteral("video/zoom/out")), "video/zoom/out missing");
    settle();
    CHECK(video->zoomPercent() == 100, "zoom out did not return to 100%"
                                           << video->zoomPercent());

    // ---- Audio numpad audition and timing nudges -------------------------
    CHECK(audio->openDummyAudio(), "cannot open the dummy audio");
    settle();
    CHECK(audio->hasAudio() && audio->durationMs() == 10000, "dummy audio not open");
    CHECK(preferences->setOption(QStringLiteral("Audio/Medusa Timing Hotkeys"), true),
          "cannot enable the Always hotkey context");
    settle(80);

    CHECK(focusItem(window, gridList), "the subtitle grid did not take focus");
    settle();

    grid->selectSingle(1);
    settle();
    QTest::keyClick(window, Qt::Key_1, Qt::KeypadModifier);
    settle(30);
    CHECK(audio->isPlaying() && audio->playbackStartMs() == 500 && audio->playbackEndMs() == 1000,
          "KP_1 did not audition 500 ms before the selection"
              << audio->playbackStartMs() << audio->playbackEndMs());
    audio->stop();

    QTest::keyClick(window, Qt::Key_3, Qt::KeypadModifier);
    settle(30);
    CHECK(audio->playbackStartMs() == 3000 && audio->playbackEndMs() == 3500,
          "KP_3 did not audition 500 ms after the selection"
              << audio->playbackStartMs() << audio->playbackEndMs());
    audio->stop();

    CHECK(hotkeys->dispatch(QStringLiteral("audio/play/selection/begin")),
          "audio/play/selection/begin missing");
    settle(30);
    CHECK(audio->playbackStartMs() == 1000 && audio->playbackEndMs() == 1500,
          "begin audition range is wrong" << audio->playbackStartMs()
              << audio->playbackEndMs());
    audio->stop();

    CHECK(hotkeys->dispatch(QStringLiteral("audio/play/selection/end")),
          "audio/play/selection/end missing");
    settle(30);
    CHECK(audio->playbackStartMs() == 2500 && audio->playbackEndMs() == 3000,
          "end audition range is wrong" << audio->playbackStartMs()
              << audio->playbackEndMs());
    audio->stop();

    CHECK(hotkeys->dispatch(QStringLiteral("audio/play/to_end")),
          "audio/play/to_end missing");
    settle(30);
    CHECK(audio->playbackStartMs() == 1000 && audio->playbackEndMs() == 10000,
          "play-to-end range is wrong" << audio->playbackStartMs()
              << audio->playbackEndMs());
    audio->stop();

    // The /shift variants live in the Audio context, exactly like the original
    // default_hotkey.json, so drive them from the audio waveform's focus.
    auto *waveform = visualItem(window->contentItem(), QStringLiteral("audioWaveform"));
    CHECK(waveform, "the audio waveform is missing");

    grid->selectSingle(1);
    settle();
    const int originalStart = int(grid->dialogueAt(1)->Start);
    const int originalEnd = int(grid->dialogueAt(1)->End);
    QTest::keyClick(window, Qt::Key_4, Qt::KeypadModifier);
    settle();
    CHECK(int(grid->dialogueAt(1)->Start) == originalStart - 10,
          "KP_4 did not decrease the start time" << int(grid->dialogueAt(1)->Start));
    undo->undo();
    settle();
    CHECK(int(grid->dialogueAt(1)->Start) == originalStart, "one undo did not restore the start");
    QTest::keyClick(window, Qt::Key_6, Qt::KeypadModifier);
    settle();
    CHECK(int(grid->dialogueAt(1)->Start) == originalStart + 10,
          "KP_6 did not increase the start time");
    undo->undo();
    settle();
    QTest::keyClick(window, Qt::Key_7, Qt::KeypadModifier);
    settle();
    CHECK(int(grid->dialogueAt(1)->End) == originalEnd - 10,
          "KP_7 did not decrease the end time" << int(grid->dialogueAt(1)->End));
    undo->undo();
    settle();
    QTest::keyClick(window, Qt::Key_9, Qt::KeypadModifier);
    settle();
    CHECK(int(grid->dialogueAt(1)->End) == originalEnd + 10,
          "KP_9 did not increase the end time");
    undo->undo();
    settle();
    CHECK(focusItem(window, waveform), "the audio waveform did not take focus");
    settle();
    QTest::keyClick(window, Qt::Key_Minus, Qt::ShiftModifier | Qt::KeypadModifier);
    settle();
    CHECK(int(grid->dialogueAt(1)->End) == originalEnd - 10,
          "Shift+KP_Subtract did not decrease the end time");
    undo->undo();
    settle();
    QTest::keyClick(window, Qt::Key_Plus, Qt::ShiftModifier | Qt::KeypadModifier);
    settle();
    CHECK(int(grid->dialogueAt(1)->End) == originalEnd + 10,
          "Shift+KP_Add did not increase the end time");
    undo->undo();
    settle();

    grid->selectSingle(1);
    const int defaultDuration = preferences->option(QStringLiteral("Timing/Default Duration")).toInt();
    CHECK(hotkeys->dispatch(QStringLiteral("audio/commit/default")),
          "audio/commit/default missing");
    settle();
    CHECK(grid->activeRow() == 2, "commit/default did not move to the next line"
                                       << grid->activeRow());
    CHECK(int(grid->dialogueAt(2)->Start) == originalEnd
              && int(grid->dialogueAt(2)->End) == originalEnd + defaultDuration,
          "commit/default did not reset the next line timing");
    undo->undo();
    settle();

    // ---- Edit-box colour tags (Alt+1..4) ---------------------------------
    grid->selectSingle(1);
    settle();
    auto *textArea = qobject_cast<QQuickItem *>(namedObject(window, QStringLiteral("editBoxTextArea")));
    CHECK(textArea, "the edit box body is missing");
    CHECK(focusItem(window, textArea), "the edit box body did not take focus");
    settle();
    const QString bodyOriginal = lineText(grid, 1);
    const std::array<std::pair<const char *, QString>, 4> colorTags{{
        {"edit/color/primary", QStringLiteral("\\1c")},
        {"edit/color/secondary", QStringLiteral("\\2c")},
        {"edit/color/outline", QStringLiteral("\\3c")},
        {"edit/color/shadow", QStringLiteral("\\4c")},
    }};
    for (const auto &[command, tag] : colorTags) {
        textArea->setProperty("cursorPosition", 0);
        editBox->setEditorCursorPosition(0);
        settle();
        CHECK(hotkeys->dispatch(QString::fromLatin1(command)),
              QStringLiteral("missing command ") + QString::fromLatin1(command));
        settle();
        CHECK(lineText(grid, 1).contains(tag),
              "the colour tag was not inserted" << tag << lineText(grid, 1));
        CHECK(undo->canUndo(), "the colour tag did not create an undo step");
        undo->undo();
        settle();
        CHECK(lineText(grid, 1) == bodyOriginal, "one undo did not restore the text");
    }

    // Alt+1 must work through the real "Subtitle Edit Box" hotkey context.
    textArea->setProperty("cursorPosition", 0);
    editBox->setEditorCursorPosition(0);
    CHECK(focusItem(window, textArea), "the edit box body did not regain focus");
    settle();
    QTest::keyClick(window, Qt::Key_1, Qt::AltModifier);
    settle();
    CHECK(lineText(grid, 1).contains(QStringLiteral("\\1c")),
          "Alt+1 did not insert the primary colour tag" << lineText(grid, 1));
    undo->undo();
    settle();
    CHECK(lineText(grid, 1) == bodyOriginal, "one undo did not restore the Alt+1 tag");

    // ---- Screenshots ------------------------------------------------------
    const auto shots = qEnvironmentVariable("AEGISUB_STAGE20_SCREENSHOTS");
    if (!shots.isEmpty()) {
        CHECK(QDir().mkpath(shots), "cannot create the screenshot directory");
        for (bool dark : {true, false}) {
            theme->setDarkMode(dark);
            settle(120);
            const QString suffix = dark ? QStringLiteral("-dark.png") : QStringLiteral("-light.png");

            invoke2(gridRoot, "openContextMenu", 24, 24);
            settle(150);
            saveScreenshot(window, shots, QStringLiteral("stage20-grid") + suffix);
            grabMenu(gridMenu, shots, QStringLiteral("stage20-grid-menu") + suffix);
            invokeVoidQObject(gridMenu, "close");
            settle(80);

            invoke0(videoRoot, "openContextMenu");
            settle(150);
            saveScreenshot(window, shots, QStringLiteral("stage20-video") + suffix);
            grabMenu(videoMenu, shots, QStringLiteral("stage20-video-menu") + suffix);
            invokeVoidQObject(videoMenu, "close");
            settle(80);
        }
        theme->setDarkMode(true);
    }

    qInfo() << "Stage 20 integration test passed";
    return 0;
}
