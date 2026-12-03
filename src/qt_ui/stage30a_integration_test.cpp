#include "viewmodels/document_vm.h"
#include "viewmodels/preferences_vm.h"
#include "viewmodels/styles_vm.h"
#include "viewmodels/translation_service.h"
#include "viewmodels/undo_manager.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QWheelEvent>
#include <QtTest/QTest>

#include <algorithm>

namespace {
#define CHECK(condition) do { if (!(condition)) { \
    qCritical() << "Stage 30A:" << __LINE__ << #condition; return 1; \
} } while (false)

template<class T>
T *vm(QQmlApplicationEngine &engine, const char *name) {
    return qobject_cast<T *>(engine.rootContext()->contextProperty(QString::fromLatin1(name)).value<QObject *>());
}

QVariant evaluate(QObject *scope, const QString &script) {
    QQmlExpression expression(qmlContext(scope), scope, script);
    const auto result = expression.evaluate();
    if (expression.hasError()) qWarning() << expression.error();
    return result;
}

QObject *named(QObject *scope, const char *name) {
    return scope->findChild<QObject *>(QString::fromLatin1(name));
}

QQuickItem *visualItem(QQuickItem *parent, const QString &name) {
    if (parent->objectName() == name) return parent;
    for (auto *child : parent->childItems())
        if (auto *match = visualItem(child, name)) return match;
    return nullptr;
}

QQuickItem *itemProperty(QObject *scope, const char *name) {
    return qobject_cast<QQuickItem *>(scope->property(name).value<QObject *>());
}

void click(QQuickItem *item) {
    const QPointF center(item->width() / 2, item->height() / 2);
    QTest::mouseClick(item->window(), Qt::LeftButton, Qt::NoModifier, item->mapToScene(center).toPoint());
}

bool openList(QObject *combo) {
    auto *indicator = itemProperty(combo, "indicator");
    auto *popup = combo->property("popup").value<QObject *>();
    if (!indicator || !popup) return false;
    // The Preferences form is a ScrollView; scroll the control into view before
    // clicking its indicator (Stage 31B added rows above the font pickers).
    auto *comboItem = qobject_cast<QQuickItem *>(combo);
    QQuickItem *flick = comboItem;
    while (flick && !flick->property("contentY").isValid())
        flick = flick->parentItem();
    if (flick && comboItem) {
        const auto y = comboItem->mapToItem(flick, QPointF(0, 0)).y();
        if (y < 0 || y + comboItem->height() > flick->height()) {
            const auto contentY = flick->property("contentY").toReal();
            flick->setProperty("contentY", std::max(0.0, contentY + y - 30.0));
            QTest::qWait(50);
        }
    }
    click(indicator);
    if (QTest::qWaitFor([&] { return popup->property("opened").toBool(); })) return true;
    qWarning() << "Could not open" << combo->objectName() << "indicator"
               << indicator->mapToScene(QPointF(0, 0)) << indicator->size();
    return false;
}

bool selectFont(QObject *combo, int index) {
    if (!openList(combo)) return false;
    auto *popup = combo->property("popup").value<QObject *>();
    auto *list = itemProperty(popup, "contentItem");
    if (!list || !list->inherits("QQuickListView")) return false;
    evaluate(combo, QStringLiteral("popup.contentItem.positionViewAtIndex(%1, ListView.Center)").arg(index));
    QQuickItem *delegate = nullptr;
    if (!QTest::qWaitFor([&] {
        delegate = qobject_cast<QQuickItem *>(evaluate(combo,
            QStringLiteral("popup.contentItem.itemAtIndex(%1)").arg(index)).value<QObject *>());
        return delegate && delegate->isVisible();
    })) return false;
    click(delegate);
    return QTest::qWaitFor([&] { return !popup->property("visible").toBool(); });
}

void typeFamily(QObject *combo, const QString &family, bool pressReturn) {
    auto *editor = itemProperty(combo, "contentItem");
    editor->forceActiveFocus();
    QGuiApplication::clipboard()->setText(family);
    QTest::keyClick(editor->window(), Qt::Key_A, Qt::ControlModifier);
    QTest::keyClick(editor->window(), Qt::Key_V, Qt::ControlModifier);
    if (pressReturn) QTest::keyClick(editor->window(), Qt::Key_Return);
}

bool capture(QQuickWindow *window, const char *name) {
    const auto artifacts = qEnvironmentVariable("AEGISUB_STAGE30A_SCREENSHOTS");
    if (artifacts.isEmpty()) return true;
    QTest::qWait(250);
    return window->grabWindow().save(QDir(artifacts).filePath(QString::fromLatin1(name)));
}
} // namespace

