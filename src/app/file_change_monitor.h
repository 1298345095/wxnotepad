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
// file identity, modification time and size. Log mode polls on each timer tick,
// as in the pinned InstallFileWatching/WatchTimerProc.
class FileChangeMonitor final : public wxEvtHandler {
public:
    enum class Decision { Reloaded, Continue, Stop };
    FileChangeMonitor(wxWindow& owner, std::function<Decision()> decide);
    ~FileChangeMonitor() override;
    void Refresh(const wxString& path, const FileWatchingOptions& options);
    void Stop();

private:
    struct Identity {
        bool exists = false;
        uintmax_t device = 0;
        uintmax_t file = 0;
        uint64_t lastWrite = 0;
        uintmax_t size = 0;
        bool operator==(const Identity&) const = default;
    };
    Identity ReadIdentity() const;
    void Pause();
    void Resume(Identity baseline);
    void InstallWatch();
    void Check();
    void Decide();
    wxWindow& owner_;
    std::function<Decision()> decide_;
    std::unique_ptr<wxFileSystemWatcher> watcher_;
    wxTimer checkTimer_;
    wxTimer reloadTimer_;
    std::filesystem::path path_;
    wxString directory_;
    FileWatchingOptions options_;
    Identity baseline_;
    std::chrono::steady_clock::time_point lastIdentityCheck_;
    bool notified_ = false;
    bool deciding_ = false;
};
