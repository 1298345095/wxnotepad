#include "syntax_menu_helpers.h"
#include "diagnostics/print.h"
#include "tab_settings_helpers.h"
#include "protected_style.h"
#include <string_view>
#include <print>
#include "file_helpers.h"
#include <filesystem>

namespace {
using Scintilla::Message;
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void Check(EditorControl* editor, int tab, int indent, bool spaces) {
    using enum Scintilla::Message;
    if (editor->Send(GetTabWidth) != tab || editor->Send(GetIndent) != indent || editor->Send(GetUseTabs) != !spaces)
        std::println(stderr, "Policy actual={:d}/{:d}/{:d} expected={:d}/{:d}/{:d}",
                     static_cast<long long>(editor->Send(GetTabWidth)), static_cast<long long>(editor->Send(GetIndent)),
                     static_cast<long long>(editor->Send(GetUseTabs)), tab, indent, !spaces);
    Require(editor->Send(GetTabWidth) == tab && editor->Send(GetIndent) == indent &&
                editor->Send(GetUseTabs) == !spaces,
            "effective independent widths and spaces policy must follow original precedence");
}
void Language(EditorFrame* frame, const char* name) {
    TestSyntax::SelectScheme(frame, name, NativeSearch::Command);
}
void Reset(EditorControl* editor, const char* text, intptr_t anchor, intptr_t caret) {
    using enum Scintilla::Message;
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(text));
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    editor->Send(SetSel, anchor, caret);
}
void History(EditorControl* editor, const std::string& edited, std::string_view original) {
    using enum Scintilla::Message;
    if (NativeSearch::Text(editor) != edited)
        std::println(stderr, "Actual='{}', expected='{}'", NativeSearch::Text(editor).c_str(), edited.c_str());
    Require(NativeSearch::Text(editor) == edited, "indent command must produce exact expected bytes");
    editor->Send(Undo);
    Require(NativeSearch::Text(editor) == original && !editor->Send(GetModify),
            "one Undo must restore original text and save point");
    editor->Send(Redo);
    Require(NativeSearch::Text(editor) == edited, "one Redo must restore the indent edit");
}
void ProtectedLineStarts(EditorControl* editor) {
    using enum Scintilla::Message;
    TestEditor::ProtectedStyle style(editor);
    editor->SetIndentationWidths(4, 2);
    editor->Send(SetUseTabs, 0);
    constexpr auto text = "abc\nxyz";
    bool intact = true;
    for (const auto command : {LineIndent, Tab}) {
        for (const bool block : {false, true}) {
            const int caret = block ? 1 : command == Tab ? 4 : 5;
            const int anchor = block ? 6 : caret;
            Reset(editor, text, anchor, caret);
            style.Protect(3);
            style.Protect(4);
            editor->Send(command);
            if (NativeSearch::Text(editor) != text || editor->Send(CanUndo) || editor->Send(GetModify) ||
                editor->Send(GetAnchor) != anchor || editor->Send(GetCurrentPos) != caret) {
                std::println(stderr, "Protected line start command={} block={} produced <{}>",
                             command == Tab ? "Tab" : "Indent", block, NativeSearch::Text(editor));
                intact = false;
            }
        }
    }
    Require(intact, "an unindented protected line start blocks the whole indentation command");
    Reset(editor, text, 6, 1);
    style.Protect(4);
    style.Protect(5);
    editor->IndentLines(true);
    History(editor, "  abc\n  xyz", text);
    Reset(editor, "a\n\nb", 0, 4);
    style.Protect(1);
    style.Protect(2);
    editor->IndentLines(true);
    History(editor, "  a\n\n  b", "a\n\nb");
    Reset(editor, "  a\nb", 0, 5);
    style.Protect(3);
    style.Protect(4);
    editor->IndentLines(false);
    History(editor, "a\nb", "  a\nb");
}
void CurrentLineIndent(EditorControl* editor) {
    using enum Scintilla::Message;
    editor->SetIndentationWidths(4, 2);
    editor->Send(SetUseTabs, 0);
    Reset(editor, "abc\nxyz", 1, 1);
    editor->Send(AddSelection, 2, 2);
    editor->IndentLines(true);
    History(editor, "  abc\nxyz", "abc\nxyz");
    editor->Send(Undo);
    Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNCaret, 0) == 1 &&
                editor->Send(GetSelectionNCaret, 1) == 2,
            "Undo restores both carets on the same line after one indentation step");
    Reset(editor, "abc\nxyz", 1, 1);
    editor->Send(AddSelection, 5, 5);
    editor->Send(AddSelection, 2, 2);
    editor->IndentLines(true);
    Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 0,
            "merging nonadjacent carets on the same line keeps their line primary");
    History(editor, "  abc\n  xyz", "abc\nxyz");
    for (const bool forwards : {false, true}) {
        const auto* before = forwards ? "abc\nxyz" : "  abc\n  xyz";
        const auto* after = forwards ? "  abc\n  xyz" : "abc\nxyz";
        const auto second = forwards ? 4 : 6;
        Reset(editor, before, 0, 0);
        editor->Send(AddSelection, second, second);
        editor->IndentLines(forwards);
        History(editor, after, before);
        editor->Send(Undo);
        Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionEmpty) &&
                    editor->Send(GetSelectionNCaret, 0) == 0 && editor->Send(GetSelectionNCaret, 1) == second,
                "Undo restores both line-start carets");
        for (const int pos : {0, 2}) {
            Reset(editor, before, pos, pos);
            editor->IndentLines(forwards);
            Require(editor->Send(CanUndo), "current line indentation creates an edit");
            editor->Send(Undo);
            NativeSearch::Selection(editor, pos, pos, "Undo returns to the original current-line caret");
        }
    }
    Reset(editor, "abc\nxyz", 1, 1);
    editor->IndentLines(false);
    NativeSearch::Selection(editor, 1, 1, "no-op unindent preserves the insertion point");
    editor->Send(SetReadOnly, 1);
    editor->IndentLines(true);
    editor->Send(SetReadOnly, 0);
    NativeSearch::Selection(editor, 1, 1, "read-only indent preserves the insertion point");
}
void SelectedLineIndent(EditorControl* editor) {
    using enum Scintilla::Message;
    editor->SetIndentationWidths(4, 2);
    editor->Send(SetUseTabs, 0);
    for (const bool reverse : {false, true}) {
        for (const bool forwards : {true, false}) {
            const auto before = forwards ? "abc\nxyz" : "  abc\nxyz";
            const auto after = forwards ? "  abc\nxyz" : "abc\nxyz";
            const auto end = forwards ? 2 : 4;
            Reset(editor, before, reverse ? end : 0, reverse ? 0 : end);
            editor->IndentLines(forwards);
            History(editor, after, before);
            const auto next = forwards ? 6 : 4;
            Require(editor->Send(GetAnchor) == (reverse ? next : 0) &&
                        editor->Send(GetCurrentPos) == (reverse ? 0 : next),
                    "a single selected prefix indents its row and keeps its direction");
            editor->Send(Undo);
            Require(editor->Send(GetAnchor) == (reverse ? end : 0) &&
                        editor->Send(GetCurrentPos) == (reverse ? 0 : end),
                    "Undo restores the selected prefix");
        }
    }
    Reset(editor, "abcd\nxyz", 1, 2);
    editor->Send(AddSelection, 4, 3);
    editor->Send(AddSelection, 5, 5);
    editor->IndentLines(true);
    History(editor, "  abcd\n  xyz", "abcd\nxyz");
    editor->Send(Undo);
    Require(editor->Send(GetSelections) == 3 && editor->Send(GetSelectionNCaret, 2) == 5,
            "Undo restores two disjoint selections and a line-start caret");
}
void OverlappingBlocks(EditorControl* editor) {
    using enum Scintilla::Message;
    editor->SetIndentationWidths(4, 2);
    editor->Send(SetUseTabs, 0);
    editor->Send(SetTabIndents, 1);
    for (const auto command : {Tab, BackTab}) {
        constexpr auto original = "  A\n    BC\n  D\nend";
        const auto expected = command == Tab ? "    A\n      BC\n    D\nend" : "A\n  BC\nD\nend";
        for (const bool reverse : {false, true}) {
            Reset(editor, original, 0, 6);
            editor->Send(AddSelection, reverse ? 8 : 14, reverse ? 14 : 8);
            editor->Send(command);
            History(editor, expected, original);
            const auto end = editor->Send(PositionFromLine, 3);
            Require(editor->Send(GetSelections) == 1 && editor->Send(GetCurrentPos) == (reverse ? 0 : end) &&
                        editor->Send(GetAnchor) == (reverse ? end : 0),
                    "the merged block follows the primary selection direction");
            editor->Send(Undo);
            Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                        editor->Send(GetSelectionNCaret, 0) == 6 && editor->Send(GetCurrentPos) == (reverse ? 8 : 14),
                    "Undo restores both disjoint ranges");
        }
    }
    Reset(editor, "A\nBCDE\nF\nend", 0, 3);
    editor->Send(AddSelection, 10, 10);
    editor->Send(AddSelection, 8, 5);
    editor->Send(Tab);
    History(editor, "  A\n  BCDE\n  F\ne   nd", "A\nBCDE\nF\nend");
    Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 0,
            "merging blocks preserves independent inline Tab insertions");
}
void WholeLineIndent(EditorControl* editor) {
    using enum Scintilla::Message;
    constexpr auto lines = std::to_underlying(Scintilla::SelectionMode::Lines);
    editor->SetIndentationWidths(4, 2);
    editor->Send(SetUseTabs, 0);
    Reset(editor, "abc\nxyz", 1, 1);
    editor->Send(SetSelectionMode, lines);
    editor->IndentLines(true);
    History(editor, "  abc\nxyz", "abc\nxyz");
    Require(editor->Send(GetSelectionMode) == lines && editor->Send(GetSelectionStart) == 0 &&
                editor->Send(GetSelectionEnd) == 5,
            "indent keeps the whole-line selection before its terminator");
    editor->IndentLines(false);
    Require(NativeSearch::Text(editor) == "abc\nxyz" && editor->Send(GetSelectionEnd) == 3,
            "unindent targets the same whole line");
    for (const bool tabIndents : {true, false}) {
        editor->Send(SetTabIndents, tabIndents);
        Reset(editor, "abc\nxyz", 1, 1);
        editor->Send(SetSelectionMode, lines);
        editor->Send(Tab);
        History(editor, "  abc\nxyz", "abc\nxyz");
        Require(editor->Send(GetSelectionMode) == lines && editor->Send(GetSelectionEnd) == 5,
                "Tab indents a whole line without replacing its contents");
        editor->Send(BackTab);
        Require(NativeSearch::Text(editor) == "abc\nxyz" && editor->Send(GetSelectionMode) == lines &&
                    editor->Send(GetSelectionEnd) == 3,
                "BackTab dedents the same whole line");
        Reset(editor, "abc\nxyz", 0, 3);
        editor->Send(Tab);
        History(editor, tabIndents ? "  \nxyz" : "    \nxyz", "abc\nxyz");
    }
    editor->Send(SetTabIndents, 1);
    for (const auto command : {LineIndent, Tab}) {
        for (const bool reverse : {false, true}) {
            constexpr auto original = "a\n  b\nc";
            Reset(editor, original, reverse ? 2 : 0, reverse ? 0 : 2);
            editor->Send(AddSelection, 6, 6);
            editor->Send(SetSelectionMode, lines);
            TestEditor::ProtectedStyle style(editor);
            if (reverse) style.Protect(2);
            editor->Send(command);
            History(editor, "  a\n  b\n  c", original);
            Require(editor->Send(GetSelectionMode) == lines && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetMainSelection) == 1 && editor->Send(GetSelectionNEnd, 0) == 4 &&
                        editor->Send(GetSelectionNCaret, 0) == (reverse ? 0 : 4),
                    "the secondary range still ends at the start of the excluded row");
            editor->Send(SetSavePoint);
            editor->Send(command == Tab ? BackTab : LineDedent);
            History(editor, original, "  a\n  b\n  c");
        }
    }
    for (const bool reverse : {false, true}) {
        Reset(editor, "a\n\n  xyz", reverse ? 2 : 0, reverse ? 0 : 2);
        editor->Send(SetSelectionMode, lines);
        editor->IndentLines(true);
        History(editor, "  a\n\n  xyz", "a\n\n  xyz");
        Require(editor->Send(GetSelectionMode) == lines && editor->Send(GetAnchor) == (reverse ? 4 : 0) &&
                    editor->Send(GetCurrentPos) == (reverse ? 0 : 4),
                "whole-line indentation includes a final empty row in either direction");
        editor->IndentLines(false);
        Require(NativeSearch::Text(editor) == "a\n\n  xyz", "unindent leaves the next row untouched");
    }
}
void RectangleLineIndent(EditorControl* editor) {
    using enum Scintilla::Message;
    editor->SetIndentationWidths(4, 2);
    editor->Send(SetUseTabs, 0);
    for (const bool reverse : {false, true}) {
        for (const int column : {0, 1}) {
            Reset(editor, "aa\nbb\ncc\nend", 0, 0);
            const auto anchor = (reverse ? 6 : 0) + column;
            const auto caret = (reverse ? 0 : 6) + column;
            editor->Send(SetRectangularSelectionAnchor, anchor);
            editor->Send(SetRectangularSelectionCaret, caret);
            editor->IndentLines(true);
            const auto check = [&] {
                Require(NativeSearch::Text(editor) == "  aa\n  bb\n  cc\nend",
                        "explicit Indent includes each rectangle row, even at column zero");
                Require(editor->Send(GetSelections) == 3 && editor->Send(GetSelectionEmpty) &&
                            editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Thin) &&
                            editor->Send(LineFromPosition, editor->Send(GetRectangularSelectionCaret)) ==
                                (reverse ? 0 : 2),
                        "explicit Indent retains all rectangle rows and their direction");
            };
            check();
            editor->Send(Undo);
            Require(NativeSearch::Text(editor) == "aa\nbb\ncc\nend" &&
                        editor->Send(GetRectangularSelectionAnchor) == anchor &&
                        editor->Send(GetRectangularSelectionCaret) == caret,
                    "Undo restores the original rectangle");
            editor->Send(Redo);
            check();
            editor->IndentLines(false);
            Require(NativeSearch::Text(editor) == "aa\nbb\ncc\nend" && editor->Send(GetSelections) == 3,
                    "Unindent acts on the same three rectangle rows after Redo");
        }
    }
}
void OverlappingBackspace(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto saved = editor->Send(GetBackSpaceUnIndents);
    editor->SetIndentationWidths(4, 4);
    editor->Send(SetUseTabs, 0);
    editor->Send(SetAdditionalSelectionTyping, 1);
    for (const auto policy : {2, 1}) {
        editor->Send(SetBackSpaceUnIndents, policy);
        for (const bool reverse : {false, true}) {
            const int first = reverse ? 10 : 8;
            const int second = reverse ? 8 : 10;
            Reset(editor, "keep\r\n    text", first, first);
            editor->Send(AddSelection, second, second);
            editor->Send(DeleteBack);
            History(editor, "keep\r\ntext", "keep\r\n    text");
            Require(editor->Send(GetSelections) == 1 && editor->Send(GetCurrentPos) == 6,
                    "overlapping Backspaces keep the preceding line break and one caret");
            editor->Send(Undo);
            Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNCaret, 0) == first &&
                        editor->Send(GetSelectionNCaret, 1) == second && editor->Send(GetMainSelection) == 1,
                    "Undo restores the original caret order before Backspace");
        }
    }
    editor->Send(SetBackSpaceUnIndents, 2);
    for (const bool reverse : {false, true}) {
        const int first = reverse ? 8 : 4;
        const int second = reverse ? 4 : 8;
        Reset(editor, "A\n      B", first, first);
        editor->Send(AddSelection, second, second);
        editor->Send(DeleteBack);
        History(editor, "A\n  B", "A\n      B");
        Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                    editor->Send(GetSelectionNCaret, 0) == (reverse ? 4 : 2) &&
                    editor->Send(GetSelectionNCaret, 1) == (reverse ? 2 : 4),
                "smart Backspace uses the original tab stops and retains selection order");
    }
    editor->Send(SetBackSpaceUnIndents, saved);
}
void VirtualBackspace(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto saved = editor->Send(GetBackSpaceUnIndents);
    const auto options = editor->Send(GetVirtualSpaceOptions);
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    editor->Send(SetAdditionalSelectionTyping, 1);
    editor->SetIndentationWidths(4, 4);
    editor->Send(SetUseTabs, 0);
    for (const bool reverse : {false, true}) {
        const int index = reverse ? 1 : 0;
        const auto check = [&](const char* text, int end, int physical, Message command, const char* expected,
                               int after, int space) {
            const int first = reverse ? physical : end;
            const int second = reverse ? end : physical;
            Reset(editor, text, first, first);
            editor->Send(AddSelection, second, second);
            editor->Send(SetSelectionNAnchorVirtualSpace, index, 3);
            editor->Send(SetSelectionNCaretVirtualSpace, index, 3);
            Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionEmpty),
                    "physical and virtual carets start independently");
            const auto matches = [&] {
                if (NativeSearch::Text(editor) != expected || editor->Send(GetSelections) != (space ? 2 : 1))
                    return false;
                const int remaining = space ? index : 0;
                return editor->Send(GetSelectionEmpty) && editor->Send(GetMainSelection) == (space ? 1 : 0) &&
                       editor->Send(GetSelectionNCaret, remaining) == after &&
                       editor->Send(GetSelectionNCaret, space ? 1 - index : 0) == after &&
                       !editor->Send(GetSelectionNCaretVirtualSpace, space ? 1 - index : 0) &&
                       editor->Send(GetSelectionNCaretVirtualSpace, remaining) == space &&
                       editor->Send(GetSelectionNAnchorVirtualSpace, remaining) == space;
            };
            editor->Send(command);
            Require(matches(), "Backspace moves virtual carets without an extra physical deletion");
            editor->Send(Undo);
            Require(NativeSearch::Text(editor) == text && !editor->Send(CanUndo) && !editor->Send(GetModify) &&
                        editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                        editor->Send(GetSelectionNCaret, index) == end &&
                        editor->Send(GetSelectionNCaretVirtualSpace, index) == 3 &&
                        editor->Send(GetSelectionNAnchorVirtualSpace, index) == 3 &&
                        editor->Send(GetSelectionNCaret, 1 - index) == physical &&
                        !editor->Send(GetSelectionNCaretVirtualSpace, 1 - index),
                    "Undo restores the original virtual and physical carets");
            editor->Send(Redo);
            Require(matches(), "Redo repeats only the physical deletion and virtual movement");
        };
        editor->Send(SetBackSpaceUnIndents, 0);
        check("abc\nxyz", 3, 4, DeleteBack, "abcxyz", 3, 0);
        check("abc\r\nxyz", 3, 5, DeleteBack, "abcxyz", 3, 0);
        check("abc\n", 3, 4, DeleteBack, "abc", 3, 2);
        for (const auto command : {DeleteBack, DeleteBackNotLine}) {
            editor->Send(SetBackSpaceUnIndents, 0);
            check("abc\nxyz", 3, 3, command, "ab\nxyz", 2, 2);
            editor->Send(SetBackSpaceUnIndents, 2);
            check("abc     ", 8, 8, command, "abc ", 4, 2);
            editor->Send(SetBackSpaceUnIndents, 1);
            check("      \nxyz", 6, 6, command, "    \nxyz", 4, 2);
            check("      \nxyz", 6, 2, command, "    \nxyz", 4, 2);
            check("a\r      \nxyz", 8, 8, command, "a\r    \nxyz", 6, 2);
            check("a\r      \nxyz", 8, 4, command, "a\r    \nxyz", 6, 2);
        }
    }
    for (const auto command : {DeleteBack, DeleteBackNotLine}) {
        constexpr auto original = "a\r      \nxyz";
        Reset(editor, original, 2, 2);
        editor->Send(AddSelection, 8, 8);
        editor->Send(AddSelection, 8, 8);
        editor->Send(SetSelectionNAnchorVirtualSpace, 2, 1);
        editor->Send(SetSelectionNCaretVirtualSpace, 2, 1);
        const bool join = command == DeleteBack;
        editor->Send(command);
        History(editor, join ? "a    \nxyz" : "a\r    \nxyz", original);
        Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                    editor->Send(GetSelectionNCaret, 0) == (join ? 1 : 2) &&
                    editor->Send(GetSelectionNCaret, 1) == (join ? 5 : 6) &&
                    !editor->Send(GetSelectionNCaretVirtualSpace, 1),
                "the row-start caret follows the original break and the last virtual column reaches the new end");
        editor->Send(Undo);
        Require(editor->Send(GetSelections) == 3 && editor->Send(GetSelectionNCaret, 0) == 2 &&
                    editor->Send(GetSelectionNCaretVirtualSpace, 2) == 1,
                "Undo restores the row start and the original single virtual column");
    }
    editor->Send(SetBackSpaceUnIndents, saved);
    editor->Send(SetVirtualSpaceOptions, options);
}
void CoincidentBackTab(EditorControl* editor) {
    using enum Scintilla::Message;
    editor->SetIndentationWidths(4, 2);
    editor->Send(SetTabIndents, 1);
    editor->Send(SetUseTabs, 0);
    editor->Send(SetAdditionalSelectionTyping, 1);
    const auto options = editor->Send(GetVirtualSpaceOptions);
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    for (const bool mixed : {false, true}) {
        const auto original = mixed ? "a\r      \nend" : "a\n      \nend";
        for (const bool tabs : {true, false}) {
            editor->Send(SetUseTabs, tabs);
            const auto expected =
                tabs ? (mixed ? "a\r\t\nend" : "a\n\t\nend") : (mixed ? "a\r    \nend" : "a\n    \nend");
            const auto end = tabs ? 3 : 6;
            for (const int index : {0, 1}) {
                const int first = index ? 4 : 8;
                const int second = index ? 8 : 4;
                Reset(editor, original, first, first);
                editor->Send(AddSelection, second, second);
                editor->Send(SetSelectionNAnchorVirtualSpace, index, 5);
                editor->Send(SetSelectionNCaretVirtualSpace, index, 5);
                editor->Send(BackTab);
                History(editor, expected, original);
                Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                            editor->Send(GetSelectionNCaret, index) == end &&
                            editor->Send(GetSelectionNCaretVirtualSpace, index) == 4 &&
                            editor->Send(GetSelectionNAnchorVirtualSpace, index) == 4 &&
                            editor->Send(GetSelectionNCaret, 1 - index) == end &&
                            !editor->Send(GetSelectionNCaretVirtualSpace, 1 - index),
                        "BackTab dedents once and moves the virtual caret to the preceding tab stop");
                editor->Send(Undo);
                Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                            editor->Send(GetSelectionNCaret, index) == 8 &&
                            editor->Send(GetSelectionNCaretVirtualSpace, index) == 5 &&
                            editor->Send(GetSelectionNCaret, 1 - index) == 4,
                        "Undo restores the shared indentation and both BackTab carets");
            }
        }
    }
    editor->Send(SetVirtualSpaceOptions, options);
    for (const bool dedent : {false, true}) {
        const auto original = dedent ? "      abcdef\nXYZ" : "abcdefghi\nXYZ";
        const int first = dedent ? 2 : 5;
        const int last = dedent ? 8 : 7;
        const int other = dedent ? 14 : 11;
        Reset(editor, original, first, first);
        editor->Send(AddSelection, other, other);
        editor->Send(AddSelection, last, last);
        editor->Send(BackTab);
        const auto check = [&] {
            Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 0 &&
                        editor->Send(GetCurrentPos) == 4 && editor->Send(GetSelectionNCaret, 1) == (dedent ? 11 : 10),
                    "BackTab merges coincident stops and keeps the intended primary caret");
        };
        check();
        if (dedent) {
            editor->Send(Undo);
            Require(NativeSearch::Text(editor) == original && editor->Send(GetSelections) == 3 &&
                        editor->Send(GetMainSelection) == 2,
                    "Undo restores all three original carets");
            editor->Send(Redo);
            check();
        } else {
            Require(!editor->Send(CanUndo), "movement-only BackTab creates no edit");
        }
        editor->Send(Clear);
        Require(NativeSearch::Text(editor) == (dedent ? "    bcdef\nYZ" : "abcdfghi\nYZ"),
                "Delete after BackTab removes only one character at a shared stop");
    }
    for (const auto command : {Tab, BackTab}) {
        const bool back = command == BackTab;
        const auto original = back ? "abcdefghi" : "    abc";
        const int first = back ? 5 : 1;
        Reset(editor, original, first, first);
        editor->Send(AddSelection, first + 2, first + 2);
        editor->Send(SetReadOnly, 1);
        editor->Send(command);
        Require(editor->Send(GetSelections) == 1 && editor->Send(GetCurrentPos) == (back ? 4 : 0),
                "read-only Tab and BackTab retain one caret at the shared stop");
        editor->Send(SetReadOnly, 0);
        Require(!editor->Send(CanUndo) && !editor->Send(GetModify), "read-only Tab only moves the carets");
        editor->Send(Clear);
        History(editor, back ? "abcdfghi" : "   abc", original);
    }
}
void ReplaceOnlyRowWithTab(EditorControl* editor, bool rectangle, bool reverse) {
    using enum Scintilla::Message;
    const auto anchor = reverse ? 3 : 0;
    const auto caret = reverse ? 0 : 3;
    for (const bool tabIndents : {false, true}) {
        editor->Send(SetTabIndents, tabIndents);
        for (const bool literal : {false, true}) {
            editor->Send(SetUseTabs, literal);
            Reset(editor, "abc", anchor, caret);
            if (rectangle) {
                editor->Send(SetRectangularSelectionAnchor, anchor);
                editor->Send(SetRectangularSelectionCaret, caret);
            }
            const auto marker = editor->Send(MarkerAdd, 0, 1);
            const std::string padding = tabIndents ? "  " : literal ? "\t" : "    ";
            const auto check = [&] {
                Require(editor->Send(MarkerLineFromHandle, marker) == 0 && NativeSearch::Text(editor) == padding &&
                            editor->Send(GetSelectionEmpty) && editor->Send(GetCurrentPos) == std::ssize(padding),
                        "Tab replaces the only row and retains its bookmark and final caret");
            };
            editor->Send(Tab);
            check();
            editor->Send(Undo);
            Require(NativeSearch::Text(editor) == "abc" && !editor->Send(CanUndo) && !editor->Send(GetModify) &&
                        editor->Send(GetAnchor) == anchor && editor->Send(GetCurrentPos) == caret &&
                        editor->Send(MarkerLineFromHandle, marker) == 0,
                    "Undo restores the only row, selection direction and bookmark before Tab");
            editor->Send(Redo);
            check();
            editor->Send(MarkerDeleteHandle, marker);
        }
    }
}

