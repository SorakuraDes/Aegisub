#include "../ass_dialogue.h"
#include "../options.h"

#include "stage17a_attachments_test.h"
#include "viewmodels/audio_vm.h"
#include "viewmodels/document_vm.h"
#include "viewmodels/edit_box_vm.h"
#include "viewmodels/preferences_vm.h"
#include "viewmodels/subtitle_grid_model.h"
#include "viewmodels/undo_manager.h"
#include "viewmodels/video_vm.h"

#include <QCoreApplication>
#include <QFile>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QTest>

namespace {
using namespace stage17a_attachments_test;

constexpr int kTimeout = 5000;

#define CHECK(condition, message) do { if (!(condition)) { \
    qCritical() << "Stage 36A:" << __LINE__ << message; return 1; \
} } while (false)

void settle(int ms = 40) {
    QCoreApplication::processEvents();
    QTest::qWait(ms);
    QCoreApplication::processEvents();
}

QQuickItem *gridRowItem(QQuickItem *root, int docRow) {
    if (!root)
        return nullptr;
    if (root->objectName() == QLatin1String("subtitleGridRow") && root->isVisible()
        && root->property("docRow").toInt() == docRow)
        return root;
    for (auto *child : root->childItems()) {
        if (auto *match = gridRowItem(child, docRow))
            return match;
    }
    return nullptr;
}

QQuickItem *gridRowAtVisibleIndex(QQuickItem *list, SubtitleGridModel *grid, int visRow) {
    if (list) {
        QQuickItem *item = nullptr;
        if (QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, item), Q_ARG(int, visRow))
            && item && item->isVisible())
            return item;
    }
    const int docRow = grid->docRowForVisibleRow(visRow);
    return docRow >= 0 ? gridRowItem(list, docRow) : nullptr;
}

QPoint rowScenePoint(QQuickItem *row, qreal xOffset = 120.0) {
    const qreal x = qMin(xOffset, qMax(8.0, row->width() * 0.5));
    return row->mapToScene(QPointF(x, row->height() * 0.5)).toPoint();
}

QString docText(const SubtitleGridModel *grid, int docRow) {
    const auto *line = grid->dialogueAt(docRow);
    return line ? QString::fromStdString(line->Text.get()) : QString();
}

QStringList allDocTexts(const SubtitleGridModel *grid) {
    QStringList out;
    for (int i = 0; i < grid->lineCount(); ++i)
        out << docText(grid, i);
    return out;
}

QByteArray assHeader() {
    return "\xEF\xBB\xBF[Script Info]\nScriptType: v4.00+\nPlayResX: 640\nPlayResY: 360\n\n"
           "[V4+ Styles]\n"
           "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, "
           "Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, "
           "Alignment, MarginL, MarginR, MarginV, Encoding\n"
           "Style: Default,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,10,10,10,1\n"
           "Style: Alt,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,10,10,10,1\n\n"
           "[Events]\n"
           "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";
}

QByteArray longScriptFixture(int lineCount) {
    QByteArray out = assHeader();
    for (int i = 0; i < lineCount; ++i) {
        const int s = i * 100; // centiseconds
        const int e = s + 80;
        const auto fmt = [](int cs) {
            const int h = cs / 360000;
            const int m = (cs / 6000) % 60;
            const int sec = (cs / 100) % 60;
            const int c = cs % 100;
            return QStringLiteral("%1:%2:%3.%4")
                .arg(h)
                .arg(m, 2, 10, QLatin1Char('0'))
                .arg(sec, 2, 10, QLatin1Char('0'))
                .arg(c, 2, 10, QLatin1Char('0'))
                .toLatin1();
        };
        out += "Dialogue: 0," + fmt(s) + "," + fmt(e) + ",Default,Actor"
            + QByteArray::number(i % 5) + ",0,0,0,,Line " + QByteArray::number(i) + "\n";
    }
    return out;
}

