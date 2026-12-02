#pragma once

#include "settings/file_watching_options.h"
#include <wx/fswatcher.h>
#include <wx/timer.h>
#include <filesystem>
#include <chrono>
#include <functional>
#include <memory>

class wxWindow;

// Directory notifications are only a signal to compare the current file's
// last-write/size identity. Log mode polls that identity on each timer tick,
// as in the pinned InstallFileWatching/WatchTimerProc.
class FileChangeMonitor final : public wxEvtHandler {
public:
    // The decision reports whether it loaded the current document's bytes.
    FileChangeMonitor(wxWindow& owner, std::function<bool()> decide);
    ~FileChangeMonitor() override;
    void Refresh(const wxString& path, const FileWatchingOptions& options);
    void Stop();

private:
    struct Identity {
        bool exists = false;
        std::filesystem::file_time_type lastWrite{};
        uintmax_t size = 0;
        bool operator==(const Identity&) const = default;
    };
    Identity ReadIdentity() const;
    void InstallWatch();
    void Check();
    void Decide();
    wxWindow& owner_;
    std::function<bool()> decide_;
    std::unique_ptr<wxFileSystemWatcher> watcher_;
    wxTimer checkTimer_;
    wxTimer reloadTimer_;
    std::filesystem::path path_;
    wxString directory_;
    FileWatchingOptions options_;
    Identity baseline_;
    std::chrono::steady_clock::time_point lastIdentityCheck_;
    bool notified_ = false;
};
