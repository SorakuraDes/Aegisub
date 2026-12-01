#include "../ass_dialogue.h"

#include "visual_overlay_item.h"
#include "viewmodels/document_vm.h"
#include "viewmodels/edit_box_vm.h"
#include "viewmodels/subtitle_grid_model.h"
#include "viewmodels/undo_manager.h"
#include "viewmodels/video_vm.h"

#include <QFile>
#include <QMouseEvent>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

namespace {

#define CHECK(condition) do { \
    if (!(condition)) { \
        qCritical() << "Stage 27B:" << __LINE__ << #condition; \
        return 1; \
    } \
} while (false)

template<class T>
T *model(QQmlApplicationEngine &engine, const char *name) {
    return qobject_cast<T *>(engine.rootContext()->contextProperty(QString::fromLatin1(name)).value<QObject *>());
}

void mouse(VisualOverlayItem *overlay, QEvent::Type type, QPointF local) {
    const auto button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
    const auto buttons = type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton;
    QMouseEvent event(type, local, overlay->mapToScene(local), button, buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(overlay, &event);
}

bool near(double a, double b) { return std::abs(a - b) < 0.12; }

bool position(std::string_view text, double x, double y) {
    double actualX, actualY;
    return aegisub_qt::parsePos(text, &actualX, &actualY) && near(actualX, x) && near(actualY, y);
}

bool origin(std::string_view text, double x, double y) {
    double actualX, actualY;
    return aegisub_qt::parseOrg(text, &actualX, &actualY) && near(actualX, x) && near(actualY, y);
}

bool motion(std::string_view text, double x1, double y1, double x2, double y2, int t1, int t2) {
    double a, b, c, d;
    int start, end;
    return aegisub_qt::parseMove(text, &a, &b, &c, &d, &start, &end)
        && near(a, x1) && near(b, y1) && near(c, x2) && near(d, y2) && start == t1 && end == t2;
}

} // namespace

int runStage27BIntegrationTest(QQmlApplicationEngine &engine) {
    using Tool = VisualToolsViewModel;
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().front());
    auto *grid = model<SubtitleGridModel>(engine, "gridModel");
    auto *document = model<DocumentViewModel>(engine, "documentVM");
    auto *editor = model<EditBoxViewModel>(engine, "editBoxVM");
    auto *undo = model<UndoManager>(engine, "undoVM");
    auto *video = model<VideoViewModel>(engine, "videoVM");
    auto *tools = model<Tool>(engine, "visualToolsVM");
    CHECK(window && grid && document && editor && undo && video && tools);
    auto *overlay = window->findChild<VisualOverlayItem *>("visualOverlay");
    CHECK(overlay && overlay->viewport());

    QTemporaryDir temp;
    CHECK(temp.isValid());
    const auto path = temp.filePath("stage27b.ass");
    QFile fixture(path);
    const QByteArray contents = R"ASS([Script Info]
