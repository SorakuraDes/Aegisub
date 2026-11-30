/// @file commit_bridge.cpp
/// @brief Qt implementation of the ASS commit bridge.

#include "commit_bridge.h"
#include "qt_wx_string.h"

#include "../ass_file.h"

#include <memory>
#include <utility>

namespace {

/// Keeps the conversion + callback alive for as long as the AssFile keeps the
/// slot connected. The slot lambda captures a shared_ptr, so the AssFile owns
/// the relay and dropping the agi connection releases it again.
class PushStateRelay {
public:
    explicit PushStateRelay(aegisub_qt::PushStateCallback callback)
    : callback_(std::move(callback))
    {
    }

    void onPushState(AssFileCommit commit) {
        callback_(commit.message.utf8(), commit.commit_id, commit.single_line);
    }

private:
    aegisub_qt::PushStateCallback callback_;
};

} // namespace

namespace aegisub_qt {

agi::signal::Connection addUndoManager(AssFile *file, PushStateCallback callback) {
    auto relay = std::make_shared<PushStateRelay>(std::move(callback));
    return agi::signal::Connection(
        file->AddUndoManager([relay](AssFileCommit commit) { relay->onPushState(commit); }));
}

int commit(AssFile *file, const std::string &description, int type, int amend_id,
           AssDialogue *single_line) {
    return file->Commit(wxString(description), type, amend_id, single_line);
}

} // namespace aegisub_qt
