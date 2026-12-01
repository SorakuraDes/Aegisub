#include "../ass_dialogue.h"
#include "../options.h"
#include <libaegisub/path.h>
#include <libaegisub/vfr.h>

#include "aegisub_core.h"
#include "qt_path.h"
#include "viewmodels/document_vm.h"
#include "viewmodels/edit_box_vm.h"
#include "viewmodels/hotkey_vm.h"
#include "viewmodels/spell_checker_vm.h"
#include "viewmodels/subtitle_grid_model.h"
#include "viewmodels/theme_vm.h"
#include "viewmodels/timing_processor_vm.h"
#include "viewmodels/translation_service.h"
#include "viewmodels/undo_manager.h"
#include "viewmodels/video_vm.h"

#include <QDir>
#include <QFile>
#include <QImage>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>

#include <cmath>

namespace {
#define CHECK(condition) do { \
    if (!(condition)) { \
        qCritical() << "Stage 26A:" << __LINE__ << #condition; \
        return 1; \
    } \
} while (false)

constexpr auto spellLanguage = "Tool/Spell Checker/Language";
constexpr auto skipComments = "Tool/Spell Checker/Skip Comments";
constexpr auto enableKeyframe = "Tool/Timing Post Processor/Enable/Keyframe";
constexpr auto assHeader = "\xEF\xBB\xBF" R"ASS([Script Info]
ScriptType: v4.00+
PlayResX: 640
PlayResY: 360
[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,10,10,10,1
Style: Alt,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,10,10,10,1
[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
)ASS";

constexpr auto spellEvents = R"ASS(Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,中文😀 {\i1}{wrng}wrogn\N wrng wrng
Comment: 0,0:00:02.00,0:00:03.00,Default,,0,0,0,,commenterror
Dialogue: 0,0:00:03.00,0:00:04.00,Default,,0,0,0,,wrng skipped skipped
)ASS";
constexpr auto timingEvents = R"ASS(Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,first
Dialogue: 0,0:00:02.20,0:00:03.00,Default,,0,0,0,,second
Dialogue: 0,0:00:02.97,0:00:04.00,Default,,0,0,0,,third
Dialogue: 0,0:00:05.00,0:00:06.00,Alt,,0,0,0,,alt
Comment: 0,0:00:07.00,0:00:08.00,Default,,0,0,0,,comment
)ASS";

template<class T>
T *viewModel(QQmlApplicationEngine &engine, const char *name) {
    return qobject_cast<T *>(engine.rootContext()->contextProperty(QString::fromLatin1(name)).value<QObject *>());
}

bool writeFile(const QString &path, const QByteArray &data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

void click(QQuickWindow *window, QQuickItem *item) {
    const auto point = item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point.toPoint());
}

void setLead(TimingProcessorViewModel &timing, bool enabled) {
    timing.setOption("Enable/Lead/IN", enabled);
    timing.setOption("Enable/Lead/OUT", enabled);
}

double luminance(const QColor &color) {
    const auto linear = [](double value) {
        return value <= .04045 ? value / 12.92 : std::pow((value + .055) / 1.055, 2.4);
    };
    return .2126 * linear(color.redF()) + .7152 * linear(color.greenF()) + .0722 * linear(color.blueF());
}

double buttonContrast(QQuickWindow *window, QQuickItem *button) {
    const auto *label = button->property("contentItem").value<QObject *>();
    const QRectF bounds(button->mapToScene(QPointF()), QSizeF(button->width(), button->height()));
    if (!label || !button->isEnabled() || !QRectF(QPointF(), window->size()).contains(bounds))
        return 0;
    const auto background = luminance(button->property("fillColor").value<QColor>());
    const auto foreground = luminance(label->property("color").value<QColor>());
    return (std::max(background, foreground) + .05) / (std::min(background, foreground) + .05);
}

bool screenshot(QQuickWindow *window, QQuickItem *primary, QQuickItem *cancel, const QString &path) {
    QTest::qWait(100);
    const auto image = window->grabWindow();
    if (image.isNull()) return false;
    for (const QPoint corner : {QPoint(1, 1), QPoint(image.width() - 2, 1),
                                QPoint(1, image.height() - 2), QPoint(image.width() - 2, image.height() - 2)}) {
        if (image.pixelColor(corner).alpha() != 255) return false;
    }
    const double primaryContrast = buttonContrast(window, primary);
    const double cancelContrast = buttonContrast(window, cancel);
    qInfo() << path << "primary and cancel button contrast" << primaryContrast << cancelContrast;
    return primaryContrast >= 4.5 && cancelContrast >= 4.5 && image.save(path);
}
}