void AdjacentIndentReplacements(EditorControl* editor) {
    using enum Scintilla::Message;
    editor->SetIndentationWidths(4, 2);
    editor->Send(SetTabIndents, 1);
    for (const bool literal : {true, false}) {
        editor->Send(SetUseTabs, literal);
        for (const bool reverse : {true, false}) {
            Reset(editor, "XY!", reverse ? 2 : 0, 1);
            editor->Send(AddSelection, 1, reverse ? 0 : 2);
            editor->Send(Tab);
            const auto check = [&] {
                Require(NativeSearch::Text(editor) == (literal ? "  \t!" : "    !") &&
                            editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                            editor->Send(GetSelectionNCaret, reverse) == 2 &&
                            editor->Send(GetSelectionNCaret, !reverse) == (literal ? 3 : 4),
                        "adjacent Tab replacements keep both indentation stops in either creation order");
            };
            check();
            editor->Send(Undo);
            Require(NativeSearch::Text(editor) == "XY!" && !editor->Send(CanUndo) &&
                        editor->Send(GetSelectionNAnchor, 0) == (reverse ? 2 : 0) &&
                        editor->Send(GetSelectionNAnchor, 1) == (reverse ? 0 : 2),
                    "one Undo restores the adjacent selections and their directions");
            editor->Send(Redo);
            check();
        }
    }
    // One indentation step can cross several hard tab stops.
    editor->SetIndentationWidths(4, 6);
    editor->Send(SetUseTabs, 1);
    Reset(editor, "XY!\nAB!", 2, 1);
    editor->Send(AddSelection, 5, 4);
    editor->Send(AddSelection, 1, 0);
    editor->Send(AddSelection, 5, 6);
    editor->Send(Tab);
    History(editor, "\t  \t\t!\n\t  \t\t!", "XY!\nAB!");
    Require(editor->Send(GetSelections) == 4 && editor->Send(GetSelectionNCaret, 0) == 5 &&
                editor->Send(GetSelectionNCaret, 1) == 10 && editor->Send(GetSelectionNCaret, 2) == 3 &&
                editor->Send(GetSelectionNCaret, 3) == 12,
            "Tab extends each row independently and retains both stops in creation order");
}

