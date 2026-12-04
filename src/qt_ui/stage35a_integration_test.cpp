#include "../ass_dialogue.h"
#include "../options.h"

#include "viewmodels/audio_vm.h"
#include "viewmodels/document_vm.h"
#include "viewmodels/edit_box_vm.h"
#include "viewmodels/hotkey_vm.h"
#include "viewmodels/preferences_vm.h"
#include "viewmodels/subtitle_grid_model.h"
#include "viewmodels/theme_vm.h"
#include "viewmodels/translation_service.h"
#include "viewmodels/undo_manager.h"
#include "viewmodels/video_vm.h"
#include "stage17a_attachments_test.h"

#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QImage>
#include <QMimeData>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QUrl>
#include <QtEndian>
#include <QtTest/QTest>

#include <cmath>

namespace {
using namespace stage17a_attachments_test;

#define CHECK(condition, message) do { if (!(condition)) { \
    qCritical() << "Stage 35A:" << __LINE__ << message; return 1; \
} } while (false)

void settle(int ms = 50) {
    QCoreApplication::processEvents();
    QTest::qWait(ms);
    QCoreApplication::processEvents();
}

bool insideItem(QQuickItem *child, QQuickItem *parent) {
    if (!child || !parent || !child->isVisible() || child->width() <= 0 || child->height() <= 0)
        return false;
    const QPointF tl = child->mapToItem(parent, QPointF(0, 0));
    return tl.x() >= -1.0 && tl.y() >= -1.0
        && tl.x() + child->width() <= parent->width() + 1.0
        && tl.y() + child->height() <= parent->height() + 1.0;
}

double luminance(const QColor &color) {
    const auto linear = [](double channel) {
        return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF()) + 0.0722 * linear(color.blueF());
}

double contrastRatio(const QColor &a, const QColor &b) {
    const double first = luminance(a), second = luminance(b);
    return (qMax(first, second) + 0.05) / (qMin(first, second) + 0.05);
}

QByteArray buildMinimalWav(int sampleRate = 8000, int sampleCount = 1600) {
    const int dataBytes = sampleCount * 2;
    QByteArray wav;
    wav.reserve(44 + dataBytes);
    auto appendU32 = [&](quint32 v) {
        char buf[4];
        qToLittleEndian(v, buf);
        wav.append(buf, 4);
    };
    auto appendU16 = [&](quint16 v) {
        char buf[2];
        qToLittleEndian(v, buf);
        wav.append(buf, 2);
    };
    wav.append("RIFF", 4);
    appendU32(quint32(36 + dataBytes));
    wav.append("WAVE", 4);
    wav.append("fmt ", 4);
    appendU32(16);
    appendU16(1); // PCM
    appendU16(1); // mono
    appendU32(quint32(sampleRate));
    appendU32(quint32(sampleRate * 2));
    appendU16(2);
    appendU16(16);
    wav.append("data", 4);
    appendU32(quint32(dataBytes));
    wav.append(QByteArray(dataBytes, '\0'));
    return wav;
}

QByteArray buildMinimalY4m(int width = 32, int height = 32, int frames = 4) {
    QByteArray data = QStringLiteral("YUV4MPEG2 W%1 H%2 F24:1 Ip C420\n")
                          .arg(width).arg(height).toLatin1();
    const int frameBytes = width * height + 2 * ((width / 2) * (height / 2));
    const QByteArray payload(frameBytes, '\x80');
    for (int i = 0; i < frames; ++i) {
        data.append("FRAME\n");
        data.append(payload);
    }
    return data;
}

bool focusItem(QQuickWindow *window, QQuickItem *item) {
    window->requestActivate();
    if (!item)
        return false;
    item->forceActiveFocus();
    return QTest::qWaitFor([&] { return item->hasActiveFocus(); }, 3000);
}

bool saveShot(QQuickWindow *window, const QString &dir, const QString &name) {
    if (dir.isEmpty() || !window)
        return true;
    const QImage img = window->grabWindow();
    return !img.isNull() && img.save(QDir(dir).filePath(name));
}

} // namespace

