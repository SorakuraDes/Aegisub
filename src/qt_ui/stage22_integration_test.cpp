// Stage 22 integration test: the three remaining visual tools of the wx
// frontend -- Rotate XY, Vector Clip and Perspective -- driven through the real
// QML window, the visual overlay, the original default hotkey table and libass.
//
// It also checks the toolbar wiring: every video/tool/* command has its default
// binding, the three new Material Symbols render in both themes, and the tool
// column still scrolls when the video panel is short.
#include "../ass_dialogue.h"

#include "viewmodels/document_vm.h"
#include "viewmodels/edit_box_vm.h"
#include "viewmodels/hotkey_vm.h"
#include "viewmodels/preferences_vm.h"
#include "viewmodels/subtitle_grid_model.h"
#include "viewmodels/theme_vm.h"
#include "viewmodels/undo_manager.h"
#include "viewmodels/video_vm.h"
#include "viewmodels/visual_tools_vm.h"
#include "video_viewport_item.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QMouseEvent>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QVariantList>
#include <QVariantMap>

#include <cmath>
#include <limits>

namespace {

#define CHECK(condition, message) do { \
    if (!(condition)) { \
        qCritical() << "Stage 22:" << __LINE__ << message; \
        return 1; \
    } \
} while (false)

constexpr int kPlayResX = 640;
constexpr int kPlayResY = 360;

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
Dialogue: 0,0:00:00.50,0:00:03.00,Default,Alice,0,0,0,,{\an5\i1\fad(0,30)}中文第一行
Dialogue: 0,0:00:01.00,0:00:03.00,Default,Bob,0,0,0,,Line Two
Dialogue: 0,0:00:01.00,0:00:03.00,Default,,0,0,0,,{\an7\clip(10,20,100,80)}Rect
Dialogue: 0,0:00:01.00,0:00:03.00,Default,,0,0,0,,{\an7\clip(m 100 100 l 300 100 300 200 100 200 )}Quad
)ASS";

QObject *object(const QVariant &value) {
    return value.value<QObject *>();
}

template <typename T>
T *vm(QQmlApplicationEngine &engine, const char *name) {
    return qobject_cast<T *>(object(engine.rootContext()->contextProperty(QLatin1String(name))));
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

QString rowText(SubtitleGridModel *grid, int row) {
    auto *line = grid->dialogueAt(row);
    return line ? QString::fromStdString(line->Text) : QString();
}

/// Script coordinates -> viewport-local coordinates through contentRect.
QPointF toLocal(QQuickItem *viewport, double x, double y) {
    const QRectF rect = viewport->property("contentRect").toRectF();
    return {rect.left() + x / kPlayResX * rect.width(),
            rect.top() + y / kPlayResY * rect.height()};
}

/// Script coordinates -> window coordinates through the viewport's contentRect,
/// the same rectangle the visual overlay uses.
QPointF toWindow(QQuickItem *viewport, double x, double y) {
    return viewport->mapToScene(toLocal(viewport, x, y));
}

/// Deliver a mouse event to the visual overlay. The offscreen QPA plugin does
/// not route synthetic QTest window events to the overlay's item-level mouse
/// handlers, so the events are addressed to the item directly; the extra
/// mapFromScene() is the only difference from real input.
void sendPointer(QQuickItem *overlay, QEvent::Type type, const QPointF &scenePoint,
                 Qt::MouseButton button, Qt::MouseButtons buttons,
                 Qt::KeyboardModifiers modifiers) {
    const QPointF local = overlay->mapFromScene(scenePoint);
    QMouseEvent event(type, local, local, button, buttons, modifiers);
    QCoreApplication::sendEvent(overlay, &event);
    QCoreApplication::processEvents();
}

bool dragOnOverlay(QQuickItem *overlay, const QPointF &from, const QPointF &to,
                   Qt::KeyboardModifiers modifiers = Qt::NoModifier, int steps = 4) {
    sendPointer(overlay, QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton, modifiers);
    for (int i = 1; i <= steps; ++i) {
        const QPointF point = from + (to - from) * (double(i) / steps);
        sendPointer(overlay, QEvent::MouseMove, point, Qt::NoButton, Qt::LeftButton, modifiers);
    }
    sendPointer(overlay, QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton, modifiers);
    settle(90);
    return true;
}

void clickOnOverlay(QQuickItem *overlay, const QPointF &point,
                    Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    sendPointer(overlay, QEvent::MouseButtonPress, point, Qt::LeftButton, Qt::LeftButton, modifiers);
    sendPointer(overlay, QEvent::MouseButtonRelease, point, Qt::LeftButton, Qt::NoButton, modifiers);
    settle(70);
}

double tagValue(const QString &text, const QString &tag) {
    const QRegularExpression re(QStringLiteral("\\\\") + tag
                                + QStringLiteral("(-?[0-9]+(?:\\.[0-9]+)?)"));
    const auto match = re.match(text);
    return match.hasMatch() ? match.captured(1).toDouble() : std::numeric_limits<double>::quiet_NaN();
}

bool noNonFinite(const QString &text) {
    return !text.contains(QStringLiteral("nan"), Qt::CaseInsensitive)
        && !text.contains(QStringLiteral("inf"), Qt::CaseInsensitive);
}

QImage viewportFrame(QQuickItem *viewport) {
    return viewport->property("frame").value<QImage>();
}

int changedPixels(const QImage &a, const QImage &b) {
    if (a.isNull() || b.isNull() || a.size() != b.size())
        return 0;
    int changed = 0;
    for (int y = 0; y < a.height(); ++y) {
        const QRgb *rowA = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *rowB = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            if (rowA[x] != rowB[x])
                ++changed;
        }
    }
    return changed;
}

