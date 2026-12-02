#include <libaegisub/signal.h>

#include "native_file_dialog_test.h"
#include "viewmodels/audio_vm.h"
#include "viewmodels/document_vm.h"
#include "viewmodels/edit_box_vm.h"
#include "viewmodels/hotkey_vm.h"
#include "viewmodels/translation_service.h"
#include "viewmodels/video_vm.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QTemporaryDir>

namespace {

class HelpOpener final : public QObject {
    Q_OBJECT
public:
    QList<QUrl> urls;
public slots:
    void open(const QUrl &url) { urls.append(url); }
};

#define CHECK(condition) do { if (!(condition)) { \
    qCritical() << "Stage 28A:" << __LINE__ << #condition; return 1; \
} } while (false)

template<class T>
T *viewModel(QQmlApplicationEngine &engine, const char *name) {
    return qobject_cast<T *>(engine.rootContext()->contextProperty(QString::fromLatin1(name)).value<QObject *>());
}

QVariant evaluate(QObject *scope, const QString &script) {
    QQmlExpression expression(qmlContext(scope), scope, script);
    auto result = expression.evaluate();
    if (expression.hasError()) qWarning() << expression.error();
    return result;
}

bool visible(QObject *object) { return object->property("visible").toBool(); }

bool fits(QQuickItem *item, QQuickItem *panel) {
    if (!item || !panel || !item->isVisible()) return false;
    const auto bounds = item->mapRectToItem(panel, item->boundingRect());
    return bounds.width() > 0 && bounds.height() > 0 &&
           panel->boundingRect().adjusted(-1, -1, 1, 1).contains(bounds);
}

bool menuFits(QObject *menu) {
    if (!menu || !menu->property("opened").toBool()) return false;
    for (int i = 0; i < menu->property("count").toInt(); ++i) {
        auto *item = evaluate(menu, QStringLiteral("itemAt(%1)").arg(i)).value<QObject *>();
        if (!item || item->property("commandId").toString().isEmpty()) continue;
        auto *label = item->findChild<QQuickItem *>(QStringLiteral("shortcutMenuLabel"));
        if (!label || label->property("truncated").toBool() ||
            label->width() + 1 < item->property("labelWidth").toReal()) return false;
    }
    return true;
}

} // namespace

