#include "app/file_change_monitor.h"
#include <wx/filename.h>
#include <wx/window.h>
#include <wx/evtloop.h>
#include <wx/scopeguard.h>
#include <algorithm>
#ifdef __WXMSW__
#include <windows.h>
#else
#include <sys/stat.h>
#endif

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

void FileChangeMonitor::Refresh(const wxString& path, const FileWatchingOptions& options) {
    if (!deciding_) Pause();
    options_ = options;
    if (path.empty() || options.mode == FileWatchingMode::None) {
        path_.clear();
        return;
    }
#ifdef __WXMSW__
    path_ = path.ToStdWstring();
#else
    path_ = path.ToStdString(wxConvUTF8);
#endif
    directory_ = wxFileName(path).GetPath();
    // A load or save inside the decision can update the target. Decide resumes it once the UI returns.
    if (!deciding_) Resume(ReadIdentity());
}

void FileChangeMonitor::Resume(Identity baseline) {
    baseline_ = baseline;
    lastIdentityCheck_ = std::chrono::steady_clock::now();
    // Startup Open runs in wxApp::OnInit. Inotify needs an active event loop;
    // the first timer check installs it once that loop runs.
    if (!(options_.flags & FileWatchingOption_LogFile) && wxEventLoopBase::GetActive()) InstallWatch();
    checkTimer_.Start(std::max(options_.checkInterval, 1));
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

FileChangeMonitor::Identity FileChangeMonitor::ReadIdentity() const {
#ifdef __WXMSW__
    const auto handle =
        CreateFileW(path_.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return {};
    BY_HANDLE_FILE_INFORMATION info{};
    const bool read = GetFileInformationByHandle(handle, &info) != 0;
    CloseHandle(handle);
    if (!read || (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return {};
    const auto combine = [](DWORD high, DWORD low) { return (static_cast<uint64_t>(high) << 32) | low; };
    return {true, info.dwVolumeSerialNumber, combine(info.nFileIndexHigh, info.nFileIndexLow),
            combine(info.ftLastWriteTime.dwHighDateTime, info.ftLastWriteTime.dwLowDateTime),
            combine(info.nFileSizeHigh, info.nFileSizeLow)};
#else
    struct stat info{};
    if (::stat(path_.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) return {};
    const auto modified = std::chrono::seconds(info.st_mtim.tv_sec) + std::chrono::nanoseconds(info.st_mtim.tv_nsec);
    return {true, info.st_dev, info.st_ino, static_cast<uint64_t>(modified.count()),
            static_cast<uintmax_t>(info.st_size)};
#endif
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
    if (ReadIdentity() == baseline_) return;
    // One change owns one pending decision. Further writes are read together
    // after the original fixed delay, rather than restarting that delay.
    Pause();
    if (options_.mode == FileWatchingMode::AutoReload)
        reloadTimer_.StartOnce(std::max(options_.autoReloadDelay, 1));
    else
        Decide();
}

void FileChangeMonitor::Decide() {
    if (path_.empty() || deciding_ || owner_.IsBeingDeleted()) return;
    // A file dialog/save confirmation already owns this window. Retain the
    // pending change until it returns, rather than nesting another decision.
    if (!owner_.IsEnabled()) {
        reloadTimer_.StartOnce(std::max(options_.checkInterval, 1));
        return;
    }
    const auto previousPath = path_;
    const auto versionBeforeReload = ReadIdentity();
    deciding_ = true;
    wxON_BLOCK_EXIT_SET(deciding_, false);
    const auto decision = decide_();
    if (decision == Decision::Stop) path_.clear();
    if (path_.empty() || owner_.IsBeingDeleted()) return;
    // A later write during reload must still be observed by the next check.
    Resume(decision == Decision::Reloaded && path_ == previousPath ? versionBeforeReload : ReadIdentity());
}
