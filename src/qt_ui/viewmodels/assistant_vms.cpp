#include "assistant_vms.h"

#include "../commit_bridge.h"
#include "../../ass_dialogue.h"
#include "../../ass_file.h"
#include "../../options.h"
#include "subtitle_grid_model.h"
#include "undo_manager.h"
#include "video_vm.h"

#include <QScopedValueRollback>
#include <boost/algorithm/string/classification.hpp>
#include <boost/algorithm/string/predicate.hpp>

namespace {

// The translation assistant never edits override parameters. Keep the original
// bytes when UpdateText serializes the parsed blocks back to the event.
class UneditedOverride final : public AssDialogueBlock {
public:
    using AssDialogueBlock::AssDialogueBlock;
    AssBlockType GetType() const override { return AssBlockType::OVERRIDE; }
};

auto translationBlocks(const AssDialogue &line) {
    auto blocks = line.ParseTags();
    const auto &text = line.Text.get();
    size_t offset = 0;
    for (auto &block : blocks) {
        if (block->GetType() == AssBlockType::OVERRIDE) {
            const auto end = text.find('}', offset);
            block = std::make_unique<UneditedOverride>(text.substr(offset, end - offset + 1));
        }
        offset += block->GetText().size();
    }
    return blocks;
}

} // namespace

StylingAssistantViewModel::StylingAssistantViewModel(
    AssFile &file, SubtitleGridModel &grid, VideoViewModel &video, UndoManager &undo)
    : file_(file), grid_(grid), video_(video),
      connection_(file.AddCommitListener(&StylingAssistantViewModel::onCommit, this)) {
    connect(&grid, &SubtitleGridModel::activeRowChanged, this, &StylingAssistantViewModel::refreshLine);
    connect(&undo, &UndoManager::restored, this, [this] { onCommit(AssFile::COMMIT_NEW, nullptr); });
}

QStringList StylingAssistantViewModel::styles() const {
    QStringList names;
    for (const auto &style : file_.GetStyles())
        names.append(QString::fromStdString(style));
    return names;
}

QString StylingAssistantViewModel::lineText() const {
    const auto *line = grid_.getActiveDialogue();
    return line ? QString::fromStdString(line->Text.get()) : QString{};
}

QString StylingAssistantViewModel::lineStyle() const {
    const auto *line = grid_.getActiveDialogue();
    return line ? QString::fromStdString(line->Style.get()) : QString{};
}

void StylingAssistantViewModel::setOpened(bool opened) {
    if (opened_ == opened)
        return;
    opened_ = opened;
    if (opened) {
        emit stylesChanged();
        refreshLine();
    }
}

void StylingAssistantViewModel::setActive(bool active) {
    active_ = active;
    if (!opened_ || !active_)
        return;
    emit stylesChanged();
    if (seek_)
        video_.seekToActiveLine();
}

void StylingAssistantViewModel::refreshLine() {
    if (!opened_)
        return;
    style_name_ = lineStyle();
    emit lineChanged();
    if (seek_ && active_)
        video_.seekToActiveLine();
}

void StylingAssistantViewModel::onCommit(int type, const AssDialogue *) {
    if (!opened_)
        return;
    if (type == AssFile::COMMIT_NEW || (type & AssFile::COMMIT_STYLES))
        emit stylesChanged();
    if (type == AssFile::COMMIT_NEW || (type & (AssFile::COMMIT_DIAG_ADDREM | AssFile::COMMIT_ORDER)))
        QMetaObject::invokeMethod(this, &StylingAssistantViewModel::refreshLine, Qt::QueuedConnection);
    else if (type & AssFile::COMMIT_DIAG_TEXT)
        refreshLine();
}

QVariantMap StylingAssistantViewModel::complete(const QString &prefix) const {
    if (prefix.isEmpty())
        return {{QStringLiteral("valid"), true}, {QStringLiteral("text"), prefix}};
    for (const auto &name : styles()) {
        if (name.startsWith(prefix, Qt::CaseInsensitive))
            return {{QStringLiteral("valid"), true}, {QStringLiteral("text"), name}};
    }
    return {{QStringLiteral("valid"), false}, {QStringLiteral("text"), prefix}};
}

bool StylingAssistantViewModel::commit(bool next) {
    auto *line = grid_.getActiveDialogue();
    const auto name = style_name_.toStdString();
    if (!opened_ || !line || !file_.GetStyle(name))
        return false;

    line->Style = name;
    aegisub_qt::commit(&file_, "styling assistant", AssFile::COMMIT_DIAG_META, -1, line);
    if (next)
        step(1);
    return true;
}

void StylingAssistantViewModel::step(int delta) {
    const int row = grid_.activeRow() + delta;
    if (grid_.dialogueAt(row))
        grid_.selectSingle(row);
}

