#include "diagnostics/print.h"
#include "app/file_change_monitor.h"
#include "document/document_file.h"
#include "file_helpers.h"
#include "steady_stopwatch.h"
#include <wx/wx.h>
#include <cstdio>
#include <print>
#include <stdexcept>
#include <string>
#include <thread>

namespace {
constexpr int WatchRefreshCount = 1024;
constexpr int DecisionDeadlineMs = 6000;
constexpr int TimerIntervalMs = 10;
constexpr int QuietObservationMs = 100;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template <typename Predicate> void Wait(Predicate predicate) {
    TestClock::StopWatch elapsed;
    while (!predicate() && elapsed.Time() < DecisionDeadlineMs) {
        wxYield();
        wxMilliSleep(TimerIntervalMs);
    }
    Require(predicate(), "the refreshed native watch must still observe changes");
}

void ObserveTimers() {
    TestClock::StopWatch elapsed;
    while (elapsed.Time() < QuietObservationMs) {
        wxYield();
        wxMilliSleep(TimerIntervalMs);
    }
}

void CheckMonitorLifetime(wxFrame& owner) {
    const auto directory = TestFiles::TemporaryDirectory("watch-lifetime");
    std::filesystem::create_directory(directory);
    const auto path = directory / "document.txt";
    const auto signal = directory / "notifications.txt";
    TestFiles::WriteBytes(path, "initial");
    FileWatchingOptions options{FileWatchingMode::AutoReload, TimerIntervalMs, TimerIntervalMs};
    int decisions = 0;
    FileChangeMonitor monitor(owner, [&decisions] {
        ++decisions;
        return FileChangeMonitor::Decision::Reloaded;
    });
    std::jthread writer([&](std::stop_token stop) {
        int notification = 0;
        while (!stop.stop_requested())
            TestFiles::WriteBytes(signal, std::to_string(notification++));
    });

    // Refresh and Stop run on the UI thread while directory completions run on
    // wxMSW's worker. Repeated changes also retire earlier watches for this path.
    for (int refresh = 0; refresh < WatchRefreshCount; ++refresh) {
        monitor.Refresh(TestFiles::Filename(path), options);
    }
    TestFiles::WriteBytes(path, "after repeated refresh");
    Wait([&decisions] { return decisions == 1; });
    Require(TestFiles::Bytes(path) == "after repeated refresh", "native notification preserves the written file");

    const auto before = std::filesystem::last_write_time(path);
    const std::string replacement(std::filesystem::file_size(path), 'x');
    DocumentFiles::SaveTransaction preserveTime(true);
    Require(preserveTime.Commit(TestFiles::Filename(path), replacement).empty() &&
                std::filesystem::last_write_time(path) == before,
            "replace content with equal size and original time");
    Wait([&decisions] { return decisions == 2; });
    TestFiles::WriteBytes(path, "stopped");
    monitor.Stop();
    ObserveTimers();
    Require(decisions == 2, "Stop cancels a pending decision while native writes are completing");

    monitor.Refresh(TestFiles::Filename(path), options);
    TestFiles::WriteBytes(path, "after restart");
    Wait([&decisions] { return decisions == 3; });
    monitor.Refresh(TestFiles::Filename(path), options);
    TestFiles::WriteBytes(signal, "destroy while directory completion is pending");
    std::puts("PASS: repeated native watch refresh, pending Stop, restart and pending destruction");
}

void CheckUnsignedIntervals(wxFrame& owner) {
    TestFiles::TemporaryRoot root;
    const auto path = root.Path() / "interval.txt";
    const auto name = TestFiles::Filename(path);
    const FileWatchingOptions quick{FileWatchingMode::AutoReload, TimerIntervalMs, TimerIntervalMs,
                                    FileWatchingOption_LogFile};
    for (const auto member : {&FileWatchingOptions::checkInterval, &FileWatchingOptions::autoReloadDelay}) {
        for (const int value : {-1, -2}) {
            TestFiles::WriteBytes(path, "original");
            int decisions = 0;
            FileChangeMonitor monitor(owner, [&] {
                ++decisions;
                return FileChangeMonitor::Decision::Continue;
            });
            auto options = quick;
            options.*member = value;
            monitor.Refresh(name, options);
            TestFiles::WriteBytes(path, "changed");
            ObserveTimers();
            Require(decisions == 0, member == &FileWatchingOptions::checkInterval
                                        ? "a negative INI check interval must not start rapid polling"
                                        : "a negative INI reload timeout must not trigger an immediate reload");
            monitor.Reconfigure(name, quick);
            Wait([&] { return decisions == 1; });
        }
    }
}

void CheckTransientChanges(wxFrame& owner) {
    TestFiles::TemporaryRoot root;
    const auto path = root.Path() / "temporary.txt";
    const auto parked = root.Path() / "parked.txt";
    TestFiles::WriteBytes(path, "original");
    int decisions = 0;
    FileChangeMonitor monitor(owner, [&] {
        ++decisions;
        return FileChangeMonitor::Decision::Continue;
    });
    monitor.Refresh(TestFiles::Filename(path),
                    {FileWatchingMode::ShowMessage, TimerIntervalMs, TimerIntervalMs, FileWatchingOption_LogFile});
    // A modal owner defers the decision until the original file is back.
    owner.Disable();
    std::filesystem::rename(path, parked);
    ObserveTimers();
    std::filesystem::rename(parked, path);
    owner.Enable();
    ObserveTimers();
    Require(decisions == 0, "an unchanged file restored before the decision must not trigger a reload");
    // A directory blocks the path: the version query failed and a Save
    // decision cannot recreate the file there.
    std::filesystem::rename(path, parked);
    std::filesystem::create_directory(path);
    ObserveTimers();
    Require(decisions == 0, "unavailable metadata must not signal deletion");
    std::filesystem::remove(path);
    std::filesystem::rename(parked, path);
    ObserveTimers();
    Require(decisions == 0, "a failed version query must retain the previous identity");
    TestFiles::WriteBytes(path, "a real change after the transient events");
    Wait([&] { return decisions == 1; });
}

void CheckModalDecision(wxFrame& owner) {
    owner.Show();
    TestFiles::TemporaryRoot root;
    const auto path = root.Path() / "modal.txt";
    for (const auto mode : {FileWatchingMode::ShowMessage, FileWatchingMode::AutoReload}) {
        TestFiles::WriteBytes(path, "original");
        int decisions = 0;
        FileChangeMonitor monitor(owner, [&] {
            ++decisions;
            return FileChangeMonitor::Decision::Continue;
        });
        monitor.Refresh(TestFiles::Filename(path),
                        {mode, TimerIntervalMs, TimerIntervalMs, FileWatchingOption_LogFile});
        wxDialog dialog(&owner, wxID_ANY, "Editing");
        wxTimer closeDialog;
        closeDialog.Bind(wxEVT_TIMER, [&](wxTimerEvent&) { dialog.EndModal(wxID_CANCEL); });
        dialog.CallAfter([&] {
            TestFiles::WriteBytes(path, "changed during modal editing");
            closeDialog.StartOnce(QuietObservationMs);
        });
        dialog.ShowModal();
        Require(decisions == 0, "file changes must not interrupt a modal dialog");
        Wait([&] { return decisions == 1; });
        ObserveTimers();
        Require(decisions == 1, "the deferred file change is handled once after the dialog closes");
    }
}

void CheckSaveBaseline(wxFrame& owner) {
    TestFiles::TemporaryRoot root;
    const auto path = root.Path() / "after-save.txt";
    const auto name = TestFiles::Filename(path);
    const FileWatchingOptions options{FileWatchingMode::ShowMessage, TimerIntervalMs, TimerIntervalMs,
                                      FileWatchingOption_LogFile};
    int decisions = 0;
    FileChangeMonitor monitor(owner, [&] {
        ++decisions;
        return FileChangeMonitor::Decision::Continue;
    });
    for (const bool copy : {false, true}) {
        TestFiles::WriteBytes(path, "original");
        monitor.Refresh(name, options);
        DocumentFiles::SaveTransaction save;
        Require(save.Commit(name, "saved").empty(), "write the watched file");
        // Another editor can finish between publication and the frame's
        // post-save handling, before any timer has been dispatched.
        TestFiles::WriteBytes(path, "another writer after save");
        if (copy)
            monitor.AcknowledgeCopy(name, save.CommittedVersion());
        else
            monitor.Refresh(name, options, save.CommittedVersion());
        Wait([&] { return decisions == (copy ? 2 : 1); });
    }
    Require(decisions == 2, "Save and Save Copy only acknowledge the version they published");
}

void CheckDecisionBaseline(wxFrame& owner) {
    TestFiles::TemporaryRoot root;
    const auto path = root.Path() / "during-decision.txt";
    TestFiles::WriteBytes(path, "original");
    int decisions = 0;
    FileChangeMonitor monitor(owner, [&] {
        if (++decisions == 1) TestFiles::WriteBytes(path, "second change while declining the first");
        return FileChangeMonitor::Decision::Continue;
    });
    monitor.Refresh(TestFiles::Filename(path),
                    {FileWatchingMode::ShowMessage, TimerIntervalMs, TimerIntervalMs, FileWatchingOption_LogFile});
    TestFiles::WriteBytes(path, "first");
    Wait([&] { return decisions == 2; });
}

class MonitorLifetimeApp final : public wxApp {
public:
    bool OnInit() override {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        CallAfter([this] {
            auto* owner = new wxFrame(nullptr, wxID_ANY, "Native watch lifetime");
            try {
                CheckMonitorLifetime(*owner);
                CheckDecisionBaseline(*owner);
                CheckSaveBaseline(*owner);
                CheckUnsignedIntervals(*owner);
                CheckTransientChanges(*owner);
                CheckModalDecision(*owner);
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            }
            owner->Destroy();
            ExitMainLoop();
        });
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }

private:
    int result_ = 1;
};
} // namespace

wxIMPLEMENT_APP(MonitorLifetimeApp);
