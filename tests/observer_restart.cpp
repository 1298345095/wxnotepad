#include "app/editor_frame.h"
#include "app/process_observer.h"
#include "editor/editor_control.h"
#include "file_helpers.h"
#include "native_key_helpers.h"
#include "settings/settings_store.h"
#include <wx/app.h>
#include <wx/log.h>
#include <wx/menu.h>
#include <wx/process.h>
#include <wx/timer.h>
#include <chrono>
#include <cstdio>
#include <memory>

namespace {
constexpr int BlankRestartArgumentCount = 8;
class ObserverRestartApp final : public wxApp {
public:
    bool OnInit() override {
        logger_ = std::make_unique<wxLogStderr>();
        delete wxLog::SetActiveTarget(logger_.get());
        const bool child = argc > 1;
        if (child) {
            wxString directory;
            if (!wxGetEnv("WXNOTEPAD_OBSERVER_RESTART", &directory) || argc != BlankRestartArgumentCount ||
                wxString(argv[1]) != "-n" || wxString(argv[2]) != "--window-position" ||
                wxString(argv[4]) != "--startup-color-mode" || wxString(argv[6]) != "--config" ||
                wxString(argv[7]) != directory + "/settings.ini")
                return false;
            settings_ = std::make_unique<SettingsStore>(argv[7]);
            auto* frame = new EditorFrame(settings_.get());
            frame->Show();
            NativeKeys::AfterPresentation(frame, [this, frame, directory](bool ready) {
                if (ready && frame->DocumentPath().empty() && !frame->Editor()->Send(Scintilla::Message::GetModify)) {
                    const auto path = TestFiles::Utf8Path(directory.ToStdString(wxConvUTF8));
                    TestFiles::WriteBytes(path / "child.tmp", std::to_string(wxGetProcessId()));
                    std::filesystem::rename(path / "child.tmp", path / "child");
                    result_ = 0;
                }
                frame->Destroy();
            });
            return true;
        }
        directory_ = std::make_unique<TestFiles::TemporaryRoot>();
        const auto directory = TestFiles::Filename(directory_->Path());
        wxSetEnv("WXNOTEPAD_OBSERVER_RESTART", directory);
        settings_ = std::make_unique<SettingsStore>(directory + "/settings.ini");
        auto* frame = new EditorFrame(settings_.get());
        SetTopWindow(frame);
        SetExitOnFrameDelete(false);
        frame->Show();
        observer_ = std::make_unique<ProcessObserver>(*frame, directory);
        frame->Bind(wxEVT_DESTROY, [this, frame](wxWindowDestroyEvent& event) {
            if (event.GetEventObject() == frame) destroyed_ = true;
            event.Skip();
        });
        frame->Bind(wxEVT_UPDATE_UI, [this, frame](wxUpdateUIEvent& event) {
            if (wxTheApp->IsScheduledForDestruction(frame)) ++shutdownRefreshes_;
            event.Skip();
        });
        // The real observer queues its first capture during initialization.
        // Deliver Restart on the editor queue between its two capture stages.
        CallAfter([this, frame] {
            frame->Editor()->CallAfter([this, frame] {
                const int restart = frame->GetMenuBar()->FindMenuItem("Tools", "Restart");
                if (restart == wxNOT_FOUND) {
                    std::fputs("FAIL: native Restart menu exists\n", stderr);
                    frame->Destroy();
                    return;
                }
                wxCommandEvent command(wxEVT_MENU, restart);
                frame->GetEventHandler()->ProcessEvent(command);
                restarted_ = IsScheduledForDestruction(frame);
                std::printf("Restart returned: scheduled=%d\n", restarted_);
            });
        });
        deadline_ = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        timer_.SetOwner(this);
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Check(); }, timer_.GetId());
        timer_.Start(10);
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }
    int OnExit() override {
        observer_.reset();
        return result_;
    }
    void CleanUp() override {
        if (logger_) {
            // OnInit failure skips OnExit. Detach our logger before wx cleanup deletes its active target.
            wxLog::SetActiveTarget(nullptr);
            logger_.reset();
        }
        wxApp::CleanUp();
    }

private:
    void Check() {
        const auto receipt = directory_->Path() / "child";
        if (destroyed_ && std::filesystem::exists(receipt)) {
            const auto child = std::stol(TestFiles::Bytes(receipt));
            if (child > 0 && child != wxGetProcessId() && !wxProcess::Exists(static_cast<int>(child))) {
                timer_.Stop();
                result_ = restarted_ && shutdownRefreshes_ == 0 ? 0 : 1;
                std::printf("%s: real Restart destroyed parent and completed child; shutdown menu refreshes=%u\n",
                            result_ == 0 ? "PASS" : "FAIL", shutdownRefreshes_);
                ExitMainLoop();
                return;
            }
        }
        if (std::chrono::steady_clock::now() >= deadline_) {
            timer_.Stop();
            std::fputs("FAIL: real Restart must destroy parent and finish its independent native child\n", stderr);
            ExitMainLoop();
        }
    }
    std::unique_ptr<wxLogStderr> logger_;
    std::unique_ptr<TestFiles::TemporaryRoot> directory_;
    std::unique_ptr<SettingsStore> settings_;
    std::unique_ptr<ProcessObserver> observer_;
    wxTimer timer_;
    std::chrono::steady_clock::time_point deadline_;
    unsigned shutdownRefreshes_ = 0;
    bool restarted_ = false;
    bool destroyed_ = false;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(ObserverRestartApp);
