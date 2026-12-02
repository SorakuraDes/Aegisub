#include "../ass_dialogue.h"
#include "../options.h"

#include "spell_service.h"
#include "native_file_dialog_test.h"
#include "viewmodels/audio_vm.h"
#include "viewmodels/document_vm.h"
#include "viewmodels/edit_box_vm.h"
#include "viewmodels/hotkey_vm.h"
#include "viewmodels/preferences_vm.h"
#include "viewmodels/subtitle_grid_model.h"
#include "viewmodels/undo_manager.h"

#include <QFile>
#include <QJSValue>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickTextDocument>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextLayout>
#include <QtEndian>

namespace {
#define CHECK(condition) do { \
    if (!(condition)) { \
        qCritical() << "Stage 27A:" << __LINE__ << #condition; \
        return 1; \
    } \
} while (false)

template<class T>
T *model(QQmlApplicationEngine &engine, const char *name) {
    return qobject_cast<T *>(engine.rootContext()->contextProperty(QString::fromLatin1(name)).value<QObject *>());
}

bool write(const QString &path, const QByteArray &data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

bool dottedAt(QQuickItem *body, int position) {
    const auto *doc = body->property("textDocument").value<QQuickTextDocument *>();
    const auto *layout = doc->textDocument()->firstBlock().layout();
    for (const auto &range : layout->formats())
        if (position >= range.start && position < range.start + range.length
            && range.format.underlineStyle() == QTextCharFormat::DotLine)
            return true;
    return false;
}

QObject *menuItem(QObject *menu, const QString &text) {
    for (int index = 0; index < menu->property("count").toInt(); ++index) {
        QQuickItem *item = nullptr;
        QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, item), Q_ARG(int, index));
        if (item && item->property("visible").toBool() && item->property("text").toString() == text)
            return item;
    }
    return nullptr;
}
}

