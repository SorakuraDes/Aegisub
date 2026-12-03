#include "../ass_dialogue.h"
#include "../options.h"

#include "aegisub_core.h"
#include "viewmodels/document_vm.h"
#include "viewmodels/hotkey_vm.h"
#include "viewmodels/styles_vm.h"
#include "viewmodels/subtitle_grid_model.h"
#include "viewmodels/theme_vm.h"
#include "viewmodels/translation_service.h"
#include "viewmodels/undo_manager.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>

#include <algorithm>
#include <cmath>

namespace {
#define CHECK(condition) do { \
    if (!(condition)) { \
        qCritical() << "Stage 29B:" << __LINE__ << #condition; \
        return 1; \
    } \
} while (false)

const auto catalog = QStringLiteral("\u526a\u8f91_A_");
constexpr auto autoSave = "Path/Auto/Save";
constexpr auto autoBackup = "Path/Auto/Backup";
constexpr auto defaultCatalog = "Subtitle Format/ASS/Default Style Catalog";

template<class T>
T *vm(QQmlApplicationEngine &engine, const char *name) {
    return qobject_cast<T *>(engine.rootContext()->contextProperty(QString::fromLatin1(name)).value<QObject *>());
}

bool writeFile(const QString &path, const QByteArray &data) {
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

QByteArray readFile(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

QByteArray subtitle(const QByteArray &text, const QList<QPair<QByteArray, int>> &styles) {
    QByteArray result =
        "[Script Info]\nScriptType: v4.00+\nPlayResX: 640\nPlayResY: 360\n"
        "[V4+ Styles]\n"
        "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, "
        "Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, "
        "Alignment, MarginL, MarginR, MarginV, Encoding\n";
    for (const auto &item : styles)
        result += "Style: " + item.first + ",Arial," + QByteArray::number(item.second)
            + ",&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,10,10,10,1\n";
    result += "[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
              "Dialogue: 0,0:00:00.00,0:00:05.00,Default,,0,0,0,," + text + "\n";
    return result;
}

bool visible(QObject *object, bool expected = true) {
    return object && QTest::qWaitFor([&] { return object->property("visible").toBool() == expected; });
}

QObject *named(QObject *parent, const char *name) {
    return parent ? parent->findChild<QObject *>(QString::fromLatin1(name)) : nullptr;
}

bool click(QObject *object) {
    return object && object->property("enabled").toBool() && QMetaObject::invokeMethod(object, "clicked");
}

QQuickItem *visualItem(QQuickItem *parent, const QString &name) {
    if (parent->objectName() == name) return parent;
    for (auto *child : parent->childItems())
        if (auto *found = visualItem(child, name)) return found;
    return nullptr;
}

bool selectRow(QObject *list, int row, int modifiers = 0) {
    return list && QMetaObject::invokeMethod(list, "choose", Q_ARG(QVariant, QVariant(row)),
                                                      Q_ARG(QVariant, QVariant(modifiers)));
}

bool setMtime(const QString &path, const QDateTime &time) {
    QFile file(path);
    return file.open(QIODevice::ReadWrite) && file.setFileTime(time, QFileDevice::FileModificationTime);
}

double contrast(const QColor &foreground, const QColor &background) {
    const auto luminance = [](const QColor &color) {
        const auto linear = [](double c) { return c <= .04045 ? c / 12.92 : std::pow((c + .055) / 1.055, 2.4); };
        return .2126 * linear(color.redF()) + .7152 * linear(color.greenF()) + .0722 * linear(color.blueF());
    };
    const auto a = luminance(foreground);
    const auto b = luminance(background);
    return (std::max(a, b) + .05) / (std::min(a, b) + .05);
}
} // namespace

int runStage29BIntegrationTest(QQmlApplicationEngine &engine, bool restart) {
    auto *document = vm<DocumentViewModel>(engine, "documentVM");
    auto *hotkeys = vm<HotkeyViewModel>(engine, "hotkeyVM");
    auto *styles = vm<StylesViewModel>(engine, "stylesVM");
    auto *undo = vm<UndoManager>(engine, "undoVM");
    auto *grid = vm<SubtitleGridModel>(engine, "gridModel");
    auto *theme = vm<ThemeViewModel>(engine, "themeVM");
    auto *i18n = vm<TranslationService>(engine, "i18n");
    auto *main = qobject_cast<QQuickWindow *>(engine.rootObjects().front());
    CHECK(document && hotkeys && styles && undo && grid && theme && i18n && main);
    const QDir user(QFileInfo(aegisub_qt::OptionsFilePath()).absolutePath());
    CHECK(user.dirName() == ".qt_user");
    const auto catalogFile = user.filePath("catalog/" + catalog + ".sty");
    const auto stored = user.filePath("stored.ass");
    const auto fontSize = [&](const QString &name) {
        styles->setCurrentIndex(styles->styleNames().indexOf(name));
        return styles->name() == name ? styles->fontSize() : -1.;
    };

    if (restart) {
        CHECK(document->newDocument());
        CHECK(fontSize("Default") == 31 && fontSize("Extra") == 32);
        CHECK(document->openLocalPath(stored) && styles->openCatalogs());
        CHECK(styles->catalog() == catalog && styles->storageNames() == QStringList({"Default", "Extra", "Title"}));
        CHECK(!undo->canUndo());
        qInfo() << "Stage 29B catalog restart passed";
        return 0;
    }

    OPT_SET("App/Auto/Backup")->SetBool(false);
    CHECK(hotkeys->dispatch("tool/style/manager"));
    auto *manager = qobject_cast<QQuickWindow *>(main->property("stylesWindow").value<QObject *>());
    CHECK(visible(manager));
    auto *storageList = visualItem(manager->contentItem(), "storageStyleList");
    auto *scriptList = visualItem(manager->contentItem(), "scriptStyleList");
    CHECK(storageList && scriptList);
    if (styles->catalog() != "Default" || styles->storageNames() != QStringList{"Default"})
        qCritical() << "Default catalog state" << styles->catalogs() << styles->catalog()
                    << styles->storageNames() << styles->lastError();
    CHECK(styles->catalog() == "Default" && styles->storageNames() == QStringList{"Default"});
    CHECK(readFile(user.filePath("catalog/Default.sty")).startsWith("\xEF\xBB\xBFStyle: "));
    CHECK(!styles->deleteCatalog());
    CHECK(styles->createCatalog(QStringLiteral("\u526a\u8f91:A?")) && styles->catalog() == catalog);
    CHECK(!styles->createCatalog(QStringLiteral("\u526a\u8f91_a_")) && styles->catalogs().size() == 2);
    CHECK(styles->createCatalog("Disposable") && styles->deleteCatalog() && styles->catalogs().size() == 2);
    CHECK(!QFileInfo::exists(user.filePath("catalog/Disposable.sty")));
    CHECK(styles->selectCatalog(catalog) && !undo->canUndo());
    const auto newStorageStyle = [&](const QString &name, double size) {
        if (!styles->beginEdit(true, -1, false)) return false;
        styles->setName(name);
        styles->setFontSize(size);
        return styles->applyEdit();
    };
    CHECK(newStorageStyle("Title", 36));
    CHECK(newStorageStyle("Default", 31));
    CHECK(newStorageStyle("Extra", 32));
    CHECK(styles->sortStyles(true) && styles->storageNames() == QStringList({"Default", "Extra", "Title"}));
    CHECK(styles->beginEdit(true, 0, true));
    styles->setName("Draft");
    styles->cancelEdit();
    CHECK(!styles->storageNames().contains("Draft") && !undo->canUndo());

    const auto active = user.filePath("project/current.ass");
    CHECK(writeFile(active, subtitle("Current", {{"Default", 20}, {"Title", 24}})));
    CHECK(document->openLocalPath(active));
    CHECK(styles->selectCatalog(catalog));
    CHECK(selectRow(storageList, 0) && selectRow(storageList, 2, Qt::ShiftModifier));
    CHECK(storageList->property("selectedRows").toList().size() == 3);
    auto *toScript = visualItem(manager->contentItem(), "copyToCurrentScript");
    auto *conflict = named(manager, "styleConflictDialog");
    CHECK(click(toScript) && styles->conflictName() == "Default" && visible(conflict));
    CHECK(styles->resolveConflict(true) && styles->conflictName() == "Title");
    CHECK(!undo->canUndo());
    CHECK(styles->resolveConflict(false) && visible(conflict, false));
    CHECK(fontSize("Default") == 31 && fontSize("Title") == 24 && fontSize("Extra") == 32);
    CHECK(undo->canUndo() && readFile(catalogFile).contains("Extra,Arial,32,"));
    undo->undo();
    CHECK(!undo->canUndo() && fontSize("Default") == 20 && !styles->styleNames().contains("Extra"));

    CHECK(selectRow(scriptList, 0) && selectRow(scriptList, 1, Qt::ControlModifier));
    auto *toStorage = visualItem(manager->contentItem(), "copyToStorage");
    CHECK(click(toStorage) && styles->conflictName() == "Default");
    CHECK(styles->resolveConflict(false) && styles->conflictName() == "Title");
    CHECK(styles->resolveConflict(true) && visible(conflict, false) && !undo->canUndo());
    const auto libraryBeforeUndo = readFile(catalogFile);
    CHECK(libraryBeforeUndo.contains("Default,Arial,31,") && libraryBeforeUndo.contains("Title,Arial,24,"));

    const auto external = user.filePath("external.ass");
    CHECK(writeFile(external, subtitle("Imported", {{"Default", 42}, {"Title", 88}, {"Caption", 48}})));
    CHECK(QMetaObject::invokeMethod(manager, "openImportSelection",
          Q_ARG(QVariant, QVariant(QUrl::fromLocalFile(external)))));
    CHECK(visible(named(manager, "styleImportSelectionDialog")) && styles->importNames().size() == 3);
    auto *importList = named(manager, "styleImportList");
    CHECK(selectRow(importList, 0) && selectRow(importList, 2, Qt::ShiftModifier));
    CHECK(click(named(manager, "confirmStyleImportButton")) && styles->conflictName() == "Default");
    CHECK(styles->resolveConflict(true) && styles->conflictName() == "Title");
    CHECK(styles->resolveConflict(false) && visible(conflict, false));
    CHECK(fontSize("Default") == 42 && fontSize("Title") == 24 && fontSize("Caption") == 48);
    undo->undo();
    CHECK(!undo->canUndo() && fontSize("Default") == 20 && !styles->styleNames().contains("Caption"));

    CHECK(styles->beginEdit(false, 0, false));
    styles->setFontName("Consolas");
    styles->setFontSize(67);
    CHECK(!undo->canUndo() && styles->applyEdit());
    CHECK(fontSize("Default") == 67 && styles->fontName() == "Consolas");
    undo->undo();
    CHECK(!undo->canUndo() && fontSize("Default") == 20 && styles->fontName() == "Arial");
    CHECK(readFile(catalogFile) == libraryBeforeUndo && styles->catalog() == catalog);

    CHECK(document->saveLocalPath(stored));
    CHECK(readFile(stored).contains("Last Style Storage: " + catalog.toUtf8()));
    CHECK(document->openLocalPath(stored) && styles->catalog() == catalog);
    OPT_SET(defaultCatalog)->SetString(catalog.toStdString());
    CHECK(aegisub_qt::FlushOptions());
    QProcess child;
    child.setProcessChannelMode(QProcess::ForwardedChannels);
    child.start(QCoreApplication::applicationFilePath(), {"--stage29b-restart"});
    CHECK(child.waitForFinished(20000) && child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0);

    const auto scriptName = QStringLiteral("\u5b57\u5e55.ass");
    const auto baseName = QFileInfo(scriptName).completeBaseName();
    const auto seconds = user.filePath("autosave/" + scriptName + ".2026-06-01-09-05-10.AUTOSAVE.ass");
    const auto millis = user.filePath("autosave/" + scriptName + ".2026-06-01-09-05-10-123.AUTOSAVE.ass");
    const auto backup = user.filePath("autoback/" + baseName + ".ORIGINAL.ass");
    const auto recovered = user.filePath("recovered/" + baseName + ".2026-05-01-09-05-10.ass");
    const auto invalid = user.filePath("autosave/broken.2026-99-01-00-00-00.AUTOSAVE.ass");
    const auto ignored = user.filePath("autosave/ignored.ass");
    const auto nested = user.filePath("autosave/nested/test.AUTOSAVE.ass");
    const auto sample = subtitle("Recovery", {{"Default", 20}});
    CHECK(writeFile(seconds, sample) && writeFile(millis, sample) && writeFile(backup, sample) &&
          writeFile(recovered, sample) && writeFile(invalid, sample) && writeFile(ignored, sample) &&
          writeFile(nested, sample));
    const auto fallback = QDateTime(QDate(2026, 4, 1), QTime(13, 20, 0));
    CHECK(setMtime(invalid, fallback) && setMtime(backup, fallback.addMonths(1)));
    CHECK(setMtime(millis, fallback)); // file mtime would put this version last
    const auto groups = document->autosaveGroups();
    CHECK(groups.size() >= 2 && groups.front().toMap().value("name") == scriptName);
    const auto versions = groups.front().toMap().value("versions").toList();
    CHECK(versions.size() == 4 && versions[0].toMap().value("path") == millis &&
          versions[1].toMap().value("path") == seconds);
    CHECK(versions[0].toMap().value("modifiedMs").toLongLong() -
          versions[1].toMap().value("modifiedMs").toLongLong() == 123);
    auto *recovery = named(main, "autosaveDialog");
    CHECK(recovery && manager->close());
    CHECK(!document->openAutosave(ignored) && !document->openAutosave(nested));
    const auto broken = std::find_if(groups.begin(), groups.end(), [](const QVariant &entry) {
        return entry.toMap().value("name").toString().startsWith("broken.");
    });
    CHECK(broken != groups.end());
    CHECK(broken->toMap().value("versions").toList().front().toMap().value("modifiedMs").toLongLong()
          == fallback.toMSecsSinceEpoch());
    QSignalSpy opened(document, &DocumentViewModel::fileOpened);
    QSignalSpy media(document, &DocumentViewModel::linkedMediaRequested);
    QSignalSpy aboutToReload(document, &DocumentViewModel::documentAboutToReload);
    for (const auto &path : {millis, backup, recovered}) {
        CHECK(grid->insertAfter(0) >= 0 && document->dirty());
        CHECK(hotkeys->dispatch("subtitle/open/autosave") && visible(recovery));
        const auto shown = recovery->property("versions").toList();
        const auto selected = std::find_if(shown.begin(), shown.end(), [&](const QVariant &item) {
            return item.toMap().value("path") == path;
        });
        CHECK(selected != shown.end() && recovery->setProperty("selectedVersion", int(selected - shown.begin())));
        CHECK(click(named(recovery, "autosaveOpenButton")) && visible(named(main, "unsavedDialog")));
        CHECK(document->dirty() && aboutToReload.count() == 0);
        CHECK(click(named(main, "unsavedDiscardButton")) && visible(named(main, "unsavedDialog"), false));
        CHECK(document->filePath().isEmpty() && grid->lineCount() == 1 && opened.isEmpty() && media.isEmpty());
        CHECK(!document->saveFile() && !document->saveLocalPath(path) && readFile(path) == sample);
        auto *saveAs = named(main, "saveSubtitleAsDialog");
        CHECK(hotkeys->dispatch("subtitle/save") && visible(saveAs));
        CHECK(QMetaObject::invokeMethod(saveAs, "close") && visible(saveAs, false));
        CHECK(document->saveLocalPath(user.filePath("copy.ass")) && readFile(path) == sample);
        aboutToReload.clear();
    }

    CHECK(document->openLocalPath(active));
    OPT_SET(autoSave)->SetString("?script/\xe4\xb8\xb4\xe6\x97\xb6");
    OPT_SET(autoBackup)->SetString("backups");
    const auto relativeSave = QFileInfo(active).absoluteDir().filePath(QStringLiteral("\u4e34\u65f6/test.AUTOSAVE.ass"));
    const auto relativeBackup = QFileInfo(active).absoluteDir().filePath("backups/test.ORIGINAL.ass");
    OPT_SET("App/Auto/Backup")->SetBool(true);
    CHECK(document->openLocalPath(active));
    const auto writtenBackup = QFileInfo(active).absoluteDir().filePath("backups/current.ORIGINAL.ass");
    CHECK(readFile(writtenBackup) == readFile(active));
    CHECK(writeFile(relativeSave, sample) && writeFile(relativeBackup, sample));
    const auto hasVersion = [&](const QString &path) {
        const auto files = document->autosaveFiles();
        return std::any_of(files.begin(), files.end(), [&](const QVariant &version) {
            return version.toMap().value("path") == path;
        });
    };
    CHECK(hasVersion(relativeSave) && hasVersion(relativeBackup));
    OPT_SET(autoSave)->SetString("");
    const auto alongside = QFileInfo(active).absoluteDir().filePath("test.AUTOSAVE.ass");
    CHECK(writeFile(alongside, sample) && hasVersion(alongside));
    OPT_SET(autoSave)->SetString("?user/missing");
    OPT_SET(autoBackup)->SetString("?user/also-missing");
    CHECK(!hasVersion(alongside) && !hasVersion(relativeBackup) && hasVersion(recovered));
    OPT_SET(autoSave)->SetString("?script/autosave");
    CHECK(document->newDocument());
    CHECK(grid->insertAfter(0) >= 0 && document->dirty());
    CHECK(hasVersion(millis));
    CHECK(hotkeys->dispatch("subtitle/open/autosave") && visible(recovery));
    CHECK(recovery->property("selectedPath") == millis && click(named(recovery, "autosaveOpenButton")));
    CHECK(visible(named(main, "unsavedDialog")) && click(named(main, "unsavedSaveButton")));
    auto *saveAs = named(main, "saveSubtitleAsDialog");
    CHECK(visible(saveAs));
    const auto savedElsewhere = user.filePath("project/before-recovery.ass");
    CHECK(QMetaObject::invokeMethod(main, "finishSaveAs", Q_ARG(QVariant, QVariant(QUrl::fromLocalFile(savedElsewhere)))));
    CHECK(QMetaObject::invokeMethod(saveAs, "close") && visible(saveAs, false));
    CHECK(QFileInfo::exists(savedElsewhere) && document->filePath().isEmpty() && grid->lineCount() == 1);
    CHECK(readFile(millis) == sample);
    OPT_SET(autoSave)->SetString("?user/autosave");
    OPT_SET(autoBackup)->SetString("?user/autoback");
    OPT_SET("App/Auto/Backup")->SetBool(false);
    CHECK(document->openLocalPath(active));

    const auto shots = qEnvironmentVariable("AEGISUB_STAGE29B_SCREENSHOTS");
    if (!shots.isEmpty()) {
        CHECK(QDir().mkpath(shots));
        for (const auto &locale : {QStringLiteral("en_US"), QStringLiteral("zh_CN")}) {
            CHECK(i18n->setLanguage(locale));
            for (const bool dark : {false, true}) {
                theme->setDarkMode(dark);
                CHECK(hotkeys->dispatch("tool/style/manager") && visible(manager) && styles->selectCatalog(catalog));
                CHECK(selectRow(storageList, 0) && selectRow(storageList, 1, Qt::ControlModifier));
                CHECK(selectRow(scriptList, 1));
                QTest::qWait(130);
                const auto suffix = locale + (dark ? "-dark.png" : "-light.png");
                const auto stylesImage = manager->grabWindow();
                CHECK(!stylesImage.isNull() && stylesImage.save(QDir(shots).filePath("styles-" + suffix)));
                CHECK(manager->close());
                CHECK(hotkeys->dispatch("subtitle/open/autosave") && visible(recovery));
                QTest::qWait(160);
                const auto whole = main->grabWindow();
                auto *background = recovery->property("background").value<QQuickItem *>();
                CHECK(!whole.isNull() && background);
                const auto rect = background->mapRectToScene(background->boundingRect());
                const auto dpi = whole.devicePixelRatio();
                const QRect crop = QRectF(rect.topLeft() * dpi, rect.size() * dpi).toAlignedRect();
                CHECK(whole.rect().contains(crop) && whole.copy(crop).save(QDir(shots).filePath("autosave-" + suffix)));
                const auto ratio = [&](const char *front, const char *back) {
                    return contrast(theme->property(front).value<QColor>(), theme->property(back).value<QColor>());
                };
                qInfo() << suffix << "text / selection / primary contrast"
                        << ratio("onSurface", "surfaceContainerLow")
                        << ratio("onPrimaryContainer", "primaryContainer") << ratio("onPrimary", "primary");
                CHECK(ratio("onSurface", "surfaceContainerLow") >= 4.5 &&
                      ratio("onPrimaryContainer", "primaryContainer") >= 4.5 && ratio("onPrimary", "primary") >= 4.5);
                CHECK(click(named(recovery, "autosaveCancelButton")) && visible(recovery, false));
            }
        }
    }
    qInfo() << "Stage 29B integration passed";
    return 0;
}
