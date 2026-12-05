#include "viewmodels/subtitle_grid_model.h" // agi::signal before Qt macros
#include "automation/automation_vm.h"
#include "viewmodels/audio_vm.h"
#include "viewmodels/document_vm.h"
#include "viewmodels/edit_box_vm.h"
#include "viewmodels/log_vm.h"
#include "viewmodels/preferences_vm.h"
#include "viewmodels/translation_service.h"
#include "viewmodels/undo_manager.h"
#include "viewmodels/video_vm.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJSValue>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>
#include <QtTest/QTest>

#include <cstdio>

namespace {
using aegisub_qt::automation::AutomationViewModel;

constexpr int kTimeout = 5000;

#define CHECK(condition, message) do { if (!(condition)) { \
    qCritical() << "Stage 36B:" << __LINE__ << message; return 1; \
} } while (false)

QObject *object(const QVariant &value) {
    if (auto *obj = value.value<QObject *>()) return obj;
    return value.value<QJSValue>().toQObject();
}

template<class T = QObject>
T *vm(QQmlApplicationEngine &engine, const char *name) {
    return qobject_cast<T *>(object(engine.rootContext()->contextProperty(QLatin1String(name))));
}

QQuickItem *visualChild(QQuickItem *item, const QString &name) {
    if (!item) return nullptr;
    if (item->objectName() == name) return item;
    for (auto *child : item->childItems()) {
        if (auto *match = visualChild(child, name)) return match;
    }
    return nullptr;
}

QObject *named(QObject *owner, const QString &name) {
    if (!owner) return nullptr;
    if (auto *child = owner->findChild<QObject *>(name)) return child;
    if (auto *window = qobject_cast<QQuickWindow *>(owner)) {
        if (auto *match = visualChild(window->contentItem(), name)) return match;
    }
    for (const char *section : {"contentItem", "footer", "header"}) {
        if (auto *match = visualChild(qobject_cast<QQuickItem *>(object(owner->property(section))), name))
            return match;
    }
    return nullptr;
}

QVariantMap macro(const QVariantList &menu, const QString &title) {
    for (const QVariant &value : menu) {
        const auto entry = value.toMap();
        const auto children = entry.value(QStringLiteral("children")).toList();
        if (children.isEmpty() && entry.value(QStringLiteral("title")) == title) return entry;
        if (auto child = macro(children, title); !child.isEmpty()) return child;
    }
    return {};
}

QVariantMap macro(AutomationViewModel *automation, const QString &title) {
    return macro(automation->menu(), title);
}

bool runMacro(AutomationViewModel *automation, const QString &title, bool expected) {
    const auto entry = macro(automation, title);
    bool okId = false;
    const int id = entry.value(QStringLiteral("id")).toInt(&okId);
    if (!okId) return false;
    QSignalSpy finished(automation, &AutomationViewModel::operationFinished);
    if (!finished.isValid()) return false;
    if (!automation->runMacro(id)) return false;
    return QTest::qWaitFor([&] {
        return !finished.isEmpty() && !automation->busy();
    }, kTimeout) && finished.size() == 1 && finished.first().value(0).toBool() == expected;
}

bool writeUtf8File(const QString &path, const QByteArray &data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate)
        && file.write(data) == data.size()
        && file.flush();
}

void settle(int ms = 30) {
    QCoreApplication::processEvents();
    QTest::qWait(ms);
    QCoreApplication::processEvents();
}

QStringList *gCapturedWarnings = nullptr;
QtMessageHandler gPreviousHandler = nullptr;

void stage36bMessageHandler(QtMsgType type, const QMessageLogContext &context, const QString &message) {
    if (gPreviousHandler) {
        gPreviousHandler(type, context, message);
    } else {
        std::fprintf(type == QtInfoMsg || type == QtDebugMsg ? stdout : stderr,
                     "%s\n", qPrintable(message));
    }
    if (gCapturedWarnings && type >= QtWarningMsg) {
        gCapturedWarnings->append(message);
    }
}

