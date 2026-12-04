#include "automation/automation_vm.h"
#include "viewmodels/document_vm.h"
#include "viewmodels/preferences_vm.h"
#include "stage17a_attachments_test.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QUrl>

namespace {
using namespace stage17a_attachments_test;

#define CHECK(condition, message) do { if (!(condition)) { \
    qCritical() << "Stage 31C-4:" << __LINE__ << message; return 1; \
} } while (false)

bool writeLuaMacro(const QString &path, const QString &name) {
    const QByteArray code = QStringLiteral(
        "script_name = \"%1\"\n"
        "script_description = \"Stage 31C-4 %1\"\n"
        "function run_macro(subs, sel) end\n"
        "aegisub.register_macro(\"%1\", \"test\", run_macro)\n").arg(name).toUtf8();
    return writeBytes(path, code);
}

bool hasMenuTitle(const QVariantList &items, const QString &title) {
    for (const auto &item : items) {
        const auto map = item.toMap();
        if (map.value(QStringLiteral("title")).toString() == title)
            return true;
        if (hasMenuTitle(map.value(QStringLiteral("children")).toList(), title))
            return true;
    }
    return false;
}
} // namespace

int runStage31C4IntegrationTest(QQmlApplicationEngine &engine) {
    auto *context = engine.rootContext();
    const auto vm = [&](const char *name) { return object(context->contextProperty(QLatin1String(name))); };
    auto *prefs = qobject_cast<PreferencesViewModel *>(vm("preferencesVM"));
    auto *docVM = qobject_cast<DocumentViewModel *>(vm("documentVM"));
    auto *autoVM = qobject_cast<aegisub_qt::automation::AutomationViewModel *>(vm("automationVM"));
    CHECK(prefs && docVM && autoVM, "missing production VMs");
    CHECK(prefs->setOption(QStringLiteral("App/Auto/Load Linked Files"), 0), "cannot disable linked-file prompt");

    QTemporaryDir root;
    CHECK(root.isValid(), "cannot create temp dir");
    const QDir rootDir(root.path());
    const QString baseDir = rootDir.filePath(QStringLiteral("base_scripts"));
    const QString assDir = rootDir.filePath(QStringLiteral("sub_dir"));
    const QString otherDir = rootDir.filePath(QStringLiteral("external_dir"));
    CHECK(rootDir.mkpath(QStringLiteral("base_scripts")) &&
          rootDir.mkpath(QStringLiteral("sub_dir")) &&
          rootDir.mkpath(QStringLiteral("external_dir")),
          "cannot create test subdirectories");

    const QString baseLua = QDir(baseDir).filePath(QStringLiteral("base_macro.lua"));
    const QString localLua = QDir(assDir).filePath(QStringLiteral("local_macro.lua"));
    const QString absLua = QDir(otherDir).filePath(QStringLiteral("abs_macro.lua"));
    CHECK(writeLuaMacro(baseLua, QStringLiteral("Stage31C4BaseMacro")) &&
          writeLuaMacro(localLua, QStringLiteral("Stage31C4LocalMacro")) &&
          writeLuaMacro(absLua, QStringLiteral("Stage31C4AbsMacro")),
          "cannot write Lua fixtures");

    CHECK(prefs->setOption(QStringLiteral("Path/Automation/Base"), baseDir),
          "cannot set Path/Automation/Base");

    const QString assPath = QDir(assDir).filePath(QStringLiteral("test31c4.ass"));
    const QString assContent = QStringLiteral(
        "[Script Info]\n"
        "ScriptType: v4.00+\n"
        "[Aegisub Project Garbage]\n"
        "Automation Scripts: $base_macro.lua|~local_macro.lua|/%1\n"
        "[V4+ Styles]\n"
        "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
        "Style: Default,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,10,10,10,1\n"
        "[Events]\n"
        "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
        "Dialogue: 0,0:00:00.00,0:00:02.00,Default,,0,0,0,,Line 1\n")
        .arg(QDir::fromNativeSeparators(absLua));
    CHECK(writeBytes(assPath, assContent.toUtf8()), "cannot write test ASS file");

    CHECK(docVM->openLocalPath(assPath), "cannot open test ASS file");
    QCoreApplication::processEvents();

    auto findLocalCount = [&]() {
        int count = 0;
        for (const auto &entry : autoVM->scripts()) {
            if (!entry.toMap().value(QStringLiteral("autoload")).toBool())
                ++count;
        }
        return count;
    };
    auto findScript = [&](const QString &fileName) -> QVariantMap {
        for (const auto &entry : autoVM->scripts()) {
            const auto map = entry.toMap();
            if (map.value(QStringLiteral("fileName")).toString() == fileName)
                return map;
        }
        return {};
    };

    CHECK(findLocalCount() == 3, "expected 3 local scripts, got" << findLocalCount());
    for (const auto *fname : {"base_macro.lua", "local_macro.lua", "abs_macro.lua"}) {
        const auto s = findScript(QString::fromLatin1(fname));
        CHECK(!s.isEmpty() && !s.value(QStringLiteral("autoload")).toBool() &&
              s.value(QStringLiteral("error")).toString().isEmpty(),
              "local script missing or failed to load:" << fname << s);
    }
    CHECK(hasMenuTitle(autoVM->menu(), QStringLiteral("Stage31C4BaseMacro")) &&
          hasMenuTitle(autoVM->menu(), QStringLiteral("Stage31C4LocalMacro")) &&
          hasMenuTitle(autoVM->menu(), QStringLiteral("Stage31C4AbsMacro")),
          "local script macros missing from Automation menu");

    // Remove the first local script, verify menu updates and re-add it via addScripts,
    // then save and verify '$' / '~' encoding in [Aegisub Project Garbage].
    int baseIndex = -1;
    const auto allScripts = autoVM->scripts();
    for (int i = 0; i < allScripts.size(); ++i) {
        if (allScripts[i].toMap().value(QStringLiteral("fileName")).toString() == QStringLiteral("base_macro.lua")) {
            baseIndex = i;
            break;
        }
    }
    CHECK(baseIndex >= 0, "cannot find base_macro.lua index");
    autoVM->removeScript(baseIndex);
    QCoreApplication::processEvents();
    CHECK(findLocalCount() == 2 && !hasMenuTitle(autoVM->menu(), QStringLiteral("Stage31C4BaseMacro")),
          "removeScript did not unload base_macro.lua");

    autoVM->addScripts({QUrl::fromLocalFile(baseLua)});
    QCoreApplication::processEvents();
    CHECK(findLocalCount() == 3 && hasMenuTitle(autoVM->menu(), QStringLiteral("Stage31C4BaseMacro")),
          "addScripts did not reload base_macro.lua");

    CHECK(docVM->saveFile(), "cannot save test ASS file");
    QFile savedFile(assPath);
    CHECK(savedFile.open(QIODevice::ReadOnly), "cannot read saved ASS file");
    const QString savedText = QString::fromUtf8(savedFile.readAll());
    CHECK(savedText.contains(QStringLiteral("$base_macro.lua")) &&
          savedText.contains(QStringLiteral("~local_macro.lua")),
          "saved ASS missing $base_macro.lua or ~local_macro.lua:" << savedText);

    // Creating a new clean document clears local scripts while preserving autoload scripts.
    const int totalBefore = autoVM->scripts().size();
    docVM->newDocument();
    QCoreApplication::processEvents();
    CHECK(findLocalCount() == 0 && autoVM->scripts().size() == totalBefore - 3,
          "newDocument did not clear local scripts");

    qInfo() << "Stage 31C-4 passed";
    return 0;
}