void MixedEndingIndent(EditorControl* editor) {
    using enum Scintilla::Message;
    AdjacentIndentReplacements(editor);
    editor->SetIndentationWidths(4, 2);
    for (const bool reverse : {false, true}) {
        ReplaceOnlyRowWithTab(editor, false, reverse);
        ReplaceOnlyRowWithTab(editor, true, reverse);
    }
    editor->Send(SetUseTabs, 0);
    editor->Send(SetTabIndents, 1);
    for (const bool reverse : {false, true}) {
        Reset(editor, "abc", reverse ? 3 : 0, reverse ? 0 : 3);
        editor->Send(AddSelection, 3, 3);
        const auto mark = editor->Send(MarkerAdd, 0, 1);
        editor->Send(Tab);
        const auto check = [&] {
            Require(editor->Send(MarkerLineFromHandle, mark) == 0 && NativeSearch::Text(editor) == "    " &&
                        editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNCaret, 0) == 2 &&
                        editor->Send(GetCurrentPos) == 4,
                    "Tab retains the only row's bookmark with a trailing caret");
        };
        check();
        editor->Send(Undo);
        Require(NativeSearch::Text(editor) == "abc" && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetSelectionNAnchor, 0) == (reverse ? 3 : 0) &&
                    editor->Send(GetSelectionNCaret, 0) == (reverse ? 0 : 3) && editor->Send(GetCurrentPos) == 3 &&
                    editor->Send(MarkerLineFromHandle, mark) == 0,
                "Undo restores the directed full selection, trailing caret and bookmark");
        editor->Send(Redo);
        check();
        editor->Send(MarkerDeleteHandle, mark);
    }
    for (const auto command : {Tab, BackTab, LineIndent, LineDedent}) {
        Reset(editor, "    ", 2, 2);
        const auto only = editor->Send(MarkerAdd, 0, 1);
        editor->Send(command);
        History(editor, command == Tab || command == LineIndent ? "      " : "  ", "    ");
        Require(editor->Send(MarkerLineFromHandle, only) == 0,
                "rewriting the only row's indentation keeps its bookmark across Undo and Redo");
        editor->Send(MarkerDeleteHandle, only);
        constexpr auto original = "A\r    \nB";
        Reset(editor, original, 3, 3);
        const auto row = editor->Send(MarkerAdd, 1, 1);
        const auto following = editor->Send(MarkerAdd, 2, 1);
        const auto check = [&] {
            Require(editor->Send(MarkerLineFromHandle, row) == 1 && editor->Send(MarkerLineFromHandle, following) == 2,
                    "rewriting a whitespace-only row keeps the bookmarks on their own lines");
        };
        editor->Send(command);
        check();
        History(editor, command == Tab || command == LineIndent ? "A\r      \nB" : "A\r  \nB", original);
        check();
        editor->Send(Undo);
        check();
        editor->Send(MarkerDeleteHandle, row);
        editor->Send(MarkerDeleteHandle, following);
    }
    for (const auto command : {Tab, BackTab}) {
        constexpr auto original = "A\r    \nB";
        Reset(editor, original, 0, 0);
        editor->Send(SetRectangularSelectionAnchor, 0);
        editor->Send(SetRectangularSelectionCaret, 7);
        const auto row = editor->Send(MarkerAdd, 1, 1);
        editor->Send(command);
        History(editor, command == Tab ? "  A\r      \n  B" : "A\r  \nB", original);
        Require(editor->Send(GetSelections) == 3 && editor->Send(MarkerLineFromHandle, row) == 1 &&
                    editor->Send(GetSelectionNCaret, 1) == (command == Tab ? 10 : 4),
                "the middle column caret stays on its whitespace-only row");
        editor->Send(MarkerDeleteHandle, row);
    }
    Reset(editor, "A\r X \nB", 3, 4);
    const auto middle = editor->Send(MarkerAdd, 1, 1);
    editor->Send(Tab);
    History(editor, "A\r    \nB", "A\r X \nB");
    Require(editor->Send(MarkerLineFromHandle, middle) == 1,
            "Tab preserves the bookmark when the selection exposes trailing whitespace");
    editor->Send(MarkerDeleteHandle, middle);
    const auto saved = editor->Send(GetBackSpaceUnIndents);
    editor->Send(SetBackSpaceUnIndents, 1);
    for (const auto command : {DeleteBack, DeleteBackNotLine}) {
        for (const bool column : {false, true}) {
            // Equal space prefixes align the column even with a proportional font.
            constexpr auto original = "  A\r    \n  B";
            Reset(editor, original, 6, 6);
            if (column) {
                editor->Send(SetRectangularSelectionAnchor, 2);
                editor->Send(SetRectangularSelectionCaret, 11);
                Require(editor->Send(GetSelectionEmpty) && editor->Send(GetSelectionNCaret, 1) == 6,
                        "the column has an empty caret inside the indentation");
            }
            const auto row = editor->Send(MarkerAdd, 1, 1);
            editor->Send(command);
            History(editor, column ? "A\r  \nB" : "  A\r  \n  B", original);
            Require(editor->Send(MarkerLineFromHandle, row) == 1 &&
                        editor->Send(GetSelectionNCaret, column ? 1 : 0) == (column ? 4 : 6),
                    "partial Backspace unindent preserves the row's bookmark and caret");
            editor->Send(Undo);
            Require(editor->Send(MarkerLineFromHandle, row) == 1 && bool(editor->Send(SelectionIsRectangle)) == column,
                    "Undo restores the partially unindented row with its original selection shape");
            editor->Send(MarkerDeleteHandle, row);
        }
        constexpr auto original = "p\nA\r    \nB";
        Reset(editor, original, 2, 2);
        editor->Send(AddSelection, 8, 8);
        const auto row = editor->Send(MarkerAdd, 2, 1);
        editor->Send(command);
        History(editor, command == DeleteBack ? "pA\r  \nB" : "p\nA\r  \nB", original);
        Require(editor->Send(MarkerLineFromHandle, row) == (command == DeleteBack ? 1 : 2) &&
                    editor->Send(GetCurrentPos) == (command == DeleteBack ? 5 : 6),
                "the unindented row follows a simultaneous edit to an earlier newline");
        editor->Send(MarkerDeleteHandle, row);
        Reset(editor, original, 8, 8);
        TestEditor::ProtectedStyle locked(editor);
        locked.Protect(4);
        editor->Send(command);
        Require(NativeSearch::Text(editor) == original && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "rejected Backspace cannot leave a temporary separator in history");
    }
    editor->Send(SetBackSpaceUnIndents, saved);
    for (const auto command : {Tab, BackTab}) {
        constexpr auto original = "A\r    \nB";
        Reset(editor, original, 3, 3);
        editor->Send(AddSelection, 5, 5);
        editor->Send(command);
        History(editor, command == Tab ? "A\r      \nB" : "A\r  \nB", original);
        Require(editor->Send(GetSelections) == 1 && editor->Send(GetCurrentPos) == (command == Tab ? 8 : 4),
                "two carets in one indentation move to the same new stop");
        editor->Send(Undo);
        Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                    editor->Send(GetSelectionNCaret, 0) == 3 && editor->Send(GetSelectionNCaret, 1) == 5,
                "Undo restores both indentation carets and the main selection");
    }
    Reset(editor, "    abc\n    xyz", 1, 1);
    editor->Send(AddSelection, 10, 10);
    editor->Send(AddSelection, 3, 3);
    editor->Send(BackTab);
    History(editor, "  abc\n  xyz", "    abc\n    xyz");
    Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 0 &&
                editor->Send(GetSelectionNCaret, 0) == 2 && editor->Send(GetSelectionNCaret, 1) == 8,
            "nonadjacent carets in the same indentation retain the primary row");
    for (const bool replace : {false, true}) {
        const auto original = replace ? "aXbcYde" : "abcde";
        for (const bool reverse : {false, true}) {
            const int left = 1;
            const int right = replace ? 4 : 3;
            const auto first = reverse ? right : left;
            const auto second = reverse ? left : right;
            Reset(editor, original, first, first + replace);
            editor->Send(AddSelection, second + replace, second);
            editor->Send(Tab);
            History(editor, "a   bc  de", original);
            Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                        editor->Send(GetSelectionNCaret, 0) == (reverse ? 8 : 4) &&
                        editor->Send(GetSelectionNCaret, 1) == (reverse ? 4 : 8),
                    "inline Tab reaches both stops and restores selection order after Redo");
            editor->Send(Undo);
            Require(editor->Send(GetSelectionNAnchor, 0) == first && editor->Send(GetSelectionNAnchor, 1) == second &&
                        editor->Send(GetCurrentPos) == second + replace,
                    "Undo restores the original carets or ranges in creation order");
        }
    }
    for (const bool literal : {false, true}) {
        editor->Send(SetUseTabs, literal);
        for (const bool reverse : {false, true}) {
            Reset(editor, "aXY!", reverse ? 3 : 1, reverse ? 1 : 3);
            editor->Send(AddSelection, 3, 3);
            editor->Send(Tab);
            History(editor, literal ? "a\t\t!" : "a       !", "aXY!");
            Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                        editor->Send(GetSelectionNCaret, 0) == (literal ? 2 : 4) &&
                        editor->Send(GetSelectionNCaret, 1) == (literal ? 3 : 8),
                    "Tab reaches the next stop again at the trailing caret");
            editor->Send(Undo);
            Require(editor->Send(GetSelectionNAnchor, 0) == (reverse ? 3 : 1) &&
                        editor->Send(GetSelectionNCaret, 0) == (reverse ? 1 : 3) && editor->Send(GetCurrentPos) == 3,
                    "Undo restores the direction and the trailing caret");
        }
        Reset(editor, "aXY!", 3, 2);
        editor->Send(AddSelection, 3, 3);
        editor->Send(AddSelection, 2, 1);
        editor->Send(Tab);
        History(editor, literal ? "a\t\t\t!" : "a           !", "aXY!");
        Require(editor->Send(GetSelections) == 3 && editor->Send(GetMainSelection) == 2 &&
                    editor->Send(GetSelectionNCaret, 0) == (literal ? 3 : 8) &&
                    editor->Send(GetSelectionNCaret, 1) == (literal ? 4 : 12) &&
                    editor->Send(GetSelectionNCaret, 2) == (literal ? 2 : 4),
                "Tab keeps adjacent ranges and a trailing caret in creation order");
    }
    editor->Send(SetUseTabs, 0);
    for (const auto command : {LineDedent, BackTab}) {
        Reset(editor, "A\r  \nB", 4, 4);
        editor->Send(command);
        History(editor, "A\r\n\nB", "A\r  \nB");
        Require(editor->Send(GetLineCount) == 3 && editor->Send(GetCurrentPos) == 3,
                "complete unindent leaves the caret on the retained blank row");
        Reset(editor, "A\r\t\nB", 3, 3);
        editor->Send(command);
        History(editor, "A\r  \nB", "A\r\t\nB");
        Reset(editor, "A\r  \n  B\r \nC", 10, 2);
        editor->Send(command);
        History(editor, "A\r\n\nB\r\n\nC", "A\r  \n  B\r \nC");
        Require(editor->Send(GetAnchor) == 8 && editor->Send(GetCurrentPos) == 3,
                "reverse block unindent covers only the requested rows and keeps its direction");
        Reset(editor, "A\r  \nB", 0, 2);
        editor->Send(command);
        Require(NativeSearch::Text(editor) == "A\r  \nB" && !editor->Send(CanUndo),
                "a column-zero block endpoint excludes the next row and its line breaks");
    }
    editor->Send(SetTabIndents, 0);
    Reset(editor, "A\r  \nB", 4, 4);
    editor->Send(BackTab);
    Require(NativeSearch::Text(editor) == "A\r  \nB" && !editor->Send(CanUndo),
            "a movement-only BackTab keeps the mixed endings intact");
    editor->Send(SetTabIndents, 1);
    Reset(editor, "A\r  \nB", 0, 0);
    editor->Send(SetRectangularSelectionAnchor, 0);
    editor->Send(SetRectangularSelectionCaret, 5);
    editor->IndentLines(false);
    History(editor, "A\r\n\nB", "A\r  \nB");
    Require(editor->Send(GetSelections) == 3, "rectangle unindent retains the intermediate blank row");
    for (const bool reverse : {false, true}) {
        for (const bool tabIndents : {true, false}) {
            editor->Send(SetTabIndents, tabIndents);
            Reset(editor, "A\rX\n  B", reverse ? 3 : 2, reverse ? 2 : 3);
            const auto marker = editor->Send(MarkerAdd, 1, 1);
            editor->Send(Tab);
            Require(editor->Send(MarkerLineFromHandle, marker) == 1, "Tab keeps the selected row's marker");
            History(editor, tabIndents ? "A\r  \n  B" : "A\r    \n  B", "A\rX\n  B");
            Require(editor->Send(MarkerLineFromHandle, marker) == 1, "Redo keeps the selected row's marker");
            editor->Send(MarkerDeleteHandle, marker);
            const auto pos = tabIndents ? 4 : 6;
            NativeSearch::Selection(editor, pos, pos, "Tab replacement stays on the selected mixed-ending row");
        }
    }
    for (const bool tabIndents : {false, true}) {
        editor->Send(SetTabIndents, tabIndents);
        for (const bool literal : {true, false}) {
            editor->Send(SetUseTabs, literal);
            Reset(editor, "A\rX\nB\rY\nC", 3, 2);
            editor->Send(AddSelection, 7, 6);
            const auto first = editor->Send(MarkerAdd, 1, 1);
            const auto second = editor->Send(MarkerAdd, 3, 1);
            const auto checkMarkers = [&] {
                Require(editor->Send(MarkerLineFromHandle, first) == 1 &&
                            editor->Send(MarkerLineFromHandle, second) == 3,
                        "Tab and its history keep both mixed-ending row markers");
            };
            editor->Send(Tab);
            checkMarkers();
            const std::string padding = tabIndents ? "  " : literal ? "\t" : "    ";
            History(editor, "A\r" + padding + "\nB\r" + padding + "\nC", "A\rX\nB\rY\nC");
            checkMarkers();
            const auto length = std::ssize(padding);
            Require(editor->Send(GetSelectionNCaret, 0) == 2 + length &&
                        editor->Send(GetSelectionNCaret, 1) == 5 + 2 * length,
                    "Tab restores both lone CR separators and follows each insertion");
            editor->Send(Undo);
            checkMarkers();
            editor->Send(MarkerDeleteHandle, first);
            editor->Send(MarkerDeleteHandle, second);
        }
    }
    Reset(editor, "AB\rXY\nCD", 0, 0);
    editor->Send(SetRectangularSelectionAnchor, 0);
    editor->Send(SetRectangularSelectionCaret, 8);
    editor->Send(Tab);
    History(editor, "  \r  \n  ", "AB\rXY\nCD");
    Require(editor->Send(GetSelections) == 3, "Tab replaces every rectangular row in place");
}
void RectangleTab(EditorControl* editor) {
    using enum Scintilla::Message;
    editor->SetIndentationWidths(8, 2);
    editor->Send(SetUseTabs, 0);
    editor->Send(SetTabIndents, 1);
    for (const bool reverse : {false, true}) {
        for (const auto command : {Tab, BackTab}) {
            Reset(editor, "   A\n\tB\n   C", 0, 0);
            editor->Send(SetRectangularSelectionAnchor, reverse ? 11 : 3);
            editor->Send(SetRectangularSelectionCaret, reverse ? 3 : 11);
            if (command == Tab) {
                editor->Send(SetReadOnly, 1);
                editor->Send(Tab);
                editor->Send(SetReadOnly, 0);
                Require(editor->Send(SelectionIsRectangle) &&
                            editor->Send(GetRectangularSelectionCaret) == (reverse ? 3 : 11) && !editor->Send(CanUndo),
                        "read-only Tab keeps the original rectangle");
            }
            editor->Send(command);
            const auto check = [&] {
                const auto middle = editor->Send(GetLineIndentPosition, 1);
                const auto expected = command == Tab ? "    A\n          B\n    C" : " A\n      B\n C";
                Require(NativeSearch::Text(editor) == expected, "each row uses its own indentation step");
                Require(editor->Send(GetSelections) == 3 && editor->Send(GetSelectionEmpty) &&
                            editor->Send(GetSelectionNCaret, 1) == middle,
                        "the middle column caret follows its own indent across a wide tab");
            };
            check();
            editor->Send(Undo);
            Require(NativeSearch::Text(editor) == "   A\n\tB\n   C" && editor->Send(SelectionIsRectangle) &&
                        editor->Send(GetRectangularSelectionCaret) == (reverse ? 3 : 11),
                    "Undo restores the rectangle and original tab");
            editor->Send(Redo);
            check();
        }
    }
    Reset(editor, "a1\nb2\nc3", 0, 0);
    editor->Send(SetRectangularSelectionAnchor, 1);
    editor->Send(SetRectangularSelectionCaret, 8);
    editor->Send(Tab);
    History(editor, "a       \nb       \nc       ", "a1\nb2\nc3");
    Require(editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Thin) &&
                editor->Send(GetSelections) == 3 && editor->Send(GetSelectionNCaret, 1) == 17,
            "aligned replacement keeps thin column carets after Redo");
}
void VirtualTab(EditorControl* editor) {
    using enum Scintilla::Message;
    editor->SetIndentationWidths(4, 2);
    editor->Send(SetTabIndents, 0);
    for (const bool literal : {false, true}) {
        editor->Send(SetUseTabs, literal);
        for (const bool reverse : {false, true}) {
            Reset(editor, "x     !\nx\nx     !", 0, 0);
            editor->Send(SetRectangularSelectionAnchor, reverse ? 16 : 6);
            editor->Send(SetRectangularSelectionCaret, reverse ? 6 : 16);
            Require(editor->Send(GetSelectionNCaretVirtualSpace, 1) == 5,
                    "short middle row starts five virtual spaces past x");
            editor->Send(Tab);
            const auto after = literal ? "x     \t!\nx     \t\nx     \t!" : "x       !\nx       \nx       !";
            History(editor, after, "x     !\nx\nx     !");
            Require(editor->Send(GetSelections) == 3 && !editor->Send(GetSelectionNCaretVirtualSpace, 1) &&
                        editor->Send(GetSelectionNCaret, 1) == editor->Send(GetLineEndPosition, 1),
                    "the middle caret follows Tab at the original virtual column");
            editor->Send(Undo);
            Require(editor->Send(GetSelectionNCaretVirtualSpace, 1) == 5,
                    "one Undo restores the short row's virtual column");
            editor->Send(BackTab);
            Require(editor->Send(GetSelectionNCaretVirtualSpace, 1) == 3 &&
                        editor->Send(GetSelectionNAnchorVirtualSpace, 1) == 3 &&
                        editor->Send(GetSelectionNCaret, 1) == 9 &&
                        editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Thin) &&
                        !editor->Send(CanUndo),
                    "BackTab from column six keeps the short row at column four");
        }
    }
    const auto options = editor->Send(GetVirtualSpaceOptions);
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    for (const bool literal : {false, true}) {
        editor->Send(SetUseTabs, literal);
        Reset(editor, "x\nnext", 1, 1);
        editor->Send(SetSelectionNAnchorVirtualSpace, 0, 5);
        editor->Send(SetSelectionNCaretVirtualSpace, 0, 5);
        editor->Send(Tab);
        History(editor, literal ? "x     \t\nnext" : "x       \nnext", "x\nnext");
        Require(editor->Send(GetColumn, editor->Send(GetCurrentPos)) == 8 &&
                    !editor->Send(GetSelectionNCaretVirtualSpace, 0),
                "stream Tab uses the virtual column before inserting a tab or spaces");
        editor->Send(Undo);
        Require(editor->Send(GetSelectionNCaretVirtualSpace, 0) == 5, "Undo restores stream virtual space");
        for (const bool reverse : {false, true}) {
            Reset(editor, "  \nend", 2, 2);
            editor->Send(SetSelectionNAnchorVirtualSpace, 0, reverse ? 3 : 1);
            editor->Send(SetSelectionNCaretVirtualSpace, 0, reverse ? 3 : 1);
            editor->Send(AddSelection, 2, 2);
            editor->Send(SetSelectionNAnchorVirtualSpace, 1, reverse ? 1 : 3);
            editor->Send(SetSelectionNCaretVirtualSpace, 1, reverse ? 1 : 3);
            editor->Send(Tab);
            History(editor, literal ? "   \t  \t\nend" : "        \nend", "  \nend");
            Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                        editor->Send(GetSelectionNCaret, reverse) == 4 &&
                        editor->Send(GetSelectionNCaret, !reverse) == (literal ? 7 : 8),
                    "Tab preserves both virtual stops on the same blank row");
            editor->Send(Undo);
            Require(editor->Send(GetSelectionNCaretVirtualSpace, reverse) == 1 &&
                        editor->Send(GetSelectionNCaretVirtualSpace, !reverse) == 3,
                    "Undo restores both virtual columns on the blank row");
            editor->Send(SetTabIndents, 1);
            editor->Send(Tab);
            History(editor, literal ? "\t  \nend" : "      \nend", "  \nend");
            Require(editor->Send(GetSelections) == 1 && editor->Send(GetColumn, editor->Send(GetCurrentPos)) == 6,
                    "Tab indents once from the furthest virtual column");
            editor->Send(Undo);
            Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                        editor->Send(GetSelectionNCaretVirtualSpace, reverse) == 1 &&
                        editor->Send(GetSelectionNCaretVirtualSpace, !reverse) == 3,
                    "Undo restores both virtual indentation carets");
            editor->Send(SetTabIndents, 0);
        }
    }
    editor->Send(SetTabIndents, 1);
    Reset(editor, "  \nend", 1, 1);
    editor->Send(AddSelection, 4, 4);
    editor->Send(AddSelection, 2, 2);
    editor->Send(SetSelectionNAnchorVirtualSpace, 2, 3);
    editor->Send(SetSelectionNCaretVirtualSpace, 2, 3);
    editor->Send(Tab);
    History(editor, "\t  \ne\tnd", "  \nend");
    Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 0 &&
                editor->Send(GetCurrentPos) == 3 && editor->Send(GetSelectionNCaret, 1) == 6,
            "merging physical and virtual indentation carets keeps the main row and creation order");
    editor->Send(Undo);
    Require(editor->Send(GetSelections) == 3 && editor->Send(GetMainSelection) == 2 &&
                editor->Send(GetSelectionNCaretVirtualSpace, 2) == 3,
            "Undo restores the virtual main caret and the other two carets");
    Reset(editor, "a\r  \nb", 4, 4);
    editor->Send(SetSelectionNAnchorVirtualSpace, 0, 4);
    editor->Send(SetSelectionNCaretVirtualSpace, 0, 4);
    editor->Send(BackTab);
    Require(NativeSearch::Text(editor) == "a\r  \nb" && !editor->Send(CanUndo) &&
                editor->Send(GetSelectionNCaretVirtualSpace, 0) == 2,
            "BackTab in virtual space leaves blank indentation and mixed line endings untouched");
    editor->Send(SetVirtualSpaceOptions, options);
}
void NativeTabStops(EditorFrame* frame, const std::filesystem::path& path) {
    using enum Scintilla::Message;
    TestFiles::WriteBytes(path, "seed");
    const EncodingChoice gbk(FileEncoding::Gbk, false, true);
    Require(frame->OpenRestartDocument(TestFiles::Filename(path), gbk, {}, false, 0, 0).status == OpenStatus::Opened,
            "open a GBK document for tab stops");
    auto* editor = frame->Editor();
    editor->SetIndentationWidths(4, 2);
    editor->Send(SetUseTabs, 0);
    editor->Send(SetTabIndents, 1);
    const auto reset = [&](std::string_view text, NativeByteRanges bytes, intptr_t anchor, intptr_t caret) {
        editor->Send(TargetWholeDocument);
        editor->ReplaceTargetWithNativeBytes(text, std::move(bytes));
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        editor->Send(SetSel, anchor, caret);
    };
    reset("\x81Z!", {{0, 2}}, 2, 2);
    editor->Send(Tab);
    NativeSearch::Selection(editor, 5, 5, "Tab after a GBK pair advances three spaces to column four");
    History(editor, "\x81Z   !", "\x81Z!");
    reset("\x81Z", {{0, 2}}, 2, 2);
    editor->Send(SetSelectionNAnchorVirtualSpace, 0, 5);
    editor->Send(SetSelectionNCaretVirtualSpace, 0, 5);
    editor->Send(BackTab);
    Require(editor->Send(GetCurrentPos) == 2 && editor->Send(GetSelectionNCaretVirtualSpace, 0) == 3 &&
                !editor->Send(CanUndo),
            "the previous stop in virtual space counts a GBK pair as one column");
    editor->Send(Tab);
    History(editor, "\x81Z       ", "\x81Z");
    reset("\x81Zxy\nx\x81Z!", {{0, 2}, {6, 8}}, 4, 2);
    editor->Send(AddSelection, 8, 8);
    editor->Send(Tab);
    History(editor, "\x81Z   \nx\x81Z  !", "\x81Zxy\nx\x81Z!");
    Require(*editor->RawNativeBytes() == NativeByteRanges{{0, 2}, {7, 9}},
            "Tab preserves both native ranges across a reversed selection and another caret");
    reset("\x81Z\x81Z!", {{0, 4}}, 4, 2);
    editor->Send(AddSelection, 4, 4);
    editor->Send(Tab);
    History(editor, "\x81Z       !", "\x81Z\x81Z!");
    Require(*editor->RawNativeBytes() == NativeByteRanges{{0, 2}} && editor->Send(GetSelectionNCaret, 0) == 5 &&
                editor->Send(GetSelectionNCaret, 1) == 9,
            "Tab counts a native prefix once and keeps the trailing caret at column eight");
    editor->Send(Undo);
    Require(*editor->RawNativeBytes() == NativeByteRanges{{0, 4}},
            "Undo restores both native pairs at adjacent Tab destinations");
    reset("\x81Z\x81!Z", {{0, 3}, {4, 5}}, 3, 4);
    editor->Send(Tab);
    History(editor, "\x81Z\x81  Z", "\x81Z\x81!Z");
    editor->Send(SetUseTabs, 1);
    reset("\x81Z!", {{0, 2}}, 2, 2);
    editor->Send(Tab);
    History(editor, "\x81Z\t!", "\x81Z!");
    reset("abc\x81Zx", {{3, 5}}, 6, 6);
    editor->Send(BackTab);
    NativeSearch::Selection(editor, 5, 5, "BackTab must not stop inside a GBK pair");
    editor->Send(BackTab);
    NativeSearch::Selection(editor, 0, 0, "BackTab from exactly column four returns to the line start");
    Require(!editor->Send(CanUndo), "inline BackTab only moves the caret");
    for (const bool native : {false, true}) {
        for (const bool reverse : {false, true}) {
            const int inlinePos = native ? 10 : 9;
            const auto before = native ? "    \x81Zabcdefgh" : "    xabcdefgh";
            const int first = reverse ? inlinePos : 2;
            reset(before, native ? NativeByteRanges{{4, 6}} : NativeByteRanges{}, first, first);
            const int other = reverse ? 2 : inlinePos;
            editor->Send(AddSelection, other, other);
            editor->Send(BackTab);
            History(editor, before + 2, before);
            Require(editor->Send(GetSelectionNCaret, reverse ? 0 : 1) == (native ? 5 : 4) &&
                        editor->Send(GetSelectionNCaret, reverse ? 1 : 0) == 2 && editor->Send(GetMainSelection) == 1,
                    "inline BackTab uses the live column after dedenting the same line");
            if (native) Require(*editor->RawNativeBytes() == NativeByteRanges{{2, 4}}, "dedent retains the GBK pair");
            editor->Send(Undo);
            Require(editor->Send(GetSelectionNCaret, 0) == first && editor->Send(GetSelectionNCaret, 1) == other,
                    "Undo keeps the original caret order across a dedent");
        }
    }
    reset("  a\n\x81Zabcd!", {{4, 6}}, 2, 2);
    editor->Send(AddSelection, 10, 8);
    editor->Send(BackTab);
    Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionEmpty) &&
                editor->Send(GetSelectionNCaret, 0) == 0 && editor->Send(GetSelectionNCaret, 1) == 7,
            "BackTab moves to the native stop after another caret dedents its line");
    History(editor, "a\n\x81Zabcd!", "  a\n\x81Zabcd!");
    Require(editor->Send(GetSelectionNCaret, 1) == 7, "Redo restores the native BackTab stop");
    for (const bool reverse : {false, true}) {
        reset("abc\x81Zx\nabc\x81Zx", {{3, 5}, {10, 12}}, 0, 0);
        editor->Send(SetRectangularSelectionAnchor, reverse ? 13 : 6);
        editor->Send(SetRectangularSelectionCaret, reverse ? 6 : 13);
        editor->Send(BackTab);
        Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionEmpty) &&
                    editor->Send(GetSelectionNCaret, 0) == (reverse ? 12 : 5) &&
                    editor->Send(GetSelectionNCaret, 1) == (reverse ? 5 : 12),
                "rectangular BackTab stops after each pair in either direction");
    }
    editor->Send(SetSavePoint);
    const EncodingChoice gb18030(FileEncoding::Gb18030, false, true);
    Require(frame->OpenRestartDocument(TestFiles::Filename(path), gb18030, {}, false, 0, 0).status ==
                OpenStatus::Opened,
            "open a GB18030 document for tab stops");
    editor->SetIndentationWidths(4, 2);
    editor->Send(SetUseTabs, 0);
    const std::string four = "\x94\x39\xfc\x36";
    for (intptr_t split = 1; split <= 3; ++split) {
        const auto before = four.substr(0, split) + "!" + four.substr(split);
        reset(before, {{0, split}, {split + 1, 5}}, split, split + 1);
        editor->Send(Tab);
        History(editor, four.substr(0, split) + std::string(4 - split, ' ') + four.substr(split), before);
    }
}
class IndentationApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        frame->ShowWithoutActivating();
        CallAfter([this, frame] {
            const auto directory = TestFiles::TemporaryDirectory("wxnotepad-original-tabs");
            try {
                std::filesystem::create_directories(directory);
                auto* editor = frame->Editor();
                Check(editor, 4, 4, false);
                Require(editor->Send(Message::GetTabIndents) && editor->Send(Message::GetBackSpaceUnIndents) == 2,
                        "original global Tab and smart Backspace defaults must apply");
                for (const auto* language : {"C/C++", "Python", "Plain Text"}) {
                    Language(frame, language);
                    Check(editor, 4, 4, false);
                }
                Language(frame, "JSON");
                Check(editor, 2, 2, true);
                Language(frame, "Plain Text");
                TabDialog::Show(frame, [](wxDialog* dialog) {
                    TabDialog::Width(dialog, "Global Tab Width")->SetValue(7);
                    TabDialog::Width(dialog, "Global Indentation Width")->SetValue(3);
                    TabDialog::Toggle(TabDialog::Option(dialog, "Global Tabs as Spaces"), true);
                });
                Check(editor, 7, 3, true);
                for (const auto* language : {"C/C++", "Python", "Plain Text"}) {
                    Language(frame, language);
                    Check(editor, 7, 3, true);
                }
                Language(frame, "JSON");
                Check(editor, 2, 2, true);
                NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Settings", "Insert Tabs as Spaces"));
                TabDialog::Show(frame, [](wxDialog*) {});
                Language(frame, "Python");
                Check(editor, 7, 3, false);
                Require(frame->NewDocument(), "empty New must succeed");
                Check(editor, 7, 3, true);
                std::puts("PASS: original defaults, global inheritance, JSON defaults, partial override and New reset");

                TabDialog::Show(frame, [](wxDialog* dialog) {
                    TabDialog::Toggle(TabDialog::Option(dialog, "Use Global Tab Settings"), false);
                    TabDialog::Width(dialog, "Scheme Tab Width")->SetValue(9);
                    TabDialog::Width(dialog, "Scheme Indentation Width")->SetValue(5);
                    TabDialog::Toggle(TabDialog::Option(dialog, "Scheme Tabs as Spaces"), false);
                });
                Check(editor, 9, 5, false);
                Language(frame, "Python");
                Check(editor, 7, 3, true);
                Language(frame, "Plain Text");
                Check(editor, 9, 5, false);
                TabDialog::File(frame, 8, 3, true);
                TabDialog::Show(
                    frame,
                    [](wxDialog* dialog) {
                        auto* fileWidth = TabDialog::Width(dialog, "File Tab Width");
                        auto* schemeWidth = TabDialog::Width(dialog, "Scheme Tab Width");
                        fileWidth->SetValue(11);
                        TabDialog::Toggle(TabDialog::Option(dialog, "Scheme Tabs as Spaces"), true);
                        Require(fileWidth->GetValue() == 11, "scheme edits must retain independent file edits");
                        schemeWidth->SetValue(10);
                        TabDialog::Toggle(TabDialog::Option(dialog, "Global Tabs as Spaces"), false);
                        Require(schemeWidth->GetValue() == 10 && fileWidth->GetValue() == 11,
                                "global edits must retain independent scheme and file edits");
                    },
                    false);
                TabDialog::Show(frame, [](wxDialog* dialog) {
                    TabDialog::Toggle(TabDialog::Option(dialog, "Use Global Tab Settings"), true);
                    Require(!TabDialog::Width(dialog, "Scheme Tab Width")->IsEnabled(),
                            "global inheritance disables scheme widths");
                    TabDialog::Toggle(TabDialog::Option(dialog, "Use Global Tab Settings"), false);
                    Require(TabDialog::Width(dialog, "Scheme Tab Width")->GetValue() == 9 &&
                                TabDialog::Width(dialog, "Scheme Indentation Width")->GetValue() == 5,
                            "turning global inheritance off restores stored scheme widths");
                    TabDialog::Toggle(TabDialog::Option(dialog, "Use Scheme Tab Settings"), true);
                    TabDialog::Toggle(TabDialog::Option(dialog, "Use Scheme Tab Settings"), false);
                    Require(TabDialog::Width(dialog, "File Tab Width")->GetValue() == 8 &&
                                TabDialog::Width(dialog, "File Indentation Width")->GetValue() == 3,
                            "turning scheme inheritance off restores pre-dialog file widths");
                });
                TabDialog::Show(frame, [](wxDialog* dialog) {
                    TabDialog::Toggle(TabDialog::Option(dialog, "Use Global Tab Settings"), true);
                });
                Check(editor, 8, 3, true);
                TabDialog::Show(frame, [](wxDialog* dialog) {
                    Require(TabDialog::Width(dialog, "Scheme Tab Width")->GetValue() == 7,
                            "inherited scheme displays global width");
                    TabDialog::Toggle(TabDialog::Option(dialog, "Use Global Tab Settings"), false);
                    Require(TabDialog::Width(dialog, "Scheme Tab Width")->GetValue() == 9 &&
                                TabDialog::Width(dialog, "Scheme Indentation Width")->GetValue() == 5 &&
                                !TabDialog::Option(dialog, "Scheme Tabs as Spaces")->GetValue(),
                            "accepting inheritance must retain the stored independent scheme settings");
                });
                Reset(editor, " \talpha\n", 1, 3);
                const auto bytes = NativeSearch::Text(editor);
                TabDialog::Show(
                    frame,
                    [](wxDialog* dialog) {
                        TabDialog::Width(dialog, "File Tab Width")->SetValue(256);
                        TabDialog::Width(dialog, "File Indentation Width")->SetValue(0);
                    },
                    false);
                Check(editor, 8, 3, true);
                Require(NativeSearch::Text(editor) == bytes && editor->Send(Message::GetAnchor) == 1 &&
                            editor->Send(Message::GetCurrentPos) == 3 && !editor->Send(Message::GetModify),
                        "cancel and preference changes preserve whitespace, selection and history");
                Language(frame, "JSON");
                Check(editor, 8, 3, true);
                const auto saved = directory / "saved.py";
                Require(frame->SaveFirst(TestFiles::Filename(saved), {}, SaveType::AllFiles).status ==
                                SaveStatus::Saved &&
                            TestFiles::Bytes(saved) == bytes,
                        "first Save keeps file overrides and exact whitespace bytes");
                Check(editor, 8, 3, true);
                const auto savedAs = directory / "saved.json";
                Require(frame->SaveAs(TestFiles::Filename(savedAs), {}, SaveType::AllFiles).status ==
                                SaveStatus::Saved &&
                            TestFiles::Bytes(savedAs) == bytes,
                        "Save As preserves bytes and file overrides");
                Check(editor, 8, 3, true);
                Require(frame->Open(TestFiles::Filename(savedAs)).status == OpenStatus::Opened, "reopen succeeds");
                Check(editor, 1, 1, true);
                Require(frame->Open(TestFiles::Filename(directory / "missing.py")).status == OpenStatus::Failed &&
                            frame->SaveAs(std::nullopt).status == SaveStatus::Cancelled,
                        "failed and cancelled operations retain settings");
                Check(editor, 1, 1, true);
                std::puts("PASS: per-scheme and file precedence, cancel, Open, first Save and Save As");

                TabDialog::File(frame, 8, 3, true);
                Reset(editor, " x", 1, 1);
                editor->Send(Message::Tab);
                NativeSearch::Selection(editor, 3, 3, "Tab caret follows indentation width");
                History(editor, "   x", " x");
                Reset(editor, "   x", 3, 3);
                editor->Send(Message::BackTab);
                NativeSearch::Selection(editor, 0, 0, "Shift+Tab caret follows unindent");
                History(editor, "x", "   x");
                Reset(editor, "      x", 6, 6);
                editor->Send(Message::DeleteBack);
                History(editor, "   x", "      x");
                TabDialog::Show(frame, [](wxDialog* dialog) {
                    TabDialog::Toggle(TabDialog::Option(dialog, "Backspace Unindents"), true);
                    TabDialog::Toggle(TabDialog::Option(dialog, "Backspace at Indentation Deletes up to Tab Stop"),
                                      false);
                });
                Check(editor, 8, 3, true);
                Reset(editor, "      x", 6, 6);
                editor->Send(Message::DeleteBack);
                History(editor, "   x", "      x");
                Reset(editor, "a\nb\n", 0, 3);
                editor->IndentLines(true);
                NativeSearch::Selection(editor, 0, 10, "block indentation preserves line coverage");
                History(editor, "   a\n   b\n", "a\nb\n");
                editor->Send(Message::SelectAll);
                editor->IndentLines(false);
                Require(NativeSearch::Text(editor) == "a\nb\n", "block unindent uses independent step");
                TabDialog::Show(frame, [](wxDialog* dialog) {
                    TabDialog::Toggle(TabDialog::Option(dialog, "Tab Indents"), false);
                });
                Check(editor, 8, 3, true);
                Reset(editor, " x", 1, 1);
                editor->Send(Message::Tab);
                History(editor, "        x", " x");
                TabDialog::File(frame, 8, 0, false);
                Check(editor, 8, 0, false);
                Reset(editor, "x", 1, 1);
                editor->Send(Message::Tab);
                History(editor, "x\t", "x");
                TabDialog::File(frame, 256, 256, true);
                Check(editor, 256, 256, true);
                Reset(editor, " \talpha\n", 1, 3);
                editor->Send(Message::AppendText, 1, reinterpret_cast<intptr_t>("!"));
                editor->Send(Message::Undo);
                editor->Send(Message::SetSel, 1, 3);
                TabDialog::File(frame, 5, 2, false);
                Require(NativeSearch::Text(editor) == " \talpha\n" && !editor->Send(Message::GetModify) &&
                            editor->Send(Message::CanRedo) && editor->Send(Message::GetAnchor) == 1 &&
                            editor->Send(Message::GetCurrentPos) == 3,
                        "applied preferences preserve nonempty text, selection, save point and pending Redo");
                editor->Send(Message::Redo);
                Require(NativeSearch::Text(editor) == " \talpha\n!", "pending Redo remains usable after options");
                editor->Send(Message::Undo);
                Require(frame->NewDocument(), "saved New must reset overrides");
                Check(editor, 9, 5, false);
                Reset(editor, " \tdata\n", 0, 0);
                const auto firstJson = directory / "first.json";
                Require(frame->SaveFirst(TestFiles::Filename(firstJson), {}, SaveType::AllFiles).status ==
                                SaveStatus::Saved &&
                            TestFiles::Bytes(firstJson) == " \tdata\n",
                        "nonempty first Save applies filename scheme without converting whitespace");
                Check(editor, 2, 2, true);
                const auto plain = directory / "plain.txt";
                Require(frame->SaveAs(TestFiles::Filename(plain), {}, SaveType::AllFiles).status == SaveStatus::Saved,
                        "Save As applies the new filename scheme");
                Check(editor, 9, 5, false);
                std::puts("PASS: Tab, Shift+Tab, Backspace, block indent, independent widths, selection and Undo/Redo");
                ProtectedLineStarts(editor);
                CurrentLineIndent(editor);
                SelectedLineIndent(editor);
                OverlappingBlocks(editor);
                WholeLineIndent(editor);
                RectangleLineIndent(editor);
                MixedEndingIndent(editor);
                CoincidentBackTab(editor);
                OverlappingBackspace(editor);
                VirtualBackspace(editor);
                RectangleTab(editor);
                VirtualTab(editor);
                NativeTabStops(frame, directory / "native.txt");
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
            }
            std::filesystem::remove_all(directory);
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
    int result_ = 0;
};
} // namespace
wxIMPLEMENT_APP(IndentationApp);