constexpr auto kAssFixture = R"ass([Script Info]
ScriptType: v4.00+
PlayResX: 320
PlayResY: 180

[V4+ Styles]
Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
Style: Default,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,10,10,10,1

[Events]
Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
Dialogue: 0,0:00:01.50,0:00:03.25,Default,,0,0,0,,中文AB测试12
Dialogue: 0,0:00:04.00,0:00:06.00,Default,,0,0,0,,Second line
)ass";

constexpr auto kLuaFixture = R"lua(script_name = "Stage 36B Lua API fixture"
script_description = "Exercises clipboard, get_frame, get_audio_selection, gui.*, set_status_text"
script_author = "Stage 36B"
script_version = "1"

local clipboard_mod = require "aegisub.clipboard"
local legacy_clipboard = require "clipboard"

aegisub.set_status_text("Idle status 初始状态")

aegisub.register_macro("Stage 36B/Clipboard Roundtrip", "Clipboard write/read/empty", function()
    assert(type(aegisub.__init_clipboard) == "function")
    assert(type(aegisub.clipboard) == "table")
    assert(legacy_clipboard == clipboard_mod)
    assert(clipboard_mod.get() == nil, "expected nil on empty clipboard")
    assert(aegisub.clipboard.get() == nil, "expected nil from aegisub.clipboard.get()")

    local sample = "中文字幕 🚀\n第二行"
    assert(aegisub.clipboard.set(sample) == true)
    assert(clipboard_mod.get() == sample)
    assert(aegisub.clipboard.get() == sample)

    assert(clipboard_mod.set("") == true)
    assert(clipboard_mod.get() == nil)
    assert(aegisub.clipboard.get() == nil)

    assert(clipboard_mod.set("Lua剪贴板测试_UTF8") == true)
end)

aegisub.register_macro("Stage 36B/Clipboard Read External", "Reads text set from GUI thread", function()
    assert(clipboard_mod.get() == "Qt外部中文剪贴板")
    assert(aegisub.clipboard.get() == "Qt外部中文剪贴板")
end)

aegisub.register_macro("Stage 36B/Frame Expect Nil", "No video returns nil", function()
    assert(aegisub.get_frame() == nil, "expected nil when no video loaded")
    assert(aegisub.get_frame(0) == nil, "expected nil VideoFrame when no video loaded")
end)

aegisub.register_macro("Stage 36B/Frame Expect 0", "Frame 0 check", function()
    assert(aegisub.get_frame() == 0, "expected frame 0, got " .. tostring(aegisub.get_frame()))
end)

aegisub.register_macro("Stage 36B/Frame Expect 42", "Frame 42 and VideoFrame check", function()
    assert(aegisub.get_frame() == 42, "expected frame 42, got " .. tostring(aegisub.get_frame()))
    local vf = aegisub.get_frame(42)
    assert(vf ~= nil, "expected VideoFrame userdata")
    assert(vf:width() == 320 and vf:height() == 180)
    local r, g, b = vf:getPixel(0, 0)
    assert(type(r) == "number" and type(g) == "number" and type(b) == "number")
    assert(type(vf:getPixelFormatted(0, 0)) == "string")
    local ptr, pitch, flipped = vf:data()
    assert(ptr ~= nil and pitch == 320 * 4 and type(flipped) == "boolean")
end)

aegisub.register_macro("Stage 36B/Audio Selection Nil", "No audio or invalid selection returns nil", function()
    local s, e = aegisub.get_audio_selection()
    assert(s == nil and e == nil, "expected nil audio selection")
end)

aegisub.register_macro("Stage 36B/Audio Selection 1500_3250", "Checks 1500..3250", function()
    local s, e = aegisub.get_audio_selection()
    assert(s == 1500 and e == 3250, string.format("expected 1500,3250 got %s,%s", tostring(s), tostring(e)))
end)

aegisub.register_macro("Stage 36B/Audio Selection 2100_4800", "Checks 2100..4800", function()
    local s, e = aegisub.get_audio_selection()
    assert(s == 2100 and e == 4800, string.format("expected 2100,4800 got %s,%s", tostring(s), tostring(e)))
end)

