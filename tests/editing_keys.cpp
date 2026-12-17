#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include "editor/character_information.h"
#include "editor/editor_control.h"
#include "editor/platform/clipboard.h"
#include "native_trace_helpers.h"
#include <SciLexer.h>
#include <wx/wx.h>
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/ffile.h>
#ifdef __WXGTK__
#include <glib-object.h>
#endif
#include "steady_stopwatch.h"
#include <cstdio>
#include <cstring>
#include <print>
#include <stdexcept>
#include <string>
#include <utility>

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
void Reset(EditorControl* editor, const char* text, intptr_t caret) {
    using enum Scintilla::Message;
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(text));
    editor->Send(GotoPos, caret);
    editor->Send(EmptyUndoBuffer);
}
void Key(EditorControl* editor, int key, bool control = false, bool shift = false, bool alt = false) {
    wxKeyEvent event(wxEVT_KEY_DOWN);
    event.m_keyCode = key;
    event.m_controlDown = control;
    event.m_shiftDown = shift;
    event.m_altDown = alt;
    event.SetEventObject(editor);
    editor->GetEventHandler()->ProcessEvent(event);
}
void NativeKey(EditorControl* editor, int key, const char* gesture, bool control = false, bool shift = false) {
    const NativeTrace::Gesture trace(*editor, key, (control ? wxMOD_CONTROL : 0) | (shift ? wxMOD_SHIFT : 0));
    std::println("Native key: {}", gesture);
    std::fflush(stdout);
#ifdef __WXMSW__
    BYTE previous[256];
    Require(GetKeyboardState(previous), "read native thread keyboard state");
    BYTE modified[256];
    std::copy(std::begin(previous), std::end(previous), std::begin(modified));
    modified[VK_CONTROL] = control ? 0x80 : 0;
    modified[VK_SHIFT] = shift ? 0x80 : 0;
    Require(SetKeyboardState(modified), "set native thread modifiers");
    const int virtualKey = key == WXK_INSERT ? VK_INSERT : key == WXK_DELETE ? VK_DELETE : key;
    WXNOTE_TRACE("driver.ack", "\ttarget=%p", static_cast<void*>(editor));
    WXNOTE_TRACE("driver.key-down", "\ttarget=%p\tkey=%d", static_cast<void*>(editor), key);
    SendMessageW(static_cast<HWND>(editor->GetHandle()), WM_KEYDOWN, virtualKey, 0);
    WXNOTE_TRACE("driver.key-up", "\ttarget=%p\tkey=%d", static_cast<void*>(editor), key);
    SendMessageW(static_cast<HWND>(editor->GetHandle()), WM_KEYUP, virtualKey, 0);
    SetKeyboardState(previous);
#else
    wxString focusFile;
    Require(wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &focusFile), "native keys require private display");
    bool received = false;
    wxEvtHandler observer;
    observer.Bind(wxEVT_KEY_UP, [&received, key](wxKeyEvent& event) {
        if (event.GetKeyCode() == key) received = true;
        event.Skip();
    });
    editor->PushEventHandler(&observer);
    {
        wxFFile file(focusFile, "wb");
        file.Write(NativeTrace::Request("key:" + wxString(gesture)));
    }
    TestClock::StopWatch wait;
    while (!received && wait.Time() < 3000) {
        wxYield();
        wxMilliSleep(10);
    }
    editor->PopEventHandler(false);
    Require(received, "actual private-display key reaches editor");
