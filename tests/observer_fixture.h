#pragma once

#include "app/editor_frame.h"
#include "app/process_observer.h"
#include "file_helpers.h"
#include "settings/settings_store.h"
#include <wx/app.h>
#include <wx/timer.h>
#include <chrono>
#include <memory>
#include <utility>

namespace NativeFixture {
// Shared event-loop lifetime for the real process-observer regressions.
class ObserverFixture {
public:
    int Run() {
        wxTheApp->OnRun();
        observer_.reset();
        frame_.reset();
        return result_;
    }

protected:
    ~ObserverFixture() = default;

    void CreateFrame() {
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(directory_.Path() / "settings.ini"));
        settings_->values.warnLineEndings = false;
        frame_ = std::make_unique<EditorFrame>(settings_.get());
    }
    EditorFrame& Frame() { return *frame_; }
    const std::filesystem::path& Directory() const { return directory_.Path(); }
    std::chrono::steady_clock::time_point Deadline() const { return deadline_; }
    void Succeed() { result_ = 0; }

    template <class Poll> void StartObservation(Poll poll) {
        observer_ = std::make_unique<ProcessObserver>(*frame_, TestFiles::Filename(directory_.Path()));
        deadline_ = std::chrono::steady_clock::now() + ObservationTimeout;
        timer_.SetOwner(wxTheApp);
        wxTheApp->Bind(wxEVT_TIMER, [poll = std::move(poll)](wxTimerEvent&) { poll(); }, timer_.GetId());
        timer_.Start(ObservationPollMilliseconds);
    }

    void Finish() {
        timer_.Stop();
        wxTheApp->ExitMainLoop();
    }

private:
    static constexpr int ObservationPollMilliseconds = 10;
    static constexpr auto ObservationTimeout = std::chrono::seconds(5);
    TestFiles::TemporaryRoot directory_;
    std::unique_ptr<SettingsStore> settings_;
    std::unique_ptr<EditorFrame> frame_;
    std::unique_ptr<ProcessObserver> observer_;
    wxTimer timer_;
    std::chrono::steady_clock::time_point deadline_;
    int result_ = 1;
};
} // namespace NativeFixture
