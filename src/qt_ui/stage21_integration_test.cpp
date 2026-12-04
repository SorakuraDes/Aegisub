// Stage 21 integration test: the three remaining EditBox gaps that the wx
// SubsEditBox already had -- line margins, Time/Frame editing through the
// effective timebase and the read-only Show Original reference pane -- plus the
// Edit Style shortcut and the multi-selection "<multiple>" indicators.
#include "../ass_dialogue.h"
#include "../options.h"

#include "viewmodels/document_vm.h"
#include "viewmodels/edit_box_vm.h"
#include "viewmodels/styles_vm.h"
#include "viewmodels/subtitle_grid_model.h"
#include "viewmodels/theme_vm.h"
#include "viewmodels/undo_manager.h"
#include "viewmodels/video_vm.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>
#include <QWindow>

#include <libaegisub/ass/time.h>

#include <cmath>

namespace {

#define CHECK(condition, message) do { \
    if (!(condition)) { \
        qCritical() << "Stage 21:" << __LINE__ << message; \
        return 1; \
    } \
} while (false)

constexpr int kFrameCount = 240;

constexpr auto kAssFixture = R"ASS([Script Info]
ScriptType: v4.00+
PlayResX: 640
PlayResY: 360
ScaledBorderAndShadow: yes
[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,10,10,10,1
Style: Title,Arial,28,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,20,20,20,1
[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:00.53,0:00:03.00,Default,Alice,0,0,0,fxA,Line One
Dialogue: 0,0:00:04.00,0:00:06.00,Title,Bob,0,0,0,fxB,Line Two
Dialogue: 0,0:00:07.00,0:00:09.00,Default,Alice,0,0,0,fxA,Line Three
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
    if (!item)
        return false;
    item->forceActiveFocus();
    return QTest::qWaitFor([&] { return window->isActive() && item->hasActiveFocus(); }, 3000);
}

/// Qt 6 removed QTest::keyClicks; typing digits through a QWindow is just one
/// key event per character.
void typeText(QWindow *window, const QString &text) {
    for (const QChar ch : text)
        QTest::keyClick(window, Qt::Key(ch.unicode()));
}

bool writeAll(const QString &path, const QByteArray &data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size();
}

QByteArray readAll(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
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

QString assTime(int ms) {
    return QString::fromStdString(agi::Time(ms).GetAssFormatted());
}

QString lineText(SubtitleGridModel *grid, int row) {
    auto *line = grid->dialogueAt(row);
    return line ? QString::fromStdString(line->Text) : QString();
}

QString lineStyle(SubtitleGridModel *grid, int row) {
    auto *line = grid->dialogueAt(row);
    return line ? QString::fromStdString(line->Style) : QString();
}

QString lineActor(SubtitleGridModel *grid, int row) {
    auto *line = grid->dialogueAt(row);
    return line ? QString::fromStdString(line->Actor) : QString();
}

void saveScreenshot(QQuickWindow *window, const QString &directory, const QString &name) {
    if (!window)
        return;
    const QImage image = window->grabWindow();
    if (!image.isNull())
        image.save(QDir(directory).filePath(name));
}

/// The item must be laid out inside the edit box (right edge not clipped).
bool insideEditBox(QQuickItem *item, QQuickItem *edit) {
    if (!item || !edit || !item->isVisible() || item->width() <= 0 || item->height() <= 0)
        return false;
    const QPointF top_left = item->mapToItem(edit, QPointF(0, 0));
    return top_left.x() >= -1 && top_left.y() >= -1
        && top_left.x() + item->width() <= edit->width() + 1
        && top_left.y() + item->height() <= edit->height() + 1;
}

} // namespace

int runStage21IntegrationTest(QQmlApplicationEngine &engine) {
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    CHECK(window, "no main window");
    auto *grid = vm<SubtitleGridModel>(engine, "gridModel");
    auto *editBox = vm<EditBoxViewModel>(engine, "editBoxVM");
    auto *video = vm<VideoViewModel>(engine, "videoVM");
    auto *undo = vm<UndoManager>(engine, "undoVM");
    auto *document = vm<DocumentViewModel>(engine, "documentVM");
    auto *theme = vm<ThemeViewModel>(engine, "themeVM");
    auto *styles = vm<StylesViewModel>(engine, "stylesVM");
    CHECK(grid && editBox && video && undo && document && theme && styles,
          "missing view model");

    QTemporaryDir temp;
    CHECK(temp.isValid(), "cannot create the temporary directory");
    const QString assPath = temp.path() + QStringLiteral("/stage21.ass");
    CHECK(writeAll(assPath, QByteArray(kAssFixture)), "cannot write the ASS fixture");
    CHECK(document->openLocalPath(assPath), "cannot open the ASS fixture: "
                                            << document->lastError());
    settle();
    CHECK(grid->lineCount() == 3, "unexpected line count" << grid->lineCount());
    CHECK(focusWindow(window), "the main window did not activate");

    // ---- Margins: single line, batch selection, undo and round-trip --------
    grid->selectSingle(0);
    settle();
    CHECK(editBox->marginL() == 0 && editBox->marginR() == 0 && editBox->marginV() == 0,
          "unexpected initial margins");
    editBox->setMarginL(120);
    editBox->setMarginR(80);
    editBox->setMarginV(40);
    settle();
    CHECK(grid->dialogueAt(0)->Margin[0] == 120 && grid->dialogueAt(0)->Margin[1] == 80
              && grid->dialogueAt(0)->Margin[2] == 40,
          "single-line margins were not written");
    CHECK(document->dirty(), "margin edits did not dirty the document");

    auto *marginLField = namedObject(window, QStringLiteral("editBoxMarginL"));
    auto *marginRField = namedObject(window, QStringLiteral("editBoxMarginR"));
    auto *marginVField = namedObject(window, QStringLiteral("editBoxMarginV"));
    CHECK(marginLField && marginRField && marginVField, "margin fields are missing");
    CHECK(marginLField->property("text").toString() == QStringLiteral("120"),
          "margin field did not follow the model"
              << marginLField->property("text").toString());
    CHECK(marginRField->property("text").toString() == QStringLiteral("80"),
          "right margin field did not follow the model");
    CHECK(marginVField->property("text").toString() == QStringLiteral("40"),
          "vertical margin field did not follow the model");

    // Typing into the QML margin field must go through onTextEdited -> the
    // same single COMMIT_DIAG_META / 0..9999 path.
    CHECK(focusItem(window, qobject_cast<QQuickItem *>(marginLField)),
          "the margin field did not take focus for typing");
    CHECK(QMetaObject::invokeMethod(marginLField, "selectAll"),
          "the margin field does not support selectAll()");
    typeText(window, QStringLiteral("150"));
    settle();
    CHECK(grid->dialogueAt(0)->Margin[0] == 150,
          "typing into the margin field did not reach the line");
    CHECK(marginLField->property("text").toString() == QStringLiteral("150"),
          "the typed margin is not shown");

    // Switching rows closes the 1 s same-field coalescing window, so the batch
    // edit below starts a fresh undo step instead of amending the typed one.
    grid->selectSingle(1);
    settle();
    grid->selectSingle(0);
    settle();

    // One batch commit for every selected row -> a single Ctrl+Z restores all.
    grid->selectAll();
    settle();
    CHECK(grid->selectionCount() == 3, "select all failed");
    CHECK(editBox->marginLMixed(), "the batch margin difference was not detected");
    editBox->setMarginL(200);
    settle();
    for (int row = 0; row < 3; ++row)
        CHECK(grid->dialogueAt(row)->Margin[0] == 200,
              "batch margin did not reach row" << row);
    CHECK(!editBox->marginLMixed(), "the batch margin is still reported as mixed");
    undo->undo();
    settle();
    CHECK(grid->dialogueAt(0)->Margin[0] == 150, "one undo did not restore the batch margin");
    CHECK(grid->dialogueAt(1)->Margin[0] == 0 && grid->dialogueAt(2)->Margin[0] == 0,
          "the batch undo did not restore the other rows");

    // Clamping (the wx version clamps inside its handler; the Qt contract is
    // 0..9999 for the three line margins).
    grid->selectSingle(1);
    settle();
    editBox->setMarginV(-5);
    settle();
    CHECK(grid->dialogueAt(1)->Margin[2] == 0, "a negative margin was not clamped to 0");
    editBox->setMarginV(20000);
    settle();
    CHECK(grid->dialogueAt(1)->Margin[2] == 9999, "a margin above 9999 was not clamped");
    undo->undo();
    settle();
    CHECK(grid->dialogueAt(1)->Margin[2] == 0, "the margin clamp was not undoable");

    // Focus isolation: Delete/Insert inside a margin field must not touch rows.
    grid->selectSingle(0);
    settle();
    const int rowsBeforeKeys = grid->lineCount();
    CHECK(focusItem(window, qobject_cast<QQuickItem *>(marginLField)),
          "the margin field did not take focus");
    QTest::keyClick(window, Qt::Key_Delete);
    settle();
    QTest::keyClick(window, Qt::Key_Insert);
    settle();
    CHECK(grid->lineCount() == rowsBeforeKeys,
          "Delete/Insert in a margin field changed the line count");
    CHECK(grid->dialogueAt(0)->Margin[0] == 150, "the fixture margins changed unexpectedly");

    // Save and reopen: the three margins must round-trip byte-exactly.
    const QString savedAss = temp.path() + QStringLiteral("/stage21-saved.ass");
    CHECK(document->saveLocalPath(savedAss), "cannot save the margins: " << document->lastError());
    const QByteArray savedBytes = readAll(savedAss);
    CHECK(savedBytes.contains(
              "Dialogue: 0,0:00:00.53,0:00:03.00,Default,Alice,150,80,40,fxA,Line One"),
          "the saved ASS does not contain the margins");
    CHECK(document->openLocalPath(savedAss), "cannot reopen the saved ASS: "
                                             << document->lastError());
    settle();
    CHECK(grid->lineCount() == 3, "the reopened document lost lines");
    CHECK(grid->dialogueAt(0)->Margin[0] == 150 && grid->dialogueAt(0)->Margin[1] == 80
              && grid->dialogueAt(0)->Margin[2] == 40,
          "margins did not survive the ASS round-trip");
    CHECK(!document->dirty(), "reopening the saved file is not clean");

    // ---- Time / Frame mode through the effective (VFR) timebase -----------
    CHECK(video->openDummyVideo(640, 360, 24.0, kFrameCount), "cannot open the dummy video");
    settle();
    const QString timecodesPath = temp.path() + QStringLiteral("/stage21-vfr.txt");
    CHECK(writeAll(timecodesPath, vfrTimecodes()), "cannot write the VFR timecodes");
    CHECK(video->loadTimecodesFile(timecodesPath), "cannot load the VFR timecodes: "
                                                   << video->lastError());
    settle();
    CHECK(video->hasVideo() && video->hasExternalTimecodes(), "the effective timebase is missing");

    grid->selectSingle(0);
    settle();
    CHECK(editBox->frameModeAvailable(), "frame mode is not available with a timebase");
    CHECK(!editBox->byFrame(), "the edit box did not start in Time mode");
    const int startMs = int(grid->dialogueAt(0)->Start);
    const int endMs = int(grid->dialogueAt(0)->End);
    const int startFrame = video->frameAtTimeMs(startMs, false);
    const int endFrame = video->frameAtTimeMs(endMs, true);
    CHECK(editBox->startTime() == assTime(startMs), "Time mode does not show an ASS timestamp");

    editBox->setByFrame(true);
    settle();
    CHECK(editBox->byFrame(), "the Frame radio did not switch the mode");
    CHECK(editBox->startTime() == QString::number(startFrame),
          "Start does not use the effective timebase" << editBox->startTime() << startFrame);
    CHECK(editBox->endTime() == QString::number(endFrame),
          "End does not use END semantics" << editBox->endTime() << endFrame);
    CHECK(editBox->duration() == QString::number(endFrame - startFrame + 1),
          "Duration is not endFrame - startFrame + 1" << editBox->duration());
    CHECK(!document->dirty(), "switching Time/Frame dirtied the document");
    CHECK(int(grid->dialogueAt(0)->Start) == startMs && int(grid->dialogueAt(0)->End) == endMs,
          "switching Time/Frame modified the document");
    CHECK(startFrame != int(std::llround(startMs * 24.0 / 1000.0)),
          "the VFR fixture did not differ from the provider CFR mapping"
              << startFrame << startMs);

    auto *startField = namedObject(window, QStringLiteral("editBoxStartField"));
    auto *endField = namedObject(window, QStringLiteral("editBoxEndField"));
    auto *durationField = namedObject(window, QStringLiteral("editBoxDurationField"));
    auto *frameRadio = namedObject(window, QStringLiteral("editBoxFrameMode"));
    auto *timeRadio = namedObject(window, QStringLiteral("editBoxTimeMode"));
    CHECK(startField && endField && durationField && frameRadio && timeRadio,
          "the time controls are missing");
    CHECK(startField->property("text").toString() == QString::number(startFrame),
          "the Start field does not show the frame number");
    CHECK(frameRadio->property("checked").toBool(), "the Frame radio is not checked");
    CHECK(!timeRadio->property("checked").toBool(), "the Time radio stayed checked");

    // Frame input through the real QML field: Start 40.
    CHECK(focusItem(window, qobject_cast<QQuickItem *>(startField)),
          "the Start field did not take focus");
    CHECK(QMetaObject::invokeMethod(startField, "selectAll"),
          "the Start field does not support selectAll()");
    typeText(window, QStringLiteral("40"));
    settle();
    CHECK(int(grid->dialogueAt(0)->Start) == video->timeAtFrameMs(40, false),
          "editing the start frame did not convert through the timebase");
    CHECK(int(grid->dialogueAt(0)->End) == endMs, "moving Start moved End unnecessarily");
    CHECK(editBox->startTime() == QStringLiteral("40"), "Start did not show frame 40");
    CHECK(editBox->duration() == QString::number(endFrame - 40 + 1),
          "Duration did not follow the Start frame edit");
    CHECK(document->dirty(), "a frame edit did not dirty the document");
    undo->undo();
    settle();
    grid->selectSingle(0);
    settle();
    CHECK(int(grid->dialogueAt(0)->Start) == startMs && int(grid->dialogueAt(0)->End) == endMs,
          "one undo did not restore the frame edit");
    CHECK(editBox->startTime() == QString::number(startFrame),
          "the Start field did not return to its frame");

    editBox->setEndTime(QStringLiteral("200"));
    settle();
    // agi::Time's int conversion rounds to centiseconds; compare the formatted
    // value with the raw mapping like the original TimeEdit does.
    CHECK(QString::fromStdString(grid->dialogueAt(0)->End.GetAssFormatted())
              == assTime(video->timeAtFrameMs(200, true)),
          "editing the end frame did not use END semantics");
    CHECK(editBox->endTime() == QStringLiteral("200"), "End did not show frame 200");
    undo->undo();
    settle();
    grid->selectSingle(0);
    settle();
    CHECK(editBox->endTime() == QString::number(endFrame), "one undo did not restore End");

    editBox->setDuration(QStringLiteral("50"));
    settle();
    CHECK(QString::fromStdString(grid->dialogueAt(0)->End.GetAssFormatted())
              == assTime(video->timeAtFrameMs(startFrame + 49, true)),
          "a 50-frame duration did not end on startFrame + 49");
    CHECK(editBox->duration() == QStringLiteral("50"), "Duration did not show 50 frames");
    undo->undo();
    settle();
    grid->selectSingle(0);
    settle();
    CHECK(editBox->duration() == QString::number(endFrame - startFrame + 1),
          "one undo did not restore the duration");

    // Closing the video must drop back to Time mode and disable Frame.
    CHECK(editBox->byFrame(), "the edit box left Frame mode unexpectedly");
    video->closeVideo();
    settle();
    CHECK(!video->hasVideo(), "the video did not close");
    CHECK(!editBox->frameModeAvailable(), "frame mode stayed available without a timebase");
    CHECK(!editBox->byFrame(), "closing the video did not fall back to Time mode");
    CHECK(editBox->startTime() == assTime(int(grid->dialogueAt(0)->Start)),
          "the Start field did not return to an ASS timestamp");
    CHECK(!frameRadio->property("enabled").toBool(), "the Frame radio stayed enabled");

    // ---- Show Original ----------------------------------------------------
    grid->selectSingle(0);
    settle();
    const QString originalOne = lineText(grid, 0);
    CHECK(editBox->originalText() == originalOne,
          "the original text was not captured on line switch" << editBox->originalText());
    editBox->setShowOriginal(true);
    settle();
    CHECK(editBox->showOriginal(), "Show Original did not turn on");
    CHECK(config::opt && OPT_GET("Subtitle/Show Original")->GetBool(),
          "Show Original was not persisted to its original config key");

    auto *originalPane = qobject_cast<QQuickItem *>(
        namedObject(window, QStringLiteral("editBoxOriginalPane")));
    auto *originalArea = namedObject(window, QStringLiteral("editBoxOriginalText"));
    CHECK(originalPane && originalArea, "the Show Original pane is missing");
    CHECK(originalPane->isVisible() && originalPane->width() > 0 && originalPane->height() > 0,
          "the Show Original pane is not visible");
    CHECK(originalArea->property("text").toString() == originalOne,
          "the pane does not show the initial text");
    CHECK(originalArea->property("readOnly").toBool(), "the original pane is editable");

    editBox->setText(QStringLiteral("Translated One"));
    settle();
    CHECK(lineText(grid, 0) == QStringLiteral("Translated One"), "the body edit did not apply");
    CHECK(editBox->originalText() == originalOne,
          "editing the body changed the original reference" << editBox->originalText());
    CHECK(originalArea->property("text").toString() == originalOne,
          "the reference pane followed the body edit");

    // The reference is a normal read-only editor: select and copy it.
    CHECK(focusItem(window, qobject_cast<QQuickItem *>(originalArea)),
          "the reference pane did not take focus");
    CHECK(QMetaObject::invokeMethod(originalArea, "select",
                                    Q_ARG(int, 0), Q_ARG(int, originalOne.length())),
          "the reference pane does not support selection");
    QGuiApplication::clipboard()->clear();
    CHECK(QMetaObject::invokeMethod(originalArea, "copy"),
          "the reference pane does not support copy()");
    settle();
    CHECK(QGuiApplication::clipboard()->text() == originalOne,
          "copying the original text failed" << QGuiApplication::clipboard()->text());

    // Switching lines updates the reference; editing the new line does not.
    grid->selectSingle(1);
    settle();
    const QString originalTwo = lineText(grid, 1);
    CHECK(editBox->originalText() == originalTwo,
          "the reference did not follow the active line" << editBox->originalText());
    CHECK(originalArea->property("text").toString() == originalTwo,
          "the pane text did not follow the active line");
    editBox->setText(QStringLiteral("Translated Two"));
    settle();
    CHECK(editBox->originalText() == originalTwo,
          "editing the second line changed its reference");

    // Collapsing folds the pane away completely.
    editBox->setShowOriginal(false);
    settle();
    CHECK(!originalPane->isVisible(), "the reference pane did not collapse");
    CHECK(!editBox->showOriginal(), "Show Original did not turn off");
    CHECK(config::opt && !OPT_GET("Subtitle/Show Original")->GetBool(),
          "turning Show Original off did not update the config key");

    // ---- Edit Style and multi-selection indicators ------------------------
    grid->selectSingle(1);
    settle();
    const int titleIndex = styles->styleNames().indexOf(QStringLiteral("Title"));
    CHECK(titleIndex >= 0, "the Title style is missing");
    editBox->editActiveStyle();
    settle(120);
    CHECK(styles->currentIndex() == titleIndex,
          "Edit Style did not select the active line style" << styles->currentIndex());
    CHECK(styles->name() == QStringLiteral("Title"), "the style form shows the wrong style");

    QQuickWindow *stylesWindow = nullptr;
    for (auto *top : QGuiApplication::topLevelWindows()) {
        if (top->objectName() == QStringLiteral("automationStylesWindow") && top->isVisible()) {
            stylesWindow = qobject_cast<QQuickWindow *>(top);
            break;
        }
    }
    CHECK(stylesWindow, "the styles manager did not open");
    stylesWindow->close();
    settle();

    // Select rows 0 and 1 (Default vs Title, Alice vs Bob, fxA vs fxB).
    grid->selectSingle(0);
    settle();
    grid->selectRange(1);
    settle();
    CHECK(grid->selectionCount() == 2, "the multi-selection did not stick");
    CHECK(editBox->styleMixed(), "a differing Style was not detected");
    CHECK(editBox->actorMixed(), "a differing Actor was not detected");
    CHECK(editBox->effectMixed(), "a differing Effect was not detected");
    CHECK(editBox->marginLMixed() && editBox->marginRMixed() && editBox->marginVMixed(),
          "differing margins were not detected");

    auto *actorField = namedObject(window, QStringLiteral("editBoxActor"));
    auto *effectField = namedObject(window, QStringLiteral("editBoxEffect"));
    auto *styleMixedLabel = namedObject(window, QStringLiteral("editBoxStyleMixed"));
    CHECK(actorField && effectField && styleMixedLabel, "the mixed indicators are missing");
    CHECK(actorField->property("text").toString().isEmpty()
              && actorField->property("placeholderText").toString()
                     == QStringLiteral("<multiple>"),
          "the Actor field does not show the <multiple> placeholder");
    CHECK(effectField->property("text").toString().isEmpty()
              && effectField->property("placeholderText").toString()
                     == QStringLiteral("<multiple>"),
          "the Effect field does not show the <multiple> placeholder");
    CHECK(styleMixedLabel->property("visible").toBool(),
          "the Style <multiple> label is not visible");

    editBox->setStyle(QStringLiteral("Title"));
    settle();
    editBox->setActor(QStringLiteral("Carol"));
    settle();
    CHECK(lineStyle(grid, 0) == QStringLiteral("Title")
              && lineStyle(grid, 1) == QStringLiteral("Title"),
          "the batch Style write did not reach both rows");
    CHECK(lineActor(grid, 0) == QStringLiteral("Carol")
              && lineActor(grid, 1) == QStringLiteral("Carol"),
          "the batch Actor write did not reach both rows");
    CHECK(!editBox->styleMixed() && !editBox->actorMixed(),
          "the mixed indicators did not clear after the batch write");

    undo->undo();
    settle();
    undo->undo();
    settle();
    grid->selectSingle(0);
    settle();
    CHECK(lineStyle(grid, 0) == QStringLiteral("Default"), "one undo did not restore the Style");
    CHECK(lineActor(grid, 0) == QStringLiteral("Alice"), "one undo did not restore the Actor");
    CHECK(lineStyle(grid, 1) == QStringLiteral("Title"), "the second line's Style was not restored");

    // Batch Start / End / Duration / Text across multi-selection (time mode)
    // and single-step Undo.
    const QString row0StartOrig = grid->data(grid->index(0, 0), SubtitleGridModel::StartTimeRole).toString();
    const QString row0EndOrig = grid->data(grid->index(0, 0), SubtitleGridModel::EndTimeRole).toString();
    const QString row1StartOrig = grid->data(grid->index(1, 0), SubtitleGridModel::StartTimeRole).toString();
    const QString row1EndOrig = grid->data(grid->index(1, 0), SubtitleGridModel::EndTimeRole).toString();
    const QString row2StartOrig = grid->data(grid->index(2, 0), SubtitleGridModel::StartTimeRole).toString();
    const QString row0TextOrig = grid->data(grid->index(0, 0), SubtitleGridModel::TextRole).toString();
    const QString row1TextOrig = grid->data(grid->index(1, 0), SubtitleGridModel::TextRole).toString();
    const QString row2TextOrig = grid->data(grid->index(2, 0), SubtitleGridModel::TextRole).toString();

    auto selectZeroAndOne = [&] {
        grid->selectSingle(0);
        settle();
        grid->selectRange(1);
        settle();
    };

    selectZeroAndOne();
    editBox->setStartTime(QStringLiteral("0:00:01.20"));
    settle();
    CHECK(grid->data(grid->index(0, 0), SubtitleGridModel::StartTimeRole).toString()
                  == QStringLiteral("0:00:01.20")
              && grid->data(grid->index(1, 0), SubtitleGridModel::StartTimeRole).toString()
                     == QStringLiteral("0:00:01.20")
              && grid->data(grid->index(2, 0), SubtitleGridModel::StartTimeRole).toString()
                     == row2StartOrig,
          "batch Start time edit did not update selected rows only");
    undo->undo();
    settle();
    CHECK(grid->data(grid->index(0, 0), SubtitleGridModel::StartTimeRole).toString() == row0StartOrig
              && grid->data(grid->index(1, 0), SubtitleGridModel::StartTimeRole).toString()
                     == row1StartOrig,
          "one undo did not restore batch Start time edit");

    selectZeroAndOne();
    editBox->setEndTime(QStringLiteral("0:00:08.00"));
    settle();
    CHECK(grid->data(grid->index(0, 0), SubtitleGridModel::EndTimeRole).toString()
                  == QStringLiteral("0:00:08.00")
              && grid->data(grid->index(1, 0), SubtitleGridModel::EndTimeRole).toString()
                     == QStringLiteral("0:00:08.00"),
          "batch End time edit did not update both selected rows");
    undo->undo();
    settle();
    CHECK(grid->data(grid->index(0, 0), SubtitleGridModel::EndTimeRole).toString() == row0EndOrig
              && grid->data(grid->index(1, 0), SubtitleGridModel::EndTimeRole).toString()
                     == row1EndOrig,
          "one undo did not restore batch End time edit");

    selectZeroAndOne();
    editBox->setDuration(QStringLiteral("0:00:02.00"));
    settle();
    CHECK(int(grid->dialogueAt(0)->End) == int(grid->dialogueAt(0)->Start) + 2000
              && int(grid->dialogueAt(1)->End) == int(grid->dialogueAt(1)->Start) + 2000,
          "batch Duration edit did not update each selected row relative to its Start");
    undo->undo();
    settle();
    CHECK(grid->data(grid->index(0, 0), SubtitleGridModel::EndTimeRole).toString() == row0EndOrig
              && grid->data(grid->index(1, 0), SubtitleGridModel::EndTimeRole).toString()
                     == row1EndOrig,
          "one undo did not restore batch Duration edit");

    selectZeroAndOne();
    editBox->setText(QStringLiteral("batch text"));
    settle();
    CHECK(grid->data(grid->index(0, 0), SubtitleGridModel::TextRole).toString()
                  == QStringLiteral("batch text")
              && grid->data(grid->index(1, 0), SubtitleGridModel::TextRole).toString()
                     == QStringLiteral("batch text")
              && grid->data(grid->index(2, 0), SubtitleGridModel::TextRole).toString()
                     == row2TextOrig,
          "batch Text edit did not update selected rows only");
    undo->undo();
    settle();
    CHECK(grid->data(grid->index(0, 0), SubtitleGridModel::TextRole).toString() == row0TextOrig
              && grid->data(grid->index(1, 0), SubtitleGridModel::TextRole).toString()
                     == row1TextOrig,
          "one undo did not restore batch Text edit");

    // ---- Layout and screenshots (Show Original + Frame + margins) ---------
    CHECK(video->openDummyVideo(640, 360, 24.0, kFrameCount), "cannot reopen the dummy video");
    settle();
    CHECK(video->loadTimecodesFile(timecodesPath), "cannot reload the VFR timecodes");
    settle();

    // Pasting multi-line plain text must default End = 0 (frame -1) like wx.
    if (auto *clipboard = QGuiApplication::clipboard()) {
        const int beforeCount = grid->lineCount();
        grid->selectSingle(0);
        settle();
        clipboard->setText(QStringLiteral("plain first\nplain second"));
        grid->pasteRows();
        settle();
        CHECK(grid->lineCount() == beforeCount + 2, "pasteRows did not insert two plain text lines");
        CHECK(int(grid->dialogueAt(1)->Start) == 0 && int(grid->dialogueAt(1)->End) == 0
                  && int(grid->dialogueAt(2)->Start) == 0 && int(grid->dialogueAt(2)->End) == 0,
              "pasted plain text lines must default to Start=0 and End=0");
        editBox->setByFrame(true);
        settle();
        CHECK(editBox->startTime() == QStringLiteral("0")
                  && editBox->endTime() == QStringLiteral("-1")
                  && editBox->duration() == QStringLiteral("0"),
              "pasted plain text line did not show end frame -1 in frame mode");
        editBox->setByFrame(false);
        undo->undo();
        settle();
        CHECK(grid->lineCount() == beforeCount, "undo did not restore line count after pasteRows");
    }
    // Show a real translation reference: the reference pane keeps the line as
    // it was when selected, while the body shows the translation.
    grid->selectSingle(2);
    settle();
    editBox->setText(QStringLiteral("Translated Three"));
    settle();
    editBox->setMarginL(120);
    editBox->setMarginR(80);
    editBox->setMarginV(40);
    editBox->setShowOriginal(true);
    CHECK(editBox->frameModeAvailable(), "frame mode is unavailable for the screenshot");
    editBox->setByFrame(true);
    settle(160);

    auto *editRoot = qobject_cast<QQuickItem *>(
        visualItem(window->contentItem(), QStringLiteral("editBox")));
    auto *textAreaItem = qobject_cast<QQuickItem *>(
        namedObject(window, QStringLiteral("editBoxTextArea")));
    auto *showOriginalCheck = qobject_cast<QQuickItem *>(
        namedObject(window, QStringLiteral("editBoxShowOriginal")));
    CHECK(editRoot && textAreaItem && showOriginalCheck, "the edit box items are missing");
    // Programmatic VM edits (as opposed to typing in the TextArea) only update
    // QML through the edit box's reload path.
    CHECK(QMetaObject::invokeMethod(editRoot, "loadSelection"),
          "the edit box does not expose loadSelection()");
    settle(60);
    CHECK(editRoot->height() >= 150, "the edit box became too short" << editRoot->height());
    CHECK(textAreaItem->height() >= 40, "the body editor is clipped" << textAreaItem->height());
    CHECK(insideEditBox(qobject_cast<QQuickItem *>(marginLField), editRoot),
          "the L margin field is clipped");
    CHECK(insideEditBox(qobject_cast<QQuickItem *>(marginVField), editRoot),
          "the V margin field is clipped");
    CHECK(insideEditBox(showOriginalCheck, editRoot),
          "the Show Original checkbox is clipped");
    CHECK(insideEditBox(qobject_cast<QQuickItem *>(frameRadio), editRoot),
          "the Frame radio is clipped");
    CHECK(insideEditBox(originalPane, editRoot), "the reference pane is clipped");

    const auto shots = qEnvironmentVariable("AEGISUB_STAGE21_SCREENSHOTS");
    if (!shots.isEmpty()) {
        CHECK(QDir().mkpath(shots), "cannot create the screenshot directory");
        for (bool dark : {true, false}) {
            theme->setDarkMode(dark);
            settle(120);
            const QString suffix = dark ? QStringLiteral("-dark.png")
                                        : QStringLiteral("-light.png");
            saveScreenshot(window, shots, QStringLiteral("stage21-editbox") + suffix);
        }
        theme->setDarkMode(true);
    }

    qInfo() << "Stage 21 integration test passed";
    return 0;
}