int runStage35AIntegrationTest(QQmlApplicationEngine &engine) {
    auto *ctx = engine.rootContext();
    const auto vm = [&](const char *name) { return object(ctx->contextProperty(QLatin1String(name))); };
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    auto *prefs = qobject_cast<PreferencesViewModel *>(vm("preferencesVM"));
    auto *hotkeys = qobject_cast<HotkeyViewModel *>(vm("hotkeyVM"));
    auto *i18n = qobject_cast<TranslationService *>(vm("i18n"));
    auto *theme = qobject_cast<ThemeViewModel *>(vm("themeVM"));
    auto *document = qobject_cast<DocumentViewModel *>(vm("documentVM"));
    auto *grid = qobject_cast<SubtitleGridModel *>(vm("gridModel"));
    auto *editBoxVM = qobject_cast<EditBoxViewModel *>(vm("editBoxVM"));
    auto *undo = qobject_cast<UndoManager *>(vm("undoVM"));
    auto *video = qobject_cast<VideoViewModel *>(vm("videoVM"));
    auto *audio = qobject_cast<AudioViewModel *>(vm("audioVM"));
    CHECK(window && prefs && hotkeys && i18n && theme && document && grid && editBoxVM && undo && video && audio,
          "missing VMs or main window");
    CHECK(prefs->setOption(QStringLiteral("App/Auto/Load Linked Files"), 0), "cannot disable linked-file prompt");

    window->resize(1000, 700);
    window->show();
    window->requestActivate();
    settle(80);

    // -------------------------------------------------------------------------
    // 1. CLI multi-file parsing & DropArea multi-file / Unicode / Dirty Guard
    // -------------------------------------------------------------------------
    QTemporaryDir tempDir;
    CHECK(tempDir.isValid(), "cannot create temp dir");
    const QString unicodeDir = tempDir.filePath(QStringLiteral("测试目录_Stage35A"));
    CHECK(QDir().mkpath(unicodeDir), "cannot create Unicode test dir");

    const QString assPath = QDir(unicodeDir).filePath(QStringLiteral("ep01_中文字幕.ass"));
    const QString srtPath = QDir(unicodeDir).filePath(QStringLiteral("ep02_外挂字幕.srt"));
    const QString y4mPath = QDir(unicodeDir).filePath(QStringLiteral("ep01_测试视频.y4m"));
    const QString wavPath = QDir(unicodeDir).filePath(QStringLiteral("ep01_测试音频.wav"));
    const QString tcPath = QDir(unicodeDir).filePath(QStringLiteral("timecodes.txt"));
    const QString kfPath = QDir(unicodeDir).filePath(QStringLiteral("keyframes.txt"));
    const QString unknownPath = QDir(unicodeDir).filePath(QStringLiteral("notes.xyz"));

    const QByteArray assContent =
        "[Script Info]\n"
        "ScriptType: v4.00+\n"
        "PlayResX: 640\n"
        "PlayResY: 360\n\n"
        "[V4+ Styles]\n"
        "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
        "Style: Default,Arial,24,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,10,10,10,1\n\n"
        "[Events]\n"
        "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
        "Dialogue: 0,0:00:00.00,0:00:01.00,Default,,0,0,0,,Hello\n"
        "Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,red blue\n"
        "Dialogue: 0,0:00:02.00,0:00:03.00,Default,,0,0,0,,blue\n";
    CHECK(writeBytes(assPath, assContent), "cannot write ASS fixture");
    CHECK(writeBytes(srtPath, "1\n00:00:00,500 --> 00:00:01,500\nSRT line one\n\n2\n00:00:02,000 --> 00:00:03,000\nSRT line two\n"),
          "cannot write SRT fixture");
    CHECK(writeBytes(y4mPath, buildMinimalY4m()), "cannot write Y4M fixture");
    CHECK(writeBytes(wavPath, buildMinimalWav()), "cannot write WAV fixture");
    CHECK(writeBytes(tcPath, "# timecode format v2\n0\n40\n80\n120\n"), "cannot write timecodes fixture");
    CHECK(writeBytes(kfPath, "# keyframe format v1\nfps 0\n0\n2\n"), "cannot write keyframes fixture");
    CHECK(writeBytes(unknownPath, "arbitrary unknown bytes"), "cannot write unknown fixture");

    {
        const auto cli1 = DocumentViewModel::parseCommandLineFiles(
            {QStringLiteral("aegisub-qt"), assPath, y4mPath});
        CHECK(cli1.value(QStringLiteral("subtitle")).toString() == QFileInfo(assPath).absoluteFilePath()
                  && cli1.value(QStringLiteral("video")).toString() == QFileInfo(y4mPath).absoluteFilePath(),
              "CLI failed to classify [ass, video]:" << cli1);

        const auto cli2 = DocumentViewModel::parseCommandLineFiles(
            {QStringLiteral("aegisub-qt"), y4mPath, srtPath, wavPath, tcPath, kfPath});
        CHECK(cli2.value(QStringLiteral("subtitle")).toString() == QFileInfo(srtPath).absoluteFilePath()
                  && cli2.value(QStringLiteral("video")).toString() == QFileInfo(y4mPath).absoluteFilePath()
                  && cli2.value(QStringLiteral("audio")).toString() == QFileInfo(wavPath).absoluteFilePath()
                  && cli2.value(QStringLiteral("timecodes")).toString() == QFileInfo(tcPath).absoluteFilePath()
                  && cli2.value(QStringLiteral("keyframes")).toString() == QFileInfo(kfPath).absoluteFilePath(),
              "CLI failed multi-file reverse order classification:" << cli2);

        const auto cli3 = DocumentViewModel::parseCommandLineFiles(
            {QStringLiteral("aegisub-qt"), unknownPath, assPath,
             QStringLiteral("--video"), QStringLiteral("override.mkv"),
             QStringLiteral("--audio"), QStringLiteral("override.wav")});
        CHECK(cli3.value(QStringLiteral("subtitle")).toString() == QFileInfo(assPath).absoluteFilePath()
                  && cli3.value(QStringLiteral("video")).toString() == QStringLiteral("override.mkv")
                  && cli3.value(QStringLiteral("audio")).toString() == QStringLiteral("override.wav"),
              "CLI explicit --video/--audio override or unknown ignore failed:" << cli3);
    }

    auto *dropArea = visualItem(window->contentItem(), QStringLiteral("workspaceDropArea"));
    auto *dropOverlay = visualItem(window->contentItem(), QStringLiteral("workspaceDropOverlay"));
    CHECK(dropArea && dropOverlay, "workspaceDropArea or workspaceDropOverlay missing");

    const auto sendDrop = [&](const QList<QUrl> &urls, bool expectAccept = true) -> bool {
        QMimeData mime;
        mime.setUrls(urls);
        const QPoint pt(window->width() / 2, window->height() / 2);
        QDragEnterEvent enterEvt(pt, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &enterEvt);
        QCoreApplication::processEvents();
        if (expectAccept && (!enterEvt.isAccepted() || !dropOverlay->property("visible").toBool()))
            return false;
        QDropEvent dropEvt(pt, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &dropEvt);
        settle(60);
        return !dropOverlay->property("visible").toBool();
    };

    // Drop unknown extension alone -> no error, no crash.
    CHECK(sendDrop({QUrl::fromLocalFile(unknownPath)}), "dropping unknown extension failed cleanly");
    CHECK(document->lastError().isEmpty(), "unknown extension caused document error:" << document->lastError());

    // Drop [SRT, WAV] with Unicode paths -> both load cleanly.
    CHECK(sendDrop({QUrl::fromLocalFile(srtPath), QUrl::fromLocalFile(wavPath)}), "multi-file drop [srt, wav] failed");
    CHECK(document->filePath() == QFileInfo(srtPath).absoluteFilePath() && grid->lineCount() == 2,
          "dropped SRT did not open:" << document->filePath() << grid->lineCount());
    CHECK(audio->hasAudio() && audio->filePath() == QFileInfo(wavPath).absoluteFilePath(),
          "dropped WAV did not load:" << audio->filePath() << audio->lastError());

    // Make document dirty, then drop a single video -> does NOT trigger Dirty Guard!
    grid->selectSingle(0);
    settle();
    editBoxVM->setText(QStringLiteral("Dirty before video drop"));
    settle();
    CHECK(document->dirty(), "expected dirty document");
    auto *unsavedDialog = window->findChild<QObject *>(QStringLiteral("unsavedDialog"));
    CHECK(unsavedDialog, "unsavedDialog missing");
    CHECK(sendDrop({QUrl::fromLocalFile(y4mPath)}), "video drop failed");
    CHECK(!unsavedDialog->property("visible").toBool(), "video-only drop should not trigger dirty guard");
    CHECK(video->hasVideo() && video->filePath() == QFileInfo(y4mPath).absoluteFilePath(),
          "dropped Y4M video did not load:" << video->filePath() << video->lastError());

    // Now drop [ASS, tc, kf] while document is dirty -> Dirty Guard opens!
    CHECK(sendDrop({QUrl::fromLocalFile(assPath), QUrl::fromLocalFile(tcPath), QUrl::fromLocalFile(kfPath)}),
          "subtitle drop event failed");
    CHECK(QTest::qWaitFor([&] { return unsavedDialog->property("visible").toBool(); }, 2000),
          "Dirty Guard dialog did not appear when dropping subtitle on dirty document");
    settle(200);
    auto *cancelBtn = visualItem(window->contentItem(), QStringLiteral("unsavedCancelButton"));
    CHECK(cancelBtn && click(cancelBtn), "cannot click unsaved Cancel");
    CHECK(QTest::qWaitFor([&] { return !unsavedDialog->property("visible").toBool(); }, 2000),
          "unsavedDialog did not close after clicking Cancel");
    settle(60);
    CHECK(document->filePath() == QFileInfo(srtPath).absoluteFilePath() && document->dirty(),
          "Cancel on Dirty Guard did not preserve dirty SRT document:" << document->filePath()
                                                                      << document->dirty());

    // Drop again and click Discard -> opens ASS + timecodes + keyframes cleanly.
    CHECK(sendDrop({QUrl::fromLocalFile(assPath), QUrl::fromLocalFile(tcPath), QUrl::fromLocalFile(kfPath)}),
          "second subtitle drop failed");
    CHECK(QTest::qWaitFor([&] { return unsavedDialog->property("visible").toBool(); }, 2000),
          "Dirty Guard did not reopen");
    settle(200);
    auto *discardBtn = visualItem(window->contentItem(), QStringLiteral("unsavedDiscardButton"));
    CHECK(discardBtn && click(discardBtn), "cannot click unsaved Discard");
    CHECK(QTest::qWaitFor([&] { return !unsavedDialog->property("visible").toBool(); }, 2000),
          "unsavedDialog did not close after clicking Discard");
    settle(60);
    CHECK(document->filePath() == QFileInfo(assPath).absoluteFilePath()
              && !document->dirty() && grid->lineCount() == 3,
          "Discard on Dirty Guard did not open dropped ASS:" << document->filePath());
    CHECK(video->hasExternalTimecodes() && video->hasExternalKeyframes(),
          "dropped timecodes/keyframes did not load");

    // Close video/audio for clean menu & EditBox tests.
    video->closeTimecodesFile();
    video->closeKeyframesFile();
    video->closeVideo();
    audio->closeAudio();
    settle();

    // -------------------------------------------------------------------------
    // 2. Top-level Subtitle menu: edit/line/join/as_karaoke & edit/line/recombine
    // -------------------------------------------------------------------------
    auto *joinKaraItem = window->findChild<QObject *>(QStringLiteral("joinAsKaraokeMenuItem"));
    auto *recombineItem = window->findChild<QObject *>(QStringLiteral("recombineLinesMenuItem"));
    CHECK(joinKaraItem && recombineItem, "missing joinAsKaraokeMenuItem or recombineLinesMenuItem in Main.qml");
    CHECK(joinKaraItem->property("commandId").toString() == QStringLiteral("edit/line/join/as_karaoke")
              && recombineItem->property("commandId").toString() == QStringLiteral("edit/line/recombine"),
          "wrong commandIds on new menu items");

    // Single line selected -> disabled.
    grid->selectSingle(0);
    settle();
    CHECK(!joinKaraItem->property("enabled").toBool() && !recombineItem->property("enabled").toBool(),
          "join/recombine menu items should be disabled with single selection");

    // Two lines selected -> enabled and functional via real menu item trigger!
    grid->setAutomationSelection({1, 2}, 1);
    settle();
    CHECK(joinKaraItem->property("enabled").toBool() && recombineItem->property("enabled").toBool(),
          "join/recombine menu items did not enable with >=2 selected rows");

    CHECK(QMetaObject::invokeMethod(recombineItem, "triggered"), "failed to trigger recombineLinesMenuItem");
    settle();
    CHECK(QString::fromStdString(grid->dialogueAt(1)->Text.get()) == QStringLiteral("red")
              && QString::fromStdString(grid->dialogueAt(2)->Text.get()) == QStringLiteral("blue"),
          "recombine menu item did not recombine lines");
    undo->undo();
    settle();
    CHECK(QString::fromStdString(grid->dialogueAt(1)->Text.get()) == QStringLiteral("red blue") && !undo->canUndo(),
          "undo did not restore recombine");

    grid->setAutomationSelection({1, 2}, 1);
    settle();
    CHECK(QMetaObject::invokeMethod(joinKaraItem, "triggered"), "failed to trigger joinAsKaraokeMenuItem");
    settle();
    CHECK(grid->lineCount() == 2
              && QString::fromStdString(grid->dialogueAt(1)->Text.get()).contains(QStringLiteral("\\k")),
          "join as karaoke menu item did not join lines");
    undo->undo();
    settle();
    CHECK(grid->lineCount() == 3 && !undo->canUndo(), "undo did not restore join as karaoke");

    // -------------------------------------------------------------------------
    // 3. EditBox Formatting Bar (B/I/U/S, Font, 1c-4c) + Undo + Alt+1..4
    // -------------------------------------------------------------------------
    grid->selectSingle(0);
    settle();
    auto *editRoot = visualItem(window->contentItem(), QStringLiteral("editBox"));
    auto *fmtBar = visualItem(window->contentItem(), QStringLiteral("editBoxFormattingBar"));
    auto *textArea = visualItem(window->contentItem(), QStringLiteral("editBoxTextArea"));
    auto *boldBtn = visualItem(window->contentItem(), QStringLiteral("editBoxBoldButton"));
    auto *italicBtn = visualItem(window->contentItem(), QStringLiteral("editBoxItalicButton"));
    auto *underlineBtn = visualItem(window->contentItem(), QStringLiteral("editBoxUnderlineButton"));
    auto *strikeBtn = visualItem(window->contentItem(), QStringLiteral("editBoxStrikeoutButton"));
    auto *fontBtn = visualItem(window->contentItem(), QStringLiteral("editBoxFontButton"));
    auto *c1Btn = visualItem(window->contentItem(), QStringLiteral("editBoxPrimaryColorButton"));
    auto *c2Btn = visualItem(window->contentItem(), QStringLiteral("editBoxSecondaryColorButton"));
    auto *c3Btn = visualItem(window->contentItem(), QStringLiteral("editBoxOutlineColorButton"));
    auto *c4Btn = visualItem(window->contentItem(), QStringLiteral("editBoxShadowColorButton"));
    CHECK(editRoot && fmtBar && textArea && boldBtn && italicBtn && underlineBtn && strikeBtn
              && fontBtn && c1Btn && c2Btn && c3Btn && c4Btn,
          "missing EditBox formatting bar controls");
    CHECK(focusItem(window, textArea), "textArea did not take focus");

    // Bold toggle with selection: "Hello", select "llo" (2..5) -> "He{\\b1}llo{\\b0}", selection stays "llo" (7..10).
    CHECK(QMetaObject::invokeMethod(textArea, "select", Q_ARG(int, 2), Q_ARG(int, 5)), "select failed");
    settle();
    CHECK(click(boldBtn), "cannot click Bold button");
    settle();
    CHECK(editBoxVM->text() == QStringLiteral("He{\\b1}llo{\\b0}"),
          "Bold with selection produced wrong tags:" << editBoxVM->text());
    CHECK(textArea->property("selectionStart").toInt() == 7
              && textArea->property("selectionEnd").toInt() == 10,
          "Bold did not preserve selection on 'llo':"
              << textArea->property("selectionStart") << textArea->property("selectionEnd"));
    CHECK(boldBtn->property("checked").toBool(), "Bold button should be checked inside \\b1");

    // Toggle Bold OFF on same selection -> "He{\\b0}llo{\\b1}"
    CHECK(click(boldBtn), "cannot click Bold button second time");
    settle();
    CHECK(editBoxVM->text() == QStringLiteral("He{\\b0}llo{\\b1}"),
          "Second Bold click did not invert tags:" << editBoxVM->text());
    CHECK(!boldBtn->property("checked").toBool(), "Bold button should uncheck after \\b0");
    undo->undo();
    undo->undo();
    settle();
    CHECK(editBoxVM->text() == QStringLiteral("Hello") && !undo->canUndo(), "Bold undo failed");

    // Italic, Underline, Strikeout with selection + single undo each.
    struct ToggleCase { QQuickItem *btn; const char *tag; };
    for (const ToggleCase &tc : {ToggleCase{italicBtn, "\\i"},
                                 ToggleCase{underlineBtn, "\\u"},
                                 ToggleCase{strikeBtn, "\\s"}}) {
        CHECK(QMetaObject::invokeMethod(textArea, "select", Q_ARG(int, 1), Q_ARG(int, 4)), "select failed");
        settle();
        CHECK(click(tc.btn), "cannot click toggle button" << tc.tag);
        settle();
        const QString tagStr = QLatin1String(tc.tag);
        const QString expected = QStringLiteral("H{") + tagStr + QStringLiteral("1}ell{")
                               + tagStr + QStringLiteral("0}o");
        CHECK(editBoxVM->text() == expected, "toggle produced unexpected text:" << editBoxVM->text() << expected);
        undo->undo();
        settle();
        CHECK(editBoxVM->text() == QStringLiteral("Hello") && !undo->canUndo(),
              "single undo failed for" << tc.tag);
    }

    // Cursor-only Bold insertion at pos 0 -> "{\\b1}Hello", cursor at 5.
    textArea->setProperty("cursorPosition", 0);
    editBoxVM->setEditorCursorPosition(0);
    settle();
    CHECK(click(boldBtn), "cannot click Bold at caret");
    settle();
    CHECK(editBoxVM->text() == QStringLiteral("{\\b1}Hello")
              && textArea->property("cursorPosition").toInt() == 5,
          "Caret Bold failed:" << editBoxVM->text() << textArea->property("cursorPosition"));
    undo->undo();
    settle();
    CHECK(editBoxVM->text() == QStringLiteral("Hello"), "Caret Bold undo failed");

    // Font picker dialog: choose installed font + new size -> writes \fn and \fs in single Undo step.
    textArea->setProperty("cursorPosition", 0);
    editBoxVM->setEditorCursorPosition(0);
    settle();
    CHECK(click(fontBtn), "cannot click Font button");
    settle();
    auto *fontDialog = window->findChild<QObject *>(QStringLiteral("editBoxFontDialog"));
    auto *fontCombo = window->findChild<QObject *>(QStringLiteral("editBoxFontCombo"));
    auto *fontSizeSpin = window->findChild<QObject *>(QStringLiteral("editBoxFontSizeSpin"));
    CHECK(fontDialog && fontCombo && fontSizeSpin && fontDialog->property("visible").toBool(),
          "editBoxFontDialog did not open");
    const QStringList families = QFontDatabase::families();
    CHECK(!families.isEmpty(), "QFontDatabase::families() returned empty");
    QString pickedFont = families.first();
    for (const QString &candidate : families) {
        if (candidate.compare(QStringLiteral("Arial"), Qt::CaseInsensitive) != 0) {
            pickedFont = candidate;
            break;
        }
    }
    fontCombo->setProperty("editText", pickedFont);
    fontSizeSpin->setProperty("value", 36);
    CHECK(QMetaObject::invokeMethod(fontDialog, "accept"), "cannot accept fontDialog");
    CHECK(QTest::qWaitFor([&] { return !fontDialog->property("visible").toBool(); }, 2000),
          "editBoxFontDialog did not close");
    settle();
    CHECK(editBoxVM->text().contains(QStringLiteral("\\fn") + pickedFont)
              && editBoxVM->text().contains(QStringLiteral("\\fs36")),
          "Font dialog did not write \\fn and \\fs:" << editBoxVM->text());
    undo->undo();
    settle();
    CHECK(editBoxVM->text() == QStringLiteral("Hello") && !undo->canUndo(), "Font undo failed");

    // Color buttons 1c..4c via shared ColorPickerDialog -> \1c..\4c + alpha + single Undo.
    auto *colorPicker = qmlObject(window, QStringLiteral("globalColorPicker"));
    CHECK(colorPicker, "colorPickerDialog missing");
    struct ColorCase { QQuickItem *btn; const char *tag; const char *hex; int alpha; const char *swatchProp; };
    const QList<ColorCase> colorCases = {
        {c1Btn, "\\1c", "#112233", 255, "swatchHex"},
        {c2Btn, "\\2c", "#445566", 200, "swatchHex"},
        {c3Btn, "\\3c", "#778899", 255, "swatchHex"},
        {c4Btn, "\\4c", "#AABBCC", 128, "swatchHex"},
    };
    for (const auto &cc : colorCases) {
        textArea->setProperty("cursorPosition", 0);
        editBoxVM->setEditorCursorPosition(0);
        settle();
        CHECK(click(cc.btn), "cannot click color button" << cc.tag);
        CHECK(QTest::qWaitFor([&] { return colorPicker->property("visible").toBool(); }, 2000),
              "ColorPickerDialog did not open for" << cc.tag << "fontVisible:" << fontDialog->property("visible")
                                                   << "pos:" << cc.btn->mapToScene(QPointF(0, 0))
                                                   << "size:" << cc.btn->width() << cc.btn->height());
        settle(150);
        CHECK(QMetaObject::invokeMethod(colorPicker, "setHex", Q_ARG(QVariant, QString::fromLatin1(cc.hex))),
              "setHex failed");
        colorPicker->setProperty("alphaValue", cc.alpha);
        CHECK(QMetaObject::invokeMethod(colorPicker, "confirm"), "ColorPickerDialog confirm failed");
        CHECK(QTest::qWaitFor([&] { return !colorPicker->property("visible").toBool(); }, 2000),
              "ColorPickerDialog did not close");
        settle();
        CHECK(editBoxVM->text().contains(QString::fromLatin1(cc.tag)),
              "color tag missing after confirm:" << cc.tag << editBoxVM->text());
        CHECK(cc.btn->property(cc.swatchProp).toString().compare(QString::fromLatin1(cc.hex), Qt::CaseInsensitive) == 0,
              "swatchHex did not update for" << cc.tag << cc.btn->property(cc.swatchProp));
        undo->undo();
        settle();
        CHECK(editBoxVM->text() == QStringLiteral("Hello") && !undo->canUndo(),
              "color single undo failed for" << cc.tag);
    }

    // Alt+1 compatibility check.
    CHECK(focusItem(window, textArea), "textArea lost focus before Alt+1");
    textArea->setProperty("cursorPosition", 0);
    editBoxVM->setEditorCursorPosition(0);
    settle();
    QTest::keyClick(window, Qt::Key_1, Qt::AltModifier);
    settle();
    CHECK(editBoxVM->text().contains(QStringLiteral("\\1c")), "Alt+1 failed:" << editBoxVM->text());
    undo->undo();
    settle();

    // Put sample rich tags for clean visual inspection & screenshots.
    editBoxVM->setText(QStringLiteral("{\\b1\\i1\\fnArial\\fs28\\1c&H00D4BC&}Stage 35A EditBox Preview"));
    settle();
    textArea->setProperty("cursorPosition", 6);
    editBoxVM->setEditorCursorPosition(6);
    settle();

    // -------------------------------------------------------------------------
    // 4. Layout & Contrast Checks + Screenshots (EN/zh_CN x Light/Dark + 880px)
    // -------------------------------------------------------------------------
    const auto verifyLayoutBounds = [&](const char *tag) -> bool {
        if (editRoot->height() < 176) {
            qCritical() << "Stage 35A:" << tag << "editRoot too short:" << editRoot->height();
            return false;
        }
        if (textArea->height() < 40) {
            qCritical() << "Stage 35A:" << tag << "textArea clipped:" << textArea->height();
            return false;
        }
        for (QQuickItem *btn : {boldBtn, italicBtn, underlineBtn, strikeBtn, fontBtn,
                                c1Btn, c2Btn, c3Btn, c4Btn}) {
            if (!insideItem(btn, editRoot)) {
                qCritical() << "Stage 35A:" << tag << "button clipped:" << btn->objectName()
                            << btn->mapToItem(editRoot, QPointF(0, 0)) << btn->size() << editRoot->size();
                return false;
            }
        }
        return true;
    };

    const QString shotDir = qEnvironmentVariable("AEGISUB_STAGE35A_SCREENSHOTS");
    if (!shotDir.isEmpty())
        CHECK(QDir().mkpath(shotDir), "cannot create screenshot dir:" << shotDir);

    for (const QString &lang : {QStringLiteral("en_US"), QStringLiteral("zh_CN")}) {
        CHECK(i18n->setLanguage(lang), "cannot switch language to" << lang);
        for (const bool dark : {false, true}) {
            theme->setDarkMode(dark);
            window->resize(1000, 700);
            settle(120);
            CHECK(verifyLayoutBounds("1000x700"), "layout overflow at 1000x700");
            const double cr = contrastRatio(theme->onSurface(), theme->surfaceContainerLow());
            CHECK(cr >= 7.0, "insufficient EditBox text/icon contrast:" << cr);
            const QString fname = QStringLiteral("editbox-%1-%2.png")
                                      .arg(lang, dark ? QStringLiteral("dark") : QStringLiteral("light"));
            CHECK(saveShot(window, shotDir, fname), "failed saving screenshot" << fname);
        }
    }

    // 880px narrow width checks in both zh_CN/light and en_US/dark.
    CHECK(i18n->setLanguage(QStringLiteral("zh_CN")), "cannot switch to zh_CN");
    theme->setDarkMode(false);
    window->resize(880, 700);
    settle(120);
    CHECK(verifyLayoutBounds("880x700 zh_CN light"), "layout overflow at 880x700 zh_CN");
    CHECK(saveShot(window, shotDir, QStringLiteral("editbox-880px-zh_CN-light.png")),
          "failed saving 880px zh_CN screenshot");

    CHECK(i18n->setLanguage(QStringLiteral("en_US")), "cannot switch back to en_US");
    theme->setDarkMode(true);
    window->resize(880, 700);
    settle(120);
    CHECK(verifyLayoutBounds("880x700 en_US dark"), "layout overflow at 880x700 en_US");
    CHECK(saveShot(window, shotDir, QStringLiteral("editbox-880px-dark.png")),
          "failed saving 880px dark screenshot");

    qInfo() << "Stage 35A integration test passed";
    return 0;
}
