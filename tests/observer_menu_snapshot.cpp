#include "app/editor_frame.h"
#include "app/localization.h"
#include "app/process_observer.h"
#include "editor/editor_control.h"
#include "diagnostics/print.h"
#include "file_helpers.h"
#include "native_fixture.h"
#include "settings/settings_store.h"
#include <wx/ffile.h>
#include <wx/log.h>
#include <wx/menu.h>
#include <wx/scopeguard.h>
#include <wx/timer.h>
#include <wx/utils.h>
#include <chrono>
#include <cstdio>
#include <memory>
#include <string>
#ifdef __WXGTK__
#include <gtk/gtk.h>
#endif

namespace {
constexpr unsigned long ReentryPauseMilliseconds = 25;
constexpr int NativeDispatchIterations = 20;
constexpr int ObservationPollMilliseconds = 10;
constexpr auto ObservationTimeout = std::chrono::seconds(5);

void Require(bool value, const char* message) {
    if (!value) throw NativeFixture::Failure(message);
}

class MenuSnapshotFixture {
public:
    bool Start() {
        AppLocalization::Initialize(1033);
        // Suppress automatic idle menu refresh, leaving the real observer's
        // explicit UpdateWindowUI as the source of this controlled capture.
        wxUpdateUIEvent::SetUpdateInterval(-1);
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(directory_.Path() / "settings.ini"));
        settings_->values.warnLineEndings = false;
        frame_ = std::make_unique<EditorFrame>(settings_.get());
        const auto path = directory_.Path() / "source.txt";
        TestFiles::WriteBytes(path, "target.txt:2:6");
        Require(frame_->Open(TestFiles::Filename(path)).status == OpenStatus::Opened, "open real named source");
        const auto* menus = frame_->GetMenuBar();
        selection_ = menus->FindMenuItem("Tools", "Open File, Folder, Link, etc.");
        fileFolder_ = menus->FindMenuItem("File", "Open Containing Folder");
        toolsFolder_ = menus->FindMenuItem("Tools", "Open Containing Folder");
        Require(selection_ != wxNOT_FOUND && fileFolder_ != wxNOT_FOUND && toolsFolder_ != wxNOT_FOUND &&
                    fileFolder_ != toolsFolder_,
                "native target commands exist in both menus");
        frame_->Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& event) { UpdateMenu(event); });
        frame_->Show();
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
    void UpdateMenu(wxUpdateUIEvent& event) noexcept {
        event.Skip();
        if (event.GetId() != selection_ || injected_) return;
        injected_ = true;
        pumping_ = true;
        wxON_BLOCK_EXIT_SET(pumping_, false);
        try {
            // File's containing-folder item has already observed the named
            // document. Publish a real New request before Tools is refreshed.
            TestFiles::WriteBytes(directory_.Path() / "command", "1\nmenu\n" + std::to_string(wxID_NEW) + "\n");
            wxMilliSleep(ReentryPauseMilliseconds);
            for (int iteration = 0; iteration < NativeDispatchIterations; ++iteration) {
#ifdef __WXGTK__
                gtk_main_iteration_do(FALSE);
#else
                wxYield();
#endif
            }
        } catch (const std::exception& error) {
            DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            Finish();
        }
    }
    void Check() noexcept {
        if (pumping_) return;
        try {
            const wxLogNull quietRead;
            wxFFile file(TestFiles::Filename(directory_.Path() / "state"), "rb");
            wxString state;
            if (file.IsOpened()) file.ReadAll(&state);
            if (state.StartsWith("sequence\t1\n")) {
                Require(state.Contains("result\tok\n") && state.Contains("document_path\t\n") &&
                            state.Contains("length\t0\n"),
                        "acknowledged New has empty document path and text");
                const auto disabled = [&state](int id) {
                    return state.Contains(wxString::Format("menu.%d.enabled\t0\n", id));
                };
                Require(disabled(fileFolder_), "acknowledged New disables File containing-folder command");
                Require(disabled(selection_) && disabled(toolsFolder_),
                        "the same snapshot disables both Tools target commands");
                result_ = 0;
                std::puts("PASS: real New acknowledgement contains consistent document and menu state");
                Finish();
            } else if (std::chrono::steady_clock::now() >= deadline_) {
                throw NativeFixture::Failure("real observer must acknowledge queued New");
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
    int selection_ = wxNOT_FOUND;
    int fileFolder_ = wxNOT_FOUND;
    int toolsFolder_ = wxNOT_FOUND;
    bool injected_ = false;
    bool pumping_ = false;
    int result_ = 1;
};
} // namespace
WXNOTEPAD_NATIVE_FIXTURE(MenuSnapshotFixture);
