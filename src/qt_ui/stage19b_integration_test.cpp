// Stage 19B integration test: karaoke split/join draft, UTF-8-safe character
// splitting, karaoke boundary timing, syllable audition and the Audio hotkeys.
// It runs against the real QML window, the real view models and the original
// wx-free AssKaraoke parser compiled into ass_qt_core.
#include "../ass_dialogue.h"

#include "viewmodels/audio_vm.h"
#include "viewmodels/document_vm.h"
#include "viewmodels/karaoke_vm.h"
#include "viewmodels/subtitle_grid_model.h"
#include "viewmodels/theme_vm.h"
#include "viewmodels/undo_manager.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>
#include <QVariantList>
#include <QVariantMap>

#include <algorithm>
#include <cmath>

namespace {

#define CHECK(condition, message) do { \
    if (!(condition)) { \
        qCritical() << "Stage 19B:" << __LINE__ << message; \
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
Dialogue: 0,0:00:01.00,0:00:05.00,Default,,0,0,0,,{\c&H00FFFF&}你好世界 测试
Dialogue: 0,0:00:05.50,0:00:09.50,Default,,0,0,0,,{\k10}ka{\k20}ra{\k30}oke
Dialogue: 0,0:00:02.00,0:00:04.00,Default,,0,0,0,,{\k10}ab{\k0}cd{\k10}ef
Dialogue: 0,0:00:02.00,0:00:04.00,Default,,0,0,0,,@COMBINING@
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

void settle(int ms = 30) {
    QCoreApplication::processEvents();
    QTest::qWait(ms);
    QCoreApplication::processEvents();
}

bool writeAll(const QString &path, const QByteArray &data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size();
}

QString lineText(SubtitleGridModel *grid, int row) {
    auto *line = grid->dialogueAt(row);
    return line ? QString::fromStdString(line->Text) : QString();
}

QString syllableText(const QVariantList &syllables, int index) {
    if (index < 0 || index >= syllables.size())
        return {};
    return syllables.at(index).toMap().value(QStringLiteral("text")).toString();
}

int syllableStart(const QVariantList &syllables, int index) {
    if (index < 0 || index >= syllables.size())
        return -1;
    return syllables.at(index).toMap().value(QStringLiteral("startMs")).toInt();
}

bool validUtf8(const QString &text) {
    if (text.contains(QChar::ReplacementCharacter))
        return false;
    const QByteArray bytes = text.toUtf8();
    return QString::fromUtf8(bytes) == text;
}

bool focusWindow(QQuickWindow *window) {
    window->requestActivate();
    return QTest::qWaitFor([&] { return window->isActive(); }, 3000);
}

QPoint waveformPoint(QQuickItem *waveform, int ms, AudioViewModel *audio) {
    const double zoom = std::max(1.0, audio->zoomPxPerSec());
    const double x = (ms - audio->viewStartMs()) * zoom / 1000.0;
    const QPointF scene = waveform->mapToScene(
        QPointF(x, waveform->height() * 0.65));
    return scene.toPoint();
}

} // namespace

int runStage19BIntegrationTest(QQmlApplicationEngine &engine) {
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    CHECK(window, "no main window");
    auto *audio = vm<AudioViewModel>(engine, "audioVM");
    auto *karaoke = vm<KaraokeViewModel>(engine, "karaokeVM");
    auto *grid = vm<SubtitleGridModel>(engine, "gridModel");
    auto *undo = vm<UndoManager>(engine, "undoVM");
    auto *document = vm<DocumentViewModel>(engine, "documentVM");
    auto *theme = vm<ThemeViewModel>(engine, "themeVM");
    CHECK(audio && karaoke && grid && undo && document && theme, "missing view model");

    // ---- Fixtures ------------------------------------------------------
    QTemporaryDir temp;
    CHECK(temp.isValid(), "cannot create the temporary directory");
    QByteArray fixture(kAssFixture);
    const QByteArray combiningLine = QByteArray("{\\k10}e") +
        QByteArray::fromHex("cc81") + QByteArray::fromHex("e4bda0");
    fixture.replace("@COMBINING@", combiningLine);
    const QString assPath = temp.path() + QStringLiteral("/stage19b.ass");
    CHECK(writeAll(assPath, fixture), "cannot write the ASS fixture");

    CHECK(document->openLocalPath(assPath), "cannot open the ASS fixture: "
                                            << document->lastError());
    settle();
    CHECK(grid->lineCount() == 4, "unexpected line count" << grid->lineCount());
    CHECK(audio->openDummyAudio(), "cannot open the dummy audio");
    settle();
    CHECK(audio->hasAudio() && audio->durationMs() == 10000, "dummy audio not open");

    const QString line0Original = lineText(grid, 0);
    const QString line1Original = lineText(grid, 1);
    const QString combiningPlain = QString::fromUtf8("e\xCC\x81\xE4\xBD\xA0");

    // ---- UTF-8 split, override preservation and single undo -------------
    grid->selectSingle(0);
    settle();
    karaoke->setKaraokeMode(true);
    settle();
    CHECK(karaoke->karaokeMode(), "karaoke mode did not turn on");
    CHECK(karaoke->syllableCount() == 2,
          "the space pre-split did not produce two syllables" << karaoke->syllableCount());
    CHECK(karaoke->hasPendingSplit(), "the automatic pre-split is not pending");
    CHECK(!document->dirty(), "entering karaoke mode marked the document dirty");
    CHECK(lineText(grid, 0) == line0Original, "entering karaoke mode changed the line");

    auto syllables = karaoke->syllables();
    CHECK(syllableText(syllables, 0) == QString::fromUtf8("你好世界 "),
          "unexpected first pre-split syllable" << syllableText(syllables, 0));
    CHECK(syllableText(syllables, 1) == QString::fromUtf8("测试"),
          "unexpected second pre-split syllable" << syllableText(syllables, 1));

    CHECK(karaoke->splitSyllableAtChar(0, 2),
          "splitting the Chinese syllable failed");
    syllables = karaoke->syllables();
    CHECK(karaoke->syllableCount() == 3, "unexpected syllable count after split");
    CHECK(syllableText(syllables, 0) == QString::fromUtf8("你好"),
          "UTF-8 split cut the Chinese text incorrectly" << syllableText(syllables, 0));
    CHECK(syllableText(syllables, 1) == QString::fromUtf8("世界 "),
          "UTF-8 split placed the remainder incorrectly" << syllableText(syllables, 1));
    CHECK(lineText(grid, 0) == line0Original, "the split draft wrote to the document");
    CHECK(!document->dirty(), "the split draft marked the document dirty");

    CHECK(karaoke->acceptSplit(), "accepting the split failed");
    settle();
    const QString accepted = lineText(grid, 0);
    CHECK(accepted.contains(QStringLiteral("{\\c&H00FFFF&}")),
          "the non-karaoke override tag was not preserved" << accepted);
    CHECK(accepted.contains(QStringLiteral("\\k")), "no \\k tags were written" << accepted);
    CHECK(document->dirty(), "accepting the split did not mark the document dirty");
    CHECK(undo->canUndo(), "accepting the split did not create an undo step");
    undo->undo();
    settle();
    CHECK(lineText(grid, 0) == line0Original, "one undo did not restore the original line");
    CHECK(!document->dirty(), "undo did not return to the clean state");

    // ---- Cancel discards the draft without dirtying the document --------
    karaoke->splitSyllableAtChar(0, 1);
    CHECK(!document->dirty(), "splitting marked the document dirty");
    CHECK(karaoke->cancelSplit(), "cancelling the split failed");
    settle();
    CHECK(karaoke->syllableCount() == 2,
          "cancel did not restore the pre-split draft" << karaoke->syllableCount());
    CHECK(lineText(grid, 0) == line0Original, "cancel changed the line text");
    CHECK(!document->dirty(), "cancel marked the document dirty");

    // ---- UTF-16 index inside a base + combining-mark cluster ------------
    grid->selectSingle(3);
    settle();
    CHECK(karaoke->syllableCount() == 1, "unexpected combining-mark line parse");
    CHECK(karaoke->splitSyllableAtChar(0, 1), "splitting the combining cluster failed");
    syllables = karaoke->syllables();
    CHECK(karaoke->syllableCount() == 2, "combining split produced no split");
    const QString before = syllableText(syllables, 0);
    const QString after = syllableText(syllables, 1);
    CHECK(before + after == combiningPlain,
          "combining split changed the text" << before << after);
    CHECK(before.isEmpty() || before.endsWith(QChar(0x0301)),
          "split landed inside the base + combining-mark cluster" << before);
    CHECK(validUtf8(before) && validUtf8(after), "split produced invalid UTF-8");
    karaoke->cancelSplit();
    settle();

    // ---- Tag type switches commit immediately ---------------------------
    grid->selectSingle(1);
    settle();
    CHECK(karaoke->tagType() == 0, "unexpected initial karaoke tag" << karaoke->tagType());
    CHECK(karaoke->syllableCount() == 3, "unexpected tag fixture syllable count");
    karaoke->setTagType(1);
    settle();
    QString tagged = lineText(grid, 1);
    CHECK(tagged.contains(QStringLiteral("\\kf")), "\\kf tag was not written" << tagged);
    CHECK(document->dirty(), "tag switch did not mark the document dirty");
    undo->undo();
    settle();
    CHECK(lineText(grid, 1) == line1Original, "one undo did not restore the \\k line");
    karaoke->setTagType(2);
    settle();
    tagged = lineText(grid, 1);
    CHECK(tagged.contains(QStringLiteral("\\ko")), "\\ko tag was not written" << tagged);
    undo->undo();
    settle();
    CHECK(lineText(grid, 1) == line1Original, "one undo did not restore the tag switch");

    // ---- Boundary timing: 10 ms rounding, clamping, following shift -----
    grid->selectSingle(1);
    settle();
    CHECK(karaoke->syllableCount() == 3, "karaoke line not parsed");
    QVariantList parsed = karaoke->syllables();
    CHECK(syllableStart(parsed, 0) == 5500 && syllableStart(parsed, 1) == 5600 &&
              syllableStart(parsed, 2) == 5800,
          "unexpected parsed karaoke times"
              << syllableStart(parsed, 0) << syllableStart(parsed, 1)
              << syllableStart(parsed, 2));

    CHECK(karaoke->moveBoundary(0, 5623, false), "boundary preview failed");
    parsed = karaoke->syllables();
    CHECK(syllableStart(parsed, 1) == 5620,
          "boundary was not rounded to 10 ms" << syllableStart(parsed, 1));
    CHECK(karaoke->hasPendingTiming(), "boundary preview is not pending");
    CHECK(!document->dirty(), "boundary preview wrote to the document");

    // Moving past the next boundary must clamp instead of crossing it.
    CHECK(karaoke->moveBoundary(0, 9000, false), "crossing clamp failed");
    parsed = karaoke->syllables();
    CHECK(syllableStart(parsed, 1) == 5800 && syllableStart(parsed, 2) == 5800,
          "boundary crossed into the following syllable"
              << syllableStart(parsed, 1) << syllableStart(parsed, 2));
    CHECK(!karaoke->moveBoundary(1, 5700, false),
          "a zero-length syllable boundary moved unexpectedly");
    CHECK(karaoke->cancelSplit(), "timing draft cancel failed");
    settle();

    CHECK(karaoke->moveBoundary(0, 5650, true), "Ctrl-style following move failed");
    parsed = karaoke->syllables();
    CHECK(syllableStart(parsed, 1) == 5650 && syllableStart(parsed, 2) == 5850,
          "following boundaries did not shift together"
              << syllableStart(parsed, 1) << syllableStart(parsed, 2));
    CHECK(karaoke->commitTiming(), "timing commit failed");
    settle();
    tagged = lineText(grid, 1);
    CHECK(tagged.contains(QStringLiteral("\\k15")) &&
              tagged.contains(QStringLiteral("\\k20")) &&
              tagged.contains(QStringLiteral("\\k365")),
          "committed karaoke timing is wrong" << tagged);
    CHECK(undo->canUndo(), "timing commit did not create an undo step");
    undo->undo();
    settle();
    CHECK(lineText(grid, 1) == line1Original, "one undo did not restore the timing");

    // ---- Zero-length syllable safety ------------------------------------
    grid->selectSingle(2);
    settle();
    CHECK(karaoke->syllableCount() == 3, "unexpected zero-length fixture parse");
    parsed = karaoke->syllables();
    CHECK(syllableStart(parsed, 0) == 2000 && syllableStart(parsed, 1) == 2100 &&
              syllableStart(parsed, 2) == 2100,
          "zero-length fixture times are wrong"
              << syllableStart(parsed, 0) << syllableStart(parsed, 1)
              << syllableStart(parsed, 2));
    CHECK(!karaoke->moveBoundary(0, 2200, false),
          "zero-length boundary moved instead of clamping");
    CHECK(karaoke->splitSyllableAtChar(1, 1), "zero-length syllable split failed");
    CHECK(!karaoke->moveBoundary(1, 2500, true), "zero-length split boundary moved");
    CHECK(karaoke->joinSyllable(1), "zero-length join failed");
    karaoke->cancelSplit();
    settle();

    // ---- Waveform boundary drag: no keyframe snapping -------------------
    grid->selectSingle(1);
    settle();
    audio->setKeyframeTimesMs({5600, 8000});
    audio->setSnapToKeyframes(true);
    auto *waveform = visualItem(window->contentItem(), QStringLiteral("audioWaveform"));
    CHECK(waveform, "audioWaveform item missing");
    CHECK(focusWindow(window), "the main window did not activate");

    const QPoint boundaryPoint = waveformPoint(waveform, 5600, audio);
    const QPoint dragPoint = waveformPoint(waveform, 5640, audio);
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, boundaryPoint);
    QTest::mouseMove(window, dragPoint, 30);
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, dragPoint);
    settle(60);
    parsed = karaoke->syllables();
    CHECK(syllableStart(parsed, 1) == 5640,
          "syllable boundary snapped to the keyframe or missed the drag"
              << syllableStart(parsed, 1));
    CHECK(lineText(grid, 1) != line1Original,
          "the waveform drag did not commit the timing");
    CHECK(undo->canUndo(), "the waveform drag did not create an undo step");
    undo->undo();
    settle();
    CHECK(lineText(grid, 1) == line1Original, "one undo did not restore the waveform drag");

    // ---- Right-click audition and Audio-context hotkeys -----------------
    grid->selectSingle(1);
    settle();
    const QPoint auditionPoint = waveformPoint(waveform, 5700, audio);
    QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier, auditionPoint);
    settle(40);
    CHECK(karaoke->activeSyllableIndex() == 1,
          "right click did not select the syllable under the cursor"
              << karaoke->activeSyllableIndex());
    CHECK(audio->isPlaying(), "right click did not start syllable playback");
    audio->stop();
    settle();

    QTest::keyClick(window, Qt::Key_Right);
    settle(40);
    CHECK(karaoke->activeSyllableIndex() == 2, "Right did not select the next syllable");
    CHECK(audio->isPlaying(), "Right did not audition the next syllable");
    QTest::keyClick(window, Qt::Key_Left);
    settle(40);
    CHECK(karaoke->activeSyllableIndex() == 1, "Left did not select the previous syllable");
    CHECK(audio->isPlaying(), "Left did not audition the previous syllable");
    QTest::keyClick(window, Qt::Key_S);
    settle(40);
    CHECK(audio->isPlaying(), "S did not play the current syllable");
    QTest::keyClick(window, Qt::Key_R);
    settle(40);
    CHECK(audio->isPlaying(), "R did not play the whole line");
    audio->stop();
    settle();

    CHECK(karaoke->moveBoundary(0, 5650, true), "timing draft for the Enter hotkey failed");
    QTest::keyClick(window, Qt::Key_Return);
    settle(50);
    CHECK(lineText(grid, 1) != line1Original, "Enter did not commit the karaoke timing");
    undo->undo();
    settle();
    CHECK(lineText(grid, 1) == line1Original, "one undo did not restore the Enter commit");

    // ---- Leaving karaoke restores normal timing and keyframe snapping ---
    karaoke->setKaraokeMode(false);
    settle();
    CHECK(!karaoke->karaokeMode(), "karaoke mode did not turn off");
    grid->selectSingle(0);
    settle();
    audio->setKeyframeTimesMs({2000, 4000});
    audio->setSnapToKeyframes(true);
    audio->commitLineTiming(1990, 5000);
    settle(60);
    const QPoint normalStart = waveformPoint(waveform, 1990, audio);
    const QPoint normalEnd = waveformPoint(waveform, 2005, audio);
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, normalStart);
    QTest::mouseMove(window, normalEnd, 30);
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, normalEnd);
    settle(60);
    CHECK(grid->data(grid->index(0, 0), SubtitleGridModel::StartTimeRole).toString() ==
              QStringLiteral("0:00:02.00"),
          "normal keyframe snapping did not work after leaving karaoke mode"
              << grid->data(grid->index(0, 0), SubtitleGridModel::StartTimeRole).toString());
    undo->undo();
    settle();

    // ---- Screenshots ----------------------------------------------------
    const auto shots = qEnvironmentVariable("AEGISUB_STAGE19B_SCREENSHOTS");
    if (!shots.isEmpty()) {
        CHECK(QDir().mkpath(shots), "cannot create the screenshot directory");
        grid->selectSingle(1);
        settle();
        karaoke->setKaraokeMode(true);
        settle();
        karaoke->selectSyllable(1);
        audio->centerOnActiveLine();
        settle(150);
        theme->setDarkMode(true);
        settle(150);
        const QImage dark = window->grabWindow();
        CHECK(!dark.isNull(), "dark screenshot grab failed");
        CHECK(dark.save(QDir(shots).filePath(QStringLiteral("stage19b-dark.png"))),
              "cannot save the dark screenshot");
        theme->setDarkMode(false);
        settle(150);
        const QImage light = window->grabWindow();
        CHECK(!light.isNull(), "light screenshot grab failed");
        CHECK(light.save(QDir(shots).filePath(QStringLiteral("stage19b-light.png"))),
              "cannot save the light screenshot");
        theme->setDarkMode(true);
    }

    qInfo() << "Stage 19B integration test passed";
    return 0;
}
