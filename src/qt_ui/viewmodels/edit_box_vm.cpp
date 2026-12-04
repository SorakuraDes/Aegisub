// Must come before any Qt header: agi::signal (via ass_file.h) has members
// named `slots`, and Qt defines `signals`/`slots` as macros.
#include "../../ass_file.h"
#include "../../options.h"
#include <libaegisub/character_count.h>

#include "edit_box_vm.h"

#include "../commit_bridge.h"
#include "styles_vm.h"
#include "subtitle_grid_model.h"
#include "undo_manager.h"
#include "video_vm.h"

#include "../../ass_dialogue.h"
#include "../../ass_style.h"

#include <libaegisub/ass/dialogue_parser.h>
#include <libaegisub/ass/time.h>
#include <libaegisub/calltip_provider.h>
#include <libaegisub/vfr.h>

#include <algorithm>
#include <boost/algorithm/string/trim.hpp>
#include <cctype>
#include <string>
#include <vector>

namespace {

QString toQString(std::string const &s) {
    return QString::fromUtf8(s.data(), int(s.size()));
}

std::string toStdString(QString const &s) {
    const QByteArray utf8 = s.toUtf8();
    return std::string(utf8.constData(), size_t(utf8.size()));
}

/// UTF-16 cursor index (what QML's TextEdit reports) -> UTF-8 byte offset. A
/// caret inside a surrogate pair is snapped to the start of that code point.
int utf16ToByteOffset(QString const &text, int cursor) {
    cursor = std::clamp(cursor, 0, int(text.size()));
    if (cursor > 0 && cursor < int(text.size()) && text.at(cursor - 1).isHighSurrogate()
        && text.at(cursor).isLowSurrogate())
        --cursor;
    return text.left(cursor).toUtf8().size();
}

int byteOffsetToUtf16(QString const &text, int offset) {
    const QByteArray bytes = text.toUtf8();
    offset = std::clamp(offset, 0, int(bytes.size()));
    return QString::fromUtf8(bytes.left(offset)).size();
}

bool isTagChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0;
}

/// Insert or update `tag` in the override block containing `cursor`. Mirrors
/// the original parsed_line::set_tag() behaviour: an existing tag inside the
/// same block is updated in place (duplicates removed), otherwise the tag is
/// appended to that block or a new block is inserted at the caret.
std::string applyColorTag(std::string const &text, size_t cursor,
                          std::string const &tag, std::string const &alias,
                          std::string const &value, size_t *new_cursor) {
    const size_t open = [&]() -> size_t {
        for (size_t i = cursor; i > 0; --i) {
            const char c = text[i - 1];
            if (c == '}')
                break;
            if (c == '{')
                return i - 1;
        }
        return std::string::npos;
    }();
    const size_t close = open == std::string::npos ? std::string::npos : text.find('}', cursor);

    if (open == std::string::npos || close == std::string::npos) {
        const std::string insertion = "{" + tag + value + "}";
        *new_cursor = cursor + insertion.size();
        return text.substr(0, cursor) + insertion + text.substr(cursor);
    }

    const std::string block = text.substr(open + 1, close - open - 1);
    struct Match { size_t start; size_t end; };
    std::vector<Match> matches;
    for (size_t i = 0; i < block.size();) {
        if (block[i] != '\\') {
            ++i;
            continue;
        }
        size_t j = i + 1;
        while (j < block.size() && isTagChar(block[j]))
            ++j;
        const std::string name = block.substr(i, j - i);
        if (name != tag && name != alias) {
            i = j;
            continue;
        }
        size_t v = j;
        while (v < block.size() && std::isspace(static_cast<unsigned char>(block[v])))
            ++v;
        if (v + 1 >= block.size() || block[v] != '&'
            || (block[v + 1] != 'H' && block[v + 1] != 'h')) {
            i = j;
            continue;
        }
        size_t e = v + 2;
        while (e < block.size() && block[e] != '&' && block[e] != '\\')
            ++e;
        if (e < block.size() && block[e] == '&')
            ++e;
        matches.push_back({i, e});
        i = e;
    }

    std::string new_block = block;
    if (matches.empty()) {
        new_block += tag + value;
    } else {
        // Replace the first match's value, keeping its tag spelling; drop the
        // duplicate colour tags in the same block.
        for (size_t index = matches.size(); index-- > 0;) {
            const auto &match = matches[index];
            if (index == 0) {
                const size_t name_end = block.find_first_of(" &\\", match.start);
                const std::string name = block.substr(match.start,
                                                      (name_end == std::string::npos ? block.size() : name_end)
                                                          - match.start);
                new_block.replace(match.start, match.end - match.start, name + value);
            } else {
                new_block.erase(match.start, match.end - match.start);
            }
        }
    }

    const std::string result = text.substr(0, open + 1) + new_block + text.substr(close);
    const long long delta = static_cast<long long>(new_block.size()) - static_cast<long long>(block.size());
    long long adjusted = static_cast<long long>(cursor);
    if (cursor > open + 1)
        adjusted += delta;
    adjusted = std::clamp<long long>(adjusted, static_cast<long long>(open + 1),
                                     static_cast<long long>(open + 1 + new_block.size()));
    *new_cursor = static_cast<size_t>(adjusted);
    return result;
}

