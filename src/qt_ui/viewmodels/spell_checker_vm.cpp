#include "../av_compile_config.h"
#include "../../ass_file.h"
#include "../../ass_dialogue.h"
#include "../../options.h"
#include "../../spellchecker_hunspell.h"
#include "../commit_bridge.h"

#include <libaegisub/ass/dialogue_parser.h>
#include <libaegisub/charset_conv.h>
#include <libaegisub/fs.h>
#include <libaegisub/path.h>
#include <libaegisub/spellchecker.h>

#include "spell_checker_vm.h"
#include "edit_box_vm.h"
#include "subtitle_grid_model.h"

#include <QLocale>

#include <algorithm>

namespace {
constexpr auto dictionaryPath = "Path/Dictionary";
constexpr auto languageOption = "Tool/Spell Checker/Language";
constexpr auto commentsOption = "Tool/Spell Checker/Skip Comments";
constexpr auto uppercaseOption = "Tool/Spell Checker/Skip Uppercase";

#ifdef WITH_HUNSPELL
bool hasDictionary(const agi::fs::path &directory, const std::string &lang) {
    return agi::fs::FileExists(directory / (lang + ".aff"))
        && agi::fs::FileExists(directory / (lang + ".dic"));
}
#endif

template<class Action, class OnError>
void withDictionary(Action action, OnError onError) {
    try {
        action();
    }
    catch (const agi::Exception &e) {
        onError(QString::fromStdString(e.GetMessage()));
    }
    catch (const std::exception &e) {
        onError(QString::fromUtf8(e.what()));
    }
}

int utf16Offset(const std::string &text, size_t bytes) {
    return int(QString::fromUtf8(text.data(), qsizetype(bytes)).size());
}
}

SpellCheckerViewModel::SpellCheckerViewModel(AssFile &file, SubtitleGridModel &grid, EditBoxViewModel &editor)
: file_(file), grid_(grid), editor_(editor) {}

SpellCheckerViewModel::~SpellCheckerViewModel() = default;

QString SpellCheckerViewModel::word() const { return QString::fromStdString(word_); }

void SpellCheckerViewModel::setReplacement(const QString &value) {
    if (replacement_ == value) return;
    replacement_ = value;
    emit replacementChanged();
}

bool SpellCheckerViewModel::canAdd() const {
    return engine_ && !word_.empty() && engine_->CanAddWord(word_);
}

bool SpellCheckerViewModel::canRemove() const {
    return engine_ && engine_->CanRemoveWord(replacement_.toStdString());
}

bool SpellCheckerViewModel::skipComments() const { return OPT_GET(commentsOption)->GetBool(); }
bool SpellCheckerViewModel::skipUppercase() const { return OPT_GET(uppercaseOption)->GetBool(); }

void SpellCheckerViewModel::setSkipComments(bool enabled) {
    OPT_SET(commentsOption)->SetBool(enabled);
    emit filtersChanged();
}

void SpellCheckerViewModel::setSkipUppercase(bool enabled) {
    OPT_SET(uppercaseOption)->SetBool(enabled);
    emit filtersChanged();
}

bool SpellCheckerViewModel::open() {
    close();
    bool opened = false;
    withDictionary([&] {
#ifdef WITH_HUNSPELL
        engine_ = std::make_unique<HunspellSpellChecker>();
        const auto custom = config::path->Decode(OPT_GET(dictionaryPath)->GetString() + "/");
        const auto bundled = config::path->Decode("?dictionary/");
        for (const auto &code : engine_->GetLanguageList()) {
            if (!hasDictionary(custom, code) && !hasDictionary(bundled, code))
                continue;
            const auto name = QString::fromStdString(code);
            const QLocale locale(name);
            languages_.append(name);
            labels_.append(locale.language() == QLocale::C ? name
                           : QLocale::languageToString(locale.language()) + " (" + name + ")");
        }
        if (languages_.isEmpty()) {
            engine_.reset();
            emit notice(tr("No spellchecker dictionaries available."));
            return;
        }
        const auto configured = QString::fromStdString(OPT_GET(languageOption)->GetString());
        language_index_ = languages_.indexOf(configured);
        const bool usable = language_index_ >= 0;
        if (language_index_ < 0) language_index_ = languages_.indexOf("en");
        if (language_index_ < 0) language_index_ = languages_.indexOf("en_US");
        if (language_index_ < 0) language_index_ = 0;
        emit languagesChanged();
        emit filtersChanged();
        if (!usable) {
            opened = true;
            emit notice(tr("Select an installed dictionary language to start checking spelling."));
            return;
        }
        resetScan();
        opened = findNext();
        if (!opened) emit notice(tr("Aegisub has found no spelling mistakes in this script."));
#else
        emit notice(tr("No spellchecker available."));
#endif
    }, [this](const QString &detail) { reportDictionaryFailure(detail); });
    return opened;
}

void SpellCheckerViewModel::close() {
    engine_.reset();
    languages_.clear();
    labels_.clear();
    language_index_ = -1;
    auto_replace_.clear();
    auto_ignore_.clear();
    word_.clear();
    suggestions_.clear();
    replacement_.clear();
    row_ = -1;
    hit_id_ = -1;
    emit wordChanged();
    emit replacementChanged();
}