TranslationAssistantViewModel::TranslationAssistantViewModel(
    AssFile &file, SubtitleGridModel &grid, VideoViewModel &video, UndoManager &undo)
    : file_(file), grid_(grid), video_(video),
      connection_(file.AddCommitListener(&TranslationAssistantViewModel::onCommit, this)) {
    connect(&grid, &SubtitleGridModel::activeRowChanged, this, &TranslationAssistantViewModel::refreshActive);
    connect(&undo, &UndoManager::restored, this, &TranslationAssistantViewModel::refreshActive);
}

TranslationAssistantViewModel::~TranslationAssistantViewModel() = default;

QString TranslationAssistantViewModel::currentBlock() const {
    return blocks_.empty() ? QString{} : QString::fromStdString(blocks_[block_]->GetText());
}

int TranslationAssistantViewModel::lineNumber() const { return row_ + 1; }
int TranslationAssistantViewModel::lineCount() const { return grid_.lineCount(); }

bool TranslationAssistantViewModel::open() {
    if (opened_)
        return true;
    video_.stopPlayback();
    seek_ = true;
    if (!find(qMax(0, grid_.activeRow()), 0, 1))
        return false;
    opened_ = true;
    emit openedChanged();
    return true;
}

void TranslationAssistantViewModel::close() {
    if (!opened_)
        return;
    opened_ = false;
    blocks_.clear();
    row_ = -1;
    draft_.clear();
    emit openedChanged();
}

bool TranslationAssistantViewModel::find(int row, int index, int delta, const Blocks *current) {
    const bool skipWhitespace = !config::opt || OPT_GET("Tool/Translation Assistant/Skip Whitespace")->GetBool();
    for (; auto *line = grid_.dialogueAt(row); row += delta) {
        auto parsed = current ? Blocks{} : translationBlocks(*line);
        const auto &blocks = current ? *current : parsed;
        if (delta < 0 && index == -2)
            index = int(blocks.size()) - 1;
        for (; index >= 0 && index < int(blocks.size()); index += delta) {
            const auto &block = blocks[index];
            if (block->GetType() != AssBlockType::PLAIN ||
                (skipWhitespace && boost::all(block->GetText(), boost::is_space())))
                continue;
            if (!current)
                blocks_ = std::move(parsed);
            block_ = index;
            row_ = row;
            const QScopedValueRollback guard(selecting_, true);
            if (row != grid_.activeRow())
                grid_.selectSingle(row);
            refresh();
            return true;
        }
        current = nullptr;
        index = delta > 0 ? 0 : -2;
    }
    return false;
}

bool TranslationAssistantViewModel::step(int delta) {
    return opened_ && find(row_, int(block_) + delta, delta, &blocks_);
}

void TranslationAssistantViewModel::refresh() {
    draft_.clear();
    if (seek_)
        video_.seekToActiveLine();
    emit displayChanged();
}

void TranslationAssistantViewModel::refreshActive() {
    if (opened_ && !selecting_ && !committing_ && !find(grid_.activeRow(), 0, 1)) {
        close();
        emit finished();
    }
}

void TranslationAssistantViewModel::onCommit(int type, const AssDialogue *) {
    if (!opened_ || committing_)
        return;
    // Structural commit listeners run before the grid may have rebuilt its
    // document rows and selected the replacement for a deleted active line.
    if (type == AssFile::COMMIT_NEW || (type & (AssFile::COMMIT_DIAG_ADDREM | AssFile::COMMIT_ORDER)))
        QMetaObject::invokeMethod(this, &TranslationAssistantViewModel::refreshActive, Qt::QueuedConnection);
    else if (type & AssFile::COMMIT_DIAG_TEXT)
        refreshActive();
}

QString TranslationAssistantViewModel::originalHtml(const QString &color) const {
    QString html = QStringLiteral("<span style=\"white-space:pre-wrap\">");
    for (qsizetype index = 0; index < qsizetype(blocks_.size()); ++index) {
        const auto text = QString::fromStdString(blocks_[index]->GetText()).toHtmlEscaped();
        if (index == block_)
            html += QStringLiteral("<b style=\"color:%1\">%2</b>").arg(color.toHtmlEscaped(), text);
        else
            html += text;
    }
    return html + QStringLiteral("</span>");
}

void TranslationAssistantViewModel::commit(bool next) {
    auto *line = grid_.dialogueAt(row_);
    if (!opened_ || !line || blocks_.empty())
        return;

    QString value = draft_;
    value.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    value.replace(u'\r', u'\n');
    value.replace(QStringLiteral("\n"), QStringLiteral("\\N"));
    blocks_[block_] = std::make_unique<AssDialogueBlockPlain>(value.toStdString());
    line->UpdateText(blocks_);
    {
        const QScopedValueRollback guard(committing_, true);
        aegisub_qt::commit(&file_, "translation assistant", AssFile::COMMIT_DIAG_TEXT, -1, line);
    }
    if (!next)
        refresh();
    else if (!step(1)) {
        close();
        emit finished();
    }
}

void TranslationAssistantViewModel::insertOriginal() {
    if (opened_)
        emit insertRequested(currentBlock());
}