/// Keeps in_self_commit_ balanced even if Commit ever throws.
struct SelfCommitFlag {
    bool &flag;
    explicit SelfCommitFlag(bool &flag) : flag(flag) { flag = true; }
    ~SelfCommitFlag() { flag = false; }
};

/// How long consecutive edits of the same field keep folding into one undo step.
constexpr int kCoalesceWindowMs = 1000;

/// Coalescing groups. Metadata fields all commit COMMIT_DIAG_META, so they need
/// their own key to avoid merging two different fields into one undo step.
enum Field : int {
    kFieldText = 1,
    kFieldStart,
    kFieldEnd,
    kFieldDuration,
    kFieldComment,
    kFieldLayer,
    kFieldStyle,
    kFieldActor,
    kFieldEffect,
    kFieldMarginL,
    kFieldMarginR,
    kFieldMarginV,
};

/// Parse an integer frame number. The wx TimeEdit only accepts digits, so an
/// empty or malformed value falls back to frame 0 like its ToLong() failure.
int parseFrameNumber(QString const &value) {
    bool ok = false;
    const int frame = value.trimmed().toInt(&ok);
    return ok ? std::max(0, frame) : 0;
}

/// True when the field getter returns different values for the selected rows.
template <typename Getter>
bool mixedField(QList<AssDialogue *> const &targets, Getter getter) {
    if (targets.size() < 2)
        return false;
    const auto first = getter(targets.first());
    for (int i = 1; i < targets.size(); ++i) {
        if (getter(targets.at(i)) != first)
            return true;
    }
    return false;
}

} // namespace

EditBoxViewModel::EditBoxViewModel(SubtitleGridModel *model, AssFile *file,
                                   UndoManager *undoManager, QObject *parent)
: QObject(parent)
, model_(model)
, file_(file)
, undo_manager_(undoManager)
, coalesce_timer_(this)
{
    coalesce_timer_.setSingleShot(true);
    coalesce_timer_.setInterval(kCoalesceWindowMs);
    connect(&coalesce_timer_, &QTimer::timeout, this, [this] { commit_id_ = -1; });

    if (model_) {
        connect(model_, &SubtitleGridModel::activeRowChanged, this, [this] {
            resetCoalescing();
            reload();
        });
        // Opening a new file resets the model; make sure the editors reload
        // instead of showing a line from the previous document.
        connect(model_, &QAbstractItemModel::modelReset, this, [this] {
            resetCoalescing();
            refreshAvailableStyles();
            reload();
        });
    }

    if (file_)
        commit_connection_ = file_->AddCommitListener(&EditBoxViewModel::onFileCommitted, this);

    if (undo_manager_)
        connect(undo_manager_, &UndoManager::restored, this, &EditBoxViewModel::onRestored);

    // A Ctrl+Click changes the batch targets without moving the active line;
    // mixed-value placeholders must follow the selection.
    if (model_) {
        connect(model_, &SubtitleGridModel::selectionCountChanged, this, [this] {
            resetCoalescing();
            emit mixChanged();
            emit externalReload();
        });
    }

    if (config::opt) {
        show_original_ = OPT_GET("Subtitle/Show Original")->GetBool();
        call_tips_enabled_ = OPT_GET("App/Call Tips")->GetBool();
        call_tips_connection_ = OPT_SUB("App/Call Tips", [this](agi::OptionValue const &opt) {
            if (call_tips_enabled_ == opt.GetBool()) return;
            call_tips_enabled_ = opt.GetBool();
            emit callTipsEnabledChanged();
        });
        time_edit_overwrite_ = OPT_GET("Subtitle/Time Edit/Insert Mode")->GetBool();
        time_insert_connection_ = OPT_SUB("Subtitle/Time Edit/Insert Mode", [this](agi::OptionValue const &opt) {
            if (time_edit_overwrite_ == opt.GetBool()) return;
            time_edit_overwrite_ = opt.GetBool();
            emit timeEditOverwriteChanged();
        });
    }

    refreshAvailableStyles();
    captureOriginalText(true);
}

AssDialogue *EditBoxViewModel::active() const {
    return model_ ? model_->getActiveDialogue() : nullptr;
}

