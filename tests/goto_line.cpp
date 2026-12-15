#include "syntax_menu_helpers.h"
#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include "editor/editor_control.h"
#include "editor/go_to_location.h"
#include <limits>
#include "native_key_helpers.h"
#include "native_search_helpers.h"
#include "native_fold_helpers.h"
#include <wx/dialog.h>
#include <wx/modalhook.h>
#include <wx/stattext.h>
#include "steady_stopwatch.h"
#include <wx/textctrl.h>
#include <cstdio>
#include <print>
#include <exception>
#include <utility>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
template <typename Ready> bool WaitFor(const Ready& ready) {
    TestClock::StopWatch timer;
    while (!ready() && timer.Time() < 2000) {
        wxYield();
        wxMilliSleep(1);
    }
    return ready();
}
wxTextCtrl* Column(wxDialog* dialog) {
    auto* input = wxDynamicCast(wxWindow::FindWindowByName("Go to column number", dialog), wxTextCtrl);
    Require(input, "dialog must expose the original column/document-position field");
    return input;
}
void Key(wxWindow* window, int key, bool control = false) {
#ifdef __WXMSW__
    if (key == WXK_ESCAPE) {
        // The Windows keyboard hook converts Escape into this event. Target
        // the owned input directly instead of injecting desktop keyboard input.
        wxKeyEvent event(wxEVT_CHAR_HOOK);
        event.m_keyCode = key;
        event.SetEventObject(window);
        Require(window->GetEventHandler()->ProcessEvent(event), "the dialog must handle Escape from its input");
        wxYield();
        return;
    }
    Require(NativeSearch::WindowsShortcut(window, key, {{VK_CONTROL, static_cast<BYTE>(control ? 0x80 : 0)}}),
            "the owned native window must handle the requested key");
#elif defined(__WXGTK__)
    auto* widget = GTK_WIDGET(window->GetHandle());
    auto* event = gdk_event_new(GDK_KEY_PRESS);
    event->key.window = static_cast<GdkWindow*>(g_object_ref(gtk_widget_get_window(widget)));
    event->key.send_event = TRUE;
    event->key.keyval = key == WXK_ESCAPE ? GDK_KEY_Escape : GDK_KEY_g;
    event->key.state = control ? static_cast<guint>(GDK_CONTROL_MASK) : 0U;
    GdkKeymapKey* keys = nullptr;
    gint count = 0;
    auto* keymap = gdk_keymap_get_for_display(gtk_widget_get_display(widget));
    if (gdk_keymap_get_entries_for_keyval(keymap, event->key.keyval, &keys, &count) && count > 0) {
        event->key.hardware_keycode = keys[0].keycode;
        event->key.group = keys[0].group;
    }
    g_free(keys);
    auto* top = GTK_WINDOW(wxGetTopLevelParent(window)->GetHandle());
    if (!gtk_window_activate_key(top, &event->key)) gtk_widget_event(widget, event);
    gdk_event_free(event);
#endif
    wxYield();
}
template <typename Action> void Dialog(EditorFrame* frame, int id, const Action& action, bool shortcut = false) {
    class Driver final : public wxModalDialogHook {
    public:
        Driver(EditorFrame* frame, const Action& action) : frame_(frame), action_(action) { Register(); }
        int Enter(wxDialog* dialog) override {
            if (dialog->GetParent() != frame_ || dialog->GetName() != "Go to line") return wxID_NONE;
            observed = true;
            wxTheApp->CallAfter([this, dialog] {
                try {
                    Require(dialog->IsModal(), "command must open the modal Go To Line dialog");
                    auto* input = wxDynamicCast(wxWindow::FindWindowByName("Go to line number", dialog), wxTextCtrl);
                    Require(input, "dialog must expose a line number input");
                    action_(dialog, input);
                } catch (...) {
                    failure = std::current_exception();
                    if (dialog->IsModal()) dialog->EndModal(wxID_CANCEL);
                }
            });
            return wxID_NONE;
        }
        bool observed = false;
        std::exception_ptr failure;

    private:
        EditorFrame* frame_;
        const Action& action_;
    };
    Driver driver(frame, action);
    if (shortcut)
        Key(frame->Editor(), 'G', true);
    else
        NativeSearch::Command(frame, id);
    if (driver.failure) std::rethrow_exception(driver.failure);
    Require(driver.observed, "command must open the modal Go To Line dialog");
    Require(!wxWindow::FindWindowByName("Go to line", frame),
            "the completed Go To command must remove its native dialog");
}
void LogicalLineNavigation(EditorFrame* frame) {
    auto* editor = frame->Editor();
#ifdef __WXGTK__
    Require(WaitFor([frame] {
                return gtk_widget_get_mapped(GTK_WIDGET(frame->GetHandle())) &&
                       gtk_window_is_active(GTK_WINDOW(frame->GetHandle()));
            }),
            "the private native frame must finish mapping before dialog interaction");
#endif
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("one\r\n\x{E4}\x{B8}\x{AD}\x{E6}\x{96}\x{87}\nlast"));
    editor->Send(Message::SetSel, 1, 7);
    const int id = frame->GetMenuBar()->FindMenuItem("Search", "Goto Line...");
    Require(id != wxNOT_FOUND, "Search exposes the original navigation commands");
    Dialog(frame, id, [](wxDialog* dialog, wxTextCtrl* input) {
        Require(input->GetValue() == "2", "dialog must start with the current logical line");
        auto* range = wxDynamicCast(wxWindow::FindWindowByName("Go to line range", dialog), wxStaticText);
        Require(range && range->GetLabel().Contains("1") && range->GetLabel().Contains("3"),
                "dialog must show the valid range");
        input->SetValue(" +3:ignored");
        NativeSearch::Click(dialog, wxID_OK);
    });
    NativeSearch::Selection(editor, 12, 12, "confirmation must collapse selection at last logical line start");
    Require(WaitFor([editor] { return wxWindow::FindFocus() == editor; }), "confirmation must return editor focus");
    std::puts("PASS: native Go To Line opens at current logical line and navigates to last line");
    Dialog(frame, id, [](wxDialog* dialog, wxTextCtrl* input) {
        auto* column = Column(dialog);
        Require(column->GetValue().empty(), "column must initially be empty, meaning column one");
        input->SetValue("2:");
        column->SetValue("2characters");
        NativeSearch::Click(dialog, wxID_OK);
    });
    NativeSearch::Selection(editor, 8, 8, "columns must count Unicode characters, not UTF-8 bytes");
    std::puts("PASS: original two-field numeric prefixes and Unicode columns");
    editor->Send(Message::GotoPos, 0);
    editor->Send(Message::HideLines, 1, 2);
    Dialog(frame, id, [](wxDialog* dialog, wxTextCtrl* input) {
        input->SetValue("2");
        NativeSearch::Click(dialog, wxID_OK);
    });
    NativeSearch::Selection(editor, 5, 5, "Go To Line lands on the hidden logical line");
    Require(editor->Send(Message::GetLineVisible, 1) && !editor->Send(Message::GetLineVisible, 2),
            "Go To Line reveals only the destination without a fold parent");
    editor->Send(Message::ShowLines, 1, 2);
    editor->Send(Message::GotoPos, 12);
    Dialog(frame, id, [editor](wxDialog* dialog, wxTextCtrl* input) {
        for (const auto* invalid : {"", " ", "0", "-1", "4", "999999999999999999999999999"}) {
            input->SetValue(invalid);
            NativeSearch::Click(dialog, wxID_OK);
            Require(dialog->IsModal(), "invalid input must keep the dialog open");
            NativeSearch::Selection(editor, 12, 12, "invalid input must not navigate");
            Require(wxWindow::FindFocus() == input, "invalid line input must return focus to the line field");
        }
        // Even a modal dialog must validate against the current core document.
        editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("short"));
        input->SetValue("3");
        NativeSearch::Click(dialog, wxID_OK);
        Require(dialog->IsModal(), "submission must reject a line removed after dialog opening");
        auto* lines = wxDynamicCast(wxWindow::FindWindowByName("Go to line range", dialog), wxStaticText);
        auto* bytes = wxDynamicCast(wxWindow::FindWindowByName("Go to column range", dialog), wxStaticText);
        Require(lines && bytes && lines->GetLabelText().Contains("1 - 1") && bytes->GetLabelText().Contains("1 - 5"),
                "rejected coordinates must display the updated logical line and byte limits");
        editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("longer\ntext"));
        Require(WaitFor([&] {
                    return lines->GetLabelText().Contains("1 - 2") && bytes->GetLabelText().Contains("1 - 11");
                }) &&
                    input->GetValue() == "3",
                "limits follow subsequent document growth without resetting the entered line");
        input->SetValue("1");
        NativeSearch::Click(dialog, wxID_OK);
    });
    NativeSearch::Selection(editor, 0, 0, "valid retry must navigate to the first line");
    std::puts("PASS: invalid input feedback and submission-time line count validation");
    Dialog(
        frame, id,
        [](wxDialog* dialog, wxTextCtrl* input) {
            input->SetValue("1");
            NativeSearch::Click(dialog, wxID_CANCEL);
        },
        true);
    Require(WaitFor([editor] { return wxWindow::FindFocus() == editor; }),
            "Ctrl+G cancellation must return editor focus");
    std::puts("PASS: owned native Ctrl+G opens the same dialog");
    for (const auto* eol : {"\r\n", "\n", "\r"}) {
        const std::string text = std::string("one") + eol + "\x{E4}\x{B8}\x{AD}\x{E6}\x{96}\x{87}" + eol + "last";
        editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(text.c_str()));
        Dialog(frame, id, [](wxDialog* dialog, wxTextCtrl* input) {
            input->SetValue("2");
            NativeSearch::Click(dialog, wxID_OK);
        });
        const auto position = static_cast<intptr_t>(std::string("one").size() + std::char_traits<char>::length(eol));
        NativeSearch::Selection(editor, position, position, "EOL navigation must use logical UTF-8 byte boundaries");
        Require(NativeSearch::Text(editor) == text, "navigation must preserve every EOL byte");
    }
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(""));
    Dialog(frame, id, [](wxDialog* dialog, wxTextCtrl* input) {
        Require(input->GetValue() == "1", "empty document must start at line one");
        auto* bytes = wxDynamicCast(wxWindow::FindWindowByName("Go to column range", dialog), wxStaticText);
        Require(bytes && bytes->GetLabelText() == "Column:", "empty documents have no byte range to advertise");
        NativeSearch::Click(dialog, wxID_OK);
    });
    NativeSearch::Selection(editor, 0, 0, "empty document must accept line one");
    std::puts("PASS: CRLF/LF/CR, UTF-8 and empty document navigation");
}
void ColumnAndPositionNavigation(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const int id = frame->GetMenuBar()->FindMenuItem("Search", "Goto Line...");
    const std::string columns = "\tA\x{E4}\x{B8}\x{AD}\x{F0}\x{9F}\x{98}\x{80}Z\r\nnext\n";
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(columns.c_str()));
    editor->Send(Message::SetTabWidth, 4);
    struct Destination {
        const char* line;
        const char* column;
        intptr_t position;
    };
    const auto maximum = std::numeric_limits<intptr_t>::max();
    GoToInitialLocation(*editor, {2, maximum, std::to_underlying(Scintilla::ColumnType::Byte)});
    NativeSearch::Selection(editor, 16, 16, "a saturated byte column on the second line clamps to its end");
    GoToInitialLocation(*editor, {2, -maximum - 1, std::to_underlying(Scintilla::ColumnType::Default)});
    NativeSearch::Selection(editor, 16, 16, "a saturated negative column counts characters without overflow");
    for (const Destination target : {Destination{"1", "", 0},
                                     {"1", "0", 0},
                                     {"1", "2", 0},
                                     {"1", "4", 0},
                                     {"1", "5", 1},
                                     {"1", "6", 2},
                                     {"1", "7", 5},
                                     {"1", "8", 9},
                                     {"1", "99999999999999999999", 10},
                                     {"1", "-2", 1},
                                     {"1", "-3", 2},
                                     {"1", "-4", 5},
                                     {"1", "-5", 9},
                                     {"1", "-9223372036854775808", 10},
                                     {"1", "nonnumeric", 0},
                                     {"1.5", "0x10", 0},
                                     {"+2:12", "2suffix", 13},
                                     {"3", "999", 17},
                                     {"", "1", 0},
                                     {"", "2", 1},
                                     {"", "3", 2},
                                     {"", "5", 2},
                                     {"", "6", 5},
                                     {"", "9", 5},
                                     {"", "10", 9},
                                     {"", "11", 10},
                                     {"", "12", 10},
                                     {"", "13", 12},
                                     {"", "17", 16},
                                     {"nonnumeric", "+6:byte", 5}}) {
        editor->Send(Message::SetSel, 15, 1);
        Dialog(frame, id, [target](wxDialog* dialog, wxTextCtrl* input) {
            input->SetValue(target.line);
            Column(dialog)->SetValue(target.column);
            NativeSearch::Click(dialog, wxID_OK);
        });
        NativeSearch::Selection(editor, target.position, target.position,
                                "original column/position semantics must replace the selection");
        Require(NativeSearch::Text(editor) == columns, "Go To must preserve Unicode and EOL bytes");
    }
    std::puts("PASS: tab stops, signed character columns, clamping, numeric prefixes and byte-position "
              "UTF-8/CRLF boundaries");
    Dialog(frame, id, [editor](wxDialog* dialog, wxTextCtrl* input) {
        for (const auto& invalid : {Destination{"", "", 0},
                                    {"bad", "bad", 0},
                                    {"", "0", 1},
                                    {"", "-1", 1},
                                    {"", "18", 1},
                                    {"0", "5", 0},
                                    {"4", "5", 0},
                                    {"4", "0", 1},
                                    {"9223372036854775808", "", 0}}) {
            input->SetValue(invalid.line);
            auto* column = Column(dialog);
            column->SetValue(invalid.column);
            NativeSearch::Click(dialog, wxID_OK);
            Require(dialog->IsModal(), "invalid original coordinates must keep the dialog open");
            const bool focused = WaitFor(
                [invalid, column, input] { return wxWindow::FindFocus() == (invalid.position ? column : input); });
            if (!focused)
                std::println(stderr, "Validation focus: Line='{}', Column='{}', expected {}", invalid.line,
                             invalid.column, invalid.position ? "column" : "line");
            Require(focused, "validation must focus the same field as the original dialog");
            NativeSearch::Selection(editor, 5, 5, "invalid coordinates must retain the previous caret");
        }
        NativeSearch::Click(dialog, wxID_CANCEL);
    });
    std::puts("PASS: original validation priority, input focus and document-position limits");
}
void FoldedNavigationHistory(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const int id = frame->GetMenuBar()->FindMenuItem("Search", "Goto Line...");
    const std::string folded =
        "void outer() {\n  if (true) {\n    call();\n  }\n}\nvoid other() {\n  untouched();\n}\n";
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(folded.c_str()));
    TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
    NativeFold::Paint(editor);
    editor->Send(GotoPos, 0);
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("View", "All Levels"));
    Require(!editor->Send(GetLineVisible, 2) && !editor->Send(GetLineVisible, 6),
            "fixture must hide nested and unrelated target blocks");
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
    const auto revision = editor->DocumentRevision();
    const auto encoding = frame->DocumentEncoding();
    const auto bom = frame->DocumentHasBom();
    const auto lexer = editor->Send(GetLexer);
    editor->Send(SetSel, 5, 1);
    const auto top = editor->Send(GetFirstVisibleLine);
    const auto horizontal = editor->Send(GetXOffset);
    for (bool escape : {false, true}) {
        Dialog(frame, id, [escape](wxDialog* dialog, wxTextCtrl* input) {
            input->SetValue("3");
            Column(dialog)->SetValue("-4");
            if (escape)
                Key(input, WXK_ESCAPE);
            else
                NativeSearch::Click(dialog, wxID_CANCEL);
        });
        Require(editor->Send(GetAnchor) == 5 && editor->Send(GetCurrentPos) == 1 &&
                    editor->Send(GetFirstVisibleLine) == top && editor->Send(GetXOffset) == horizontal &&
                    !editor->Send(GetFoldExpanded, 0) && !editor->Send(GetFoldExpanded, 1) &&
                    !editor->Send(GetFoldExpanded, 5),
                "Cancel and Escape must preserve selection direction, viewport and all folds");
    }
    Dialog(frame, id, [](wxDialog* dialog, wxTextCtrl* input) {
        input->SetValue("3");
        NativeSearch::Click(dialog, wxID_OK);
    });
    NativeSearch::Selection(editor, 29, 29, "nested hidden target must become a collapsed caret at line start");
    Require(editor->Send(GetFoldExpanded, 0) && editor->Send(GetFoldExpanded, 1) && editor->Send(GetLineVisible, 2) &&
                !editor->Send(GetFoldExpanded, 5) && !editor->Send(GetLineVisible, 6),
            "navigation must reveal only the target's folded ancestors");
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("View", "All Levels"));
    Dialog(frame, id, [](wxDialog* dialog, wxTextCtrl* input) {
        input->SetValue("");
        Column(dialog)->SetValue("30");
        NativeSearch::Click(dialog, wxID_OK);
    });
    NativeSearch::Selection(editor, 29, 29, "position-only navigation must reveal its folded target");
    Require(editor->Send(GetFoldExpanded, 0) && editor->Send(GetFoldExpanded, 1) && !editor->Send(GetFoldExpanded, 5),
            "position-only navigation must preserve unrelated folded blocks");
    const auto y = editor->Send(PointYFromPosition, 0, 29);
    Require(y >= 0 && y < editor->GetClientSize().y, "navigated caret must be in the viewport");
    Require(NativeSearch::Text(editor) == folded && editor->DocumentRevision() == revision &&
                !editor->Send(GetModify) && !editor->Send(CanUndo) && editor->Send(CanRedo) &&
                frame->DocumentEncoding() == encoding && frame->DocumentHasBom() == bom &&
                editor->Send(GetLexer) == lexer,
            "navigation and cancellation must preserve bytes, metadata, syntax and save/redo state");
    editor->Send(Redo);
    Require(NativeSearch::Text(editor) == folded + "!", "navigation must leave original redo action available");
    editor->Send(Undo);
    Require(!editor->Send(GetModify), "Undo must still reach the same save point");
    std::puts("PASS: cancellation/Escape, selective nested fold reveal and exact history/metadata preservation");
}
void ScrolledAndWrappedNavigation(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const int id = frame->GetMenuBar()->FindMenuItem("Search", "Goto Line...");
    std::string manyLines;
    for (int line = 0; line < 150; ++line)
        manyLines += "row\n";
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(manyLines.c_str()));
    NativeFold::Paint(editor);
    editor->Send(Message::GotoPos, 0);
    editor->Send(Message::SetFirstVisibleLine, 0);
    Dialog(frame, id, [](wxDialog* dialog, wxTextCtrl* input) {
        input->SetValue("76:");
        NativeSearch::Click(dialog, wxID_OK);
    });
    Require(editor->Send(Message::GetFirstVisibleLine) == 75 - editor->Send(Message::LinesOnScreen) / 2 + 1,
            "an offscreen logical line must be centered with the original visible policy");
    editor->Send(Message::SetSel, 405, 401);
    editor->Send(Message::SetFirstVisibleLine, 90);
    const auto scrolledTop = editor->Send(Message::GetFirstVisibleLine);
    Dialog(frame, id, [](wxDialog* dialog, wxTextCtrl* input) {
        input->SetValue("151");
        NativeSearch::Click(dialog, wxID_CANCEL);
    });
    Require(editor->Send(Message::GetFirstVisibleLine) == scrolledTop && editor->Send(Message::GetAnchor) == 405 &&
                editor->Send(Message::GetCurrentPos) == 401,
            "cancelling a scrolled document must preserve viewport and reversed selection");
    Dialog(frame, id, [](wxDialog* dialog, wxTextCtrl* input) {
        input->SetValue("151");
        NativeSearch::Click(dialog, wxID_OK);
    });
    NativeSearch::Selection(editor, 600, 600, "trailing EOL must expose an empty final logical line");
    const auto lastY = editor->Send(Message::PointYFromPosition, 0, 600);
    Require(lastY >= 0 && lastY < editor->GetClientSize().y, "off-screen destination must scroll into view");
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>((std::string(500, 'x') + "\nsecond\nthird").c_str()));
    editor->Send(Message::SetWrapMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::Wrap::Word)));
    NativeFold::Paint(editor);
    Require(editor->Send(Message::WrapCount, 0) > 1, "wrapping fixture must have continuation rows");
    Dialog(frame, id, [](wxDialog* dialog, wxTextCtrl* input) {
        input->SetValue("3");
        Column(dialog)->SetValue("4");
        NativeSearch::Click(dialog, wxID_OK);
    });
    NativeSearch::Selection(editor, 511, 511, "wrapped navigation must count logical lines, not display rows");
    std::puts("PASS: scrolled cancellation, final empty line, caret reveal and wrapped logical lines");
}
class GoToApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "the private native frame must be presented before dialog interaction");
#ifdef __WXGTK__
                wxString focusFile;
                NativeKeys::FocusEditor(frame, "wxnotepad", focusFile);
#endif
                LogicalLineNavigation(frame);
                ColumnAndPositionNavigation(frame);
                FoldedNavigationHistory(frame);
                ScrolledAndWrappedNavigation(frame);
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            }
            frame->Destroy();
            ExitMainLoop();
        });
        return true;
    }
    int OnExit() override { return result_; }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }

private:
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(GoToApp);
