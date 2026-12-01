#pragma once

#include <QObject>
#include <QStringList>
#include <QVariantMap>

#include <memory>
#include <string>

class SpellService final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList languages READ languages NOTIFY dictionaryChanged)
    Q_PROPERTY(QStringList labels READ labels NOTIFY dictionaryChanged)
    Q_PROPERTY(QString language READ language NOTIFY dictionaryChanged)
    Q_PROPERTY(bool enabled READ enabled NOTIFY dictionaryChanged)
    Q_PROPERTY(quint64 revision READ revision NOTIFY dictionaryChanged)

public:
    SpellService();
    ~SpellService() override;

    QStringList languages() const;
    QStringList labels() const;
    QString language() const;
    bool enabled() const;
    quint64 revision() const;
    void synchronize();
    bool check(const std::string &word);
    bool canAdd(const std::string &word) const;
    bool canRemove(const std::string &word) const;
    QStringList suggestions(const std::string &word) const;

    Q_INVOKABLE bool setLanguage(const QString &language);
    Q_INVOKABLE bool add(const QString &word);
    Q_INVOKABLE bool remove(const QString &word);
    Q_INVOKABLE QVariantMap wordAt(const QString &text, int position, bool isTemplate);
    Q_INVOKABLE QString error() const;

signals:
    void dictionaryChanged();

private:
    void reload(bool rebuild);
    void queueReload(bool rebuild);
    bool changeWord(const QString &word, bool adding);
    struct State;
    std::unique_ptr<State> state_;
};