int runStage28AIntegrationTest(QQmlApplicationEngine &engine) {
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().front());
    auto *hotkeys = viewModel<HotkeyViewModel>(engine, "hotkeyVM");
    auto *document = viewModel<DocumentViewModel>(engine, "documentVM");
    auto *editor = viewModel<EditBoxViewModel>(engine, "editBoxVM");
    auto *video = viewModel<VideoViewModel>(engine, "videoVM");
    auto *audio = viewModel<AudioViewModel>(engine, "audioVM");
    auto *i18n = viewModel<TranslationService>(engine, "i18n");
    CHECK(window && hotkeys && document && editor && video && audio && i18n);
    const auto named = [&](const char *name) { return window->findChild<QObject *>(QString::fromLatin1(name)); };
    const auto item = [&](const char *name) { return qobject_cast<QQuickItem *>(named(name)); };

    QFile hotkeyTable(QStringLiteral(":/default_hotkey.json"));
    CHECK(hotkeyTable.open(QIODevice::ReadOnly));
    QSet<QString> ids;
    const auto contexts = QJsonDocument::fromJson(hotkeyTable.readAll()).object();
    for (const auto &context : contexts) {
        const auto commands = context.toObject();
        for (auto it = commands.begin(); it != commands.end(); ++it) ids.insert(it.key());
    }
    CHECK(ids.size() == 91);
    for (const auto &value : hotkeys->rows({}, {})) {
        const auto row = value.toMap();
        if (row.value(QStringLiteral("managed")).toBool())
            ids.remove(row.value(QStringLiteral("command")).toString());
    }
    CHECK(ids.isEmpty());

    HelpOpener opener;
    for (const auto *scheme : {"http", "https", "irc"})
        QDesktopServices::setUrlHandler(QString::fromLatin1(scheme), &opener, "open");
    auto removeHandlers = qScopeGuard([] {
        for (const auto *scheme : {"http", "https", "irc"})
            QDesktopServices::unsetUrlHandler(QString::fromLatin1(scheme));
    });
    auto *grid = item("subtitleGridList");
    CHECK(grid);
    window->requestActivate();
    CHECK(QTest::qWaitForWindowActive(window));
    grid->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_F1);
    CHECK(opener.urls == QList<QUrl>{QUrl("http://docs.aegisub.org/3.2/Main_Page/")});
    for (const auto *command : {"help/video", "help/website", "help/bugs", "help/irc"})
        CHECK(hotkeys->dispatch(QString::fromLatin1(command)));
    CHECK(opener.urls.size() == 5);
    CHECK(opener.urls.at(1) == QUrl("http://docs.aegisub.org/3.2/Visual_Typesetting/"));
    CHECK(opener.urls.at(2) == QUrl("http://www.aegisub.org/"));
    CHECK(opener.urls.at(3) == QUrl("https://github.com/Aegisub/Aegisub/issues"));
    CHECK(opener.urls.at(4) == QUrl("irc://irc.rizon.net/aegisub"));

    auto *exportItem = named("exportSubtitlesMenuItem");
    auto *unsaved = named("unsavedDialog");
    auto *saveAs = named("saveSubtitleAsDialog");
    auto *open = named("openSubtitleDialog");
    CHECK(exportItem && unsaved && saveAs && open);
    CHECK(exportItem->property("text").toString() == QStringLiteral("Export Subtitles..."));
    CHECK(i18n->setLanguage(QStringLiteral("zh_CN")));
    CHECK(unsaved->property("title").toString() == QStringLiteral("未保存的更改"));
    CHECK(named("unsavedMessage") && named("unsavedMessage")->property("text").toString() ==
          QStringLiteral("当前字幕文件有未保存的更改。\n是否先保存更改再继续？"));
    for (const auto &[name, expected] : {std::pair{"unsavedSaveButton", u"保存"},
         {"unsavedDiscardButton", u"放弃"}, {"unsavedCancelButton", u"取消"}}) {
        auto *button = named(name);
        CHECK(button && button->property("text").toString() == QString::fromUtf16(expected));
    }
    const QRegularExpression hanTitle(QStringLiteral("^[\\p{Han}\\p{P}\\s]+$"));
    for (const auto *name : {"openSubtitleDialog", "saveSubtitleAsDialog", "openVideoDialog",
         "openAudioDialog", "timecodeOpenDialog", "timecodeSaveDialog", "keyframeOpenDialog",
         "keyframeSaveDialog", "saveAudioClipDialog", "exportTargetFileDialog", "automationScriptFileDialog"}) {
        auto *dialog = named(name);
        if (!dialog || !hanTitle.match(dialog->property("title").toString()).hasMatch())
            qWarning() << name << (dialog ? dialog->property("title") : QVariant{});
        CHECK(dialog && hanTitle.match(dialog->property("title").toString()).hasMatch());
    }
    CHECK(i18n->setLanguage(QStringLiteral("en_US")));

    QTemporaryDir files;
    CHECK(files.isValid() && document->newDocument());
    editor->setText(QStringLiteral("Stage 28A save"));
    CHECK(document->dirty() && hotkeys->dispatch(QStringLiteral("subtitle/open")) && visible(unsaved));
    evaluate(window, QStringLiteral("unsavedDialog.close(); saveThenContinue()"));
    CHECK(visible(saveAs) && window->property("pendingAfterSave").toString() == QStringLiteral("open"));
    CHECK(qt_test::rejectFileDialog(saveAs));
    CHECK(QTest::qWaitFor([&] { return !visible(unsaved); }));
    CHECK(window->property("pendingAfterSave").toString().isEmpty() && !visible(open));
    CHECK(hotkeys->dispatch(QStringLiteral("subtitle/save/as")) && visible(saveAs));
    CHECK(qt_test::rejectFileDialog(saveAs));
    const auto path = files.filePath(QStringLiteral("manual-save.ass"));
    CHECK(QMetaObject::invokeMethod(window, "finishSaveAs", Q_ARG(QVariant, QVariant(QUrl::fromLocalFile(path)))));
    CHECK(document->filePath() == path && QFile::exists(path) && !visible(open));
    window->setProperty("pendingAfterSave", QStringLiteral("open"));
    CHECK(QMetaObject::invokeMethod(window, "finishSaveAs", Q_ARG(QVariant, QVariant(QUrl("https://invalid.example/sub.ass")))));
    CHECK(window->property("pendingAfterSave").toString().isEmpty() && !visible(open));
    document->clearError();

    CHECK(video->openDummyVideo(640, 360, 24, 144) && audio->openDummyAudio());
    window->setProperty("workspaceLayout", 3);
    window->resize(window->minimumWidth(), 700);
    auto *edit = item("editBox");
    auto *audioPanel = item("audioPanelLoader");
    const auto fullViewFits = [&] {
        return fits(item("editBoxMarginV"), edit) && fits(item("editBoxShowOriginal"), edit) &&
               fits(item("audioSnapKeyframes"), audioPanel) && fits(item("audioVolumeSlider"), audioPanel);
    };
    CHECK(QTest::qWaitFor(fullViewFits));
    const auto artifacts = qEnvironmentVariable("AEGISUB_STAGE28A_SCREENSHOTS");
    if (!artifacts.isEmpty()) {
        QTest::qWait(250);
        CHECK(window->grabWindow().save(QDir(artifacts).filePath(QStringLiteral("after-small-full.png"))));
    }

    const auto menuTest = [&](const char *name, const char *screenshot) {
        auto *menu = named(name);
        if (!menu) return false;
        evaluate(menu, QStringLiteral("popup(120, 80)"));
        const bool fit = QTest::qWaitFor([&] { return menuFits(menu); });
        if (!artifacts.isEmpty()) QTest::qWait(250);
        const bool captured = artifacts.isEmpty() || window->grabWindow().save(QDir(artifacts).filePath(QString::fromLatin1(screenshot)));
        return QMetaObject::invokeMethod(menu, "close") &&
               QTest::qWaitFor([&] { return !visible(menu); }) && fit && captured;
    };
    CHECK(menuTest("videoContextMenu", "after-video-context.png"));
    CHECK(menuTest("subtitleGridRowMenu", "after-grid-context.png"));
    qInfo() << "Stage 28A passed (91/91 default hotkey command IDs, 100.0%)";
    return 0;
}

#include "stage28a_integration_test.moc"
