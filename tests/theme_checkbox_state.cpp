#include "diagnostics/print.h"
#include "native_search_helpers.h"
#include "native_paint_helpers.h"
#include "settings/settings_store.h"
#include "file_helpers.h"
#include <wx/dialog.h>
#include <wx/settings.h>
#include <wx/textctrl.h>
#include <array>
#include <memory>
#include <print>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
struct ExpectedCheck {
    wxCheckBox* control;
    bool checked;
};
void CheckState(const std::array<ExpectedCheck, 6>& checks, const char* stage, bool requireNative) {
    for (const auto& [control, checked] : checks) {
        const auto handle = static_cast<HWND>(control->GetHandle());
        const bool ownerDrawn = (::GetWindowLongPtrW(handle, GWL_STYLE) & BS_TYPEMASK) == BS_OWNERDRAW;
        const auto native = ::SendMessageW(handle, BM_GETCHECK, 0, 0);
        std::println("{} / {}: logical={} expected={} ownerDrawn={} BM_GETCHECK={}", stage,
                     control->GetName().ToStdString(), control->GetValue(), checked, ownerDrawn,
                     static_cast<long long>(native));
        Require(control->Get3StateValue() == (checked ? wxCHK_CHECKED : wxCHK_UNCHECKED),
                "appearance changes retain checked and unchecked live logical states");
        Require(!requireNative || !ownerDrawn, "Light restores the actual native checkbox style");
        if (!ownerDrawn)
            Require(native == (checked ? BST_CHECKED : BST_UNCHECKED),
                    "native checkbox checkmark agrees with the unchanged live logical state after theme transition");
    }
}
class ThemeCheckboxApp final : public wxApp {
public:
    bool OnInit() override {
        SetAppearance(Appearance::System);
        cleanup_ = std::make_unique<TestFiles::TemporaryRoot>();
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(cleanup_->Path() / "wxnotepad.ini"));
        settings_->values.selectOption = 0;
        settings_->values.colorMode = ColorMode::Dark;
        settings_->values.recentFind = {"committed"};
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        CallAfter([this, frame] {
            try {
                auto* editor = frame->Editor();
                TestEditor::ResetStream(editor, "committed draft", 0, 0);
                NativePaint::Complete(editor);
                NativeSearch::Command(frame, wxID_FIND);
                auto* dialog = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame)->GetParent(), wxDialog);
                Require(dialog, "real Find dialog is open during appearance menu commands");
                const auto checkbox = [dialog](const char* name) {
                    auto* control = wxDynamicCast(wxWindow::FindWindowByName(name, dialog), wxCheckBox);
                    Require(control, "native Find exposes the expected checkbox");
                    return control;
                };
                auto* wrap = checkbox("Wrap around");
                auto* matchCase = checkbox("Match case");
                auto* regex = checkbox("Regular expression");
                auto* close = checkbox("Close after action");
                auto* transparent = checkbox("Transparent on losing focus");
                auto* mono = checkbox("Use monospaced font");
                auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", dialog), wxTextCtrl);
                Require(query && query->GetValue() == "committed", "original history supplies the committed query");
                NativeSearch::Click(dialog, wxID_FORWARD);
                NativeSearch::Selection(editor, 0, 9, "prepare a real submitted search independently of draft options");
                editor->Send(Scintilla::Message::SetSel, 0, 0);
                query->SetValue("draft");
                NativeSearch::Toggle(wrap, false);
                NativeSearch::Toggle(matchCase, true);
                NativeSearch::Toggle(close, true);
                NativeSearch::Toggle(transparent, true);
                NativeSearch::Toggle(mono, false);
                const std::array<ExpectedCheck, 6> checks = {{{wrap, false},
                                                              {matchCase, true},
                                                              {regex, false},
                                                              {close, true},
                                                              {transparent, true},
                                                              {mono, false}}};
                unsigned checkboxEvents = 0;
                for (const auto& check : checks)
                    check.control->Bind(wxEVT_CHECKBOX, [&checkboxEvents](wxCommandEvent& event) {
                        ++checkboxEvents;
                        event.Skip();
                    });
                const int savedFlags = settings_->values.findReplaceFlag;
                const int savedOptions = settings_->values.findReplaceOption;
                const auto savedFind = settings_->values.recentFind;
                const auto savedReplace = settings_->values.recentReplace;
                const auto revision = editor->DocumentRevision();
                Require(wxSystemSettings::GetAppearance().IsDark(), "initial application menu mode is actual Dark");
                Require((::GetWindowLongPtrW(static_cast<HWND>(matchCase->GetHandle()), GWL_STYLE) & BS_TYPEMASK) ==
                            BS_OWNERDRAW,
                        "initial Dark checkbox is actually owner drawn before returning to native Light");
                CheckState(checks, "initial Dark", false);
                for (const char* mode : {"Light", "Dark", "System", "Light", "Dark", "System"}) {
                    const int command = frame->GetMenuBar()->FindMenuItem("Settings", mode);
                    Require(command != wxNOT_FOUND, "real application Appearance Color Mode command exists");
                    NativeSearch::Command(frame, command);
                    NativePaint::Complete(editor);
                    dialog->Update();
                    Require(frame->GetMenuBar()->IsChecked(command), "application menu records the requested mode");
                    CheckState(checks, mode, std::string_view(mode) == "Light");
                    Require(checkboxEvents == 0, "theme transitions emit no checkbox action events");
                    Require(
                        settings_->values.findReplaceFlag == savedFlags &&
                            settings_->values.findReplaceOption == savedOptions &&
                            settings_->values.recentFind == savedFind &&
                            settings_->values.recentReplace == savedReplace,
                        "theme transitions do not submit draft options or change search and appearance preferences");
                    Require(query->GetValue() == "draft" && editor->DocumentRevision() == revision &&
                                TestEditor::Text(editor) == "committed draft" &&
                                !editor->Send(Scintilla::Message::CanUndo) &&
                                !editor->Send(Scintilla::Message::GetModify),
                            "theme transitions retain draft input and document/history state");
                }
                NativeSearch::Click(dialog, wxID_CANCEL);
                editor->SetFocus();
                NativeSearch::NativeF3(editor);
                NativeSearch::Selection(editor, 0, 9,
                                        "F3 still uses the submitted query instead of the theme-time draft");
                result_ = 0;
                std::puts("PASS: native checkbox glyphs and live drafts survive Dark/Light/System without actions");
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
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
    std::unique_ptr<TestFiles::TemporaryRoot> cleanup_;
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(ThemeCheckboxApp);
