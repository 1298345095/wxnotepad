#include "diagnostics/print.h"
#include "native_search_helpers.h"
#include "native_paint_helpers.h"
#include "app/dialogs/find_replace_dialog.h"
#include <wx/choice.h>
#include <wx/textctrl.h>
#include <wx/ffile.h>
#include <array>
#include <memory>
#include <print>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void PresentReady(FindReplaceDialog& dialog, bool replace, bool toggle = false) {
#ifdef __WXGTK__
    NativePresentation::ShownWindows presentation(&dialog, true);
#endif
    dialog.Present(replace, 0, toggle);
#ifdef __WXGTK__
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!presentation.Complete() && std::chrono::steady_clock::now() < deadline) {
        NativeSearch::DispatchEvents(&dialog);
        wxMilliSleep(10);
    }
    Require(presentation.Complete(), "native Find/Replace finishes mapping before the next user action");
#endif
}
void SetNativeShift(bool down) {
#ifdef __WXMSW__
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = VK_LSHIFT;
    input.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
    Require(SendInput(1, &input, sizeof(input)) == 1, "send the native Shift transition");
#else
    wxString focusFile;
    Require(wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &focusFile), "Shift uses the private native display");
    {
        wxFFile request(focusFile, "wb");
        Require(request.IsOpened() && request.Write(down ? "keydown:Shift_L" : "keyup:Shift_L"),
                "publish the native Shift transition");
    }
