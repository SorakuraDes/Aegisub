#pragma once

// libaegisub headers come first: agi::signal (pulled in by ass_file.h and some
// libaegisub headers) has a member named `slots`, which Qt's `#define slots`
// would mangle. This header only uses agi::BackgroundRunner so it stays free of
// both wxWidgets and Qt includes, which also makes it safe to compile into the
// wx-PCH based av_qt_core library.
#include <libaegisub/background_runner.h>

#include <functional>

namespace aegisub_qt {

using BackgroundTaskHandler = std::function<void(std::function<void(agi::ProgressSink *)>)>;

/// Registers the UI-thread runner used by QtBackgroundRunner::Run.
/// Passing an empty handler restores synchronous inline execution.
void SetBackgroundTaskHandler(BackgroundTaskHandler handler);

/// BackgroundRunner for the Qt frontend.
///
/// When a UI handler is registered via SetBackgroundTaskHandler, tasks run on
/// a worker thread while the GUI event loop drives a progress dialog.
/// Without a handler (e.g. standalone tests), tasks fall back to inline
/// synchronous execution.
class QtBackgroundRunner final : public agi::BackgroundRunner {
public:
    void Run(std::function<void(agi::ProgressSink *)> task) override;
};

} // namespace aegisub_qt
