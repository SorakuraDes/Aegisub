#include "qt_background_runner.h"
#include "viewmodels/app_info_vm.h"
#include "stage17a_attachments_test.h"

#include <libaegisub/exception.h>

#include <QCoreApplication>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QTimer>

#include <chrono>
#include <stdexcept>
#include <thread>

namespace {
using namespace stage17a_attachments_test;

#define CHECK(condition, message) do { if (!(condition)) { \
    qCritical() << "Stage 32B:" << __LINE__ << message; return 1; \
} } while (false)
} // namespace

int runStage32BIntegrationTest(QQmlApplicationEngine &engine) {
    auto *context = engine.rootContext();
    auto *bgVM = qobject_cast<BackgroundProgressViewModel *>(
        object(context->contextProperty(QStringLiteral("backgroundProgressVM"))));
    auto *mainWin = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    CHECK(bgVM && mainWin, "missing backgroundProgressVM or main window");

    const auto restoreDelay = qScopeGuard([&] { bgVM->setShowDelayMs(150); });
    const auto mainThreadId = std::this_thread::get_id();
    aegisub_qt::QtBackgroundRunner runner;

    // 1. Determinate async progress + UI responsiveness
    {
        bgVM->setShowDelayMs(20);
        bool sawVisible = false;
        bool sawTitle = false;
        bool sawMessage = false;
        bool sawProgress = false;
        bool sawDeterminate = false;
        bool sawHotkeysBlocked = false;
        bool workerRanOffMainThread = false;

        QTimer observer;
        observer.setInterval(15);
        QObject::connect(&observer, &QTimer::timeout, &observer, [&] {
            if (bgVM->visible()) {
                sawVisible = true;
                sawTitle |= (bgVM->title() == QStringLiteral("Indexing"));
                sawMessage |= (bgVM->message() == QStringLiteral("Reading frames"));
                sawDeterminate |= !bgVM->indeterminate();
                sawProgress |= (bgVM->progress() > 0.0);
                sawHotkeysBlocked |= mainWin->property("hotkeysBlocked").toBool();
            }
        });
        observer.start();

        runner.Run([&](agi::ProgressSink *ps) {
            workerRanOffMainThread = (std::this_thread::get_id() != mainThreadId);
            ps->SetTitle("Indexing");
            ps->SetMessage("Reading frames");
            for (int i = 1; i <= 5; ++i) {
                ps->SetProgress(i, 5);
                std::this_thread::sleep_for(std::chrono::milliseconds(30));
            }
        });
        observer.stop();
        QCoreApplication::processEvents();

        CHECK(workerRanOffMainThread, "task did not run on worker thread");
        CHECK(sawVisible && sawTitle && sawMessage && sawDeterminate && sawProgress && sawHotkeysBlocked,
              "progress dialog properties were not observed while running:"
              << sawVisible << sawTitle << sawMessage << sawDeterminate << sawProgress << sawHotkeysBlocked);
        CHECK(!bgVM->visible() && !mainWin->property("hotkeysBlocked").toBool(),
              "progress dialog remained visible after completion");
    }

    // 2. Indeterminate mode + Cancel button / VM cancel
    {
        bgVM->setShowDelayMs(20);
        bool sawIndeterminate = false;
        bool taskObservedCancel = false;

        QTimer::singleShot(60, bgVM, [&] {
            if (bgVM->visible() && bgVM->indeterminate())
                sawIndeterminate = true;
            bgVM->cancel();
        });

        runner.Run([&](agi::ProgressSink *ps) {
            ps->SetTitle("Updating font index");
            ps->SetMessage("This may take several minutes");
            ps->SetIndeterminate();
            for (int i = 0; i < 200; ++i) {
                if (ps->IsCancelled()) {
                    taskObservedCancel = true;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        });

        CHECK(sawIndeterminate, "indeterminate state was not observed");
        CHECK(taskObservedCancel, "worker did not observe cancellation");
        CHECK(!bgVM->visible(), "progress dialog still visible after cancel");
    }

    // 3. Exception propagation across worker thread boundary
    {
        bool caughtUserCancel = false;
        try {
            runner.Run([](agi::ProgressSink *) {
                throw agi::UserCancelException("user cancel");
            });
        } catch (agi::UserCancelException const &) {
            caughtUserCancel = true;
        }
        CHECK(caughtUserCancel, "agi::UserCancelException was not propagated");

        bool caughtStdError = false;
        try {
            runner.Run([](agi::ProgressSink *) {
                throw std::runtime_error("boom");
            });
        } catch (std::runtime_error const &) {
            caughtStdError = true;
        }
        CHECK(caughtStdError, "std::runtime_error was not propagated");
        CHECK(!bgVM->visible(), "progress dialog visible after exception");
    }

    // 4. Flicker suppression for fast tasks
    {
        bgVM->setShowDelayMs(150);
        bool everVisible = false;
        const auto conn = QObject::connect(bgVM, &BackgroundProgressViewModel::stateChanged, bgVM, [&] {
            if (bgVM->visible())
                everVisible = true;
        });
        runner.Run([](agi::ProgressSink *ps) {
            ps->SetTitle("Fast task");
            ps->SetProgress(1, 1);
        });
        QObject::disconnect(conn);
        CHECK(!everVisible && !bgVM->visible(), "fast task should not show progress dialog");
    }

    qInfo() << "Stage 32B passed";
    return 0;
}
