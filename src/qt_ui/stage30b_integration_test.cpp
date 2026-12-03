#include "viewmodels/theme_vm.h"
#include "viewmodels/hotkey_vm.h"
#include "viewmodels/preferences_vm.h"
#include "viewmodels/translation_service.h"

#include <QColor>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSet>
#include <QTemporaryDir>
#include <QtTest/QTest>

#include <array>
#include <cmath>

namespace {
#define CHECK(condition) do { if (!(condition)) { \
    qCritical() << "Stage 30B:" << __LINE__ << #condition; return 1; \
} } while (false)

template<class T>
T *viewModel(QQmlApplicationEngine &engine, const char *name) {
    return qobject_cast<T *>(engine.rootContext()->contextProperty(QString::fromLatin1(name)).value<QObject *>());
}

QQuickItem *visualItem(QQuickItem *parent, const QString &name) {
    if (parent->objectName() == name) return parent;
    for (auto *child : parent->childItems())
        if (auto *match = visualItem(child, name)) return match;
    return nullptr;
}

QString value(const QVariant &row, const QString &key) {
    return row.toMap().value(key).toString();
}

bool hasNames(const QVariantList &rows, const QRegularExpression &script) {
    if (rows.isEmpty()) return false;
    for (const auto &row : rows) {
        const auto name = value(row, QStringLiteral("displayName"));
        if (!script.match(name).hasMatch() || name.contains(u'&') ||
            name == value(row, QStringLiteral("command")) ||
            name == QStringLiteral("未知命令") || name == QStringLiteral("Unknown command")) {
            qWarning() << row;
            return false;
        }
    }
    return true;
}

bool countIs(QQuickItem *list, int count) {
    return QTest::qWaitFor([&] { return list->property("count").toInt() == count; });
}

bool aligned(QQuickItem *list, bool diagnose = false) {
    const std::array suffixes{"/Always/audio/commit", "/Always/audio/play/selection/after"};
    std::array<QRectF, 3> first;
    for (size_t index = 0; index < suffixes.size(); ++index) {
        const auto suffix = QString::fromLatin1(suffixes[index]);
        const std::array controlNames{
            QStringLiteral("hotkeyEdit") + suffix + QStringLiteral("/0"),
            QStringLiteral("hotkeyRemove") + suffix + QStringLiteral("/0"),
            QStringLiteral("hotkeyAdd") + suffix};
        auto *title = visualItem(list, QStringLiteral("hotkeyTitle") + suffix);
        auto *details = visualItem(list, QStringLiteral("hotkeyDetails") + suffix);
        if (!title || !details) {
            if (diagnose) qWarning() << "Missing row" << suffix;
            return false;
        }
        const auto titleRect = title->mapRectToItem(list, title->boundingRect());
        const auto detailRect = details->mapRectToItem(list, details->boundingRect());
        if (titleRect.left() < 0 || titleRect.width() <= 0 || detailRect.left() < 0 ||
            detailRect.width() <= 0) {
            if (diagnose) qWarning() << suffix << titleRect << detailRect;
            return false;
        }
        qreal right = qMax(titleRect.right(), detailRect.right());
        for (size_t column = 0; column < controlNames.size(); ++column) {
            auto *item = visualItem(list, controlNames[column]);
            if (!item || !item->isVisible()) {
                if (diagnose) qWarning() << "Missing visible control" << controlNames[column];
                return false;
            }
            const auto rect = item->mapRectToItem(list, item->boundingRect());
            if (rect.left() < right || rect.right() > list->width() || rect.width() != (column ? 28 : 168)) {
                if (diagnose) qWarning() << controlNames[column] << rect << "previous right" << right
                                         << "list width" << list->width();
                return false;
            }
            if (index == 0) first[column] = rect;
            else if (rect.left() != first[column].left()) {
                if (diagnose) qWarning() << controlNames[column] << rect << first[column];
                return false;
            }
            right = rect.right();

            if (column == 0) {
                auto *text = item->property("contentItem").value<QQuickItem *>();
                if (!text || text->property("truncated").toBool() ||
                    (index == 0 && item->property("text").toString() != QStringLiteral("Ctrl+Shift+KP_Enter"))) {
                    if (diagnose) qWarning() << controlNames[column] << item->property("text")
                        << (text ? text->width() : 0) << (text ? text->property("implicitWidth") : QVariant{});
                    return false;
                }
            }
        }
    }
    return true;
}