QByteArray foldDragFixture() {
    return assHeader()
        + "Dialogue: 0,0:00:01.00,0:00:02.00,Default,A,0,0,0,,Row 0\n"
          "Dialogue: 0,0:00:02.00,0:00:03.00,Default,B,0,0,0,,Row 1\n"
          "Dialogue: 0,0:00:04.00,0:00:05.00,Default,C,0,0,0,,Row 2\n"
          "Dialogue: 0,0:00:05.00,0:00:06.00,Default,D,0,0,0,,{=0}Fold Start\n"
          "Dialogue: 0,0:00:06.00,0:00:07.00,Default,E,0,0,0,,Hidden 1\n"
          "Dialogue: 0,0:00:07.00,0:00:08.00,Default,F,0,0,0,,Hidden 2\n"
          "Dialogue: 0,0:00:08.00,0:00:09.00,Default,G,0,0,0,,{=1}Fold End\n"
          "Dialogue: 0,0:00:09.00,0:00:10.00,Default,H,0,0,0,,Row 7\n"
          "Dialogue: 0,0:00:10.00,0:00:11.00,Default,I,0,0,0,,Row 8\n"
          "Dialogue: 0,0:00:11.00,0:00:12.00,Default,J,0,0,0,,Row 9\n"
          "[Aegisub Extradata]\n"
          "Data: 0,_aegi_folddata,e0;1;1\n"
          "Data: 1,_aegi_folddata,e1;1;1\n";
}

QByteArray sortFixture() {
    // Each sortable column produces a distinct non-trivial order.
    return assHeader()
        + "Dialogue: 3,0:00:05.00,0:00:07.00,Default,Zed,0,0,0,fx-b,Charlie\n"
          "Dialogue: 1,0:00:02.00,0:00:09.00,Alt,Bob,0,0,0,fx-d,Echo\n"
          "Dialogue: 4,0:00:04.00,0:00:05.00,Default,Amy,0,0,0,fx-a,Alpha\n"
          "Dialogue: 0,0:00:01.00,0:00:08.00,Alt,Dan,0,0,0,fx-c,Bravo\n"
          "Dialogue: 2,0:00:03.00,0:00:06.00,Default,Carl,0,0,0,fx-e,Delta\n";
}

bool positionListAt(QQuickItem *list, int index) {
    QQmlExpression expr(qmlContext(list), list,
                        QStringLiteral("forceLayout(); positionViewAtIndex(%1, ListView.Beginning)").arg(index));
    expr.evaluate();
    return !expr.hasError();
}

} // namespace

