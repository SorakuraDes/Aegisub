#include "av_compile_config.h"
#include "../options.h"
#include "../spellchecker_hunspell.h"

#include "spell_service.h"

#include <libaegisub/ass/dialogue_parser.h>
#include <libaegisub/charset_conv.h>
#include <libaegisub/fs.h>
#include <libaegisub/path.h>
#include <libaegisub/spellchecker.h>

#include <QLocale>
#include <unordered_map>

namespace {
constexpr auto dictionaryPath = "Path/Dictionary";
constexpr auto languageOption = "Tool/Spell Checker/Language";

#ifdef WITH_HUNSPELL
bool hasDictionary(const agi::fs::path &directory, const std::string &language) {
    return agi::fs::FileExists(directory / (language + ".aff"))
        && agi::fs::FileExists(directory / (language + ".dic"));
}
#endif

template<class Action>
bool tryDictionary(QString &error, Action action) {
    error.clear();
    try {
        action();
        return true;
    }
    catch (const agi::Exception &e) {
        error = QString::fromStdString(e.GetMessage());
    }
    catch (const std::exception &e) {
        error = QString::fromUtf8(e.what());
    }
    return false;
}
}

struct SpellService::State {
    std::unique_ptr<agi::SpellChecker> engine;
    agi::signal::Connection languageConnection;
    agi::signal::Connection pathConnection;
    QStringList languages;
    QStringList labels;
    QString language;
    QString error;
    std::unordered_map<std::string, bool> checked;
    quint64 revision = 0;
    bool pending = false;
    bool rebuild = false;
};

SpellService::SpellService() : state_(std::make_unique<State>()) {
    reload(true);
    state_->languageConnection = OPT_SUB(languageOption, [this] { queueReload(false); });
    state_->pathConnection = OPT_SUB(dictionaryPath, [this] { queueReload(true); });
}
SpellService::~SpellService() = default;

QStringList SpellService::languages() const { return state_->languages; }
QStringList SpellService::labels() const { return state_->labels; }
QString SpellService::language() const { return state_->language; }
QString SpellService::error() const { return state_->error; }
quint64 SpellService::revision() const { return state_->revision; }
bool SpellService::enabled() const {
    return state_->engine && state_->languages.contains(state_->language);
}

void SpellService::queueReload(bool rebuild) {
    state_->rebuild |= rebuild;
    if (state_->pending)
        return;
    state_->pending = true;
    // Hunspell also listens to these options. Let all option callbacks finish
    // before replacing its connections or publishing the new dictionary.
    QMetaObject::invokeMethod(this, [this] {
        synchronize();
    }, Qt::QueuedConnection);
}

void SpellService::synchronize() {
    if (state_->pending)
        reload(state_->rebuild);
}

void SpellService::reload(bool rebuild) {
    state_->pending = false;
    state_->rebuild = false;
    state_->languages.clear();
    state_->labels.clear();
    state_->language = QString::fromStdString(OPT_GET(languageOption)->GetString());
    const bool loaded = tryDictionary(state_->error, [&] {
#ifdef WITH_HUNSPELL
        if (rebuild || !state_->engine) {
            state_->engine.reset();
            state_->engine = std::make_unique<HunspellSpellChecker>();
        }
        const auto custom = config::path->Decode(OPT_GET(dictionaryPath)->GetString() + "/");
        const auto bundled = config::path->Decode("?dictionary/");
        for (const auto &code : state_->engine->GetLanguageList()) {
            if (!hasDictionary(custom, code) && !hasDictionary(bundled, code))
                continue;
            const auto name = QString::fromStdString(code);
            const QLocale locale(name);
            state_->languages.append(name);
            state_->labels.append(locale.language() == QLocale::C ? name
                : QLocale::languageToString(locale.language()) + " (" + name + ")");
        }
#endif
    });
    if (!loaded)
        state_->engine.reset();
    state_->checked.clear();
    ++state_->revision;
    emit dictionaryChanged();
}

bool SpellService::setLanguage(const QString &language) {
    if (!language.isEmpty() && !state_->languages.contains(language))
        return false;
    if (language.toStdString() != OPT_GET(languageOption)->GetString()) {
        QString error;
        if (!tryDictionary(error, [&] { OPT_SET(languageOption)->SetString(language.toStdString()); })) {
            reload(true);
            if (state_->error.isEmpty())
                state_->error = error;
            return false;
        }
        reload(state_->rebuild);
    }
    return state_->error.isEmpty();
}

bool SpellService::check(const std::string &word) {
    if (!enabled())
        return true;
    if (const auto found = state_->checked.find(word); found != state_->checked.end())
        return found->second;
    const bool correct = state_->engine->CheckWord(word);
    if (state_->checked.size() >= 4096)
        state_->checked.clear();
    state_->checked.emplace(word, correct);
    return correct;
}

bool SpellService::canAdd(const std::string &word) const {
    return enabled() && !word.empty() && state_->engine->CanAddWord(word);
}

bool SpellService::canRemove(const std::string &word) const {
    return enabled() && state_->engine->CanRemoveWord(word);
}

QStringList SpellService::suggestions(const std::string &word) const {
    QStringList result;
    if (enabled()) {
        try {
            for (const auto &suggestion : state_->engine->GetSuggestions(word))
                result.append(QString::fromStdString(suggestion));
        }
        catch (const agi::charset::ConvError &) {
            // The dictionary cannot encode this word.
        }
    }
    return result;
}

bool SpellService::changeWord(const QString &word, bool adding) {
    synchronize();
    const auto bytes = word.toStdString();
    if (adding ? !canAdd(bytes) : !canRemove(bytes))
        return false;
    QString error;
    const bool saved = tryDictionary(error, [&] {
        if (adding) state_->engine->AddWord(bytes);
        else state_->engine->RemoveWord(bytes);
    });
    if (!saved) {
        reload(true);
        state_->error = error;
        return false;
    }
    state_->pending = false;
    state_->error.clear();
    state_->checked.clear();
    ++state_->revision;
    emit dictionaryChanged();
    return true;
}

bool SpellService::add(const QString &word) { return changeWord(word, true); }
bool SpellService::remove(const QString &word) { return changeWord(word, false); }

QVariantMap SpellService::wordAt(const QString &text, int position, bool isTemplate) {
    if (!enabled() || position < 0 || position >= text.size())
        return {};
    const auto bytes = text.toStdString();
    auto tokens = agi::ass::TokenizeDialogueBody(bytes, isTemplate);
    agi::ass::SplitWords(bytes, tokens);
    if (position > 0 && text.at(position).isLowSurrogate() && text.at(position - 1).isHighSurrogate())
        --position;
    const auto offset = size_t(text.left(position).toUtf8().size());
    size_t start = 0;
    for (const auto &token : tokens) {
        const size_t end = start + token.length;
        if (offset < end) {
            if (token.type != agi::ass::DialogueTokenType::WORD)
                return {};
            const auto word = bytes.substr(start, token.length);
            const int begin = int(QString::fromUtf8(bytes.data(), qsizetype(start)).size());
            const auto display = QString::fromStdString(word);
            return {{"word", display}, {"start", begin}, {"length", display.size()},
                    {"correct", check(word)}, {"suggestions", suggestions(word)},
                    {"canAdd", canAdd(word)}, {"canRemove", canRemove(word)}};
        }
        start = end;
    }
    return {};
}
