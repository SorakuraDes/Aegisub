#include "../../ass_file.h"
#include "../../ass_dialogue.h"
#include "../../options.h"
#include "../commit_bridge.h"

#include <libaegisub/ass/dialogue_parser.h>

#include "spell_checker_vm.h"
#include "../spell_service.h"
#include "edit_box_vm.h"
#include "subtitle_grid_model.h"


#include <algorithm>

namespace {
constexpr auto commentsOption = "Tool/Spell Checker/Skip Comments";
constexpr auto uppercaseOption = "Tool/Spell Checker/Skip Uppercase";

int utf16Offset(const std::string &text, size_t bytes) {
    return int(QString::fromUtf8(text.data(), qsizetype(bytes)).size());
}
}

SpellCheckerViewModel::SpellCheckerViewModel(AssFile &file, SubtitleGridModel &grid, EditBoxViewModel &editor, SpellService &service)
: file_(file), grid_(grid), editor_(editor), service_(service) {
    connect(&service_, &SpellService::dictionaryChanged, this, [this] {
        if (!open_) return;
        refreshLanguages();
        if (!word_.empty()) showWord(word_);
    });
}

QString SpellCheckerViewModel::word() const { return QString::fromStdString(word_); }

void SpellCheckerViewModel::setReplacement(const QString &value) {
    if (replacement_ == value) return;
    replacement_ = value;
    emit replacementChanged();
}

bool SpellCheckerViewModel::canAdd() const {
    return service_.canAdd(word_);
}

bool SpellCheckerViewModel::canRemove() const {
    return service_.canRemove(replacement_.toStdString());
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

void SpellCheckerViewModel::refreshLanguages() {
    languages_ = service_.languages();
    labels_ = service_.labels();
    language_index_ = languages_.indexOf(service_.language());
    if (language_index_ < 0) language_index_ = languages_.indexOf("en");
    if (language_index_ < 0) language_index_ = languages_.indexOf("en_US");
    if (language_index_ < 0 && !languages_.isEmpty()) language_index_ = 0;
    emit languagesChanged();
}

bool SpellCheckerViewModel::open() {
    close();
    service_.synchronize();
    if (!service_.error().isEmpty()) {
        reportDictionaryFailure(service_.error());
        return false;
    }
    open_ = true;
    refreshLanguages();
    emit filtersChanged();
    if (languages_.isEmpty()) {
        close();
        emit notice(tr("No spellchecker dictionaries available."));
        return false;
    }
    if (!service_.enabled()) {
        emit notice(tr("Select an installed dictionary language to start checking spelling."));
        return true;
    }
    resetScan();
    if (findNext()) return true;
    close();
    emit notice(tr("Aegisub has found no spelling mistakes in this script."));
    return false;
}

void SpellCheckerViewModel::close() {
    open_ = false;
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
    if (!open_ || index < 0 || index >= languages_.size()) return;
    const auto language = languages_[index];
    if (!service_.setLanguage(language)) {
        reportDictionaryFailure(service_.error());
        return;
    }
    if (!findNext()) emit finished();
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
    if (!open_ || !service_.enabled()) return false;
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
                if (auto_ignore_.count(candidate) || service_.check(candidate)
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
    suggestions_ = service_.suggestions(word_);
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
    if (!service_.add(word())) {
        reportDictionaryFailure(service_.error());
        return;
    }
    if (!findNext()) emit finished();
}

void SpellCheckerViewModel::removeWord() {
    if (canRemove() && !service_.remove(replacement_))
        reportDictionaryFailure(service_.error());
}

void SpellCheckerViewModel::reportDictionaryFailure(const QString &detail) {
    // Reopening reloads the last dictionary successfully written to disk.
    emit notice(tr("Could not read or save the spellchecker dictionary.") + "\n" + detail);
    emit finished();
}