int runStage30AIntegrationTest(QQmlApplicationEngine &engine) {
    auto *main = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    auto *i18n = vm<TranslationService>(engine, "i18n");
    auto *document = vm<DocumentViewModel>(engine, "documentVM");
    auto *styles = vm<StylesViewModel>(engine, "stylesVM");
    auto *undo = vm<UndoManager>(engine, "undoVM");
    auto *preferences = vm<PreferencesViewModel>(engine, "preferencesVM");
    CHECK(main && i18n && document && styles && undo && preferences);

    QTemporaryDir temp;
    CHECK(temp.isValid());
    QFile fixture(temp.filePath(QStringLiteral("fonts.ass")));
    CHECK(fixture.open(QIODevice::WriteOnly));
    CHECK(fixture.write(
        "[Script Info]\nScriptType: v4.00+\n\n[V4+ Styles]\n"
        "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
        "Style: Default,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1\n"
        "Style: Other,Stage30A Remote Typeface,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1\n"
        "\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
        "Dialogue: 0,0:00:00.00,0:00:05.00,Default,,0,0,0,,Stage 30A\n") > 0);
    fixture.close();
    CHECK(document->openLocalPath(fixture.fileName()));
    styles->setFontName(QStringLiteral("Stage30A dirty fixture"));
    CHECK(document->dirty());
    evaluate(main, QStringLiteral("requestAction('new')"));
    auto *dialog = named(main, "unsavedDialog");
    CHECK(dialog && QTest::qWaitFor([&] { return dialog->property("opened").toBool(); }));
    const auto guard = [&] {
        return QStringList{dialog->property("title").toString(),
            named(main, "unsavedMessage")->property("text").toString(),
            named(main, "unsavedSaveButton")->property("text").toString(),
            named(main, "unsavedDiscardButton")->property("text").toString(),
            named(main, "unsavedCancelButton")->property("text").toString()};
    };
    const QStringList english{QStringLiteral("Unsaved Changes"),
        QStringLiteral("The current subtitle file has unsaved changes.\nDo you want to save them before continuing?"),
        QStringLiteral("Save"), QStringLiteral("Discard"), QStringLiteral("Cancel")};
    const QStringList chinese{QStringLiteral("未保存的更改"),
        QStringLiteral("当前字幕文件有未保存的更改。\n是否先保存更改再继续？"),
        QStringLiteral("保存"), QStringLiteral("放弃"), QStringLiteral("取消")};
    CHECK(i18n->setLanguage(QStringLiteral("en_US")) && guard() == english);
    CHECK(capture(main, "unsaved-en_US.png"));
    CHECK(i18n->setLanguage(QStringLiteral("zh_CN")) && guard() == chinese);
    CHECK(capture(main, "unsaved-zh_CN.png"));
    const auto previousCatalogs = qgetenv("AEGISUB_PO_DIR");
    qputenv("AEGISUB_PO_DIR", temp.path().toUtf8());
    TranslationService withoutCatalog;
    if (previousCatalogs.isNull()) qunsetenv("AEGISUB_PO_DIR");
    else qputenv("AEGISUB_PO_DIR", previousCatalogs);
    CHECK(withoutCatalog.language() == QStringLiteral("zh_CN"));
    for (qsizetype index = 0; index < english.size(); ++index)
        CHECK(withoutCatalog.t(english[index]) == chinese[index]);
    click(qobject_cast<QQuickItem *>(named(main, "unsavedCancelButton")));
    CHECK(QTest::qWaitFor([&] { return !dialog->property("visible").toBool(); }));
    undo->undo();
    CHECK(!document->dirty() && !undo->canUndo());

    CHECK(QMetaObject::invokeMethod(main, "openStyles"));
    auto *styleWindow = qobject_cast<QQuickWindow *>(main->property("stylesWindow").value<QObject *>());
    CHECK(styleWindow && QTest::qWaitForWindowExposed(styleWindow) && QTest::qWaitForWindowActive(styleWindow));
    auto *font = named(styleWindow, "stylesFontCombo");
    CHECK(font && font->property("editable").toBool());
    auto expectedFamilies = QFontDatabase::families();
    expectedFamilies.removeDuplicates();
    expectedFamilies.sort(Qt::CaseInsensitive);
    const auto families = preferences->installedFontFamilies();
    qInfo() << "Font families (Qt / ViewModel / ComboBox):" << expectedFamilies.size() << families.size()
            << font->property("count").toInt();
    CHECK(!families.isEmpty() && families == expectedFamilies);
    CHECK(QTest::qWaitFor([&] { return font->property("count").toInt() == families.size(); }));
    CHECK(font->property("editText").toString() == QStringLiteral("Arial"));
    CHECK(capture(styleWindow, "styles-zh_CN-closed.png"));
    CHECK(openList(font) && capture(styleWindow, "styles-zh_CN-font-list.png"));
    auto *popup = font->property("popup").value<QObject *>();
    auto *list = itemProperty(popup, "contentItem");
    CHECK(list && list->inherits("QQuickListView"));
    const int highlighted = font->property("highlightedIndex").toInt();
    const auto arrow = highlighted + 1 < families.size() ? Qt::Key_Down : Qt::Key_Up;
    QTest::keyClick(styleWindow, arrow);
    CHECK(font->property("highlightedIndex").toInt() == highlighted + (arrow == Qt::Key_Down ? 1 : -1));
    if (families.size() > 8) {
        const auto initialY = list->property("contentY").toReal();
        const auto position = list->mapToScene(QPointF(list->width() / 2, list->height() / 2));
        QWheelEvent wheel(position, styleWindow->mapToGlobal(position.toPoint()), {}, QPoint(0, -360),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(styleWindow, &wheel);
        CHECK(QTest::qWaitFor([&] { return list->property("contentY").toReal() > initialY; }));
    }
    QTest::keyClick(styleWindow, Qt::Key_Escape);
    CHECK(QTest::qWaitFor([&] { return !popup->property("visible").toBool(); }));

    const int index = families.indexOf(QStringLiteral("Arial")) == 0 ? families.size() - 1 : 0;
    CHECK(families.at(index) != QStringLiteral("Arial") && selectFont(font, index));
    CHECK(styles->fontName() == families.at(index) && document->dirty() && undo->canUndo());
    undo->undo();
    CHECK(!document->dirty() && !undo->canUndo() && font->property("editText").toString() == QStringLiteral("Arial"));
    const auto custom = QStringLiteral("Stage30A Uninstalled Family");
    CHECK(!families.contains(custom, Qt::CaseInsensitive));
    typeFamily(font, custom, true);
    CHECK(styles->fontName() == custom && font->property("editText").toString() == custom);
    styles->setCurrentIndex(1);
    CHECK(font->property("editText").toString() == QStringLiteral("Stage30A Remote Typeface"));
    styles->setCurrentIndex(0);
    CHECK(font->property("editText").toString() == custom && font->property("currentIndex").toInt() == -1);
    CHECK(document->saveFile() && document->openLocalPath(fixture.fileName()) && styles->fontName() == custom);
    CHECK(styleWindow->close());

    preferences->setPreferencePage(4);
    evaluate(main, QStringLiteral("openWindow('preferences')"));
    auto *prefsWindow = qobject_cast<QQuickWindow *>(main->property("preferencesWindow").value<QObject *>());
    CHECK(prefsWindow && QTest::qWaitForWindowExposed(prefsWindow) && QTest::qWaitForWindowActive(prefsWindow));
    auto *edit = visualItem(prefsWindow->contentItem(), QStringLiteral("Subtitle/Edit Box/Font Face"));
    auto *grid = visualItem(prefsWindow->contentItem(), QStringLiteral("Subtitle/Grid/Font Face"));
    CHECK(edit && grid && edit->property("count").toInt() == families.size() && grid->property("count").toInt() == families.size());
    CHECK(capture(prefsWindow, "preferences-zh_CN.png"));
    CHECK(selectFont(edit, index));
    CHECK(preferences->editFontFace() == families.at(index));
    CHECK(selectFont(grid, index));
    CHECK(preferences->gridFontFace() == families.at(index));
    typeFamily(edit, custom, false);
    itemProperty(grid, "contentItem")->forceActiveFocus();
    CHECK(preferences->editFontFace() == custom);
    QFile config(preferences->configFilePath());
    CHECK(config.open(QIODevice::ReadOnly));
    const auto subtitle = QJsonDocument::fromJson(config.readAll()).object().value(QStringLiteral("Subtitle")).toObject();
    CHECK(subtitle.value(QStringLiteral("Edit Box")).toObject().value(QStringLiteral("Font Face")).toString() == custom);
    CHECK(subtitle.value(QStringLiteral("Grid")).toObject().value(QStringLiteral("Font Face")).toString() == families.at(index));
    qInfo() << "Stage 30A passed with" << families.size() << "font families";
    return 0;
}