double luminance(const QColor &color) {
    const auto linear = [](double channel) {
        return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF()) + 0.0722 * linear(color.blueF());
}

double contrast(const QColor &a, const QColor &b) {
    const double first = luminance(a), second = luminance(b);
    return (qMax(first, second) + 0.05) / (qMin(first, second) + 0.05);
}
} // namespace

int runStage30BIntegrationTest(QQmlApplicationEngine &engine) {
    auto *main = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    auto *hotkeys = viewModel<HotkeyViewModel>(engine, "hotkeyVM");
    auto *i18n = viewModel<TranslationService>(engine, "i18n");
    auto *preferences = viewModel<PreferencesViewModel>(engine, "preferencesVM");
    auto *theme = viewModel<ThemeViewModel>(engine, "themeVM");
    CHECK(main && hotkeys && i18n && preferences && theme);

    QFile file(QStringLiteral(":/default_hotkey.json"));
    CHECK(file.open(QIODevice::ReadOnly));
    const auto defaults = QJsonDocument::fromJson(file.readAll()).object();
    QSet<QString> defaultIds;
    QSet<QString> defaultRows;
    for (auto context = defaults.begin(); context != defaults.end(); ++context) {
        const auto commands = context.value().toObject();
        for (auto command = commands.begin(); command != commands.end(); ++command) {
            defaultIds.insert(command.key());
            defaultRows.insert(context.key() + u'/' + command.key());
        }
    }
    CHECK(defaultIds.size() == 91);

    CHECK(i18n->setLanguage(QStringLiteral("en_US")));
    const auto englishRows = hotkeys->rows({}, {});
    CHECK(hasNames(englishRows, QRegularExpression(QStringLiteral("[A-Za-z]"))));
    const auto traditional = QStringLiteral("zh_TW");
    for (const auto &entry : i18n->availableLanguages()) {
        if (value(entry, QStringLiteral("code")) == traditional) {
            CHECK(i18n->setLanguage(traditional));
            CHECK(hasNames(hotkeys->rows({}, {}), QRegularExpression(QStringLiteral("\\p{Han}"))));
            break;
        }
    }
    CHECK(i18n->setLanguage(QStringLiteral("zh_CN")));
    const auto chineseRows = hotkeys->rows({}, {});
    const QRegularExpression han(QStringLiteral("\\p{Han}"));
    CHECK(hasNames(chineseRows, han));
    QTemporaryDir emptyCatalogs;
    CHECK(emptyCatalogs.isValid());
    const auto previousCatalogs = qgetenv("AEGISUB_PO_DIR");
    qputenv("AEGISUB_PO_DIR", emptyCatalogs.path().toUtf8());
    TranslationService withoutCatalog;
    if (previousCatalogs.isNull()) qunsetenv("AEGISUB_PO_DIR");
    else qputenv("AEGISUB_PO_DIR", previousCatalogs);
    HotkeyViewModel fallbackHotkeys(withoutCatalog);
    CHECK(withoutCatalog.language() == QStringLiteral("zh_CN"));
    CHECK(hasNames(fallbackHotkeys.rows({}, {}), han));
    CHECK(fallbackHotkeys.contextName(QStringLiteral("Always")) == QStringLiteral("总是"));
    QSet<QString> namedIds;
    for (const auto &row : chineseRows) {
        const auto id = value(row, QStringLiteral("command"));
        namedIds.insert(id);
        defaultRows.remove(value(row, QStringLiteral("context")) + u'/' + id);
    }
    CHECK(defaultRows.isEmpty() && namedIds.size() >= defaultIds.size());
    qInfo() << "Named default hotkey commands:" << defaultIds.size() << "of" << namedIds.size() << "registered commands";

    preferences->setPreferencePage(9);
    CHECK(hotkeys->dispatch(QStringLiteral("app/options")));
    auto *window = main->property("preferencesWindow").value<QQuickWindow *>();
    CHECK(window && QTest::qWaitForWindowExposed(window));
    auto *list = visualItem(window->contentItem(), QStringLiteral("hotkeyList"));
    auto *search = visualItem(window->contentItem(), QStringLiteral("hotkeySearch"));
    CHECK(list && search);
    const auto always = QStringLiteral("Always");
    const auto after = QStringLiteral("audio/play/selection/after");
    CHECK(hotkeys->rebind(always, QStringLiteral("audio/commit"), QStringLiteral("KP_Enter"),
                          QStringLiteral("Ctrl-Shift-KP_Enter")));

    for (const auto &query : {QStringLiteral("播放所选部分之后"), QStringLiteral("pLaY 500 mS After"),
                              QStringLiteral("AUDIO/PLAY/SELECTION/AFTER")}) {
        const auto rows = hotkeys->rows({}, query);
        CHECK(rows.size() == 2);
        for (const auto &row : rows) CHECK(value(row, QStringLiteral("command")) == after);
        CHECK(search->setProperty("text", query) && countIs(list, 2));
    }
    const auto chord = QStringLiteral("ctrl+shift+kp_enter");
    const auto chordRows = hotkeys->rows({}, chord);
    CHECK(chordRows.size() == 1 && value(chordRows.first(), QStringLiteral("context")) == always &&
          value(chordRows.first(), QStringLiteral("command")) == QStringLiteral("audio/commit"));
    CHECK(search->setProperty("text", chord) && countIs(list, 1));
    const auto scope = QStringLiteral("总是");
    CHECK(hotkeys->rows({}, scope) == hotkeys->rows(always, {}));
    CHECK(hotkeys->rows({}, QStringLiteral("ALWAYS")) == hotkeys->rows(always, {}));
    CHECK(search->setProperty("text", scope) && countIs(list, hotkeys->rows(always, {}).size()));

    const auto screenshotDir = qEnvironmentVariable("AEGISUB_STAGE30B_SCREENSHOTS");
    window->setHeight(540);
    CHECK(search->setProperty("text", QString{}));
    const auto languages = {QStringLiteral("en_US"), QStringLiteral("zh_CN")};
    for (const auto &language : languages) {
        CHECK(i18n->setLanguage(language));
        const auto expected = language == QStringLiteral("zh_CN") ? QStringLiteral("提交") : QStringLiteral("Commit");
        CHECK(QTest::qWaitFor([&] {
            auto *current = visualItem(list, QStringLiteral("hotkeyTitle/Always/audio/commit"));
            return current && current->property("text").toString() == expected;
        }));
        for (bool dark : {false, true}) {
            theme->setDarkMode(dark);
            window->setWidth(670);
            CHECK(QTest::qWaitFor([&] { return aligned(list); }) || aligned(list, true));
            const auto placeholder = search->property("placeholderTextColor").value<QColor>();
            const auto ratio = qMin(contrast(placeholder, theme->surface()),
                                    contrast(placeholder, theme->surfaceContainer()));
            qInfo() << language << (dark ? "dark" : "light") << "search placeholder contrast" << ratio;
            CHECK(placeholder.isValid() && ratio >= 4.5);
            if (!screenshotDir.isEmpty()) {
                QTest::qWait(200);
                const auto name = QStringLiteral("hotkeys-%1-%2.png").arg(language, dark ? QStringLiteral("dark") : QStringLiteral("light"));
                CHECK(window->grabWindow().save(QDir(screenshotDir).filePath(name)));
            }
            window->setWidth(window->minimumWidth());
            CHECK(QTest::qWaitFor([&] { return aligned(list); }) || aligned(list, true));
        }
    }
    window->close();
    return 0;
}
