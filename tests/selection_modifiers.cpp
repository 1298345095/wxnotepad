#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include "native_selection_helpers.h"
#include "editor/editor_control.h"
#include <wx/wx.h>
#include <cstdio>
#include <print>
#include <utility>
#include <stdexcept>
#ifdef __WXGTK__
#include <gtk/gtk.h>
#endif

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
std::string Text(EditorControl* editor) {
    std::string text(static_cast<size_t>(editor->Send(Message::GetLength)) + 1, '\0');
    editor->Send(Message::GetText, text.size(), reinterpret_cast<intptr_t>(text.data()));
    text.pop_back();
    return text;
}
void Reset(EditorControl* editor, const char* text) {
    using enum Scintilla::Message;
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(text));
    editor->Send(SetSel, 0, 0);
    editor->Send(ScrollToStart);
    editor->Send(SetXOffset, 0);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    editor->Refresh(false);
    editor->Update();
    wxYield();
}
wxPoint Point(EditorControl* editor, intptr_t position, int virtualColumns = 0) {
    using enum Scintilla::Message;
    const auto space = editor->Send(TextWidth, 32, reinterpret_cast<intptr_t>(" "));
    return {static_cast<int>(editor->Send(PointXFromPosition, 0, position) + space * virtualColumns),
            static_cast<int>(editor->Send(PointYFromPosition, 0, position) + editor->Send(TextHeight, 0) / 2)};
}
void Mouse(EditorControl* editor, wxEventType type, wxPoint point, bool control = false, bool shift = false,
           bool alt = false) {
    wxMouseEvent event(type);
    event.SetPosition(point);
    event.SetControlDown(control);
    event.SetShiftDown(shift);
    event.SetAltDown(alt);
    event.SetEventObject(editor);
    editor->GetEventHandler()->ProcessEvent(event);
}
void Drag(EditorControl* editor, wxPoint anchor, wxPoint caret, bool control = false, bool shift = false,
          bool alt = false) {
    // Distinct clicks must not accidentally become double/triple clicks.
    NativeSelection::WaitForSingleClick();
    Mouse(editor, wxEVT_LEFT_DOWN, anchor, control, shift, alt);
    // The original core throttles drag motion after autoscrolling. Replay a
    // short motion sequence rather than assuming a single motion updates it.
    for (int motion = 0; motion < 12; ++motion)
        Mouse(editor, wxEVT_MOTION, caret, control, shift, alt);
    Mouse(editor, wxEVT_LEFT_UP, caret, control, shift, alt);
}
void Character(EditorControl* editor, int character) {
    wxKeyEvent event(wxEVT_CHAR);
    event.m_keyCode = character;
    event.m_uniChar = character;
    event.SetEventObject(editor);
    editor->GetEventHandler()->ProcessEvent(event);
}
void Key(EditorControl* editor, int key, bool shift = false, bool alt = false) {
    wxKeyEvent event(wxEVT_KEY_DOWN);
    event.m_keyCode = key;
    event.m_shiftDown = shift;
    event.m_altDown = alt;
    event.SetEventObject(editor);
    editor->GetEventHandler()->ProcessEvent(event);
}
void Undo(EditorControl* editor, const char* before, const char* after) {
    if (Text(editor) != after) std::println(stderr, "Expected <{}>, actual <{}>", after, Text(editor).c_str());
    Require(Text(editor) == after, "edit produces original-core bytes");
    editor->Send(Message::Undo);
    Require(Text(editor) == before && !editor->Send(Message::CanUndo) && !editor->Send(Message::GetModify),
            "one Undo restores the complete edit and save point");
    editor->Send(Message::Redo);
    Require(Text(editor) == after, "one Redo restores the complete edit");
}
void MultiClickDrag(EditorControl* editor) {
    using enum Scintilla::Message;
    Reset(editor, "one second three\r\nnext\r\nlast");
    const auto word = Point(editor, 7);
    NativeSelection::Mouse(editor, wxEVT_LEFT_DOWN, word);
    NativeSelection::Mouse(editor, wxEVT_LEFT_UP, word);
    NativeSelection::Mouse(editor, wxEVT_LEFT_DCLICK, word);
    NativeSelection::Mouse(editor, wxEVT_LEFT_UP, Point(editor, 14));
    Require(editor->Send(GetAnchor) == 4 && editor->Send(GetCurrentPos) == 16,
            "a double click drag selects through the release word");
    const auto line = Point(editor, 20);
    NativeSelection::Mouse(editor, wxEVT_LEFT_DOWN, line);
    NativeSelection::Mouse(editor, wxEVT_LEFT_UP, line);
    NativeSelection::Mouse(editor, wxEVT_LEFT_DCLICK, line);
    NativeSelection::Mouse(editor, wxEVT_LEFT_UP, line);
    NativeSelection::Mouse(editor, wxEVT_LEFT_DOWN, line);
    NativeSelection::Mouse(editor, wxEVT_LEFT_UP, Point(editor, 10));
    Require(editor->Send(GetAnchor) == 24 && editor->Send(GetCurrentPos) == 0,
            "a reverse triple click drag selects through the release line");
}
#ifdef __WXGTK__
void SlowDoubleClick(EditorControl* editor) {
    using enum Scintilla::Message;
    Reset(editor, "first second");
    const auto point = Point(editor, 8);
    auto* settings = gtk_widget_get_settings(editor->GetConnectWidget());
    constexpr int doubleClickMilliseconds = 1500;
    constexpr int intervalMilliseconds = 650;
    // Override only this test process's GTK settings, leaving the desktop alone.
    g_object_set(settings, "gtk-double-click-time", doubleClickMilliseconds, nullptr);
    NativeSelection::Mouse(editor, wxEVT_LEFT_DOWN, point);
    NativeSelection::Mouse(editor, wxEVT_LEFT_UP, point);
    wxMilliSleep(intervalMilliseconds);
    NativeSelection::Mouse(editor, wxEVT_LEFT_DCLICK, point);
    NativeSelection::Mouse(editor, wxEVT_LEFT_UP, point);
    gtk_settings_reset_property(settings, "gtk-double-click-time");
    Require(editor->Send(GetSelectionStart) == 6 && editor->Send(GetSelectionEnd) == 12,
            "word selection honors the native double-click interval above half a second");
}
#endif
class SelectionApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        TestEditor::UseFixedWidthFont(frame->Editor());
        frame->Show();
        CallAfter([this, frame] {
            try {
                auto* editor = frame->Editor();
                Require(editor->Send(Message::GetMultipleSelection) == 1, "original enables multiple selection");
                Require(editor->Send(Message::GetAdditionalSelectionTyping) == 1,
                        "original types into additional selections");
                Require(editor->Send(Message::GetMultiPaste) ==
                            static_cast<intptr_t>(std::to_underlying(Scintilla::MultiPaste::Each)),
                        "original pastes into each selection");
                Require(editor->Send(Message::GetVirtualSpaceOptions) ==
                            static_cast<intptr_t>(std::to_underlying(Scintilla::VirtualSpace::RectangularSelection)),
                        "original permits virtual space only for rectangles");
                Reset(editor, "one second three\r\nnext");
                const auto word = Point(editor, 7);
                NativeSelection::Mouse(editor, wxEVT_LEFT_DOWN, word);
                NativeSelection::Mouse(editor, wxEVT_LEFT_UP, word);
                Require(editor->Send(Message::GetCurrentPos) == 7 && editor->Send(Message::GetSelectionEmpty),
                        "a native single click puts the caret inside the word");
                NativeSelection::Mouse(editor, wxEVT_LEFT_DCLICK, word);
                NativeSelection::Mouse(editor, wxEVT_LEFT_UP, word);
                Require(editor->Send(Message::GetSelectionStart) == 4 && editor->Send(Message::GetSelectionEnd) == 10,
                        "a native double click selects exactly the word");
                NativeSelection::Mouse(editor, wxEVT_LEFT_DOWN, word);
                NativeSelection::Mouse(editor, wxEVT_LEFT_UP, word);
                Require(editor->Send(Message::GetSelectionStart) == 0 && editor->Send(Message::GetSelectionEnd) == 18,
                        "the third click selects the complete line including CRLF");
                Reset(editor, "abcdefghij");
                editor->Send(Message::SetMouseDownCaptures, 0);
                NativeSelection::Mouse(editor, wxEVT_LEFT_DOWN, Point(editor, 1));
                const bool captured = editor->HasCapture();
                NativeSelection::Mouse(editor, wxEVT_MOTION, Point(editor, 5));
                NativeSelection::Mouse(editor, wxEVT_LEFT_UP, Point(editor, 6));
                Require(!captured && !editor->HasCapture() && editor->Send(Message::GetAnchor) == 1 &&
                            editor->Send(Message::GetCurrentPos) == 6,
                        "disabling native capture still lets the core finish a drag within the editor");
                NativeSelection::Mouse(editor, wxEVT_LEFT_DOWN, Point(editor, 0));
                Mouse(editor, wxEVT_LEAVE_WINDOW, {-1, 1});
                NativeSelection::Mouse(editor, wxEVT_LEFT_UP, Point(editor, 4));
                Require(editor->Send(Message::GetCurrentPos) == 0 && editor->Send(Message::GetSelectionEmpty),
                        "leaving without capture ends tracking before a later button release");
                editor->Send(Message::SetMouseDownCaptures, 1);
                NativeSelection::Mouse(editor, wxEVT_LEFT_DOWN, Point(editor, 9));
                const bool capturedAgain = editor->HasCapture();
                NativeSelection::Mouse(editor, wxEVT_LEFT_UP, Point(editor, 9));
                Require(capturedAgain && !editor->HasCapture(), "re-enabling capture grabs and releases the mouse");
                Reset(editor, "abcd\r\nefgh\r\nijkl");
                Drag(editor, Point(editor, 1), Point(editor, 15), false, false, true);
                Require(editor->Send(Message::GetSelectionMode) ==
                                static_cast<intptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)) &&
                            editor->Send(Message::GetSelections) == 3 &&
                            editor->Send(Message::GetRectangularSelectionAnchor) == 1 &&
                            editor->Send(Message::GetRectangularSelectionCaret) == 15,
                        "Alt drag retains rectangle endpoints and one range per line");
                Character(editor, 'X');
                Undo(editor, "abcd\r\nefgh\r\nijkl", "aXd\r\neXh\r\niXl");
                std::puts("PASS: original selection defaults, Alt rectangle replacement and grouped Undo/Redo");
                Reset(editor, "abcd\r\nefgh\r\nijkl");
                Drag(editor, Point(editor, 1), Point(editor, 1));
                Drag(editor, Point(editor, 7), Point(editor, 7), true);
                Drag(editor, Point(editor, 13), Point(editor, 13), true);
                Require(editor->Send(Message::GetSelections) == 3,
                        "Ctrl click adds independent carets instead of replacing the main selection");
                editor->IndentLines(true);
                Require(editor->Send(Message::GetSelections) == 3,
                        "explicit Indent retains all empty selection ranges");
                Undo(editor, "abcd\r\nefgh\r\nijkl", "\tabcd\r\n\tefgh\r\n\tijkl");
                std::puts("PASS: Ctrl click multiple carets, explicit Indent and grouped Undo/Redo");
                Reset(editor, "abcd\r\nefgh\r\nijkl");
                Drag(editor, Point(editor, 1), Point(editor, 2));
                Drag(editor, Point(editor, 7), Point(editor, 8), true);
                Character(editor, 'Y');
                Undo(editor, "abcd\r\nefgh\r\nijkl", "aYcd\r\neYgh\r\nijkl");
                editor->Send(Message::Undo);
                Key(editor, WXK_DELETE);
                Undo(editor, "abcd\r\nefgh\r\nijkl", "acd\r\negh\r\nijkl");
                std::puts("PASS: multiple selection typing and Delete preserve ranges and undo grouping");
                editor->Send(Message::SetTabWidth, 4);
                Reset(editor, "\tabcd\r\nx\r\n\tqrst");
                Drag(editor, Point(editor, 2), Point(editor, 14), false, false, true);
                Require(editor->Send(Message::GetSelectionNAnchorVirtualSpace, 1) == 4 &&
                            editor->Send(Message::GetSelectionNCaretVirtualSpace, 1) == 6,
                        "rectangle across tabs retains short-line virtual columns five through seven");
                Character(editor, 'X');
                Undo(editor, "\tabcd\r\nx\r\n\tqrst", "\taXd\r\nx    X\r\n\tqXt");
                editor->Send(Message::Undo);
                Key(editor, WXK_DELETE);
                Undo(editor, "\tabcd\r\nx\r\n\tqrst", "\tad\r\nx\r\n\tqt");
                Reset(editor, "\tabcd\r\nx\r\n\tqrst");
                Drag(editor, Point(editor, 2), Point(editor, 12), false, false, true);
                editor->IndentLines(true);
                Require(editor->Send(Message::GetSelections) == 3 &&
                            editor->Send(Message::GetSelectionMode) !=
                                static_cast<intptr_t>(std::to_underlying(Scintilla::SelectionMode::Stream)),
                        "explicit Indent preserves a thin rectangle with virtual space");
                Undo(editor, "\tabcd\r\nx\r\n\tqrst", "\t\tabcd\r\n\tx\r\n\t\tqrst");
                std::puts("PASS: tabs, short-line virtual columns, rectangle typing/Delete/Indent and one-step undo");
                Reset(editor, "abcd\r\nefgh\r\nijkl");
                Drag(editor, Point(editor, 1), Point(editor, 1));
                Drag(editor, Point(editor, 8), Point(editor, 8), false, true);
                Require(editor->Send(Message::GetAnchor) == 1 && editor->Send(Message::GetCurrentPos) == 8 &&
                            editor->Send(Message::GetSelectionMode) ==
                                static_cast<intptr_t>(std::to_underlying(Scintilla::SelectionMode::Stream)),
                        "Shift click extends the ordinary stream anchor");
                Character(editor, 'S');
                Undo(editor, "abcd\r\nefgh\r\nijkl", "aSgh\r\nijkl");
                editor->Send(Message::SetMultipleSelection, 0);
                Reset(editor, "abcd\r\nefgh");
                Drag(editor, Point(editor, 1), Point(editor, 1));
                Drag(editor, Point(editor, 7), Point(editor, 7), true);
                Require(editor->Send(Message::GetSelections) == 1 && editor->Send(Message::GetCurrentPos) == 7,
                        "disabling the original multiple-selection option makes Ctrl click a single caret");
                editor->Send(Message::SetMultipleSelection, 1);
                std::puts("PASS: Shift stream selection and disabled multiple-selection option");
                frame->SetClientSize(420, 240);
                std::string wrapped(120, 'a');
                wrapped += "\r\n" + std::string(120, 'b');
                Reset(editor, wrapped.c_str());
                editor->ToggleWordWrap();
                wxYield();
                editor->Refresh(false);
                editor->Update();
                wxYield();
                Require(editor->Send(Message::WrapCount, 0) > 1, "wrapped fixture has multiple display rows");
                Drag(editor, Point(editor, 1), Point(editor, 125), false, false, true);
                Require(editor->Send(Message::GetSelections) == 2 &&
                            editor->Send(Message::GetRectangularSelectionAnchor) == 1 &&
                            editor->Send(Message::GetRectangularSelectionCaret) == 125,
                        "wrapped rectangle uses original logical-line ranges and hit-tested endpoints");
                editor->ToggleWordWrap();
                Reset(editor, "head\r\none\r\ntwo\r\nlast");
                editor->Send(Message::SetFoldLevel, 0, 0x2400);
                editor->Send(Message::SetFoldLevel, 1, 0x401);
                editor->Send(Message::SetFoldLevel, 2, 0x401);
                editor->Send(Message::SetFoldLevel, 3, 0x400);
                editor->Send(Message::ToggleFold, 0);
                Require(!editor->Send(Message::GetLineVisible, 1) && !editor->Send(Message::GetLineVisible, 2),
                        "fold fixture contracts two document lines");
                editor->Refresh(false);
                editor->Update();
                wxYield();
                Drag(editor, Point(editor, 1), Point(editor, 19), false, false, true);
                Require(editor->Send(Message::GetSelections) == 4 &&
                            editor->Send(Message::GetRectangularSelectionCaret) == 19,
                        "rectangle across a fold retains original hidden logical-line ranges");
                Key(editor, WXK_DELETE);
                Undo(editor, "head\r\none\r\ntwo\r\nlast", "hd\r\no\r\nt\r\nlt");
                std::puts("PASS: wrapped display rows and folded logical-line rectangle endpoints/editing");
                std::string scrolled;
                for (int line = 0; line < 40; ++line)
                    scrolled += std::string(100, 'a') + "\r\n";
                Reset(editor, scrolled.c_str());
                editor->Send(Message::ShowLines, 0, 40);
                wxScrollWinEvent vertical(wxEVT_SCROLLWIN_THUMBTRACK, 15, wxVERTICAL);
                editor->GetEventHandler()->ProcessEvent(vertical);
                // Preserve the document endpoints while keeping the complete
                // gesture visible beside the current native margin widths.
                const int horizontalPosition =
                    std::max(200, Point(editor, 19 * 102 + 42).x - editor->GetClientSize().x / 2);
                wxScrollWinEvent horizontal(wxEVT_SCROLLWIN_THUMBTRACK, horizontalPosition, wxHORIZONTAL);
                editor->GetEventHandler()->ProcessEvent(horizontal);
                Require(editor->Send(Message::GetFirstVisibleLine) == 15 &&
                            editor->Send(Message::GetXOffset) == horizontalPosition,
                        "rectangle fixture scrolls both viewport axes");
                const auto anchorPoint = Point(editor, 17 * 102 + 40);
                const auto caretPoint = Point(editor, 19 * 102 + 42);
                Require(editor->GetClientRect().Contains(anchorPoint) && editor->GetClientRect().Contains(caretPoint) &&
                            editor->Send(Message::PositionFromPointClose, anchorPoint.x, anchorPoint.y) ==
                                17 * 102 + 40 &&
                            editor->Send(Message::PositionFromPointClose, caretPoint.x, caretPoint.y) == 19 * 102 + 42,
                        "scrolled rectangle endpoints must remain inside the measured text viewport");
                Drag(editor, anchorPoint, caretPoint, false, false, true);
                Require(editor->Send(Message::GetSelections) == 3 &&
                            editor->Send(Message::GetRectangularSelectionAnchor) == 17 * 102 + 40 &&
                            editor->Send(Message::GetRectangularSelectionCaret) == 19 * 102 + 42,
                        "scrolled rectangle hit-testing includes both native scrollbar offsets");
                std::puts("PASS: horizontal/vertical scrolling preserves rectangle endpoints");
                Reset(editor, "abcd\r\nefgh\r\nijkl");
                NativeSelection::WaitForSingleClick();
                NativeSelection::Mouse(editor, wxEVT_LEFT_DOWN, Point(editor, 1), false, true);
                NativeSelection::Mouse(editor, wxEVT_MOTION, Point(editor, 8), false, true);
                Require(editor->Send(Message::GetRectangularSelectionCaret) == 8,
                        "the first drag motion updates the rectangle without a previous scroll delay");
                NativeSelection::Mouse(editor, wxEVT_LEFT_UP, Point(editor, 15), false, true);
                Require(editor->Send(Message::GetSelections) == 3 &&
                            editor->Send(Message::GetRectangularSelectionAnchor) == 1 &&
                            editor->Send(Message::GetRectangularSelectionCaret) == 15,
                        "an Alt drag includes the release point even when the last motion was on a different row");
                Character(editor, 'N');
                Undo(editor, "abcd\r\nefgh\r\nijkl", "aNd\r\neNh\r\niNl");
                std::puts("PASS: native mouse translation retains Alt rectangle endpoints and grouped editing");
                Reset(editor, "a\r\nbc\r\ndefg");
                NativeSelection::Mouse(editor, wxEVT_LEFT_DOWN, Point(editor, 9), false, true);
                NativeSelection::Mouse(editor, wxEVT_LEFT_UP, Point(editor, 1, 4), false, true);
                Require(editor->Send(Message::GetSelections) == 3 &&
                            editor->Send(Message::GetRectangularSelectionAnchor) == 9 &&
                            editor->Send(Message::GetRectangularSelectionCaret) == 1 &&
                            editor->Send(Message::GetRectangularSelectionCaretVirtualSpace) == 4,
                        "a reverse Alt drag can finish in virtual space without an intervening motion");
                Reset(editor, "abcd\r\nefgh\r\nijkl");
                Drag(editor, Point(editor, 1), Point(editor, 1));
                Key(editor, WXK_DOWN, true, true);
                Key(editor, WXK_DOWN, true, true);
                Key(editor, WXK_RIGHT, true, true);
                Key(editor, WXK_RIGHT, true, true);
                Require(editor->Send(Message::GetSelections) == 3 &&
                            editor->Send(Message::GetRectangularSelectionAnchor) == 1 &&
                            editor->Send(Message::GetRectangularSelectionCaret) == 15,
                        "Alt+Shift arrows extend an original rectangle through the keyboard dispatcher");
                Character(editor, 'K');
                Undo(editor, "abcd\r\nefgh\r\nijkl", "aKd\r\neKh\r\niKl");
                std::puts("PASS: Alt+Shift keyboard rectangle, all-range replacement and grouped Undo/Redo");
                MultiClickDrag(editor);
#ifdef __WXGTK__
                SlowDoubleClick(editor);
#endif
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            }
            frame->Editor()->Send(Message::SetSavePoint);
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
};
} // namespace
wxIMPLEMENT_APP(SelectionApp);
