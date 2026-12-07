#include "app/editor_frame.h"
#include "app/localization.h"
#include "editor_test_helpers.h"
#include "file_helpers.h"
#include "native_key_helpers.h"
#include "settings/settings_store.h"
#include <wx/app.h>
#include <wx/log.h>
#include <wx/menu.h>
#include <wx/modalhook.h>
#include <wx/dialog.h>
#include <cstdio>
#ifdef __WXMSW__
#include <shlobj.h>
#endif

namespace {
class CancelSave final : public wxModalDialogHook {
public:
    explicit CancelSave(wxString title) : title_(std::move(title)) {}
    int Enter(wxDialog* dialog) override {
        if (dialog->GetTitle() != title_) return wxID_NONE;
        ++questions;
        return wxID_CANCEL;
    }
    unsigned questions = 0;

private:
    wxString title_;
};
class RunAdminApp final : public wxApp {
public:
    bool OnInit() override {
        delete wxLog::SetActiveTarget(new wxLogStderr);
        long language = 1033;
        if (argc > 1 && !wxString(argv[1]).ToLong(&language)) return false;
        AppLocalization::Initialize(static_cast<uint16_t>(language));
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(directory_.Path() / "settings.ini"));
        settings_->values.saveBeforeRunningTools = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame, language](bool ready) {
            try {
                if (!ready) throw TestEditor::Failure("owned editor is presented");
#ifdef __WXMSW__
                const auto label = wxString::FromUTF8(language == 2052   ? "以管理员身份运行(&A)"
                                                      : language == 1028 ? "以系統管理員身分執行(&A)"
                                                                         : "Run as &Administrator");
                const auto restart = wxString::FromUTF8(language == 2052   ? "重新启动(&T)"
                                                        : language == 1028 ? "重新啟動(&R)"
                                                                           : "&Restart");
                auto* menu = frame->GetMenuBar()->GetMenu(6);
                int command = wxNOT_FOUND;
                for (auto* entry : menu->GetMenuItems())
                    if (entry->GetItemLabel() == label) command = entry->GetId();
                if (command == wxNOT_FOUND) throw TestEditor::Failure("Tools exposes Run as Administrator");
                auto* item = frame->GetMenuBar()->FindItem(command);
                const auto position = menu->GetMenuItems().IndexOf(item);
                if (position < 0 || menu->GetMenuItems().Item(position + 1)->GetData()->GetItemLabel() != restart)
                    throw TestEditor::Failure("elevation command immediately precedes Restart");
                frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
                // Independent Windows administrator-SID membership oracle.
                if (item->IsEnabled() == static_cast<bool>(IsUserAnAdmin()))
                    throw TestEditor::Failure("menu availability matches actual native process privileges");
                if (!item->IsEnabled()) {
                    // Hosted Windows CI can already be elevated. It must not try
                    // to accept a secure-desktop UAC prompt unattended.
                    std::puts("PASS: Run as Administrator is disabled in the elevated native process");
                } else {
                    TestEditor::Append(frame, "unsaved 中文");
                    CancelSave response(wxString::FromUTF8(language == 2052   ? "保存修改？"
                                                           : language == 1028 ? "儲存變更？"
                                                                              : "Save changes?"));
                    response.Register();
                    wxCommandEvent event(wxEVT_MENU, command);
                    frame->GetEventHandler()->ProcessEvent(event);
                    response.Unregister();
                    if (response.questions != 1 || IsScheduledForDestruction(frame) || !frame->IsShown() ||
                        TestEditor::Text(frame) != "unsaved 中文" ||
                        !frame->Editor()->Send(Scintilla::Message::GetModify))
                        throw TestEditor::Failure("Cancel retains dirty parent even with SaveBeforeRunningTools off");
                    std::puts("PASS: actual elevation menu asks about dirty text and Cancel retains parent");
                }
#else
                const int command = frame->GetMenuBar()->FindMenuItem("Tools", "Run as Administrator");
                if (command != wxNOT_FOUND) throw TestEditor::Failure("Linux does not expose whole-editor root launch");
                std::puts("PASS: Linux retains Tools without a whole-editor root command");
#endif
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

private:
    TestFiles::TemporaryRoot directory_;
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(RunAdminApp);
