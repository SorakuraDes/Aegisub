#pragma once

#include <QObject>
#include <QString>

#include <functional>
#include <memory>

namespace agi {
class ProgressSink;
}

/// Read-only view model exposing basic information about the Aegisub core
/// that this Qt UI process is linked against.
class AppInfoViewModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString version READ version CONSTANT)

public:
    explicit AppInfoViewModel(QObject *parent = nullptr);

    /// Aegisub core version string, taken from the same version.cpp/git_version.h
    /// machinery the wxWidgets executable uses.
    QString version() const;

private:
    QString version_;
};

/// Runs blocking background tasks (FFMS2 indexing, libass font caching) on a
/// worker thread while driving a QML progress dialog from a local event loop.
class BackgroundProgressViewModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool visible READ visible NOTIFY stateChanged)
    Q_PROPERTY(QString title READ title NOTIFY stateChanged)
    Q_PROPERTY(QString message READ message NOTIFY stateChanged)
    Q_PROPERTY(double progress READ progress NOTIFY stateChanged)
    Q_PROPERTY(bool indeterminate READ indeterminate NOTIFY stateChanged)
    Q_PROPERTY(bool cancelling READ cancelling NOTIFY stateChanged)
    Q_PROPERTY(QString log READ log NOTIFY stateChanged)

public:
    struct TaskState;
    explicit BackgroundProgressViewModel(QObject *parent = nullptr);
    ~BackgroundProgressViewModel() override;

    bool visible() const { return visible_; }
    QString title() const { return title_; }
    QString message() const { return message_; }
    double progress() const { return progress_; }
    bool indeterminate() const { return indeterminate_; }
    bool cancelling() const { return cancelling_; }
    QString log() const { return log_; }

    Q_INVOKABLE void cancel();

    void setShowDelayMs(int ms);
    void runTask(std::function<void(agi::ProgressSink *)> task);

signals:
    void stateChanged();

private:
    bool syncFromState(TaskState &state);

    bool active_ = false;
    bool visible_ = false;
    QString title_;
    QString message_;
    double progress_ = 0.0;
    bool indeterminate_ = false;
    bool cancelling_ = false;
    QString log_;
    int show_delay_ms_ = 150;
    std::shared_ptr<TaskState> current_state_;
};
