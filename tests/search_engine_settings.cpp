#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include "editor/editor_control.h"
#include "settings/settings_store.h"
#include "native_search_helpers.h"
#include <wx/wx.h>
#include <wx/dialog.h>
#include <wx/textctrl.h>
#include <memory>
#include <stdexcept>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void ApplySearchAction(EditorFrame* frame, wxTextCtrl* query, wxCheckBox* useBoost, wxCheckBox* regex,
                       const wxString& mode) {
    using enum Scintilla::Message;
    const bool fresh = mode == "fresh";
    const bool posix = mode == "restored-posix";
    auto* editor = frame->Editor();
    auto* dialog = wxDynamicCast(query->GetParent(), wxDialog);
    if (mode == "preference") {
        NativeSearch::Toggle(useBoost, true);
        NativeSearch::Click(dialog, wxID_CANCEL);
        const int save = frame->GetMenuBar()->FindMenuItem("Settings", "Save Settings Now");
        NativeSearch::Command(frame, save);
    } else if (fresh || mode == "submit-boost" || mode == "submit-posix") {
        if (fresh) {
            query->SetValue("(a|b)");
            NativeSearch::Toggle(regex, true);
        } else {
            if (mode == "submit-posix") NativeSearch::Toggle(useBoost, false);
            editor->Send(SetSel, 0, 0);
        }
        NativeSearch::Click(dialog, wxID_FORWARD);
        NativeSearch::Selection(editor, 0,
                                fresh                    ? 1
                                : mode == "submit-boost" ? 3
                                                         : 0,
                                "a submitted search applies the visible preferred engine and DotAll");
    } else if (mode == "restored-boost" || posix) {
        NativeSearch::Click(dialog, wxID_FORWARD);
        NativeSearch::Selection(editor, 0, posix ? 0 : 3,
                                "new process restores the submitted matcher and DotAll behavior");
    }
}
class SearchEngineSettingsApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        CallAfter([this, frame] {
            try {
                using enum Scintilla::Message;
                NativeSearch::AcceptFeedback feedback;
                const wxString mode = argc > 1 ? wxString(argv[1]) : wxString("import");
                const bool fresh = mode == "fresh";
                const bool posix = mode == "restored-posix";
                const bool boost = mode == "submit-boost" || mode == "restored-boost";
                const bool wildcardConflict = mode == "wildcard-conflict";
                const bool transformConflict = mode == "transform-conflict";
                auto* editor = frame->Editor();
                const char* text = wildcardConflict    ? "a\tb a\\tb a\tb"
                                   : transformConflict ? "a \ba"
                                   : fresh             ? "b"
                                                       : "a\nb";
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>(text));
                editor->Send(EmptyUndoBuffer);
                editor->Send(SetSavePoint);
                editor->Send(SetSel, 0, wildcardConflict ? 3 : 0);
                NativeSearch::Command(frame, wxID_FIND);
                auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame), wxTextCtrl);
                auto* wordStart =
                    wxDynamicCast(wxWindow::FindWindowByName("Match beginning of word only", frame), wxCheckBox);
                auto* dotAll =
                    wxDynamicCast(wxWindow::FindWindowByName("Regex dot (.) match newline", frame), wxCheckBox);
                auto* useBoost = wxDynamicCast(wxWindow::FindWindowByName("Use Boost Regex", frame), wxCheckBox);
                auto* regex = wxDynamicCast(wxWindow::FindWindowByName("Regular expression", frame), wxCheckBox);
                Require(query && wordStart && dotAll && useBoost && regex,
                        "real settings restore all native engine option controls");
                if (wildcardConflict || transformConflict) {
                    auto* wildcard = wxDynamicCast(wxWindow::FindWindowByName("Wildcard search", frame), wxCheckBox);
                    auto* transform =
                        wxDynamicCast(wxWindow::FindWindowByName("Transform backslashes", frame), wxCheckBox);
                    NativeSearch::Click(query->GetParent(), wxID_FORWARD);
                    NativeSearch::Selection(editor, wildcardConflict ? 9 : 0, wildcardConflict ? 12 : 1,
                                            "the visible search mode governs selection escaping and word boundaries");
                    Require(wildcard && transform && wildcard->GetValue() == wildcardConflict &&
                                transform->GetValue() == wildcardConflict && regex->GetValue() == transformConflict,
                            "conflicting imported flags respect the dialog's mutually exclusive options");
                } else {
                    Require(wordStart->GetValue() == !fresh && dotAll->GetValue() == (!fresh && !posix) &&
                                useBoost->GetValue() == (fresh || boost || mode == "submit-posix"),
                            "original flag bits and separate preferred engine restore from the actual INI");
                    ApplySearchAction(frame, query, useBoost, regex, mode);
                }
                result_ = 0;
                frame->Close();
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
                frame->Destroy();
            }
            ExitMainLoop();
        });
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }

private:
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(SearchEngineSettingsApp);
