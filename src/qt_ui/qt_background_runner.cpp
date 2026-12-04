#include "qt_background_runner.h"

#include <libaegisub/log.h>

#include <cstdint>
#include <mutex>
#include <string>
#include <utility>

namespace aegisub_qt {
namespace {

/// No-op progress sink: provider setup is synchronous here and there is no
/// progress UI to report to.
class QtProgressSink final : public agi::ProgressSink {
public:
    void SetIndeterminate() override {}
    void SetTitle(std::string const &) override {}
    void SetMessage(std::string const &) override {}
    void SetProgress(int64_t, int64_t) override {}
    void Log(std::string const &message) override { LOG_I("qt/background") << message; }
    void SetStayOpen(bool) override {}
    bool IsCancelled() override { return false; }
};

std::mutex &handlerMutex() {
    static std::mutex m;
    return m;
}

BackgroundTaskHandler &storedHandler() {
    static BackgroundTaskHandler h;
    return h;
}

} // namespace

void SetBackgroundTaskHandler(BackgroundTaskHandler handler) {
    std::lock_guard<std::mutex> lock(handlerMutex());
    storedHandler() = std::move(handler);
}

void QtBackgroundRunner::Run(std::function<void(agi::ProgressSink *)> task) {
    BackgroundTaskHandler handler;
    {
        std::lock_guard<std::mutex> lock(handlerMutex());
        handler = storedHandler();
    }
    if (handler) {
        handler(std::move(task));
        return;
    }
    QtProgressSink sink;
    task(&sink);
}

} // namespace aegisub_qt