void EditBoxViewModel::reload() {
    captureOriginalText(false);
    // Every property is derived from the active dialogue, so re-emit them all
    // and let QML reload the edit box.
    emit textChanged();
    emit startTimeChanged();
    emit endTimeChanged();
    emit durationChanged();
    emit commentChanged();
    emit layerChanged();
    emit styleChanged();
    emit actorChanged();
    emit effectChanged();
    emit spellTemplateLineChanged();
    emit marginLChanged();
    emit marginRChanged();
    emit marginVChanged();
    emit mixChanged();
}

void EditBoxViewModel::resetCoalescing() {
    commit_id_ = -1;
    last_type_ = 0;
    last_row_ = -1;
    last_field_ = 0;
    initial_times_.clear();
    coalesce_timer_.stop();
}

void EditBoxViewModel::refreshAvailableStyles() {
    QStringList styles;
    if (file_) {
        for (auto const &style : file_->Styles) {
            const QString name = QString::fromStdString(style.name);
            if (!name.isEmpty() && !styles.contains(name))
                styles << name;
        }
    }
    if (styles.isEmpty())
        styles << QStringLiteral("Default");

    if (styles == available_styles_)
        return;
    available_styles_ = styles;
    emit availableStylesChanged();
}

QStringList EditBoxViewModel::availableStyles() const {
    return available_styles_;
}

void EditBoxViewModel::onFileCommitted(int type, const AssDialogue *) {
    if (in_self_commit_)
        return;

    // Style names may have changed even though the line list did not.
    if (type == AssFile::COMMIT_NEW || (type & AssFile::COMMIT_STYLES))
        refreshAvailableStyles();

    // Structural changes (line inserted/deleted/reordered) invalidate the grid
    // model's row index. The grid rebuilds it in its own AnnounceCommit slot,
    // but agi::signal invokes slots in reverse connection order, so this slot
    // can run first -- reading the active line here would dereference a line
    // that deleteRow() already freed. The model reset the grid emits right
    // afterwards is what refreshes the editor instead.
    if (type == AssFile::COMMIT_NEW
        || (type & (AssFile::COMMIT_DIAG_ADDREM | AssFile::COMMIT_ORDER)) != 0)
        return;

    // Only commits that can change the active line's content matter here;
    // script-info edits must not reset the field the user is typing in.
    if ((type & AssFile::COMMIT_DIAG_FULL) == 0)
        return;

    resetCoalescing();
    reload();
    emit externalReload();
}

void EditBoxViewModel::refreshAfterExternalChange() {
    refreshAvailableStyles();
    reload();
    emit externalReload();
}

void EditBoxViewModel::onRestored() {
    resetCoalescing();
    // The grid model rebuilds rows_ inside its own restored handler. Defer the
    // reload by one event loop iteration so it can never read a dangling line,
    // regardless of which order Qt happens to invoke the slots in.
    QMetaObject::invokeMethod(this, &EditBoxViewModel::refreshAfterExternalChange,
                              Qt::QueuedConnection);
}

void EditBoxViewModel::commitEdit(const QString &description, int type, AssDialogue *line,
                                  int field_key) {
    if (!file_)
        return;

    // Switching line or field starts a new undo step even inside the timer
    // window; staying on the same field keeps amending the current one.
    const int row = model_ ? model_->activeRow() : -1;
    if (last_type_ != type || last_row_ != row || last_field_ != field_key)
        commit_id_ = -1;
    last_type_ = type;
    last_row_ = row;
    last_field_ = field_key;

    SelfCommitFlag guard(in_self_commit_);
    commit_id_ = aegisub_qt::commit(file_, toStdString(description), type, commit_id_, line);

    coalesce_timer_.start();
}

QList<AssDialogue *> EditBoxViewModel::metadataTargets() const {
    QList<AssDialogue *> targets;
    if (model_ && file_ && model_->selectionCount() > 1) {
        for (int row : model_->sortedSelectedRows()) {
            if (auto *line = model_->dialogueAt(row))
                targets << line;
        }
    }
    if (targets.isEmpty()) {
        if (auto *line = active())
            targets << line;
    }
    return targets;
}

void EditBoxViewModel::commitMetadata(const QString &description, int field_key,
                                      const QList<AssDialogue *> &targets) {
    if (targets.isEmpty())
        return;
    // A batch edit is a single commit with no single_line, so the grid rebuilds
    // and every selected row repaints; one Ctrl+Z undoes all of them.
    commitEdit(description, AssFile::COMMIT_DIAG_META,
               targets.size() > 1 ? nullptr : targets.first(), field_key);
}

