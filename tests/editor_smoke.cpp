#include "diagnostics/print.h"
#include "editor/editor_control.h"
#include "app/editor_frame.h"
#include "native_key_helpers.h"
#include "native_scroll_helpers.h"
#include <wx/wx.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <print>
#include <stdexcept>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

std::string Text(EditorControl* editor) {
    using Scintilla::Message;
    const auto length = editor->Send(Message::GetLength);
    std::string text(static_cast<size_t>(length) + 1, '\0');
    editor->Send(Message::GetText, text.size(), reinterpret_cast<intptr_t>(text.data()));
    text.resize(static_cast<size_t>(length));
    return text;
}

void Character(EditorControl* editor, int character) {
    wxKeyEvent event(wxEVT_CHAR);
    event.m_keyCode = character;
    event.m_uniChar = character;
    event.SetEventObject(editor);
    editor->GetEventHandler()->ProcessEvent(event);
}

void Key(EditorControl* editor, int key, bool control = false, bool shift = false) {
    wxKeyEvent event(wxEVT_KEY_DOWN);
    event.m_keyCode = key;
    event.m_controlDown = control;
    event.m_shiftDown = shift;
    event.SetEventObject(editor);
    editor->GetEventHandler()->ProcessEvent(event);
}

void Mouse(EditorControl* editor, wxEventType type, int position) {
    using Scintilla::Message;
    wxMouseEvent event(type);
    event.SetPosition(wxPoint(static_cast<int>(editor->Send(Message::PointXFromPosition, 0, position)),
                              static_cast<int>(editor->Send(Message::PointYFromPosition, 0, position)) + 3));
    event.SetEventObject(editor);
    editor->GetEventHandler()->ProcessEvent(event);
}

void Scroll(EditorControl* editor, int orientation, int position, wxEventType type = wxEVT_SCROLLWIN_THUMBTRACK) {
    wxScrollWinEvent event(type, position, orientation);
    event.SetEventObject(editor);
    editor->GetEventHandler()->ProcessEvent(event);
}