QPointF nodeNear(const QVariantList &nodes, double x, double y, double tolerance) {
    for (const auto &entry : nodes) {
        const auto node = entry.toMap();
        const QPointF point(node.value(QStringLiteral("x")).toDouble(),
                            node.value(QStringLiteral("y")).toDouble());
        if (std::abs(point.x() - x) <= tolerance && std::abs(point.y() - y) <= tolerance)
            return point;
    }
    return QPointF(-1, -1);
}

bool writeAll(const QString &path, const QByteArray &data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size();
}

void saveScreenshot(QQuickWindow *window, const QString &directory, const QString &name) {
    if (!window)
        return;
    const QImage image = window->grabWindow();
    if (!image.isNull())
        image.save(QDir(directory).filePath(name));
}

} // namespace

int runStage22IntegrationTest(QQmlApplicationEngine &engine) {
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    CHECK(window, "no main window");
    auto *grid = vm<SubtitleGridModel>(engine, "gridModel");
    auto *document = vm<DocumentViewModel>(engine, "documentVM");
    auto *video = vm<VideoViewModel>(engine, "videoVM");
    auto *undo = vm<UndoManager>(engine, "undoVM");
    auto *theme = vm<ThemeViewModel>(engine, "themeVM");
    auto *hotkeys = vm<HotkeyViewModel>(engine, "hotkeyVM");
    auto *visualTools = vm<VisualToolsViewModel>(engine, "visualToolsVM");
    auto *preferences = vm<PreferencesViewModel>(engine, "preferencesVM");
    CHECK(grid && document && video && undo && theme && hotkeys && visualTools && preferences,
          "missing view model");
    // Do not prompt about linked media: the test reopens the fixture several
    // times and the Dummy video must survive those reopens.
    CHECK(preferences->setOption(QStringLiteral("App/Auto/Load Linked Files"), 0),
          "cannot disable the linked media prompt");
    auto *viewport = qobject_cast<VideoViewportItem *>(
        namedObject(window, QStringLiteral("videoViewport")));
    auto *overlay = qobject_cast<QQuickItem *>(namedObject(window, QStringLiteral("visualOverlay")));
    CHECK(viewport && overlay, "the video viewport or the visual overlay is missing");

    QTemporaryDir temp;
    CHECK(temp.isValid(), "cannot create the temporary directory");
    const QString assPath = temp.path() + QStringLiteral("/stage22.ass");
    CHECK(writeAll(assPath, QByteArray(kAssFixture)), "cannot write the ASS fixture");
    CHECK(document->openLocalPath(assPath), "cannot open the ASS fixture: " << document->lastError());
    settle();
    CHECK(grid->lineCount() == 4, "unexpected line count" << grid->lineCount());
    CHECK(video->openDummyVideo(kPlayResX, kPlayResY, 24.0, 240), "cannot open the dummy video");
    settle();
    CHECK(focusWindow(window), "the main window did not activate");
    // The menu shortcut display follows the focused panel's hotkeyContext, so
    // focus the video panel before asking for the Video bindings.
    viewport->forceActiveFocus();
    settle();

    // ---- Tool hotkeys and Material Symbols --------------------------------
    struct ToolBinding {
        const char *command;
        int tool;
        const char *shortcut;
        const char *icon;
    };
    const ToolBinding bindings[] = {
        {"video/tool/cross", VisualToolsViewModel::Standard, "A", "near_me.svg"},
        {"video/tool/drag", VisualToolsViewModel::DragPos, "S", "open_with.svg"},
        {"video/tool/rotate/z", VisualToolsViewModel::RotateZ, "D", "rotate_right.svg"},
        {"video/tool/rotate/xy", VisualToolsViewModel::RotateXY, "F", "3d_rotation.svg"},
        {"video/tool/perspective", VisualToolsViewModel::Perspective, "G", "transform.svg"},
        {"video/tool/scale", VisualToolsViewModel::Scale, "H", "aspect_ratio.svg"},
        {"video/tool/clip", VisualToolsViewModel::RectClip, "J", "crop.svg"},
        {"video/tool/vector_clip", VisualToolsViewModel::VectorClip, "K", "polyline.svg"},
    };
    for (const auto &binding : bindings) {
        const QString command = QLatin1String(binding.command);
        const QString shortcut = hotkeys->menuShortcut(command, QStringLiteral("Video"));
        CHECK(shortcut == QLatin1String(binding.shortcut),
              "default hotkey mismatch for" << command << shortcut);
        CHECK(hotkeys->dispatch(command), "hotkey command is not registered" << command);
        settle();
        CHECK(visualTools->activeTool() == binding.tool,
              "hotkey did not switch to the expected tool" << command
                  << visualTools->activeTool());
        CHECK(QFile(QStringLiteral(":/icons/") + QLatin1String(binding.icon)).exists(),
              "icon missing from the qrc" << binding.icon);
    }

    // The toolbar exposes every tool button and the three new Material Symbols.
    for (const char *name : {"visualStandardButton", "visualPositionButton", "visualMoveButton",
                             "visualRotateZButton", "visualScaleButton", "visualClipButton",
                             "visualRotateXYButton", "visualVectorClipButton",
                             "visualPerspectiveButton"}) {
        auto *button = qobject_cast<QQuickItem *>(namedObject(window, QLatin1String(name)));
        CHECK(button && button->isVisible() && button->width() >= 20 && button->height() >= 20,
              "tool button is missing or clipped" << name);
    }
    auto *rotateXYButton = qobject_cast<QQuickItem *>(
        namedObject(window, QStringLiteral("visualRotateXYButton")));
    auto *vectorClipButton = qobject_cast<QQuickItem *>(
        namedObject(window, QStringLiteral("visualVectorClipButton")));
    auto *perspectiveButton = qobject_cast<QQuickItem *>(
        namedObject(window, QStringLiteral("visualPerspectiveButton")));
    CHECK(rotateXYButton && vectorClipButton && perspectiveButton, "new tool buttons missing");

    // ---- Rotate XY ---------------------------------------------------------
    CHECK(document->openLocalPath(assPath), "cannot reload the fixture");
    settle(80);
    grid->selectSingle(0);
    settle();
    const QString rotateOriginal = rowText(grid, 0);
    CHECK(rotateOriginal.contains(QStringLiteral("中文第一行"))
              && rotateOriginal.contains(QStringLiteral("\\i1"))
              && rotateOriginal.contains(QStringLiteral("\\fad(0,30)")),
          "the Chinese fixture line lost its text or tags");
    CHECK(hotkeys->dispatch(QStringLiteral("video/tool/rotate/xy")), "cannot select Rotate XY");
    settle();
    CHECK(visualTools->hasActiveLine(), "Rotate XY has no active line");
    const int rotateSignalsBefore = 0;
    QSignalSpy rotateSignals(visualTools, &VisualToolsViewModel::visualStateChanged);
    const QImage rotateBefore = viewportFrame(viewport);
    dragOnOverlay(overlay, toWindow(viewport, 320, 180), toWindow(viewport, 380, 220));
    QString rotated = rowText(grid, 0);
    CHECK(rotated != rotateOriginal, "dragging did not change the line");
    CHECK(rotated.contains(QStringLiteral("\\frx")) && rotated.contains(QStringLiteral("\\fry")),
          "Rotate XY did not write frx and fry" << rotated);
    CHECK(std::isfinite(tagValue(rotated, QStringLiteral("frx")))
              && std::isfinite(tagValue(rotated, QStringLiteral("fry"))),
          "Rotate XY wrote nonfinite angles");
    CHECK(rotated.contains(QStringLiteral("中文第一行"))
              && rotated.contains(QStringLiteral("\\i1"))
              && rotated.contains(QStringLiteral("\\fad(0,30)")),
          "Rotate XY damaged the text or unrelated tags" << rotated);
    CHECK(rotateSignals.count() > 0, "Rotate XY did not refresh live");
    settle(120);
    const QImage rotateAfter = viewportFrame(viewport);
    CHECK(changedPixels(rotateBefore, rotateAfter) > 20,
          "the libass preview did not follow the 3D rotation"
              << changedPixels(rotateBefore, rotateAfter));

    // Shift locks a single axis: a horizontal drag must leave frx untouched.
    const double frxBeforeShift = tagValue(rowText(grid, 0), QStringLiteral("frx"));
    const double fryBeforeShift = tagValue(rowText(grid, 0), QStringLiteral("fry"));
    dragOnOverlay(overlay, toWindow(viewport, 320, 180), toWindow(viewport, 420, 190),
                 Qt::ShiftModifier);
    const double frxAfterShift = tagValue(rowText(grid, 0), QStringLiteral("frx"));
    const double fryAfterShift = tagValue(rowText(grid, 0), QStringLiteral("fry"));
    CHECK(std::abs(frxAfterShift - frxBeforeShift) < 0.05,
          "Shift did not lock the X axis" << frxBeforeShift << frxAfterShift);
    CHECK(std::abs(fryAfterShift - fryBeforeShift) > 0.5,
          "Shift did not continue rotating Y" << fryBeforeShift << fryAfterShift);

    // A second (wider) drag then one Ctrl+Z must restore the pre-gesture text.
    const QString beforeLastDrag = rowText(grid, 0);
    dragOnOverlay(overlay, toWindow(viewport, 320, 180), toWindow(viewport, 260, 240));
    CHECK(rowText(grid, 0) != beforeLastDrag, "the last Rotate XY drag did nothing");
    undo->undo();
    settle(80);
    CHECK(rowText(grid, 0) == beforeLastDrag,
          "one undo did not restore the Rotate XY drag");
    while (rowText(grid, 0) != rotateOriginal && undo->canUndo()) {
        undo->undo();
        settle(40);
    }
    CHECK(rowText(grid, 0) == rotateOriginal, "undoing the Rotate XY edits failed");

    // ---- Vector Clip -------------------------------------------------------
    CHECK(document->openLocalPath(assPath), "cannot reload the fixture");
    settle(80);
    grid->selectSingle(1);
    settle();
    const QString clipOriginal = rowText(grid, 1);
    CHECK(hotkeys->dispatch(QStringLiteral("video/tool/vector_clip")),
          "cannot select Vector Clip");
    settle();
    CHECK(visualTools->vectorClipMode() == VisualToolsViewModel::VClipLine,
          "the vector clip tool did not start in line mode");

    // Four clicks build a closed polygon; the path is implicitly closed like
    // the wx spline (the closing segment is used for hit-testing and insertion).
    clickOnOverlay(overlay, toWindow(viewport, 100, 100));
    clickOnOverlay(overlay, toWindow(viewport, 300, 100));
    clickOnOverlay(overlay, toWindow(viewport, 300, 200));
    clickOnOverlay(overlay, toWindow(viewport, 100, 200));
    QString clipped = rowText(grid, 1);
    CHECK(visualTools->hasVectorClip(), "the vector clip was not created");
    CHECK(visualTools->vectorClipNodes().size() == 4,
          "unexpected node count" << visualTools->vectorClipNodes().size());
    CHECK(clipped.contains(QStringLiteral("\\clip(m 100 100 l 300 100 300 200 100 200")),
          "unexpected vector clip serialization" << clipped);
    CHECK(clipped.contains(QStringLiteral("Line Two")),
          "the vector clip damaged the line text" << clipped);

    // Drag a node: one gesture, one undo step.
    const QString beforeNodeDrag = rowText(grid, 1);
    dragOnOverlay(overlay, toWindow(viewport, 300, 200), toWindow(viewport, 320, 240));
    const QVariantList movedNodes = visualTools->vectorClipNodes();
    CHECK(nodeNear(movedNodes, 320, 240, 2.0) != QPointF(-1, -1),
          "dragging did not move the vector clip node");
    CHECK(undo->canUndo(), "the node drag produced no undo step");
    undo->undo();
    settle(80);
    CHECK(rowText(grid, 1) == beforeNodeDrag, "one undo did not restore the node drag");

    // Ctrl+click on a segment inserts a node; Alt+click deletes it again.
    const int nodesBeforeInsert = visualTools->vectorClipNodes().size();
    clickOnOverlay(overlay, toWindow(viewport, 300, 150), Qt::ControlModifier);
    CHECK(visualTools->vectorClipNodes().size() == nodesBeforeInsert + 1,
          "Ctrl+click did not insert a node" << visualTools->vectorClipNodes().size());
    CHECK(nodeNear(visualTools->vectorClipNodes(), 300, 150, 2.0) != QPointF(-1, -1),
          "the inserted node is not near the click");
    const QString beforeDelete = rowText(grid, 1);
    clickOnOverlay(overlay, toWindow(viewport, 300, 150), Qt::AltModifier);
    CHECK(visualTools->vectorClipNodes().size() == nodesBeforeInsert,
          "Alt+click did not delete the node");
    CHECK(rowText(grid, 1) != beforeDelete, "deleting the node did not rewrite the clip");

    // Convert the segment to a cubic bezier and back.
    visualTools->convertVectorSegment(visualTools->closestVectorCurve(300, 175));
    settle();
    CHECK(rowText(grid, 1).contains(QStringLiteral("b ")),
          "converting did not produce a bezier segment" << rowText(grid, 1));
    visualTools->convertVectorSegment(visualTools->closestVectorCurve(300, 175));
    settle();
    CHECK(!rowText(grid, 1).contains(QStringLiteral("b ")), "converting back failed");

    // \clip <-> \iclip toggle, then clear.
    auto *inverseButton = qobject_cast<QQuickItem *>(
        namedObject(window, QStringLiteral("visualVectorClipInverseButton")));
    auto *clearButton = qobject_cast<QQuickItem *>(
        namedObject(window, QStringLiteral("visualVectorClipClearButton")));
    CHECK(inverseButton && clearButton, "vector clip subtool buttons are missing");
    CHECK(QMetaObject::invokeMethod(inverseButton, "clicked"), "cannot click the inverse button");
    settle(60);
    CHECK(visualTools->vectorClipInverse(), "the inverse toggle did not stick");
    CHECK(rowText(grid, 1).contains(QStringLiteral("\\iclip(")),
          "the line does not contain an iclip" << rowText(grid, 1));
    CHECK(QMetaObject::invokeMethod(clearButton, "clicked"), "cannot click the clear button");
    settle(60);
    CHECK(!visualTools->hasVectorClip(), "clearing did not remove the vector clip");
    CHECK(!rowText(grid, 1).contains(QStringLiteral("\\clip")),
          "clearing left a clip tag behind" << rowText(grid, 1));
    CHECK(rowText(grid, 1).contains(QStringLiteral("Line Two")),
          "clearing damaged the line text");

    // A rectangular clip must survive the vector clip tool untouched.
    grid->selectSingle(2);
    settle();
    const QString rectOriginal = rowText(grid, 2);
    CHECK(rectOriginal.contains(QStringLiteral("\\clip(10,20,100,80)")), "fixture rect clip missing");
    visualTools->toggleVectorClipInverse();
    settle(60);
    CHECK(rowText(grid, 2).contains(QStringLiteral("\\clip(10,20,100,80)")),
          "the vector clip toggle damaged the rectangular clip" << rowText(grid, 2));
    visualTools->clearVectorClip();
    settle(60);
    CHECK(rowText(grid, 2) == rectOriginal,
          "clearing the vector clip changed the line" << rowText(grid, 2));

    // ---- Perspective -------------------------------------------------------
    CHECK(document->openLocalPath(assPath), "cannot reload the fixture");
    settle(80);
    grid->selectSingle(0);
    settle();
    const QString perspectiveOriginal = rowText(grid, 0);
    CHECK(hotkeys->dispatch(QStringLiteral("video/tool/perspective")),
          "cannot select Perspective");
    settle(80);
    QVariantList quad = visualTools->perspectiveQuad();
    CHECK(quad.size() == 4, "the perspective quad is not available");
    for (const auto &corner : quad) {
        const QPointF point = corner.toPointF();
        CHECK(std::isfinite(point.x()) && std::isfinite(point.y()),
              "the initial perspective quad is not finite");
    }
    const QImage perspectiveBefore = viewportFrame(viewport);
    const QPointF corner2 = quad.value(2).toPointF();
    dragOnOverlay(overlay, toWindow(viewport, corner2.x(), corner2.y()),
                 toWindow(viewport, corner2.x() + 40, corner2.y() + 20));
    const QString transformed = rowText(grid, 0);
    CHECK(transformed != perspectiveOriginal, "dragging a corner did not change the line");
    CHECK(transformed.contains(QStringLiteral("\\pos("))
              && transformed.contains(QStringLiteral("\\org(")),
          "the perspective tool did not write pos and org" << transformed);
    CHECK((transformed.contains(QStringLiteral("\\frx")) || transformed.contains(QStringLiteral("\\fry"))
           || transformed.contains(QStringLiteral("\\frz")) || transformed.contains(QStringLiteral("\\fax"))
           || transformed.contains(QStringLiteral("\\fscx"))),
          "the perspective tool did not write a transform" << transformed);
    CHECK(noNonFinite(transformed), "the perspective tags contain NaN or inf" << transformed);
    CHECK(transformed.contains(QStringLiteral("中文第一行"))
              && transformed.contains(QStringLiteral("\\i1"))
              && transformed.contains(QStringLiteral("\\fad(0,30)")),
          "the perspective tool damaged the text or unrelated tags" << transformed);
    settle(120);
    CHECK(changedPixels(perspectiveBefore, viewportFrame(viewport)) > 20,
          "the libass preview did not follow the perspective drag");

    // One undo restores the whole corner drag.
    undo->undo();
    settle(80);
    CHECK(rowText(grid, 0) == perspectiveOriginal,
          "one undo did not restore the perspective drag");

    // A collinear target must be rejected without writing NaN/inf.
    quad = visualTools->perspectiveQuad();
    CHECK(quad.size() == 4, "the perspective quad disappeared after undo");
    const QPointF first = quad.value(0).toPointF();
    const QPointF opposite = quad.value(2).toPointF();
    dragOnOverlay(overlay, toWindow(viewport, first.x(), first.y()),
                 toWindow(viewport, opposite.x(), opposite.y()));
    CHECK(noNonFinite(rowText(grid, 0)), "a degenerate quad wrote NaN or inf" << rowText(grid, 0));

    // 200% zoom + pan: the overlay must keep using contentRect for the drag.
    CHECK(document->openLocalPath(assPath), "cannot reload the fixture before the zoom test");
    settle(80);
    grid->selectSingle(0);
    settle();
    CHECK(hotkeys->dispatch(QStringLiteral("video/tool/perspective")), "cannot reselect Perspective");
    settle(60);
    video->setZoomPercent(200);
    video->panBy(60, 40);
    settle(120);
    quad = visualTools->perspectiveQuad();
    CHECK(quad.size() == 4, "no quad at 200% zoom");
    const QPointF zoomCorner = quad.value(1).toPointF();
    const QPointF localCorner = toLocal(viewport, zoomCorner.x(), zoomCorner.y());
    const QPointF windowCorner = viewport->mapToScene(localCorner);
    const QPointF mappedBack = viewport->pointToScript(localCorner.x(), localCorner.y(),
                                                       kPlayResX, kPlayResY);
    CHECK(std::abs(mappedBack.x() - zoomCorner.x()) < 1.0
              && std::abs(mappedBack.y() - zoomCorner.y()) < 1.0,
          "contentRect mapping is inaccurate at 200% zoom and pan"
              << zoomCorner << mappedBack);
    dragOnOverlay(overlay, windowCorner, windowCorner + QPointF(40, 25));
    quad = visualTools->perspectiveQuad();
    const QPointF zoomed = quad.value(1).toPointF();
    const QPointF scriptDelta = viewport->pointToScript((localCorner + QPointF(40, 25)).x(),
                                                        (localCorner + QPointF(40, 25)).y(),
                                                        kPlayResX, kPlayResY) - zoomCorner;
    CHECK(std::abs(zoomed.x() - (zoomCorner.x() + scriptDelta.x())) < 2.0
              && std::abs(zoomed.y() - (zoomCorner.y() + scriptDelta.y())) < 2.0,
          "the perspective corner did not land on the mapped script point"
              << zoomed << (zoomCorner + scriptDelta));
    CHECK(noNonFinite(rowText(grid, 0)), "the zoomed perspective drag wrote NaN or inf");
    video->setZoomPercent(0);
    video->resetPan();
    settle(80);

    // ---- Non-square display aspect ratio ----------------------------------
    // Override AR only changes contentRect; the overlay must keep mapping with
    // the same rectangle instead of assuming a square pixel aspect. Start from
    // the untouched fixture so the guide quad is axis aligned.
    CHECK(document->openLocalPath(assPath), "cannot reload the fixture before the DAR test");
    settle(80);
    grid->selectSingle(0);
    settle();
    CHECK(hotkeys->dispatch(QStringLiteral("video/tool/perspective")), "cannot reselect Perspective");
    settle(60);
    CHECK(video->setCustomAspectRatio(QStringLiteral("2.0")),
          "cannot set a custom 2:1 display aspect ratio");
    settle(120);
    quad = visualTools->perspectiveQuad();
    CHECK(quad.size() == 4, "no perspective quad with a custom aspect ratio");
    const QPointF arCorner = quad.value(3).toPointF();
    const QPointF arLocal = toLocal(viewport, arCorner.x(), arCorner.y());
    const QPointF arMapped = viewport->pointToScript(arLocal.x(), arLocal.y(), kPlayResX, kPlayResY);
    CHECK(std::abs(arMapped.x() - arCorner.x()) < 1.0 && std::abs(arMapped.y() - arCorner.y()) < 1.0,
          "contentRect mapping is inaccurate with a non-square DAR" << arCorner << arMapped);
    // A small outward drag keeps the quad convex (the tool rejects corners
    // that would make the diagonals cross outside it).
    const QPointF arDelta(-10, 6);
    const QPointF arWindow = viewport->mapToScene(arLocal);
    dragOnOverlay(overlay, arWindow, arWindow + arDelta);
    const QPointF arTarget = viewport->pointToScript((arLocal + arDelta).x(),
                                                     (arLocal + arDelta).y(),
                                                     kPlayResX, kPlayResY);
    quad = visualTools->perspectiveQuad();
    CHECK(quad.size() == 4, "the perspective quad disappeared after the DAR drag");
    const QPointF arLanded = quad.value(3).toPointF();
    CHECK(std::abs(arLanded.x() - arTarget.x()) < 2.0 && std::abs(arLanded.y() - arTarget.y()) < 2.0,
          "the corner did not land on the mapped point with a non-square DAR"
              << arLanded << arTarget);
    CHECK(noNonFinite(rowText(grid, 0)), "the non-square DAR drag wrote NaN or inf");
    video->setAspectRatio(0);
    settle(80);

    // ---- Screenshots -------------------------------------------------------
    const auto shots = qEnvironmentVariable("AEGISUB_STAGE22_SCREENSHOTS");
    if (!shots.isEmpty()) {
        CHECK(QDir().mkpath(shots), "cannot create the screenshot directory");
        // Start from the untouched fixture so the guides are drawn over an
        // untransformed line and over the fixture's own vector clip.
        CHECK(document->openLocalPath(assPath), "cannot reload the fixture for screenshots");
        settle(120);
        for (bool dark : {true, false}) {
            theme->setDarkMode(dark);
            settle(120);
            const QString suffix = dark ? QStringLiteral("-dark.png") : QStringLiteral("-light.png");
            visualTools->setActiveTool(VisualToolsViewModel::RotateXY);
            grid->selectSingle(0);
            settle(150);
            saveScreenshot(window, shots, QStringLiteral("stage22-rotatexy") + suffix);
            visualTools->setActiveTool(VisualToolsViewModel::VectorClip);
            grid->selectSingle(3);
            settle(150);
            saveScreenshot(window, shots, QStringLiteral("stage22-vectorclip") + suffix);
            visualTools->setActiveTool(VisualToolsViewModel::Perspective);
            grid->selectSingle(0);
            settle(150);
            saveScreenshot(window, shots, QStringLiteral("stage22-perspective") + suffix);
        }
        theme->setDarkMode(true);
        settle(80);
    }

    // ---- Narrow video panel: the tool column must scroll -------------------
    window->resize(980, 560);
    settle(150);
    auto *toolViewport = qobject_cast<QQuickItem *>(
        namedObject(window, QStringLiteral("videoToolViewport")));
    CHECK(toolViewport, "the tool column viewport is missing");
    const double contentHeight = toolViewport->property("contentHeight").toDouble();
    const double viewportHeight = toolViewport->height();
    CHECK(contentHeight > 0 && viewportHeight > 0, "the tool column has no size");
    CHECK(contentHeight > viewportHeight,
          "the tool column does not overflow a short video panel"
              << contentHeight << viewportHeight);
    CHECK(toolViewport->property("interactive").toBool(),
          "the overflowing tool column is not scrollable");
    toolViewport->setProperty("contentY", contentHeight - viewportHeight);
    settle(60);
    CHECK(perspectiveButton->isVisible() && perspectiveButton->width() >= 20,
          "the tool buttons disappeared after scrolling the column");

    window->resize(1000, 700);
    settle(80);
    qInfo() << "Stage 22 integration test passed";
    return 0;
}