void EditBoxViewModel::commitAndNextLine() {
    if (!model_)
        return;

    // Do not fold the next line's first edit into this one.
    resetCoalescing();

    const int row = model_->activeRow();
    if (row + 1 < model_->lineCount())
        model_->setActiveRow(row + 1);
    else
        model_->insertAfter(row);
}

void EditBoxViewModel::handleEnterKey(bool shift) {
    if (shift) {
        emit lineBreakRequested();
        return;
    }

    commitAndNextLine();
    emit bodyEditorFocusRequested();
}

// ---------------------------------------------------------------------------
// Body text
// ---------------------------------------------------------------------------

int EditBoxViewModel::longestVisibleLineLength(const QString &value) const {
    int flags = agi::IGNORE_BLOCKS;
    if (config::opt && OPT_GET("Subtitle/Character Counter/Ignore Whitespace")->GetBool()) flags |= agi::IGNORE_WHITESPACE;
    if (config::opt && OPT_GET("Subtitle/Character Counter/Ignore Punctuation")->GetBool()) flags |= agi::IGNORE_PUNCTUATION;
    return int(agi::MaxLineLength(toStdString(value), flags));
}

bool EditBoxViewModel::spellTemplateLine() const {
    const auto *line = active();
    if (!line || !line->Comment)
        return false;
    const auto effect = toQString(line->Effect.get());
    return effect.startsWith(QStringLiteral("template"), Qt::CaseInsensitive)
        || effect.startsWith(QStringLiteral("mixin"), Qt::CaseInsensitive);
}

bool EditBoxViewModel::replaceSpelling(int start, int length, const QString &word,
                                      const QString &replacement) {
    auto *line = active();
    auto value = text();
    if (!line || start < 0 || length <= 0 || start > value.size()
        || length > value.size() - start || value.mid(start, length) != word)
        return false;
    if (word != replacement) {
        value.replace(start, length, replacement);
        line->Text = toStdString(value);
        commit_id_ = -1;
        aegisub_qt::commit(file_, "spell check replace", AssFile::COMMIT_DIAG_TEXT, -1, line);
        emit textChanged();
    }
    return true;
}

void EditBoxViewModel::splitAtCursor(int position, int timing) {
    auto *line = active();
    if (!line || !model_ || !model_->selectionCount() || timing < 0 || timing > 2
        || (timing != 0 && (!video_vm_ || !video_vm_->hasVideo())))
        return;

    const auto original = line->Text.get();
    const auto offset = utf16ToByteOffset(text(), position);
    auto left = boost::trim_right_copy(original.substr(0, offset));
    auto right = boost::trim_left_copy(original.substr(offset));
    auto *second = new AssDialogue(*line);
    auto next = file_->Events.iterator_to(*line);
    file_->Events.insert(++next, *second);
    if (timing == 1 && (!left.empty() || !right.empty())) {
        const auto ratio = double(left.size()) / (left.size() + right.size());
        second->Start = line->End = int(ratio * (line->End - line->Start)) + int(line->Start);
    }
    if (timing == 2) {
        const int startFrame = video_vm_->frameAtTimeMs(line->Start, false);
        const int endFrame = video_vm_->frameAtTimeMs(line->End, true);
        const int frame = std::max(startFrame, std::min(video_vm_->currentFrame(), endFrame));
        second->Start = line->End = video_vm_->timeAtFrameMs(frame, true);
    }
    line->Text = std::move(left);
    second->Text = std::move(right);
    aegisub_qt::commit(file_, "split", AssFile::COMMIT_DIAG_ADDREM | AssFile::COMMIT_DIAG_FULL);
}

QString EditBoxViewModel::text() const {
    const AssDialogue *line = active();
    return line ? toQString(line->Text.get()) : QString();
}

void EditBoxViewModel::setText(const QString &value) {
    const QList<AssDialogue *> targets = metadataTargets();
    if (targets.isEmpty())
        return;
    const std::string new_text = toStdString(value);
    bool changed = false;
    for (auto *line : targets) {
        if (line->Text.get() != new_text) {
            line->Text = new_text;
            changed = true;
        }
    }
    if (!changed)
        return;
    commitEdit(QStringLiteral("Edit text"), AssFile::COMMIT_DIAG_TEXT,
               targets.size() > 1 ? nullptr : targets.first(), kFieldText);
    emit textChanged();
}

int EditBoxViewModel::editorCursorByteOffset() const {
    return utf16ToByteOffset(text(), editor_cursor_position_);
}

void EditBoxViewModel::setEditorCursorPosition(int position) {
    position = std::max(0, position);
    if (position == editor_cursor_position_)
        return;
    editor_cursor_position_ = position;
    emit editorCursorPositionChanged();
}