void SpellCheckerViewModel::changeLanguage(int index) {
    if (!engine_ || index < 0 || index >= languages_.size()) return;
    withDictionary([&] {
        OPT_SET(languageOption)->SetString(languages_[index].toStdString());
        language_index_ = index;
        emit languagesChanged();
        if (!findNext()) emit finished();
    }, [this](const QString &detail) { reportDictionaryFailure(detail); });
}

void SpellCheckerViewModel::resetScan() {
    row_ = grid_.activeRow();
    offset_ = editor_.editorCursorByteOffset();
    anchor_row_ = row_;
    anchor_offset_ = offset_;
    wrapped_ = false;
    hit_id_ = -1;
}

bool SpellCheckerViewModel::findNext() {
    if (!engine_) return false;
    auto *active = grid_.getActiveDialogue();
    if (row_ < 0 || anchor_row_ >= grid_.lineCount() || grid_.activeRow() != row_
        || (hit_id_ >= 0 && active && active->Id != hit_id_))
        resetScan();
    int amend = -1;
    while (auto *line = grid_.dialogueAt(row_)) {
        const bool last = wrapped_ && row_ == anchor_row_;
        if (!line->Comment || !skipComments()) {
            std::string text = line->Text.get();
            auto tokens = agi::ass::TokenizeDialogueBody(text);
            agi::ass::SplitWords(text, tokens);
            size_t position = 0;
            for (const auto &token : tokens) {
                if (last && position >= anchor_offset_) break;
                const size_t start = position;
                position += token.length;
                if (start < offset_ || token.type != agi::ass::DialogueTokenType::WORD)
                    continue;
                const auto candidate = text.substr(start, token.length);
                const auto display = QString::fromStdString(candidate);
                if (auto_ignore_.count(candidate) || engine_->CheckWord(candidate)
                    || (skipUppercase() && display == display.toUpper()))
                    continue;
                const auto autoReplacement = auto_replace_.find(candidate);
                if (autoReplacement != auto_replace_.end()) {
                    text.replace(start, token.length, autoReplacement->second);
                    position = start + autoReplacement->second.size();
                    if (last) anchor_offset_ = start + autoReplacement->second.size()
                        + (anchor_offset_ > start + token.length ? anchor_offset_ - start - token.length : 0);
                    line->Text = text;
                    amend = aegisub_qt::commit(&file_, tr("spell check replace").toStdString(),
                                               AssFile::COMMIT_DIAG_TEXT, amend, line);
                    continue;
                }
                grid_.selectSingle(row_);
                word_start_ = start;
                offset_ = position;
                hit_id_ = line->Id;
                showWord(candidate);
                emit highlightRequested(utf16Offset(text, start), utf16Offset(text, position));
                return true;
            }
        }
        if (last) break;
        offset_ = 0;
        if (++row_ >= grid_.lineCount()) {
            row_ = 0;
            wrapped_ = true;
        }
        if (wrapped_ && row_ == anchor_row_ && !anchor_offset_) break;
    }
    return false;
}

void SpellCheckerViewModel::showWord(const std::string &value) {
    word_ = value;
    suggestions_.clear();
    try {
        for (const auto &item : engine_->GetSuggestions(word_))
            suggestions_.append(QString::fromStdString(item));
    }
    catch (const agi::charset::ConvError &) {
        // A word outside the dictionary encoding can still be replaced manually.
    }
    replacement_ = suggestions_.isEmpty() ? word() : suggestions_.first();
    emit wordChanged();
    emit replacementChanged();
}

void SpellCheckerViewModel::replace(bool all) {
    if (word_.empty()) return;
    auto *line = grid_.getActiveDialogue();
    auto text = line ? line->Text.get() : std::string{};
    const auto replacement = replacement_.toStdString();
    if (all) auto_replace_[word_] = replacement;
    if (line && line->Id == hit_id_ && word_start_ <= text.size()
        && text.compare(word_start_, word_.size(), word_) == 0) {
        text.replace(word_start_, word_.size(), replacement);
        offset_ = word_start_ + replacement.size();
        if (wrapped_ && row_ == anchor_row_)
            anchor_offset_ = offset_ + (anchor_offset_ > word_start_ + word_.size()
                ? anchor_offset_ - word_start_ - word_.size() : 0);
        line->Text = text;
        aegisub_qt::commit(&file_, tr("spell check replace").toStdString(),
                          AssFile::COMMIT_DIAG_TEXT, -1, line);
    }
    if (!findNext()) emit finished();
}

void SpellCheckerViewModel::ignore(bool all) {
    if (word_.empty()) return;
    if (all) auto_ignore_.insert(word_);
    if (!findNext()) emit finished();
}

void SpellCheckerViewModel::addWord() {
    if (!canAdd()) return;
    withDictionary([&] {
        engine_->AddWord(word_);
        if (!findNext()) emit finished();
    }, [this](const QString &detail) { reportDictionaryFailure(detail); });
}

void SpellCheckerViewModel::removeWord() {
    if (!canRemove()) return;
    withDictionary([&] {
        engine_->RemoveWord(replacement_.toStdString());
        if (!word_.empty()) showWord(word_);
    }, [this](const QString &detail) { reportDictionaryFailure(detail); });
}

void SpellCheckerViewModel::reportDictionaryFailure(const QString &detail) {
    // Reopening reloads the last dictionary successfully written to disk.
    emit notice(tr("Could not read or save the spellchecker dictionary.") + "\n" + detail);
    emit finished();
}
