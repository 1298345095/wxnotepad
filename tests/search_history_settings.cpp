#include "diagnostics/print.h"
#include "native_search_helpers.h"
#include "settings/settings_store.h"
#include <wx/choice.h>
#include <wx/textctrl.h>
#include <memory>
#include <print>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void CheckClearHistory(SettingsStore& settings, EditorFrame* frame, wxDialog* dialog, wxTextCtrl* query,
                       wxTextCtrl* replacement, const wxString& action) {
    const bool replace = action == "clear-replace";
    query->SetValue("draft query");
    replacement->SetValue("draft replacement");
    auto* clear = wxDynamicCast(
        wxWindow::FindWindowByName(replace ? "Clear replace history" : "Clear find history", frame), wxButton);
    Require(clear, "real frame exposes the chosen Clear History action");
    NativeSearch::Click(dialog, clear->GetId());
    IniDocument disk(settings.Path());
    Require(disk.Load(), "read actual INI immediately after Clear History");
    Require(disk.ReadHistory(replace ? "Recent Replace" : "Recent Find", 32).empty() == settings.values.saveFindReplace,
            "Clear History immediately removes only the enabled saved history section");
    Require(!disk.ReadHistory(replace ? "Recent Find" : "Recent Replace", 32).empty() &&
                !disk.ReadHistory("Recent Files", 32).empty(),
            "Clear History preserves the other saved history and recent files");
    Require(query->GetValue() == "draft query" && replacement->GetValue() == "draft replacement",
            "clearing stored history preserves both current draft fields");
}
class HistorySettingsApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        CallAfter([this, frame] {
            try {
                const wxString action = argc > 1 ? wxString(argv[1]) : wxString("inspect");
                long expected = 0;
                Require(argc > 2 && wxString(argv[2]).ToLong(&expected), "expected original close behavior bits");
                auto* editor = frame->Editor();
                editor->Send(Scintilla::Message::SetText, 0, reinterpret_cast<intptr_t>("target target"));
                editor->Send(Scintilla::Message::SetSel, 0, 0);
                editor->Send(Scintilla::Message::SetSavePoint);
                NativeSearch::Command(frame, wxID_FIND);
                auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame), wxTextCtrl);
                auto* close = wxDynamicCast(wxWindow::FindWindowByName("Close after action", frame), wxCheckBox);
                Require(query && close && close->GetValue() == ((expected & 16) != 0),
                        "Find close bit imports through the actual frame/configuration lifecycle");
                auto* dialog = wxDynamicCast(query->GetParent(), wxDialog);
                NativeSearch::Click(dialog, wxID_CANCEL);
                NativeSearch::Command(frame, wxID_REPLACE);
                Require(close->GetValue() == ((expected & 32) != 0),
                        "Replace close bit imports independently through actual frame/configuration lifecycle");
                auto* replacement = wxDynamicCast(wxWindow::FindWindowByName("Replacement text", frame), wxTextCtrl);
                if (action.StartsWith("multiline-")) {
                    constexpr auto needle = "a\nb";
                    constexpr auto substitute = "c\\n\nd";
                    editor->Send(Scintilla::Message::SetText, 0, reinterpret_cast<intptr_t>("a\\nb a\nb"));
                    editor->Send(Scintilla::Message::SetSel, 0, 0);
                    if (action == "multiline-save") {
                        query->SetValue(needle);
                        replacement->SetValue(substitute);
                    }
                    Require(query->GetValue() == needle && replacement->GetValue() == substitute,
                            "literal multiline fields retain real newlines and literal backslashes across restart");
                    NativeSearch::Click(dialog, wxID_REPLACE_ALL);
                    Require(editor->RangeUtf8(0, editor->Send(Scintilla::Message::GetLength)) == "a\\nb c\\n\nd",
                            "recalled literal replacement changes only the actual multiline match");
                    auto* history = wxDynamicCast(wxWindow::FindWindowByName("Find history", frame), wxChoice);
                    Require(history && history->GetCount() == 3 && history->GetString(1) == "a\\nb",
                            "multiline queries remain distinct from backslash-n in the history selector");
                    editor->Send(Scintilla::Message::SetSavePoint);
                } else if (action.StartsWith("clear-")) {
                    CheckClearHistory(*settings_, frame, dialog, query, replacement, action);
                } else if (action == "resubmit") {
                    SettingsStore peer(settings_->Path());
                    peer.ClearSearchHistory(false);
                    peer.ClearSearchHistory(true);
                    constexpr int boostRegex = 0x20 | 0x80;
                    constexpr int emptyReplacement = 32 << 10;
                    constexpr int unrelated = 512;
                    peer.values.findReplaceFlag = boostRegex | emptyReplacement | unrelated;
                    Require(peer.Save(false), "a peer clears both histories and changes search options");
                    query->SetValue("target");
                    replacement->SetValue("replacement");
                    NativeSearch::Click(dialog, wxID_FORWARD);
                } else if (action.StartsWith("submit-")) {
                    const bool replace = action == "submit-replace";
                    NativeSearch::Click(dialog, wxID_CANCEL);
                    NativeSearch::Command(frame, replace ? wxID_REPLACE : wxID_FIND);
                    query->SetValue("target");
                    replacement->SetValue("");
                    NativeSearch::Toggle(close, true);
                    NativeSearch::Click(dialog, wxID_FORWARD);
                    Require(dialog->IsShown() == replace, "real frame honors mode-specific close timing");
                    if (replace) NativeSearch::Click(dialog, wxID_REPLACE_ALL);
                    editor->Send(Scintilla::Message::SetSavePoint);
                } else if (action == "draft") {
                    NativeSearch::Toggle(close, !close->GetValue());
                }
                if (dialog->IsShown()) NativeSearch::Click(dialog, wxID_CANCEL);
                if (argc > 3 && wxString(argv[3]) == "explicit") {
                    const int save = frame->GetMenuBar()->FindMenuItem("Settings", "Save Settings Now");
                    Require(save != wxNOT_FOUND, "actual explicit Save Settings command exists");
                    NativeSearch::Command(frame, save);
                    if (action.StartsWith("submit-")) {
                        IniDocument disk(settings_->Path());
                        Require(disk.Load(), "read actual INI after explicit Save Settings");
                        const auto savedFind = disk.ReadHistory("Recent Find", 32);
                        Require(!savedFind.empty() && savedFind.front() == "stored",
                                "explicit Save Settings writes preferences without prematurely merging MRUs");
                    }
                }
                std::puts("PASS: real history clear/close settings lifecycle");
                result_ = 0;
                frame->Close();
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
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
wxIMPLEMENT_APP(HistorySettingsApp);