void EditBoxViewModel::insertColorTag(int kind) {
    AssDialogue *line = active();
    if (!line)
        return;

    static const char *const tags[4] = {"\\1c", "\\2c", "\\3c", "\\4c"};
    static const char *const aliases[4] = {"\\c", "", "", ""};
    if (kind < 0 || kind >= 4)
        return;

    AssStyle const *style = file_ ? file_->GetStyle(line->Style) : nullptr;
    agi::Color color;
    switch (kind) {
    case 0: color = style ? style->primary : AssStyle().primary; break;
    case 1: color = style ? style->secondary : AssStyle().secondary; break;
    case 2: color = style ? style->outline : AssStyle().outline; break;
    default: color = style ? style->shadow : AssStyle().shadow; break;
    }

    const QString old_text = toQString(line->Text.get());
    const size_t cursor = size_t(utf16ToByteOffset(old_text, editor_cursor_position_));
    size_t new_cursor = cursor;
    const std::string new_text = applyColorTag(line->Text.get(), cursor, tags[kind],
                                               aliases[kind], color.GetAssOverrideFormatted(),
                                               &new_cursor);
    if (new_text == line->Text.get())
        return;

    line->Text = new_text;
    // A colour command is always its own undo step, not folded into the text
    // edit that happened just before it.
    resetCoalescing();
    commitEdit(QStringLiteral("set color"), AssFile::COMMIT_DIAG_TEXT, line, kFieldText);
    resetCoalescing();

    const QString result = toQString(line->Text.get());
    const int new_position = byteOffsetToUtf16(result, int(new_cursor));
    setEditorCursorPosition(new_position);
    emit textChanged();
    emit colorTagInserted(result, new_position);
}

// ---------------------------------------------------------------------------
// Times
// ---------------------------------------------------------------------------

int EditBoxViewModel::frameForTime(int ms, bool end) const {
    if (!video_vm_)
        return 0;
    return video_vm_->framerateSnapshot().FrameAtTime(
        ms, end ? agi::vfr::END : agi::vfr::START);
}

int EditBoxViewModel::timeForFrame(int frame, bool end) const {
    if (!video_vm_)
        return 0;
    return video_vm_->framerateSnapshot().TimeAtFrame(
        frame, end ? agi::vfr::END : agi::vfr::START);
}

void EditBoxViewModel::emitTimeFieldsChanged() {
    emit startTimeChanged();
    emit endTimeChanged();
    emit durationChanged();
}

bool EditBoxViewModel::frameModeAvailable() const {
    if (!video_vm_ || !video_vm_->framerateSnapshot().IsLoaded())
        return false;
    // A provider timebase (any open video, including Dummy) or external
    // timecodes are both usable; without either the frame radio stays disabled.
    return video_vm_->hasVideo() || video_vm_->hasExternalTimecodes();
}

void EditBoxViewModel::refreshFrameModeAvailability() {
    const bool available = frameModeAvailable();
    if (available != frame_mode_available_) {
        frame_mode_available_ = available;
        emit frameModeAvailableChanged();
    }
    if (!available && by_frame_)
        setByFrame(false);
    else if (by_frame_)
        emitTimeFieldsChanged();
}

void EditBoxViewModel::setVideoViewModel(VideoViewModel *video) {
    video_vm_ = video;
    if (video_vm_) {
        connect(video_vm_, &VideoViewModel::hasVideoChanged,
                this, &EditBoxViewModel::refreshFrameModeAvailability);
        connect(video_vm_, &VideoViewModel::timecodesChanged,
                this, &EditBoxViewModel::refreshFrameModeAvailability);
        connect(video_vm_, &VideoViewModel::videoInfoChanged,
                this, &EditBoxViewModel::refreshFrameModeAvailability);
    }
    refreshFrameModeAvailability();
}

void EditBoxViewModel::setByFrame(bool value) {
    if (value && !frame_mode_available_)
        value = false;
    if (value == by_frame_)
        return;
    // Display-only switch: no AssFile change, no commit, no dirty flag.
    by_frame_ = value;
    emit byFrameChanged();
    emitTimeFieldsChanged();
}

QString EditBoxViewModel::startTime() const {
    const AssDialogue *line = active();
    if (!line)
        return {};
    if (by_frame_)
        return QString::number(frameForTime(int(line->Start), false));
    return QString::fromStdString(line->Start.GetAssFormatted());
}