#endif
    wxYield();
}
void CompositionKeys(EditorControl* editor) {
    using enum Scintilla::Message;
    for (const int key : {WXK_BACK, WXK_DELETE, WXK_RETURN, WXK_TAB, WXK_LEFT, WXK_HOME}) {
        Reset(editor, "draft", 4);
        editor->Send(SetSel, 4, 1);
#ifdef __WXMSW__
        const auto window = static_cast<HWND>(editor->GetHandle());
        SendMessageW(window, WM_IME_STARTCOMPOSITION, 0, 0);
#else
        g_signal_emit_by_name(editor->m_imContext, "preedit-start");
#endif
        Require(editor->InputMethodComposing(), "composition starts on the native editor");
        if (key == WXK_BACK)
            NativeKey(editor, key, "BackSpace");
        else
            Key(editor, key);
#ifdef __WXMSW__
        SendMessageW(window, WM_IME_ENDCOMPOSITION, 0, 0);
#else
        g_signal_emit_by_name(editor->m_imContext, "preedit-end");
#endif
        Require(!editor->InputMethodComposing() && Text(editor) == "draft" && editor->Send(GetAnchor) == 4 &&
                    editor->Send(GetCurrentPos) == 1 && !editor->Send(CanUndo),
                "candidate editing and navigation keys leave the selected document text untouched");
    }
    Key(editor, WXK_BACK);
    Require(Text(editor) == "dt" && editor->Send(CanUndo), "Backspace edits the document again after composition");
}
void WordAndLineEditing(EditorFrame* frame) {
    auto* editor = frame->Editor();
    Reset(editor, "one two", 7);
    Key(editor, WXK_BACK, true);
    Require(Text(editor) == "one ", "Ctrl+Backspace deletes the preceding word");
    Key(editor, 'Z', true);
    Require(Text(editor) == "one two" && !editor->Send(Message::CanUndo), "one Ctrl+Backspace is one undo action");
    Reset(editor, "one two", 0);
    Key(editor, WXK_DELETE, true);
    Require(Text(editor) == "two", "Ctrl+Delete deletes the following word");
    Key(editor, 'Z', true);
    Require(Text(editor) == "one two" && !editor->Send(Message::CanUndo), "one Ctrl+Delete is one undo action");
    std::puts("PASS: original word deletion and undo grouping");
    for (const int key : {WXK_BACK, WXK_DELETE}) {
        using enum Scintilla::Message;
        Reset(editor, "one two", 7);
        editor->Send(SetSel, 0, 7);
        Key(editor, key, true);
        Require(Text(editor) == "one two" && editor->Send(GetSelectionEmpty) && editor->Send(GetCurrentPos) == 7 &&
                    !editor->Send(CanUndo),
                "original Ctrl deletion collapses a selection without editing or history");
    }
    Reset(editor, "  word\r\nnext", 2);
    Key(editor, WXK_BACK, true);
    Require(Text(editor) == "word\r\nnext", "Ctrl+Backspace removes indentation to line start");
    Key(editor, 'Z', true);
    editor->Send(Message::GotoPos, 8);
    Key(editor, WXK_BACK, true);
    Require(Text(editor) == "  wordnext", "Ctrl+Backspace at line start joins the previous line");
    Reset(editor, "first\r\n\r\nlast", 7);
    Key(editor, WXK_DELETE, true);
    Require(Text(editor) == "first\r\nlast", "Ctrl+Delete removes an empty line");
    Reset(editor, "left right", 5);
    Key(editor, WXK_BACK, true, true);
    Require(Text(editor) == "right", "Ctrl+Shift+Backspace deletes to line start");
    Key(editor, 'Z', true);
    Key(editor, WXK_DELETE, true, true);
    Require(Text(editor) == "left ", "Ctrl+Shift+Delete deletes to line end");
    Key(editor, 'Z', true);
    Require(Text(editor) == "left right" && !editor->Send(Message::CanUndo),
            "line fragment deletion is one undo action");
    Reset(editor, "abc", 1);
    Key(editor, WXK_INSERT);
    Require(editor->Send(Message::GetOvertype) == 1, "Insert toggles overtype");
    wxKeyEvent character(wxEVT_CHAR);
    character.m_keyCode = 'X';
    character.m_uniChar = 'X';
    character.SetEventObject(editor);
    editor->GetEventHandler()->ProcessEvent(character);
    Require(Text(editor) == "aXc", "character input obeys Insert overtype state");
    Key(editor, WXK_INSERT);
    Key(editor, WXK_RETURN, false, true);
    Require(Text(editor) == "aX\r\nc", "Shift+Enter inserts one original-mode newline");
    Key(editor, 'Z', true);
    Require(Text(editor) == "aXc", "Shift+Enter is one undo action");
    Key(editor, WXK_BACK, false, true);
    Require(Text(editor) == "ac", "Shift+Backspace retains core backspace behavior");
    std::puts("PASS: original selection, line deletion, Insert and Shift editing keys");
}
void ApplicationAccelerators(EditorFrame* frame) {
    auto* editor = frame->Editor();
    Reset(editor, "alpha\r\nbeta", 2);
    editor->Send(Message::SetSel, 1, 3);
    Key(editor, 'D', true);
    Require(Text(editor) == "alpha\r\nalpha\r\nbeta",
            "original Ctrl+D duplicates the line instead of the selected core range");
    Key(editor, 'Z', true);
    Require(Text(editor) == "alpha\r\nbeta" && !editor->Send(Message::CanUndo),
            "the overlapping application accelerator executes once");
    Key(editor, 'Z', true, true);
    Require(Text(editor) == "alpha\r\nalpha\r\nbeta", "Ctrl+Shift+Z preserves original redo");
    Key(editor, 'Y', true, true);
    Require(Text(editor) == "alpha\r\nbeta", "Ctrl+Shift+Y is original undo, not core redo");
    Key(editor, 'Y', true);
    Key(editor, 'D', true, true);
    Require(Text(editor) == "alpha\r\nbeta", "Ctrl+Shift+D deletes the current line");
    Reset(editor, "AbCd", 0);
    editor->Send(Message::SetSel, 0, 4);
    Key(editor, 'U', true);
    Require(Text(editor) == "abcd", "Ctrl+U reaches original lowercase command");
    Key(editor, 'U', true, true);
    Require(Text(editor) == "ABCD", "Ctrl+Shift+U reaches original uppercase command");
    Reset(editor, "one\r\ntwo", 6);
    Key(editor, 'S', false, false, true);
    Require(Text(editor) == "two\r\none", "Alt+S uses original line transpose binding");
    Reset(editor, "abcdef", 4);
    editor->Send(Message::SetSel, 1, 4);
    Key(editor, 'D', false, false, true);
    Require(Text(editor) == "abcdbcdef", "Alt+D duplicates the selected range");
    Key(editor, WXK_BACK, false, false, true);
    Require(Text(editor) == "abcdef", "Alt+Backspace preserves original undo");
    for (const unsigned char key : {'L', 'T'}) {
        Reset(editor, "keep\r\ntext", 0);
        Key(editor, key, true);
        Key(editor, key, true, true);
        Require(Text(editor) == "keep\r\ntext" && !editor->Send(Message::CanUndo),
                "reserved application bindings must not fall through to unrelated core edits");
    }
    std::puts("PASS: application precedence, exact modifiers and original editing accelerators");
}
void ColumnPasteOverOnlyRow(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto mode = editor->Send(GetEOLMode);
    for (const bool direct : {true, false}) {
        for (const bool multiple : {false, true}) {
            const auto rows = multiple ? "X\nY" : "X";
            if (!direct) {
                Reset(editor, rows, 0);
                editor->Send(SetRectangularSelectionAnchor, 0);
                editor->Send(SetRectangularSelectionCaret, editor->Send(GetLength));
                editor->Send(Copy);
            }
            for (const bool column : {false, true}) {
                for (const bool reverse : {false, true}) {
                    Reset(editor, "abc", 0);
                    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::CrLf));
                    const auto anchor = reverse ? 3 : 0;
                    const auto caret = reverse ? 0 : 3;
                    if (column) {
                        editor->Send(SetRectangularSelectionAnchor, anchor);
                        editor->Send(SetRectangularSelectionCaret, caret);
                    } else {
                        editor->Send(SetSel, anchor, caret);
                    }
                    const auto marker = editor->Send(MarkerAdd, 0, 0);
                    if (direct)
                        editor->Send(ReplaceRectangular, std::strlen(rows), reinterpret_cast<intptr_t>(rows));
                    else
                        editor->Send(Paste);
                    const auto check = [&] {
                        Require(Text(editor) == (multiple ? "X\r\nY" : "X") && editor->Send(GetCurrentPos) == 0 &&
                                    editor->Send(GetAnchor) == 0 && !editor->Send(SelectionIsRectangle),
                                "column replacement keeps its origin on the first row");
                        Require(editor->Send(MarkerLineFromHandle, marker) == 0,
                                "column replacement preserves the only bookmarked row");
                    };
                    check();
                    editor->Send(Undo);
                    Require(Text(editor) == "abc" && !editor->Send(CanUndo) &&
                                bool(editor->Send(SelectionIsRectangle)) == column &&
                                editor->Send(column ? GetRectangularSelectionAnchor : GetAnchor) == anchor &&
                                editor->Send(column ? GetRectangularSelectionCaret : GetCurrentPos) == caret &&
                                editor->Send(MarkerLineFromHandle, marker) == 0,
                            "Undo restores the original directed selection and bookmark");
                    editor->Send(Redo);
                    check();
                    editor->Send(MarkerDeleteHandle, marker);
                }
            }
        }
    }
    constexpr char oneRow[] = "中\0Z\r\n\n";
    for (const bool column : {false, true}) {
        Reset(editor, "aXYb", 1);
        if (column) {
            editor->Send(SetRectangularSelectionAnchor, 3);
            editor->Send(SetRectangularSelectionCaret, 1);
        } else {
            editor->Send(SetSel, 3, 1);
        }
        editor->Send(ReplaceRectangular, sizeof(oneRow) - 1, reinterpret_cast<intptr_t>(oneRow));
        const auto check = [&] {
            Require(Text(editor) == "a" + std::string(oneRow, sizeof("中\0Z") - 1) + "b" &&
                        editor->Send(GetCurrentPos) == 1 && editor->Send(GetAnchor) == 1 &&
                        !editor->Send(SelectionIsRectangle),
                    "one column row inserts all counted bytes and leaves the caret at its start");
        };
        check();
        editor->Send(Undo);
        Require(Text(editor) == "aXYb" && !editor->Send(CanUndo) &&
                    bool(editor->Send(SelectionIsRectangle)) == column && editor->Send(GetAnchor) == 3 &&
                    editor->Send(GetCurrentPos) == 1,
                "Undo restores the directed range before single-row column input");
        editor->Send(Redo);
        check();
    }
    constexpr char counted[] = "\r\nX\0Z\r\r\nY\n";
    for (const auto eol : {Scintilla::EndOfLine::CrLf, Scintilla::EndOfLine::Lf, Scintilla::EndOfLine::Cr}) {
        Reset(editor, "abc", 0);
        editor->Send(SetEOLMode, std::to_underlying(eol));
        editor->Send(SelectAll);
        const auto marker = editor->Send(MarkerAdd, 0, 0);
        editor->Send(ReplaceRectangular, sizeof(counted) - 1, reinterpret_cast<intptr_t>(counted));
        const std::string separator = eol == Scintilla::EndOfLine::Lf   ? "\n"
                                      : eol == Scintilla::EndOfLine::Cr ? "\r"
                                                                        : "\r\n";
        const auto expected = separator + std::string("X\0Z", 3) + separator + separator + "Y";
        Require(Text(editor) == expected && editor->Send(MarkerLineFromHandle, marker) == 0,
                "the empty first row keeps its bookmark and later rows retain counted bytes and document EOLs");
        editor->Send(Undo);
        Require(Text(editor) == "abc" && !editor->Send(CanUndo) && editor->Send(MarkerLineFromHandle, marker) == 0,
                "one Undo restores the only row before a leading empty rectangle row");
        editor->Send(MarkerDeleteHandle, marker);
    }
    editor->Send(SetEOLMode, mode);
}
void PlainTextOverColumnRow(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto paste = editor->Send(GetMultiPaste);
    enum class Operation { Replace, PasteOnce, PasteEach, Swap };
    for (const bool mixed : {false, true}) {
        const auto input = mixed ? "a\rabc\nb" : "abc";
        const auto start = mixed ? 2 : 0;
        const auto line = mixed ? 1 : 0;
        for (const auto command : {Operation::Replace, Operation::PasteOnce, Operation::PasteEach, Operation::Swap}) {
            editor->Send(SetMultiPaste,
                         std::to_underlying(command == Operation::PasteEach ? Scintilla::MultiPaste::Each
                                                                            : Scintilla::MultiPaste::Once));
            for (const bool reverse : {false, true}) {
                Reset(editor, input, 0);
                editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
                const auto anchor = start + (reverse ? 3 : 0);
                const auto caret = start + (reverse ? 0 : 3);
                editor->Send(SetRectangularSelectionAnchor, anchor);
                editor->Send(SetRectangularSelectionCaret, caret);
                const auto marker = editor->Send(MarkerAdd, line, 0);
                if (command == Operation::Replace)
                    editor->Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("X"));
                else if (command == Operation::Swap)
                    editor->SwapClipboard();
                else
                    editor->Send(Paste);
                const auto check = [&] {
                    const auto swap = command == Operation::Swap;
                    Require(Text(editor) == (mixed ? "a\rX\nb" : "X") &&
                                editor->Send(GetAnchor) == start + (swap && !reverse ? 0 : 1) &&
                                editor->Send(GetCurrentPos) == start + (swap && reverse ? 0 : 1),
                            "plain text replaces one rectangular row with the command's selection direction");
                    Require(editor->Send(MarkerLineFromHandle, marker) == line,
                            "plain text over a one-row rectangle preserves the original bookmark");
                };
                check();
                editor->Send(Undo);
                Require(Text(editor) == input && !editor->Send(CanUndo) && editor->Send(SelectionIsRectangle) &&
                            editor->Send(GetRectangularSelectionAnchor) == anchor &&
                            editor->Send(GetRectangularSelectionCaret) == caret &&
                            editor->Send(MarkerLineFromHandle, marker) == line,
                        "Undo restores both corners and the original row");
                editor->Send(Redo);
                check();
                editor->Send(MarkerDeleteHandle, marker);
            }
        }
    }
    editor->Send(SetMultiPaste, paste);
}
void ColumnReplacementHistory(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto pasteMode = editor->Send(GetMultiPaste);
    const auto options = editor->Send(GetVirtualSpaceOptions);
    editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Once));
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::RectangularSelection));
    for (const bool reverse : {false, true}) {
        const auto anchor = reverse ? 3 : 1;
        const auto caret = reverse ? 1 : 3;
        const auto check = [&](bool virtualRange, const char* expected, const auto& replace) {
            Reset(editor, "a\nb", 0);
            const auto anchorSpace = virtualRange ? (reverse ? 5 : 2) : 0;
            const auto caretSpace = virtualRange ? (reverse ? 2 : 5) : 0;
            editor->Send(SetRectangularSelectionAnchor, anchor);
            editor->Send(SetRectangularSelectionCaret, caret);
            editor->Send(SetRectangularSelectionAnchorVirtualSpace, anchorSpace);
            editor->Send(SetRectangularSelectionCaretVirtualSpace, caretSpace);
            const auto mode = editor->Send(GetSelectionMode);
            Require(editor->Send(SelectionIsRectangle) && bool(editor->Send(GetSelectionEmpty)) != virtualRange,
                    "start with a zero-width or fully virtual rectangle");
            replace();
            Require(Text(editor) == expected && editor->Send(CanUndo), "the column receives the replacement");
            editor->Send(Undo);
            Require(Text(editor) == "a\nb" && !editor->Send(CanUndo) && editor->Send(GetSelectionMode) == mode &&
                        editor->Send(GetRectangularSelectionAnchor) == anchor &&
                        editor->Send(GetRectangularSelectionCaret) == caret &&
                        editor->Send(GetRectangularSelectionAnchorVirtualSpace) == anchorSpace &&
                        editor->Send(GetRectangularSelectionCaretVirtualSpace) == caretSpace,
                    "Undo restores the column mode, direction and virtual endpoints");
            editor->Send(Redo);
            Require(Text(editor) == expected && !editor->Send(CanRedo), "Redo repeats the column replacement");
        };
        const auto mainRow = reverse ? "aX\nb" : "a\nbX";
        for (const bool virtualRange : {false, true})
            check(virtualRange, mainRow, [&] { editor->Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("X")); });
        check(true, "a  X\nb", [&] { editor->Send(ReplaceRectangular, 1, reinterpret_cast<intptr_t>("X")); });
        editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
        check(true, "a  X\nb", [&] { editor->Send(Paste); });
        check(true, mainRow, [&] { editor->SwapClipboard(); });
    }
    editor->Send(SetVirtualSpaceOptions, options);
    editor->Send(SetMultiPaste, pasteMode);
}
void PasteAtColumnCarets(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto pasteMode = editor->Send(GetMultiPaste);
    editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Once));
    enum class ColumnPaste { Plain, Rectangle, Direct };
    for (const bool reverse : {false, true}) {
        for (const auto command : {ColumnPaste::Plain, ColumnPaste::Rectangle, ColumnPaste::Direct}) {
            if (command == ColumnPaste::Rectangle) {
                Reset(editor, "X\nY", 0);
                editor->Send(SetRectangularSelectionAnchor, 0);
                editor->Send(SetRectangularSelectionCaret, 3);
                editor->Send(Copy);
            } else if (command == ColumnPaste::Plain) {
                editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
            }
            Reset(editor, "ab\nab", 0);
            const auto anchor = reverse ? 4 : 1;
            const auto caret = reverse ? 1 : 4;
            editor->Send(SetRectangularSelectionAnchor, anchor);
            editor->Send(SetRectangularSelectionCaret, caret);
            if (command == ColumnPaste::Direct)
                editor->Send(ReplaceRectangular, 3, reinterpret_cast<intptr_t>("X\nY"));
            else
                editor->Send(Paste);
            const auto expected = command == ColumnPaste::Plain ? "aXb\nab" : "aXb\naYb";
            Require(Text(editor) == expected, "paste into an empty column uses the top insertion");
            editor->Send(Undo);
            Require(Text(editor) == "ab\nab" && !editor->Send(CanUndo) && editor->Send(SelectionIsRectangle) &&
                        editor->Send(GetRectangularSelectionAnchor) == anchor &&
                        editor->Send(GetRectangularSelectionCaret) == caret,
                    "Undo restores the original column before paste clears or thins the selection");
            editor->Send(Redo);
            Require(Text(editor) == expected && !editor->Send(CanRedo), "Redo repeats the entire column paste");
        }
    }
    editor->Send(SetMultiPaste, pasteMode);
    const auto options = editor->Send(GetVirtualSpaceOptions);
    const auto tabs = editor->Send(GetUseTabs);
    const auto width = editor->Send(GetTabWidth);
    editor->Send(SetTabWidth, 4);
    for (const bool direct : {true, false}) {
        if (!direct) {
            Reset(editor, "中\n中", 0);
            editor->Send(SetRectangularSelectionAnchor, 0);
            editor->Send(SetRectangularSelectionCaret, 7);
            editor->Send(Copy);
        }
        editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
        for (const bool literal : {true, false}) {
            editor->Send(SetUseTabs, literal);
            const auto before = literal ? "   \n\t!" : "   \n    !";
            Reset(editor, before, 3);
            editor->Send(SetSelectionNAnchorVirtualSpace, 0, 1);
            editor->Send(SetSelectionNCaretVirtualSpace, 0, 1);
            if (direct)
                editor->Send(ReplaceRectangular, 7, reinterpret_cast<intptr_t>("中\n中"));
            else
                editor->Send(Paste);
            const auto check = [&] {
                const int start = literal ? 1 : 4;
                Require(Text(editor) == (literal ? "\t中\n\t中!" : "    中\n    中!"),
                        "rectangle paste starts at the requested virtual column");
                Require(editor->Send(GetCurrentPos) == start && editor->Send(GetAnchor) == start &&
                            !editor->Send(GetSelectionNCaretVirtualSpace, 0),
                        "the top left caret follows the realized padding and stays outside UTF-8");
            };
            check();
            editor->Send(Undo);
            Require(Text(editor) == before && !editor->Send(CanUndo) &&
                        editor->Send(GetSelectionNCaretVirtualSpace, 0) == 1,
                    "Undo restores the virtual start of the pasted column");
            editor->Send(Redo);
            check();
        }
        editor->Send(SetVirtualSpaceOptions, options);
    }
    editor->Send(SetTabWidth, width);
    editor->Send(SetUseTabs, tabs);
    for (const bool reverse : {false, true}) {
        for (const bool direct : {false, true}) {
            if (!direct) {
                Reset(editor, "X\nY\nZ", 0);
                editor->Send(SetRectangularSelectionAnchor, 0);
                editor->Send(SetRectangularSelectionCaret, 5);
                editor->Send(Copy);
            }
            Reset(editor, "a\rb\nc\nTAIL", 0);
            editor->Send(SetRectangularSelectionAnchor, reverse ? 5 : 0);
            editor->Send(SetRectangularSelectionCaret, reverse ? 0 : 5);
            if (direct)
                editor->Send(ReplaceRectangular, 5, reinterpret_cast<intptr_t>("X\nY\nZ"));
            else
                editor->Send(Paste);
            Require(Text(editor) == "X\rY\nZ\nTAIL", "rectangle paste must not move the last row into the next line");
            editor->Send(Undo);
            Require(Text(editor) == "a\rb\nc\nTAIL" && editor->Send(SelectionIsRectangle) && !editor->Send(CanUndo),
                    "Undo restores all rectangle rows and the original line endings");
            editor->Send(Redo);
            Require(Text(editor) == "X\rY\nZ\nTAIL", "Redo preserves each rectangle row");
            for (const bool multiline : {false, true}) {
                const auto input = multiline ? "abc\rb\nx\ncd\nTAIL" : "abc\rb\ncd\nTAIL";
                const auto end = multiline ? 7 : 5;
                Reset(editor, input, 0);
                editor->Send(SetSel, reverse ? end : 4, reverse ? 4 : end);
                const auto marker = editor->Send(MarkerAdd, 1, 0);
                if (direct)
                    editor->Send(ReplaceRectangular, 5, reinterpret_cast<intptr_t>("X\nY\nZ"));
                else
                    editor->Send(Paste);
                const auto checkStream = [&] {
                    Require(Text(editor) == "abc\rX\nYcd\nZTAIL",
                            "pasting a rectangle over a stream row starts each line at column zero");
                    Require(editor->Send(GetCurrentPos) == 4 && editor->Send(GetAnchor) == 4 &&
                                editor->Send(MarkerLineFromHandle, marker) == 1,
                            "the paste origin and bookmark remain on the replaced row");
                };
                checkStream();
                editor->Send(Undo);
                Require(Text(editor) == input && !editor->Send(CanUndo) &&
                            editor->Send(GetAnchor) == (reverse ? end : 4) &&
                            editor->Send(GetCurrentPos) == (reverse ? 4 : end),
                        "Undo restores the directed stream selection and its original row");
                editor->Send(Redo);
                checkStream();
            }
        }
        Reset(editor, "abc\rb\ncd", 0);
        editor->Send(SetSel, reverse ? 5 : 4, reverse ? 4 : 5);
        editor->Send(ReplaceRectangular, 2, reinterpret_cast<intptr_t>("\nY"));
        Require(Text(editor) == "abc\r\n\nYcd" && editor->Send(GetCurrentPos) == 5,
                "an empty first rectangle row keeps the paste origin on its own blank line");
        editor->Send(Undo);
        Require(Text(editor) == "abc\rb\ncd" && !editor->Send(CanUndo),
                "the extra separator for the blank first row is undone with the paste");
        editor->Send(Redo);
        Require(Text(editor) == "abc\r\n\nYcd" && editor->Send(GetCurrentPos) == 5, "Redo retains the blank first row");
        Reset(editor, "a\rb\nc\nTAIL", 0);
        editor->Send(SetRectangularSelectionAnchor, reverse ? 5 : 0);
        editor->Send(SetRectangularSelectionCaret, reverse ? 0 : 5);
        editor->Send(ReplaceRectangular, 4, reinterpret_cast<intptr_t>("X\n\nZ"));
        Require(Text(editor) == "X\r\n\nZ\nTAIL", "a blank replacement keeps the middle row distinct");
        editor->Send(Undo);
        Require(Text(editor) == "a\rb\nc\nTAIL" && !editor->Send(CanUndo),
                "the additional line separator belongs to the same undo action");
        for (const bool multiline : {false, true}) {
            Reset(editor, "abc\ndef\nghi", 0);
            editor->Send(CopyText, multiline ? 3 : 2, reinterpret_cast<intptr_t>(multiline ? "X\nY" : "XY"));
            editor->Send(SetRectangularSelectionAnchor, reverse ? 10 : 1);
            editor->Send(SetRectangularSelectionCaret, reverse ? 1 : 10);
            editor->Send(Paste);
            const auto check = [&](const char* phase) {
                Require(Text(editor) == (multiline ? "aX\nYc\ndX\nYf\ngX\nYi" : "aXYc\ndXYf\ngXYi"),
                        "plain text replaces each selected column span");
                Require(editor->Send(GetSelections) == 3 && editor->Send(GetSelectionEmpty),
                        "paste keeps one caret per original row");
                for (int i = 0; i < 3; ++i) {
                    const int row = reverse ? 2 - i : i;
                    const auto actual = editor->Send(GetSelectionNCaret, i);
                    const auto expected = multiline ? 4 + row * 6 : 3 + row * 5;
                    if (actual != expected)
                        std::println(stderr, "{} reverse={} multiline={} caret={} got={} expected={}", phase, reverse,
                                     multiline, i, actual, expected);
                    Require(actual == expected, "each caret follows its own pasted text");
                }
                if (!multiline) {
                    Require(editor->Send(GetRectangularSelectionAnchor) == (reverse ? 13 : 3) &&
                                editor->Send(GetRectangularSelectionCaret) == (reverse ? 3 : 13),
                            "rectangle corners follow the pasted column");
                }
            };
            check("paste");
            editor->Send(Undo);
            Require(Text(editor) == "abc\ndef\nghi" && !editor->Send(CanUndo) && editor->Send(SelectionIsRectangle),
                    "one Undo restores the original column");
            editor->Send(Redo);
            check("redo");
        }
        Reset(editor, "a\rb\nc\nTAIL", 0);
        editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
        editor->Send(SetRectangularSelectionAnchor, reverse ? 5 : 0);
        editor->Send(SetRectangularSelectionCaret, reverse ? 0 : 5);
        editor->Send(Paste);
        Require(Text(editor) == "X\rX\nX\nTAIL" && editor->Send(GetSelections) == 3,
                "plain paste replaces the middle row between CR and LF without merging rows");
        editor->Send(Undo);
        Require(Text(editor) == "a\rb\nc\nTAIL" && editor->Send(SelectionIsRectangle) && !editor->Send(CanUndo),
                "Undo restores the original mixed-ending column");
        editor->Send(Redo);
        Require(Text(editor) == "X\rX\nX\nTAIL" && editor->Send(GetSelections) == 3,
                "Redo replaces all three rows between mixed separators");
        Reset(editor, "Z\n", 0);
        editor->Send(LineCopy, 1);
        Reset(editor, "aX1\nbX2\ncX3\nTAIL", 0);
        editor->Send(SetRectangularSelectionAnchor, reverse ? 10 : 1);
        editor->Send(SetRectangularSelectionCaret, reverse ? 1 : 10);
        editor->Send(Clear);
        editor->Send(Paste);
        const auto checkLine = [&] {
            Require(Text(editor) == (reverse ? "Z\na1\nb2\nc3\nTAIL" : "a1\nb2\nZ\nc3\nTAIL"),
                    "a tagged line is pasted once above the main column caret");
            Require(editor->Send(GetSelections) == 3 && editor->Send(GetSelectionEmpty) &&
                        editor->Send(GetSelectionNCaret, 0) == (reverse ? 9 : 1) &&
                        editor->Send(GetSelectionNCaret, 1) == (reverse ? 6 : 4) &&
                        editor->Send(GetSelectionNCaret, 2) == (reverse ? 3 : 9),
                    "line paste keeps the carets on the original rows");
        };
        checkLine();
        editor->Send(Undo);
        Require(Text(editor) == "a1\nb2\nc3\nTAIL" && editor->Send(GetSelections) == 3,
                "Undo restores the original column before line paste");
        editor->Send(Redo);
        checkLine();
    }
}
void ColumnInputAcrossTabs(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto tabWidth = editor->Send(GetTabWidth);
    editor->Send(SetTabWidth, 8);
    for (const bool reverse : {false, true}) {
        Reset(editor, "   ABC\n\tXYZ\n   DEF", 0);
        const auto bottom = editor->Send(PositionFromLine, 2) + 3;
        editor->Send(SetRectangularSelectionAnchor, reverse ? bottom : 3);
        editor->Send(SetRectangularSelectionCaret, reverse ? 3 : bottom);
        Require(editor->Send(GetSelectionNCaret, 1) == 7 && editor->Send(GetSelectionEmpty),
                "the middle Delete starts before the wide tab");
        editor->Send(Clear);
        Require(Text(editor) == "   BC\nXYZ\n   EF", "Delete removes the tab on the middle row");
        editor->Send(Clear);
        Require(Text(editor) == "   C\nYZ\n   F", "the next Delete removes the character immediately after the tab");
        editor->Send(Undo);
        Require(Text(editor) == "   BC\nXYZ\n   EF" && editor->Send(GetSelectionNCaret, 1) == 6,
                "Undo restores the caret at the original tab position");
        editor->Send(Redo);
        Require(Text(editor) == "   C\nYZ\n   F", "Redo removes the same characters across the tab");
    }
    for (const bool reverse : {false, true}) {
        Reset(editor, "    A\n\tB\n    C", 0);
        editor->Send(CopyText, 8, reinterpret_cast<intptr_t>("        "));
        editor->Send(SetRectangularSelectionAnchor, reverse ? 12 : 3);
        editor->Send(SetRectangularSelectionCaret, reverse ? 3 : 12);
        Require(editor->Send(GetSelectionNCaret, 1) == 6 && editor->Send(GetSelectionEmpty),
                "the middle caret starts before the wide tab");
        editor->Send(Paste);
        const auto checkTab = [&] {
            Require(Text(editor) == "            A\n        \tB\n            C", "paste at the original column carets");
            Require(editor->Send(GetSelections) == 3 && editor->Send(GetSelectionEmpty) &&
                        editor->Send(GetSelectionNCaret, 1) == 22,
                    "the middle caret follows the pasted spaces without crossing the original tab");
        };
        checkTab();
        editor->Send(Undo);
        Require(Text(editor) == "    A\n\tB\n    C" && editor->Send(GetSelectionNCaret, 1) == 6,
                "Undo restores the original caret before the tab");
        editor->Send(Redo);
        checkTab();
    }
    Reset(editor, "                A\n\tB\n                C", 0);
    editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("\t"));
    // Aim past the midpoint of the tab without reaching its stop. The
    // ratio between a space and a tab depends on the active font.
    const auto origin = editor->Send(PointXFromPosition, 0, 0);
    const auto afterTab = editor->Send(PositionFromLine, 1) + 1;
    const auto stop = editor->Send(PointXFromPosition, 0, afterTab) - origin;
    int beforeStop = 1;
    while (beforeStop < editor->Send(GetLineEndPosition, 0) - 1 &&
           editor->Send(PointXFromPosition, 0, beforeStop) - origin < stop * 2 / 3)
        ++beforeStop;
    editor->Send(SetRectangularSelectionAnchor, beforeStop);
    editor->Send(SetRectangularSelectionCaret, editor->Send(PositionFromLine, 2) + beforeStop);
    Require(editor->Send(GetSelectionNCaret, 1) == afterTab && editor->Send(GetSelectionEmpty),
            "a caret in the right half of a tab starts after it");
    const auto unindent = editor->Send(GetBackSpaceUnIndents);
    editor->Send(SetBackSpaceUnIndents, 0);
    for (const auto command : {DeleteBack, DeleteBackNotLine}) {
        editor->Send(command);
        const auto checkBackspace = [&] {
            const auto middle = editor->Send(PositionFromLine, 1);
            Require(Text(editor).substr(middle, 2) == "B\n" && editor->Send(GetSelectionNCaret, 1) == middle &&
                        !editor->Send(GetSelectionNCaretVirtualSpace, 1),
                    "column Backspace keeps the caret before the text following the removed tab");
        };
        checkBackspace();
        editor->Send(Undo);
        editor->Send(Redo);
        checkBackspace();
        editor->Send(Undo);
    }
    editor->Send(SetBackSpaceUnIndents, unindent);
    editor->Send(Paste);
    const auto checkTabStop = [&] {
        const auto middle = editor->Send(PositionFromLine, 1);
        Require(Text(editor).substr(middle, 3) == "\t\tB" && editor->Send(GetSelectionNCaret, 1) == middle + 2,
                "a pasted tab leaves the caret after the new tab even if the outer carets stop earlier");
    };
    checkTabStop();
    editor->Send(Undo);
    editor->Send(Redo);
    checkTabStop();
    editor->Send(Undo);
    const auto type = [&](int ch) {
        wxKeyEvent event(wxEVT_CHAR);
        event.m_keyCode = ch;
        event.m_uniChar = ch;
        event.SetEventObject(editor);
        editor->GetEventHandler()->ProcessEvent(event);
    };
    editor->Send(FormFeed);
    const auto checkFormFeed = [&] {
        const auto middle = editor->Send(PositionFromLine, 1);
        Require(Text(editor).substr(middle, 3) == "\t\fB" && editor->Send(GetSelectionNCaret, 1) == middle + 2,
                "a form feed leaves the middle caret after the inserted character across a tab");
    };
    checkFormFeed();
    editor->Send(Undo);
    Require(editor->Send(SelectionIsRectangle) && editor->Send(GetSelectionNCaret, 1) == afterTab,
            "Undo restores the column before inserting a form feed");
    editor->Send(Redo);
    checkFormFeed();
    editor->Send(Undo);
    type('X');
    type('Y');
    const auto checkTyping = [&] {
        const auto middle = editor->Send(PositionFromLine, 1);
        Require(Text(editor).substr(middle, 4) == "\tXYB" && editor->Send(GetSelectionNCaret, 1) == middle + 3,
                "typing at a column across a tab must keep the inserted characters in order");
    };
    checkTyping();
    editor->Send(Undo);
    editor->Send(Undo);
    Require(editor->Send(SelectionIsRectangle) && editor->Send(GetSelectionNCaret, 1) == afterTab,
            "Undo restores the original rectangle across the tab");
    editor->Send(Redo);
    editor->Send(Redo);
    checkTyping();
    editor->Send(SetTabWidth, tabWidth);
    for (const bool reverse : {false, true}) {
        Reset(editor, "aX1\nbX2\ncX3", 0);
        editor->Send(SetRectangularSelectionAnchor, reverse ? 10 : 1);
        editor->Send(SetRectangularSelectionCaret, reverse ? 1 : 10);
        type('(');
        Require(Text(editor) == "a(1\nb(2\nc(3" && editor->Send(GetSelections) == 3 &&
                    editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Thin),
                "typing punctuation replaces a column without enclosing its contents");
        editor->Send(Undo);
        Require(Text(editor) == "aX1\nbX2\ncX3" && editor->Send(SelectionIsRectangle) &&
                    editor->Send(GetRectangularSelectionCaret) == (reverse ? 1 : 10),
                "Undo restores the original rectangle direction after typing punctuation");
        editor->Send(Redo);
        Require(Text(editor) == "a(1\nb(2\nc(3" && editor->Send(GetSelectionEmpty) && editor->Send(GetSelections) == 3,
                "Redo restores three column carets after typing punctuation");
    }
}
void PasteLineAtColumnStart(EditorControl* editor) {
    using enum Scintilla::Message;
    Reset(editor, "Z\n", 0);
    editor->Send(LineCopy, 1);
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto additional = editor->Send(GetAdditionalSelectionTyping);
    const auto pasteMode = editor->Send(GetMultiPaste);
    const auto virtualOptions = editor->Send(GetVirtualSpaceOptions);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    for (const bool each : {false, true}) {
        editor->Send(SetMultiPaste,
                     std::to_underlying(each ? Scintilla::MultiPaste::Each : Scintilla::MultiPaste::Once));
        editor->Send(SetAdditionalSelectionTyping, !each);
        for (const bool atStart : {false, true}) {
            Reset(editor, "a\nbb\nc", 0);
            editor->Send(AddSelection, 2, 2);
            editor->Send(AddSelection, 3, 3);
            editor->Send(AddSelection, 5, 5);
            editor->Send(SetMainSelection, atStart ? 1 : 2);
            editor->Send(Paste);
            const auto check = [&] {
                Require(Text(editor) == "a\nZ\nbb\nc" && editor->Send(GetSelections) == 4 &&
                            editor->Send(GetMainSelection) == (atStart ? 1 : 2) &&
                            editor->Send(GetSelectionNCaret, 0) == 0 && editor->Send(GetSelectionNCaret, 1) == 4 &&
                            editor->Send(GetSelectionNCaret, 2) == 5 && editor->Send(GetSelectionNCaret, 3) == 7,
                        "line paste keeps main and secondary stream carets on their original rows");
            };
            check();
            editor->Send(Undo);
            Require(Text(editor) == "a\nbb\nc" && editor->Send(GetSelections) == 4 && !editor->Send(CanUndo),
                    "Undo restores the stream carets before line paste");
            editor->Send(Redo);
            check();
        }
    }
    Reset(editor, "a\n\nc", 2);
    editor->Send(SetSelectionNAnchorVirtualSpace, 0, 3);
    editor->Send(SetSelectionNCaretVirtualSpace, 0, 3);
    editor->Send(Paste);
    Require(Text(editor) == "a\nZ\n\nc" && editor->Send(GetCurrentPos) == 4 &&
                editor->Send(GetSelectionNCaretVirtualSpace, 0) == 3,
            "a tagged line paste keeps the virtual stream caret on its original blank row");
    editor->Send(Undo);
    Require(Text(editor) == "a\n\nc" && editor->Send(GetSelectionNCaretVirtualSpace, 0) == 3,
            "Undo restores the original virtual caret");
    editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Once));
    editor->Send(SetAdditionalSelectionTyping, 0);
    editor->Send(AddSelection, 0, 0);
    editor->Send(SetMainSelection, 0);
    editor->Send(Paste);
    Require(Text(editor) == "a\nZ\n\nc" && editor->Send(GetSelections) == 1 && editor->Send(GetCurrentPos) == 4 &&
                editor->Send(GetSelectionNCaretVirtualSpace, 0) == 3,
            "main-only line paste preserves the virtual column without restoring filtered carets");
    editor->Send(SetMultiPaste, pasteMode);
    editor->Send(SetAdditionalSelectionTyping, additional);
    editor->Send(SetMultipleSelection, multiple);
    editor->Send(SetVirtualSpaceOptions, virtualOptions);
    for (const bool reverse : {false, true}) {
        Reset(editor, "a\nb\nc", 0);
        editor->Send(SetRectangularSelectionAnchor, reverse ? 4 : 0);
        editor->Send(SetRectangularSelectionCaret, reverse ? 0 : 4);
        editor->Send(Paste);
        const auto checkStarts = [&] {
            Require(Text(editor) == (reverse ? "Z\na\nb\nc" : "a\nb\nZ\nc"),
                    "a tagged line is pasted above the main row at column zero");
            Require(editor->Send(GetSelections) == 3 && editor->Send(GetSelectionEmpty) &&
                        editor->Send(GetSelectionNCaret, 0) == (reverse ? 6 : 0) &&
                        editor->Send(GetSelectionNCaret, 1) == (reverse ? 4 : 2) &&
                        editor->Send(GetSelectionNCaret, 2) == (reverse ? 2 : 6),
                    "a line paste at column zero keeps the carets at all three original line starts");
        };
        checkStarts();
        editor->Send(Undo);
        Require(Text(editor) == "a\nb\nc" && editor->Send(GetSelections) == 3, "Undo restores the three line starts");
        editor->Send(Redo);
        checkStarts();
    }
    Reset(editor, "   A\n   B\n\nTAIL", 0);
    editor->Send(SetRectangularSelectionAnchor, 3);
    editor->Send(SetRectangularSelectionCaret, 10);
    editor->Send(SetRectangularSelectionCaretVirtualSpace, 3);
    Require(editor->Send(GetSelectionEmpty), "column ends at a virtual caret on the empty row");
    editor->Send(Paste);
    const auto checkVirtual = [&] {
        Require(Text(editor) == "   A\n   B\nZ\n\nTAIL" && editor->Send(GetSelections) == 3 &&
                    editor->Send(GetSelectionNCaret, 2) == 12 && editor->Send(GetSelectionNCaretVirtualSpace, 2) == 3,
                "pasting above the empty row retains the main caret's virtual column");
    };
    checkVirtual();
    editor->Send(Undo);
    editor->Send(Redo);
    checkVirtual();
}
void NativeClipboardKeys(EditorFrame* frame) {
    auto* editor = frame->Editor();
    editor->SetFocus();
    wxYield();
#ifdef __WXGTK__
    wxString focusFile;
    Require(wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &focusFile), "native keys require private display");
    {
        wxFFile file(focusFile, "wb");
        file.Write("focus:" + frame->GetTitle());
    }
    TestClock::StopWatch focusWait;
    while (focusWait.Time() < 3000) {
        wxString pending;
        {
            wxFFile file(focusFile, "rb");
            file.ReadAll(&pending);
        }
        if (pending.empty()) break;
        wxYield();
        wxMilliSleep(10);
    }