int runStage26AIntegrationTest(QQmlApplicationEngine &engine, bool restart) {
    auto *main = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    auto *spell = viewModel<SpellCheckerViewModel>(engine, "spellCheckerVM");
    auto *timing = viewModel<TimingProcessorViewModel>(engine, "timingProcessorVM");
    auto *document = viewModel<DocumentViewModel>(engine, "documentVM");
    auto *grid = viewModel<SubtitleGridModel>(engine, "gridModel");
    auto *editor = viewModel<EditBoxViewModel>(engine, "editBoxVM");
    auto *undo = viewModel<UndoManager>(engine, "undoVM");
    auto *video = viewModel<VideoViewModel>(engine, "videoVM");
    auto *hotkey = viewModel<HotkeyViewModel>(engine, "hotkeyVM");
    auto *theme = viewModel<ThemeViewModel>(engine, "themeVM");
    auto *i18n = viewModel<TranslationService>(engine, "i18n");
    CHECK(main && spell && timing && document && grid && editor && undo && video && hotkey && theme && i18n);
    auto *spellWindow = main->findChild<QQuickWindow *>("spellCheckerDialog");
    auto *timingWindow = main->findChild<QQuickWindow *>("timingProcessorDialog");
    auto *notice = main->findChild<QObject *>("subtitleToolNotice");
    auto *body = main->findChild<QQuickItem *>("editBoxTextArea");
    CHECK(spellWindow && timingWindow && notice && body);
    auto *ok = timingWindow->findChild<QQuickItem *>("timingProcessorOK");
    auto *replaceButton = spellWindow->findChild<QQuickItem *>("spellCheckerReplace");
    auto *spellCancel = spellWindow->findChild<QQuickItem *>("spellCheckerCancel");
    auto *timingCancel = timingWindow->findChild<QQuickItem *>("timingProcessorCancel");
    CHECK(ok && replaceButton && spellCancel && timingCancel);

    const QDir dir(qEnvironmentVariable("AEGISUB_QT_CONFIG_DIR"));
    const auto bundled = dir.filePath("bundled-dictionaries");
    config::path->SetToken("?dictionary", aegisub_qt::ToNativePath(bundled));
    OPT_SET("Path/Dictionary")->SetString(OPT_GET("Path/Dictionary")->GetString());
    const auto customScript = dir.filePath("custom.ass");
    if (restart) {
        CHECK(timing->options().isEmpty());
        timing->open();
        CHECK(timing->options().value("Adjacent Bias").toInt() == 50);
        CHECK(timing->options().value("Threshold/Adjacent Gap").toInt() == 270);
        CHECK(timing->options().value("Enable/Adjacent").toBool());
        CHECK(!timing->options().value("Enable/Lead/IN").toBool());
        CHECK(OPT_GET(skipComments)->GetBool());
        CHECK(document->openLocalPath(customScript));
        CHECK(spell->open());
        CHECK(spell->word() == "customtwo");
        return 0;
    }

    CHECK(spellWindow->modality() == Qt::NonModal && timingWindow->modality() == Qt::WindowModal);
    CHECK(QDir().mkpath(bundled));
    CHECK(hotkey->dispatch("subtitle/spellcheck"));
    CHECK(!spellWindow->isVisible() && notice->property("visible").toBool());
    CHECK(notice->property("message").toString().contains("No spellchecker dictionaries"));
    CHECK(QMetaObject::invokeMethod(notice, "close"));
    CHECK(writeFile(QDir(bundled).filePath("en_US.aff"), "SET UTF-8\nTRY abcdefghijklmnopqrstuvwxyz\n"));
    CHECK(writeFile(QDir(bundled).filePath("en_US.dic"), "5\nwrong\n中文\n中\n文\nfirst\n"));
    OPT_SET("Path/Dictionary")->SetString(OPT_GET("Path/Dictionary")->GetString());
    const auto spellScript = dir.filePath("spell.ass");
    CHECK(writeFile(spellScript, QByteArray(assHeader) + spellEvents));
    CHECK(writeFile(customScript, QByteArray(assHeader) +
        "Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,customone customtwo hold\n"));
    CHECK(document->openLocalPath(spellScript));
    spell->setSkipComments(true);
    CHECK(hotkey->dispatch("subtitle/spellcheck"));
    if (!spellWindow->isVisible())
        qCritical() << "Spell Checker failed to open:" << notice->property("message").toString();
    CHECK(spellWindow->isVisible());
    CHECK(spell->word() == "wrogn");
    CHECK(body->property("selectedText").toString() == "wrogn");
    CHECK(body->property("selectionStart").toInt() == QStringLiteral("中文😀 {\\i1}{wrng}").size());
    spell->setReplacement("wrong");
    click(spellWindow, replaceButton);
    CHECK(spell->word() == "wrng" && grid->activeRow() == 0);
    spell->setReplacement("wrong");
    spell->replace(true);
    CHECK(spell->word() == "skipped" && grid->activeRow() == 2);
    CHECK(grid->dialogueAt(0)->Text.get() == "中文😀 {\\i1}{wrng}wrong\\N wrong wrong");
    CHECK(grid->dialogueAt(2)->Text.get() == "wrong skipped skipped");
    undo->undo();
    CHECK(grid->dialogueAt(0)->Text.get() == "中文😀 {\\i1}{wrng}wrong\\N wrong wrng");
    CHECK(grid->dialogueAt(2)->Text.get() == "wrng skipped skipped");
    undo->undo();
    CHECK(grid->dialogueAt(0)->Text.get() == "中文😀 {\\i1}{wrng}wrong\\N wrng wrng");
    undo->undo();
    CHECK(grid->dialogueAt(0)->Text.get().find("wrogn") != std::string::npos && !undo->canUndo());
    spellWindow->close();
    CHECK(document->openLocalPath(spellScript));
    grid->selectSingle(2);
    editor->setEditorCursorPosition(5);
    CHECK(hotkey->dispatch("subtitle/spellcheck") && spell->word() == "skipped");
    spell->ignore(false);
    CHECK(spell->word() == "skipped" && body->property("selectionStart").toInt() == 13);
    spell->ignore(true);
    CHECK(spell->word() == "wrogn" && grid->activeRow() == 0);
    spell->ignore(true);
    CHECK(spell->word() == "wrng");
    spell->ignore(true);
    CHECK(!spellWindow->isVisible() && !undo->canUndo());

    CHECK(document->openLocalPath(customScript));
    CHECK(hotkey->dispatch("subtitle/spellcheck") && spell->word() == "customone" && spell->canAdd());
    spell->addWord();
    CHECK(spell->word() == "customtwo");
    spell->addWord();
    CHECK(spell->word() == "hold");
    spell->setReplacement("customtwo");
    CHECK(spell->canRemove());
    spell->removeWord();
    QFile dictionary(dir.filePath("dictionaries/user_en_US.dic"));
    CHECK(dictionary.open(QIODevice::ReadOnly | QIODevice::Text));
    CHECK(dictionary.readAll() == "1\ncustomone\n");
    dictionary.close();
    CHECK(!undo->canUndo());
    spellWindow->close();

    const auto timingScript = dir.filePath("timing.ass");
    CHECK(writeFile(timingScript, QByteArray(assHeader) + timingEvents));
    const auto times = [grid](int row, int start, int end) {
        const auto *line = grid->dialogueAt(row);
        return int(line->Start) == start && int(line->End) == end;
    };
    CHECK(document->openLocalPath(timingScript));
    CHECK(hotkey->dispatch("tool/time/postprocess") && timingWindow->isVisible());
    CHECK(!timing->keyframesAvailable());
    timing->checkAll(false);
    CHECK(!timing->canApply());
    timing->checkAll(true);
    timing->setOption("Adjacent Bias", 50);
    CHECK(QTest::qWaitFor([&] { return ok->isEnabled(); }));
    QTest::qWait(50);
    CHECK(ok->mapToScene(QPointF(ok->width(), ok->height())).y() <= timingWindow->height());
    click(timingWindow, ok);
    CHECK(!timingWindow->isVisible() && times(0, 900, 2100) && times(1, 2100, 3350));
    CHECK(times(4, 7000, 8000) && OPT_GET(enableKeyframe)->GetBool());
    main->requestActivate();
    CHECK(QTest::qWaitFor([&] { return QGuiApplication::focusWindow() == main; }, 2000));
    CHECK(QTest::qWaitFor([&] { return !main->property("hotkeysBlocked").toBool(); }, 2000));
    body->forceActiveFocus();
    CHECK(body->hasActiveFocus());
    QTest::keyClick(main, Qt::Key_Z, Qt::ControlModifier);
    CHECK(times(0, 1000, 2000) && times(1, 2200, 3000) && !undo->canUndo());

    for (int bias : {0, 50, 100}) {
        timing->open();
        setLead(*timing, false);
        timing->setOption("Adjacent Bias", bias);
        CHECK(timing->apply());
        const int gap = 2000 + 2 * bias;
        const int overlap = int(agi::Time(3000 + int(-30. * bias / 100)));
        CHECK(times(0, 1000, gap) && times(1, gap, overlap) && times(2, overlap, 4000));
        undo->undo();
        CHECK(!undo->canUndo());
    }

    timing->open();
    setLead(*timing, true);
    timing->setOption("Enable/Adjacent", false);
    timing->setOption("Only Selection", true);
    timing->checkStyle(timing->styles().indexOf("Alt"), false);
    grid->setToolSelection({1, 3, 4});
    CHECK(timing->apply());
    CHECK(times(0, 1000, 2000) && times(1, 2100, 3350) && times(3, 5000, 6000) && times(4, 7000, 8000));
    undo->undo();
    grid->setToolSelection({3, 4});
    CHECK(!timing->apply() && !undo->canUndo());
    grid->setToolSelection({1});
    grid->dialogueAt(1)->Start = 3100;
    CHECK(!timing->apply() && !undo->canUndo() && notice->property("visible").toBool());
    CHECK(QMetaObject::invokeMethod(notice, "close"));

    const auto vfrScript = dir.filePath("vfr.ass");
    CHECK(writeFile(vfrScript, QByteArray(assHeader) + R"ASS(Dialogue: 0,0:00:00.20,0:00:01.28,Default,,0,0,0,,before
Dialogue: 0,0:00:00.40,0:00:01.70,Default,,0,0,0,,after
)ASS"));
    CHECK(document->openLocalPath(vfrScript));
    CHECK(video->openDummyVideo(320, 180, 25, 20));
    const auto timecodes = dir.filePath("vfr.txt");
    const auto keyframes = dir.filePath("keyframes.txt");
    CHECK(writeFile(timecodes, "# timecode format v2\n0\n60\n120\n200\n280\n400\n520\n660\n820\n1000\n1180\n1400\n1660\n1940\n2240\n2560\n2900\n3260\n3640\n4040\n"));
    CHECK(writeFile(keyframes, "# keyframe format v1\nfps 0\n4\n12\n"));
    CHECK(video->loadTimecodesFile(timecodes) && video->loadKeyframesFile(keyframes));
    CHECK(video->framerateSnapshot().IsVFR());
    timing->open();
    CHECK(timing->keyframesAvailable());
    setLead(*timing, false);
    timing->setOption("Only Selection", false);
    timing->setOption("Enable/Adjacent", false);
    timing->setOption("Enable/Keyframe", true);
    timing->setOption("Threshold/Key Start Before", 39);
    timing->setOption("Threshold/Key Start After", 159);
    timing->setOption("Threshold/Key End Before", 249);
    timing->setOption("Threshold/Key End After", 169);
    CHECK(timing->apply());
    CHECK(times(0, 200, 1280) && times(1, 400, 1700) && undo->canUndo());
    undo->undo();
    timing->setOption("Threshold/Key Start Before", 40);
    timing->setOption("Threshold/Key Start After", 160);
    timing->setOption("Threshold/Key End Before", 250);
    timing->setOption("Threshold/Key End After", 170);
    CHECK(timing->apply());
    CHECK(times(0, 240, 1530) && times(1, 240, 1530));
    undo->undo();
    CHECK(times(0, 200, 1280) && times(1, 400, 1700) && !undo->canUndo());

    const auto screenshotDir = qEnvironmentVariable("AEGISUB_STAGE26A_SCREENSHOTS");
    if (!screenshotDir.isEmpty()) {
        CHECK(QDir().mkpath(screenshotDir));
        CHECK(document->openLocalPath(spellScript));
        for (const QString &locale : {QStringLiteral("en_US"), QStringLiteral("zh_CN")}) {
            CHECK(i18n->setLanguage(locale));
            for (bool dark : {false, true}) {
                theme->setDarkMode(dark);
                const QString suffix = locale + (dark ? "-dark.png" : "-light.png");
                grid->selectSingle(0);
                editor->setEditorCursorPosition(0);
                CHECK(hotkey->dispatch("subtitle/spellcheck") && spellWindow->isVisible());
                CHECK(screenshot(spellWindow, replaceButton, spellCancel, QDir(screenshotDir).filePath("spell-checker-" + suffix)));
                spellWindow->close();
                CHECK(hotkey->dispatch("tool/time/postprocess") && timingWindow->isVisible());
                timing->setOption("Enable/Adjacent", true);
                CHECK(screenshot(timingWindow, ok, timingCancel, QDir(screenshotDir).filePath("timing-processor-" + suffix)));
                timingWindow->close();
            }
        }
    }

    timing->open();
    setLead(*timing, false);
    timing->setOption("Enable/Adjacent", true);
    timing->setOption("Enable/Keyframe", false);
    timing->setOption("Adjacent Bias", 50);
    timing->setOption("Threshold/Adjacent Gap", 270);
    CHECK(timing->apply());
    CHECK(aegisub_qt::FlushOptions());
    QProcess child;
    child.setProcessChannelMode(QProcess::ForwardedChannels);
    child.start(QCoreApplication::applicationFilePath(), {"--stage26a-restart"});
    CHECK(child.waitForFinished(25000) && child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0);
    return 0;
}