void EditBoxViewModel::setStartTime(const QString &value) {
    const QList<AssDialogue *> targets = metadataTargets();
    if (targets.isEmpty())
        return;
    const int new_start = by_frame_ ? timeForFrame(parseFrameNumber(value), false)
                                    : int(agi::Time(toStdString(value)));
    if (last_field_ != kFieldStart || commit_id_ == -1)
        initial_times_.clear();
    bool changed = false;
    for (auto *line : targets) {
        if (!initial_times_.contains(line))
            initial_times_.insert(line, {int(line->Start), int(line->End)});
        auto &initial = initial_times_[line];
        initial.first = new_start;
        // Matches SubsEditBox::CommitTimes(TIME_START): a start pushed past the
        // end also moves the end so the line can never become inverted.
        const int new_end = std::max(new_start, initial.second);
        if (int(line->Start) != new_start || int(line->End) != new_end) {
            line->Start = agi::Time(new_start);
            line->End = agi::Time(new_end);
            changed = true;
        }
    }
    if (!changed)
        return;
    commitEdit(QStringLiteral("Edit start time"), AssFile::COMMIT_DIAG_TIME,
               targets.size() > 1 ? nullptr : targets.first(), kFieldStart);
    emitTimeFieldsChanged();
}

QString EditBoxViewModel::endTime() const {
    const AssDialogue *line = active();
    if (!line)
        return {};
    if (by_frame_)
        return QString::number(frameForTime(int(line->End), true));
    return QString::fromStdString(line->End.GetAssFormatted());
}

void EditBoxViewModel::setEndTime(const QString &value) {
    const QList<AssDialogue *> targets = metadataTargets();
    if (targets.isEmpty())
        return;
    const int new_end = by_frame_ ? timeForFrame(parseFrameNumber(value), true)
                                  : int(agi::Time(toStdString(value)));
    if (last_field_ != kFieldEnd || commit_id_ == -1)
        initial_times_.clear();
    bool changed = false;
    for (auto *line : targets) {
        if (!initial_times_.contains(line))
            initial_times_.insert(line, {int(line->Start), int(line->End)});
        auto &initial = initial_times_[line];
        initial.second = new_end;
        // SubsEditBox::CommitTimes(TIME_END) drags the start back when the new end
        // would be before it.
        const int new_start = std::min(new_end, initial.first);
        if (int(line->Start) != new_start || int(line->End) != new_end) {
            line->End = agi::Time(new_end);
            line->Start = agi::Time(new_start);
            changed = true;
        }
    }
    if (!changed)
        return;
    commitEdit(QStringLiteral("Edit end time"), AssFile::COMMIT_DIAG_TIME,
               targets.size() > 1 ? nullptr : targets.first(), kFieldEnd);
    emitTimeFieldsChanged();
}

QString EditBoxViewModel::duration() const {
    const AssDialogue *line = active();
    if (!line)
        return {};
    if (by_frame_) {
        // SubsEditBox::SetDurationField(): endFrame - startFrame + 1.
        return QString::number(frameForTime(int(line->End), true)
                               - frameForTime(int(line->Start), false) + 1);
    }
    const int ms = std::max(0, int(line->End) - int(line->Start));
    return QString::fromStdString(agi::Time(ms).GetAssFormatted());
}

void EditBoxViewModel::setDuration(const QString &value) {
    const QList<AssDialogue *> targets = metadataTargets();
    if (targets.isEmpty())
        return;

    if (last_field_ != kFieldDuration || commit_id_ == -1)
        initial_times_.clear();

    const int frames = by_frame_ ? parseFrameNumber(value) : 0;
    const int dur_ms = by_frame_ ? 0 : std::max(0, int(agi::Time(toStdString(value))));

    bool changed = false;
    for (auto *line : targets) {
        if (!initial_times_.contains(line))
            initial_times_.insert(line, {int(line->Start), int(line->End)});
        const int start_ms = int(line->Start);
        int new_end = int(line->End);
        if (by_frame_) {
            // SubsEditBox::CommitTimes(TIME_DURATION): frame count N means the end
            // lands on startFrame + N - 1, so duration stays end - start + 1.
            const int start_frame = frameForTime(start_ms, false);
            new_end = timeForFrame(start_frame + frames - 1, true);
        } else {
            new_end = start_ms + dur_ms;
        }
        initial_times_[line].second = new_end;
        if (new_end != int(line->End)) {
            line->End = agi::Time(new_end);
            changed = true;
        }
    }
    if (!changed)
        return;

    commitEdit(QStringLiteral("Edit duration"), AssFile::COMMIT_DIAG_TIME,
               targets.size() > 1 ? nullptr : targets.first(), kFieldDuration);
    emitTimeFieldsChanged();
}

// ---------------------------------------------------------------------------
// Metadata
// ---------------------------------------------------------------------------

bool EditBoxViewModel::comment() const {
    const AssDialogue *line = active();
    return line ? line->Comment : false;
}