void CharacterInputAndHistory(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Require(Text(editor).empty(), "a new document must start empty");
    Require(editor->Send(GetModify) == 0, "a new document must be at its save point");
    // Replay the actual character event entry, not ReplaceSel/AddText.
    // Temporary conversion storage must remain alive during core insertion.
    for (int character : {0x41, 0x4e2d, 0x6587})
        Character(editor, character);
    Require(Text(editor) == "A中文", "character events must own valid UTF-8 through insertion");
    Require(editor->Send(GetCurrentPos) == 7, "caret must follow UTF-8 byte positions");
    Require(editor->Send(GetModify) == 1, "input must leave the save point");
    std::puts("PASS: empty document and real UTF-8 character events");
    Key(editor, WXK_BACK);
    Require(Text(editor) == "A中", "Backspace must delete one UTF-8 character");
    Key(editor, WXK_RETURN);
    Key(editor, WXK_TAB);
    Character(editor, 'B');
    Require(Text(editor) == "A中\r\n\tB", "Enter and Tab must use original-core commands");
    editor->Send(GotoPos, 1);
    Key(editor, WXK_DELETE);
    Require(Text(editor) == "A\r\n\tB", "Delete must remove the character after the caret");
    Require(editor->Send(GetCurrentPos) == 1, "Delete must retain the caret position");
    while (editor->Send(CanUndo))
        Key(editor, 'Z', true);
    Require(Text(editor).empty() && !editor->Send(GetModify), "Undo to initial save point must clear modified state");
    Require(!editor->Send(CanUndo) && editor->Send(CanRedo), "Undo/Redo availability must follow history");
    while (editor->Send(CanRedo))
        Key(editor, 'Y', true);
    Require(Text(editor) == "A\r\n\tB" && editor->Send(GetModify), "Redo must restore edits and modified state");
    // A later save point also comes from the core, not a host edit counter.
    editor->Send(SetSavePoint);
    Character(editor, 'C');
    Key(editor, 'Z', true);
    Require(Text(editor) == "A\r\n\tB" && !editor->Send(GetModify),
            "Undo to a later save point must clear modified state");
    Key(editor, 'Y', true);
    Require(Text(editor) == "AC\r\n\tB" && editor->Send(GetModify), "Redo across a save point must mark modified");
    std::puts("PASS: basic keys, Undo/Redo shortcuts and save points");
}
void MenuHistory(EditorFrame* frame) {
    using Scintilla::Message;
    auto* editor = frame->Editor();
    wxYield();
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame->GetTitle().StartsWith("*"), "title must show modified state");
    Require(frame->GetMenuBar()->IsEnabled(wxID_UNDO) && !frame->GetMenuBar()->IsEnabled(wxID_REDO),
            "menu availability must follow history");
    wxCommandEvent undo(wxEVT_MENU, wxID_UNDO);
    frame->GetEventHandler()->ProcessEvent(undo);
    wxYield();
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(!frame->GetTitle().StartsWith("*") && frame->GetMenuBar()->IsEnabled(wxID_REDO),
            "Undo menu must restore saved title and enable Redo");
    wxCommandEvent redo(wxEVT_MENU, wxID_REDO);
    frame->GetEventHandler()->ProcessEvent(redo);
    wxYield();
    Require(Text(editor) == "AC\r\n\tB" && frame->GetTitle().StartsWith("*"),
            "Redo menu must restore text and modified title");
    std::puts("PASS: native menu commands, availability and modified title");
}
void KeyboardNavigation(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>("A中文\r\n  B\r\nlast"));
    editor->Send(GotoPos, 0);
    Key(editor, WXK_RIGHT);
    Require(editor->Send(GetCurrentPos) == 1, "Right must move one character");
    Key(editor, WXK_RIGHT, false, true);
    Require(editor->Send(GetCurrentPos) == 4 && editor->Send(GetAnchor) == 1,
            "Shift+Right must select a whole UTF-8 character");
    Character(editor, 'X');
    Require(Text(editor) == "AX文\r\n  B\r\nlast", "input must replace the keyboard selection");
    Key(editor, 'Z', true);
    Require(Text(editor) == "A中文\r\n  B\r\nlast" && editor->Send(GetCurrentPos) == 4,
            "Undo must restore the selected character and caret");
    std::puts("PASS: UTF-8 keyboard movement, Shift selection, replacement and Undo");
    Key(editor, WXK_END, true);
    Require(editor->Send(GetCurrentPos) == 18, "Ctrl+End must reach document end");
    Key(editor, WXK_HOME, true, true);
    Require(editor->Send(GetCurrentPos) == 0 && editor->Send(GetAnchor) == 18,
            "Ctrl+Shift+Home must extend to document start");
    Key(editor, WXK_HOME, true);
    Key(editor, WXK_DOWN);
    Key(editor, WXK_END);
    Require(editor->Send(GetCurrentPos) == 12, "Down and End must reach the second line end");
    Key(editor, WXK_HOME);
    Require(editor->Send(GetCurrentPos) == 11, "Home must reach first non-whitespace like Notepad4");
    Key(editor, WXK_HOME);
    Require(editor->Send(GetCurrentPos) == 9, "repeated Home must reach physical line start");
    Key(editor, WXK_UP);
    Key(editor, WXK_LEFT);
    Require(editor->Send(GetCurrentPos) == 0, "Up and Left must clamp at document start");
    Key(editor, 'A', true);
    Require(editor->Send(GetSelectionStart) == 0 && editor->Send(GetSelectionEnd) == 18,
            "Ctrl+A must select the whole document");
    Key(editor, WXK_DELETE);
    Require(Text(editor).empty(), "Delete must remove all selected text");
    Key(editor, 'Z', true);
    Require(Text(editor) == "A中文\r\n  B\r\nlast", "Undo must restore a deleted multiline selection");
    std::puts("PASS: Home/End, document boundaries, arrows, select-all and deletion");
}
void MouseSelection(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    editor->Send(GotoPos, 18);
    wxYield();
    Mouse(editor, wxEVT_LEFT_DOWN, 1);
    Mouse(editor, wxEVT_MOTION, 12);
    Mouse(editor, wxEVT_LEFT_UP, 12);
    Require(editor->Send(GetAnchor) == 1 && editor->Send(GetCurrentPos) == 12,
            "mouse drag must select from the hit-tested anchor to the release position");
    Require(!editor->HasCapture(), "mouse release must finish dragging");
    Mouse(editor, wxEVT_MOTION, 18);
    Require(editor->Send(GetCurrentPos) == 12, "motion after release must not extend selection");
    Character(editor, 'Q');
    Require(Text(editor) == "AQ\r\nlast", "input must replace the mouse selection");
    Key(editor, 'Z', true);
    Require(Text(editor) == "A中文\r\n  B\r\nlast", "Undo must restore mouse-selected text");
    std::puts("PASS: mouse hit, multiline drag, release, replacement and Undo");
}
void ScrollingAndCaret(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    std::string large;
    for (int line = 0; line < 100; ++line)
        large += std::string(240, 'x') + "中文\r\n";
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(large.c_str()));
    frame->SetClientSize(420, 220);
    wxYield();
    Require(NativeScroll::WaitForHorizontalRange(editor, true, 600),
            "the native long-line scrollbar is ready before scrolling to its 600-pixel offset");
    Scroll(editor, wxVERTICAL, 30);
    Scroll(editor, wxHORIZONTAL, 600);
    Require(editor->Send(GetFirstVisibleLine) == 30 && editor->Send(GetXOffset) == 600,
            "native scrollbar events must move the core viewport on both axes");
    Require(editor->GetScrollPos(wxVERTICAL) == 30 && editor->GetScrollPos(wxHORIZONTAL) == 600,
            "native scrollbar positions must follow the core viewport");
    const auto pageLines = std::max<intptr_t>(1, editor->Send(LinesOnScreen) - 1);
    const int pagePixels = editor->GetScrollThumb(wxHORIZONTAL) * 2 / 3;
    constexpr int arrowPixels = 20;
    Scroll(editor, wxVERTICAL, 0, wxEVT_SCROLLWIN_PAGEDOWN);
    const auto down = editor->Send(GetFirstVisibleLine);
    Scroll(editor, wxVERTICAL, 0, wxEVT_SCROLLWIN_PAGEUP);
    Scroll(editor, wxHORIZONTAL, 0, wxEVT_SCROLLWIN_PAGEDOWN);
    const auto right = editor->Send(GetXOffset);
    Scroll(editor, wxHORIZONTAL, 0, wxEVT_SCROLLWIN_PAGEUP);
    Scroll(editor, wxHORIZONTAL, 0, wxEVT_SCROLLWIN_LINEUP);
    const auto left = editor->Send(GetXOffset);
    Scroll(editor, wxHORIZONTAL, 0, wxEVT_SCROLLWIN_LINEDOWN);
    Require(down == 30 + pageLines && editor->Send(GetFirstVisibleLine) == 30,
            "vertical paging retains one visible line and returns to the starting row");
    Require(right == 600 + pagePixels && left == 600 - arrowPixels && editor->Send(GetXOffset) == 600,
            "horizontal pages move two thirds of the text area and arrows move twenty pixels");
    Scroll(editor, wxHORIZONTAL, 0, wxEVT_SCROLLWIN_BOTTOM);
    Require(editor->Send(GetXOffset) == editor->GetScrollRange(wxHORIZONTAL) - editor->GetScrollThumb(wxHORIZONTAL),
            "the rightmost scroll position still uses the full text width");
    Scroll(editor, wxHORIZONTAL, 600);
    const auto target = editor->Send(PositionFromLine, 32) + 100;
    Mouse(editor, wxEVT_LEFT_DOWN, static_cast<int>(target));
    Mouse(editor, wxEVT_LEFT_UP, static_cast<int>(target));
    Require(editor->Send(GetCurrentPos) == target, "mouse hit-testing must include both scroll offsets");
    const auto oldWidth = editor->GetScrollThumb(wxHORIZONTAL);
    Scroll(editor, wxHORIZONTAL, 0, wxEVT_SCROLLWIN_BOTTOM);
    frame->SetClientSize(600, 300);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    do {
        wxYield();
        wxMilliSleep(5);
    } while (editor->GetScrollThumb(wxHORIZONTAL) <= oldWidth && std::chrono::steady_clock::now() < deadline);
    const auto width = editor->GetScrollThumb(wxHORIZONTAL);
    const auto maximum = editor->GetScrollRange(wxHORIZONTAL) - width;
    Require(width > oldWidth && maximum > 0, "a wider viewport still needs horizontal scrolling");
    Require(editor->Send(GetXOffset) == maximum && editor->GetScrollPos(wxHORIZONTAL) == maximum,
            "widening the window keeps the text aligned with the rightmost scrollbar position");
    Scroll(editor, wxHORIZONTAL, 600);
    Mouse(editor, wxEVT_LEFT_DOWN, static_cast<int>(target + 3));
    Mouse(editor, wxEVT_LEFT_UP, static_cast<int>(target + 3));
    Require(editor->Send(GetCurrentPos) == target + 3, "mouse hit-testing must remain consistent after resize");
    Key(editor, WXK_END, true);
    Key(editor, WXK_UP);
    Key(editor, WXK_END);
    const auto end = editor->Send(GetCurrentPos);
    const auto x = editor->Send(PointXFromPosition, 0, end);
    const auto y = editor->Send(PointYFromPosition, 0, end);
    Require(editor->Send(GetXOffset) > 0 && x >= 0 && x < editor->GetClientSize().x && y >= 0 &&
                y < editor->GetClientSize().y,
            "keyboard navigation must reveal the caret on both axes");
    Key(editor, WXK_HOME, true);
    Require(editor->Send(GetFirstVisibleLine) == 0 && editor->Send(GetXOffset) == 0,
            "Ctrl+Home must reveal document start after scrolling");
    editor->Send(SetFirstVisibleLine, 30);
    editor->Send(SetVScrollBar, 0);
    wxYield();
    Require(!editor->Send(GetVScrollBar) && editor->GetScrollRange(wxVERTICAL) <= editor->GetScrollThumb(wxVERTICAL),
            "disabling the vertical scrollbar also hides its native scroll range");
    Require(editor->Send(GetFirstVisibleLine) == 30, "hiding the vertical scrollbar preserves the viewport");
    editor->Send(SetFirstVisibleLine, 40);
    editor->Send(SetVScrollBar, 1);
    wxYield();
    Require(editor->Send(GetVScrollBar) && editor->GetScrollRange(wxVERTICAL) > editor->GetScrollThumb(wxVERTICAL) &&
                editor->Send(GetFirstVisibleLine) == 40 && editor->GetScrollPos(wxVERTICAL) == 40,
            "restoring the vertical scrollbar picks up scrolling done while hidden");
    std::puts("PASS: horizontal/vertical scroll, resized mouse hit-testing and visible keyboard caret");
}
class SmokeApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "the native editor is presented before synchronous input checks");
                CharacterInputAndHistory(frame);
                MenuHistory(frame);
                KeyboardNavigation(frame);
                MouseSelection(frame);
                ScrollingAndCaret(frame);
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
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
wxIMPLEMENT_APP(SmokeApp);
