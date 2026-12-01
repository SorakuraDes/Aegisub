#pragma once

#include <QObject>
#include <QStringList>

#include <map>
#include <memory>
#include <set>
#include <string>

namespace agi { class SpellChecker; }
class AssFile;
class EditBoxViewModel;
class SubtitleGridModel;

class SpellCheckerViewModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString word READ word NOTIFY wordChanged)
    Q_PROPERTY(QStringList suggestions READ suggestions NOTIFY wordChanged)
    Q_PROPERTY(QString replacement READ replacement WRITE setReplacement NOTIFY replacementChanged)
    Q_PROPERTY(QStringList languages READ languages NOTIFY languagesChanged)
    Q_PROPERTY(int languageIndex READ languageIndex NOTIFY languagesChanged)
    Q_PROPERTY(bool canAdd READ canAdd NOTIFY wordChanged)
    Q_PROPERTY(bool canRemove READ canRemove NOTIFY replacementChanged)
    Q_PROPERTY(bool skipComments READ skipComments WRITE setSkipComments NOTIFY filtersChanged)
    Q_PROPERTY(bool skipUppercase READ skipUppercase WRITE setSkipUppercase NOTIFY filtersChanged)

public:
    SpellCheckerViewModel(AssFile &file, SubtitleGridModel &grid, EditBoxViewModel &editor);
    ~SpellCheckerViewModel() override;

    QString word() const;
    QStringList suggestions() const { return suggestions_; }
    QString replacement() const { return replacement_; }
    void setReplacement(const QString &value);
    QStringList languages() const { return labels_; }
    int languageIndex() const { return language_index_; }
    bool canAdd() const;
    bool canRemove() const;
    bool skipComments() const;
    bool skipUppercase() const;
    void setSkipComments(bool enabled);
    void setSkipUppercase(bool enabled);

    Q_INVOKABLE bool open();
    Q_INVOKABLE void close();
    Q_INVOKABLE void changeLanguage(int index);
    Q_INVOKABLE void replace(bool all);
    Q_INVOKABLE void ignore(bool all);
    Q_INVOKABLE void addWord();
    Q_INVOKABLE void removeWord();

signals:
    void wordChanged();
    void replacementChanged();
    void languagesChanged();
    void filtersChanged();
    void highlightRequested(int start, int end);
    void notice(const QString &message);
    void finished();

private:
    void resetScan();
    bool findNext();
    void showWord(const std::string &value);
    void reportDictionaryFailure(const QString &detail);

    AssFile &file_;
    SubtitleGridModel &grid_;
    EditBoxViewModel &editor_;
    std::unique_ptr<agi::SpellChecker> engine_;
    QStringList languages_;
    QStringList labels_;
    int language_index_ = -1;
    std::map<std::string, std::string> auto_replace_;
    std::set<std::string> auto_ignore_;
    QStringList suggestions_;
    QString replacement_;
    std::string word_;
    int row_ = -1;
    int anchor_row_ = -1;
    int hit_id_ = -1;
    size_t word_start_ = 0;
    size_t offset_ = 0;
    size_t anchor_offset_ = 0;
    bool wrapped_ = false;
};
