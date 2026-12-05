#include "app/editor_frame.h"
#include "app/localization.h"
#include "app/process_observer.h"
#include "diagnostics/print.h"
#include "file_helpers.h"
#include "native_fixture.h"
#include "settings/settings_store.h"
#include <wx/ffile.h>
#include <wx/log.h>
#include <wx/timer.h>
#include <chrono>
#include <cstdio>
#include <memory>
#ifdef __WXGTK__
#include <gtk/gtk.h>
#endif

namespace {
constexpr int ObservationPollMilliseconds = 10;
constexpr auto ObservationTimeout = std::chrono::seconds(5);

void Require(bool value, const char* message) {
    if (!value) throw NativeFixture::Failure(message);
}

class HiddenStartupFixture {
public:
    bool Start() {
        AppLocalization::Initialize(1033);
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(directory_.Path() / "settings.ini"));
        settings_->values.warnLineEndings = false;
        frame_ = std::make_unique<EditorFrame>(settings_.get());
        const auto path = directory_.Path() / "source.txt";
        TestFiles::WriteBytes(path, "hidden startup");
        Require(frame_->Open(TestFiles::Filename(path)).status == OpenStatus::Opened, "open real hidden document");
        Require(!frame_->IsShown(), "fixture starts with an actual hidden frame");
        observer_ = std::make_unique<ProcessObserver>(*frame_, TestFiles::Filename(directory_.Path()));
        deadline_ = std::chrono::steady_clock::now() + ObservationTimeout;
        timer_.SetOwner(wxTheApp);
        wxTheApp->Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Check(); }, timer_.GetId());
        timer_.Start(ObservationPollMilliseconds);
        return true;
    }

    int Run() {
        wxTheApp->OnRun();
        observer_.reset();
        frame_.reset();
        return result_;
    }

private:
    enum class Phase { Initial, Acknowledgement, Restored };

    void Check() noexcept {
        try {
            Require(std::chrono::steady_clock::now() < deadline_,
                    "hidden startup observation and restoration complete");
            const wxLogNull quietRead;
            wxFFile file(TestFiles::Filename(directory_.Path() / "state"), "rb");
            wxString state;
            if (!file.IsOpened() || !file.ReadAll(&state)) return;
            Require(state.Contains("length\t14\n") && state.Contains("result\tok\n"),
                    "published state preserves the real document");
            if (phase_ == Phase::Initial && state.StartsWith("sequence\t0\n")) {
                Require(state.Contains("\nshown\t0\n") && !frame_->IsShown(), "initial snapshot observes hidden frame");
                TestFiles::WriteBytes(directory_.Path() / "command", "1\nsnapshot\n");
                phase_ = Phase::Acknowledgement;
            } else if (phase_ == Phase::Acknowledgement && state.StartsWith("sequence\t1\n")) {
                Require(state.Contains("\nshown\t0\n") && !frame_->IsShown(),
                        "snapshot command acknowledges while frame is still hidden");
                frame_->Show();
                phase_ = Phase::Restored;
            } else if (phase_ == Phase::Restored && state.Contains("\nshown\t1\n")) {
                Require(frame_->IsShown(), "restored snapshot observes the real shown frame");
#ifdef __WXGTK__
                Require(gtk_widget_get_mapped(GTK_WIDGET(frame_->GetHandle())), "restored native GTK frame is mapped");
#endif
                result_ = 0;
                std::puts("PASS: hidden startup publishes and acknowledges before real window restoration");
                Finish();
            }
        } catch (const std::exception& error) {
            DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            Finish();
        }
    }

    void Finish() {
        timer_.Stop();
        wxTheApp->ExitMainLoop();
    }

    TestFiles::TemporaryRoot directory_;
    std::unique_ptr<SettingsStore> settings_;
    std::unique_ptr<EditorFrame> frame_;
    std::unique_ptr<ProcessObserver> observer_;
    wxTimer timer_;
    std::chrono::steady_clock::time_point deadline_;
    Phase phase_ = Phase::Initial;
    int result_ = 1;
};
} // namespace
WXNOTEPAD_NATIVE_FIXTURE(HiddenStartupFixture);
