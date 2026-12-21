#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include "editor/editor_control.h"
#include "settings/settings_store.h"
#include "native_search_helpers.h"
#include <wx/wx.h>
#include <wx/dialog.h>
#include <wx/textctrl.h>
#include <cstdio>
#include <print>
#include <stdexcept>
#include <memory>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void RestoredSettings(EditorFrame* frame, const wxString& mode) {
    const bool restored = mode.StartsWith("restored");
    const bool disabled = mode == "disabled";
    frame->Editor()->Send(Scintilla::Message::SetText, 0, reinterpret_cast<intptr_t>("next stored"));
    frame->Editor()->Send(Scintilla::Message::EmptyUndoBuffer);
    frame->Editor()->Send(Scintilla::Message::SetSavePoint);
    frame->Editor()->Send(Scintilla::Message::SetSel, 0, 4);
    NativeSearch::Command(frame, wxID_REPLACE);
    auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame), wxTextCtrl);
    auto* replacement = wxDynamicCast(wxWindow::FindWindowByName("Replacement text", frame), wxTextCtrl);
    auto* matchCase = wxDynamicCast(wxWindow::FindWindowByName("Match case", frame), wxCheckBox);
    auto* wholeWord = wxDynamicCast(wxWindow::FindWindowByName("Whole word", frame), wxCheckBox);
    auto* transform = wxDynamicCast(wxWindow::FindWindowByName("Transform backslashes", frame), wxCheckBox);
    auto* wrap = wxDynamicCast(wxWindow::FindWindowByName("Wrap around", frame), wxCheckBox);
    auto* bookmark = wxDynamicCast(wxWindow::FindWindowByName("Bookmark matched line", frame), wxCheckBox);
    if (mode == "restored-regex-tabs") {
        auto* regex = wxDynamicCast(wxWindow::FindWindowByName("Regular expression", frame), wxCheckBox);
        Require(query && regex && regex->GetValue() && query->GetValue() == "\\Qa\tb\\E",
                "a literal tab inside a quoted Boost pattern survives a restart");
        return;
    }
    if (mode == "restored-tabs") {
        Require(query && replacement && !transform->GetValue() && query->GetValue() == "a\tb" &&
                    replacement->GetValue() == "c\td",
                "literal tabs in both fields survive a restart without backslash transformation");
        return;
    }
    Require(bookmark && bookmark->GetValue() == (mode == "restored"),
            "original FindReplaceOption bookmark bit must survive the shared settings lifecycle");
    Require(query && query->GetValue() == (disabled   ? ""
                                           : restored ? "next"
                                                      : "stored"),
            "original Recent Find fallback and SelectOption must be restored in the real dialog");
    Require(replacement->GetValue() == (disabled || mode == "restored-empty" ? ""
                                        : restored                           ? "replacement"
                                                                             : "previous"),
            "original Recent Replace fallback must be restored in the real dialog");
    Require(matchCase->GetValue() == !disabled && transform->GetValue() == !disabled && !wrap->GetValue() &&
                wholeWord->GetValue() == (!disabled && (!restored || mode == "restored-history")),
            "packed original find flags and behavior options must be restored");
}

void SubmittedSettings(EditorFrame* frame, const wxString& mode) {
    const bool restored = mode.StartsWith("restored");
    auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame), wxTextCtrl);
    auto* replacement = wxDynamicCast(wxWindow::FindWindowByName("Replacement text", frame), wxTextCtrl);
    auto* matchCase = wxDynamicCast(wxWindow::FindWindowByName("Match case", frame), wxCheckBox);
    auto* wholeWord = wxDynamicCast(wxWindow::FindWindowByName("Whole word", frame), wxCheckBox);
    auto* bookmark = wxDynamicCast(wxWindow::FindWindowByName("Bookmark matched line", frame), wxCheckBox);
    if (!restored) {
        query->SetValue(mode == "controls" ? "next\\t\nstored" : "next");
        replacement->SetValue(mode == "empty" ? "" : mode == "controls" ? "replacement\\x21\nline" : "replacement");
        if (mode == "literal-tabs") {
            NativeSearch::Toggle(wxDynamicCast(wxWindow::FindWindowByName("Transform backslashes", frame), wxCheckBox),
                                 false);
            query->SetValue("a\tb");
            replacement->SetValue("c\td");
        }
        if (mode == "regex-tabs") {
            NativeSearch::Toggle(wxDynamicCast(wxWindow::FindWindowByName("Regular expression", frame), wxCheckBox),
                                 true);
            NativeSearch::Toggle(wxDynamicCast(wxWindow::FindWindowByName("Use Boost Regex", frame), wxCheckBox), true);
            query->SetValue("\\Qa\tb\\E");
        }
        NativeSearch::Toggle(wholeWord, false);
        auto* dialog = wxDynamicCast(query->GetParent(), wxDialog);
        NativeSearch::Click(dialog, wxID_FORWARD);
        query->SetValue("discarded draft");
        NativeSearch::Toggle(matchCase, false);
        if (mode == "change") NativeSearch::Toggle(bookmark, true);
        NativeSearch::Click(dialog, wxID_CANCEL);
        if (mode == "change") {
            const int save = frame->GetMenuBar()->FindMenuItem("Settings", "Save Settings Now");
            NativeSearch::Command(frame, save);
        }
    }
}

class SettingsApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        CallAfter([this, frame] {
            try {
                NativeSearch::AcceptFeedback feedback;
                const wxString mode = argc > 1 ? wxString(argv[1]) : wxString("change");
                RestoredSettings(frame, mode);
                SubmittedSettings(frame, mode);
                std::puts("PASS: original search settings through native controls and independent process");
                result_ = 0;
                frame->Close();
            } catch (const std::exception& error) {
                result_ = 1;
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
wxIMPLEMENT_APP(SettingsApp);
