#pragma once

#include <libaegisub/signal.h>

#include <QObject>
#include <QStringList>
#include <QVariantMap>
#include <memory>
#include <vector>

class AssDialogue;
class AssDialogueBlock;
class AssFile;
class SubtitleGridModel;
class UndoManager;
class VideoViewModel;

class StylingAssistantViewModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList styles READ styles NOTIFY stylesChanged)
    Q_PROPERTY(QString lineText READ lineText NOTIFY lineChanged)
    Q_PROPERTY(QString lineStyle READ lineStyle NOTIFY lineChanged)
    Q_PROPERTY(QString styleName MEMBER style_name_)
    Q_PROPERTY(bool seek MEMBER seek_)

public:
    StylingAssistantViewModel(AssFile &file, SubtitleGridModel &grid, VideoViewModel &video, UndoManager &undo);
    QStringList styles() const;
    QString lineText() const;
    QString lineStyle() const;
    Q_INVOKABLE void setOpened(bool opened);
    Q_INVOKABLE void setActive(bool active);
    Q_INVOKABLE QVariantMap complete(const QString &prefix) const;
    Q_INVOKABLE bool commit(bool next);
    void step(int delta);

signals:
    void stylesChanged();
    void lineChanged();

private:
    void refreshLine();
    void onCommit(int type, const AssDialogue *);
    AssFile &file_;
    SubtitleGridModel &grid_;
    VideoViewModel &video_;
    agi::signal::Connection connection_;
    QString style_name_;
    bool opened_ = false;
    bool active_ = false;
    bool seek_ = true;
};

class TranslationAssistantViewModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString currentBlock READ currentBlock NOTIFY displayChanged)
    Q_PROPERTY(int lineNumber READ lineNumber NOTIFY displayChanged)
    Q_PROPERTY(int lineCount READ lineCount NOTIFY displayChanged)
    Q_PROPERTY(QString draft MEMBER draft_)
    Q_PROPERTY(bool seek MEMBER seek_)
    Q_PROPERTY(bool opened READ opened NOTIFY openedChanged)

public:
    TranslationAssistantViewModel(AssFile &file, SubtitleGridModel &grid, VideoViewModel &video, UndoManager &undo);
    ~TranslationAssistantViewModel() override;
    QString currentBlock() const;
    int lineNumber() const;
    int lineCount() const;
    bool opened() const { return opened_; }
    Q_INVOKABLE bool open();
    Q_INVOKABLE void close();
    Q_INVOKABLE QString originalHtml(const QString &color) const;
    void commit(bool next);
    bool step(int delta);
    void insertOriginal();

signals:
    void displayChanged();
    void openedChanged();
    void finished();
    void insertRequested(const QString &text);

private:
    using Blocks = std::vector<std::unique_ptr<AssDialogueBlock>>;
    bool find(int row, int index, int delta, const Blocks *current = nullptr);
    void refresh();
    void refreshActive();
    void onCommit(int type, const AssDialogue *);
    AssFile &file_;
    SubtitleGridModel &grid_;
    VideoViewModel &video_;
    agi::signal::Connection connection_;
    Blocks blocks_;
    qsizetype block_ = 0;
    int row_ = -1;
    QString draft_;
    bool opened_ = false;
    bool seek_ = true;
    bool selecting_ = false;
    bool committing_ = false;
};