void EditBoxViewModel::setComment(bool value) {
    const QList<AssDialogue *> targets = metadataTargets();
    bool changed = false;
    for (auto *line : targets) {
        if (line->Comment != value) {
            line->Comment = value;
            changed = true;
        }
    }
    if (!changed)
        return;
    commitMetadata(QStringLiteral("Toggle comment"), kFieldComment, targets);
    emit commentChanged();
    emit spellTemplateLineChanged();
}

int EditBoxViewModel::layer() const {
    const AssDialogue *line = active();
    return line ? line->Layer : 0;
}

void EditBoxViewModel::setLayer(int value) {
    const QList<AssDialogue *> targets = metadataTargets();
    const int clamped = std::max(0, value);
    bool changed = false;
    for (auto *line : targets) {
        if (line->Layer != clamped) {
            line->Layer = clamped;
            changed = true;
        }
    }
    if (!changed)
        return;
    commitMetadata(QStringLiteral("Edit layer"), kFieldLayer, targets);
    emit layerChanged();
    emit mixChanged();
}

QString EditBoxViewModel::style() const {
    const AssDialogue *line = active();
    return line ? toQString(line->Style.get()) : QString();
}

void EditBoxViewModel::setStyle(const QString &value) {
    const QList<AssDialogue *> targets = metadataTargets();
    const std::string new_style = toStdString(value);
    bool changed = false;
    for (auto *line : targets) {
        if (line->Style.get() != new_style) {
            line->Style = new_style;
            changed = true;
        }
    }
    if (!changed)
        return;
    commitMetadata(QStringLiteral("Edit style"), kFieldStyle, targets);
    emit styleChanged();
    emit mixChanged();
}

QString EditBoxViewModel::actor() const {
    const AssDialogue *line = active();
    return line ? toQString(line->Actor.get()) : QString();
}

void EditBoxViewModel::setActor(const QString &value) {
    const QList<AssDialogue *> targets = metadataTargets();
    const std::string new_actor = toStdString(value);
    bool changed = false;
    for (auto *line : targets) {
        if (line->Actor.get() != new_actor) {
            line->Actor = new_actor;
            changed = true;
        }
    }
    if (!changed)
        return;
    commitMetadata(QStringLiteral("Edit actor"), kFieldActor, targets);
    emit actorChanged();
    emit mixChanged();
}

QString EditBoxViewModel::effect() const {
    const AssDialogue *line = active();
    return line ? toQString(line->Effect.get()) : QString();
}

void EditBoxViewModel::setEffect(const QString &value) {
    const QList<AssDialogue *> targets = metadataTargets();
    const std::string new_effect = toStdString(value);
    bool changed = false;
    for (auto *line : targets) {
        if (line->Effect.get() != new_effect) {
            line->Effect = new_effect;
            changed = true;
        }
    }
    if (!changed)
        return;
    commitMetadata(QStringLiteral("Edit effect"), kFieldEffect, targets);
    emit effectChanged();
    emit spellTemplateLineChanged();
    emit mixChanged();
}

// ---------------------------------------------------------------------------
// Margins
// ---------------------------------------------------------------------------

namespace {
constexpr int kMinMargin = 0;
constexpr int kMaxMargin = 9999;
}

int EditBoxViewModel::marginL() const {
    const AssDialogue *line = active();
    return line ? line->Margin[0] : 0;
}

int EditBoxViewModel::marginR() const {
    const AssDialogue *line = active();
    return line ? line->Margin[1] : 0;
}

int EditBoxViewModel::marginV() const {
    const AssDialogue *line = active();
    return line ? line->Margin[2] : 0;
}

void EditBoxViewModel::applyMargin(int index, int value, int field_key,
                                   const QString &description) {
    if (index < 0 || index > 2)
        return;
    const QList<AssDialogue *> targets = metadataTargets();
    const int clamped = std::clamp(value, kMinMargin, kMaxMargin);
    bool changed = false;
    for (auto *line : targets) {
        if (line->Margin[size_t(index)] != clamped) {
            line->Margin[size_t(index)] = clamped;
            changed = true;
        }
    }
    if (!changed) {
        // The QML field may still show an out-of-range value that was clamped
        // back to the current one; refresh it without touching the document.
        switch (index) {
        case 0: emit marginLChanged(); break;
        case 1: emit marginRChanged(); break;
        default: emit marginVChanged(); break;
        }
        return;
    }
    commitMetadata(description, field_key, targets);
    switch (index) {
    case 0: emit marginLChanged(); break;
    case 1: emit marginRChanged(); break;
    default: emit marginVChanged(); break;
    }
    emit mixChanged();
}

void EditBoxViewModel::setMarginL(int value) {
    applyMargin(0, value, kFieldMarginL, QStringLiteral("Edit left margin"));
}

