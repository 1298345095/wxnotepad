#include "app/file_change_monitor.h"
#include <wx/filename.h>
#include <wx/window.h>
#include <wx/evtloop.h>
#include <wx/modalhook.h>
#include <wx/scopeguard.h>
#include <algorithm>
#include <cstdint>
#include <limits>

namespace {
// Notepad4 reads the signed INI values into DWORDs. wxTimer accepts a
// positive int, matching the original SetTimer upper bound.
int TimerInterval(uint32_t milliseconds) {
    return static_cast<int>(std::clamp<uint32_t>(milliseconds, 1, std::numeric_limits<int>::max()));
}
} // namespace

FileChangeMonitor::FileChangeMonitor(wxWindow& owner, std::function<Decision()> decide)
    : owner_(owner), decide_(std::move(decide)), checkTimer_(this), reloadTimer_(this) {
    Bind(wxEVT_FSWATCHER, [this](wxFileSystemWatcherEvent&) { notified_ = true; });
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Check(); }, checkTimer_.GetId());
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Decide(); }, reloadTimer_.GetId());
}

FileChangeMonitor::~FileChangeMonitor() {
    Stop();
}

void FileChangeMonitor::Stop() {
    path_.clear();
    Pause();
}

void FileChangeMonitor::Pause() {
    checkTimer_.Stop();
    reloadTimer_.Stop();
    if (watcher_) watcher_->RemoveAll();
    notified_ = false;
}

void FileChangeMonitor::Refresh(const wxString& path, const FileWatchingOptions& options,
                                std::optional<Identity> sourceVersion) {
    if (!deciding_) Pause();
    options_ = options;
    if (path.empty() || options.mode == FileWatchingMode::None) {
        path_.clear();
        return;
    }
    path_ = path;
    directory_ = wxFileName(path).GetPath();
    // A load or save inside the decision can update the target. Decide resumes it once the UI returns.
    const auto current = sourceVersion ? *sourceVersion : DocumentFiles::ReadVersion(path_).value_or(Identity{});
    if (deciding_)
        baseline_ = current;
    else
        Resume(current);
}

void FileChangeMonitor::Reconfigure(const wxString& path, const FileWatchingOptions& options) {
    if (path_.empty() || path != path_ || options.mode == FileWatchingMode::None) {
        Refresh(path, options);
        return;
    }
    // Changing the timer or watch mode does not acknowledge an external write.
    if (options_ == options) return;
    options_ = options;
    if (deciding_) return;
    Pause();
    Resume(baseline_);
}

void FileChangeMonitor::AcknowledgeCopy(const wxString& destination, const DocumentFiles::FileVersion& saved) {
    if (DocumentFiles::CopyReplacedSource(path_, destination, saved)) baseline_ = saved;
}

void FileChangeMonitor::AcknowledgeWriteTime(const DocumentFiles::WriteTimeUpdate& update) {
    if (path_.empty() || !update.after) return;
    // OPEN_ALWAYS may recreate the backing file. Otherwise a metadata-only
    // operation must leave any previously unseen contents pending.
    if (!update.before.exists && !update.after->size)
        baseline_ = *update.after;
    else if (baseline_ == update.before)
        baseline_.lastWrite = update.after->lastWrite;
}

void FileChangeMonitor::Resume(Identity baseline) {
    baseline_ = baseline;
    lastIdentityCheck_ = std::chrono::steady_clock::now();
    // Startup Open runs in wxApp::OnInit. Inotify needs an active event loop;
    // the first timer check installs it once that loop runs.
    if (!(options_.flags & FileWatchingOption_LogFile) && wxEventLoopBase::GetActive()) InstallWatch();
    checkTimer_.Start(TimerInterval(static_cast<uint32_t>(options_.checkInterval)));
}

void FileChangeMonitor::InstallWatch() {
    if (!watcher_) {
        watcher_ = std::make_unique<wxFileSystemWatcher>();
        watcher_->SetOwner(this);
    }
    watcher_->Add(wxFileName::DirName(directory_), wxFSW_EVENT_CREATE | wxFSW_EVENT_DELETE | wxFSW_EVENT_RENAME |
                                                       wxFSW_EVENT_MODIFY | wxFSW_EVENT_ATTRIB);
    notified_ = true;
}

void FileChangeMonitor::Check() {
    if (path_.empty() || deciding_) return;
    const auto now = std::chrono::steady_clock::now();
    if (!(options_.flags & FileWatchingOption_LogFile)) {
        if (!watcher_) InstallWatch();
        // A cross-directory symbolic-link target need not produce an event in
        // the watched directory. Keep a low-frequency identity check as well.
        constexpr auto IdentityCheckInterval = std::chrono::seconds(1);
        if (!notified_ && now - lastIdentityCheck_ < IdentityCheckInterval) return;
    }
    lastIdentityCheck_ = now;
    notified_ = false;
    // An unavailable version is not evidence of deletion. Keep the last
    // known identity and try again on the next notification or poll.
    const auto current = DocumentFiles::ReadVersion(path_);
    if (!current || *current == baseline_) return;
    // One change owns one pending decision. Further writes are read together
    // after the original fixed delay, rather than restarting that delay.
    Pause();
    if (options_.mode == FileWatchingMode::AutoReload) {
        // WatchTimerProc requires a DWORD elapsed time strictly greater
        // than the timeout, which is impossible for an INI value of -1.
        if (options_.autoReloadDelay != -1)
            reloadTimer_.StartOnce(TimerInterval(static_cast<uint32_t>(options_.autoReloadDelay)));
    } else
        Decide();
}

void FileChangeMonitor::Decide() {
    if (path_.empty() || deciding_ || owner_.IsBeingDeleted()) return;
    // A long unsigned timeout can span more than one wxTimer interval.
    // Polling has been paused since the check that observed the change.
    if (options_.mode == FileWatchingMode::AutoReload && options_.autoReloadDelay < 0) {
        const std::chrono::milliseconds timeout(static_cast<uint32_t>(options_.autoReloadDelay));
        const auto elapsed = std::chrono::steady_clock::now() - lastIdentityCheck_;
        if (elapsed < timeout) {
            const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(timeout - elapsed);
            reloadTimer_.StartOnce(TimerInterval(static_cast<uint32_t>(remaining.count())));
            return;
        }
    }
    // GTK uses a native grab for modal dialogs and can leave the owner enabled.
    // Keep the change pending until the dialog returns, even for auto-reload.
    if (!owner_.IsEnabled() || wxModalDialogHook::GetOpenCount() != 0) {
        reloadTimer_.StartOnce(TimerInterval(static_cast<uint32_t>(options_.checkInterval)));
        return;
    }
    // The original file may have returned during the delay or a modal
    // dialog. A redundant reload would discard the editor's undo history.
    const auto current = DocumentFiles::ReadVersion(path_);
    if (!current || *current == baseline_) {
        Resume(baseline_);
        return;
    }
    // A declined prompt only acknowledges the version that triggered it. A
    // successful save can explicitly refresh this baseline inside the dialog.
    baseline_ = *current;
    deciding_ = true;
    wxON_BLOCK_EXIT_SET(deciding_, false);
    const auto decision = decide_();
    if (decision == Decision::Stop) path_.clear();
    if (path_.empty() || owner_.IsBeingDeleted()) return;
    // Reload refreshes the baseline from the handle that supplied the text.
    // This includes writes before the read and leaves later writes pending.
    Resume(baseline_);
}
