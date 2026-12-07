#include "app/editor_frame.h"
#include "editor_test_helpers.h"
#include "file_helpers.h"
#include "native_key_helpers.h"
#include "settings/settings_store.h"
#include <wx/app.h>
#include <wx/dialog.h>
#include <wx/log.h>
#include <wx/menu.h>
#include <wx/modalhook.h>
#include <wx/stdpaths.h>
#include <shlobj.h>
#include <cstdio>

namespace {
class Responses final : public wxModalDialogHook {
public:
    Responses() { Register(); }
    ~Responses() override { Unregister(); }
    int Enter(wxDialog* dialog) override {
        if (dialog->GetTitle() == "Save changes?") {
            ++saveQuestions;
            return wxID_YES;
        }
        if (dialog->GetTitle() == "Could not save file") {
            ++saveErrors;
            return wxID_OK;
        }
        if (dialog->GetTitle() == "Run as Administrator failed") {
            ++launchErrors;
            return wxID_OK;
        }
        return wxID_NONE;
    }
    unsigned saveQuestions = 0;
    unsigned saveErrors = 0;
    unsigned launchErrors = 0;
};

class FailureApp final : public wxApp {
public:
    bool OnInit() override {
        delete wxLog::SetActiveTarget(new wxLogStderr);
        if (IsUserAnAdmin()) {
            std::puts("SKIP: actual failure-command acceptance needs a real medium token");
            result_ = 77;
            CallAfter([this] { ExitMainLoop(); });
            return true;
        }
        if (argc != 2) return false;
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(directory_.Path() / "settings.ini"));
        settings_->values.saveBeforeRunningTools = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool ready) {
            try {
                if (!ready) throw TestEditor::Failure("owned native frame is presented");
                const bool saveFailure = wxString(argv[1]) == "save-failure";
                if (saveFailure) {
                    const auto parent = directory_.Path() / "removed";
                    const auto sample = parent / "sample.txt";
                    std::filesystem::create_directory(parent);
                    TestFiles::WriteBytes(sample, "disk text");
                    auto watching = frame->FileWatching();
                    watching.mode = FileWatchingMode::None;
                    frame->SetFileWatchingOptions(watching);
                    if (frame->Open(TestFiles::Filename(sample)).status != OpenStatus::Opened)
                        throw TestEditor::Failure("actual named document loads before its owned directory is removed");
                    TestEditor::Append(frame, " changed");
                    std::filesystem::remove(sample);
                    std::filesystem::remove(parent);
                } else if (wxString(argv[1]) == "missing-executable") {
                    const std::filesystem::path executable(wxStandardPaths::Get().GetExecutablePath().ToStdWstring());
                    if (!executable.parent_path().filename().wstring().starts_with(L"run-admin-failure-"))
                        throw TestEditor::Failure(
                            "launch failure only renames the process runner's private executable");
                    std::filesystem::rename(executable, executable.parent_path() / "renamed.exe");
                } else
                    throw TestEditor::Failure("known failure scenario is required");
                const auto path = frame->DocumentPath();
                const auto text = TestEditor::Text(frame);
                const auto modified = frame->DocumentIsModified();
                Responses responses;
                const int command = frame->GetMenuBar()->FindMenuItem("Tools", "Run as Administrator");
                if (command == wxNOT_FOUND) throw TestEditor::Failure("actual Tools elevation command exists");
                wxCommandEvent event(wxEVT_MENU, command);
                frame->GetEventHandler()->ProcessEvent(event);
                if (IsScheduledForDestruction(frame) || !frame->IsShown() || frame->DocumentPath() != path ||
                    TestEditor::Text(frame) != text || frame->DocumentIsModified() != modified)
                    throw TestEditor::Failure("real failure keeps original native window, path and dirty document");
                if (saveFailure ? responses.saveQuestions != 1 || responses.saveErrors != 1 || responses.launchErrors
                                : responses.saveQuestions || responses.saveErrors || responses.launchErrors != 1)
                    throw TestEditor::Failure("actual failure feedback comes from the failed Save or Shell launch");
                std::puts("PASS: actual Tools command failure retains original native window and document");
                result_ = 0;
            } catch (const std::exception& error) {
                std::fprintf(stderr, "FAIL: %s\n", error.what());
            }
            frame->Destroy();
            ExitMainLoop();
        });
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }
    int OnExit() override { return result_; }

private:
    TestFiles::TemporaryRoot directory_;
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(FailureApp);