void EditBoxViewModel::setMarginR(int value) {
    applyMargin(1, value, kFieldMarginR, QStringLiteral("Edit right margin"));
}

void EditBoxViewModel::setMarginV(int value) {
    applyMargin(2, value, kFieldMarginV, QStringLiteral("Edit vertical margin"));
}

// ---------------------------------------------------------------------------
// Multi-selection mixed-value indicators
// ---------------------------------------------------------------------------

bool EditBoxViewModel::styleMixed() const {
    return mixedField(metadataTargets(), [](AssDialogue *line) {
        return line->Style.get();
    });
}

bool EditBoxViewModel::actorMixed() const {
    return mixedField(metadataTargets(), [](AssDialogue *line) {
        return line->Actor.get();
    });
}

bool EditBoxViewModel::effectMixed() const {
    return mixedField(metadataTargets(), [](AssDialogue *line) {
        return line->Effect.get();
    });
}

bool EditBoxViewModel::layerMixed() const {
    return mixedField(metadataTargets(), [](AssDialogue *line) {
        return line->Layer;
    });
}

bool EditBoxViewModel::marginLMixed() const {
    return mixedField(metadataTargets(), [](AssDialogue *line) {
        return line->Margin[0];
    });
}

bool EditBoxViewModel::marginRMixed() const {
    return mixedField(metadataTargets(), [](AssDialogue *line) {
        return line->Margin[1];
    });
}

bool EditBoxViewModel::marginVMixed() const {
    return mixedField(metadataTargets(), [](AssDialogue *line) {
        return line->Margin[2];
    });
}

// ---------------------------------------------------------------------------
// Show Original
// ---------------------------------------------------------------------------

void EditBoxViewModel::captureOriginalText(bool force) {
    AssDialogue *line = active();
    if (!line) {
        original_line_id_ = -1;
        if (!original_text_.isEmpty()) {
            original_text_.clear();
            emit originalTextChanged();
        }
        return;
    }

    // SubsEditBox uses Project's InitialLineState: the text is captured when a
    // different line becomes active and is not touched while that line is
    // edited. Line Ids are globally unique, so they identify the capture even
    // after an undo swapped in fresh AssDialogue copies.
    if (!force && line->Id == original_line_id_)
        return;
    original_line_id_ = line->Id;
    const QString text = toQString(line->Text.get());
    if (text == original_text_)
        return;
    original_text_ = text;
    emit originalTextChanged();
}

void EditBoxViewModel::setShowOriginal(bool value) {
    if (value == show_original_)
        return;
    show_original_ = value;
    // The wx frontend stores this outside the Edit Box group.
    if (config::opt)
        OPT_SET("Subtitle/Show Original")->SetBool(value);
    emit showOriginalChanged();
}

void EditBoxViewModel::handleDocumentReload() {
    resetCoalescing();
    refreshAvailableStyles();
    captureOriginalText(true);
    refreshFrameModeAvailability();
}

// ---------------------------------------------------------------------------
// Edit Style
// ---------------------------------------------------------------------------

void EditBoxViewModel::editActiveStyle() {
    AssDialogue *line = active();
    if (!line || !styles_vm_)
        return;
    const QString style_name = toQString(line->Style.get());
    const int index = styles_vm_->styleNames().indexOf(style_name);
    if (index < 0)
        return;
    styles_vm_->setCurrentIndex(index);
    emit styleEditorRequested(style_name);
}

QVariantMap EditBoxViewModel::calltipAt(const QString &text, int cursorPosition) const {
    if (!call_tips_enabled_ || text.isEmpty())
        return {{QStringLiteral("visible"), false}};
    const std::string bytes = toStdString(text);
    const int bytePos = utf16ToByteOffset(text, cursorPosition);
    const auto tokens = agi::ass::TokenizeDialogueBody(bytes, spellTemplateLine());
    const agi::Calltip tip = agi::GetCalltip(tokens, bytes, static_cast<size_t>(bytePos));
    if (!tip.text)
        return {{QStringLiteral("visible"), false}};
    return {
        {QStringLiteral("visible"), true},
        {QStringLiteral("text"), QString::fromUtf8(tip.text)},
        {QStringLiteral("highlightStart"), static_cast<int>(tip.highlight_start)},
        {QStringLiteral("highlightEnd"), static_cast<int>(tip.highlight_end)},
        {QStringLiteral("tagPosition"), byteOffsetToUtf16(text, static_cast<int>(tip.tag_position))},
    };
}

QString EditBoxViewModel::normalizeTimeText(const QString &value) const {
    return toQString(agi::Time(toStdString(value)).GetAssFormatted());
}
