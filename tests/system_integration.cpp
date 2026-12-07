#include "app/editor_frame.h"
#include <wx/app.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/dialog.h>
#include <wx/modalhook.h>
#include <wx/menu.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/utils.h>
#include <functional>
#include <wx/msw/wrapwin.h>
#include <cstdio>
#include <stdexcept>

namespace {
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void Click(wxWindow* control) {
    Require(control && control->IsEnabled(), "native dialog control is enabled");
    SendMessageW(static_cast<HWND>(control->GetHandle()), BM_CLICK, 0, 0);
}
wxCheckBox* Check(wxDialog* dialog, const char* name) {
    auto* value = wxDynamicCast(wxWindow::FindWindowByName(name, dialog), wxCheckBox);
    Require(value, "named integration choice exists");
    return value;
}
wxTextCtrl* Field(wxDialog* dialog, const char* name) {
    auto* value = wxDynamicCast(wxWindow::FindWindowByName(name, dialog), wxTextCtrl);
    Require(value, "named integration text exists");
    return value;
}
void Set(wxDialog* dialog, const char* name, bool enabled) {
    auto* control = Check(dialog, name);
    if (control->GetValue() != enabled) Click(control);
}
class Driver final : public wxModalDialogHook {
public:
    explicit Driver(std::function<void(wxDialog*)> action = {}) : action_(std::move(action)) {}
    int Enter(wxDialog* dialog) override {
        if (dialog->GetTitle() != "System Integration") return wxID_NONE;
        opened = true;
        wxTheApp->CallAfter([this, dialog] {
            try {
                for (const auto* name : {"Explorer context menu", "Taskbar Jump List", "Replace Windows Notepad"})
                    Require(wxDynamicCast(wxWindow::FindWindowByName(name, dialog), wxCheckBox),
                            "dialog contains original system integration choices");
                Require(dialog->FindWindow(wxID_APPLY), "ticket provides Apply alongside OK and Cancel");
                if (action_)
                    action_(dialog);
                else
                    Click(dialog->FindWindow(wxID_CANCEL));
            } catch (...) {
                failure = std::current_exception();
                dialog->EndModal(wxID_CANCEL);
            }
        });
        return wxID_NONE;
    }
    bool opened = false;
    std::exception_ptr failure;

private:
    std::function<void(wxDialog*)> action_;
};
class App final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        frame->Show();
        CallAfter([this, frame] {
            try {
                const int command = frame->GetMenuBar()->FindMenuItem("Settings", "System Integration...");
                Require(command != wxNOT_FOUND, "Windows Advanced Settings exposes System Integration");
                const auto visit = [frame, command](const std::function<void(wxDialog*)>& action) {
                    Driver driver(action);
                    driver.Register();
                    wxCommandEvent event(wxEVT_MENU, command);
                    frame->GetEventHandler()->ProcessEvent(event);
                    driver.Unregister();
                    if (driver.failure) std::rethrow_exception(driver.failure);
                    Require(driver.opened, "actual System Integration menu opens native dialog");
                };
                const wxString mode = argc > 1 ? wxString(argv[1]) : wxString("--cancel");
                if (mode != "--cancel" && mode != "--readonly" && mode != "--stale") {
                    wxString isolated;
                    Require(wxGetEnv("WXNOTEPAD_INTEGRATION_TEST_VM", &isolated) && isolated == "1",
                            "system mutation requires explicit isolated VM test authorization");
                }
                visit([&mode](wxDialog* dialog) {
                    if (mode == "--readonly") {
                        Require(!Check(dialog, "Explorer context menu")->IsEnabled() &&
                                    !Check(dialog, "Taskbar Jump List")->IsEnabled() &&
                                    !Check(dialog, "Replace Windows Notepad")->IsEnabled() &&
                                    !dialog->FindWindow(wxID_APPLY)->IsEnabled(),
                                "non-admin dialog reads state but cannot mutate system integration");
                        Click(dialog->FindWindow(wxID_CANCEL));
                        return;
                    }
                    if (mode == "--stale") {
                        auto* status = wxDynamicCast(wxWindow::FindWindowByName("System integration status", dialog),
                                                     wxStaticText);
                        Require(status && status->GetLabel().Contains("another executable"),
                                "portable relocation reports existing stale registration");
                        Require(!Check(dialog, "Explorer context menu")->GetValue(),
                                "portable relocation does not claim old executable registration as current");
                        Click(dialog->FindWindow(wxID_CANCEL));
                        return;
                    }
                    if (mode == "--cancel") {
                        Click(dialog->FindWindow(wxID_CANCEL));
                        return;
                    }
                    Require(Check(dialog, "Explorer context menu")->IsEnabled(), "admin can edit integration choices");
                    if (mode == "--register" || mode == "--rename" || mode == "--remove") {
                        Set(dialog, "Explorer context menu", mode != "--remove");
                        Set(dialog, "Taskbar Jump List", mode != "--remove");
                        if (mode != "--remove") {
                            Field(dialog, "Context menu text")
                                ->SetValue(mode == "--rename" ? "Unicode editor renamed" : "Unicode editor");
                            Field(dialog, "Application name")
                                ->SetValue(mode == "--rename" ? "wxnotepad test renamed" : "wxnotepad test");
                        }
                    } else if (mode == "--replace" || mode == "--restore")
                        Set(dialog, "Replace Windows Notepad", mode == "--replace");
                    else
                        throw std::runtime_error("unknown integration scenario");
                    Click(dialog->FindWindow(wxID_APPLY));
                    auto* status =
                        wxDynamicCast(wxWindow::FindWindowByName("System integration status", dialog), wxStaticText);
                    Require(status && status->GetLabel().Contains("read back successfully"),
                            "Apply gives actual successful registration/readback feedback");
                    Click(dialog->FindWindow(wxID_CANCEL));
                });
                if (mode != "--cancel" && mode != "--readonly" && mode != "--stale")
                    visit([&mode](wxDialog* dialog) {
                        if (mode == "--register" || mode == "--rename" || mode == "--remove") {
                            Require(Check(dialog, "Explorer context menu")->GetValue() == (mode != "--remove") &&
                                        Check(dialog, "Taskbar Jump List")->GetValue() == (mode != "--remove"),
                                    "reopened dialog reads actual registration/removal");
                            if (mode != "--remove")
                                Require(Field(dialog, "Context menu text")->GetValue() ==
                                                (mode == "--rename" ? "Unicode editor renamed" : "Unicode editor") &&
                                            Field(dialog, "Application name")->GetValue() ==
                                                (mode == "--rename" ? "wxnotepad test renamed" : "wxnotepad test"),
                                        "reopened dialog reads actual custom labels");
                        } else
                            Require(Check(dialog, "Replace Windows Notepad")->GetValue() == (mode == "--replace"),
                                    "reopened dialog reads actual Notepad replacement/restoration");
                        Click(dialog->FindWindow(wxID_CANCEL));
                    });
                result_ = 0;
                std::puts("PASS: actual integration menu/dialog Cancel");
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
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(App);