int runStage36AIntegrationTest(QQmlApplicationEngine &engine) {
    auto *ctx = engine.rootContext();
    const auto vm = [&](const char *name) { return object(ctx->contextProperty(QLatin1String(name))); };
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    auto *document = qobject_cast<DocumentViewModel *>(vm("documentVM"));
    auto *grid = qobject_cast<SubtitleGridModel *>(vm("gridModel"));
    auto *editBox = qobject_cast<EditBoxViewModel *>(vm("editBoxVM"));
    auto *undo = qobject_cast<UndoManager *>(vm("undoVM"));
    auto *video = qobject_cast<VideoViewModel *>(vm("videoVM"));
    auto *audio = qobject_cast<AudioViewModel *>(vm("audioVM"));
    auto *prefs = qobject_cast<PreferencesViewModel *>(vm("preferencesVM"));
    CHECK(window && document && grid && editBox && undo && video && audio && prefs,
          "Missing core window or VMs");

    CHECK(prefs->setOption(QStringLiteral("App/Auto/Load Linked Files"), 0), "cannot disable linked media prompt");
    CHECK(prefs->setOption(QStringLiteral("Subtitle/Grid/Focus Allow"), true), "cannot enable grid focus");

    window->resize(1000, 700);
    window->show();
    window->requestActivate();
    CHECK(QTest::qWaitForWindowActive(window, kTimeout), "Main window did not activate");
    settle(60);

    auto *list = visualItem(window->contentItem(), QStringLiteral("subtitleGridList"));
    auto *gridMenu = window->findChild<QObject *>(QStringLiteral("subtitleGridRowMenu"));
    auto *autoScrollTimer = window->findChild<QObject *>(QStringLiteral("subtitleGridAutoScrollTimer"));
    CHECK(list && gridMenu && autoScrollTimer, "Missing subtitleGridList, subtitleGridRowMenu, or autoScrollTimer");

    QTemporaryDir tempDir;
    CHECK(tempDir.isValid(), "Failed to create temporary directory");

    // -------------------------------------------------------------------------
    // 1. Incremental model updates on 2200-line script (modelReset == 0)
    // -------------------------------------------------------------------------
    const QString longPath = tempDir.filePath(QStringLiteral("long2200.ass"));
    CHECK(writeBytes(longPath, longScriptFixture(2200)), "Failed to write 2200-line fixture");
    CHECK(document->openLocalPath(longPath), document->lastError());
    CHECK(QTest::qWaitFor([&] { return grid->rowCount() == 2200 && list->property("count").toInt() == 2200; }, kTimeout),
          "2200-line fixture did not populate ListView");
    settle(60);

    // Open dummy video to verify InFrameRole and CollisionRole remain consistent.
    video->setAutoSeekToActiveLine(false);
    CHECK(video->openDummyVideo(320, 180, 25.0, 40000), "Failed to open dummy video");
    video->seekToTimeMs(1500500); // inside line 1500 [1500.00, 1500.80]
    settle(40);
    CHECK(grid->data(grid->index(1500, 0), SubtitleGridModel::InFrameRole).toBool(),
          "Line 1500 should be inFrame at 1500.50s");

    // Scroll ListView to row 1500 and verify scroll position stays anchored across incremental edits.
    CHECK(positionListAt(list, 1500), "Failed to scroll ListView to 1500");
    settle(40);
    const double baselineY = list->property("contentY").toDouble();
    CHECK(baselineY > 20000.0, "Expected large contentY at row 1500; got" << baselineY);

    QSignalSpy resetSpy(grid, &QAbstractItemModel::modelReset);
    QSignalSpy insertSpy(grid, &QAbstractItemModel::rowsInserted);
    QSignalSpy removeSpy(grid, &QAbstractItemModel::rowsRemoved);
    QSignalSpy dataSpy(grid, &QAbstractItemModel::dataChanged);
    auto clearSpies = [&] {
        resetSpy.clear();
        insertSpy.clear();
        removeSpy.clear();
        dataSpy.clear();
    };

    // 1a. Single-row text edit -> targeted dataChanged only, modelReset == 0, scroll preserved.
    grid->selectSingle(1500);
    settle(20);
    clearSpies();
    editBox->setText(QStringLiteral("Edited 1500"));
    settle(30);
    CHECK(resetSpy.isEmpty() && insertSpy.isEmpty() && removeSpy.isEmpty(),
          "Single-line text edit triggered structural/reset signals");
    CHECK(!dataSpy.isEmpty(), "Single-line text edit did not emit dataChanged");
    for (const auto &call : dataSpy) {
        const int top = call.at(0).toModelIndex().row();
        const int bottom = call.at(1).toModelIndex().row();
        CHECK(top == 1500 && bottom == 1500,
              "Expected dataChanged strictly on row 1500; got" << top << bottom);
    }
    CHECK(qAbs(list->property("contentY").toDouble() - baselineY) < 40.0,
          "Scroll position drifted on single-line edit");

    // 1b. Contiguous batch metadata edit -> exact [1501, 1503] dataChanged, modelReset == 0.
    grid->selectSingle(1501);
    grid->selectRange(1503);
    settle(20);
    clearSpies();
    editBox->setActor(QStringLiteral("BatchActor"));
    settle(30);
    CHECK(resetSpy.isEmpty() && insertSpy.isEmpty() && removeSpy.isEmpty(),
          "Batch metadata edit triggered structural/reset signals");
    CHECK(dataSpy.count() == 1, "Expected 1 coalesced dataChanged for contiguous batch edit, got" << dataSpy.count());
    CHECK(dataSpy.at(0).at(0).toModelIndex().row() == 1501
          && dataSpy.at(0).at(1).toModelIndex().row() == 1503,
          "Expected batch dataChanged [1501, 1503]");
    CHECK(qAbs(list->property("contentY").toDouble() - baselineY) < 40.0,
          "Scroll position drifted on batch edit");

    // 1c. Single-row insert, duplicate, delete -> rowsInserted / rowsRemoved only, modelReset == 0.
    grid->selectSingle(1500);
    settle(20);
    clearSpies();
    const int insertedRow = grid->insertBefore(1500);
    settle(30);
    CHECK(insertedRow == 1500 && grid->rowCount() == 2201, "insertBefore(1500) failed");
    CHECK(resetSpy.isEmpty() && removeSpy.isEmpty() && insertSpy.count() == 1,
          "insertBefore signal mismatch: reset=" << resetSpy.count() << "insert=" << insertSpy.count());
    CHECK(insertSpy.at(0).at(1).toInt() == 1500 && insertSpy.at(0).at(2).toInt() == 1500,
          "insertBefore rowsInserted bounds mismatch");
    CHECK(editBox->text().isEmpty(), "EditBox did not reload newly inserted row 1500");
    CHECK(qAbs(list->property("contentY").toDouble() - baselineY) < 80.0,
          "Scroll jumped on insertBefore");

    clearSpies();
    const int dupRow = grid->duplicateRow(1501);
    settle(30);
    CHECK(dupRow == 1502 && grid->rowCount() == 2202, "duplicateRow(1501) failed");
    CHECK(resetSpy.isEmpty() && removeSpy.isEmpty() && insertSpy.count() == 1,
          "duplicateRow signal mismatch");
    CHECK(insertSpy.at(0).at(1).toInt() == 1502 && insertSpy.at(0).at(2).toInt() == 1502,
          "duplicateRow rowsInserted bounds mismatch");
    CHECK(docText(grid, 1502) == QStringLiteral("Edited 1500"), "Duplicated text mismatch");

    clearSpies();
    grid->deleteRow(1502);
    grid->deleteRow(1500);
    settle(30);
    CHECK(grid->rowCount() == 2200, "deleteRow count mismatch");
    CHECK(resetSpy.isEmpty() && insertSpy.isEmpty() && removeSpy.count() == 2,
          "deleteRow signal mismatch: reset=" << resetSpy.count() << "remove=" << removeSpy.count());
    CHECK(grid->activeRow() == 1500 && editBox->text() == QStringLiteral("Edited 1500"),
          "EditBox did not reload surviving row 1500 after deleteRow");
    CHECK(qAbs(list->property("contentY").toDouble() - baselineY) < 80.0,
          "Scroll jumped on deleteRow");

    // 1d. Fold create / open / close at row 1505..1508 -> incremental signals, modelReset == 0, mappings intact.
    grid->selectSingle(1505);
    grid->selectRange(1508);
    settle(30);
    const double foldBaselineY = list->property("contentY").toDouble();
    CHECK(foldBaselineY > 20000.0, "Expected ListView to stay near row 1505; got" << foldBaselineY);
    clearSpies();
    CHECK(grid->createFoldFromSelection(), "createFoldFromSelection failed");
    settle(30);
    CHECK(resetSpy.isEmpty() && insertSpy.isEmpty() && removeSpy.count() == 1,
          "Fold create signal mismatch");
    CHECK(removeSpy.at(0).at(1).toInt() == 1506 && removeSpy.at(0).at(2).toInt() == 1508,
          "Fold create rowsRemoved mismatch");
    CHECK(grid->rowCount() == 2197 && grid->visibleRowForDocRow(1506) == -1
          && grid->docRowForVisibleRow(1506) == 1509,
          "Fold mapping mismatch after collapse");
    CHECK(qAbs(list->property("contentY").toDouble() - foldBaselineY) < 40.0,
          "Scroll jumped on fold create:" << list->property("contentY").toDouble() << "vs" << foldBaselineY);

    clearSpies();
    grid->toggleFoldAtDocRow(1505);
    settle(30);
    CHECK(resetSpy.isEmpty() && removeSpy.isEmpty() && insertSpy.count() == 1,
          "Fold open signal mismatch");
    CHECK(insertSpy.at(0).at(1).toInt() == 1506 && insertSpy.at(0).at(2).toInt() == 1508,
          "Fold open rowsInserted mismatch");
    CHECK(grid->rowCount() == 2200 && grid->visibleRowForDocRow(1506) == 1506,
          "Fold mapping mismatch after open");
    CHECK(qAbs(list->property("contentY").toDouble() - foldBaselineY) < 40.0,
          "Scroll jumped on fold open:" << list->property("contentY").toDouble() << "vs" << foldBaselineY);

    clearSpies();
    grid->toggleFoldAtDocRow(1505);
    settle(30);
    CHECK(resetSpy.isEmpty() && insertSpy.isEmpty() && removeSpy.count() == 1,
          "Fold close signal mismatch");
    CHECK(grid->rowCount() == 2197, "Row count mismatch after fold close");
    CHECK(qAbs(list->property("contentY").toDouble() - foldBaselineY) < 40.0,
          "Scroll jumped on fold close:" << list->property("contentY").toDouble() << "vs" << foldBaselineY);

    // Undo (Ctrl+Z) also avoids modelReset and keeps scroll position.
    clearSpies();
    undo->undo();
    settle(30);
    CHECK(resetSpy.isEmpty() && grid->rowCount() == 2200,
          "Undo of fold close triggered modelReset or wrong rowCount");
    CHECK(qAbs(list->property("contentY").toDouble() - foldBaselineY) < 40.0,
          "Scroll jumped on Undo:" << list->property("contentY").toDouble() << "vs" << foldBaselineY);

    // Verify CollisionRole updates properly when active row changes.
    grid->selectSingle(1500);
    settle(20);
    CHECK(!grid->data(grid->index(1500, 0), SubtitleGridModel::CollisionRole).toBool(),
          "Active row should not collide with itself");
    CHECK(!grid->data(grid->index(1501, 0), SubtitleGridModel::CollisionRole).toBool(),
          "Disjoint row 1501 should not collide with row 1500");

    video->closeVideo();

    // -------------------------------------------------------------------------
    // 2. Mouse left-button drag selection, folds, Ctrl/Shift, edge scroll, no conflicts
    // -------------------------------------------------------------------------
    const QString dragPath = tempDir.filePath(QStringLiteral("fold-drag.ass"));
    CHECK(writeBytes(dragPath, foldDragFixture()), "Failed to write fold-drag fixture");
    CHECK(document->openLocalPath(dragPath), document->lastError());
    // Visible rows: 0->doc0, 1->doc1, 2->doc2, 3->doc3 (StartCollapsed, hides 4,5,6), 4->doc7, 5->doc8, 6->doc9.
    CHECK(QTest::qWaitFor([&] { return grid->rowCount() == 7 && list->property("count").toInt() == 7; }, kTimeout),
          "fold-drag fixture count mismatch");
    CHECK(positionListAt(list, 0), "Failed to position fold-drag list at 0");
    CHECK(QTest::qWaitFor([&] {
        return gridRowAtVisibleIndex(list, grid, 1) && gridRowAtVisibleIndex(list, grid, 2)
            && gridRowAtVisibleIndex(list, grid, 3) && gridRowAtVisibleIndex(list, grid, 4)
            && gridRowAtVisibleIndex(list, grid, 5);
    }, kTimeout), "Expected visible row delegates 1..5; height=" << list->height()
          << "contentY=" << list->property("contentY")
          << "r1..r5=" << gridRowAtVisibleIndex(list, grid, 1) << gridRowAtVisibleIndex(list, grid, 2)
          << gridRowAtVisibleIndex(list, grid, 3) << gridRowAtVisibleIndex(list, grid, 4)
          << gridRowAtVisibleIndex(list, grid, 5));
    settle(40);

    auto *r1 = gridRowAtVisibleIndex(list, grid, 1);
    auto *r2 = gridRowAtVisibleIndex(list, grid, 2);
    auto *r3 = gridRowAtVisibleIndex(list, grid, 3);
    auto *r4 = gridRowAtVisibleIndex(list, grid, 4);
    auto *r5 = gridRowAtVisibleIndex(list, grid, 5);

    // 2a. Forward drag across collapsed fold, then shrink back.
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, rowScenePoint(r1));
    settle(20);
    CHECK(grid->selectedRows() == QSet<int>({1}) && grid->activeRow() == 1,
          "Press on visRow 1 failed:" << grid->selectedRows());

    QTest::mouseMove(window, rowScenePoint(r2), 10);
    settle(20);
    CHECK(grid->selectedRows() == QSet<int>({1, 2}) && grid->activeRow() == 2,
          "Drag to visRow 2 failed:" << grid->selectedRows());

    QTest::mouseMove(window, rowScenePoint(r4), 10); // visRow 4 = doc 7, crosses hidden 4,5,6
    settle(20);
    CHECK(grid->selectedRows() == QSet<int>({1, 2, 3, 4, 5, 6, 7}) && grid->activeRow() == 7,
          "Drag across collapsed fold did not include hidden rows:" << grid->selectedRows());

    QTest::mouseMove(window, rowScenePoint(r2), 10); // shrink back
    settle(20);
    CHECK(grid->selectedRows() == QSet<int>({1, 2}) && grid->activeRow() == 2,
          "Drag shrink back failed:" << grid->selectedRows());

    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, rowScenePoint(r2));
    settle(20);
    CHECK(grid->selectedRows() == QSet<int>({1, 2}) && grid->activeRow() == 2,
          "Selection changed unexpectedly on release");

    // 2b. Shift+Click & Shift+Up preserve anchor (doc 1).
    QTest::mouseClick(window, Qt::LeftButton, Qt::ShiftModifier, rowScenePoint(r4));
    settle(20);
    CHECK(grid->selectedRows() == QSet<int>({1, 2, 3, 4, 5, 6, 7}) && grid->activeRow() == 7,
          "Shift+Click after drag did not keep anchor=1:" << grid->selectedRows());

    list->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_Up, Qt::ShiftModifier);
    settle(20);
    CHECK(grid->selectedRows() == QSet<int>({1, 2, 3}) && grid->activeRow() == 3,
          "Shift+Up after Shift+Click did not keep anchor=1:" << grid->selectedRows());

    // 2c. Ctrl+Click & Ctrl+Drag preserve existing selection and append/toggle.
    grid->selectSingle(0);
    settle(20);
    QTest::mousePress(window, Qt::LeftButton, Qt::ControlModifier, rowScenePoint(r4));
    settle(20);
    CHECK(grid->selectedRows() == QSet<int>({0, 7}), "Ctrl+Press did not toggle doc 7:" << grid->selectedRows());
    QTest::mouseMove(window, rowScenePoint(r5), 10);
    settle(20);
    CHECK(grid->selectedRows() == QSet<int>({0, 7, 8}), "Ctrl+Drag did not append doc 8:" << grid->selectedRows());
    QTest::mouseRelease(window, Qt::LeftButton, Qt::ControlModifier, rowScenePoint(r5));
    settle(20);
    QTest::mouseClick(window, Qt::LeftButton, Qt::ControlModifier, rowScenePoint(r4));
    settle(20);
    CHECK(grid->selectedRows() == QSet<int>({0, 8}), "Ctrl+Click did not toggle doc 7 back off:" << grid->selectedRows());

    // 2d. No interference with fold button, right-click menu, or double-click jump.
    r3 = gridRowAtVisibleIndex(list, grid, 3);
    auto *foldMarker = visualItem(r3, QStringLiteral("subtitleGridFoldMarker"));
    CHECK(r3 && foldMarker && foldMarker->isVisible(),
          "Fold marker missing on doc 3; r3=" << r3
          << "docRow=" << (r3 ? r3->property("docRow") : QVariant())
          << "foldMarker=" << foldMarker
          << "visible=" << (foldMarker ? foldMarker->isVisible() : false));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                      foldMarker->mapToScene(foldMarker->boundingRect().center()).toPoint());
    settle(30);
    CHECK(grid->rowCount() == 10 && grid->visibleRowForDocRow(4) == 4,
          "Clicking fold marker did not open fold cleanly");

    // Right-click keeps multi-selection {0, 1} when clicking on row 1.
    grid->selectSingle(0);
    grid->toggleSelect(1);
    settle(20);
    QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier, rowScenePoint(r1));
    CHECK(QTest::qWaitFor([&] { return gridMenu->property("visible").toBool(); }, kTimeout),
          "Right-click did not open grid context menu");
    CHECK(grid->selectedRows() == QSet<int>({0, 1}),
          "Right-click on selected row altered multi-selection:" << grid->selectedRows());
    CHECK(QMetaObject::invokeMethod(gridMenu, "close"), "Failed to close gridMenu");
    CHECK(QTest::qWaitFor([&] { return !gridMenu->property("visible").toBool(); }, kTimeout),
          "gridMenu did not close");

    // Double-click jumps video and audio without leaving drag active.
    video->setAutoSeekToActiveLine(false);
    CHECK(video->openDummyVideo(320, 180, 25.0, 400) && audio->openDummyAudio(),
          "Failed to open dummy video/audio for double-click test");
    video->seekFrame(0);
    settle(30);
    QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier, rowScenePoint(r2)); // doc 2 Start=4.00s -> frame 100
    settle(40);
    CHECK(grid->activeRow() == 2 && video->currentFrame() == 100,
          "Double-click did not select row 2 or jump video to frame 100; frame=" << video->currentFrame());
    video->closeVideo();
    audio->closeAudio();

    // 2e. Edge auto-scroll during drag on a 60-line script, and reliable timer stop on release.
    const QString scrollPath = tempDir.filePath(QStringLiteral("scroll60.ass"));
    CHECK(writeBytes(scrollPath, longScriptFixture(60)), "Failed to write 60-line fixture");
    CHECK(document->openLocalPath(scrollPath), document->lastError());
    CHECK(QTest::qWaitFor([&] { return grid->rowCount() == 60 && list->property("count").toInt() == 60; }, kTimeout),
          "60-line fixture not loaded");
    CHECK(positionListAt(list, 0), "Failed to position at top");
    settle(40);
    const double initialContentY = list->property("contentY").toDouble();
    auto *scrollRow1 = gridRowAtVisibleIndex(list, grid, 1);
    CHECK(scrollRow1, "Missing row 1 for edge auto-scroll test");
    const QPoint startPt = rowScenePoint(scrollRow1);
    const QPoint bottomEdgePt = list->mapToScene(QPointF(120.0, list->height() - 4.0)).toPoint();
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, startPt);
    settle(20);
    QTest::mouseMove(window, bottomEdgePt, 10);
    CHECK(QTest::qWaitFor([&] {
        return list->property("contentY").toDouble() > initialContentY + 30.0
            && grid->selectionCount() > 8;
    }, kTimeout), "Bottom-edge drag did not auto-scroll and extend selection");
    CHECK(autoScrollTimer->property("running").toBool(), "Auto-scroll timer should be running while dragging at edge");
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, bottomEdgePt);
    settle(30);
    CHECK(!autoScrollTimer->property("running").toBool(), "Auto-scroll timer did not stop on mouse release");

    // Drag to top edge scrolls back up and stops timer on release.
    const double scrolledY = list->property("contentY").toDouble();
    const QPoint midPt = list->mapToScene(QPointF(120.0, list->height() * 0.5)).toPoint();
    const QPoint topEdgePt = list->mapToScene(QPointF(120.0, 4.0)).toPoint();
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, midPt);
    settle(20);
    QTest::mouseMove(window, topEdgePt, 10);
    CHECK(QTest::qWaitFor([&] { return list->property("contentY").toDouble() < scrolledY - 20.0; }, kTimeout),
          "Top-edge drag did not auto-scroll upward");
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, topEdgePt);
    settle(30);
    CHECK(!autoScrollTimer->property("running").toBool(), "Auto-scroll timer did not stop after top-edge release");

    // -------------------------------------------------------------------------
    // 3. Header click sorting + one-step Ctrl+Z undo + non-sortable no-ops
    // -------------------------------------------------------------------------
    const QString sortPath = tempDir.filePath(QStringLiteral("sort.ass"));
    CHECK(writeBytes(sortPath, sortFixture()), "Failed to write sort fixture");
    CHECK(document->openLocalPath(sortPath), document->lastError());
    CHECK(QTest::qWaitFor([&] { return grid->rowCount() == 5 && list->property("count").toInt() == 5; }, kTimeout),
          "Sort fixture not loaded");
    settle(40);

    const QStringList originalTexts = allDocTexts(grid);
    CHECK(grid->lastSortField() == -1 && !undo->canUndo() && !document->dirty(),
          "Expected clean initial sort state");

    // Non-sortable headers (# and CPS) do nothing.
    for (const char *nonSortable : {"subtitleGridHeaderRowNumber", "subtitleGridHeaderCps"}) {
        auto *header = visualItem(window->contentItem(), QLatin1String(nonSortable));
        CHECK(header && header->isVisible(), "Missing non-sortable header" << nonSortable);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          header->mapToScene(header->boundingRect().center()).toPoint());
        settle(20);
        CHECK(allDocTexts(grid) == originalTexts && grid->lastSortField() == -1
              && !undo->canUndo() && !document->dirty(),
              "Clicking non-sortable header had side effects:" << nonSortable);
    }

    struct SortCase {
        const char *objectName;
        int field;
        QStringList expectedTexts;
    };
    const QList<SortCase> sortCases{
        { "subtitleGridHeaderStart", SubtitleGridModel::SortStart,
          { "Bravo", "Echo", "Delta", "Alpha", "Charlie" } },
        { "subtitleGridHeaderEnd", SubtitleGridModel::SortEnd,
          { "Alpha", "Delta", "Charlie", "Bravo", "Echo" } },
        { "subtitleGridHeaderLayer", SubtitleGridModel::SortLayer,
          { "Bravo", "Echo", "Delta", "Charlie", "Alpha" } },
        { "subtitleGridHeaderStyle", SubtitleGridModel::SortStyle,
          { "Echo", "Bravo", "Charlie", "Alpha", "Delta" } },
        { "subtitleGridHeaderActor", SubtitleGridModel::SortActor,
          { "Alpha", "Echo", "Delta", "Bravo", "Charlie" } },
        { "subtitleGridHeaderEffect", SubtitleGridModel::SortEffect,
          { "Alpha", "Charlie", "Bravo", "Echo", "Delta" } },
        { "subtitleGridHeaderText", SubtitleGridModel::SortText,
          { "Alpha", "Bravo", "Charlie", "Delta", "Echo" } },
    };

    for (const auto &sc : sortCases) {
        auto *header = visualItem(window->contentItem(), QLatin1String(sc.objectName));
        CHECK(header && header->isVisible(), "Missing sortable header" << sc.objectName);
        grid->selectSingle(0); // Track active dialogue "Charlie" across the sort.
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          header->mapToScene(header->boundingRect().center()).toPoint());
        settle(30);
        CHECK(grid->lastSortField() == sc.field,
              "lastSortField mismatch for" << sc.objectName << "got" << grid->lastSortField());
        CHECK(allDocTexts(grid) == sc.expectedTexts,
              "Sort order mismatch for" << sc.objectName << "got" << allDocTexts(grid));
        CHECK(docText(grid, grid->activeRow()) == QStringLiteral("Charlie"),
              "Sort did not preserve active dialogue identity");
        CHECK(undo->canUndo() && document->dirty(), "Sort did not push undo state");

        // One-step Ctrl+Z restores original order and clean state.
        list->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        settle(30);
        CHECK(allDocTexts(grid) == originalTexts && !undo->canUndo() && !document->dirty()
              && grid->lastSortField() == -1,
              "One-step Ctrl+Z did not restore pre-sort order for" << sc.objectName);
    }

    qInfo() << "Stage 36A integration test passed";
    return 0;
}
