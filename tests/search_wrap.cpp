#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include "editor/editor_control.h"
#include "native_search_helpers.h"
#include "native_key_helpers.h"
#include "native_scroll_helpers.h"
#include "settings/settings_store.h"
#include <wx/modalhook.h>
#include <wx/textctrl.h>
#include <wx/stattext.h>
#include <wx/statusbr.h>
#include <vector>
#include <memory>
#include <cstdio>
#include <print>
#include <stdexcept>

namespace {
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void SelectTo(wxWindow* window, bool backward) {
#ifdef __WXMSW__
    Require(
        NativeSearch::WindowsShortcut(
            window, VK_F2, {{VK_CONTROL, 0x80}, {VK_MENU, 0x80}, {VK_SHIFT, static_cast<BYTE>(backward ? 0x80 : 0)}}),
        "owned native window translates the original Select to shortcut");
#elif defined(__WXGTK__)
    auto* widget = window->GetConnectWidget();
    auto* event = gdk_event_new(GDK_KEY_PRESS);
    event->key.window = static_cast<GdkWindow*>(g_object_ref(gtk_widget_get_window(widget)));
    event->key.send_event = TRUE;
    event->key.keyval = GDK_KEY_F2;
    event->key.state = static_cast<GdkModifierType>(GDK_CONTROL_MASK | GDK_MOD1_MASK | (backward ? GDK_SHIFT_MASK : 0));
    gtk_widget_event(widget, event);
    gdk_event_free(event);
#endif
    wxYield();
}
void WrapAfterDocumentChange(EditorControl& editor) {
    using enum Scintilla::Message;
    SearchSession search(editor);
    search.Configure({.query = "Needle", .options = {.matchCase = true}});
    for (const auto direction : {SearchDirection::Forward, SearchDirection::Backward}) {
        editor.Send(SetText, 0, reinterpret_cast<intptr_t>("needle"));
        editor.Send(GotoPos, direction == SearchDirection::Forward ? 6 : 0);
        search.SetWrapConfirmation([&](SearchDirection) {
            editor.Send(AppendText, 6, reinterpret_cast<intptr_t>("Needle"));
            SearchSession nested(editor);
            nested.Configure({.query = "needle", .wrapAround = false});
            editor.Send(GotoPos, 0);
            Require(nested.Find(SearchDirection::Forward).status == FindStatus::Found,
                    "nested search runs with its own case-insensitive flags");
            return true;
        });
        const auto result = search.Find(direction);
        Require(result.status == FindStatus::Found && result.wrapped && result.start == 6 && result.end == 12,
                "confirmed wrap uses the current document length and the original case-sensitive query");
    }
}
void ReplaceAfterDocumentChange(EditorControl& editor) {
    using enum Scintilla::Message;
    SearchSession search(editor);
    search.Configure({.query = "new", .replacement = "replacement"});
    editor.Send(SetText, 0, reinterpret_cast<intptr_t>("1old"));
    editor.Send(SetSel, 1, 4);
    search.SetWrapConfirmation([&](SearchDirection) {
        editor.Send(SetText, 0, reinterpret_cast<intptr_t>("1new"));
        return true;
    });
    const auto result = search.ReplaceOne();
    Require(!result.changed && result.next && result.next->status == FindStatus::Found && result.next->wrapped &&
                NativeSearch::Text(&editor) == "1new",
            "a wrapped match at the old selection is a new candidate, even at the same offsets");
    NativeSearch::Selection(&editor, 1, 4, "Replace selects the candidate found after confirmation");
}
class Feedback final : public wxModalDialogHook {
public:
    Feedback() { Register(); }
    int count = 0;
    int response = wxID_CANCEL;
    bool suppress = false;
    bool suppressionEnabled = true;
    std::vector<wxString> messages;
    int Enter(wxDialog* dialog) override {
        if (dialog->GetName() != "Search feedback") return wxID_NONE;
        ++count;
        for (auto* child : dialog->GetChildren()) {
            if (wxDynamicCast(child, wxStaticText)) messages.push_back(child->GetName());
        }
        wxTheApp->CallAfter([this, dialog] {
            Require(dialog->IsShown(), "feedback must be presented as a native modal dialog");
            auto* checkbox = wxDynamicCast(wxWindow::FindWindowByName("Suppress search message", dialog), wxCheckBox);
            Require(checkbox, "feedback must offer the original message suppression choice");
            Require(checkbox->IsEnabled() == suppressionEnabled, "suppression mode 2 disables the original checkbox");
            if (suppress) NativeSearch::Toggle(checkbox, true);
            NativeSearch::Click(dialog, response);
        });
        return wxID_NONE;
    }
};
void SettingsCase(EditorFrame* frame, Feedback& feedback, const wxString& scenario) {
    using Scintilla::Message;
    auto* editor = frame->Editor();
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("one"));
    NativeSearch::Command(frame, wxID_FIND);
    auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame), wxTextCtrl);
    Require(query, "Find must expose the query");
    query->SetValue("one");
    editor->Send(Message::SetSel, 0, 3);
    if (scenario == "nowrap") {
        feedback.response = wxID_OK;
        NativeSearch::Click(query->GetParent(), wxID_FORWARD);
        Require(feedback.count == 1 && feedback.messages.back() == "MsgNotFound",
                "original FindReplaceOption bit 64 disables forward wrap before native search");
        NativeSearch::Click(query->GetParent(), wxID_BACKWARD);
        Require(feedback.count == 2 && feedback.messages.back() == "MsgNotFound",
                "original No Wrap disables backward wrap before native search");
        NativeSearch::Selection(editor, 0, 3, "loaded No Wrap retains the only match selection");
    } else if (scenario == "write") {
        feedback.suppress = true;
        NativeSearch::Click(query->GetParent(), wxID_FORWARD);
        Require(feedback.count == 1, "default suppression mode presents the wrap confirmation");
        NativeSearch::Selection(editor, 0, 3, "Cancel plus suppression keeps the match selected");
    } else {
        using enum Scintilla::Message;
        editor->Send(SetText, 0, reinterpret_cast<intptr_t>("one one"));
        editor->Send(SetSel, 4, 7);
        NativeSearch::Click(query->GetParent(), wxID_FORWARD);
        Require(feedback.count == 0, "loaded forward suppression accepts wrap without a dialog");
        NativeSearch::Selection(editor, 0, 3, "suppressed wrap finds the only match");
        feedback.suppressionEnabled = false;
        NativeSearch::Click(query->GetParent(), wxID_BACKWARD);
        Require(feedback.count == 1 && feedback.messages.back() == "MsgFindWrap2",
                "backward mode 2 still presents the confirmation");
        query->SetValue("missing");
        editor->Send(GotoPos, 0);
        NativeSearch::Click(query->GetParent(), wxID_FORWARD);
        Require(feedback.count == 1, "loaded no-match suppression dismisses the warning");
    }
    std::puts("PASS: original suppression settings, independent fields and native disabled checkbox");
}
class WrapApp final : public wxApp {
public:
    bool OnInit() override {
        const wxString scenario = wxGetenv("WXNOTEPAD_SEARCH_SETTINGS");
        settings_ = std::make_unique<SettingsStore>();
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame, scenario](bool presented) {
            try {
                using enum Scintilla::Message;
                Require(presented, "the native search view is presented before synchronous layout checks");
                Feedback feedback;
                if (!scenario.empty()) {
                    SettingsCase(frame, feedback, scenario);
                    result_ = 0;
                    frame->Destroy();
                    ExitMainLoop();
                    return;
                }
                auto* editor = frame->Editor();
                WrapAfterDocumentChange(*editor);
                ReplaceAfterDocumentChange(*editor);
                SearchSession invalid(*editor);
                invalid.Configure({.query = "(", .options = {.regularExpression = true}});
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("abc"));
                editor->Send(SetSel, 2, 1);
                bool prompted = false;
                invalid.SetWrapConfirmation([&](SearchDirection) {
                    prompted = true;
                    return false;
                });
                for (const auto direction : {SearchDirection::Forward, SearchDirection::Backward})
                    Require(invalid.Find(direction).status == FindStatus::InvalidPattern && !prompted,
                            "invalid expressions report the error without asking to wrap");
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("oneone one"));
                NativeSearch::Command(frame, wxID_FIND);
                auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame), wxTextCtrl);
                Require(query, "Find must expose the query");
                query->SetValue("one");
                editor->Send(SetSel, 3, 0);
                NativeSearch::Click(query->GetParent(), wxID_BACKWARD);
                Require(feedback.count == 1, "Previous at start must present the original wrap confirmation");
                Require(editor->Send(GetAnchor) == 3 && editor->Send(GetCurrentPos) == 0,
                        "cancelling wrap preserves selection direction");
                Require(feedback.messages.back() == "MsgFindWrap2", "Previous uses its own suppression field");
                std::puts("PASS: backward wrap confirmation and cancellation");
                feedback.response = wxID_OK;
                NativeSearch::Click(query->GetParent(), wxID_BACKWARD);
                NativeSearch::Selection(editor, 7, 10, "confirming Previous wraps to the final match");
                Require(feedback.count == 2, "successful wrap presents exactly one confirmation");
                feedback.response = wxID_CANCEL;
                editor->Send(SetSel, 10, 7);
                NativeSearch::Click(query->GetParent(), wxID_FORWARD);
                Require(editor->Send(GetAnchor) == 10 && editor->Send(GetCurrentPos) == 7,
                        "cancelling Next retains its reversed selection");
                Require(feedback.messages.back() == "MsgFindWrap1", "Next uses the forward suppression field");
                feedback.response = wxID_OK;
                NativeSearch::Click(query->GetParent(), wxID_FORWARD);
                NativeSearch::Selection(editor, 0, 3, "confirming Next wraps to the first match");
                auto* wildcard = wxDynamicCast(wxWindow::FindWindowByName("Wildcard search", frame), wxCheckBox);
                auto* transform = wxDynamicCast(wxWindow::FindWindowByName("Transform backslashes", frame), wxCheckBox);
                Require(wildcard && transform, "wrap commands retain the shared wildcard and transform controls");
                NativeSearch::Toggle(wildcard, true);
                NativeSearch::Toggle(transform, true);
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>(".A AA .B"));
                query->SetValue("\\x2e?");
                editor->Send(SetSel, 8, 6);
                feedback.response = wxID_CANCEL;
                const int beforeWildcard = feedback.count;
                NativeSearch::Click(query->GetParent(), wxID_FORWARD);
                Require(feedback.count == beforeWildcard + 1 && feedback.messages.back() == "MsgFindWrap1" &&
                            editor->Send(GetAnchor) == 8 && editor->Send(GetCurrentPos) == 6,
                        "combined wildcard and transform preserve reversed selection when native wrap is cancelled");
                feedback.response = wxID_OK;
                NativeSearch::Click(query->GetParent(), wxID_FORWARD);
                NativeSearch::Selection(editor, 0, 2, "accepted wrap uses transform before wildcard escaping");
                NativeSearch::Click(query->GetParent(), wxID_BACKWARD);
                Require(feedback.count == beforeWildcard + 3 && feedback.messages.back() == "MsgFindWrap2",
                        "combined wildcard Previous presents its original native backward confirmation");
                NativeSearch::Selection(editor, 6, 8, "accepted backward wrap finds the final prepared wildcard match");
                Require(NativeSearch::Text(editor) == ".A AA .B",
                        "wildcard wrap changes selection without editing bytes");
                NativeSearch::Toggle(wildcard, false);
                NativeSearch::Toggle(transform, false);
                query->SetValue("one");
                std::puts("PASS: native wildcard/transform wrap accepts and cancels with original selections");
                std::string lines;
                for (int line = 0; line < 100; ++line)
                    lines += std::string(150, 'x') + "\n";
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>(lines.c_str()));
                editor->Send(SetWrapMode, 0);
                editor->Send(SetSel, lines.size(), lines.size() - 20);
                editor->Send(SetFirstVisibleLine, 20);
                Require(NativeScroll::WaitForHorizontalRange(editor, true, 80),
                        "the real long-line scroll range is ready before observing cancellation state");
                editor->Send(SetXOffset, 80);
                query->SetFocus();
                wxYield();
                const auto firstLine = editor->Send(GetFirstVisibleLine);
                const auto xOffset = editor->Send(GetXOffset);
                auto* priorFocus = wxWindow::FindFocus();
                feedback.response = wxID_CANCEL;
                NativeSearch::Click(query->GetParent(), wxID_FORWARD);
                Require(editor->Send(GetFirstVisibleLine) == firstLine && editor->Send(GetXOffset) == xOffset,
                        "cancelled wrap preserves vertical and horizontal view positions");
                Require(wxWindow::FindFocus() == priorFocus, "native feedback restores the invoking control focus");
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("oneone one"));
                feedback.response = wxID_OK;
                auto* wrap = wxDynamicCast(wxWindow::FindWindowByName("Wrap around", frame), wxCheckBox);
                Require(wrap && wrap->GetValue(), "original No Wrap default is off");
                NativeSearch::Toggle(wrap, false);
                editor->Send(SetSel, 10, 7);
                const int beforeNoWrap = feedback.count;
                NativeSearch::Click(query->GetParent(), wxID_FORWARD);
                Require(feedback.count == beforeNoWrap + 1 && feedback.messages.back() == "MsgNotFound",
                        "No Wrap reports not found without presenting wrap confirmation");
                Require(editor->Send(GetAnchor) == 10 && editor->Send(GetCurrentPos) == 7,
                        "No Wrap preserves selection direction");
                NativeSearch::Toggle(wrap, true);
                query->SetValue("missing");
                editor->Send(GotoPos, 4);
                const int beforeMissing = feedback.count;
                NativeSearch::Click(query->GetParent(), wxID_FORWARD);
                Require(feedback.count == beforeMissing + 2 && feedback.messages.back() == "MsgNotFound",
                        "confirmed wrap without a match presents the original not-found warning");
                NativeSearch::Selection(editor, 4, 4, "failed search retains caret");
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("one"));
                editor->Send(SetSel, 0, 3);
                query->SetValue("one");
                NativeSearch::Click(query->GetParent(), wxID_FORWARD);
                NativeSearch::Selection(editor, 0, 3, "only match wraps back to itself after confirmation");
                NativeSearch::Click(query->GetParent(), wxID_BACKWARD);
                NativeSearch::Selection(editor, 0, 3, "only match wraps backward back to itself");
                NativeSearch::Command(frame, wxID_REPLACE);
                auto* cancelReplacement =
                    wxDynamicCast(wxWindow::FindWindowByName("Replacement text", frame), wxTextCtrl);
                Require(cancelReplacement, "Replace controls must be available");
                cancelReplacement->SetValue("two");
                feedback.response = wxID_CANCEL;
                const int beforeReplaceCancel = feedback.count;
                NativeSearch::Click(query->GetParent(), wxID_REPLACE);
                Require(feedback.count == beforeReplaceCancel + 1 && feedback.messages.back() == "MsgFindWrap1",
                        "Replace after editing offers forward wrap and Cancel suppresses not-found feedback");
                Require(NativeSearch::Text(editor) == "two", "cancelling subsequent search retains replacement");
                NativeSearch::Selection(editor, 3, 3, "cancelled search after Replace retains replacement-end caret");
                editor->Send(SetSel, 2, 1);
                NativeSearch::Click(query->GetParent(), wxID_REPLACE);
                Require(editor->Send(GetAnchor) == 2 && editor->Send(GetCurrentPos) == 1,
                        "cancelling Replace initial search retains its original selection");
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("one tail"));
                editor->Send(SetSel, 8, 5);
                feedback.response = wxID_OK;
                NativeSearch::Click(query->GetParent(), wxID_REPLACE);
                NativeSearch::Selection(editor, 0, 3, "Replace initial search can confirm a wrap to the first match");
                Require(NativeSearch::Text(editor) == "one tail", "wrapped candidate is selected before replacing");
                std::puts("PASS: Replace initial/subsequent confirmations and cancellation results");
                NativeSearch::Command(frame, wxID_FIND);
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("one"));
                editor->Send(SetSel, 0, 3);
                query->SetValue("one");
                feedback.suppress = true;
                feedback.response = wxID_CANCEL;
                NativeSearch::Click(query->GetParent(), wxID_FORWARD);
                const int suppressedForward = feedback.count;
                feedback.suppress = false;
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("one one"));
                editor->Send(SetSel, 4, 7);
                NativeSearch::Click(query->GetParent(), wxID_FORWARD);
                Require(feedback.count == suppressedForward,
                        "suppressed forward wrap automatically returns OK after Cancel");
                NativeSearch::Selection(editor, 0, 3, "suppressed forward confirmation accepts the boundary crossing");
                feedback.response = wxID_OK;
                feedback.suppress = true;
                NativeSearch::Click(query->GetParent(), wxID_BACKWARD);
                const int suppressedBoth = feedback.count;
                feedback.suppress = false;
                editor->Send(SetSel, 0, 3);
                NativeSearch::Click(query->GetParent(), wxID_BACKWARD);
                Require(feedback.count == suppressedBoth, "backward suppression is independent and accepts wrapping");
                NativeSearch::Selection(editor, 4, 7, "suppressed backward confirmation accepts the boundary crossing");
                std::puts("PASS: both directions, No Wrap, no match, only match and independent suppression");
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("one one one"));
                editor->Send(SetSel, 5, 1);
                const int selectNext = frame->GetMenuBar()->FindMenuItem("Search", "Select to Next");
                Require(selectNext != wxNOT_FOUND, "original Select to Next command must be available");
                NativeSearch::Command(frame, selectNext);
                Require(editor->Send(GetAnchor) == 1 && editor->Send(GetCurrentPos) == 11,
                        "extended Next retains the smaller original endpoint as anchor");
                const int beforeExtended = feedback.count;
                NativeSearch::Command(frame, selectNext);
                Require(feedback.count == beforeExtended + 1 && feedback.messages.back() == "MsgNotFound",
                        "extended search never wraps even when normal wrapping is suppressed");
                Require(editor->Send(GetAnchor) == 1 && editor->Send(GetCurrentPos) == 11,
                        "failed extended search retains the selection");
                const int selectPrevious = frame->GetMenuBar()->FindMenuItem("Search", "Select to Previous");
                Require(selectPrevious != wxNOT_FOUND, "original Select to Previous command must be available");
                editor->Send(SetSel, 10, 5);
                NativeSearch::Command(frame, selectPrevious);
                Require(editor->Send(GetAnchor) == 10 && editor->Send(GetCurrentPos) == 0,
                        "extended Previous retains the larger original endpoint as anchor");
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("one tail one tail"));
                editor->Send(SetSel, 0, 3);
                query->SetValue("tail");
                SelectTo(query, false);
                Require(editor->Send(GetAnchor) == 0 && editor->Send(GetCurrentPos) == 8,
                        "dialog Select to Next shortcut submits the current draft before extending");
                editor->Send(SetSel, 16, 9);
                SelectTo(query, true);
                Require(editor->Send(GetAnchor) == 16 && editor->Send(GetCurrentPos) == 4,
                        "dialog Select to Previous shortcut extends backward with the original anchor");
                std::puts("PASS: original extended-selection anchors and no-wrap behavior");
                NativeSearch::Command(frame, wxID_REPLACE);
                auto* replacement = wxDynamicCast(wxWindow::FindWindowByName("Replacement text", frame), wxTextCtrl);
                Require(replacement, "Replace must expose its replacement text");
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("one one"));
                editor->Send(SetSel, 7, 0);
                query->SetValue("one");
                replacement->SetValue("two");
                NativeSearch::Click(query->GetParent(), wxID_REPLACE);
                NativeSearch::Selection(editor, 0, 3,
                                        "Replace first selects a candidate inside a nonmatching selection");
                Require(NativeSearch::Text(editor) == "one one", "finding a candidate does not replace text");
                NativeSearch::Click(query->GetParent(), wxID_REPLACE);
                Require(NativeSearch::Text(editor) == "two one", "Replace updates the matched selection");
                NativeSearch::Selection(editor, 4, 7, "Replace selects the following match");
                NativeSearch::Click(query->GetParent(), wxID_REPLACE);
                Require(NativeSearch::Text(editor) == "two two", "Replace searches after the replaced bytes");
                NativeSearch::Selection(editor, 7, 7, "no following match collapses at replacement end");
                std::puts("PASS: Replace candidate selection, replacement and no-match caret retention");
                result_ = 0;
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
    int OnExit() override { return result_; }

private:
    int result_ = 1;
    std::unique_ptr<SettingsStore> settings_;
};
} // namespace
wxIMPLEMENT_APP(WrapApp);