aegisub.register_macro("Stage 36B/GUI Read & Reverse Select", "Verifies UTF-8 byte offsets and staged reverse selection", function()
    assert(aegisub.gui.is_modified() == false, "expected clean document")
    assert(aegisub.gui.get_cursor() == 12, "expected cursor at byte 12, got " .. tostring(aegisub.gui.get_cursor()))
    local s, e = aegisub.gui.get_selection()
    assert(s == 4 and e == 12, string.format("expected selection 4,12 got %s,%s", tostring(s), tostring(e)))

    aegisub.gui.set_selection(4, 12)
    s, e = aegisub.gui.get_selection()
    assert(s == 4 and e == 12 and aegisub.gui.get_cursor() == 12)

    aegisub.gui.set_selection(12, 4)
    s, e = aegisub.gui.get_selection()
    assert(s == 4 and e == 12, string.format("expected normalized staged selection 4,12 got %s,%s", tostring(s), tostring(e)))
    assert(aegisub.gui.get_cursor() == 4, "expected staged cursor at 4, got " .. tostring(aegisub.gui.get_cursor()))
end)

aegisub.register_macro("Stage 36B/GUI Set Cursor", "Moves cursor to UTF-8 byte 7", function()
    aegisub.gui.set_cursor(7)
    assert(aegisub.gui.get_cursor() == 7)
    local s, e = aegisub.gui.get_selection()
    assert(s == 7 and e == 7)
end)

aegisub.register_macro("Stage 36B/GUI Edit & Select", "Checks dirty flag, edits text, and stages selection", function(subs, sel)
    assert(aegisub.gui.is_modified() == true, "expected modified document")
    local sel_row = nil
    for i = 1, #subs do
        if subs[i].class == "dialogue" then
            local line = subs[i]
            line.text = "新文本xyz"
            subs[i] = line
            sel_row = i
            break
        end
    end
    assert(sel_row ~= nil)
    aegisub.set_undo_point("Stage 36B edit text")
    aegisub.gui.set_selection(4, 10)
end)

aegisub.register_macro("Stage 36B/GUI Fail Rollback", "Staged cursor must not apply on error", function()
    aegisub.gui.set_cursor(1)
    error("stage36b deliberate rollback")
end)

aegisub.register_macro("Stage 36B/Status Slow", "Updates progress task and status bar", function()
    aegisub.set_status_text("Running status 进行中")
    local start = os.clock()
    while (os.clock() - start) < 0.25 do
        if aegisub.progress.is_cancelled() then return end
    end
    aegisub.set_status_text("Finished status 完成提示")
end)

aegisub.register_macro("Stage 36B/Status Clear", "Clears status bar text", function()
    aegisub.set_status_text("")
end)
)lua";

} // namespace