ScriptType: v4.00+
PlayResX: 640
PlayResY: 360
[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,125,150,0,0,1,3,2,7,10,10,10,1
Style: Other,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,90,110,0,15,1,1,4,7,10,10,10,1
[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:00.00,0:00:03.00,Default,,0,0,0,,{\pos(100,100)\org(80,80)\clip(10,20,100,80)\clip(2,m 40 40 l 80 40 80 80)}one
Dialogue: 0,0:00:00.00,0:00:03.00,Other,,0,0,0,,{\move(200,150,255,180,120,780)\frx15\fry30\iclip(15,25,110,90)\iclip(m 10 10 l 50 10 50 50)\bord8\shad7}two
Dialogue: 0,0:00:00.00,0:00:03.00,Default,,0,0,0,,{\move(130,110,160,140)\org(140,120)\frz35\fscx111\ybord5}three
Dialogue: 0,0:00:00.00,0:00:03.00,Default,,0,0,0,,{\pos(20,30)}unselected
)ASS";
    CHECK(fixture.open(QIODevice::WriteOnly) && fixture.write(contents) == contents.size());
    fixture.close();
    CHECK(document->openLocalPath(path));
    CHECK(video->openDummyVideo(640, 360, 24.0, 240));
    QTest::qWait(150);
    const auto select = [&] { grid->setAutomationSelection({0, 1, 2}, 0); };
    select();
    const auto row = [&](int index) { return grid->dialogueAt(index)->Text.get(); };
    const auto all = [&] { return std::array{row(0), row(1), row(2), row(3)}; };
    const auto original = all();
    const auto point = [&](double x, double y) {
        const auto rect = overlay->viewport()->contentRect();
        return overlay->mapFromItem(overlay->viewport(),
                                    {rect.x() + x * rect.width() / 640, rect.y() + y * rect.height() / 360});
    };
    const auto reset = [&] { undo->undo(); select(); return all() == original && !undo->canUndo(); };
    const auto drag = [&](QPointF start, QPointF midpoint, QPointF end) {
        mouse(overlay, QEvent::MouseButtonPress, start);
        mouse(overlay, QEvent::MouseMove, midpoint);
        mouse(overlay, QEvent::MouseMove, end);
        mouse(overlay, QEvent::MouseButtonRelease, end);
    };

    tools->setActiveTool(Tool::Standard);
    mouse(overlay, QEvent::MouseButtonDblClick, point(120, 115));
    CHECK(position(row(0), 120, 115) && origin(row(0), 100, 95));
    CHECK(motion(row(1), 220, 165, 275, 195, 120, 780));
    CHECK(motion(row(2), 150, 125, 180, 155, 0, 0) && row(2).find(R"(\move(150,125,180,155))") != std::string::npos);
    CHECK(origin(row(2), 160, 135) && row(3) == original[3]);
    const auto translated = all();
    CHECK(reset());
    undo->redo();
    CHECK(all() == translated);
    CHECK(reset());

    tools->setActiveTool(Tool::DragPos);
    const QPointF assist = point(100, 100);
    drag(assist, point(106, 105), point(115, 110));
    CHECK(position(row(0), 115, 110) && origin(row(0), 80, 80));
    CHECK(motion(row(1), 215, 160, 255, 180, 120, 780));
    const auto firstDrag = all();
    drag(point(115, 110), point(122, 114), point(125, 115));
    CHECK(position(row(0), 125, 115) && motion(row(1), 225, 165, 255, 180, 120, 780));
    undo->undo();
    CHECK(all() == firstDrag);
    CHECK(reset());

    drag(point(80, 80), point(85, 85), point(90, 90));
    CHECK(origin(row(0), 90, 90) && origin(row(2), 150, 130) && position(row(0), 100, 100));
    CHECK(row(1) == original[1] && reset());

    tools->setActiveTool(Tool::Move);
    CHECK(tools->beginDrag());
    tools->updateMoveEndpoint(true, 15, -7);
    tools->endDrag();
    CHECK(motion(row(0), 100, 100, 195, 93, 0, 0) && motion(row(1), 200, 150, 270, 173, 120, 780));
    CHECK(reset());
    mouse(overlay, QEvent::MouseButtonDblClick, point(120, 115));
    CHECK(all() == translated && reset());

    tools->setActiveTool(Tool::RotateZ);
    CHECK(tools->beginDrag());
    tools->updateRotationZ(15);
    tools->updateRotationZ(45);
    tools->endDrag();
    for (int i : {0, 1, 2})
        CHECK(row(i).find(R"(\frz45)") != std::string::npos);
    CHECK(row(3) == original[3] && reset());
    drag(point(80, 80), point(86, 79), point(92, 76));
    CHECK(origin(row(0), 92, 76) && origin(row(1), 212, 146) && origin(row(2), 152, 116));
    CHECK(position(row(0), 100, 100) && reset());

    tools->setActiveTool(Tool::RotateXY);
    CHECK(tools->beginDrag());
    tools->updateRotationXY(25, -40);
    tools->endDrag();
    for (int i : {0, 1, 2}) {
        aegisub_qt::RotationXYZ angle;
        CHECK(aegisub_qt::parseRotationXY(row(i), nullptr, &angle));
        CHECK(near(angle.x, 25) && (near(angle.y, -40) || near(angle.y, 320)));
    }
    CHECK(reset());

    tools->setActiveTool(Tool::Scale);
    CHECK(tools->beginDrag());
    tools->updateScale(160, 70);
    grid->setAutomationSelection({0, 3}, 0);
    tools->updateScale(180, 85);
    tools->endDrag();
    for (int i : {0, 1, 2})
        CHECK(row(i).find(R"(\fscx180)") != std::string::npos && row(i).find(R"(\fscy85)") != std::string::npos);
    CHECK(row(3) == original[3] && reset());

    tools->setActiveTool(Tool::RectClip);
    CHECK(tools->beginDrag());
    tools->updateRectClip(25, 35, 140, 110);
    tools->endDrag();
    CHECK(row(0).find(R"(\clip(25,35,140,110))") != std::string::npos);
    CHECK(row(1).find(R"(\iclip(25,35,140,110))") != std::string::npos);
    CHECK(row(2).find(R"(\clip(25,35,140,110))") != std::string::npos && reset());

    tools->setActiveTool(Tool::VectorClip);
    CHECK(tools->hasVectorClip() && tools->vectorClipScale() == 2 && tools->beginDrag());
    CHECK(tools->moveVectorNode(1, 1, 50, 25));
    tools->endDrag();
    for (int i : {0, 1, 2}) {
        aegisub_qt::VectorClipPath clip;
        CHECK(aegisub_qt::parseVectorClip(row(i), &clip) && clip.scale == 2 && clip.inverse == (i == 1));
        CHECK(near(clip.curves[1].endPoint().x, 50) && near(clip.curves[1].endPoint().y, 25));
    }
    CHECK(reset());

    tools->setActiveTool(Tool::Perspective);
    const auto quad = tools->perspectiveQuad();
    CHECK(quad.size() == 4 && tools->beginDrag());
    aegisub_qt::Vec2 corners[4];
    for (int i = 0; i < 4; ++i)
        corners[i] = {quad[i].toPointF().x(), quad[i].toPointF().y()};
    CHECK(tools->updatePerspectiveHandle(4, aegisub_qt::quadMidpointX(corners) + 12,
                                        aegisub_qt::quadMidpointY(corners) + 8, false, false, false));
    tools->endDrag();
    CHECK(row(0).find(R"(\fscx)") == std::string::npos && row(0).find(R"(\xbord)") == std::string::npos);
    CHECK(row(1).find(R"(\fscx125)") != std::string::npos && row(1).find(R"(\fscy150)") != std::string::npos);
    CHECK(row(1).find(R"(\frz0)") != std::string::npos && row(1).find(R"(\xbord3)") != std::string::npos);
    CHECK(row(1).find(R"(\yshad2)") != std::string::npos && row(1).find(R"(\bord8)") == std::string::npos);
    CHECK(row(1).find(R"(\move)") == std::string::npos);
    CHECK(row(2).find(R"(\ybord)") == std::string::npos && row(2).find(R"(\fscx)") == std::string::npos);
    CHECK(position(row(1), tools->posX(), tools->posY()) && origin(row(1), tools->orgX(), tools->orgY()));
    CHECK(reset());

    CHECK(tools->beginDrag());
    CHECK(tools->updatePerspectiveHandle(0, corners[0].x - 16, corners[0].y - 6,
                                        false, false, false));
    tools->endDrag();
    const auto scaled = aegisub_qt::parsePerspectiveParams(row(1), nullptr);
    CHECK(!near(scaled.fscx, 125));
    CHECK(near(scaled.outline.x, 3 * scaled.fscx / 125)
          && near(scaled.outline.y, 3 * scaled.fscy / 150));
    CHECK(near(scaled.shadow.x, 2 * scaled.fscx / 125)
          && near(scaled.shadow.y, 2 * scaled.fscy / 150));
    CHECK(reset());

    tools->setActiveTool(Tool::Scale);
    CHECK(tools->beginDrag());
    tools->updateScale(140, 140);
    const auto saved = all();
    CHECK(document->saveLocalPath(temp.filePath("saved.ass")));
    tools->updateScale(150, 150);
    tools->endDrag();
    undo->undo();
    CHECK(all() == saved && undo->canUndo());
    CHECK(reset());

    CHECK(tools->beginDrag());
    tools->updateScale(140, 140);
    const auto beforeEdit = all();
    editor->setText(QString::fromStdString(row(0)) + " external");
    const auto edited = all();
    CHECK(edited != beforeEdit);
    tools->updateScale(160, 160);
    tools->endDrag();
    CHECK(all() != edited && QString::fromStdString(row(0)).endsWith(" external"));
    undo->undo();
    CHECK(all() == edited);
    undo->undo();
    CHECK(all() == beforeEdit);
    CHECK(reset());

    grid->selectSingle(1);
    tools->setActiveTool(Tool::RotateZ);
    CHECK(tools->beginDrag());
    tools->updateRotationZ(63);
    tools->updateRotationZ(72);
    tools->endDrag();
    CHECK(row(1).find(R"(\frz72)") != std::string::npos);
    CHECK(row(0) == original[0] && row(2) == original[2] && row(3) == original[3]);
    const auto single = all();
    CHECK(reset());
    undo->redo();
    CHECK(all() == single && reset());
    qInfo() << "Stage 27B visual multi-selection passed";
    return 0;
}
