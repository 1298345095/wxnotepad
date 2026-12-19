#include "syntax_menu_helpers.h"
#include "diagnostics/print.h"
#include "native_search_helpers.h"
#include "protected_style.h"
#include <print>
#include <array>
#include <cstring>
#include "file_helpers.h"
#include <wx/ffile.h>
#include "steady_stopwatch.h"
#include <fstream>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void Menu(EditorFrame* frame, const char* label) {
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", label);
    Require(id != wxNOT_FOUND, "native Edit menu exposes Move Up/Down");
    NativeSearch::Command(frame, id);
}
void NativeAlt(EditorFrame* frame, bool upwards, bool shift = false) {
    frame->Editor()->SetFocus();
    wxYield();
#ifdef __WXMSW__
    const bool handled = NativeSearch::WindowsShortcut(
        frame->Editor(), upwards ? VK_UP : VK_DOWN,
        {{VK_MENU, 0x80}, {VK_CONTROL, 0}, {VK_SHIFT, static_cast<BYTE>(shift ? 0x80 : 0)}});
    Require(handled || shift, "native Alt+Up/Down accelerator is handled");
#else
    wxString focusFile;
    Require(wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &focusFile), "native keys require a private display");
    {
        wxFFile file(focusFile, "wb");
        file.Write("focus:wxnotepad");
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
    bool received = false;
    wxEvtHandler observer;
    observer.Bind(wxEVT_KEY_UP, [&received, upwards](wxKeyEvent& event) {
        if (event.GetKeyCode() == (upwards ? WXK_UP : WXK_DOWN)) received = true;
        event.Skip();
    });
    frame->Editor()->PushEventHandler(&observer);
    {
        wxFFile file(focusFile, "wb");
        file.Write(wxString("key:alt+") + (shift ? "shift+" : "") + (upwards ? "Up" : "Down"));
    }
    TestClock::StopWatch wait;
    while (!received && wait.Time() < 3000) {
        wxYield();
        wxMilliSleep(10);
    }
    frame->Editor()->PopEventHandler(false);
    Require(received, "actual private-display Alt arrow reaches editor");
#endif
    wxYield();
}
void Reset(EditorControl* editor, const char* text, intptr_t anchor, intptr_t caret) {
    using enum Scintilla::Message;
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(text));
    editor->Send(SetSel, anchor, caret);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
}
void VirtualLineMoves(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto options = editor->Send(GetVirtualSpaceOptions);
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    for (const bool up : {false, true}) {
        const auto before = up ? "ab\r\n中" : "中\r\nab";
        const auto after = up ? "中\r\nab" : "ab\r\n中";
        const int original = up ? 7 : 3;
        const int moved = up ? 3 : 7;
        for (const int anchor : {0, 2, 4, 6}) {
            constexpr int caret = 4;
            const auto offset = anchor ? 0 : static_cast<int>(std::strlen("中"));
            TestEditor::ResetStream(editor, before, original - offset, original, Scintilla::EndOfLine::CrLf);
            editor->Send(SetSelectionNAnchorVirtualSpace, 0, anchor);
            editor->Send(SetSelectionNCaretVirtualSpace, 0, caret);
            const auto check = [&](const char* text, intptr_t end) {
                Require(TestEditor::Text(editor) == text && editor->Send(GetAnchor) == end - offset &&
                            editor->Send(GetCurrentPos) == end &&
                            editor->Send(GetSelectionNAnchorVirtualSpace, 0) == anchor &&
                            editor->Send(GetSelectionNCaretVirtualSpace, 0) == caret,
                        "a virtual caret or directed virtual range follows the moved line");
            };
            check(before, original);
            Menu(frame, up ? "Move Up" : "Move Down");
            check(after, moved);
            editor->Send(Undo);
            check(before, original);
            Require(!editor->Send(CanUndo) && !editor->Send(GetModify), "one Undo restores the saved line");
            editor->Send(Redo);
            check(after, moved);
        }
    }
    editor->Send(SetVirtualSpaceOptions, options);
}
void Fixtures(EditorFrame* frame) {
    auto* editor = frame->Editor();
    struct Fixture {
        const char* name;
        const char* before;
        intptr_t anchor;
        intptr_t caret;
        bool upwards;
        const char* after;
        intptr_t movedAnchor;
        intptr_t movedCaret;
    };
    // Literal outcomes follow pinned EditMoveUp/EditMoveDown and the pinned
    // core's LineTranspose/MoveSelectedLines, including their EOL placement.
    const std::array<Fixture, 24> fixtures = {{
        {"split caret follows its character down", "中x\ny", 1, 1, false, "y\n中x", 5, 5},
        {"split reverse selection follows its characters up", "x\n中文", 6, 3, true, "中文\nx", 6, 0},
        {"split forward selection follows emoji down", "😀x\ny", 1, 3, false, "y\n😀x", 2, 6},
        {"split CRLF caret stays on the moved row", "a\r\n中\nb", 2, 2, false, "中\r\na\nb", 6, 6},
        {"split CRLF selection excludes the new separator", "b\na\r\nc", 4, 2, true, "a\nb\r\nc", 1, 0},
        {"down past empty line stays before next content", "a\rB\n\nC\nD", 2, 4, false, "a\r\r\nB\nC\nD", 4, 6},
        {"up past empty line keeps the following line", "p\n\rB\n\nq", 5, 3, true, "p\nB\n\r\n\nq", 4, 2},
        {"moving an LF after a CR preserves both breaks", "p\n\nB\rq", 2, 3, false, "p\nB\r\n\nq", 5, 6},
        {"moving multiple lines across an empty LF", "a\rB\nC\n\nD\nE", 6, 2, false, "a\r\r\nB\nC\nD\nE", 8, 4},
        {"up leaves the following empty line in place", "p\nB\rX\n\nY", 4, 6, true, "p\nX\nB\r\n\nY", 2, 4},
        {"down across an empty line after CR", "a\rB\n\nq", 2, 3, false, "a\r\r\nB\nq", 4, 5},
        {"up across an empty line before LF", "a\n\rB\nq", 4, 3, true, "a\nB\r\n\nq", 3, 2},
        {"caret up from unterminated last line", "A\nlast", 4, 4, true, "last\nA", 2, 2},
        {"same-line down into unterminated last line", "AA\nlast", 2, 1, false, "last\nAA", 7, 6},
        {"CRLF same-line offsets", "A\r\n\t中文\r\nZ", 4, 10, true, "\t中文\r\nA\r\nZ", 1, 7},
        {"CR same-line offsets", "A\rBB\rZ", 3, 4, false, "A\rZ\rBB", 5, 6},
        {"mixed EOL transpose", "A\r\nBB\nC\rD", 3, 5, true, "BB\r\nA\nC\rD", 0, 2},
        {"reverse endpoint up", "A\nbb\nccc\nD\n", 5, 2, true, "bb\nA\nccc\nD\n", 3, 0},
        {"partial reverse multiline up", "A\nbb\nccc\nD\n", 7, 3, true, "bb\nccc\nA\nD\n", 7, 0},
        {"partial reverse multiline down", "A\nbb\nccc\nD\n", 7, 3, false, "A\nD\nbb\nccc\n", 11, 4},
        {"partial forward multiline up", "A\nbb\nccc\nD\n", 3, 7, true, "bb\nccc\nA\nD\n", 0, 7},
        {"CRLF multiline down", "A\r\nB\r\nC\r\nD", 3, 6, false, "A\r\nC\r\nB\r\nD", 6, 9},
        {"CR multiline up", "A\rB\rC\rD", 2, 4, true, "B\rA\rC\rD", 0, 2},
        {"unterminated multiline up uses current EOL", "A\nbb\nlast", 3, 7, true, "bb\nlast\r\nA", 0, 9},
    }};
    for (const auto& fixture : fixtures) {
        using enum Scintilla::Message;
        Reset(editor, fixture.before, fixture.anchor, fixture.caret);
        const auto eol = editor->Send(GetEOLMode);
        const auto encoding = frame->DocumentEncoding();
        Menu(frame, fixture.upwards ? "Move Up" : "Move Down");
        Require(NativeSearch::Text(editor) == fixture.after, fixture.name);
        Require(editor->Send(GetAnchor) == fixture.movedAnchor && editor->Send(GetCurrentPos) == fixture.movedCaret,
                fixture.name);
        Require(editor->Send(GetModify) && editor->Send(CanUndo), "move modifies with undo");
        Require(editor->Send(GetEOLMode) == eol && frame->DocumentEncoding() == encoding,
                "move preserves EOL mode and encoding");
        editor->Send(SetSel, 0, 0);
        Menu(frame, "Undo");
        Require(NativeSearch::Text(editor) == fixture.before && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "one Undo restores bytes and save point");
        Require(editor->Send(GetAnchor) == fixture.anchor && editor->Send(GetCurrentPos) == fixture.caret,
                "Undo restores the directed selection before moving lines");
        editor->Send(SetSel, 0, 0);
        Menu(frame, "Redo");
        Require(NativeSearch::Text(editor) == fixture.after && editor->Send(GetModify),
                "one Redo restores moved bytes");
        Require(editor->Send(GetAnchor) == fixture.movedAnchor && editor->Send(GetCurrentPos) == fixture.movedCaret,
                "Redo restores the directed selection after moving lines");
        std::println("PASS: {}, anchor/caret, one-step Undo/Redo, mode preservation", fixture.name);
    }
}
void ProtectedMoves(EditorControl* editor) {
    using enum Scintilla::Message;
    TestEditor::ProtectedStyle style(editor);
    const auto check = [&](const char* text, intptr_t anchor, intptr_t caret, intptr_t position, auto move) {
        TestEditor::ResetStream(editor, text, anchor, caret);
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        editor->Send(SetSel, anchor, caret);
        style.Protect(position);
        move();
        Require(TestEditor::Text(editor) == text && !editor->Send(CanUndo) && editor->Send(CanRedo) &&
                    !editor->Send(GetModify),
                "reordering protected rows must leave text, history and save point intact");
        TestEditor::RequireSelection(editor, anchor, caret, "a blocked move keeps the original selection");
    };
    check("AA\nBB\nC", 1, 0, 4, [&] { editor->MoveLines(false); });
    check("AA\nBB\nC", 6, 4, 3, [&] { editor->MoveLines(true); });
    check("A\rB\n\nC", 2, 4, 2, [&] { editor->Send(MoveSelectedLinesDown); });
    check("A\r\nBC", 4, 4, 2, [&] { editor->Send(MoveSelectedLinesUp); });
    check("p\rA\n\nq", 4, 4, 2, [&] { editor->Send(LineTranspose); });
    check("p\rA\nB\n\nq", 7, 2, 2, [&] { editor->Send(LineReverse); });

    TestEditor::ResetStream(editor, "A\nB\nC", 2, 2);
    style.Protect(4);
    editor->MoveLines(true);
    Require(TestEditor::Text(editor) == "B\nA\nC", "a protected row outside the swap does not block movement");
}
void ReverseMixedLines(EditorControl* editor) {
    using enum Scintilla::Message;
    for (const bool whole : {false, true}) {
        for (const bool reverse : {false, true}) {
            constexpr auto original = "p\rA\nBB\rCCC\nq";
            TestEditor::ResetStream(editor, original, reverse ? 10 : 2, reverse ? 2 : 10, Scintilla::EndOfLine::Lf);
            if (whole) editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
            const auto first = editor->Send(MarkerAdd, 1, 0);
            const auto last = editor->Send(MarkerAdd, 3, 0);
            const auto check = [&](const char* text) {
                Require(TestEditor::Text(editor) == text && editor->Send(GetLineCount) == 5,
                        "reversing nonempty rows preserves every original line ending");
                Require(editor->Send(MarkerLineFromHandle, first) == 1 && editor->Send(MarkerLineFromHandle, last) == 3,
                        "reversing nonempty rows keeps both mixed-ending markers in place");
            };
            editor->Send(LineReverse);
            check("p\rCCC\nBB\rA\nq");
            Require(editor->Send(GetSelectionStart) == 2 && editor->Send(GetSelectionEnd) == (whole ? 10 : 11),
                    "the reversed selection excludes the next row");
            editor->Send(Undo);
            check(original);
            Require(!editor->Send(CanUndo), "one Undo restores both mixed-ending rows");
            editor->Send(Redo);
            check("p\rCCC\nBB\rA\nq");
            editor->Send(MarkerDeleteHandle, first);
            editor->Send(MarkerDeleteHandle, last);
        }
    }
    for (const auto& [before, after] :
         {std::pair{std::string("p\rA\nB\n\nq"), std::string("p\r\r\nB\nA\nq")},
          std::pair{std::string("p\n\nB\rA\nq"), std::string("p\nA\nB\r\r\nq")},
          std::pair{std::string("p\rA\nB\rC\n\nD\n\nq"), std::string("p\r\r\nD\r\r\nC\nB\nA\nq")}}) {
        for (const bool reverse : {false, true}) {
            const auto end = std::ssize(before) - 1;
            TestEditor::ResetStream(editor, before.c_str(), reverse ? end : 2, reverse ? 2 : end,
                                    Scintilla::EndOfLine::Lf);
            const auto count = editor->Send(GetLineCount);
            editor->Send(LineReverse);
            Require(TestEditor::Text(editor) == after && editor->Send(GetLineCount) == count,
                    "reversing a block keeps empty rows between CR and LF without moving outside text");
            Require(editor->Send(GetSelectionStart) == 2 &&
                        editor->Send(GetSelectionEnd) == editor->Send(GetLength) - 1,
                    "only the reversed block remains selected");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo),
                    "one Undo restores all original row separators");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == after, "Redo restores the reversed empty rows");
        }
    }
}
void HiddenLineMoves(EditorControl* editor) {
    using enum Scintilla::Message;
    constexpr auto before = "A\nB\nC\nD\nE\nF";
    constexpr auto base = std::to_underlying(Scintilla::FoldLevel::Base);
    constexpr auto header = std::to_underlying(Scintilla::FoldLevel::HeaderFlag);
    for (const bool folded : {false, true}) {
        for (const bool direct : {false, true}) {
            for (const bool upwards : {true, false}) {
                TestEditor::ResetStream(editor, before, 4, 8, Scintilla::EndOfLine::Lf);
                if (folded) {
                    editor->Send(SetFoldLevel, 0, base | header);
                    for (int row = 1; row <= 3; ++row)
                        editor->Send(SetFoldLevel, row, base + 1);
                    editor->Send(SetFoldLevel, 4, base);
                    editor->Send(FoldLine, 0, std::to_underlying(Scintilla::FoldAction::Contract));
                } else {
                    editor->Send(HideLines, 1, 3);
                }
                Require(!editor->Send(GetLineVisible, 2), "the first selected row is hidden");
                TestEditor::RequireSelection(editor, 4, 8, "the selected block starts inside the hidden rows");
                if (direct)
                    editor->Send(upwards ? MoveSelectedLinesUp : MoveSelectedLinesDown);
                else
                    editor->MoveLines(upwards);
                const auto expected = upwards ? "A\nC\nD\nB\nE\nF" : "A\nB\nE\nC\nD\nF";
                const auto start = upwards ? 2 : 6;
                const auto check = [&] {
                    Require(TestEditor::Text(editor) == expected, "a hidden block moves exactly one logical line");
                    Require(editor->Send(GetSelectionStart) == start && editor->Send(GetSelectionEnd) == start + 4,
                            "only the moved rows remain selected");
                };
                check();
                editor->Send(ShowLines, 0, editor->Send(GetLineCount) - 1);
                editor->Send(Undo);
                Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo),
                        "one Undo restores the hidden block");
                TestEditor::RequireSelection(editor, 4, 8, "Undo restores the original selection");
                editor->Send(Redo);
                check();
                editor->Send(SetFoldExpanded, 0, 1);
            }
        }
    }
}
void DirectLineMoves(EditorControl* editor) {
    using enum Scintilla::Message;
    for (const auto before : {"a\rB\n", "a\rB\r", "a\rB\r\n"}) {
        TestEditor::ResetStream(editor, before, 0, 0, Scintilla::EndOfLine::Lf);
        editor->Send(GotoPos, editor->Send(GetLength));
        editor->Send(MoveSelectedLinesUp);
        Require(TestEditor::Text(editor) == "a\r\r\nB" && editor->Send(GetLineCount) == 3,
                "moving the empty final row up keeps it separate from the preceding CR");
        Require(editor->Send(GetSelectionStart) == 2 && editor->Send(GetSelectionEnd) == 4,
                "the moved blank row spans its entire separator");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo),
                "one Undo restores the empty final row and original separator");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == "a\r\r\nB" &&
                    editor->Send(GetEOLMode) == std::to_underlying(Scintilla::EndOfLine::Lf),
                "Redo preserves the moved blank row without changing the document EOL mode");
    }
    for (const bool upwards : {true, false}) {
        const char* mixed = upwards ? "p\nB\rX\n\nY" : "a\rB\n\nC\nD";
        const char* moved = upwards ? "p\nX\nB\r\n\nY" : "a\r\r\nB\nC\nD";
        TestEditor::ResetStream(editor, mixed, upwards ? 4 : 2, upwards ? 6 : 4, Scintilla::EndOfLine::Lf);
        editor->Send(upwards ? MoveSelectedLinesUp : MoveSelectedLinesDown);
        Require(TestEditor::Text(editor) == moved, "direct line move keeps adjacent CR and LF separators distinct");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == mixed && !editor->Send(CanUndo), "undo restores the mixed separators");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == moved, "redo preserves the blank line");
    }
    constexpr auto before = "A\nBB\nCC\nD\nE";
    constexpr auto lines = std::to_underlying(Scintilla::SelectionMode::Lines);
    const auto multiple = editor->Send(GetMultipleSelection);
    editor->Send(SetMultipleSelection, 1);
    for (const bool upwards : {true, false}) {
        const auto after = upwards ? "BB\nCC\nA\nD\nE" : "A\nD\nBB\nCC\nE";
        for (const bool secondary : {false, true}) {
            TestEditor::ResetStream(editor, before, 3, 6, Scintilla::EndOfLine::Lf);
            if (secondary) {
                editor->Send(AddSelection, 1, 0);
                editor->Send(SetMainSelection, 0);
            } else {
                editor->Send(SetSelectionMode, lines);
            }
            editor->Send(upwards ? MoveSelectedLinesUp : MoveSelectedLinesDown);
            Require(NativeSearch::Text(editor) == after, "direct move preserves all text outside the main block");
            editor->Send(Undo);
            Require(NativeSearch::Text(editor) == before && !editor->Send(CanUndo) &&
                        (secondary ? editor->Send(GetSelections) == 2 : editor->Send(GetSelectionMode) == lines),
                    "one Undo restores the original selection shape before a direct move");
            editor->Send(Redo);
            Require(NativeSearch::Text(editor) == after, "redo of direct line movement preserves adjacent text");
        }
    }
    editor->Send(SetMultipleSelection, multiple);
}
void MultipleSelections(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto multiple = editor->Send(GetMultipleSelection);
    editor->Send(SetMultipleSelection, 1);
    constexpr auto before = "one\nTWO\nthree\nfour";
    for (const bool upwards : {true, false}) {
        TestEditor::ResetStream(editor, before, 0, 3, Scintilla::EndOfLine::Lf);
        editor->Send(AddSelection, 14, 8);
        Menu(frame, upwards ? "Move Up" : "Move Down");
        const auto after = upwards ? "one\nthree\nTWO\nfour" : "one\nTWO\nfour\nthree";
        Require(NativeSearch::Text(editor) == after, "moving the main block must not delete a secondary selection");
        editor->Send(Undo);
        Require(NativeSearch::Text(editor) == before && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetSelectionNAnchor, 0) == 0 && editor->Send(GetSelectionNCaret, 0) == 3 &&
                    editor->Send(GetAnchor) == 8 && editor->Send(GetCurrentPos) == 14,
                "undo restores both selections after moving the main block");
        editor->Send(Redo);
        Require(NativeSearch::Text(editor) == after, "redo keeps the other selected text intact");
    }
    editor->Send(SetMultipleSelection, multiple);
}
void WholeLineSelection(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    constexpr auto lines = std::to_underlying(Scintilla::SelectionMode::Lines);
    for (const bool up : {false, true}) {
        for (const bool blank : {false, true}) {
            const auto input = blank ? "a\n\nz" : "a\nbc\nz";
            const auto output = up ? (blank ? "\na\nz" : "bc\na\nz") : (blank ? "a\nz\n" : "a\nz\nbc");
            TestEditor::ResetStream(editor, input, blank ? 2 : 4, 2, Scintilla::EndOfLine::Lf);
            editor->Send(SetSelectionMode, lines);
            const auto check = [&](const char* text, int start) {
                Require(TestEditor::Text(editor) == text && editor->Send(GetSelectionMode) == lines &&
                            editor->Send(GetAnchor) == start + (blank ? 0 : 2) && editor->Send(GetCurrentPos) == start,
                        "moving one selected line keeps line mode and direction");
            };
            check(input, 2);
            Menu(frame, up ? "Move Up" : "Move Down");
            check(output, up ? 0 : 4);
            editor->Send(Undo);
            check(input, 2);
            editor->Send(Redo);
            check(output, up ? 0 : 4);
        }
    }
    struct Reversal {
        const char* before;
        intptr_t last;
        const char* after;
    };
    for (const bool backwards : {false, true}) {
        for (const auto& [before, last, after] :
             {Reversal{"p\nA\nB\n\nq", 3, "p\n\nB\nA\nq"}, Reversal{"p\nA\nB\n", 3, "p\n\nB\nA"},
              Reversal{"p\rA\nB\n", 3, "p\r\r\nB\nA"}, Reversal{"p\nA\nB\nC\nq", 3, "p\nC\nB\nA\nq"},
              Reversal{"p\nA\nB\nC\n", 4, "p\n\nC\nB\nA"}, Reversal{"p\n\nB\nC\n", 4, "p\n\nC\nB\n"}}) {
            TestEditor::ResetStream(editor, before, 0, 0, Scintilla::EndOfLine::Lf);
            const auto bottom = editor->Send(PositionFromLine, last);
            editor->Send(SetSel, backwards ? bottom : 2, backwards ? 2 : bottom);
            editor->Send(SetSelectionMode, lines);
            const auto anchor = editor->Send(GetAnchor);
            const auto caret = editor->Send(GetCurrentPos);
            editor->Send(LineReverse);
            const auto check = [&] {
                Require(TestEditor::Text(editor) == after, "reverse includes the explicitly selected last row");
                const auto end = editor->Send(GetLineEndPosition, last);
                Require(editor->Send(GetSelectionMode) == lines && editor->Send(GetAnchor) == (backwards ? end : 2) &&
                            editor->Send(GetCurrentPos) == (backwards ? 2 : end),
                        "reversing whole lines keeps the direction and excludes the following row");
            };
            check();
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) &&
                        editor->Send(GetSelectionMode) == lines && editor->Send(GetAnchor) == anchor &&
                        editor->Send(GetCurrentPos) == caret,
                    "one Undo restores the whole-line selection before reversal");
            editor->Send(Redo);
            check();
        }
    }
    for (const bool upwards : {true, false}) {
        for (const bool blank : {false, true}) {
            const auto before = blank ? "A\nBB\n\nD\nE" : "A\nBB\nCC\nD\nE";
            const auto after =
                upwards ? (blank ? "BB\n\nA\nD\nE" : "BB\nCC\nA\nD\nE") : (blank ? "A\nD\nBB\n\nE" : "A\nD\nBB\nCC\nE");
            const auto last = blank ? 5 : 6;
            TestEditor::ResetStream(editor, before, upwards ? last : 3, upwards ? 3 : last, Scintilla::EndOfLine::Lf);
            editor->Send(SetSelectionMode, lines);
            const auto anchor = editor->Send(GetAnchor);
            const auto caret = editor->Send(GetCurrentPos);
            Menu(frame, upwards ? "Move Up" : "Move Down");
            Require(NativeSearch::Text(editor) == after, "whole-line movement retains the next unselected line");
            editor->Send(Undo);
            Require(NativeSearch::Text(editor) == before && editor->Send(GetSelectionMode) == lines &&
                        editor->Send(GetAnchor) == anchor && editor->Send(GetCurrentPos) == caret,
                    "undo restores the directed whole-line selection");
            editor->Send(Redo);
            Require(NativeSearch::Text(editor) == after, "redo retains the neighboring line");
        }
    }
    TestEditor::ResetStream(editor, "A\nBB\n", 2, 5, Scintilla::EndOfLine::Lf);
    editor->Send(SetSelectionMode, lines);
    Menu(frame, "Move Up");
    Require(NativeSearch::Text(editor) == "BB\n\nA", "an explicitly selected empty final line moves with the block");
    TestEditor::RequireSelection(editor, 0, 4, "the moved block includes the blank line");
    editor->Send(Undo);
    Require(NativeSearch::Text(editor) == "A\nBB\n" && !editor->Send(CanUndo) &&
                editor->Send(GetSelectionMode) == lines,
            "moving an empty final line with a block is a single undo action");
}
void RectangularSelection(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto options = editor->Send(GetVirtualSpaceOptions);
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::RectangularSelection));
    for (const bool up : {false, true}) {
        const auto input = up ? "ab\nx" : "x\nab";
        const auto output = up ? "x\nab" : "ab\nx";
        const int start = up ? 3 : 0;
        const int target = up ? 0 : 3;
        using enum Scintilla::SelectionMode;
        struct Column {
            int anchor;
            int caret;
            Scintilla::SelectionMode mode;
        };
        for (const auto [anchor, caret, mode] :
             {Column{0, 1, Rectangle}, Column{1, 0, Rectangle}, Column{1, 1, Thin}}) {
            constexpr int extra = 3;
            TestEditor::ResetStream(editor, input, start, start);
            editor->Send(SetRectangularSelectionAnchor, start + anchor);
            editor->Send(SetRectangularSelectionCaret, start + caret);
            if (anchor) editor->Send(SetRectangularSelectionAnchorVirtualSpace, extra);
            if (caret) editor->Send(SetRectangularSelectionCaretVirtualSpace, extra);
            if (mode == Thin) editor->Send(ChangeSelectionMode, std::to_underlying(mode));
            const auto check = [&](const char* text, int rowStart) {
                Require(TestEditor::Text(editor) == text &&
                            editor->Send(GetSelectionMode) == std::to_underlying(mode) &&
                            editor->Send(GetRectangularSelectionAnchor) == rowStart + anchor &&
                            editor->Send(GetRectangularSelectionCaret) == rowStart + caret &&
                            editor->Send(GetRectangularSelectionAnchorVirtualSpace) == (anchor ? extra : 0) &&
                            editor->Send(GetRectangularSelectionCaretVirtualSpace) == (caret ? extra : 0),
                        "a single-row rectangle keeps its direction and virtual corner when moved");
            };
            check(input, start);
            Menu(frame, up ? "Move Up" : "Move Down");
            check(output, target);
            editor->Send(Undo);
            check(input, start);
            editor->Send(Redo);
            check(output, target);
        }
    }
    editor->Send(SetVirtualSpaceOptions, options);
    constexpr auto before = "A\nBB\nCC\nD\nE";
    for (const bool upwards : {true, false}) {
        for (const bool backwards : {true, false}) {
            TestEditor::ResetStream(editor, before, 0, 0, Scintilla::EndOfLine::Lf);
            const auto anchor = backwards ? 5 : 3;
            const auto caret = backwards ? 3 : 5;
            editor->Send(SetRectangularSelectionAnchor, anchor);
            editor->Send(SetRectangularSelectionCaret, caret);
            Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNEnd, backwards ? 0 : 1) == 6,
                    "the column-zero endpoint includes text on the bottom row");
            Menu(frame, upwards ? "Move Up" : "Move Down");
            const auto after = upwards ? "BB\nCC\nA\nD\nE" : "A\nD\nBB\nCC\nE";
            Require(NativeSearch::Text(editor) == after, "move every row of a rectangle ending at column zero");
            const auto start = upwards ? 0 : 4;
            const auto end = start + 6;
            TestEditor::RequireSelection(editor, backwards ? end : start, backwards ? start : end,
                                         "select the moved rows in their original vertical direction");
            editor->Send(Undo);
            Require(NativeSearch::Text(editor) == before && editor->Send(SelectionIsRectangle) &&
                        editor->Send(GetRectangularSelectionAnchor) == anchor &&
                        editor->Send(GetRectangularSelectionCaret) == caret,
                    "undo restores the complete original rectangle");
            editor->Send(Redo);
            Require(NativeSearch::Text(editor) == after, "redo moves both rows");
        }
    }
}
void NestedMove(EditorControl* editor) {
    using enum Scintilla::Message;
    Reset(editor, "A\nBB\nlast", 4, 2);
    editor->Send(BeginUndoAction);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(SetSel, 0, 1);
    editor->MoveLines(false);
    editor->Send(SetSel, 2, 1);
    editor->Send(EndUndoAction);
    editor->Send(Undo);
    Require(NativeSearch::Text(editor) == "A\nBB\nlast" && !editor->Send(CanUndo) && editor->Send(GetAnchor) == 4 &&
                editor->Send(GetCurrentPos) == 2,
            "a nested move preserves the outer group's initial selection");
    editor->Send(Redo);
    Require(NativeSearch::Text(editor) == "BB\nA\nlast!" && editor->Send(GetAnchor) == 2 &&
                editor->Send(GetCurrentPos) == 1,
            "a nested move preserves the outer group's final selection");
}
void MoveAtEnd(EditorControl* editor) {
    using enum Scintilla::Message;
    using enum Scintilla::EndOfLine;
    const auto check = [&](const char* before, intptr_t anchor, intptr_t caret, Scintilla::EndOfLine mode, bool upwards,
                           const char* after, intptr_t newAnchor, intptr_t newCaret) {
        TestEditor::ResetStream(editor, before, anchor, caret, mode);
        editor->MoveLines(upwards);
        Require(TestEditor::Text(editor) == after, "move preserves blank lines beside an unterminated last line");
        TestEditor::RequireSelection(editor, newAnchor, newCaret, "move selects the final rotated block");
        Require(editor->Send(GetEOLMode) == std::to_underlying(mode), "move retains the document EOL mode");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo), "one Undo restores terminal separators");
        TestEditor::RequireSelection(editor, anchor, caret, "Undo restores the original selected lines");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == after, "Redo restores terminal separators");
        TestEditor::RequireSelection(editor, newAnchor, newCaret, "Redo restores the moved selection");
    };
    check("a\rB\n", 2, 4, Lf, false, "a\r\r\nB", 4, 5);
    check("p\n\nB\nq", 5, 2, Cr, false, "p\nq\r\n\nB", 7, 5);
    check("a\rB\n\nq", 4, 6, CrLf, true, "a\r\r\nq\r\nB", 2, 7);
}
void NoOps(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    for (const bool upwards : {true, false}) {
        const char* before = "A\nBB\nlast";
        const intptr_t position = upwards ? 1 : 8;
        Reset(editor, before, position, position);
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        editor->Send(SetSel, position, position);
        Menu(frame, upwards ? "Move Up" : "Move Down");
        Require(NativeSearch::Text(editor) == before && editor->Send(GetAnchor) == position &&
                    editor->Send(GetCurrentPos) == position && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                    editor->Send(CanRedo),
                "boundary no-op preserves selection, clean state and pending redo");
        Menu(frame, "Redo");
        Require(NativeSearch::Text(editor) == "A\nBB\nlast!", "pending redo survives boundary no-op");
    }
    Reset(editor, "", 0, 0);
    Menu(frame, "Move Up");
    Menu(frame, "Move Down");
    Require(!editor->Send(GetModify) && !editor->Send(CanUndo), "empty moves are no-ops");
    Reset(editor, "A\nBB\nlast", 0, 5);
    Menu(frame, "Move Up");
    Require(NativeSearch::Text(editor) == "A\nBB\nlast" && editor->Send(GetCurrentPos) == 5 && !editor->Send(GetModify),
            "first multiline block cannot move up");
    editor->Send(SetSel, 3, 8);
    Menu(frame, "Move Down");
    Require(NativeSearch::Text(editor) == "A\nBB\nlast" && editor->Send(GetAnchor) == 3 &&
                editor->Send(GetCurrentPos) == 8 && !editor->Send(GetModify),
            "last multiline block cannot move down");
    std::puts("PASS: first/last-line, multiline and empty boundaries preserve history and selection");
}
void SavedBytes(EditorFrame* frame) {
    const auto directory = TestFiles::TemporaryDirectory("wxnotepad-move-lines");
    std::filesystem::create_directory(directory);
    struct Fixture {
        const char* name;
        FileEncoding encoding;
        std::string before;
        std::string after;
    };
    const std::array<Fixture, 3> fixtures = {{
        {"utf8-bom", FileEncoding::Utf8,
         "\x{ef}\x{bb}\x{bf}"
         "A\r\n中文",
         "\x{ef}\x{bb}\x{bf}"
         "中文\r\nA"},
        {"gbk", FileEncoding::Gbk, "A\r\n\x{d6}\x{d0}\x{ce}\x{c4}", "\x{d6}\x{d0}\x{ce}\x{c4}\r\nA"},
        {"utf16-bom", FileEncoding::Utf16Le,
         std::string("\x{ff}\x{fe}\x{41}\0\x{0d}\0\x{0a}\0\x{2d}\x{4e}\x{87}\x{65}", 12),
         std::string("\x{ff}\x{fe}\x{2d}\x{4e}\x{87}\x{65}\x{0d}\0\x{0a}\0\x{41}\0", 12)},
    }};
    for (const auto& fixture : fixtures) {
        const auto path = directory / (std::string(fixture.name) + ".txt");
        {
            std::ofstream file(path, std::ios::binary);
            file.write(fixture.before.data(), static_cast<std::streamsize>(fixture.before.size()));
        }
        frame->Editor()->Send(Message::SetSavePoint);
        Require(frame->Open(wxString::FromUTF8(path.string()), fixture.encoding).status == OpenStatus::Opened,
                "saved-byte fixture opens through application");
        frame->Editor()->Send(Message::GotoPos, 3);
        Menu(frame, "Move Up");
        Require(frame->DocumentEncoding() == fixture.encoding && frame->Save().status == SaveStatus::Saved &&
                    TestFiles::Bytes(path) == fixture.after,
                "move preserves encoding, BOM and unterminated final line");
        Menu(frame, "Undo");
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == fixture.before,
                "Undo and Save restore independently read original bytes");
        Menu(frame, "Redo");
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == fixture.after,
                "Redo and Save restore independently read moved bytes");
        std::println("PASS: {} independent saved bytes and encoding/BOM preservation", fixture.name);
    }
    std::filesystem::remove_all(directory);
}
class MoveLinesApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        frame->Show();
        CallAfter([this, frame] {
            try {
                using enum Scintilla::Message;
                auto* editor = frame->Editor();
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("first\n\t中文 tail\nlast"));
                editor->Send(SetSel, 13, 7);
                Menu(frame, "Move Up");
                Require(NativeSearch::Text(editor) == "\t中文 tail\nfirst\nlast", "Move Up transposes a logical line");
                Require(editor->Send(GetAnchor) == 7 && editor->Send(GetCurrentPos) == 1,
                        "same-line reverse selection keeps byte-relative anchor and caret");
                std::puts("PASS: native Move Up preserves original same-line selection");
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("A\nbb\nccc\nD\n"));
                editor->Send(SetSel, 2, 5);
                Menu(frame, "Move Down");
                Require(NativeSearch::Text(editor) == "A\nccc\nbb\nD\n", "Move Down excludes next-line-start endpoint");
                Require(editor->Send(GetAnchor) == 6 && editor->Send(GetCurrentPos) == 9,
                        "multiline movement selects complete moved lines with original orientation");
                std::puts("PASS: native Move Down excludes next-line-start endpoint");
                Fixtures(frame);
                VirtualLineMoves(frame);
                ProtectedMoves(editor);
                MultipleSelections(frame);
                DirectLineMoves(frame->Editor());
                HiddenLineMoves(frame->Editor());
                ReverseMixedLines(frame->Editor());
                WholeLineSelection(frame);
                RectangularSelection(frame);
                MoveAtEnd(editor);
                NestedMove(editor);
                NoOps(frame);
                Reset(editor, "A\nBB\nlast", 3, 4);
                NativeAlt(frame, true);
                Require(NativeSearch::Text(editor) == "BB\nA\nlast" && editor->Send(GetAnchor) == 1 &&
                            editor->Send(GetCurrentPos) == 2,
                        "native Alt+Up uses original helper");
                NativeAlt(frame, false);
                Require(NativeSearch::Text(editor) == "A\nBB\nlast" && editor->Send(GetAnchor) == 3 &&
                            editor->Send(GetCurrentPos) == 4,
                        "native Alt+Down uses original helper");
                NativeAlt(frame, true, true);
                Require(NativeSearch::Text(editor) == "A\nBB\nlast", "Alt+Shift+Up does not move lines");
                std::puts("PASS: actual native Alt+Up/Down and exact modifiers");
                TestEditor::ResetStream(editor, "alpha\r\nbeta\r\n", 4, 1);
                editor->Send(SetReadOnly, 1);
                frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
                for (const char* label : {"Move Up", "Move Down"}) {
                    Require(frame->GetMenuBar()->IsEnabled(frame->GetMenuBar()->FindMenuItem("Edit", label)),
                            "original read-only move menus remain enabled");
                }
                editor->MoveLines(false);
                TestEditor::RequireSelection(editor, 11, 8,
                                             "original protected Move Down repairs the destination selection");
                editor->Send(SetSel, 4, 1);
                NativeAlt(frame, false);
                Require(NativeSearch::Text(editor) == "alpha\r\nbeta\r\n" && editor->Send(GetAnchor) == 11 &&
                            editor->Send(GetCurrentPos) == 8 && !editor->Send(GetModify) && !editor->Send(CanUndo),
                        "read-only native Move Down retains original selection repair without changing bytes/history");
                TestEditor::ResetStream(editor, "abc\n中x", 3, 1);
                editor->Send(SetReadOnly, 1);
                editor->MoveLines(false);
                TestEditor::RequireSelection(editor, 7, 4, "protected Move Down avoids partial destination characters");
                TestEditor::ResetStream(editor, "a\r\nabc", 5, 5);
                editor->Send(SetReadOnly, 1);
                editor->MoveLines(true);
                TestEditor::RequireSelection(editor, 1, 1, "protected Move Up avoids the middle of CRLF");
                editor->Send(SetReadOnly, 0);
                std::puts("PASS: original read-only menu/keyboard availability and selection effects");
                const std::string longLine = "first " + std::string(300, 'x');
                Reset(editor, (longLine + "\nB\nlast").c_str(), 2, 2);
                frame->SetClientSize(wxSize(500, 300));
                editor->ToggleWordWrap();
                editor->Refresh();
                editor->Update();
                wxYield();
                Require(editor->Send(WrapCount, 0) > 1, "fixture has wrapped display rows");
                NativeAlt(frame, false);
                Require(NativeSearch::Text(editor) == "B\n" + longLine + "\nlast" && editor->Send(GetCurrentPos) == 4,
                        "wrapped rows move as one logical line");
                editor->ToggleWordWrap();
                Reset(editor, "before\nvoid f() {\n  call();\n}\nafter();\n", 7, 29);
                TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
                editor->Refresh();
                editor->Update();
                wxYield();
                NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("View", "All Levels"));
                Require(!editor->Send(GetLineVisible, 2), "fixture includes folded content");
                editor->Send(SetSel, 7, 30);
                NativeAlt(frame, true);
                Require(NativeSearch::Text(editor) == "void f() {\n  call();\n}\nbefore\nafter();\n" &&
                            editor->Send(GetAnchor) == 0 && editor->Send(GetCurrentPos) == 23,
                        "folded selection moves its hidden logical lines with original bounds");
                Require(TestSyntax::SchemeSelected(frame, "C/C++"), "move preserves selected language");
                NativeSearch::RevealAllFolds(frame);
                std::puts("PASS: wrapped and folded logical lines, language preservation");
                SavedBytes(frame);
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
wxIMPLEMENT_APP(MoveLinesApp);