int runStage36BIntegrationTest(QQmlApplicationEngine &engine) {
    QStringList warnings;
    gCapturedWarnings = &warnings;
    gPreviousHandler = qInstallMessageHandler(stage36bMessageHandler);
    const auto restoreHandler = qScopeGuard([] {
        qInstallMessageHandler(gPreviousHandler);
        gCapturedWarnings = nullptr;
        gPreviousHandler = nullptr;
    });

    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    auto *automation = vm<AutomationViewModel>(engine, "automationVM");
    auto *document = vm<DocumentViewModel>(engine, "documentVM");
    auto *grid = vm<SubtitleGridModel>(engine, "gridModel");
    auto *editBox = vm<EditBoxViewModel>(engine, "editBoxVM");
    auto *undo = vm<UndoManager>(engine, "undoVM");
    auto *video = vm<VideoViewModel>(engine, "videoVM");
    auto *audio = vm<AudioViewModel>(engine, "audioVM");
    auto *log = vm<LogViewModel>(engine, "logVM");
    auto *prefs = vm<PreferencesViewModel>(engine, "preferencesVM");
    auto *clipboard = QGuiApplication::clipboard();
    CHECK(window && automation && document && grid && editBox && undo && video && audio && log && prefs && clipboard,
          "Missing core window, clipboard, or view models");

    CHECK(prefs->setOption(QStringLiteral("App/Auto/Load Linked Files"), 0), "cannot disable linked media prompt");

    window->resize(1000, 700);
    window->show();
    window->requestActivate();
    CHECK(QTest::qWaitForWindowActive(window, kTimeout), "Main window did not activate");
    settle(40);

    auto *textArea = qobject_cast<QQuickItem *>(named(window, QStringLiteral("editBoxTextArea")));
    auto *statusLabel = qobject_cast<QQuickItem *>(named(window, QStringLiteral("mainStatusTextLabel")));
    CHECK(textArea && statusLabel, "Missing editBoxTextArea or mainStatusTextLabel");

    QTemporaryDir tempDir;
    CHECK(tempDir.isValid(), tempDir.errorString());
    const QString assPath = tempDir.filePath(QStringLiteral("stage36b.ass"));
    const QString luaPath = tempDir.filePath(QStringLiteral("stage36b_macros.lua"));
    CHECK(writeUtf8File(assPath, kAssFixture) && writeUtf8File(luaPath, kLuaFixture),
          "Failed to write Stage 36B test fixtures");

    CHECK(document->openLocalPath(assPath), document->lastError());
    CHECK(QTest::qWaitFor([&] { return grid->rowCount() == 2; }, kTimeout), "Fixture did not load");
    grid->selectSingle(0);
    settle(30);

    // Loading script triggers load-time aegisub.set_status_text("Idle status 初始状态").
    automation->addScripts({QUrl::fromLocalFile(luaPath)});
    const auto scripts = automation->scripts();
    bool scriptLoadedCleanly = false;
    for (const auto &entry : scripts) {
        const auto map = entry.toMap();
        if (map.value(QStringLiteral("fileName")) == QStringLiteral("stage36b_macros.lua")) {
            CHECK(map.value(QStringLiteral("error")).toString().isEmpty(),
                  "Script load error:" << map.value(QStringLiteral("error")).toString());
            scriptLoadedCleanly = true;
            break;
        }
    }
    CHECK(scriptLoadedCleanly, "Stage 36B script was not registered");

    // Verify load-time status bar + log integration.
    CHECK(automation->statusText() == QStringLiteral("Idle status \u521d\u59cb\u72b6\u6001")
              && statusLabel->property("visible").toBool()
              && statusLabel->property("text").toString() == QStringLiteral("Idle status \u521d\u59cb\u72b6\u6001"),
          "Idle status text did not appear in main status bar:" << automation->statusText());
    CHECK(QTest::qWaitFor([&] {
        log->refresh();
        return log->text().contains(QStringLiteral("Idle status \u521d\u59cb\u72b6\u6001"));
    }, kTimeout), "Idle status text did not reach LogViewModel");

    // 1. Clipboard (UTF-8 Chinese, Emoji, empty -> nil, roundtrip with GUI clipboard).
    clipboard->clear();
    CHECK(runMacro(automation, QStringLiteral("Clipboard Roundtrip"), true), "Clipboard Roundtrip macro failed");
    CHECK(clipboard->text() == QStringLiteral("Lua\u526a\u8d34\u677f\u6d4b\u8bd5_UTF8"),
          "Clipboard mismatch after Lua set:" << clipboard->text());
    clipboard->setText(QStringLiteral("Qt\u5916\u90e8\u4e2d\u6587\u526a\u8d34\u677f"));
    CHECK(runMacro(automation, QStringLiteral("Clipboard Read External"), true), "Clipboard Read External macro failed");

    // 2. aegisub.get_frame() (nil -> dummy frame 0 -> frame 42 -> close -> nil).
    CHECK(!video->hasVideo(), "Expected no video initially");
    CHECK(runMacro(automation, QStringLiteral("Frame Expect Nil"), true), "Frame Expect Nil failed");
    video->setAutoSeekToActiveLine(false);
    CHECK(video->openDummyVideo(320, 180, 25.0, 200), "Failed to open dummy video");
    video->seekFrame(0);
    settle(20);
    CHECK(runMacro(automation, QStringLiteral("Frame Expect 0"), true), "Frame Expect 0 failed");
    video->seekFrame(42);
    settle(20);
    CHECK(runMacro(automation, QStringLiteral("Frame Expect 42"), true), "Frame Expect 42 failed");
    video->closeVideo();
    settle(20);
    CHECK(runMacro(automation, QStringLiteral("Frame Expect Nil"), true), "Frame Expect Nil after close failed");

    // 3. aegisub.get_audio_selection() (nil -> dummy audio active line -> updated -> zero-length -> no row -> close).
    CHECK(!audio->hasAudio(), "Expected no audio initially");
    CHECK(runMacro(automation, QStringLiteral("Audio Selection Nil"), true), "Audio Selection Nil (no audio) failed");
    CHECK(audio->openDummyAudio(), "Failed to open dummy audio");
    settle(20);
    CHECK(runMacro(automation, QStringLiteral("Audio Selection 1500_3250"), true), "Audio Selection 1500_3250 failed");
    audio->commitLineTiming(2100, 4800);
    settle(20);
    CHECK(runMacro(automation, QStringLiteral("Audio Selection 2100_4800"), true), "Audio Selection 2100_4800 failed");
    audio->commitLineTiming(1000, 1000);
    settle(20);
    CHECK(runMacro(automation, QStringLiteral("Audio Selection Nil"), true), "Audio Selection Nil (zero-length) failed");
    audio->commitLineTiming(1500, 3250);
    grid->setActiveRow(-1);
    settle(20);
    CHECK(runMacro(automation, QStringLiteral("Audio Selection Nil"), true), "Audio Selection Nil (no active row) failed");
    audio->closeAudio();
    grid->selectSingle(0);
    undo->resetToClean();
    CHECK(document->saveLocalPath(assPath), document->lastError());
    settle(20);
    CHECK(!document->dirty(), "Expected clean document before gui.* tests");

    // 4. aegisub.gui.* (UTF-8 <-> UTF-16 byte/codeunit mapping, reverse selection, cursor, dirty, rollback).
    CHECK(editBox->text() == QStringLiteral("\u4e2d\u6587AB\u6d4b\u8bd512"), "Unexpected line 0 text");
    CHECK(QMetaObject::invokeMethod(textArea, "select", Q_ARG(int, 1), Q_ARG(int, 5)),
          "Failed to select UTF-16 range [1, 5) on editBoxTextArea");
    settle(20);
    CHECK(textArea->property("selectionStart").toInt() == 1
              && textArea->property("selectionEnd").toInt() == 5
              && textArea->property("cursorPosition").toInt() == 5,
          "editBoxTextArea initial selection mismatch");
    CHECK(runMacro(automation, QStringLiteral("GUI Read & Reverse Select"), true),
          "GUI Read & Reverse Select macro failed");
    settle(20);
    CHECK(textArea->property("selectionStart").toInt() == 1
              && textArea->property("selectionEnd").toInt() == 5
              && textArea->property("cursorPosition").toInt() == 1,
          "Reverse staged selection was not applied to editBoxTextArea:"
              << textArea->property("selectionStart")
              << textArea->property("selectionEnd")
              << textArea->property("cursorPosition"));

    CHECK(runMacro(automation, QStringLiteral("GUI Set Cursor"), true), "GUI Set Cursor macro failed");
    settle(20);
    CHECK(textArea->property("cursorPosition").toInt() == 2
              && textArea->property("selectionStart").toInt() == 2
              && textArea->property("selectionEnd").toInt() == 2,
          "set_cursor(7) did not move UTF-16 cursor to 2");

    // Make document dirty, then run macro modifying text + setting selection.
    editBox->setActor(QStringLiteral("ModifiedActor"));
    settle(20);
    CHECK(document->dirty(), "Expected document to become dirty");
    CHECK(runMacro(automation, QStringLiteral("GUI Edit & Select"), true), "GUI Edit & Select macro failed");
    settle(20);
    CHECK(editBox->text() == QStringLiteral("\u65b0\u6587\u672cxyz")
              && textArea->property("text").toString() == QStringLiteral("\u65b0\u6587\u672cxyz")
              && textArea->property("selectionStart").toInt() == 1
              && textArea->property("selectionEnd").toInt() == 3
              && textArea->property("cursorPosition").toInt() == 3,
          "GUI Edit & Select did not apply selection on newly committed text:"
              << textArea->property("text")
              << textArea->property("selectionStart")
              << textArea->property("selectionEnd")
              << textArea->property("cursorPosition"));

    // Failed macro must not overwrite EditBox selection/cursor.
    CHECK(runMacro(automation, QStringLiteral("GUI Fail Rollback"), false),
          "GUI Fail Rollback did not fail as expected");
    settle(20);
    CHECK(textArea->property("selectionStart").toInt() == 1
              && textArea->property("selectionEnd").toInt() == 3
              && textArea->property("cursorPosition").toInt() == 3,
          "Failed macro modified EditBox selection");
    // Dismiss error dialog if opened.
    if (auto *errorDialog = named(window, QStringLiteral("automationErrorDialog"))) {
        if (errorDialog->property("visible").toBool()) {
            QMetaObject::invokeMethod(errorDialog, "close");
            settle(20);
        }
    }

    // 5. aegisub.set_status_text during slow macro (>180ms progress dialog) + after completion + clear.
    {
        const auto entry = macro(automation, QStringLiteral("Status Slow"));
        bool okId = false;
        const int id = entry.value(QStringLiteral("id")).toInt(&okId);
        CHECK(okId, "Missing Status Slow macro id");
        QSignalSpy finished(automation, &AutomationViewModel::operationFinished);
        CHECK(automation->runMacro(id), "Failed to start Status Slow macro");
        CHECK(QTest::qWaitFor([&] {
            return automation->progressTask() == QStringLiteral("Running status \u8fdb\u884c\u4e2d")
                && automation->statusText() == QStringLiteral("Running status \u8fdb\u884c\u4e2d");
        }, kTimeout), "Mid-macro status text did not propagate to progressTask and status bar");
        CHECK(QTest::qWaitFor([&] {
            return !finished.isEmpty() && !automation->busy();
        }, kTimeout) && finished.first().value(0).toBool(), "Status Slow macro did not succeed");
    }
    CHECK(automation->statusText() == QStringLiteral("Finished status \u5b8c\u6210\u63d0\u793a")
              && statusLabel->property("visible").toBool()
              && statusLabel->property("text").toString() == QStringLiteral("Finished status \u5b8c\u6210\u63d0\u793a"),
          "Post-macro status text did not persist on main status bar:" << automation->statusText());
    CHECK(QTest::qWaitFor([&] {
        log->refresh();
        const QString t = log->text();
        return t.contains(QStringLiteral("Running status \u8fdb\u884c\u4e2d"))
            && t.contains(QStringLiteral("Finished status \u5b8c\u6210\u63d0\u793a"));
    }, kTimeout), "Status text entries did not reach LogViewModel");

    CHECK(runMacro(automation, QStringLiteral("Status Clear"), true), "Status Clear macro failed");
    CHECK(automation->statusText().isEmpty() && !statusLabel->property("visible").toBool(),
          "Empty set_status_text did not clear status bar");

    // 6. Verify zero cross-thread / QObject / QML warnings during Lua worker calls.
    for (const QString &w : warnings) {
        if (w.contains(QStringLiteral("stage36b deliberate rollback"))) continue;
        CHECK(!w.contains(QStringLiteral("QObject"))
                  && !w.contains(QStringLiteral("thread"))
                  && !w.contains(QStringLiteral("timers"))
                  && !w.contains(QStringLiteral("TypeError"))
                  && !w.contains(QStringLiteral("ReferenceError")),
              "Unexpected Qt/QML/thread warning during Stage 36B:" << w);
    }

    qInfo() << "Stage 36B integration test passed";
    return 0;
}