#endif
    Reset(editor, "abc tail", 0);
    editor->Send(Message::SetSel, 0, 3);
    NativeKey(editor, WXK_INSERT, "ctrl+Insert", true);
    Require(wxTheClipboard->Open(), "open native clipboard after Ctrl+Insert");
    wxTextDataObject copied;
    const bool copiedText = wxTheClipboard->GetData(copied);
    wxTheClipboard->Close();
    Require(copiedText && copied.GetText() == "abc" && !editor->Send(Message::CanUndo),
            "Ctrl+Insert copies the selection without editing history");
    NativeKey(editor, WXK_DELETE, "shift+Delete", false, true);
    Require(Text(editor) == " tail", "Shift+Delete cuts selected text");
    NativeKey(editor, WXK_INSERT, "shift+Insert", false, true);
    Require(Text(editor) == "abc tail", "Shift+Insert pastes the original clipboard text once");
    Key(editor, 'Z', true);
    Require(Text(editor) == " tail", "one paste key has one undo action");
    Key(editor, 'Z', true);
    Require(Text(editor) == "abc tail" && !editor->Send(Message::CanUndo), "one cut key has one undo action");
    Reset(editor, "first\n\nlast", 6);
    editor->SelectLines();
    Require(editor->CopyAdd(), "an empty selected line is a valid Copy Add no-op");
    Require(wxTheClipboard->Open(), "open clipboard after Copy Add");
    wxTextDataObject appended;
    const bool retained = wxTheClipboard->GetData(appended);
    wxTheClipboard->Close();
    Require(retained && appended.GetText() == "abc" && !editor->Send(Message::CanUndo),
            "Copy Add on an empty line selection must not append the entire document");
    Reset(editor, "line\r\nnext", 2);
    NativeKey(editor, 'D', "ctrl+d", true);
    Require(Text(editor) == "line\r\nline\r\nnext", "native Ctrl+D dispatches original command once");
    NativeKey(editor, 'Z', "ctrl+z", true);
    Require(Text(editor) == "line\r\nnext" && !editor->Send(Message::CanUndo),
            "native overlapping accelerator creates only one history action");
    editor->Send(Message::SetSel, 0, 4);
    NativeKey(editor, 'C', "ctrl+shift+c", true, true);
    editor->Send(Message::GotoPos, editor->Send(Message::GetLength));
    NativeKey(editor, WXK_INSERT, "shift+Insert", false, true);
    Require(Text(editor) == "line\r\nline\r\nnext",
            "Ctrl+Shift+C preserves line-paste meaning at the destination line start");
    Reset(editor, "first\r\nsecond", 2);
    NativeKey(editor, 'X', "ctrl+shift+x", true, true);
    Require(Text(editor) == "second", "Ctrl+Shift+X cuts a whole original line");
    editor->Send(Message::SetEOLMode, std::to_underlying(Scintilla::EndOfLine::CrLf));
    for (const auto command : {Message::Cut, Message::CutAllowLine, Message::LineCut}) {
        Reset(editor, "a\rB\n\nq", 2);
        editor->SelectLines();
        if (command == Message::Cut)
            editor->Cut();
        else if (command == Message::LineCut)
            editor->CutLine();
        else
            editor->Send(command);
        Require(Text(editor) == "a\r\n\nq" && editor->Send(Message::GetCurrentPos) == 3,
                "cutting a selected line preserves the following blank row and leaves the caret outside CRLF");
        editor->Send(Message::Undo);
        Require(Text(editor) == "a\rB\n\nq" && !editor->Send(Message::CanUndo) &&
                    editor->Send(Message::GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Lines),
                "one Undo restores the cut line selection");
        editor->Send(Message::Redo);
        Require(Text(editor) == "a\r\n\nq" && editor->Send(Message::GetCurrentPos) == 3,
                "Redo restores the cut and the caret");
        editor->Send(Message::Paste);
        Require(Text(editor) == "a\r\nB\r\n\nq", "cut publishes the entire line with its separator");
    }
    for (const bool reverse : {false, true}) {
        using enum Scintilla::Message;
        Reset(editor, "a\rb\nc\nTAIL", 0);
        editor->Send(SetRectangularSelectionAnchor, reverse ? 5 : 0);
        editor->Send(SetRectangularSelectionCaret, reverse ? 0 : 5);
        editor->Cut();
        Require(Text(editor) == "\r\n\n\nTAIL" && editor->Send(GetSelections) == 3,
                "cutting a column keeps all three rows across mixed endings");
        // GTK's rectangle marker adds LF + NUL to the native target.
        Require(EditorClipboard::ReadPlainText(*editor) == "a\r\nb\r\nc", "cut publishes just the original column");
        editor->Send(Undo);
        Require(Text(editor) == "a\rb\nc\nTAIL" && !editor->Send(CanUndo) && editor->Send(SelectionIsRectangle) &&
                    editor->Send(GetRectangularSelectionAnchor) == (reverse ? 5 : 0),
                "Undo restores the original rectangle and mixed endings");
        editor->Send(Redo);
        Require(Text(editor) == "\r\n\n\nTAIL" && editor->Send(GetSelections) == 3,
                "Redo keeps all three column carets");
    }
    const auto mode = editor->Send(Message::GetEOLMode);
    editor->Send(Message::SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    ColumnPasteOverOnlyRow(editor);
    PlainTextOverColumnRow(editor);
    ColumnReplacementHistory(editor);
    PasteAtColumnCarets(editor);
    ColumnInputAcrossTabs(editor);
    PasteLineAtColumnStart(editor);
    editor->Send(Message::SetEOLMode, mode);
    std::puts("PASS: native clipboard alternatives, line accelerators and single dispatch");
}
void VirtualRangeReplacement(EditorControl* editor) {
    using enum Scintilla::Message;
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    for (const bool swap : {true, false}) {
        Reset(editor, "a\r\ntail", 1);
        editor->Send(SetSelectionNAnchorVirtualSpace, 0, 2);
        editor->Send(SetSelectionNCaretVirtualSpace, 0, 2);
        if (swap) {
            editor->Send(AddSelection, 6, 4);
            editor->Send(SetMainSelection, 0);
            editor->Send(CopyText, 3, reinterpret_cast<intptr_t>("中"));
            editor->SwapClipboard();
        } else {
            editor->Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("中"));
        }
        const auto check = [&] {
            Require(Text(editor) == (swap ? "a中\r\ntl" : "a中\r\ntail") &&
                        editor->Send(GetSelectionStart) == (swap ? 1 : 4) && editor->Send(GetSelectionEnd) == 4,
                    "a physical replacement at a virtual caret leaves the following CRLF untouched");
        };
        check();
        editor->Send(Undo);
        Require(Text(editor) == "a\r\ntail" && !editor->Send(CanUndo) &&
                    editor->Send(GetSelectionNCaretVirtualSpace, 0) == 2 &&
                    editor->Send(GetSelections) == (swap ? 2 : 1),
                "Undo restores virtual space and the secondary selection before replacement");
        editor->Send(Redo);
        check();
    }
    editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
    for (const bool reverse : {false, true}) {
        for (const auto command : {Paste, ReplaceSel, ReplaceRectangular, FormFeed, Null}) {
            Reset(editor, "abc\nend", 3);
            const auto anchor = reverse ? 5 : 2;
            const auto caret = reverse ? 2 : 5;
            editor->Send(SetSelectionNAnchorVirtualSpace, 0, anchor);
            editor->Send(SetSelectionNCaretVirtualSpace, 0, caret);
            Require(!editor->Send(GetSelectionEmpty), "the selected columns are entirely in virtual space");
            if (command == Null) {
                wxKeyEvent event(wxEVT_CHAR);
                event.m_keyCode = event.m_uniChar = 'X';
                event.SetEventObject(editor);
                editor->GetEventHandler()->ProcessEvent(event);
            } else if (command == Paste || command == FormFeed) {
                editor->Send(command);
            } else {
                editor->Send(command, 1, reinterpret_cast<intptr_t>("X"));
            }
            const auto after = command == ReplaceSel ? "abcX\nend"
                               : command == FormFeed ? "abc  \f\nend"
                                                     : "abc  X\nend";
            Require(editor->Send(CanUndo) && Text(editor) == after, "the virtual range receives text");
            if (command == ReplaceSel)
                Require(editor->Send(GetCurrentPos) == 4 && editor->Send(GetAnchor) == 4,
                        "ReplaceSel stops immediately after the inserted byte");
            editor->Send(Undo);
            Require(Text(editor) == "abc\nend" && !editor->Send(CanUndo) && editor->Send(GetAnchor) == 3 &&
                        editor->Send(GetCurrentPos) == 3 &&
                        editor->Send(GetSelectionNAnchorVirtualSpace, 0) == anchor &&
                        editor->Send(GetSelectionNCaretVirtualSpace, 0) == caret,
                    "Undo retains both ends of a virtual selection");
            editor->Send(Redo);
            Require(Text(editor) == after && !editor->Send(CanRedo), "Redo repeats the virtual replacement");
            if (command == ReplaceSel)
                Require(editor->Send(GetCurrentPos) == 4 && editor->Send(GetAnchor) == 4,
                        "Redo keeps the insertion caret before LF");
        }
    }
}
void DirectTextInsertion(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto lexer = editor->Send(GetLexer);
    editor->Send(SetLexer, SCLEX_CONTAINER);
    for (const bool styled : {false, true}) {
        for (const int anchor : {0, 1, 4}) {
            const bool virtualCaret = anchor == 1;
            Reset(editor, "a\nend", 1);
            if (virtualCaret) {
                editor->Send(SetSelectionNAnchorVirtualSpace, 0, 1);
                editor->Send(SetSelectionNCaretVirtualSpace, 0, 1);
            } else {
                editor->Send(SetSel, anchor, 1);
            }
            if (styled) {
                // Notepad4 stores parallel style and text buffers, separated by NUL.
                constexpr char data[] = {5, 6, 0, 'X', 'Y', 0};
                editor->Send(AddStyledText, 4, reinterpret_cast<intptr_t>(data));
                Require(editor->Send(GetStyleIndexAt, 1) == 5 && editor->Send(GetStyleIndexAt, 2) == 6 &&
                            editor->Send(GetStyleIndexAt, 3) == 0,
                        "AddStyledText styles the inserted bytes without reaching into the next line");
            } else {
                editor->Send(AddText, 2, reinterpret_cast<intptr_t>("XY"));
            }
            const auto check = [&] {
                Require(Text(editor) == "aXY\nend" && editor->Send(GetCurrentPos) == 3 && editor->Send(GetAnchor) == 3,
                        "adding text advances the original caret just once");
            };
            check();
            editor->Send(Undo);
            Require(Text(editor) == "a\nend" && !editor->Send(CanUndo) && editor->Send(GetCurrentPos) == 1 &&
                        editor->Send(GetAnchor) == anchor &&
                        editor->Send(GetSelectionNCaretVirtualSpace, 0) == (virtualCaret ? 1 : 0),
                    "Undo restores the original directed range or virtual caret");
            editor->Send(Redo);
            check();
        }
    }
    editor->Send(SetLexer, lexer);
}
void VirtualTyping(EditorControl* editor) {
    using enum Scintilla::Message;
    constexpr int protectedStyle = 60;
    const auto lexer = editor->Send(GetLexer);
    const auto tabs = editor->Send(GetUseTabs);
    const auto width = editor->Send(GetTabWidth);
    const auto tabIndents = editor->Send(GetTabIndents);
    const auto options = editor->Send(GetVirtualSpaceOptions);
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    VirtualRangeReplacement(editor);
    DirectTextInsertion(editor);
    for (const auto command : {NewLine, DelWordLeft, DelLineLeft}) {
        Reset(editor, "ab cd\nend", 5);
        editor->Send(SetSelectionNAnchorVirtualSpace, 0, 3);
        editor->Send(SetSelectionNCaretVirtualSpace, 0, 3);
        editor->Send(command);
        const auto after = Text(editor);
        const auto caret = editor->Send(GetCurrentPos);
        Require(after != "ab cd\nend", "the edit changes the first line");
        editor->Send(Undo);
        Require(Text(editor) == "ab cd\nend" && !editor->Send(CanUndo) && editor->Send(GetAnchor) == 5 &&
                    editor->Send(GetCurrentPos) == 5 && editor->Send(GetSelectionNAnchorVirtualSpace, 0) == 3 &&
                    editor->Send(GetSelectionNCaretVirtualSpace, 0) == 3,
                "Undo restores virtual space before Enter and leftward deletion");
        editor->Send(Redo);
        Require(Text(editor) == after && editor->Send(GetCurrentPos) == caret && !editor->Send(CanRedo),
                "Redo restores the completed edit and caret");
    }
    editor->Send(SetLexer, SCLEX_CONTAINER);
    editor->Send(StyleSetChangeable, protectedStyle, 0);
    editor->Send(TextHeight);
    editor->Send(SetUseTabs, 1);
    editor->Send(SetTabWidth, 4);
    editor->Send(SetTabIndents, 0);
    for (const auto command : {Null, Paste, ReplaceRectangular, Tab}) {
        Reset(editor, "a\r  \nb", 4);
        editor->Send(SetSelectionNAnchorVirtualSpace, 0, 3);
        editor->Send(SetSelectionNCaretVirtualSpace, 0, 3);
        const auto marker = editor->Send(MarkerAdd, 1, 0);
        if (command == Null) {
            wxKeyEvent event(wxEVT_CHAR);
            event.m_keyCode = event.m_uniChar = 'X';
            event.SetEventObject(editor);
            editor->GetEventHandler()->ProcessEvent(event);
        } else if (command == Paste) {
            editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
            editor->Send(Paste);
        } else if (command == Tab) {
            editor->Send(Tab);
        } else {
            editor->Send(ReplaceRectangular, 1, reinterpret_cast<intptr_t>("X"));
        }
        const auto check = [&] {
            Require(Text(editor) == (command == Tab ? "a\r\t \t\nb" : "a\r\t X\nb") &&
                        editor->Send(GetCurrentPos) == (command == ReplaceRectangular ? 4 : 5),
                    "virtual insertion realizes the tab and space on the selected row");
            Require(editor->Send(MarkerLineFromHandle, marker) == 1,
                    "materializing virtual indentation keeps the bookmark on its row");
        };
        check();
        editor->Send(Undo);
        Require(Text(editor) == "a\r  \nb" && editor->Send(MarkerLineFromHandle, marker) == 1 &&
                    editor->Send(GetSelectionNCaretVirtualSpace, 0) == 3 && !editor->Send(CanUndo),
                "Undo restores virtual space and the original mixed-ending row");
        editor->Send(Redo);
        check();
        editor->Send(MarkerDeleteHandle, marker);
    }
    editor->Send(SetTabIndents, tabIndents);
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::RectangularSelection));
    for (const auto command : {Paste, ReplaceRectangular}) {
        Reset(editor, "a\r   \nb", 5);
        editor->Send(SetRectangularSelectionAnchor, 5);
        editor->Send(SetRectangularSelectionCaret, 5);
        editor->Send(SetRectangularSelectionAnchorVirtualSpace, 1);
        editor->Send(SetRectangularSelectionCaretVirtualSpace, 1);
        Require(editor->Send(GetSelectionEmpty) && editor->Send(GetSelectionNCaretVirtualSpace, 0) == 1,
                "the column starts one space past the indentation");
        if (command == Paste) {
            editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
            editor->Send(Paste);
        } else {
            editor->Send(ReplaceRectangular, 1, reinterpret_cast<intptr_t>("X"));
        }
        Require(Text(editor) == "a\r\tX\nb", "column paste follows the shortened blank prefix");
        editor->Send(Undo);
        Require(Text(editor) == "a\r   \nb" && editor->Send(SelectionIsRectangle) && !editor->Send(CanUndo),
                "one Undo restores the original virtual column and spaces");
    }
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    for (const bool reverse : {false, true}) {
        Reset(editor, "   \nend", 3);
        editor->Send(SetSelectionNAnchorVirtualSpace, 0, reverse ? 3 : 1);
        editor->Send(SetSelectionNCaretVirtualSpace, 0, reverse ? 1 : 3);
        editor->Send(ReplaceRectangular, 3, reinterpret_cast<intptr_t>("中"));
        const auto check = [&] {
            Require(Text(editor) == "\t中\nend" && editor->Send(GetCurrentPos) == 1 && editor->Send(GetAnchor) == 1 &&
                        !editor->Send(GetSelectionNCaretVirtualSpace, 0) &&
                        !editor->Send(GetSelectionNAnchorVirtualSpace, 0),
                    "the rectangle origin follows the tab realized from a virtual selection");
        };
        check();
        editor->Send(Undo);
        Require(Text(editor) == "   \nend" && !editor->Send(CanUndo) &&
                    editor->Send(GetSelectionNAnchorVirtualSpace, 0) == (reverse ? 3 : 1) &&
                    editor->Send(GetSelectionNCaretVirtualSpace, 0) == (reverse ? 1 : 3),
                "Undo restores the indentation and directed virtual selection before a rectangle");
        editor->Send(Redo);
        check();
    }
    for (const bool protect : {true, false}) {
        Reset(editor, "  \nnext", 2);
        editor->Send(SetSavePoint);
        editor->Send(SetSelectionNAnchorVirtualSpace, 0, 3);
        editor->Send(SetSelectionNCaretVirtualSpace, 0, 3);
        if (protect) {
            editor->Send(StartStyling, 1);
            editor->Send(SetStyling, 1, protectedStyle);
            editor->Send(DeleteBack);
            Require(editor->Send(GetSelectionNCaretVirtualSpace, 0) == 2 &&
                        editor->Send(GetSelectionNAnchorVirtualSpace, 0) == 2 && !editor->Send(CanUndo),
                    "virtual Backspace retreats one column beyond protected text");
            editor->Send(SetSelectionNAnchorVirtualSpace, 0, 3);
            editor->Send(SetSelectionNCaretVirtualSpace, 0, 3);
        }
        wxKeyEvent event(wxEVT_CHAR);
        event.m_keyCode = event.m_uniChar = 'X';
        event.SetEventObject(editor);
        editor->GetEventHandler()->ProcessEvent(event);
        const auto after = protect ? "     X\nnext" : "\t X\nnext";
        Require(Text(editor) == after && (!protect || editor->Send(GetStyleIndexAt, 1) == protectedStyle),
                "typing beyond a blank row preserves protected indentation");
        editor->Send(Undo);
        Require(Text(editor) == "  \nnext" && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                    editor->Send(GetSelectionNCaretVirtualSpace, 0) == 3,
                "one Undo removes both the typed character and virtual padding");
        editor->Send(Redo);
        Require(Text(editor) == after && editor->Send(GetCurrentPos) == (protect ? 6 : 3),
                "Redo places the caret after the typed character");
    }
    for (const bool literal : {false, true}) {
        Reset(editor, "  \nnext", 2);
        editor->Send(SetUseTabs, literal);
        editor->Send(SetSelectionNAnchorVirtualSpace, 0, 3);
        editor->Send(SetSelectionNCaretVirtualSpace, 0, 3);
        editor->Send(StartStyling, 1);
        editor->Send(SetStyling, 1, protectedStyle);
        editor->Send(SetTabIndents, 1);
        editor->Send(Tab);
        Require(Text(editor) == "  \nnext" && !editor->Send(CanUndo),
                "Tab cannot reindent protected spaces on a short blank row");
        editor->Send(SetTabIndents, 0);
        editor->Send(Tab);
        Require(Text(editor) == (literal ? "     \t\nnext" : "        \nnext") &&
                    editor->Send(GetStyleIndexAt, 1) == protectedStyle,
                "inline Tab may append padding after a protected blank prefix");
        editor->Send(Undo);
        Require(Text(editor) == "  \nnext" && editor->Send(GetSelectionNCaretVirtualSpace, 0) == 3 &&
                    !editor->Send(CanUndo),
                "Undo removes only the tab and virtual padding");
    }
    Reset(editor, "     !\n  \n     !", 0);
    editor->Send(SetVirtualSpaceOptions, options);
    editor->Send(SetUseTabs, 0);
    editor->Send(SetRectangularSelectionAnchor, 5);
    editor->Send(SetRectangularSelectionCaret, 15);
    editor->Send(StartStyling, 8);
    editor->Send(SetStyling, 1, protectedStyle);
    const auto virtualColumn = editor->Send(GetSelectionNCaretVirtualSpace, 1);
    Require(virtualColumn > 0, "the short protected row starts in virtual space");
    editor->Send(Tab);
    Require(Text(editor) == "        !\n        \n        !" && editor->Send(GetStyleIndexAt, 11) == protectedStyle,
            "a protected short row does not block safe column padding on any row");
    editor->Send(Undo);
    Require(Text(editor) == "     !\n  \n     !" && editor->Send(GetSelectionNCaretVirtualSpace, 1) == virtualColumn &&
                !editor->Send(CanUndo),
            "Undo restores the short protected row in the rectangle");
    editor->Send(SetTabIndents, tabIndents);
    editor->Send(SetTabWidth, width);
    editor->Send(SetUseTabs, tabs);
    editor->Send(StyleSetChangeable, protectedStyle, 1);
    editor->Send(SetLexer, lexer);
}
void PopupDocumentChanges(EditorControl* editor) {
    using enum Scintilla::Message;
    for (const auto command : {SetText, ClearAll}) {
        Reset(editor, "al", 2);
        editor->Send(CallTipShow, 2, reinterpret_cast<intptr_t>("alpha()"));
        Require(editor->Send(CallTipActive), "open a call tip on the previous document");
        editor->Send(SetReadOnly, 1);
        editor->Send(command, 0, reinterpret_cast<intptr_t>("other"));
        Require(editor->Send(CallTipActive) && Text(editor) == "al", "a rejected replacement keeps the call tip");
        editor->Send(SetReadOnly, 0);
        editor->Send(command, 0, reinterpret_cast<intptr_t>("other"));
        Require(!editor->Send(CallTipActive), "a document replacement dismisses the previous call tip");
    }
    Reset(editor, "al", 2);
    const auto original = editor->Send(GetDocPointer);
    editor->Send(AddRefDocument, 0, original);
    const auto document = editor->Send(CreateDocument);
    Require(document != 0, "create the replacement editor document");
    editor->Send(CallTipShow, 2, reinterpret_cast<intptr_t>("alpha()"));
    editor->Send(SetDocPointer, 0, document);
    editor->Send(ReleaseDocument, 0, document);
    const bool dismissed = !editor->Send(CallTipActive);
    editor->Send(SetDocPointer, 0, original);
    editor->Send(ReleaseDocument, 0, original);
    Require(dismissed && Text(editor) == "al", "reattaching a document never carries over a stale call tip");
}
void PartialCharacterEdits(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto eol = editor->Send(GetEOLMode);
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    for (const bool completion : {true, false}) {
        Reset(editor, "al", 2);
        if (completion)
            editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha alpine"));
        else
            editor->Send(CallTipShow, 2, reinterpret_cast<intptr_t>("alpha()"));
        const auto active = completion ? AutoCActive : CallTipActive;
        Require(editor->Send(active), "open a popup before FormFeed");
        editor->Send(FormFeed);
        Require(!editor->Send(active) && Text(editor) == "al\f", "FormFeed dismisses the popup before typing");
    }
    for (const std::string unit : {"é", "中", "😀", "\r\n"}) {
        const auto before = "a" + unit + "b";
        const auto end = static_cast<intptr_t>(unit.size() + 1);
        for (intptr_t pos = 2; pos < end; ++pos) {
            for (const auto command : {DeleteBack, DeleteBackNotLine}) {
                for (const auto edge : {pos, end}) {
                    Reset(editor, before.c_str(), 0);
                    editor->Send(SetSel, edge, pos);
                    editor->Send(AutoCShow, 0, reinterpret_cast<intptr_t>("alpha alpine"));
                    Require(editor->Send(AutoCActive) && editor->Send(GetCurrentPos) == pos,
                            "completion opens with a split byte caret");
                    editor->Send(command);
                    editor->Send(AutoCCancel);
                    if (edge == pos && unit == "\r\n" && command == DeleteBackNotLine) {
                        Require(Text(editor) == before && !editor->Send(CanUndo),
                                "completion Backspace without line joining preserves CRLF");
                        continue;
                    }
                    Require(Text(editor) == "ab", "completion Backspace deletes a complete character");
                    editor->Send(Undo);
                    Require(Text(editor) == before && !editor->Send(CanUndo) && editor->Send(GetAnchor) == edge &&
                                editor->Send(GetCurrentPos) == pos,
                            "Undo restores the split selection before completion Backspace");
                    editor->Send(Redo);
                    Require(Text(editor) == "ab", "Redo repeats completion Backspace");
                }
            }
            Reset(editor, before.c_str(), 0);
            editor->Send(SetSel, pos, pos);
            editor->Send(SetOvertype, 1);
            editor->Send(FormFeed);
            editor->Send(SetOvertype, 0);
            const auto overwritten = unit == "\r\n" ? "a\f\r\nb" : "a\fb";
            Require(Text(editor) == overwritten, "overtype FormFeed must not overwrite the following character");
            editor->Send(Undo);
            Require(Text(editor) == before && !editor->Send(CanUndo) && editor->Send(GetCurrentPos) == pos,
                    "Undo restores the original byte caret before overtyping a form feed");
            editor->Send(Redo);
            Require(Text(editor) == overwritten, "Redo overwrites only the original character");
            for (const auto edge : {intptr_t{1}, pos, end}) {
                for (const auto command : {ReplaceSel, Paste, NewLine, FormFeed, Clear, DeleteBack, Cut}) {
                    const bool empty = edge == pos;
                    const bool removing = command == Clear || command == DeleteBack || command == Cut;
                    if (empty && removing) continue;
                    Reset(editor, before.c_str(), 0);
                    editor->Send(SetSel, pos, edge);
                    if (command == Paste) editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
                    if (command == ReplaceSel)
                        editor->Send(command, 0, reinterpret_cast<intptr_t>("X"));
                    else
                        editor->Send(command);
                    if (command == Cut)
                        Require(EditorClipboard::ReadPlainText(*editor) == unit, "Cut publishes the whole character");
                    const auto inserted = command == NewLine ? "\n" : command == FormFeed ? "\f" : removing ? "" : "X";
                    const auto after = (empty ? "a" + unit : "a") + inserted + "b";
                    Require(Text(editor) == after, "editing from a byte offset cannot split a UTF-8 character or CRLF");
                    editor->Send(Undo);
                    Require(Text(editor) == before && !editor->Send(CanUndo), "one Undo restores the full character");
                    Require(editor->Send(GetAnchor) == pos && editor->Send(GetCurrentPos) == edge,
                            "Undo restores the original byte selection before character alignment");
                    editor->Send(Redo);
                    Require(Text(editor) == after, "Redo uses the same complete character boundaries");
                }
            }
        }
    }
    editor->Send(SetEOLMode, eol);
}
void SharedVirtualColumns(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto tabs = editor->Send(GetUseTabs);
    const auto width = editor->Send(GetTabWidth);
    editor->Send(SetTabWidth, 4);
    for (const bool paste : {true, false}) {
        const auto insert = [&] {
            if (paste) {
                editor->Send(Paste);
            } else {
                wxKeyEvent event(wxEVT_CHAR);
                event.m_keyCode = event.m_uniChar = 'X';
                event.SetEventObject(editor);
                editor->GetEventHandler()->ProcessEvent(event);
            }
        };
        editor->Send(SetUseTabs, 1);
        Reset(editor, "a\r  \nb\r   \nc", 4);
        editor->Send(AddSelection, 10, 10);
        for (int i = 0; i < 2; ++i) {
            editor->Send(SetSelectionNAnchorVirtualSpace, i, 2);
            editor->Send(SetSelectionNCaretVirtualSpace, i, 2);
        }
        const auto first = editor->Send(MarkerAdd, 1, 0);
        const auto last = editor->Send(MarkerAdd, 3, 0);
        const auto checkRows = [&] {
            Require(Text(editor) == "a\r\tX\nb\r\t X\nc" && editor->Send(GetSelectionNCaret, 0) == 4 &&
                        editor->Send(GetSelectionNCaret, 1) == 10 && editor->Send(MarkerLineFromHandle, first) == 1 &&
                        editor->Send(MarkerLineFromHandle, last) == 3,
                    "virtual insertions follow both rewritten prefixes without moving either bookmark");
        };
        insert();
        checkRows();
        editor->Send(Undo);
        Require(Text(editor) == "a\r  \nb\r   \nc" && !editor->Send(CanUndo) &&
                    editor->Send(GetSelectionNCaretVirtualSpace, 0) == 2 &&
                    editor->Send(GetSelectionNCaretVirtualSpace, 1) == 2,
                "one Undo restores both virtual carets and their original spaces");
        editor->Send(Redo);
        checkRows();
        editor->Send(MarkerDeleteHandle, first);
        editor->Send(MarkerDeleteHandle, last);
        for (const bool reverse : {false, true}) {
            for (const int column : {1, 3}) {
                Reset(editor, "a\nend", 1);
                editor->Send(SetSelectionNAnchorVirtualSpace, 0, reverse ? 4 : 1);
                editor->Send(SetSelectionNCaretVirtualSpace, 0, reverse ? 1 : 4);
                editor->Send(AddSelection, 1, 1);
                editor->Send(SetSelectionNAnchorVirtualSpace, 1, column);
                editor->Send(SetSelectionNCaretVirtualSpace, 1, column);
                Require(editor->Send(GetSelections) == 2 && !editor->Send(GetSelectionEmpty),
                        "a caret shares a virtual selection's start or interior");
                insert();
                const auto check = [&] {
                    Require(Text(editor) == "a X\nend" && editor->Send(GetSelections) == 1 &&
                                editor->Send(GetCurrentPos) == 3,
                            "a virtual selection and its covered caret receive one insertion");
                };
                check();
                editor->Send(Undo);
                Require(Text(editor) == "a\nend" && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                            editor->Send(GetSelectionNAnchorVirtualSpace, 0) == (reverse ? 4 : 1) &&
                            editor->Send(GetSelectionNCaretVirtualSpace, 0) == (reverse ? 1 : 4) &&
                            editor->Send(GetSelectionNCaretVirtualSpace, 1) == column &&
                            editor->Send(GetMainSelection) == 1,
                        "Undo restores the directed virtual selection and its covered main caret");
                editor->Send(Redo);
                check();
            }
        }
        for (const bool useTabs : {true, false}) {
            editor->Send(SetUseTabs, useTabs);
            for (const bool physical : {false, true}) {
                Reset(editor, "  \nend", physical ? 1 : 2);
                if (!physical) {
                    editor->Send(SetSelectionNAnchorVirtualSpace, 0, 1);
                    editor->Send(SetSelectionNCaretVirtualSpace, 0, 1);
                }
                editor->Send(AddSelection, 2, 2);
                editor->Send(SetSelectionNAnchorVirtualSpace, 1, 3);
                editor->Send(SetSelectionNCaretVirtualSpace, 1, 3);
                insert();
                const auto check = [&] {
                    Require(Text(editor) == (physical ? " X    X\nend" : "   X  X\nend") &&
                                editor->Send(GetSelectionNCaret, 0) == (physical ? 2 : 4) &&
                                editor->Send(GetSelectionNCaret, 1) == 7,
                            paste ? "Paste preserves both virtual columns on a blank line"
                                  : "typing preserves both virtual columns on a blank line");
                };
                check();
                editor->Send(Undo);
                Require(Text(editor) == "  \nend" && !editor->Send(CanUndo) &&
                            editor->Send(GetSelectionNCaret, 0) == (physical ? 1 : 2) &&
                            editor->Send(GetSelectionNCaretVirtualSpace, 0) == (physical ? 0 : 1) &&
                            editor->Send(GetSelectionNCaretVirtualSpace, 1) == 3,
                        "Undo restores the initial indentation and both carets");
                editor->Send(Redo);
                check();
            }
        }
    }
    editor->Send(SetUseTabs, tabs);
    editor->Send(SetTabWidth, width);
}
void PasteEachMixedRows(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto eol = editor->Send(GetEOLMode);
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    for (const bool multiline : {true, false}) {
        editor->Send(CopyText, multiline ? 3 : 1, reinterpret_cast<intptr_t>(multiline ? "X\nY" : "X"));
        for (const bool reverse : {false, true}) {
            using Mode = Scintilla::SelectionMode;
            for (const auto mode : {Mode::Stream, Mode::Lines, Mode::Rectangle}) {
                constexpr auto original = "a\rb\nc\rd\ne";
                Reset(editor, original, 0);
                const bool rectangle = mode == Mode::Rectangle;
                if (rectangle) {
                    editor->Send(SetRectangularSelectionAnchor, reverse ? 7 : 2);
                    editor->Send(SetRectangularSelectionCaret, reverse ? 2 : 7);
                } else {
                    editor->Send(SetSel, reverse ? 7 : 2, reverse ? 6 : 3);
                    editor->Send(AddSelection, reverse ? 2 : 7, reverse ? 3 : 6);
                    if (mode == Mode::Lines) editor->Send(SetSelectionMode, std::to_underlying(mode));
                }
                const auto first = editor->Send(MarkerAdd, 1, 0);
                const auto third = editor->Send(MarkerAdd, 3, 0);
                const auto expected = multiline ? (rectangle ? "a\rX\nY\nX\nY\rX\nY\ne" : "a\rX\nY\nc\rX\nY\ne")
                                                : (rectangle ? "a\rX\nX\rX\ne" : "a\rX\nc\rX\ne");
                const int firstEnd = multiline ? 5 : 3;
                const int lastEnd = multiline ? (rectangle ? 13 : 11) : 7;
                const auto checkRows = [&] {
                    Require(Text(editor) == expected &&
                                editor->Send(GetSelectionNCaret, 0) == (reverse ? lastEnd : firstEnd) &&
                                editor->Send(GetSelectionNCaret, rectangle ? 2 : 1) == (reverse ? firstEnd : lastEnd),
                            "Paste Each keeps the original row order between CR and LF");
                    Require(editor->Send(MarkerLineFromHandle, first) == (multiline ? 2 : 1) &&
                                editor->Send(MarkerLineFromHandle, third) == (multiline ? (rectangle ? 6 : 5) : 3),
                            "Paste Each leaves both bookmarks on the replaced rows");
                    if (mode == Mode::Lines)
                        Require(editor->Send(GetSelectionMode) == std::to_underlying(Mode::Stream) &&
                                    !editor->Send(GetMoveExtendsSelection),
                                "Paste Each releases the replaced rows and leaves ordinary carets");
                };
                editor->Send(Paste);
                checkRows();
                editor->Send(Undo);
                Require(Text(editor) == original && !editor->Send(CanUndo) &&
                            editor->Send(GetSelectionMode) == std::to_underlying(mode) &&
                            editor->Send(MarkerLineFromHandle, first) == 1 &&
                            editor->Send(MarkerLineFromHandle, third) == 3,
                        "one Undo restores the selections and bookmarks between CR and LF");
                editor->Send(Redo);
                checkRows();
            }
        }
    }
    editor->Send(SetEOLMode, eol);
}
void OverlappingInsertions(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto additional = editor->Send(GetAdditionalSelectionTyping);
    const auto pasteMode = editor->Send(GetMultiPaste);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Each));
    PasteEachMixedRows(editor);
    editor->Send(SetAdditionalSelectionTyping, 0);
    PasteEachMixedRows(editor);
    editor->Send(SetAdditionalSelectionTyping, 1);
    editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
    for (const bool reverse : {false, true}) {
        Reset(editor, "aabb", 0);
        editor->Send(SetSel, reverse ? 4 : 0, 2);
        editor->Send(AddSelection, 2, reverse ? 0 : 4);
        Require(editor->Send(GetSelections) == 2, "prepare two adjacent stream selections");
        editor->Send(Paste);
        const auto check = [&] {
            Require(Text(editor) == "XX" && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetSelectionNCaret, 0) == (reverse ? 2 : 1) &&
                        editor->Send(GetSelectionNCaret, 1) == (reverse ? 1 : 2) && editor->Send(GetMainSelection) == 1,
                    "Paste Each replaces both adjacent ranges in their original order");
        };
        check();
        editor->Send(Undo);
        Require(Text(editor) == "aabb" && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetSelectionNAnchor, 0) == (reverse ? 4 : 0) &&
                    editor->Send(GetSelectionNAnchor, 1) == (reverse ? 0 : 4),
                "one Undo restores the adjacent selections with their original directions");
        editor->Send(Redo);
        check();
    }
    Reset(editor, "abc", 1);
    editor->Send(AddSelection, 2, 2);
    editor->Send(SetSelectionNAnchor, 1, 1);
    editor->Send(SetSelectionNCaret, 1, 1);
    editor->Send(Paste);
    Require(Text(editor) == "aXbc" && editor->Send(GetSelections) == 1,
            "Paste Each still inserts just once at coincident empty carets");
    editor->Send(Undo);
    Require(Text(editor) == "abc" && !editor->Send(CanUndo), "undo the single coincident insertion");
    for (const bool paste : {true, false}) {
        for (const bool selected : {false, true}) {
            Reset(editor, "abc", 1);
            if (selected) editor->Send(SetSel, 2, 1);
            editor->Send(AddSelection, 3, 3);
            editor->Send(AddSelection, 2, 2);
            editor->Send(SetSelectionNAnchor, 2, 1);
            editor->Send(SetSelectionNCaret, 2, 1);
            Require(editor->Send(GetSelections) == 3 && editor->Send(GetMainSelection) == 2,
                    "the main caret coincides with the first of three ranges");
            if (paste) {
                editor->Send(Paste);
            } else {
                wxKeyEvent event(wxEVT_CHAR);
                event.m_keyCode = event.m_uniChar = 'X';
                event.SetEventObject(editor);
                editor->GetEventHandler()->ProcessEvent(event);
            }
            const auto check = [&] {
                Require(Text(editor) == (selected ? "aXcX" : "aXbcX") && editor->Send(GetSelections) == 2 &&
                            editor->Send(GetSelectionNCaret, 0) == 2 &&
                            editor->Send(GetSelectionNCaret, 1) == (selected ? 4 : 5) &&
                            editor->Send(GetMainSelection) == 0,
                        paste ? "paste inserts once per distinct caret" : "typing inserts once per distinct caret");
            };
            check();
            editor->Send(Undo);
            Require(Text(editor) == "abc" && !editor->Send(CanUndo) && editor->Send(GetSelections) == 3 &&
                        editor->Send(GetSelectionNAnchor, 0) == (selected ? 2 : 1) &&
                        editor->Send(GetMainSelection) == 2 && editor->Send(GetSelectionNCaret, 0) == 1 &&
                        editor->Send(GetSelectionNCaret, 1) == 3 && editor->Send(GetSelectionNCaret, 2) == 1,
                    "Undo restores the three original ranges before merging coincident carets");
            editor->Send(Redo);
            check();
        }
    }
    const auto options = editor->Send(GetVirtualSpaceOptions);
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    for (const bool reverse : {false, true}) {
        Reset(editor, "a", 1);
        const int left = reverse ? 1 : 0;
        editor->Send(SetSelectionNAnchorVirtualSpace, 0, reverse ? 2 : 1);
        editor->Send(SetSelectionNCaretVirtualSpace, 0, reverse ? 2 : 1);
        editor->Send(AddSelection, 1, 1);
        editor->Send(SetSelectionNAnchorVirtualSpace, 1, reverse ? 1 : 2);
        editor->Send(SetSelectionNCaretVirtualSpace, 1, reverse ? 1 : 2);
        Require(editor->Send(GetSelections) == 2, "two different virtual columns beyond the same line");
        editor->Send(Paste);
        const auto check = [&] {
            Require(Text(editor) == "a X X" && editor->Send(GetSelectionNCaret, left) == 3 &&
                        editor->Send(GetSelectionNCaret, 1 - left) == 5 && editor->Send(GetMainSelection) == 1,
                    "Paste Each does not consume the next caret's virtual column");
        };
        check();
        editor->Send(Undo);
        Require(Text(editor) == "a" && !editor->Send(CanUndo) &&
                    editor->Send(GetSelectionNCaretVirtualSpace, left) == 1 &&
                    editor->Send(GetSelectionNCaretVirtualSpace, 1 - left) == 2,
                "Undo restores both virtual columns");
        editor->Send(Redo);
        check();
    }
    SharedVirtualColumns(editor);
    editor->Send(SetVirtualSpaceOptions, options);
    for (const bool reverse : {false, true}) {
        Reset(editor, "abc", 0);
        editor->Send(SetSel, reverse ? 2 : 1, reverse ? 1 : 2);
        editor->Send(AddSelection, 2, 2);
        Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1,
                "prepare a main caret immediately after a selected character");
        editor->Send(Paste);
        const auto check = [&] {
            Require(Text(editor) == "aXXc" && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetSelectionNCaret, 0) == 2 && editor->Send(GetSelectionNCaret, 1) == 3 &&
                        editor->Send(GetMainSelection) == 1,
                    "Paste Each keeps the trailing caret after the second insertion");
        };
        check();
        editor->Send(Undo);
        Require(Text(editor) == "abc" && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetSelectionNAnchor, 0) == (reverse ? 2 : 1) &&
                    editor->Send(GetSelectionNCaret, 0) == (reverse ? 1 : 2) && editor->Send(GetCurrentPos) == 2,
                "Undo restores the directed selection and trailing caret");
        editor->Send(Redo);
        check();
    }
    for (const std::string unit : {"é", "中", "😀", "\r\n"}) {
        const auto before = "a" + unit + "b";
        for (const bool caretFirst : {false, true}) {
            for (const bool paste : {false, true}) {
                Reset(editor, before.c_str(), 1);
                if (!caretFirst) editor->Send(SetSel, 3, 2);
                editor->Send(AddSelection, caretFirst ? 2 : 1, caretFirst ? 3 : 1);
                Require(editor->Send(GetSelections) == 2, "a caret before a partial character selection");
                if (paste) {
                    editor->Send(Paste);
                } else {
                    wxKeyEvent event(wxEVT_CHAR);
                    event.m_keyCode = event.m_uniChar = 'X';
                    event.SetEventObject(editor);
                    editor->GetEventHandler()->ProcessEvent(event);
                }
                if (Text(editor) != "aXb")
                    std::println(stderr, "caretFirst={} paste={} got <{}>", caretFirst, paste, Text(editor));
                Require(Text(editor) == "aXb" && editor->Send(GetSelections) == 1,
                        "a caret on the expanded selection start cannot insert a second copy");
                editor->Send(Undo);
                const auto selected = caretFirst ? 1 : 0;
                Require(Text(editor) == before && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                            editor->Send(GetMainSelection) == 1 && editor->Send(GetSelectionNAnchor, selected) == 3 &&
                            editor->Send(GetSelectionNCaret, selected) == 2 &&
                            editor->Send(GetSelectionNCaret, 1 - selected) == 1,
                        "Undo restores the separate caret and reversed partial selection");
                editor->Send(Redo);
                Require(Text(editor) == "aXb" && editor->Send(GetSelections) == 1, "Redo replaces the character once");
            }
        }
    }
    editor->Send(SetMultiPaste, pasteMode);
    editor->Send(SetAdditionalSelectionTyping, additional);
    editor->Send(SetMultipleSelection, multiple);
}
void RectangleRowSeparators(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto convert = editor->Send(GetPasteConvertEndings);
    const auto eol = editor->Send(GetEOLMode);
    constexpr char skipped[] = "\r\n\n中";
    Reset(editor, "a\nb\nc", 0);
    editor->Send(ReplaceRectangular, sizeof(skipped) - 1, reinterpret_cast<intptr_t>(skipped));
    const auto checkOrigin = [&] {
        Require(editor->Send(GetCurrentPos) == 0 && editor->Send(GetAnchor) == 0,
                "leading empty rows do not move the rectangle's insertion origin");
    };
    Require(Text(editor) == "a\nb\n中c", "the first nonempty column row goes on its own line");
    checkOrigin();
    editor->Send(Undo);
    Require(Text(editor) == "a\nb\nc" && !editor->Send(CanUndo), "Undo removes the inserted column row");
    checkOrigin();
    editor->Send(Redo);
    Require(Text(editor) == "a\nb\n中c", "Redo skips the same two rows");
    checkOrigin();
    for (const char* original : {"def\nabc", "Wide\niii", "m\n\ttext"}) {
        const auto replace = [&](const char* rows, int length) {
            Reset(editor, original, 1);
            editor->Send(ReplaceRectangular, length, reinterpret_cast<intptr_t>(rows));
            const auto result = Text(editor);
            editor->Send(Undo);
            Require(Text(editor) == original && !editor->Send(CanUndo), "Undo removes rectangle padding and text");
            editor->Send(Redo);
            Require(Text(editor) == result && editor->Send(GetCurrentPos) == 1, "Redo restores the padded rectangle");
            return result;
        };
        editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::CrLf));
        editor->Send(SetPasteConvertEndings, 0);
        const auto expected = replace("X\nY", 3);
        Require(replace("X\r\nY", 4) == expected, "CRLF pads a rectangle row exactly once like LF");
        editor->Send(SetPasteConvertEndings, 1);
        Require(replace("X\nY", 3) == expected, "paste conversion cannot double the rectangle padding");
        Reset(editor, "X\r\nY", 0);
        editor->Send(SetRectangularSelectionAnchor, 0);
        editor->Send(SetRectangularSelectionCaret, 4);
        editor->Send(Copy);
        Reset(editor, original, 1);
        editor->Send(Paste);
        Require(Text(editor) == expected, "the clipboard rectangle uses the same single padding step");
        editor->Send(Undo);
        Require(Text(editor) == original && !editor->Send(CanUndo), "Undo removes the whole clipboard rectangle");
    }
    Reset(editor, "a", 0);
    editor->Send(ReplaceRectangular, 4, reinterpret_cast<intptr_t>("X\r\nY"));
    Require(Text(editor) == "Xa\r\nY", "extending a rectangle still uses the document's CRLF");
    constexpr char counted[] = "X\0Z\r\r\nY";
    constexpr char expected[] = "X\0Zab\ncd\nYef";
    for (const bool conversion : {false, true}) {
        editor->Send(SetPasteConvertEndings, conversion);
        Reset(editor, "ab\ncd\nef", 0);
        editor->Send(ReplaceRectangular, sizeof(counted) - 1, reinterpret_cast<intptr_t>(counted));
        Require(Text(editor) == std::string_view(expected, sizeof(expected) - 1),
                "counted rectangular input preserves embedded NUL and the empty row between CR and CRLF");
        editor->Send(Undo);
        Require(Text(editor) == "ab\ncd\nef" && !editor->Send(CanUndo), "Undo removes all counted rows");
    }
    editor->Send(SetPasteConvertEndings, convert);
    editor->Send(SetEOLMode, eol);
}
void TypeOnSelectedRows(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    const auto overtype = editor->Send(GetOvertype);
    struct Row {
        const char* before;
        int anchor, caret, virtualColumns;
        char input;
        const char* after;
        int newAnchor, newCaret;
    };
    for (const auto& row : {Row{"abc", 3, 0, 0, 'Q', "Q", 1, 1}, Row{"中", 0, 0, 0, 'Q', "Q", 1, 1},
                            Row{"abc", 3, 0, 0, '(', "(abc)", 4, 1}, Row{"abc", 3, 0, 2, '(', "(abc)", 4, 1},
                            Row{"a\rabc\nb", 5, 2, 2, '(', "a\r(abc)\nb", 6, 3}}) {
        Reset(editor, row.before, row.caret);
        editor->Send(SetOvertype, row.anchor == row.caret);
        editor->Send(SetSel, row.anchor, row.caret);
        editor->Send(SetSelectionNAnchorVirtualSpace, 0, row.virtualColumns);
        const auto line = editor->Send(LineFromPosition, row.caret);
        const auto marker = editor->Send(MarkerAdd, line, 0);
        wxKeyEvent event(wxEVT_CHAR);
        event.m_keyCode = event.m_uniChar = row.input;
        event.SetEventObject(editor);
        editor->GetEventHandler()->ProcessEvent(event);
        const auto check = [&] {
            Require(Text(editor) == row.after && editor->Send(GetCurrentPos) == row.newCaret &&
                        editor->Send(GetAnchor) == row.newAnchor,
                    "typing over a row keeps the expected text and caret");
            Require(editor->Send(MarkerLineFromHandle, marker) == line, "typing over a row keeps its bookmark");
        };
        check();
        editor->Send(Undo);
        Require(Text(editor) == row.before && !editor->Send(CanUndo) &&
                    editor->Send(MarkerLineFromHandle, marker) == line && editor->Send(GetCurrentPos) == row.caret &&
                    editor->Send(GetAnchor) == row.anchor &&
                    editor->Send(GetSelectionNAnchorVirtualSpace, 0) == row.virtualColumns,
                "Undo restores the row and its original selection");
        editor->Send(Redo);
        check();
        editor->Send(MarkerDeleteHandle, marker);
    }
    editor->Send(SetOvertype, overtype);
    editor->Send(SetAdditionalSelectionTyping, 1);
    Reset(editor, "a\rabc\nb", 2);
    editor->Send(SetSel, 5, 2);
    editor->Send(SetSelectionNAnchorVirtualSpace, 0, 2);
    editor->Send(AddSelection, 7, 6);
    const auto middle = editor->Send(MarkerAdd, 1, 0);
    wxKeyEvent opening(wxEVT_CHAR);
    opening.m_keyCode = opening.m_uniChar = '(';
    opening.SetEventObject(editor);
    editor->GetEventHandler()->ProcessEvent(opening);
    Require(Text(editor) == "a\r(abc)\n(b)" && editor->Send(MarkerLineFromHandle, middle) == 1,
            "multiple enclosures wrap only the physical bytes on each row");
    editor->Send(Undo);
    Require(Text(editor) == "a\rabc\nb" && editor->Send(GetSelectionNAnchorVirtualSpace, 0) == 2 &&
                !editor->Send(CanUndo) && editor->Send(MarkerLineFromHandle, middle) == 1,
            "Undo restores the secondary virtual endpoint before enclosure");
    editor->Send(MarkerDeleteHandle, middle);
    for (const bool additional : {false, true}) {
        for (const bool keep : {false, true}) {
            editor->Send(SetAdditionalSelectionTyping, keep);
            Reset(editor, "a\rb\nc", 0);
            editor->Send(SetSel, 3, 2);
            if (additional) {
                editor->Send(AddSelection, 5, 4);
                editor->Send(SetMainSelection, 0);
            }
            editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
            const auto marker = editor->Send(MarkerAdd, 1, 0);
            wxKeyEvent event(wxEVT_CHAR);
            event.m_keyCode = event.m_uniChar = 'Q';
            event.SetEventObject(editor);
            editor->GetEventHandler()->ProcessEvent(event);
            const auto check = [&] {
                Require(Text(editor) == (additional && keep ? "a\rQ\nQ" : "a\rQ\nc") &&
                            editor->Send(GetCurrentPos) == 3 && editor->Send(MarkerLineFromHandle, marker) == 1,
                        "typing on a selected line preserves its bookmark between CR and LF");
                Require(editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Stream) &&
                            !editor->Send(GetMoveExtendsSelection),
                        "typing leaves ordinary carets after replacing the selected lines");
            };
            check();
            editor->Send(Undo);
            Require(Text(editor) == "a\rb\nc" && !editor->Send(CanUndo) &&
                        editor->Send(GetSelections) == (additional ? 2 : 1) &&
                        editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Lines) &&
                        editor->Send(MarkerLineFromHandle, marker) == 1,
                    "Undo restores the selected line and its bookmark before typing");
            editor->Send(Redo);
            check();
        }
    }
    editor->Send(SetAdditionalSelectionTyping, typing);
}
void UndoMainReplacement(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto additional = editor->Send(GetAdditionalSelectionTyping);
    const auto pasteMode = editor->Send(GetMultiPaste);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 0);
    editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Once));
    RectangleRowSeparators(editor);
    TypeOnSelectedRows(editor);
    editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("Q"));
    for (const auto command : {Paste, ReplaceSel, Null}) {
        for (const bool reverse : {false, true}) {
            Reset(editor, "a\rb\nc", 0);
            editor->Send(SetSel, 0, 1);
            editor->Send(AddSelection, reverse ? 2 : 3, reverse ? 3 : 2);
            const auto marker = editor->Send(MarkerAdd, 1, 0);
            if (command == Paste) {
                editor->Send(Paste);
            } else if (command == ReplaceSel) {
                editor->Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("Q"));
            } else {
                wxKeyEvent event(wxEVT_CHAR);
                event.m_keyCode = event.m_uniChar = 'Q';
                event.SetEventObject(editor);
                editor->GetEventHandler()->ProcessEvent(event);
            }
            const auto check = [&] {
                Require(Text(editor) == "a\rQ\nc" && editor->Send(GetSelections) == 1 &&
                            editor->Send(GetCurrentPos) == 3,
                        "a main-only replacement leaves the secondary row untouched");
                Require(editor->Send(MarkerLineFromHandle, marker) == 1,
                        "a discarded selection does not displace the main row's bookmark");
            };
            check();
            editor->Send(Undo);
            Require(Text(editor) == "a\rb\nc" && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetMainSelection) == 1 && editor->Send(GetSelectionNAnchor, 0) == 0 &&
                        editor->Send(GetSelectionNCaret, 0) == 1 && editor->Send(GetAnchor) == (reverse ? 3 : 2) &&
                        editor->Send(GetCurrentPos) == (reverse ? 2 : 3) &&
                        editor->Send(MarkerLineFromHandle, marker) == 1,
                    "Undo restores the discarded range and the directed main row with its bookmark");
            editor->Send(Redo);
            check();
        }
    }
    for (const bool empty : {false, true}) {
        for (const auto command : {Paste, ReplaceSel, ReplaceRectangular}) {
            Reset(editor, "abc\ndef", 1);
            editor->Send(SetSel, empty ? 1 : 2, 1);
            editor->Send(AddSelection, 5, empty ? 5 : 6);
            const auto expected = empty ? "abc\ndQef" : "abc\ndQf";
            if (command == Paste)
                editor->Send(Paste);
            else
                editor->Send(command, 1, reinterpret_cast<intptr_t>("Q"));
            Require(Text(editor) == expected && editor->Send(GetSelections) == 1,
                    "main-only replacement leaves the other row intact");
            editor->Send(Undo);
            Require(
                Text(editor) == "abc\ndef" && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetMainSelection) == 1 && editor->Send(GetSelectionNAnchor, 0) == (empty ? 1 : 2) &&
                    editor->Send(GetSelectionNCaret, 0) == 1 &&
                    editor->Send(GetSelectionNAnchor, 1) == (empty ? 5 : 6) && editor->Send(GetSelectionNCaret, 1) == 5,
                "Undo restores all original ranges and their direction before selection filtering");
            editor->Send(Redo);
            Require(Text(editor) == expected && !editor->Send(CanRedo) && editor->Send(GetSelections) == 1,
                    "Redo restores only the main insertion");
        }
    }
    Reset(editor, "X\nY", 0);
    editor->Send(SetRectangularSelectionAnchor, 0);
    editor->Send(SetRectangularSelectionCaret, 3);
    editor->Send(Copy);
    enum class Ranges { Single, Filtered, Retained };
    for (const auto ranges : {Ranges::Single, Ranges::Filtered, Ranges::Retained}) {
        const bool retained = ranges == Ranges::Retained;
        editor->Send(SetAdditionalSelectionTyping, retained);
        for (const bool direct : {true, false}) {
            // ClearSelection removes the first LF only for a single retained row.
            const auto before = retained ? "abc\rb\ncd" : "abc\rb\n\ncd";
            Reset(editor, before, 0);
            if (ranges == Ranges::Single)
                editor->Send(SetSel, 5, 4);
            else {
                editor->Send(SetSel, 0, 1);
                editor->Send(AddSelection, 4, 5);
            }
            editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
            if (direct)
                editor->Send(ReplaceRectangular, 3, reinterpret_cast<intptr_t>("X\nY"));
            else
                editor->Send(Paste);
            const auto check = [&] {
                Require(Text(editor) == (retained ? "bc\rX\nYcd" : "abc\rX\nYcd") &&
                            editor->Send(GetCurrentPos) == (retained ? 3 : 4) && editor->Send(GetSelections) == 1,
                        "rectangular input uses the surviving blank row after a line-mode deletion");
            };
            check();
            editor->Send(Undo);
            Require(Text(editor) == before && !editor->Send(CanUndo) &&
                        editor->Send(GetSelections) == (ranges == Ranges::Single ? 1 : 2) &&
                        editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Lines),
                    "Undo restores the line-mode ranges and both original separators");
            editor->Send(Redo);
            check();
        }
    }
    editor->Send(SetAdditionalSelectionTyping, 0);
    for (const auto mode : {Scintilla::MultiPaste::Once, Scintilla::MultiPaste::Each}) {
        editor->Send(SetMultiPaste, std::to_underlying(mode));
        for (const bool direct : {true, false}) {
            if (!direct && mode == Scintilla::MultiPaste::Each) continue;
            Reset(editor, "abc\rb\ncd", 0);
            editor->Send(SetSel, 0, 1);
            editor->Send(AddSelection, 4, 5);
            const auto marker = editor->Send(MarkerAdd, 1, 0);
            if (direct)
                editor->Send(ReplaceRectangular, 3, reinterpret_cast<intptr_t>("X\nY"));
            else
                editor->Send(Paste);
            const auto check = [&] {
                Require(Text(editor) == "abc\rX\nYcd" && editor->Send(GetCurrentPos) == 4 &&
                            editor->Send(GetSelections) == 1 && editor->Send(MarkerLineFromHandle, marker) == 1,
                        "main-only rectangular input keeps the insertion column across mixed line endings");
            };
            check();
            editor->Send(Undo);
            Require(Text(editor) == "abc\rb\ncd" && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetSelectionNAnchor, 0) == 0 && editor->Send(GetSelectionNCaret, 0) == 1 &&
                        editor->Send(GetAnchor) == 5 && editor->Send(GetCurrentPos) == 4 &&
                        editor->Send(MarkerLineFromHandle, marker) == 1,
                    "Undo restores both stream ranges before the rectangular replacement");
            editor->Send(Redo);
            check();
        }
    }
    editor->Send(SetAdditionalSelectionTyping, 1);
    editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Each));
    for (const bool direct : {false, true}) {
        struct Row {
            const char* original;
            int secondaryStart;
            int secondaryEnd;
            int mainStart;
            int mainEnd;
            const char* expected;
            int origin;
        };
        for (const auto& row : {
                 Row{"abc\rb\ncd", 0, 1, 4, 5, "bc\rX\nYcd", 3},
                 Row{"text\nabc\rb\ncd", 0, 5, 9, 10, "abc\rX\nYcd", 4},
                 Row{"abc\rbz\ncd", 4, 5, 5, 6, "abc\rX\nYcd", 4},
                 Row{"abc\rbz\ncd", 5, 6, 4, 5, "abc\rX\nYcd", 4},
                 Row{"abc\rb\ncd", 4, 5, 5, 5, "abc\rX\nYcd", 4},
                 Row{"abc\rb\ncd", 4, 5, 4, 4, "abc\rX\nYcd", 4},
                 Row{"abc\rbz\ncd", 4, 6, 5, 5, "abc\rX\nYcd", 4},
                 Row{"abc\nabc\rb\ncd", 8, 9, 1, 1, "aXbc\naYbc\r\ncd", 1},
             }) {
            Reset(editor, row.original, 0);
            editor->Send(SetSel, row.secondaryStart, row.secondaryEnd);
            if (row.mainStart == row.mainEnd && row.mainStart < row.secondaryEnd) {
                // Set the caret separately so AddSelection does not trim the existing range.
                editor->Send(AddSelection, 0, 0);
                editor->Send(SetSelectionNAnchor, 1, row.mainStart);
                editor->Send(SetSelectionNCaret, 1, row.mainStart);
            } else {
                editor->Send(AddSelection, row.mainStart, row.mainEnd);
            }
            Require(editor->Send(GetSelections) == 2, "prepare both rectangular replacement destinations");
            if (direct)
                editor->Send(ReplaceRectangular, 3, reinterpret_cast<intptr_t>("X\nY"));
            else
                editor->Send(Paste);
            const auto check = [&] {
                if (Text(editor) != row.expected || editor->Send(GetCurrentPos) != row.origin ||
                    editor->Send(GetSelections) != 1)
                    std::println(stderr, "direct={} secondary={}-{} main={}-{} text=<{}> origin={} count={}", direct,
                                 row.secondaryStart, row.secondaryEnd, row.mainStart, row.mainEnd, Text(editor),
                                 editor->Send(GetCurrentPos), editor->Send(GetSelections));
                Require(Text(editor) == row.expected && editor->Send(GetCurrentPos) == row.origin &&
                            editor->Send(GetSelections) == 1,
                        "rectangle input starts on the mixed row after clearing secondary ranges");
            };
            check();
            editor->Send(Undo);
            Require(Text(editor) == row.original && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetAnchor) == row.mainEnd && editor->Send(GetCurrentPos) == row.mainStart,
                    "Undo restores both cleared ranges and the original mixed rows");
            editor->Send(Redo);
            check();
        }
        Reset(editor, "abc\ndef", 5);
        editor->Send(AddSelection, 1, 1);
        if (direct)
            editor->Send(ReplaceRectangular, 3, reinterpret_cast<intptr_t>("X\nY"));
        else
            editor->Send(Paste);
        Require(Text(editor) == "aXbc\ndYef", "rectangular input starts at the main stream caret");
        editor->Send(Undo);
        Require(Text(editor) == "abc\ndef" && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetSelectionNCaret, 0) == 5 && editor->Send(GetSelectionNCaret, 1) == 1 &&
                    editor->Send(GetMainSelection) == 1,
                "Undo restores the additional caret discarded by rectangular input");
    }
    editor->Send(SetMultiPaste, pasteMode);
    editor->Send(SetAdditionalSelectionTyping, additional);
    editor->Send(SetMultipleSelection, multiple);
}
void EditsWithFilteredSelection(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto additional = editor->Send(GetAdditionalSelectionTyping);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 0);
    for (const auto command : {DeleteBack, DeleteBackNotLine}) {
        Reset(editor, "abc\ndef", 1);
        editor->Send(AddSelection, 6, 6);
        editor->Send(AutoCShow, 0, reinterpret_cast<intptr_t>("delta demo"));
        Require(editor->Send(AutoCActive), "completion opens before main-only Backspace");
        editor->Send(command);
        Require(Text(editor) == "abc\ndf" && editor->Send(GetSelections) == 1 && !editor->Send(AutoCActive),
                "completion Backspace filters secondary carets and dismisses the popup");
        editor->Send(Undo);
        Require(Text(editor) == "abc\ndef" && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetSelectionNCaret, 0) == 1 && editor->Send(GetSelectionNCaret, 1) == 6 &&
                    editor->Send(GetMainSelection) == 1,
                "Undo restores both carets after completion Backspace");
    }
    for (const auto command : {Clear, Cut, DeleteBack, DeleteBackNotLine, NewLine, FormFeed}) {
        Reset(editor, "abc\ndef", 0);
        editor->Send(SetSel, 2, 1);
        editor->Send(AddSelection, 5, 6);
        editor->Send(command);
        Require(editor->Send(CanUndo) && editor->Send(GetSelections) == 1 && Text(editor).starts_with("abc\nd"),
                "a filtered edit only changes the main row");
        editor->Send(Undo);
        Require(Text(editor) == "abc\ndef" && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetMainSelection) == 1 && editor->Send(GetSelectionNAnchor, 0) == 2 &&
                    editor->Send(GetSelectionNCaret, 0) == 1 && editor->Send(GetSelectionNAnchor, 1) == 6 &&
                    editor->Send(GetSelectionNCaret, 1) == 5,
                "Undo restores the ranges discarded by a main-only edit");
    }
    Reset(editor, "abc\ndef", 1);
    editor->Send(AddSelection, 5, 5);
    for (const char ch : {'X', 'Y'}) {
        wxKeyEvent event(wxEVT_CHAR);
        event.m_keyCode = event.m_uniChar = ch;
        event.SetEventObject(editor);
        editor->GetEventHandler()->ProcessEvent(event);
    }
    Require(Text(editor) == "abc\ndXYef", "typing filters the secondary caret");
    editor->Send(Undo);
    Require(Text(editor) == "abc\ndef" && !editor->Send(CanUndo), "adjacent typing remains one undo action");
    Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNCaret, 0) == 1 &&
                editor->Send(GetSelectionNCaret, 1) == 5 && editor->Send(GetMainSelection) == 1,
            "Undo restores both carets before main-only typing");
    editor->Send(Redo);
    Require(Text(editor) == "abc\ndXYef" && editor->Send(GetSelections) == 1 && editor->Send(GetCurrentPos) == 7,
            "Redo follows both typed characters at the main caret");
    for (const std::string unit : {"X", "é", "中", "😀", "\r\n"}) {
        const auto before = "a" + unit + "bc";
        const auto end = static_cast<intptr_t>(unit.size() + 1);
        for (intptr_t pos = 1; pos < end; ++pos) {
            for (const auto command : {Clear, DeleteBack, DeleteBackNotLine}) {
                if (pos == 1 && command != Clear) continue;
                Reset(editor, before.c_str(), 0);
                editor->Send(SetSel, end + 2, end + 1);
                editor->Send(AddSelection, pos, pos);
                Require(editor->Send(GetSelections) == 2 && editor->Send(GetCurrentPos) == pos,
                        "an empty main caret and a nonempty secondary range");
                editor->Send(command);
                const bool keepLine = command == DeleteBackNotLine && unit == "\r\n";
                Require(Text(editor) == (keepLine ? before : "abc"),
                        "filtered deletion acts on a complete character at the main caret");
                if (keepLine) {
                    Require(!editor->Send(CanUndo), "Backspace without line joining preserves CRLF");
                    continue;
                }
                editor->Send(Undo);
                Require(Text(editor) == before && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                            editor->Send(GetCurrentPos) == pos && editor->Send(GetSelectionNAnchor, 0) == end + 2 &&
                            editor->Send(GetSelectionNCaret, 0) == end + 1,
                        "Undo restores the complete character and both ranges");
                editor->Send(Redo);
                Require(Text(editor) == "abc" && editor->Send(GetCurrentPos) == 1,
                        "Redo leaves the caret at the deletion boundary");
            }
        }
    }
    editor->Send(SetAdditionalSelectionTyping, additional);
    editor->Send(SetMultipleSelection, multiple);
}
void ProtectedReplacements(EditorControl* editor) {
    using enum Scintilla::Message;
    constexpr int protectedStyle = 60;
    const auto lexer = editor->Send(GetLexer);
    editor->Send(SetLexer, SCLEX_CONTAINER);
    editor->Send(StyleSetChangeable, protectedStyle, 0);
    editor->Send(TextHeight);
    bool retained = true;
    const auto conversion = [&](const char* name, const std::string& value, const auto& invoke) {
        Reset(editor, value.c_str(), 0);
        editor->Send(SetSel, value.size(), 0);
        editor->Send(SetSavePoint);
        editor->Send(StartStyling, 1);
        editor->Send(SetStyling, 1, protectedStyle);
        Require(editor->Send(GetStyleIndexAt, 1) == protectedStyle, "protect one input byte");
        invoke();
        if (Text(editor) != value || editor->Send(CanUndo) || editor->Send(GetModify) ||
            editor->Send(GetAnchor) != static_cast<intptr_t>(value.size()) || editor->Send(GetCurrentPos)) {
            std::println(stderr, "{} replaced protected input", name);
            retained = false;
        }
    };
    conversion("Base64", "abc", [&] { editor->ConvertBase64(Base64Conversion::Encode); });
    conversion("URL", "a b", [&] { editor->ConvertUrl(UrlConversion::Encode); });
    conversion("radix", "123", [&] { editor->ConvertNumberRadix(16); });
    conversion("increment", "19", [&] { editor->ModifyNumber(true); });
    conversion("tabs", "a\tb", [&] { editor->TabsToSpaces(); });
    Require(retained, "range replacements preserve protected input and reversed selections");
    const auto multiple = editor->Send(GetMultipleSelection);
    editor->Send(SetMultipleSelection, 1);
    const auto checkInsertion = [&](const char* name, bool secondary, const auto& invoke) {
        constexpr auto text = "aXXb 12";
        for (const int pos : {1, 2, 3}) {
            Reset(editor, text, pos);
            if (secondary) {
                editor->Send(SetSel, 5, 7);
                editor->Send(AddSelection, pos, pos);
            }
            editor->Send(SetSavePoint);
            editor->Send(StartStyling, 1);
            editor->Send(SetStyling, 2, protectedStyle);
            invoke();
            if (pos == 2) {
                if (Text(editor) != text || editor->Send(CanUndo) || editor->Send(GetModify) ||
                    editor->Send(GetSelections) != (secondary ? 2 : 1) || editor->Send(GetCurrentPos) != pos ||
                    editor->Send(GetAnchor) != pos) {
                    std::println(stderr, "{} inserted inside protected text", name);
                    retained = false;
                }
            } else {
                Require(Text(editor) != text && Text(editor).contains("XX"), "protected span edges allow insertion");
                editor->Send(Undo);
                Require(Text(editor) == text && !editor->Send(CanUndo), "one Undo restores a boundary insertion");
            }
        }
    };
    checkInsertion("Base64", true, [&] { editor->ConvertBase64(Base64Conversion::Encode); });
    checkInsertion("URL", true, [&] { editor->ConvertUrl(UrlConversion::Encode); });
    checkInsertion("radix", true, [&] { editor->ConvertNumberRadix(16); });
    checkInsertion("increment", true, [&] { editor->ModifyNumber(true); });
    checkInsertion("Show Hex", true, [&] { ShowHexCode(*editor, std::nullopt); });
    const auto type = [&] {
        wxKeyEvent event(wxEVT_CHAR);
        event.m_keyCode = event.m_uniChar = 'Y';
        event.SetEventObject(editor);
        editor->GetEventHandler()->ProcessEvent(event);
    };
    checkInsertion("typing", false, type);
    checkInsertion("Tab", false, [&] { editor->Send(Tab); });
    checkInsertion("Enter", false, [&] { editor->Send(NewLine); });
    checkInsertion("FormFeed", false, [&] { editor->Send(FormFeed); });
    checkInsertion("ReplaceSel", false, [&] { editor->Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("Y")); });
    editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("Y"));
    checkInsertion("Paste", false, [&] { editor->Send(Paste); });
    Require(retained, "stream insertion cannot split a protected span");
    {
        const auto typing = editor->Send(GetAdditionalSelectionTyping);
        const auto overtype = editor->Send(GetOvertype);
        editor->Send(SetAdditionalSelectionTyping, 0);
        const auto checkFiltered = [&](const auto& invoke) {
            for (const auto& [anchor, caret] : {std::pair{7, 4}, std::pair{4, 7}, std::pair{5, 5}}) {
                if (anchor == caret && !editor->Send(GetOvertype)) continue;
                Reset(editor, "ABC\nXYZ", 0);
                editor->Send(SetSel, 2, 1);
                editor->Send(AddSelection, caret, anchor);
                editor->Send(StartStyling, 5);
                editor->Send(SetStyling, 1, protectedStyle);
                invoke();
                Require(Text(editor) == "ABC\nXYZ" && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                            editor->Send(GetMainSelection) == 1 && editor->Send(GetAnchor) == anchor &&
                            editor->Send(GetCurrentPos) == caret && editor->Send(GetSelectionNAnchor, 0) == 2 &&
                            editor->Send(GetSelectionNCaret, 0) == 1,
                        "rejected main-only input preserves both ranges and their directions");
            }
        };
        for (const bool overwrite : {false, true}) {
            editor->Send(SetOvertype, overwrite);
            checkFiltered(type);
            checkFiltered([&] { editor->Send(FormFeed); });
            for (const bool reverse : {false, true}) {
                for (const bool blocked : {false, true}) {
                    constexpr auto original = "abc\rABC\nXYZ";
                    Reset(editor, original, 0);
                    const int anchor = reverse ? 11 : 0;
                    const int caret = reverse ? 4 : 7;
                    editor->Send(SetRectangularSelectionAnchor, anchor);
                    editor->Send(SetRectangularSelectionCaret, caret);
                    const auto marker = editor->Send(MarkerAdd, 1, 0);
                    editor->Send(StartStyling, blocked ? 5 : (reverse ? 9 : 1));
                    editor->Send(SetStyling, 1, protectedStyle);
                    type();
                    const auto checkTyped = [&] {
                        Require(Text(editor) == "abc\rY\nXYZ" && editor->Send(GetSelections) == 1 &&
                                    !editor->Send(SelectionIsRectangle) && editor->Send(GetCurrentPos) == 5 &&
                                    editor->Send(MarkerLineFromHandle, marker) == 1,
                                "only the main row receives input when column typing is disabled");
                    };
                    if (!blocked) {
                        checkTyped();
                        editor->Send(Undo);
                    }
                    Require(Text(editor) == original && !editor->Send(CanUndo) && editor->Send(SelectionIsRectangle) &&
                                editor->Send(MarkerLineFromHandle, marker) == 1 && editor->Send(GetSelections) == 2 &&
                                editor->Send(GetRectangularSelectionAnchor) == anchor &&
                                editor->Send(GetRectangularSelectionCaret) == caret,
                            blocked ? "rejected input preserves both column corners"
                                    : "Undo restores both column corners");
                    if (!blocked) {
                        editor->Send(Redo);
                        checkTyped();
                    }
                }
            }
        }
        editor->Send(SetOvertype, overtype);
        editor->Send(SetAdditionalSelectionTyping, typing);
    }
    {
        const auto typing = editor->Send(GetAdditionalSelectionTyping);
        for (const bool keepCarets : {false, true}) {
            editor->Send(SetAdditionalSelectionTyping, keepCarets);
            for (const auto command : {Clear, DeleteBack, DeleteBackNotLine, Cut}) {
                editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Stream));
                Reset(editor, "one\r\ntwo", 1);
                editor->Send(AddSelection, 6, 6);
                editor->Send(SetMainSelection, 0);
                editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
                editor->Send(StartStyling, 4);
                editor->Send(SetStyling, 1, protectedStyle);
                Require(editor->Send(GetSelections) == 2 && !editor->Send(GetSelectionEmpty),
                        "prepare two ranges before line deletion filters secondary selections");
                editor->Send(command);
                Require(Text(editor) == "one\r\ntwo" && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2,
                        "deleting only the main line must respect its protected LF with or without secondary carets");
            }
        }
        editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Stream));
        editor->Send(SetAdditionalSelectionTyping, typing);
    }
    {
        const auto typing = editor->Send(GetAdditionalSelectionTyping);
        editor->Send(SetAdditionalSelectionTyping, 1);
        const auto overtype = editor->Send(GetOvertype);
        const auto checkRejected = [&](const auto& invoke) {
            Reset(editor, "abcdefgh", 0);
            editor->Send(SetSel, 5, 3);
            editor->Send(AddSelection, 2, 1);
            editor->Send(SetSelectionNCaret, 1, 6);
            editor->Send(SetMainSelection, 0);
            editor->Send(StartStyling, 3);
            editor->Send(SetStyling, 1, protectedStyle);
            invoke();
            Require(Text(editor) == "abcdefgh" && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetMainSelection) == 0 && editor->Send(GetAnchor) == 5 &&
                        editor->Send(GetCurrentPos) == 3 && editor->Send(GetSelectionNAnchor, 1) == 1 &&
                        editor->Send(GetSelectionNCaret, 1) == 6,
                    "a rejected insertion retains both overlapping ranges and their directions");
        };
        for (const auto command : {NewLine, Tab, FormFeed})
            checkRejected([&] { editor->Send(command); });
        for (const bool overwrite : {false, true}) {
            editor->Send(SetOvertype, overwrite);
            checkRejected(type);
        }
        editor->Send(SetOvertype, overtype);
        editor->Send(SetAdditionalSelectionTyping, typing);
    }
    for (const auto input : {"aéz", "a\r\nz"}) {
        for (const bool first : {false, true}) {
            Reset(editor, input, 0);
            editor->Send(SetSel, first ? 1 : 3, 2);
            editor->Send(StartStyling, first ? 2 : 1);
            editor->Send(SetStyling, 1, protectedStyle);
            const bool available = editor->CanPasteText(true);
            const bool canPaste = editor->Send(CanPaste);
            editor->Send(Paste);
            Require(Text(editor) == input && !editor->Send(CanUndo) && editor->Send(GetCurrentPos) == 2 &&
                        editor->Send(GetAnchor) == (first ? 1 : 3),
                    "Paste preserves a partial selection when the other byte is protected");
            Require(!available && !canPaste, "Paste availability checks both bytes of a split character or CRLF");
        }
    }
    const auto virtualOptions = editor->Send(GetVirtualSpaceOptions);
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible) |
                                             std::to_underlying(Scintilla::VirtualSpace::RectangularSelection));
    const auto checkVirtual = [&](const auto& invoke) {
        for (const bool column : {false, true}) {
            Reset(editor, "abc\nabc\n", 3);
            if (column) {
                editor->Send(SetRectangularSelectionAnchor, 3);
                editor->Send(SetRectangularSelectionCaret, 7);
                editor->Send(SetRectangularSelectionAnchorVirtualSpace, 2);
                editor->Send(SetRectangularSelectionCaretVirtualSpace, 5);
            } else {
                editor->Send(SetSelectionNAnchorVirtualSpace, 0, 5);
                editor->Send(SetSelectionNCaretVirtualSpace, 0, 2);
            }
            editor->Send(SetSavePoint);
            editor->Send(StartStyling, column ? 6 : 2);
            editor->Send(SetStyling, 2, protectedStyle);
            Require(!editor->CanPasteText(true), "Paste is unavailable at a protected virtual selection");
            invoke();
            Require(Text(editor) == "abc\nabc\n" && !editor->Send(CanUndo) && !editor->Send(GetModify) &&
                        editor->Send(GetSelections) == (column ? 2 : 1) &&
                        editor->Send(GetSelectionNAnchorVirtualSpace, 0) == (column ? 2 : 5) &&
                        editor->Send(GetSelectionNCaretVirtualSpace, 0) == (column ? 5 : 2),
                    "virtual selections cannot insert inside protected line endings");
        }
    };
    checkVirtual(type);
    editor->Send(SetOvertype, 1);
    checkVirtual(type);
    editor->Send(SetOvertype, 0);
    checkVirtual([&] { editor->Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("Y")); });
    for (const auto command : {Paste, NewLine, FormFeed, Tab})
        checkVirtual([&] { editor->Send(command); });
    checkVirtual([&] {
        editor->SwapClipboard();
        Require(EditorClipboard::ReadPlainText(*editor) == "Y",
                "a blocked virtual Swap retains the original clipboard offer");
    });
    for (const bool reverse : {false, true}) {
        const auto input = reverse ? "a\nabc\n" : "abc\na\n";
        Reset(editor, input, 0);
        editor->Send(SetRectangularSelectionAnchor, reverse ? 4 : 2);
        editor->Send(SetRectangularSelectionCaret, reverse ? 1 : 5);
        constexpr int beyondShortRow = 8;
        editor->Send(SetRectangularSelectionCaretVirtualSpace, beyondShortRow);
        Require(editor->Send(GetSelectionNStart, 0) != editor->Send(GetSelectionNEnd, 0) &&
                    editor->Send(GetSelectionNStart, 1) == editor->Send(GetSelectionNEnd, 1),
                "only the non-main row contains physical bytes");
        editor->Send(StartStyling, reverse ? 0 : 4);
        editor->Send(SetStyling, 2, protectedStyle);
        editor->SwapClipboard();
        Require(Text(editor) == input && !editor->Send(CanUndo) && editor->Send(SelectionIsRectangle) &&
                    editor->Send(GetRectangularSelectionCaretVirtualSpace) == beyondShortRow &&
                    EditorClipboard::ReadPlainText(*editor) == "Y",
                "a protected main column blocks Swap before cutting the other row or overwriting the clipboard");
    }
    editor->Send(SetVirtualSpaceOptions, virtualOptions);
    Reset(editor, "aXXb 12", 0);
    editor->Send(SetSel, 5, 7);
    editor->Send(AddSelection, 2, 2);
    editor->Send(StartStyling, 1);
    editor->Send(SetStyling, 2, protectedStyle);
    const bool pasteOffered = editor->CanPasteText(true) || editor->Send(CanPaste);
    editor->SwapClipboard();
    Require(Text(editor) == "aXXb 12" && !editor->Send(CanUndo) && EditorClipboard::ReadPlainText(*editor) == "Y",
            "a protected Swap insertion cannot publish the secondary selection over the clipboard");
    Require(!pasteOffered, "Paste is unavailable inside protected text");
    const auto additional = editor->Send(GetAdditionalSelectionTyping);
    const auto pasteMode = editor->Send(GetMultiPaste);
    for (const auto mode : {Scintilla::MultiPaste::Once, Scintilla::MultiPaste::Each}) {
        for (const bool typeEach : {false, true}) {
            editor->Send(SetAdditionalSelectionTyping, typeEach);
            editor->Send(SetMultiPaste, std::to_underlying(mode));
            const bool mainOnly = !typeEach && mode == Scintilla::MultiPaste::Once;
            // Select either the first byte of é or the whole character. Protect its last byte.
            for (const int end : {2, 3}) {
                Reset(editor, "aéz 12", 0);
                editor->Send(SetSel, 1, end);
                editor->Send(AddSelection, 7, 5);
                editor->Send(StartStyling, 2);
                editor->Send(SetStyling, 1, protectedStyle);
                const bool available = editor->CanPasteText(true);
                const bool canPaste = editor->Send(CanPaste);
                editor->Send(Paste);
                Require(Text(editor) == (mainOnly ? "aéz Y" : "aéz 12") && bool(editor->Send(CanUndo)) == mainOnly,
                        "protected secondary text blocks Paste only when it would be deleted");
                Require(available == mainOnly && canPaste == mainOnly,
                        "Paste availability follows selection filtering");
                if (mainOnly) editor->Send(Undo);
                Require(Text(editor) == "aéz 12" && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                            editor->Send(GetMainSelection) == 1 && editor->Send(GetSelectionNStart, 0) == 1 &&
                            editor->Send(GetSelectionNEnd, 0) == end && editor->Send(GetAnchor) == 5 &&
                            editor->Send(GetCurrentPos) == 7,
                        "blocked or undone Paste preserves both selections");
            }
        }
    }
    editor->Send(SetAdditionalSelectionTyping, 1);
    editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Once));
    for (const auto command : {Paste, ReplaceSel, ReplaceRectangular, Null}) {
        Reset(editor, "aXXb 12", 2);
        editor->Send(AddSelection, 7, 5);
        editor->Send(StartStyling, 1);
        editor->Send(SetStyling, 2, protectedStyle);
        Require(editor->CanPasteText(true), "Paste Once is available at the writable main selection");
        if (command == Null)
            editor->SwapClipboard();
        else if (command == Paste)
            editor->Send(Paste);
        else
            editor->Send(command, 1, reinterpret_cast<intptr_t>("Y"));
        if (Text(editor) != "aXXb Y" || !editor->Send(CanUndo)) {
            std::println(stderr, "Unused protected caret blocked command {}: <{}>", std::to_underlying(command),
                         Text(editor));
            retained = false;
        } else {
            editor->Send(Undo);
            Require(Text(editor) == "aXXb 12" && !editor->Send(CanUndo), "Undo restores the main replacement");
        }
    }
    editor->Send(SetMultiPaste, pasteMode);
    Require(retained, "a protected secondary caret is not a destination for a main-only insertion");
    for (const auto locked : {2, 6}) {
        constexpr auto original = "a\rb\nc\rd\ne";
        Reset(editor, original, 0);
        editor->Send(SetSel, 3, 2);
        editor->Send(AddSelection, 7, 6);
        editor->Send(StartStyling, locked);
        editor->Send(SetStyling, 1, protectedStyle);
        const auto first = editor->Send(MarkerAdd, 1, 0);
        const auto third = editor->Send(MarkerAdd, 3, 0);
        const auto check = [&] {
            Require(Text(editor) == (locked == 2 ? "a\rb\nc\rY\ne" : "a\rY\nc\rd\ne"),
                    "typing replaces only the writable row");
            Require(editor->Send(MarkerLineFromHandle, first) == 1 && editor->Send(MarkerLineFromHandle, third) == 3,
                    "a protected selection does not displace the writable row's bookmark");
        };
        type();
        check();
        editor->Send(Undo);
        Require(Text(editor) == original && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2,
                "Undo restores both the protected and writable selections");
        editor->Send(Redo);
        check();
    }
    for (const bool each : {false, true}) {
        Reset(editor, "aXXb", 2);
        editor->Send(AddSelection, 4, 4);
        editor->Send(SetAdditionalSelectionTyping, each);
        editor->Send(StartStyling, 1);
        editor->Send(SetStyling, 2, protectedStyle);
        type();
        Require(Text(editor) == (each ? "aXXb" : "aXXbY") && bool(editor->Send(CanUndo)) != each,
                "only participating carets can block a multi-caret insertion");
    }
    editor->Send(SetAdditionalSelectionTyping, additional);
    editor->Send(SetMultipleSelection, multiple);
    const auto tabIndents = editor->Send(GetTabIndents);
    editor->Send(SetTabIndents, 1);
    for (const auto command : {Tab, BackTab, LineIndent, LineDedent}) {
        for (const bool block : {false, true}) {
            constexpr auto rows = "  a\n    b";
            Reset(editor, rows, 8);
            if (block) editor->Send(SetSel, 0, 9);
            editor->Send(SetSavePoint);
            editor->Send(StartStyling, 5);
            editor->Send(SetStyling, 1, protectedStyle);
            editor->Send(command);
            Require(Text(editor) == rows && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                        editor->Send(GetAnchor) == (block ? 0 : 8) && editor->Send(GetCurrentPos) == (block ? 9 : 8),
                    "indent commands preserve the whole selection when a row has protected indentation");
        }
    }
    Reset(editor, "  tag  text", 2);
    editor->Send(SetSel, 2, 5);
    editor->Send(StartStyling, 6);
    editor->Send(SetStyling, 1, protectedStyle);
    editor->Send(Tab);
    Require(Text(editor) == "  tag  text" && !editor->Send(CanUndo),
            "Tab cannot expose protected whitespace and then rewrite it as indentation");
    editor->Send(SetSel, 7, 7);
    editor->Send(Tab);
    Require(Text(editor) != "  tag  text" && editor->Send(CanUndo),
            "inline Tab remains available beyond protected spaces");
    editor->Send(SetTabIndents, tabIndents);
    const auto columnEol = editor->Send(GetEOLMode);
    const auto columnOvertype = editor->Send(GetOvertype);
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    enum class Input { Type, Overtype, FormFeed, Enter };
    for (const auto command : {Input::Type, Input::Overtype, Input::FormFeed, Input::Enter}) {
        editor->Send(SetOvertype, command == Input::Overtype);
        for (const bool each : {false, true}) {
            editor->Send(SetAdditionalSelectionTyping, each);
            constexpr auto original = "中\nabc";
            Reset(editor, original, 0);
            editor->Send(StartStyling, 2);
            editor->Send(SetStyling, 1, protectedStyle);
            editor->Send(SetRectangularSelectionAnchor, 0);
            editor->Send(SetRectangularSelectionCaret, 5);
            editor->Send(SetSelectionNAnchor, 0, 0);
            editor->Send(SetSelectionNCaret, 0, 1);
            Require(editor->Send(GetSelectionNCaret, 0) == 1 && editor->Send(GetMainSelection) == 1 &&
                        editor->Send(GetSelectionNStart, 1) == 4 && editor->Send(GetSelectionNEnd, 1) == 5,
                    "only the secondary row splits a protected character");
            if (command == Input::FormFeed || command == Input::Enter)
                editor->Send(command == Input::Enter ? NewLine : FormFeed);
            else
                type();
            if (each && command != Input::Enter) {
                Require(Text(editor) == original && !editor->Send(CanUndo),
                        "participating column rows must not expand into protected bytes");
            } else {
                const auto expected = command == Input::Enter      ? "中\n\nbc"
                                      : command == Input::FormFeed ? "中\n\fbc"
                                                                   : "中\nYbc";
                Require(Text(editor) == expected && editor->Send(GetSelections) == 1,
                        "a discarded column row cannot block the main replacement");
                editor->Send(Undo);
            }
            Require(Text(editor) == original && !editor->Send(CanUndo) && editor->Send(SelectionIsRectangle) &&
                        editor->Send(GetRectangularSelectionAnchor) == 0 &&
                        editor->Send(GetRectangularSelectionCaret) == 5,
                    "rejection or Undo preserves the original column corners");
        }
    }
    editor->Send(SetEOLMode, columnEol);
    editor->Send(SetOvertype, columnOvertype);
    editor->Send(SetAdditionalSelectionTyping, additional);
    constexpr auto input = "aXXb\ncYYd";
    const auto columnInsertion = [&](const char* name, bool protectMain, bool blocked, const auto& invoke) {
        Reset(editor, input, 0);
        editor->Send(SetRectangularSelectionAnchor, 2);
        editor->Send(SetRectangularSelectionCaret, 7);
        editor->Send(SetSavePoint);
        editor->Send(StartStyling, protectMain ? 6 : 1);
        editor->Send(SetStyling, 2, protectedStyle);
        invoke();
        if (!blocked) {
            Require(Text(editor) != input && Text(editor).contains(protectMain ? "YY" : "XX") && editor->Send(CanUndo),
                    "an unused protected column caret does not block insertion");
            editor->Send(Undo);
            Require(Text(editor) == input && !editor->Send(CanUndo), "undo an insertion on the writable row");
        } else if (Text(editor) != input || editor->Send(GetModify) || editor->Send(CanUndo) ||
                   !editor->Send(SelectionIsRectangle) || editor->Send(GetSelections) != 2 ||
                   editor->Send(GetRectangularSelectionAnchor) != 2 ||
                   editor->Send(GetRectangularSelectionCaret) != 7) {
            std::println(stderr, "{} changed a protected column (main={}): <{}>", name, protectMain, Text(editor));
            retained = false;
        }
    };
    editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("Z"));
    for (const bool main : {false, true}) {
        columnInsertion("typing", main, true, type);
        columnInsertion("FormFeed", main, true, [&] { editor->Send(FormFeed); });
        editor->Send(SetAdditionalSelectionTyping, 0);
        columnInsertion("typing on main row", main, main, type);
        editor->Send(SetAdditionalSelectionTyping, additional);
        columnInsertion("Enter", main, main, [&] { editor->Send(NewLine); });
        columnInsertion("ReplaceSel", main, main,
                        [&] { editor->Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("Z")); });
        editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Each));
        columnInsertion("Paste each", main, true, [&] {
            Require(!editor->CanPasteText(true) && !editor->Send(CanPaste), "a protected row blocks Paste Each");
            editor->Send(Paste);
        });
        editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Once));
        columnInsertion("Paste once", main, !main, [&] {
            Require(editor->CanPasteText(true) == main, "Paste Once checks the top corner");
            editor->Send(Paste);
        });
    }
    editor->Send(SetMultiPaste, pasteMode);
    Require(retained, "column edits check all participating insertion points before changing any row");
    constexpr auto uniform = "aXXb\naXXb";
    for (const bool column : {false, true}) {
        for (const int pos : {1, 2, 3}) {
            Reset(editor, uniform, pos);
            if (column) {
                editor->Send(SetRectangularSelectionAnchor, pos);
                editor->Send(SetRectangularSelectionCaret, pos + 5);
            }
            editor->Send(SetSavePoint);
            editor->Send(StartStyling, 6);
            editor->Send(SetStyling, 2, protectedStyle);
            editor->Send(ReplaceRectangular, 4, reinterpret_cast<intptr_t>("P\r\nQ"));
            if (pos == 2) {
                if (Text(editor) != uniform || editor->Send(GetModify) || editor->Send(CanUndo) ||
                    bool(editor->Send(SelectionIsRectangle)) != column ||
                    editor->Send(GetSelections) != (column ? 2 : 1)) {
                    std::println(stderr, "ReplaceRectangular split a protected row (column={}): <{}>", column,
                                 Text(editor));
                    retained = false;
                }
            } else {
                if (Text(editor) != (pos == 1 ? "aPXXb\naQXXb" : "aXXPb\naXXQb")) {
                    std::println(stderr, "ReplaceRectangular edge {} (column={}): <{}>", pos, column, Text(editor));
                    retained = false;
                }
                editor->Send(Undo);
                Require(Text(editor) == uniform && !editor->Send(CanUndo), "undo both rows of a direct replacement");
            }
        }
    }
    Require(retained, "direct rectangular replacement checks the projected column on later rows");
    editor->Send(SetAdditionalSelectionTyping, 1);
    struct Projection {
        int main;
        int secondary;
        int protectedStart;
        std::string_view inserted;
    };
    for (const auto& row : {Projection{1, 3, 8, "X\nY"}, Projection{1, 7, 12, "X\nY\nZ"}, Projection{1, 4, 5, "X\nY"},
                            Projection{2, 0, 4, "X\nY"}}) {
        constexpr auto before = "aaa\naaa\naaa\naaa";
        Reset(editor, before, row.main);
        editor->Send(SetSel, row.main + 1, row.main);
        editor->Send(AddSelection, row.secondary + 1, row.secondary);
        editor->Send(SetMainSelection, 0);
        editor->Send(SetSavePoint);
        editor->Send(StartStyling, row.protectedStart);
        editor->Send(SetStyling, 2, protectedStyle);
        const auto replace = [&] {
            editor->Send(ReplaceRectangular, row.inserted.size(), reinterpret_cast<intptr_t>(row.inserted.data()));
        };
        replace();
        Require(Text(editor) == before && !editor->Send(CanUndo) && !editor->Send(GetModify) &&
                    editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 0,
                "rectangular replacement checks the destination after removing secondary text and separators");
        editor->Send(StartStyling, row.protectedStart);
        editor->Send(SetStyling, 1, 0);
        replace();
        Require(Text(editor).contains('Y'), "the same insertion may touch the edge of protected text");
        editor->Send(Undo);
        Require(Text(editor) == before && !editor->Send(CanUndo), "Undo restores removed bytes and pasted rows");
    }
    const auto oldWidth = editor->Send(GetTabWidth);
    editor->Send(SetTabWidth, 8);
    for (const bool source : {false, true}) {
        const auto before = source ? "   \tabc\n\tabc" : "\tabc\n   \tabc";
        const int main = source ? 5 : 2;
        const int space = source ? 0 : 5;
        Reset(editor, before, main);
        editor->Send(SetSel, main, main + 1);
        editor->Send(AddSelection, space, space + 3);
        editor->Send(SetMainSelection, 0);
        editor->Send(StartStyling, 9);
        editor->Send(SetStyling, 2, protectedStyle);
        editor->Send(ReplaceRectangular, 3, reinterpret_cast<intptr_t>("X\nY"));
        Require(Text(editor) == before && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2,
                "removing spaces before a tab preserves the protected insertion column");
        editor->Send(StartStyling, 9);
        editor->Send(SetStyling, 1, 0);
        editor->Send(ReplaceRectangular, 3, reinterpret_cast<intptr_t>("X\nY"));
        Require(Text(editor) == "\taXc\n\taYbc", "a tabbed replacement can still touch a protected edge");
        editor->Send(Undo);
        Require(Text(editor) == before && !editor->Send(CanUndo), "Undo restores the spaces before the tab");
    }
    for (const bool padding : {false, true}) {
        constexpr auto before = "  z\n    \tbc\n end";
        Reset(editor, before, 0);
        editor->Send(SetSel, padding ? 2 : 1, 3);
        editor->Send(AddSelection, 4, 7);
        editor->Send(SetMainSelection, 0);
        editor->Send(StartStyling, 7);
        editor->Send(SetStyling, 2, protectedStyle);
        editor->Send(ReplaceRectangular, 4, reinterpret_cast<intptr_t>("X\n\nZ"));
        if (padding) {
            Require(Text(editor) == before && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2,
                    "a blank row cannot pad inside a protected tab after clearing a prefix");
        } else {
            Require(Text(editor) == " X\n \tbc\n Zend", "a blank row exactly on the tab edge needs no padding");
            editor->Send(Undo);
            Require(Text(editor) == before && !editor->Send(CanUndo), "undo a blank rectangle row without padding");
        }
    }
    editor->Send(SetTabWidth, oldWidth);
    for (const bool split : {false, true}) {
        constexpr auto before = "aaa\rxy\naaa";
        Reset(editor, before, 0);
        editor->Send(SetSel, 1, 2);
        editor->Send(AddSelection, 6, split ? 5 : 4);
        if (split) editor->Send(AddSelection, 4, 5);
        editor->Send(SetMainSelection, 0);
        editor->Send(StartStyling, 7);
        editor->Send(SetStyling, 2, protectedStyle);
        editor->Send(ReplaceRectangular, 3, reinterpret_cast<intptr_t>("X\nY"));
        Require(Text(editor) == before && !editor->Send(CanUndo) && editor->Send(GetSelections) == (split ? 3 : 2),
                "joining CR and LF across secondary text shifts the protected row up");
        editor->Send(StartStyling, 7);
        editor->Send(SetStyling, 1, 0);
        editor->Send(ReplaceRectangular, 3, reinterpret_cast<intptr_t>("X\nY"));
        Require(Text(editor) == "aXa\r\naYaa", "a rectangle can touch a protected edge after forming CRLF");
        editor->Send(Undo);
        Require(Text(editor) == before && !editor->Send(CanUndo), "Undo separates CR and LF again");
    }
    editor->Send(SetAdditionalSelectionTyping, additional);
    Reset(editor, uniform, 2);
    editor->Send(SetSel, 3, 2);
    editor->Send(StartStyling, 6);
    editor->Send(SetStyling, 2, protectedStyle);
    editor->Send(ReplaceRectangular, 3, reinterpret_cast<intptr_t>("P\nQ"));
    Require(Text(editor) == uniform && !editor->Send(CanUndo) && editor->Send(GetAnchor) == 3 &&
                editor->Send(GetCurrentPos) == 2,
            "a blocked later row preserves the first row's reversed selection");
    for (const bool direct : {true, false}) {
        if (!direct) {
            Reset(editor, "P\n\nQ", 0);
            editor->Send(SetRectangularSelectionAnchor, 0);
            editor->Send(SetRectangularSelectionCaret, 4);
            editor->Send(Copy);
        }
        for (const bool padding : {true, false}) {
            const auto before = padding ? "aXXb\na\naXXb" : "aXXb\naXXb\naXXb";
            Reset(editor, before, 2);
            editor->Send(SetSavePoint);
            editor->Send(StartStyling, padding ? 5 : 6);
            editor->Send(SetStyling, 2, protectedStyle);
            if (direct)
                editor->Send(ReplaceRectangular, 4, reinterpret_cast<intptr_t>("P\n\nQ"));
            else
                editor->Send(Paste);
            if (padding) {
                Require(Text(editor) == before && !editor->Send(CanUndo) && !editor->Send(GetModify),
                        "blank rectangle rows cannot insert padding inside a protected span");
            } else {
                Require(Text(editor) == "aXPXb\naXXb\naXQXb",
                        "blank rectangle rows can pass through protected text without writing");
                editor->Send(Undo);
                Require(Text(editor) == before && !editor->Send(CanUndo), "undo a rectangle around a protected row");
            }
        }
    }
    for (const auto command : {Tab, NewLine}) {
        for (const bool column : {false, true}) {
            Reset(editor, input, 0);
            if (column) {
                editor->Send(SetRectangularSelectionAnchor, 1);
                editor->Send(SetRectangularSelectionCaret, 8);
            } else {
                editor->Send(SetSel, 6, 8);
            }
            editor->Send(SetSavePoint);
            editor->Send(StartStyling, 6);
            editor->Send(SetStyling, 1, protectedStyle);
            Require(editor->Send(GetStyleIndexAt, 6) == protectedStyle, "protect the main selection");
            if (column) {
                editor->Send(ReplaceRectangular, 3, reinterpret_cast<intptr_t>("X\nY"));
                Require(Text(editor) == input && !editor->Send(CanUndo) && editor->Send(SelectionIsRectangle),
                        "protected rectangle replacement cannot delete only the writable row");
            }
            editor->Send(command);
            Require(Text(editor) == input && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                        editor->Send(GetSelections) == (column ? 2 : 1) &&
                        bool(editor->Send(SelectionIsRectangle)) == column &&
                        editor->Send(GetSelectionNAnchor, column ? 1 : 0) == 6 &&
                        editor->Send(GetSelectionNCaret, column ? 1 : 0) == 8,
                    "Tab and Enter preserve a protected selection");
            editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("YYa"));
            Require(editor->Send(AutoCActive), "show completions for the protected prefix");
            editor->Send(command);
            Require(Text(editor) == input && !editor->Send(CanUndo) && !editor->Send(AutoCActive) &&
                        editor->Send(GetSelections) == (column ? 2 : 1) &&
                        bool(editor->Send(SelectionIsRectangle)) == column &&
                        editor->Send(GetSelectionNAnchor, column ? 1 : 0) == 6 &&
                        editor->Send(GetSelectionNCaret, column ? 1 : 0) == 8,
                    "rejecting a protected completion preserves the original selection");
        }
    }
    Reset(editor, input, 0);
    editor->Send(SetRectangularSelectionAnchor, 1);
    editor->Send(SetRectangularSelectionCaret, 8);
    editor->Send(StartStyling, 1);
    editor->Send(SetStyling, 1, protectedStyle);
    editor->Send(NewLine);
    Require(Text(editor).starts_with("aXXb\nc") && editor->Send(GetLineCount) == 3 && editor->Send(CanUndo),
            "Enter may still replace the writable main row when another row is protected");
    editor->Send(StyleSetChangeable, protectedStyle, 1);
    editor->Send(SetLexer, lexer);
}
void ReadOnlyCompletion(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto choose = editor->Send(AutoCGetChooseSingle);
    const auto ignoreCase = editor->Send(AutoCGetIgnoreCase);
    const auto multiple = editor->Send(GetMultipleSelection);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(AutoCSetIgnoreCase, 1);
    bool intact = true;
    for (const bool direct : {false, true}) {
        editor->Send(AutoCSetChooseSingle, direct);
        for (const bool secondary : {false, true}) {
            Reset(editor, "al tail", 2);
            if (secondary) editor->Send(AddSelection, 6, 7);
            editor->Send(SetMainSelection, 0);
            editor->Send(SetSavePoint);
            if (direct) editor->Send(SetReadOnly, 1);
            editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha"));
            if (!direct) {
                Require(editor->Send(AutoCActive), "open the popup before switching to read-only mode");
                editor->Send(SetReadOnly, 1);
                editor->Send(AutoCComplete);
            }
            editor->Send(SetReadOnly, 0);
            Require(Text(editor) == "al tail" && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                        !editor->Send(AutoCActive),
                    "read-only completion closes the popup without editing");
            if (editor->Send(GetSelections) != (secondary ? 2 : 1) || editor->Send(GetMainSelection) ||
                editor->Send(GetAnchor) != 2 || editor->Send(GetCurrentPos) != 2 ||
                (secondary &&
                 (editor->Send(GetSelectionNAnchor, 1) != 7 || editor->Send(GetSelectionNCaret, 1) != 6))) {
                std::println(stderr, "read-only completion moved the selection: direct={}, secondary={}, caret={}",
                             direct, secondary, editor->Send(GetCurrentPos));
                intact = false;
            }
        }
    }
    editor->Send(SetMultipleSelection, multiple);
    editor->Send(AutoCSetIgnoreCase, ignoreCase);
    editor->Send(AutoCSetChooseSingle, choose);
    Require(intact, "read-only completion preserves the original selections");
}
void CompletionAtMultipleCarets(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto multiple = editor->Send(GetMultipleSelection);
    editor->Send(SetMultipleSelection, 1);
    for (const auto command : {Tab, NewLine, AutoCComplete}) {
        for (const bool reverse : {false, true}) {
            Reset(editor, "al\nal", 0);
            const auto anchor = reverse ? 5 : 2;
            const auto caret = reverse ? 2 : 5;
            editor->Send(SetRectangularSelectionAnchor, anchor);
            editor->Send(SetRectangularSelectionCaret, caret);
            const auto checkColumn = [&] {
                Require(Text(editor) == "al\nal" && !editor->Send(CanUndo) && editor->Send(SelectionIsRectangle) &&
                            editor->Send(GetRectangularSelectionAnchor) == anchor &&
                            editor->Send(GetRectangularSelectionCaret) == caret,
                        "read-only rejection and Undo keep both original column carets");
            };
            editor->Send(SetReadOnly, 1);
            editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha"));
            Require(editor->Send(AutoCActive), "open completion on a read-only column");
            editor->Send(command);
            Require(!editor->Send(AutoCActive), "read-only confirmation dismisses the list");
            checkColumn();
            editor->Send(SetReadOnly, 0);
            editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha"));
            Require(editor->Send(AutoCActive), "open completion on a column");
            editor->Send(command);
            const auto after = reverse ? "alpha\nal" : "al\nalpha";
            Require(Text(editor) == after && !editor->Send(AutoCActive), "confirm only the main column prefix");
            editor->Send(Undo);
            checkColumn();
            editor->Send(Redo);
            Require(Text(editor) == after && !editor->Send(CanRedo), "Redo repeats the main completion");

            Reset(editor, "al\nal", 2);
            editor->Send(AddSelection, 5, 5);
            editor->Send(SetMainSelection, reverse ? 0 : 1);
            editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha"));
            editor->Send(command);
            Require(Text(editor) == after && editor->Send(GetSelections) == 1,
                    "completion only replaces the main stream prefix");
            editor->Send(Undo);
            Require(Text(editor) == "al\nal" && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetSelectionNCaret, 0) == 2 && editor->Send(GetSelectionNCaret, 1) == 5 &&
                        editor->Send(GetMainSelection) == (reverse ? 0 : 1),
                    "Undo restores the secondary caret before completion selected the prefix");
            editor->Send(Redo);
            Require(Text(editor) == after && editor->Send(GetSelections) == 1 && !editor->Send(CanRedo),
                    "Redo restores the completed stream caret");
        }
    }
    editor->Send(SetMultipleSelection, multiple);
}
void EnterInColumn(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto mode = editor->Send(GetEOLMode);
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    for (const bool reverse : {false, true}) {
        for (const int width : {0, 1}) {
            Reset(editor, "aX1\nbX2\ncX3", 0);
            const int bottom = 9 + width;
            editor->Send(SetRectangularSelectionAnchor, reverse ? bottom : 1);
            editor->Send(SetRectangularSelectionCaret, reverse ? 1 : bottom);
            editor->Send(SetReadOnly, 1);
            editor->Send(NewLine);
            Require(editor->Send(GetSelections) == 3 && editor->Send(SelectionIsRectangle) && !editor->Send(CanUndo) &&
                        Text(editor) == "aX1\nbX2\ncX3",
                    "read-only Enter preserves the rectangle");
            editor->Send(SetReadOnly, 0);
            editor->Send(NewLine);
            const auto check = [&] {
                const auto expected = reverse ? (width ? "a\n1\nbX2\ncX3" : "a\nX1\nbX2\ncX3")
                                              : (width ? "aX1\nbX2\nc\n3" : "aX1\nbX2\nc\nX3");
                Require(Text(editor) == expected, "Enter splits only the main row of the rectangle");
                Require(editor->Send(GetSelections) == 1 && editor->Send(GetSelectionEmpty) &&
                            editor->Send(GetCurrentPos) == (reverse ? 2 : 10) &&
                            editor->Send(GetAnchor) == editor->Send(GetCurrentPos),
                        "Enter leaves a single caret at the new line start");
            };
            check();
            editor->Send(Undo);
            Require(Text(editor) == "aX1\nbX2\ncX3" && editor->Send(GetSelections) == 3 &&
                        editor->Send(SelectionIsRectangle) &&
                        editor->Send(GetRectangularSelectionAnchor) == (reverse ? bottom : 1) &&
                        editor->Send(GetRectangularSelectionCaret) == (reverse ? 1 : bottom),
                    "Undo restores the column before Enter");
            editor->Send(Redo);
            check();
        }
    }
    const bool autoIndent = editor->AutoIndentEnabled();
    editor->SetAutoIndent(true);
    Reset(editor, "  aX1\n  bX2\n  cX3", 0);
    editor->Send(SetRectangularSelectionAnchor, 3);
    editor->Send(SetRectangularSelectionCaret, 16);
    editor->Send(Clear);
    Key(editor, WXK_RETURN);
    Require(Text(editor) == "  a1\n  b2\n  c\n  3" && editor->Send(GetCurrentPos) == 16 &&
                editor->Send(GetSelections) == 1,
            "Enter after a column edit indents the new row at the main caret");
    editor->Send(Undo);
    Require(Text(editor) == "  a1\n  b2\n  c3" && editor->Send(GetSelections) == 3 &&
                editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Thin),
            "Undo restores all column carets before the indented newline");
    editor->SetAutoIndent(autoIndent);
    editor->Send(SetEOLMode, mode);
}
void TabEscapeAndParagraphKeys(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Reset(editor, "  text", 2);
    editor->Send(SetUseTabs, 0);
    editor->Send(SetTabIndents, 1);
    Key(editor, WXK_TAB, true);
    Require(Text(editor) == "  \ttext", "Ctrl+Tab inserts a literal tab using original host override");
    Require(!editor->Send(GetUseTabs) && editor->Send(GetTabIndents), "Ctrl+Tab restores indentation options");
    Key(editor, 'Z', true);
    Require(Text(editor) == "  text" && !editor->Send(CanUndo), "literal tab insertion is one undo action");
    Reset(editor, "first\r\nsecond", 1);
    editor->Send(SetSelection, 1, 0);
    editor->Send(AddSelection, 8, 7);
    Key(editor, WXK_ESCAPE);
    Require(editor->Send(GetSelections) == 2 && !editor->Send(CanUndo),
            "original Escape leaves selections intact when no completion popup is active");
    editor->Send(ClearSelections);
    std::puts("PASS: literal tab override and original Escape selection preservation");
    Reset(editor, "first\r\n\r\nsecond", 0);
    Key(editor, ']', true);
    Require(editor->Send(GetCurrentPos) == 9, "Ctrl+] reaches the next paragraph");
    Key(editor, ']', true, true);
    Require(editor->Send(GetCurrentPos) == 15 && editor->Send(GetAnchor) == 9, "Ctrl+Shift+] extends to paragraph end");
    Key(editor, '[', true);
    Require(editor->Send(GetCurrentPos) == 9, "Ctrl+[ reaches current paragraph start");
    Key(editor, '[', true, true);
    Require(editor->Send(GetCurrentPos) == 0 && editor->Send(GetAnchor) == 9 && Text(editor) == "first\r\n\r\nsecond" &&
                !editor->Send(CanUndo),
            "Ctrl+Shift+[ extends to the previous paragraph without editing");
    Reset(editor, "keep", 2);
    for (const unsigned char key : {'A', 'C', 'V'}) {
        Key(editor, key, true, true);
        Require(Text(editor) == "keep" && editor->Send(GetSelectionEmpty) && !editor->Send(CanUndo),
                "shifted application keys do not alias unrelated unshifted core edits");
    }
    std::puts("PASS: remaining unreserved core paragraph bindings and exact modifier matching");
}
class EditingKeysApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        frame->Show();
        CallAfter([this, frame] {
            try {
                WordAndLineEditing(frame);
                ApplicationAccelerators(frame);
                NativeClipboardKeys(frame);
                CompositionKeys(frame->Editor());
                ReadOnlyCompletion(frame->Editor());
                CompletionAtMultipleCarets(frame->Editor());
                EnterInColumn(frame->Editor());
                TabEscapeAndParagraphKeys(frame);
                ProtectedReplacements(frame->Editor());
                VirtualTyping(frame->Editor());
                PopupDocumentChanges(frame->Editor());
                PartialCharacterEdits(frame->Editor());
                OverlappingInsertions(frame->Editor());
                UndoMainReplacement(frame->Editor());
                EditsWithFilteredSelection(frame->Editor());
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
wxIMPLEMENT_APP(EditingKeysApp);