#endif
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (wxGetKeyState(WXK_SHIFT) != down && std::chrono::steady_clock::now() < deadline) {
        wxYield();
        wxMilliSleep(10);
    }
    Require(wxGetKeyState(WXK_SHIFT) == down, "native Shift state reaches the dialog before continuing");
}
void ShiftClick(wxDialog* dialog, int id) {
    SetNativeShift(true);
    try {
        NativeSearch::Click(dialog, id);
    } catch (...) {
        SetNativeShift(false);
        throw;
    }
    SetNativeShift(false);
}
void ExtendNext(wxDialog* dialog) {
#ifdef __WXMSW__
    Require(NativeSearch::WindowsShortcut(dialog, VK_F2, {{VK_CONTROL, 0x80}, {VK_MENU, 0x80}, {VK_SHIFT, 0}}),
            "native dialog accelerator handles the dedicated extend-next command");
#else
    // Like NativeF3, target the owned GTK widget so desktop Ctrl+Alt+F2
    // bindings cannot consume the application's dedicated search command.
    auto* widget = dialog->GetConnectWidget();
    auto* event = gdk_event_new(GDK_KEY_PRESS);
    event->key.window = static_cast<GdkWindow*>(g_object_ref(gtk_widget_get_window(widget)));
    event->key.send_event = TRUE;
    event->key.keyval = GDK_KEY_F2;
    event->key.state = static_cast<GdkModifierType>(GDK_CONTROL_MASK | GDK_MOD1_MASK);
    gtk_widget_event(widget, event);
    gdk_event_free(event);
#endif
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (dialog->IsShown() && std::chrono::steady_clock::now() < deadline) {
        wxYield();
        wxMilliSleep(10);
    }
}
class HistoryApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new wxFrame(nullptr, wxID_ANY, "wxnotepad search history");
        auto* editor = new EditorControl(frame);
        frame->Show();
        CallAfter([this, frame, editor] {
            try {
                SearchSession search(*editor);
                search.RestoreHistory({"older", "target"}, {"replacement", "previous"}, true);
                FindReplaceDialog* shownDialog = nullptr;
                bool hiddenAtFindResult = false;
                auto dialog = std::make_unique<FindReplaceDialog>(
                    frame, *editor, search,
                    [&shownDialog, &hiddenAtFindResult](const FindResult&) {
                        hiddenAtFindResult = !shownDialog->IsShown();
                    },
                    [](wxKeyEvent& event) { event.Skip(); }, 0);
                shownDialog = dialog.get();
                constexpr int EditorPaintMarginDip = 32;
                frame->SetClientSize(dialog->GetSize() +
                                     frame->FromDIP(wxSize(EditorPaintMarginDip, EditorPaintMarginDip)));
                editor->Send(Scintilla::Message::SetText, 0, reinterpret_cast<intptr_t>("older target"));
                editor->Send(Scintilla::Message::SetSel, 0, 0);
                NativePaint::Complete(editor);
                PresentReady(*dialog, true);
                auto* history = wxDynamicCast(wxWindow::FindWindowByName("Find history", frame), wxChoice);
                auto* replacements = wxDynamicCast(wxWindow::FindWindowByName("Replace history", frame), wxChoice);
                auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame), wxTextCtrl);
                auto* replacement = wxDynamicCast(wxWindow::FindWindowByName("Replacement text", frame), wxTextCtrl);
                Require(history && replacements && query && replacement,
                        "native history selectors retain the full-length query and replacement fields");
                Require(history->GetCount() == 2 && history->GetString(1) == "target" &&
                            replacements->GetString(0) == "replacement" && replacement->IsEmpty(),
                        "history preserves original order and last-empty replacement identity");
                const auto choose = [](wxChoice* control, int index) {
                    control->SetSelection(index);
                    wxCommandEvent event(wxEVT_CHOICE, control->GetId());
                    event.SetInt(index);
                    event.SetEventObject(control);
                    control->GetEventHandler()->ProcessEvent(event);
                };
                choose(history, 1);
                NativeSearch::Click(dialog.get(), wxID_FORWARD);
                NativeSearch::Selection(editor, 6, 12, "selected history text drives the next real Find");
                Require(history->GetString(0) == "target" && history->GetString(1) == "older",
                        "submission moves an exact history entry to the front without duplicates");
                std::puts("PASS: native search history selection and empty replacement identity");
                query->SetValue("draft query");
                replacement->SetValue("draft replacement");
                auto* clearFind = wxDynamicCast(wxWindow::FindWindowByName("Clear find history", frame), wxButton);
                auto* clearReplace =
                    wxDynamicCast(wxWindow::FindWindowByName("Clear replace history", frame), wxButton);
                Require(clearFind && clearReplace, "Find and Replace expose independent Clear History actions");
                NativeSearch::Click(dialog.get(), clearFind->GetId());
                Require(history->GetCount() == 0 && replacements->GetCount() == 2 &&
                            query->GetValue() == "draft query" && replacement->GetValue() == "draft replacement" &&
                            search.Request().query == "target" && search.LastReplaceEmpty(),
                        "clearing Find retains drafts, replacement history and the submitted query state");
                NativeSearch::Click(dialog.get(), clearReplace->GetId());
                Require(replacements->GetCount() == 0 && replacement->GetValue() == "draft replacement" &&
                            query->GetValue() == "draft query" && search.LastReplaceEmpty(),
                        "clearing Replace retains both drafts and the last-empty replacement identity");
                std::puts("PASS: independent history clearing retains draft and submitted state");
                PresentReady(*dialog, false, true);
                auto* close = wxDynamicCast(wxWindow::FindWindowByName("Close after action", frame), wxCheckBox);
                Require(close && !close->GetValue(), "Find exposes the original independent close preference");
                NativeSearch::Toggle(close, true);
                query->SetValue("target");
                editor->Send(Scintilla::Message::SetSel, 0, 0);
                NativeSearch::Click(dialog.get(), wxID_FORWARD);
                Require(!dialog->IsShown() && hiddenAtFindResult,
                        "Find closes and hands off focus before reporting its real result");
                PresentReady(*dialog, true);
                Require(!close->GetValue(), "ordinary Replace reopening uses its separate close preference");
                NativeSearch::Toggle(close, true);
                NativeSearch::Click(dialog.get(), wxID_FORWARD);
                Require(dialog->IsShown() && !hiddenAtFindResult,
                        "Replace forward Find Next commits close preference while keeping dialog open");
                // Pinned Edit.cpp:5018 exempts IDOK even when Shift at 5039
                // extends the selection; IDACC_SELTONEXT remains a closing action.
                editor->Send(Scintilla::Message::SetSel, 0, 0);
                ShiftClick(dialog.get(), wxID_FORWARD);
                NativeSearch::Selection(editor, 0, 12, "Shift+Find Next extends the actual editor selection");
                Require(dialog->IsShown() && !hiddenAtFindResult && search.Request().closeAfterReplace,
                        "Shift+Find Next retains Replace close preference and stays open before feedback");
                editor->Send(Scintilla::Message::SetSel, 0, 0);
                ExtendNext(dialog.get());
                NativeSearch::Selection(editor, 0, 12, "dedicated extend-next command extends the editor selection");
                Require(!dialog->IsShown() && hiddenAtFindResult,
                        "dedicated extend-next closes Replace before feedback despite sharing forward extension");
                PresentReady(*dialog, true);
                NativePaint::Complete(editor);
                NativeSearch::Click(dialog.get(), wxID_BACKWARD);
                Require(!dialog->IsShown() && hiddenAtFindResult,
                        "Replace Find Previous honors close preference before reporting result");
                PresentReady(*dialog, false);
                Require(close->GetValue(), "Find retains its independently committed close preference");
                NativeSearch::Toggle(close, false);
                PresentReady(*dialog, true, true);
                Require(close->GetValue(), "mode switch discards draft close edits and carries committed source bit");
                NativeSearch::Click(dialog.get(), wxID_CANCEL);
                PresentReady(*dialog, false);
                Require(close->GetValue(), "Close itself never commits a draft close preference");
                query->SetValue("absent");
                NativeSearch::Click(dialog.get(), wxID_FORWARD);
                Require(hiddenAtFindResult && !dialog->IsShown(), "not-found Find closes before feedback");
                PresentReady(*dialog, false);
                auto* regex = wxDynamicCast(wxWindow::FindWindowByName("Regular expression", frame), wxCheckBox);
                NativeSearch::Toggle(regex, true);
                query->SetValue("[");
                NativeSearch::Click(dialog.get(), wxID_FORWARD);
                Require(hiddenAtFindResult && !dialog->IsShown(), "invalid-pattern Find closes before feedback");
                std::puts("PASS: independent close preferences, mode switches and failure timing");
                const auto prepareReplacement = [&] {
                    editor->Send(Scintilla::Message::SetText, 0, reinterpret_cast<intptr_t>("target target"));
                    editor->Send(Scintilla::Message::SetSel, 0, 6);
                    PresentReady(*dialog, true);
                    NativeSearch::Toggle(regex, false);
                    query->SetValue("target");
                    replacement->SetValue("X");
                    NativeSearch::Toggle(close, true);
                    // Let the reopened native surface finish its map event
                    // before injecting a button activation a user can see.
                    NativePaint::Complete(editor);
                };
                auto* findAll = wxDynamicCast(wxWindow::FindWindowByName("Find All", frame), wxButton);
                auto* inSelection = wxDynamicCast(wxWindow::FindWindowByName("Replace in selection", frame), wxButton);
                Require(findAll && inSelection, "native batch action buttons exist");
                for (const int action :
                     std::array<int, 4>{findAll->GetId(), wxID_REPLACE, wxID_REPLACE_ALL, inSelection->GetId()}) {
                    prepareReplacement();
                    NativeSearch::Click(dialog.get(), action);
                    Require(!dialog->IsShown(), "every original Replace/batch action honors close-before-action");
                }
                prepareReplacement();
                replacement->SetValue("unused draft");
                choose(replacements, 0);
                NativeSearch::Click(dialog.get(), wxID_REPLACE_ALL);
                Require(NativeSearch::Text(editor) == "X X", "selected replacement history drives actual replacement");
                PresentReady(*dialog, true);
                replacement->Clear();
                PresentReady(*dialog, false, true);
                NativeSearch::Click(dialog.get(), wxID_CANCEL);
                editor->Send(Scintilla::Message::SetText, 0, reinterpret_cast<intptr_t>("target target"));
                editor->Send(Scintilla::Message::SetSel, 0, 6);
                search.ReplaceNext();
                Require(NativeSearch::Text(editor) == "X target",
                        "after switching and cancelling, repeat replacement uses the submitted text");
                PresentReady(*dialog, true);
                NativeSearch::Toggle(close, false);
                for (int index = 0; index < 35; ++index) {
                    query->SetValue(wxString::Format("history-%d", index));
                    NativeSearch::Click(dialog.get(), wxID_FORWARD);
                }
                Require(history->GetCount() == 32 && history->GetString(0) == "history-34" &&
                            history->GetString(31) == "history-3",
                        "native history exposes original 32-entry newest-first capacity");
                constexpr size_t BeyondGtkEntryCharacters = 70000;
                const wxString longText('x', BeyondGtkEntryCharacters);
                query->SetValue(longText);
                replacement->SetValue(longText);
                NativeSearch::Click(dialog.get(), wxID_FORWARD);
                Require(query->GetValue() == longText && replacement->GetValue() == longText &&
                            history->GetCount() == 32 && history->GetString(0) == "history-34",
                        "long native query/replacement text survives unchanged without entering bounded MRUs");
                std::puts("PASS: replacement history, all close actions, original capacity and full-length fields");
                query->Clear();
                replacement->Clear();
                PresentReady(*dialog, false, true);
                Require(query->IsEmpty() && !dialog->FindWindow(wxID_FORWARD)->IsEnabled(),
                        "switching to Find keeps a cleared query empty despite previous history");
                PresentReady(*dialog, true, true);
                Require(query->IsEmpty() && replacement->IsEmpty() && !dialog->FindWindow(wxID_REPLACE)->IsEnabled(),
                        "switching back to Replace retains both empty drafts");
                NativeSearch::Click(dialog.get(), wxID_CANCEL);
                editor->Send(Scintilla::Message::SetText, 0, reinterpret_cast<intptr_t>("target target"));
                PresentReady(*dialog, false);
                query->SetValue("target");
                NativeSearch::Toggle(close, true);
                NativePaint::Complete(editor);
                auto* selectAll = wxDynamicCast(wxWindow::FindWindowByName("Select All matches", frame), wxButton);
                Require(selectAll, "integrated Find Select All action exists");
                NativeSearch::Click(dialog.get(), selectAll->GetId());
                Require(!dialog->IsShown() && editor->Send(Scintilla::Message::GetSelections) == 2,
                        "Find Select All shares close-before-action and keeps its real multiple selections");
                search.Configure({});
                search.RestoreHistory({"a\nb", "a\r\nb"}, {"c\nd", "c\rd"}, false);
                editor->Send(Scintilla::Message::SetText, 0, reinterpret_cast<intptr_t>("a\nb a\r\nb"));
                PresentReady(*dialog, true);
                choose(history, 1);
                choose(replacements, 1);
                NativeSearch::Click(dialog.get(), wxID_REPLACE_ALL);
                Require(NativeSearch::Text(editor) == "a\nb c\rd",
                        "history distinguishes CRLF from LF and inserts the original CR replacement");
                editor->Send(Scintilla::Message::Undo);
                choose(history, 1);
                choose(replacements, 1);
                NativeSearch::Click(dialog.get(), wxID_REPLACE_ALL);
                Require(NativeSearch::Text(editor) == "c\nd a\r\nb",
                        "recalling LF after CRLF and CR updates both native fields");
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

private:
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(HistoryApp);
