#include "viewmodels/preferences_vm.h"
#include "viewmodels/hotkey_vm.h"
#include "stage17a_attachments_test.h"
#include "preferences_manifest.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QUrl>

namespace {
using namespace stage17a_attachments_test;

#define CHECK(condition, message) do { if (!(condition)) { \
    qCritical() << "Stage 31A:" << __LINE__ << message; return 1; \
} } while (false)

QVariant configValue(const PreferencesViewModel &prefs, const char *key) {
    QFile file(prefs.configFilePath());
    if (!file.open(QIODevice::ReadOnly)) return {};
    QJsonValue value(QJsonDocument::fromJson(file.readAll()).object());
    for (const auto &part : QString::fromLatin1(key).split('/')) value = value.toObject().value(part);
    return value.toVariant();
}

void collectObjectNames(QQuickItem *item, QSet<QString> &names) {
    if (!item) return;
    if (!item->objectName().isEmpty()) names.insert(item->objectName());
    for (auto *child : item->childItems()) collectObjectNames(child, names);
}


}

int runStage31AIntegrationTest(QQmlApplicationEngine &engine) {
    auto *context = engine.rootContext();
    auto *prefs = qobject_cast<PreferencesViewModel *>(object(context->contextProperty(QStringLiteral("preferencesVM"))));
    auto *hotkeys = qobject_cast<HotkeyViewModel *>(object(context->contextProperty(QStringLiteral("hotkeyVM"))));
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    CHECK(prefs && hotkeys && window, "missing preferences/hotkey VMs or main window");
    CHECK(prefs->setOption(QStringLiteral("App/Auto/Load Linked Files"), 0), "cannot disable linked-file prompt");

    const QDir userDir(QFileInfo(prefs->configFilePath()).absolutePath());
    CHECK(userDir.mkpath(QStringLiteral("catalog")), "cannot create catalog directory");
    CHECK(writeBytes(userDir.filePath(QStringLiteral("catalog/Stage31A.sty")),
                     "Style: Default,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,0,2,10,10,10,1\n"),
          "cannot write catalog fixture");
    prefs->refreshStyleCatalogs();
    CHECK(prefs->styleCatalogs().contains(QStringLiteral("Stage31A")) &&
          prefs->styleCatalogs().contains(QStringLiteral("Default")), "style catalog list missing entries:" << prefs->styleCatalogs());

    window->requestActivate();
    QTest::qWait(50);
    QTest::keyClick(window, Qt::Key_O, Qt::AltModifier);
    QTest::qWait(80);
    auto *settings = qobject_cast<QQuickWindow *>(object(window->property("preferencesWindow")));
    CHECK(settings && settings->isVisible(), "cannot open Preferences");

    const auto control = [&](const char *key) {
        return visualItem(settings->contentItem(), QString::fromLatin1(key));
    };
    const auto page = [&](int index) {
        prefs->setPreferencePage(index);
        QCoreApplication::processEvents();
        QTest::qWait(30);
    };
    const auto enter = [](QQuickItem *field, const QString &text) {
        return field && field->setProperty("text", text) && QMetaObject::invokeMethod(field, "editingFinished");
    };
    const auto waitControl = [&](const char *key) {
        return QTest::qWaitFor([&] { return control(key) != nullptr; }, timeout) ? control(key) : nullptr;
    };

    // Every page's fields, plus every color row while its group override is on.
    QSet<QString> names;
    for (int index = 0; index <= 9; ++index) {
        if (index == 8)
            for (const auto *group : {"audio", "syntax", "grid", "visual"})
                prefs->setColorOverridesEnabled(QString::fromLatin1(group), true);
        page(index);
        collectObjectNames(settings->contentItem(), names);
    }
    int present = 0, absent = 0, have = 0, ui = 0, p1 = 0, p2 = 0, na = 0;
    for (const auto &entry : kPreferenceManifest) {
        const auto key = QString::fromLatin1(entry.key);
        const auto status = QLatin1String(entry.status);
        if (status == QLatin1String("HAVE") || status == QLatin1String("UI")) {
            ++present;
            CHECK(names.contains(key), "declared control missing:" << entry.key);
        } else {
            ++absent;
            CHECK(!names.contains(key), "key without a control in Qt:" << entry.key);
        }
        if (status == QLatin1String("HAVE")) ++have;
        else if (status == QLatin1String("UI")) ++ui;
        else if (status == QLatin1String("P1")) ++p1;
        else if (status == QLatin1String("P2")) ++p2;
        else ++na;
    }
    CHECK(kPreferenceManifestCount == 157 && present == 78 && absent == 79 &&
          have == 65 && ui == 13 && p1 == 13 && p2 == 30 && na == 36,
          "manifest counts drifted" << kPreferenceManifestCount << present << absent << have << ui << p1 << p2 << na);

    // Default styles (two catalogs).
    page(0);
    auto *assCatalog = waitControl("Subtitle Format/ASS/Default Style Catalog");
    auto *srtCatalog = waitControl("Subtitle Format/SRT/Default Style Catalog");
    CHECK(assCatalog && srtCatalog, "catalog controls missing");
    CHECK(prefs->setOption(QStringLiteral("Subtitle Format/ASS/Default Style Catalog"), QStringLiteral("Stage31A")) &&
          prefs->setOption(QStringLiteral("Subtitle Format/SRT/Default Style Catalog"), QStringLiteral("Stage31A")),
          "cannot set catalog options");
    QTest::qWait(20);
    CHECK(assCatalog->property("currentText").toString() == QStringLiteral("Stage31A") &&
          srtCatalog->property("currentText").toString() == QStringLiteral("Stage31A") &&
          configValue(*prefs, "Subtitle Format/ASS/Default Style Catalog").toString() == QStringLiteral("Stage31A"),
          "catalog combo did not publish values");

    // Audio label font.
    page(2);
    auto *audioFace = waitControl("Audio/Karaoke/Font Face");
    auto *audioSize = waitControl("Audio/Karaoke/Font Size");
    CHECK(audioFace && audioSize, "audio label controls missing");
    CHECK(prefs->setOption(QStringLiteral("Audio/Karaoke/Font Face"), QStringLiteral("Arial")) &&
          prefs->setOption(QStringLiteral("Audio/Karaoke/Font Size"), 20), "cannot set audio label font");
    QTest::qWait(20);
    CHECK(audioFace->property("family").toString() == QStringLiteral("Arial") &&
          audioSize->property("value").toInt() == 20 &&
          configValue(*prefs, "Audio/Karaoke/Font Size").toInt() == 20, "audio label controls did not update");

    // Video scroll zoom and screenshot path.
    page(3);
    auto *screenshot = waitControl("Path/Screenshot");
    auto *disableZoom = waitControl("Video/Disable Scroll Zoom");
    auto *reverseZoom = waitControl("Video/Reverse Zoom");
    CHECK(screenshot && disableZoom && reverseZoom, "video controls missing");
    CHECK(prefs->setOption(QStringLiteral("Path/Screenshot"), QStringLiteral("?script")) &&
          prefs->setOption(QStringLiteral("Video/Disable Scroll Zoom"), true) &&
          prefs->setOption(QStringLiteral("Video/Reverse Zoom"), true), "cannot set video options");
    QTest::qWait(20);
    CHECK(disableZoom->property("checked").toBool() && reverseZoom->property("checked").toBool() &&
          configValue(*prefs, "Path/Screenshot").toString() == QStringLiteral("?script"),
          "video controls did not update");

    // Dictionary folder.
    page(4);
    auto *dictionary = waitControl("Path/Dictionary");
    auto *browse = waitControl("Path/Dictionary/browse");
    const auto dictionaryPath = userDir.filePath(QStringLiteral("dicts"));
    CHECK(dictionary && browse && userDir.mkpath(QStringLiteral("dicts")), "dictionary controls missing");
    CHECK(enter(dictionary, dictionaryPath) && configValue(*prefs, "Path/Dictionary").toString() == dictionaryPath,
          "dictionary path did not publish");
    CHECK(browse->isVisible() && browse->isEnabled(), "dictionary browse button is not usable");

    // Advanced audio controls.
    page(6);
    auto *cacheType = waitControl("Audio/Cache/Type");
    auto *ffmsError = waitControl("Provider/Audio/FFmpegSource/Decode Error Handling");
    auto *indexAll = waitControl("Provider/FFmpegSource/Index All Tracks");
    auto *downmix = waitControl("Provider/Audio/FFmpegSource/Downmix");
    CHECK(cacheType && ffmsError && indexAll && downmix, "advanced audio controls missing");
    CHECK(prefs->setOption(QStringLiteral("Audio/Cache/Type"), 0) &&
          prefs->setOption(QStringLiteral("Provider/Audio/FFmpegSource/Decode Error Handling"), QStringLiteral("clear")) &&
          prefs->setOption(QStringLiteral("Provider/FFmpegSource/Index All Tracks"), false) &&
          prefs->setOption(QStringLiteral("Provider/Audio/FFmpegSource/Downmix"), true),
          "cannot set advanced audio options");
    QTest::qWait(20);
    CHECK(cacheType->property("currentIndex").toInt() == 0 &&
          ffmsError->property("currentIndex").toInt() == 1 &&
          !indexAll->property("checked").toBool() && downmix->property("checked").toBool() &&
          configValue(*prefs, "Provider/Audio/FFmpegSource/Decode Error Handling").toString() == QStringLiteral("clear"),
          "advanced audio controls did not update");

    // Colors page: syllable boundary override.
    page(8);
    auto *syllable = waitControl("Colour/Audio Display/Syllable Boundaries");
    const QColor customColor(QStringLiteral("#123456"));
    CHECK(syllable, "syllable color control missing");
    CHECK(prefs->setColorOverride(QStringLiteral("audio"), QStringLiteral("Syllable Boundaries"), customColor),
          "cannot set syllable color override");
    QTest::qWait(20);
    CHECK(syllable->property("text").toString().toUpper() == QStringLiteral("#123456") &&
          configValue(*prefs, "Colour/Audio Display/Syllable Boundaries").toString() == QStringLiteral("rgb(18, 52, 86)"),
          "syllable color did not reach control/disk");

    // Restore Defaults via the footer button and its confirmation dialog.
    page(6);
    const auto revision = prefs->formRevision();
    auto *restore = waitControl("preferencesRestoreDefaults");
    CHECK(restore && click(restore), "cannot open Restore Defaults");
    QQuickItem *confirm = nullptr;
    CHECK(QTest::qWaitFor([&] { confirm = control("preferencesRestoreDefaultsConfirm"); return confirm && confirm->isVisible(); }, timeout) &&
          click(confirm), "cannot confirm Restore Defaults");
    CHECK(QTest::qWaitFor([&] { return prefs->formRevision() > revision; }, timeout), "restore did not rebuild the form");
    CHECK(!prefs->colorOverridesEnabled(QStringLiteral("audio")), "restore left a color override enabled");
    CHECK(prefs->preferencePage() == 6, "restore changed the current page");
    CHECK(prefs->option(QStringLiteral("Subtitle Format/ASS/Default Style Catalog")).toString() == QStringLiteral("Default") &&
          prefs->option(QStringLiteral("Subtitle Format/SRT/Default Style Catalog")).toString() == QStringLiteral("Default") &&
          prefs->option(QStringLiteral("Audio/Karaoke/Font Face")).toString() == QStringLiteral("Verdana") &&
          prefs->option(QStringLiteral("Audio/Karaoke/Font Size")).toInt() == 9 &&
          prefs->option(QStringLiteral("Path/Dictionary")).toString() == QStringLiteral("?user/dictionaries") &&
          prefs->option(QStringLiteral("Path/Screenshot")).toString() == QStringLiteral("?video") &&
          !prefs->option(QStringLiteral("Video/Disable Scroll Zoom")).toBool() &&
          !prefs->option(QStringLiteral("Video/Reverse Zoom")).toBool() &&
          prefs->option(QStringLiteral("Audio/Cache/Type")).toInt() == 1 &&
          prefs->option(QStringLiteral("Provider/Audio/FFmpegSource/Decode Error Handling")).toString() == QStringLiteral("ignore") &&
          prefs->option(QStringLiteral("Provider/FFmpegSource/Index All Tracks")).toBool() &&
          !prefs->option(QStringLiteral("Provider/Audio/FFmpegSource/Downmix")).toBool(),
          "restore did not return the page options to defaults");
    CHECK(prefs->option(QStringLiteral("Colour/Audio Display/Syllable Boundaries")).value<QColor>() == QColor(255, 255, 0) &&
          !prefs->colorOverridesEnabled(QStringLiteral("audio")), "restore did not reset the audio color");
    auto *cacheAfter = waitControl("Audio/Cache/Type");
    CHECK(cacheAfter && cacheAfter->property("currentIndex").toInt() == 1, "form controls did not reload after restore");

    settings->close();
    QTest::qWait(30);
    qInfo() << "Stage 31A passed";
    return 0;
}