int runStage27AIntegrationTest(QQmlApplicationEngine &engine) {
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().front());
    auto *grid = model<SubtitleGridModel>(engine, "gridModel");
    auto *document = model<DocumentViewModel>(engine, "documentVM");
    auto *editor = model<EditBoxViewModel>(engine, "editBoxVM");
    auto *undo = model<UndoManager>(engine, "undoVM");
    auto *hotkeys = model<HotkeyViewModel>(engine, "hotkeyVM");
    auto *audio = model<AudioViewModel>(engine, "audioVM");
    auto *spell = model<SpellService>(engine, "spellingVM");
    auto *preferences = model<PreferencesViewModel>(engine, "preferencesVM");
    CHECK(window && grid && document && editor && undo && hotkeys && audio && spell && preferences);
    auto *list = window->findChild<QQuickItem *>("subtitleGridList");
    auto *body = window->findChild<QQuickItem *>("editBoxTextArea");
    auto *gridMenu = window->findChild<QObject *>("subtitleGridRowMenu");
    auto *bodyMenu = window->findChild<QObject *>("editBoxContextMenu");
    CHECK(list && body && gridMenu && bodyMenu);
    const auto closeBodyMenu = [&] {
        return QMetaObject::invokeMethod(bodyMenu, "close") &&
               QTest::qWaitFor([&] { return !bodyMenu->property("visible").toBool(); });
    };
    auto closePopups = qScopeGuard([&] { closeBodyMenu(); });

    QTemporaryDir temp;
    CHECK(temp.isValid());
    const auto script = temp.filePath("stage27a.ass");
    const QList<QByteArray> texts{"one", "two", "three", "four", "five"};
    auto load = [&](const QList<QByteArray> &lines) {
        QByteArray data = "\xEF\xBB\xBF[Script Info]\nScriptType: v4.00+\n[V4+ Styles]\n"
            "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
            "Style: Default,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,10,10,10,1\n"
            "[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";
        for (int i = 0; i < lines.size(); ++i)
            data += "Dialogue: 0,0:00:0" + QByteArray::number(i + 1) + ".00,0:00:0"
                + QByteArray::number(i + 1) + ".50,Default,,0,0,0,," + lines[i] + '\n';
        return write(script, data) && document->openLocalPath(script);
    };

    SubtitleGridModel empty(nullptr, nullptr);
    empty.extendSelectionByVisibleRow(1);
    CHECK(empty.rowCount() == 0 && empty.selectionCount() == 0);
    CHECK(load(texts));
    grid->setAutomationSelection({1, 2, 3}, 1);
    CHECK(grid->createFoldFromSelection());
    grid->closeAllFolds();
    CHECK(grid->rowCount() == 3 && grid->visibleRowForDocRow(2) == -1);
    grid->selectSingle(0);
    window->requestActivate();
    list->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_Up, Qt::ShiftModifier);
    CHECK(grid->activeRow() == 0 && grid->selectionCount() == 1);
    QTest::keyClick(window, Qt::Key_Down, Qt::ShiftModifier);
    CHECK(grid->activeRow() == 1);
    QTest::keyClick(window, Qt::Key_Down, Qt::ShiftModifier);
    QTest::keyClick(window, Qt::Key_Down, Qt::ShiftModifier);
    CHECK(grid->activeRow() == 4 && grid->selectionCount() == 5 && grid->selectedRows().contains(2));
    QTest::keyClick(window, Qt::Key_Up, Qt::ShiftModifier);
    CHECK(grid->activeRow() == 1 && grid->selectionCount() == 2);

    QVariant commands;
    CHECK(QMetaObject::invokeMethod(gridMenu, "contextCommandIds", Q_RETURN_ARG(QVariant, commands)));
    const auto ids = commands.toList();
    CHECK(ids.size() == 23);
    for (const char *id : {"edit/line/join/as_karaoke", "edit/line/recombine", "audio/save/clip"})
        CHECK(ids.contains(QString::fromLatin1(id)));

    CHECK(load(texts));
    grid->setAutomationSelection({0, 2, 4}, 2);
    CHECK(hotkeys->dispatch("edit/line/join/as_karaoke"));
    CHECK(grid->lineCount() == 3 && grid->activeRow() == 0 && grid->selectionCount() == 1);
    CHECK(editor->text() == QStringLiteral("{\\k50}one{\\k50}three{\\k50}five"));
    CHECK(int(grid->getActiveDialogue()->Start) == 1000 && int(grid->getActiveDialogue()->End) == 5500);
    undo->undo();
    CHECK(grid->lineCount() == 5 && !undo->canUndo());

    struct Case { QByteArray first; QByteArray second; QString left; QString right; int expanded; };
    for (const Case &example : QList<Case>{
            {" \\Nred\\h ", "red blue", "red", "blue", 0},
            {"red", "blue red", "red", "blue", 0},
            {"red blue", "blue", "red", "blue", 1},
            {"blue red", "blue", "red", "blue", 1}}) {
        CHECK(load({example.first, example.second}));
        const auto before = grid->dialogueAt(0)->Text.get();
        grid->setAutomationSelection({0, 1}, 1);
        CHECK(hotkeys->dispatch("edit/line/recombine"));
        CHECK(grid->activeRow() == 1 && grid->selectionCount() == 2);
        CHECK(QString::fromStdString(grid->dialogueAt(0)->Text.get()) == example.left);
        CHECK(QString::fromStdString(grid->dialogueAt(1)->Text.get()) == example.right);
        auto *expanded = grid->dialogueAt(example.expanded);
        CHECK(int(expanded->Start) == 1000 && int(expanded->End) == 2500);
        undo->undo();
        CHECK(!undo->canUndo() && grid->dialogueAt(0)->Text.get() == before);
    }
    CHECK(load({"same", "same", " \\n"}));
    grid->setAutomationSelection({0, 1, 2}, 0);
    CHECK(hotkeys->dispatch("edit/line/recombine"));
    CHECK(grid->lineCount() == 1 && grid->activeRow() == 0 && editor->text() == "same");
    undo->undo();
    CHECK(grid->lineCount() == 3 && !undo->canUndo());

    CHECK(load(texts));
    CHECK(!hotkeys->dispatch("audio/save/clip"));
    CHECK(audio->openDummyAudio());
    grid->setAutomationSelection({0, 2}, 0);
    auto *clipDialog = window->findChild<QObject *>("saveAudioClipDialog");
    CHECK(clipDialog && hotkeys->dispatch("audio/save/clip"));
    CHECK(clipDialog->property("visible").toBool() && clipDialog->property("title") == "Save audio clip");
    CHECK(clipDialog->property("defaultSuffix") == "wav");
    CHECK(qt_test::rejectFileDialog(clipDialog));
    if (qt_test::usesNativeFileDialogs()) {
        window->requestActivate();
        CHECK(QTest::qWaitForWindowActive(window));
    }
    const auto wavPath = temp.filePath("clip.wav");
    CHECK(audio->saveSelectionClip(QUrl::fromLocalFile(wavPath)));
    QFile wav(wavPath);
    CHECK(wav.open(QIODevice::ReadOnly));
    const auto bytes = wav.readAll();
    CHECK(bytes.size() >= 44 && bytes.startsWith("RIFF") && bytes.mid(8, 8) == "WAVEfmt ");
    CHECK(bytes.mid(36, 4) == "data");
    const auto align = qFromLittleEndian<quint16>(bytes.constData() + 32);
    CHECK(align > 0 && qFromLittleEndian<quint32>(bytes.constData() + 24) == quint32(audio->sampleRate()));
    CHECK(qFromLittleEndian<quint32>(bytes.constData() + 40) == quint32(align * audio->sampleRate() * 5 / 2));
    CHECK(!undo->canUndo());
    audio->closeAudio();

    CHECK(write(temp.filePath("en_US.aff"), "SET UTF-8\nTRY abcdefghijklmnopqrstuvwxyz\n"));
    CHECK(write(temp.filePath("en_US.dic"), "2\nwrong\nwring\n"));
    CHECK(write(temp.filePath("en_GB.aff"), "SET UTF-8\nTRY abcdefghijklmnopqrstuvwxyz\n"));
    CHECK(write(temp.filePath("en_GB.dic"), "1\nwrogn\n"));
    OPT_SET("Path/Dictionary")->SetString(temp.path().toStdString());
    spell->synchronize();
    CHECK(spell->setLanguage("en_US"));
    const auto line = QStringLiteral("\u4e2d\u6587\U0001f642 {misspelled}{\\fnmisspelled}wrogn {\\p1}misspelled{\\p0} TYPOZZ wrong");
    CHECK(load({line.toUtf8()}));
    CHECK(preferences->setOption("Subtitle/Highlight/Syntax", true));
    QTest::qWait(60);
    const int miss = line.indexOf("wrogn");
    CHECK(dottedAt(body, miss) && dottedAt(body, line.indexOf("TYPOZZ")));
    CHECK(!dottedAt(body, line.indexOf("misspelled")) && !dottedAt(body, line.lastIndexOf("misspelled")));
    CHECK(spell->wordAt(line, miss + 1, false).value("start").toInt() == miss);
    CHECK(spell->wordAt(line, line.indexOf("misspelled"), false).isEmpty());
    CHECK(spell->wordAt("!wrogn! $word wrogn", 2, true).isEmpty());
    CHECK(!undo->canUndo());

    body->forceActiveFocus();
    body->setProperty("cursorPosition", miss + 1);
    QTest::keyClick(window, Qt::Key_Menu);
    CHECK(bodyMenu->property("visible").toBool());
    CHECK(menuItem(bodyMenu, "Add to dictionary") && menuItem(bodyMenu, "Cut"));
    auto *suggestion = menuItem(bodyMenu, "wrong");
    CHECK(suggestion && QMetaObject::invokeMethod(suggestion, "triggered"));
    CHECK(body->property("selectedText").toString() == "wrong" && undo->canUndo());
    CHECK(closeBodyMenu());
    undo->undo();
    CHECK(editor->text() == line && !undo->canUndo());

    const auto version = spell->revision();
    CHECK(spell->add("wrogn") && spell->revision() > version && !dottedAt(body, miss));
    CHECK(spell->wordAt(line, miss, false).value("canRemove").toBool());
    CHECK(spell->remove("wrogn") && dottedAt(body, miss));
    CHECK(spell->setLanguage("en_GB") && !dottedAt(body, miss));
    CHECK(spell->setLanguage("") && !dottedAt(body, miss));
    CHECK(spell->setLanguage("en_US") && dottedAt(body, miss));
    CHECK(preferences->setOption("Subtitle/Highlight/Syntax", false) && !dottedAt(body, miss));
    CHECK(preferences->setOption("Subtitle/Highlight/Syntax", true) && dottedAt(body, miss));
    CHECK(!undo->canUndo());

    CHECK(!bodyMenu->property("visible").toBool());
    const int correct = line.lastIndexOf("wrong");
    const auto rectangle = body->property("cursorRectangle").toRectF();
    body->setProperty("cursorPosition", correct + 2);
    const auto correctCaret = body->property("cursorRectangle").toRectF();
    CHECK(correctCaret != rectangle);
    QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier,
                      body->mapToScene(correctCaret.center()).toPoint());
    QTest::qWait(50);
    CHECK(bodyMenu->property("visible").toBool());
    const auto hitValue = bodyMenu->property("hit");
    const auto hit = hitValue.canConvert<QJSValue>() ? hitValue.value<QJSValue>().toVariant().toMap()
                                                     : hitValue.toMap();
    if (!hit.value("correct").toBool())
        qCritical() << "Stage 27A: right-click hit" << hit << "caret" << correctCaret;
    CHECK(hit.value("correct").toBool());
    CHECK(!menuItem(bodyMenu, "Add to dictionary"));
    const auto correctItems = spell->suggestions("wrong");
    if (correctItems.isEmpty())
        CHECK(menuItem(bodyMenu, "No spell checker suggestions"));
    else
        CHECK(menuItem(bodyMenu, QStringLiteral("Spell checker suggestions for \"wrong\"")));
    CHECK(closeBodyMenu());
    qInfo() << "Stage 27A integration test passed";
    return 0;
}
