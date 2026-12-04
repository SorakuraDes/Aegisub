// Must come before any Qt header: agi::signal has members named `slots`.
#include <libaegisub/background_runner.h>
#include <libaegisub/exception.h>
#include <libaegisub/format.h>
#include <libaegisub/log.h>

#include "app_info_vm.h"

// Aegisub's own version API (src/version.h + src/version.cpp), which in turn
// reads the generated build/git_version.h. Reusing the very same translation
// unit the wxWidgets build uses keeps the two frontends in sync.
#include "../../version.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QMetaObject>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <exception>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

AppInfoViewModel::AppInfoViewModel(QObject *parent)
: QObject(parent)
, version_(QString::fromStdString(agi::format("%s", std::string(GetVersionNumber()))))
{
}

QString AppInfoViewModel::version() const {
    return version_;
}

struct BackgroundProgressViewModel::TaskState {
    std::mutex mutex;
    std::string title;
    std::string message;
    std::string log;
    double progress = 0.0;
    bool indeterminate = false;
    bool dirty = false;
    std::atomic<bool> cancelled{false};
    std::atomic<bool> finished{false};
    std::exception_ptr exception;
};

namespace {

class AsyncProgressSink final : public agi::ProgressSink {
public:
    explicit AsyncProgressSink(std::shared_ptr<BackgroundProgressViewModel::TaskState> state)
    : state_(std::move(state))
    {
    }

    void SetIndeterminate() override {
        std::lock_guard<std::mutex> lock(state_->mutex);
        state_->indeterminate = true;
        state_->dirty = true;
    }

    void SetTitle(std::string const &title) override {
        std::lock_guard<std::mutex> lock(state_->mutex);
        state_->title = title;
        state_->dirty = true;
    }

    void SetMessage(std::string const &msg) override {
        std::lock_guard<std::mutex> lock(state_->mutex);
        state_->message = msg;
        state_->dirty = true;
    }

    void SetProgress(int64_t current, int64_t total) override {
        std::lock_guard<std::mutex> lock(state_->mutex);
        state_->indeterminate = false;
        state_->progress = total > 0
            ? std::clamp(double(current) / double(total), 0.0, 1.0)
            : 0.0;
        state_->dirty = true;
    }

    void Log(std::string const &message) override {
        LOG_I("qt/background") << message;
        std::lock_guard<std::mutex> lock(state_->mutex);
        if (!state_->log.empty() && !message.empty())
            state_->log.push_back('\n');
        state_->log += message;
        state_->dirty = true;
    }

    void SetStayOpen(bool) override {}

    bool IsCancelled() override {
        return state_->cancelled.load(std::memory_order_acquire);
    }

private:
    std::shared_ptr<BackgroundProgressViewModel::TaskState> state_;
};

} // namespace

BackgroundProgressViewModel::BackgroundProgressViewModel(QObject *parent)
: QObject(parent)
{
}

BackgroundProgressViewModel::~BackgroundProgressViewModel() = default;

void BackgroundProgressViewModel::setShowDelayMs(int ms) {
    show_delay_ms_ = std::max(0, ms);
}

void BackgroundProgressViewModel::cancel() {
    if (!current_state_)
        return;
    current_state_->cancelled.store(true, std::memory_order_release);
    if (!cancelling_) {
        cancelling_ = true;
        emit stateChanged();
    }
}

bool BackgroundProgressViewModel::syncFromState(TaskState &state) {
    std::string nextTitle;
    std::string nextMessage;
    std::string nextLog;
    double nextProgress = 0.0;
    bool nextIndeterminate = false;

    {
        std::lock_guard<std::mutex> lock(state.mutex);
        if (!state.dirty)
            return false;
        nextTitle = state.title;
        nextMessage = state.message;
        nextLog = state.log;
        nextProgress = state.progress;
        nextIndeterminate = state.indeterminate;
        state.dirty = false;
    }

    const QString qTitle = QString::fromUtf8(nextTitle.data(), int(nextTitle.size()));
    const QString qMessage = QString::fromUtf8(nextMessage.data(), int(nextMessage.size()));
    const QString qLog = QString::fromUtf8(nextLog.data(), int(nextLog.size()));
    const bool changed = title_ != qTitle || message_ != qMessage || log_ != qLog
        || progress_ != nextProgress || indeterminate_ != nextIndeterminate;
    title_ = qTitle;
    message_ = qMessage;
    log_ = qLog;
    progress_ = nextProgress;
    indeterminate_ = nextIndeterminate;
    return changed;
}

void BackgroundProgressViewModel::runTask(std::function<void(agi::ProgressSink *)> task) {
    auto state = std::make_shared<TaskState>();
    if (!QCoreApplication::instance() || QThread::currentThread() != thread() || active_) {
        AsyncProgressSink sink(state);
        task(&sink);
        return;
    }

    active_ = true;
    visible_ = false;
    cancelling_ = false;
    title_.clear();
    message_.clear();
    log_.clear();
    progress_ = 0.0;
    indeterminate_ = false;
    current_state_ = state;

    QEventLoop loop;
    QTimer showTimer;
    showTimer.setSingleShot(true);
    QObject::connect(&showTimer, &QTimer::timeout, this, [&] {
        if (state->finished.load(std::memory_order_acquire))
            return;
        syncFromState(*state);
        if (!visible_) {
            visible_ = true;
            emit stateChanged();
        }
    });

    QTimer pollTimer;
    pollTimer.setInterval(30);
    QObject::connect(&pollTimer, &QTimer::timeout, this, [&] {
        if (state->finished.load(std::memory_order_acquire)) {
            loop.quit();
            return;
        }
        if (syncFromState(*state) && visible_)
            emit stateChanged();
    });

    showTimer.start(show_delay_ms_);
    pollTimer.start();

    std::thread worker([state, task = std::move(task)]() mutable {
        try {
            AsyncProgressSink sink(state);
            task(&sink);
        } catch (...) {
            state->exception = std::current_exception();
        }
        state->finished.store(true, std::memory_order_release);
    });

    if (!state->finished.load(std::memory_order_acquire))
        loop.exec();

    worker.join();
    showTimer.stop();
    pollTimer.stop();

    const bool wasVisible = visible_;
    visible_ = false;
    active_ = false;
    cancelling_ = false;
    current_state_.reset();
    if (wasVisible)
        emit stateChanged();

    if (state->exception)
        std::rethrow_exception(state->exception);
}
