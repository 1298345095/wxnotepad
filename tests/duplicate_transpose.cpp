#include "diagnostics/print.h"
#include "native_search_helpers.h"
#include <string_view>
#include <print>
#include <array>
#include "native_key_helpers.h"
#include "encoded_file_helpers.h"
#include "protected_style.h"
#include "settings/settings_store.h"
#include <wx/app.h>
#include <memory>
#include <utility>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
int CommandId(EditorFrame* frame, const char* label) {
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", label);
    Require(id != wxNOT_FOUND, "native Edit menu exposes original duplication and transposition commands");
    return id;
}
void Menu(EditorFrame* frame, const char* label) {
    NativeSearch::Command(frame, CommandId(frame, label));
}
void FirstSlice(EditorFrame* frame) {
    TestEditor::ResetStream(frame->Editor(), "AB\nC", 0, 1, Scintilla::EndOfLine::Lf);
    Menu(frame, "Duplicate");
    Require(TestEditor::Text(frame) == "AAB\nC", "Duplicate Selection inserts selected bytes at selection end");
    TestEditor::RequireSelection(frame->Editor(), 0, 1, "Duplicate Selection retains original selection");
}
void PartialNativeDuplicate(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    editor->Send(SetSavePoint);
    const auto path = TestFiles::TemporaryDirectory("native-duplicate.txt");
    TestFiles::WriteBytes(path, "seed");
    const EncodingChoice gbk(FileEncoding::Gbk, false, true);
    Require(frame->OpenRestartDocument(TestFiles::Filename(path), gbk, {}, false, 0, 0).status == OpenStatus::Opened,
            "open native GBK duplication fixture");
    const std::string before = "a\x81]b";
    const NativeByteRanges raw{{1, 3}};
    for (const int edge : {1, 3}) {
        for (const bool split : {false, true}) {
            editor->Send(TargetWholeDocument);
            editor->ReplaceTargetWithNativeBytes(before, raw);
            editor->Send(EmptyUndoBuffer);
            editor->Send(SetSavePoint);
            editor->Send(SetSel, 2, edge);
            if (split) editor->Send(AddSelection, 2, edge == 1 ? 3 : 1);
            Menu(frame, "Duplicate");
            const auto check = [&] {
                Require(TestEditor::Text(editor) == "a\x81]\x81]b" &&
                            *editor->RawNativeBytes() == NativeByteRanges{{1, 5}} && editor->Send(GetSelections) == 1 &&
                            editor->Send(GetSelectionStart) == 1 && editor->Send(GetSelectionEnd) == 3,
                        "Duplicate copies a native pair once and selects the entire original character");
            };
            check();
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before && *editor->RawNativeBytes() == raw && !editor->Send(CanUndo),
                    "one Undo removes only the duplicated pair");
            Require(
                editor->Send(GetSelections) == (split ? 2 : 1) && editor->Send(GetSelectionNAnchor, 0) == 2 &&
                    editor->Send(GetSelectionNCaret, 0) == edge &&
                    (!split || (editor->Send(GetMainSelection) == 1 && editor->Send(GetAnchor) == (edge == 1 ? 3 : 1) &&
                                editor->Send(GetCurrentPos) == 2)),
                "Undo restores both directions and any ranges merged for the duplicate");
            editor->Send(Redo);
            check();
        }
    }
}
void LineCommands(EditorFrame* frame) {
    auto* editor = frame->Editor();
    TestEditor::ResetStream(editor, "AB\nC", 0, 1, Scintilla::EndOfLine::Lf);
    Menu(frame, "Duplicate Line");
    Require(TestEditor::Text(frame) == "AB\nAB\nC", "Duplicate Line copies the complete caret line");
    TestEditor::RequireSelection(editor, 0, 1, "Duplicate Line retains selection before insertion");
    TestEditor::ResetStream(editor, "AB\nC", 1, 4);
    Menu(frame, "Transpose");
    Require(TestEditor::Text(frame) == "C\nAB", "Transpose swaps caret line content with preceding logical line");
    TestEditor::RequireSelection(editor, 2, 2, "Transpose collapses selection at current line start");
}
void History(EditorControl* editor, std::string_view before, std::string_view after) {
    using enum Scintilla::Message;
    Require(editor->Send(CanUndo) && editor->Send(GetModify), "command records original history");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "single Undo restores complete operation and save point");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == after && !editor->Send(CanRedo) && editor->Send(GetModify),
            "single Redo restores complete operation");
}
void StreamFixtures(EditorFrame* frame) {
    using enum Scintilla::Message;
    for (const bool mixed : {false, true}) {
        for (const bool above : {false, true}) {
            auto* editor = frame->Editor();
            const auto before = mixed ? "a\rXY\nb" : "a\nXY\nb";
            const auto after = above ? (mixed ? "a\rb\nXY" : "a\nb\nXY") : (mixed ? "XY\ra\nb" : "XY\na\nb");
            const int pos = above ? 5 : 3;
            TestEditor::ResetStream(editor, before, pos, pos);
            const auto middle = editor->Send(MarkerAdd, 1, 0);
            const auto bottom = editor->Send(MarkerAdd, 2, 0);
            const auto check = [&] {
                Require(editor->Send(MarkerLineFromHandle, middle) == 1 &&
                            editor->Send(MarkerLineFromHandle, bottom) == 2,
                        mixed ? "Transpose preserves mixed-ending row markers" : "Transpose preserves LF row markers");
            };
            Menu(frame, "Transpose");
            check();
            History(editor, before, after);
            check();
            TestEditor::RequireSelection(editor, above ? 4 : 3, above ? 4 : 3, "Transpose caret follows the separator");
            editor->Send(Undo);
            check();
            editor->Send(MarkerDeleteHandle, middle);
            editor->Send(MarkerDeleteHandle, bottom);
        }
    }
    struct Fixture {
        const char* command;
        const char* before;
        intptr_t anchor;
        intptr_t caret;
        const char* after;
        intptr_t resultAnchor;
        intptr_t resultCaret;
        Scintilla::EndOfLine mode = Scintilla::EndOfLine::Lf;
    };
    // Literal outcomes from Editor::Duplicate/LineTranspose in pinned 89b8b36.
    const std::array<Fixture, 27> fixtures = {{
        {"Duplicate", "A\r", 2, 2, "A\r\r\n", 2, 2},
        {"Duplicate Line", "\nB", 0, 0, "\r\n\nB", 0, 0, Scintilla::EndOfLine::Cr},
        {"Duplicate Line", "A\nB", 1, 1, "A\rA\nB", 1, 1, Scintilla::EndOfLine::Cr},
        {"Transpose", "a\rB\n\nq", 4, 4, "a\r\r\nB\nq", 4, 4},
        {"Transpose", "a\n\rB\nq", 3, 3, "a\nB\r\n\nq", 5, 5},
        {"Duplicate", "", 0, 0, "\n", 0, 0},
        {"Duplicate", "AB", 1, 1, "AB\nAB", 1, 1},
        {"Duplicate", "AB\nC", 1, 0, "AAB\nC", 1, 0},
        {"Duplicate", "A\nB", 0, 2, "A\nA\nB", 0, 2},
        {"Duplicate", "A\nB", 2, 0, "A\nA\nB", 2, 0},
        {"Duplicate", "A\nB", 2, 2, "A\nB\nB", 2, 2},
        {"Duplicate", "A\n", 2, 2, "A\n\n", 2, 2},
        {"Duplicate", "中😀\n尾", 0, 7, "中😀中😀\n尾", 0, 7},
        {"Duplicate", "A\rB", 0, 2, "A\rA\rB", 0, 2},
        {"Duplicate Line", "", 0, 0, "\r\n", 0, 0, Scintilla::EndOfLine::CrLf},
        {"Duplicate Line", "AB\nCD", 1, 4, "AB\nCD\nCD", 1, 4},
        {"Duplicate Line", "AB\nCD", 4, 1, "AB\nAB\nCD", 7, 1},
        {"Duplicate Line", "A\r\nB", 0, 0, "A\nA\r\nB", 0, 0},
        {"Duplicate Line", "A\nB", 2, 2, "A\nB\r\nB", 2, 2, Scintilla::EndOfLine::CrLf},
        {"Duplicate Line", "A\rB", 2, 2, "A\rB\rB", 2, 2, Scintilla::EndOfLine::Cr},
        {"Duplicate Line", "中😀\n尾", 8, 8, "中😀\n尾\n尾", 8, 8},
        {"Transpose", "AB\nC", 0, 4, "C\nAB", 2, 2},
        {"Transpose", "A\r\nBB\nC\rD", 6, 6, "A\r\nC\nBB\rD", 5, 5},
        {"Transpose", "A\rB", 2, 2, "B\rA", 2, 2, Scintilla::EndOfLine::Cr},
        {"Transpose", "A\r\n", 3, 3, "\r\nA", 2, 2, Scintilla::EndOfLine::CrLf},
        {"Transpose", "中😀\r\n尾", 9, 12, "尾\r\n中😀", 5, 5, Scintilla::EndOfLine::CrLf},
        {"Transpose", "same\nsame", 6, 6, "same\nsame", 5, 5},
    }};
    auto* editor = frame->Editor();
    for (const auto& fixture : fixtures) {
        TestEditor::ResetStream(editor, fixture.before, fixture.anchor, fixture.caret, fixture.mode);
        Menu(frame, fixture.command);
        if (TestEditor::Text(frame) != fixture.after)
            std::println(stderr, "{} before=<{}> actual=<{}> expected=<{}>", fixture.command, fixture.before,
                         TestEditor::Text(frame).c_str(), fixture.after);
        Require(TestEditor::Text(frame) == fixture.after, "literal original stream result");
        TestEditor::RequireSelection(editor, fixture.resultAnchor, fixture.resultCaret,
                                     "original stream selection endpoints");
        Require(editor->Send(Message::GetEOLMode) == static_cast<intptr_t>(std::to_underlying(fixture.mode)),
                "EOL insertion mode survives");
        History(editor, fixture.before, fixture.after);
    }
    std::puts("PASS: stream/caret/empty/reversed/Unicode/EOL/unterminated fixtures and single-action Undo/Redo");
}
void AvailabilityAndNoChange(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const std::array<std::pair<const char*, const char*>, 3> commands = {
        {{"Duplicate", "Alt+D"}, {"Duplicate Line", "Ctrl+D"}, {"Transpose", "Alt+S"}}};
    for (const auto& [label, shortcut] : commands) {
        const int id = CommandId(frame, label);
        Require(frame->GetMenuBar()->FindItem(id)->GetItemLabel().AfterFirst('\t') == shortcut,
                "native menu advertises exact original modifier");
        for (const char* text : {"", "AB\nCD"}) {
            TestEditor::ResetStream(editor, text);
            frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
            Require(frame->GetMenuBar()->IsEnabled(id), "original commands stay enabled for empty document/caret");
        }
        TestEditor::ResetStream(editor, "AB\nCD", 1, 4);
        editor->Send(SetReadOnly, 1);
        const auto revision = editor->DocumentRevision();
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(frame->GetMenuBar()->IsEnabled(id), "original menus remain enabled on read-only documents");
        Menu(frame, label);
        Require(TestEditor::Text(editor) == "AB\nCD" && editor->DocumentRevision() == revision &&
                    !editor->Send(CanUndo) && !editor->Send(GetModify),
                "read-only core rejects text edits and history");
        const bool transpose = std::string(label) == "Transpose";
        TestEditor::RequireSelection(editor, 1, transpose ? 1 : 4,
                                     "read-only transpose still follows original caret repair");
    }
    for (const char* text : {"", "AB\nCD", "\n\n"}) {
        TestEditor::ResetStream(editor, text);
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        const bool emptyLines = std::string(text) == "\n\n";
        editor->Send(SetSel, emptyLines ? 1 : 0, emptyLines ? 1 : 0);
        Menu(frame, "Transpose");
        Require(TestEditor::Text(editor) == text && editor->Send(CanRedo) && !editor->Send(CanUndo) &&
                    !editor->Send(GetModify),
                "first-line and empty-line transpose preserve pending Redo and save point");
    }
    TestEditor::ResetStream(editor, "A\nB", 0, 0);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
    Menu(frame, "Duplicate Line");
    Require(!editor->Send(CanRedo), "text-changing duplication replaces pending Redo");
    TestEditor::ResetStream(editor, "AB\nCD", 4, 1);
    Menu(frame, "Transpose");
    Require(TestEditor::Text(editor) == "AB\nCD" && !editor->Send(CanUndo),
            "reversed selection with caret on first logical line does not transpose its final line");
    TestEditor::RequireSelection(editor, 4, 1, "first-line transpose preserves reversed selection");
    std::puts("PASS: original availability, read-only caret repair, unchanged history and pending Redo");
}
void Rectangle(EditorControl* editor, intptr_t anchor, intptr_t caret) {
    editor->Send(Message::SetRectangularSelectionAnchor, anchor);
    editor->Send(Message::SetRectangularSelectionCaret, caret);
}
void RectangleDuplication(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    for (const bool reverse : {false, true}) {
        TestEditor::ResetStream(editor, "ABC\nDEF", 0, 0, Scintilla::EndOfLine::Lf);
        Rectangle(editor, reverse ? 7 : 1, reverse ? 1 : 7);
        Menu(frame, "Duplicate");
        Require(TestEditor::Text(editor) == "ABCBC\nDEFEF" && editor->Send(SelectionIsRectangle),
                "rectangle duplicates selected columns on each physical line");
        Require(editor->Send(GetRectangularSelectionAnchor) == (reverse ? 9 : 1) &&
                    editor->Send(GetRectangularSelectionCaret) == (reverse ? 1 : 9),
                "rectangle restores original column span and vertical direction");
        History(editor, "ABC\nDEF", "ABCBC\nDEFEF");
        TestEditor::ResetStream(editor, "ABC\nDEF", 0, 0, Scintilla::EndOfLine::Lf);
        Rectangle(editor, reverse ? 5 : 3, reverse ? 3 : 5);
        Menu(frame, "Duplicate");
        const auto checkOriginal = [&] {
            Require(TestEditor::Text(editor) == "ABCBC\nDEFEF" && editor->Send(SelectionIsRectangle) &&
                        editor->Send(GetSelections) == 2 &&
                        editor->Send(GetRectangularSelectionAnchor) == (reverse ? 7 : 3) &&
                        editor->Send(GetRectangularSelectionCaret) == (reverse ? 3 : 7),
                    "Duplicate retains the top-right and bottom-left corners of the original columns");
        };
        checkOriginal();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "ABC\nDEF" && !editor->Send(CanUndo) &&
                    editor->Send(SelectionIsRectangle) &&
                    editor->Send(GetRectangularSelectionAnchor) == (reverse ? 5 : 3) &&
                    editor->Send(GetRectangularSelectionCaret) == (reverse ? 3 : 5),
                "Undo restores the original right-to-left rectangle");
        editor->Send(Redo);
        checkOriginal();
        Menu(frame, "Duplicate");
        Require(TestEditor::Text(editor) == "ABCBCBC\nDEFEFEF",
                "repeating Duplicate copies only the original columns again");
        TestEditor::ResetStream(editor, "ABC\nDEF", 0, 0, Scintilla::EndOfLine::Lf);
        Rectangle(editor, reverse ? 7 : 1, reverse ? 1 : 7);
        Menu(frame, "Duplicate Line");
        Require(TestEditor::Text(editor) == "ABC\nABC\nDEF\nDEF" && editor->Send(SelectionIsRectangle),
                "rectangle line duplication copies each caret's complete logical line");
        Require(editor->Send(GetRectangularSelectionAnchor) == (reverse ? 15 : 1) &&
                    editor->Send(GetRectangularSelectionCaret) == (reverse ? 1 : 15),
                "line duplication extends original rectangle over inserted lines");
        History(editor, "ABC\nDEF", "ABC\nABC\nDEF\nDEF");
        TestEditor::ResetStream(editor, "ABC\nD\nTAIL", 0, 0, Scintilla::EndOfLine::Lf);
        Rectangle(editor, reverse ? 5 : 1, reverse ? 1 : 5);
        editor->Send(reverse ? SetRectangularSelectionAnchorVirtualSpace : SetRectangularSelectionCaretVirtualSpace, 2);
        const auto checkCorner = [&](int bottom, int rows) {
            Require(editor->Send(SelectionIsRectangle) && editor->Send(GetSelections) == rows &&
                        editor->Send(GetRectangularSelectionAnchor) == (reverse ? bottom : 1) &&
                        editor->Send(GetRectangularSelectionCaret) == (reverse ? 1 : bottom) &&
                        editor->Send(reverse ? GetRectangularSelectionAnchorVirtualSpace
                                             : GetRectangularSelectionCaretVirtualSpace) == 2,
                    "the virtual corner stays on the bottom row without extending into TAIL");
        };
        checkCorner(5, 2);
        Menu(frame, "Duplicate Line");
        Require(TestEditor::Text(editor) == "ABC\nABC\nD\nD\nTAIL", "duplicate the selected rows only");
        checkCorner(11, 4);
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "ABC\nD\nTAIL" && !editor->Send(CanUndo),
                "one Undo restores the two original rows");
        checkCorner(5, 2);
        editor->Send(Redo);
        checkCorner(11, 4);
        TestEditor::ResetStream(editor, "", 0, 0, Scintilla::EndOfLine::Lf);
        editor->Send(TargetWholeDocument);
        editor->ReplaceTargetWithNativeBytes("ABC\n\x81@F", {{4, 6}});
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        Rectangle(editor, reverse ? 7 : 1, reverse ? 1 : 7);
        Menu(frame, "Duplicate Line");
        const auto check = [&] {
            Require(*editor->RawNativeBytes() == NativeByteRanges{{8, 10}, {12, 14}} &&
                        editor->Send(GetRectangularSelectionAnchor) == (reverse ? 15 : 1) &&
                        editor->Send(GetRectangularSelectionCaret) == (reverse ? 1 : 15),
                    "duplicated rectangle retains both native prefixes and the original corner direction");
        };
        check();
        History(editor, "ABC\n\x81@F", "ABC\nABC\n\x81@F\n\x81@F");
        check();
    }
    TestEditor::ResetStream(editor, "ABC\nDEF", 0, 0);
    Rectangle(editor, 1, 7);
    Menu(frame, "Transpose");
    Require(TestEditor::Text(editor) == "DEF\nABC" && !editor->Send(SelectionIsRectangle),
            "transpose uses main rectangle caret line and collapses shape");
    TestEditor::RequireSelection(editor, 4, 4, "transpose rectangle ends at logical line start");
    History(editor, "ABC\nDEF", "DEF\nABC");
}
void ThinDuplication(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestEditor::UseFixedWidthFont(editor);
    for (const bool reverse : {false, true}) {
        for (const auto label : {"Duplicate Line", "Duplicate"}) {
            TestEditor::ResetStream(editor, "\nbX1\naX2\n\nTAIL", 0, 0, Scintilla::EndOfLine::Lf);
            Rectangle(editor, reverse ? 9 : 0, reverse ? 0 : 9);
            editor->Send(SetRectangularSelectionAnchorVirtualSpace, 1);
            editor->Send(SetRectangularSelectionCaretVirtualSpace, 2);
            editor->Send(Clear);
            Require(TestEditor::Text(editor) == "\nb1\na2\n\nTAIL" && editor->Send(GetSelections) == 4,
                    "clearing a column leaves four carets including two empty rows");
            Menu(frame, label);
            const auto check = [&] {
                Require(TestEditor::Text(editor) == "\n\nb1\nb1\na2\na2\n\n\nTAIL",
                        "each row with a thin caret is duplicated once");
                Require(editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Thin) &&
                            editor->Send(GetSelections) == 8 && editor->Send(GetSelectionEmpty) &&
                            editor->Send(GetSelectionNCaret, reverse ? 5 : 2) == 3,
                        "duplicated column carets stay in their original column and exclude TAIL");
            };
            check();
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "\nb1\na2\n\nTAIL" && editor->Send(GetSelections) == 4,
                    "one Undo restores the original four carets");
            editor->Send(Redo);
            check();
        }
    }
}
void ProtectedDuplication(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestEditor::ProtectedStyle style(editor);
    constexpr auto before = "AB\nCD\nEF";
    const auto multiple = editor->Send(GetMultipleSelection);
    editor->Send(SetMultipleSelection, 1);
    bool preserved = true;
    for (const bool line : {false, true}) {
        for (const bool two : {false, true}) {
            TestEditor::ResetStream(editor, before, 4, line ? 4 : 3, Scintilla::EndOfLine::Lf);
            if (two) editor->Send(AddSelection, line ? 0 : 1, 0);
            const int destination = line ? 5 : 4;
            style.Protect(destination - 1);
            style.Protect(destination);
            Menu(frame, line ? "Duplicate Line" : "Duplicate");
            if (TestEditor::Text(editor) != before || editor->Send(CanUndo) || editor->Send(GetModify) ||
                editor->Send(GetSelections) != (two ? 2 : 1) || editor->Send(GetSelectionNAnchor, 0) != 4 ||
                editor->Send(GetSelectionNCaret, 0) != (line ? 4 : 3)) {
                std::println(stderr, "Duplicate line={} multiple={} produced <{}>", line, two,
                             TestEditor::Text(editor));
                preserved = false;
            }
        }
        TestEditor::ResetStream(editor, before, 3, 5, Scintilla::EndOfLine::Lf);
        style.Protect(3);
        style.Protect(4);
        Menu(frame, line ? "Duplicate Line" : "Duplicate");
        const auto after = line ? "AB\nCD\nCD\nEF" : "AB\nCDCD\nEF";
        Require(TestEditor::Text(editor) == after, "protected text can still be copied at its edge");
        History(editor, before, after);
    }
    for (const bool protectBlank : {false, true}) {
        TestEditor::ResetStream(editor, "AB\n\nCD", 3, 3, Scintilla::EndOfLine::Lf);
        editor->Send(AddSelection, 1, 1);
        editor->Send(SetMainSelection, 0);
        editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
        const int destination = protectBlank ? 3 : 2;
        style.Protect(destination - 1);
        style.Protect(destination);
        Menu(frame, "Duplicate");
        if (protectBlank) {
            Require(TestEditor::Text(editor) == "AB\n\nCD" && !editor->Send(CanUndo),
                    "protection at the selected blank row blocks duplication");
        } else {
            Require(TestEditor::Text(editor) == "AB\n\n\nCD" && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetSelectionNCaret, 1) == 1,
                    "duplicating a blank selection does not write to the secondary caret's row");
            History(editor, "AB\n\nCD", "AB\n\n\nCD");
        }
    }
    editor->Send(SetMultipleSelection, multiple);
    Require(preserved, "duplication checks all destinations before inserting a selection or a line separator");
}
void WholeLineDuplication(EditorFrame* frame) {
    using enum Scintilla::Message;
    using enum Scintilla::EndOfLine;
    constexpr auto lines = std::to_underlying(Scintilla::SelectionMode::Lines);
    auto* editor = frame->Editor();
    const auto multiple = editor->Send(GetMultipleSelection);
    editor->Send(SetMultipleSelection, 1);
    for (const bool reverse : {false, true}) {
        TestEditor::ResetStream(editor, "ABCD\nEF\nTAIL", reverse ? 3 : 1, reverse ? 1 : 3, Lf);
        editor->Send(AddSelection, 4, 4);
        editor->Send(AddSelection, 6, 6);
        editor->Send(SetMainSelection, 0);
        editor->Send(SetSelectionMode, lines);
        Require(editor->Send(GetSelections) == 3, "two carets share the selected row and one is on another row");
        Menu(frame, "Duplicate Line");
        constexpr auto expected = "ABCD\nABCD\nEF\nEF\nTAIL";
        Require(TestEditor::Text(editor) == expected && editor->Send(GetSelections) == 3 &&
                    editor->Send(GetSelectionNCaret, 2) == 11,
                "Duplicate Line visits each physical row once even with a whole-line selection");
        History(editor, "ABCD\nEF\nTAIL", expected);
    }
    for (const bool reverse : {false, true}) {
        TestEditor::ResetStream(editor, "p\nAB\r\nq", reverse ? 4 : 2, reverse ? 2 : 4, Lf);
        editor->Send(AddSelection, 7, 7);
        editor->Send(SetMainSelection, 0);
        editor->Send(SetSelectionMode, lines);
        const auto anchor = editor->Send(GetAnchor);
        const auto caret = editor->Send(GetCurrentPos);
        Menu(frame, "Duplicate");
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "p\nAB\r\nAB\r\nq",
                    "an unrelated empty caret must not turn a whole-row duplicate into inline text");
            Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 0 &&
                        editor->Send(GetSelectionMode) == lines && editor->Send(GetAnchor) == anchor &&
                        editor->Send(GetCurrentPos) == caret && editor->Send(GetSelectionNCaret, 1) == 11,
                    "the original row stays selected and the secondary caret follows its text");
        };
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "p\nAB\r\nq" && !editor->Send(CanUndo) &&
                    editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNCaret, 1) == 7,
                "Undo restores the original secondary caret");
        editor->Send(Redo);
        check();
    }
    editor->Send(SetMultipleSelection, multiple);
    struct Fixture {
        const char* before;
        intptr_t last;
        Scintilla::EndOfLine mode;
        const char* after;
    };
    for (const auto& [before, last, mode, after] :
         {Fixture{"p\nAB\nq", 1, CrLf, "p\nAB\nAB\nq"}, Fixture{"p\nAB\r\nC\nq", 2, Cr, "p\nAB\r\nC\nAB\r\nC\nq"},
          Fixture{"p\nAB\n\nq", 2, Lf, "p\nAB\n\nAB\n\nq"}, Fixture{"p\nAB\nC", 2, CrLf, "p\nAB\nC\r\nAB\nC"},
          Fixture{"p\nAB\r", 2, Lf, "p\nAB\r\r\nAB\r"}, Fixture{"p\n\nAB\rq", 2, Cr, "p\n\nAB\r\n\nAB\rq"}}) {
        for (const bool reverse : {false, true}) {
            TestEditor::ResetStream(editor, before, 0, 0, mode);
            const auto bottom = editor->Send(PositionFromLine, last);
            editor->Send(SetSel, reverse ? bottom : 2, reverse ? 2 : bottom);
            editor->Send(SetSelectionMode, lines);
            const auto anchor = editor->Send(GetAnchor);
            const auto caret = editor->Send(GetCurrentPos);
            Menu(frame, "Duplicate");
            Require(TestEditor::Text(editor) == after, "Duplicate keeps whole rows separate from their copies");
            const auto check = [&] {
                Require(editor->Send(GetSelectionMode) == lines && editor->Send(GetAnchor) == anchor &&
                            editor->Send(GetCurrentPos) == caret,
                        "whole-line duplication retains the original rows and direction");
            };
            check();
            History(editor, before, after);
            check();
        }
    }
}
void MultipleSelectionDuplication(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    for (const auto label : {"Duplicate", "Duplicate Line"}) {
        TestEditor::ResetStream(editor, "a中b", 2, 2, Scintilla::EndOfLine::Lf);
        const auto typing = editor->Send(GetAdditionalSelectionTyping);
        editor->Send(SetMultipleSelection, 1);
        editor->Send(SetAdditionalSelectionTyping, 1);
        editor->Send(AddSelection, 4, 4);
        Menu(frame, label);
        wxKeyEvent event(wxEVT_CHAR);
        event.m_keyCode = event.m_uniChar = 'X';
        event.SetEventObject(editor);
        editor->GetEventHandler()->ProcessEvent(event);
        Require(TestEditor::Text(editor) == "a中Xb\na中b",
                "typing after duplication inserts once at a shared character boundary");
        editor->Send(Undo);
        Require(editor->Send(GetSelections) == 1 && editor->Send(GetCurrentPos) == 4,
                "undoing typing restores the aligned caret");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "a中b" && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetSelectionNCaret, 0) == 2 && editor->Send(GetCurrentPos) == 4 &&
                    !editor->Send(CanUndo),
                "undoing duplication restores both original byte carets");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == "a中b\na中b" && editor->Send(GetSelections) == 1 &&
                    editor->Send(GetCurrentPos) == 4,
                "redoing duplication keeps the merged caret");
        editor->Send(SetAdditionalSelectionTyping, typing);
        for (const bool backwards : {false, true}) {
            constexpr auto before = "ABCD\nEF\nTAIL";
            constexpr auto after = "ABCD\nABCD\nEF\nEF\nTAIL";
            const auto first = backwards ? 6 : 1;
            const auto last = backwards ? 1 : 6;
            TestEditor::ResetStream(editor, before, first, first, Scintilla::EndOfLine::Lf);
            editor->Send(SetMultipleSelection, 1);
            editor->Send(AddSelection, 3, 3);
            editor->Send(AddSelection, last, last);
            editor->Send(SetMainSelection, 1);
            Menu(frame, label);
            const auto check = [&] {
                Require(TestEditor::Text(editor) == after, "two carets on one line produce one copy of that line");
                Require(editor->Send(GetSelections) == 3 && editor->Send(GetMainSelection) == 1 &&
                            editor->Send(GetSelectionNCaret, 0) == (backwards ? 11 : 1) &&
                            editor->Send(GetSelectionNCaret, 1) == 3 &&
                            editor->Send(GetSelectionNCaret, 2) == (backwards ? 1 : 11),
                        "duplicating distinct rows keeps all carets on their originals");
            };
            check();
            History(editor, before, after);
            check();
        }
    }
    TestEditor::ResetStream(editor, "ABCD\nTAIL", 0, 1, Scintilla::EndOfLine::Lf);
    editor->Send(AddSelection, 4, 3);
    Menu(frame, "Duplicate");
    Require(TestEditor::Text(editor) == "AABCDD\nTAIL", "separate text selections still duplicate independently");
    History(editor, "ABCD\nTAIL", "AABCDD\nTAIL");
    TestEditor::ResetStream(editor, "A\r\rB", 2, 2, Scintilla::EndOfLine::Lf);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(AddSelection, 4, 4);
    Menu(frame, "Duplicate Line");
    Require(TestEditor::Text(editor) == "A\r\r\n\rB\nB", "only the empty line needs a wider separator");
    Require(editor->Send(GetSelectionNCaret, 0) == 2 && editor->Send(GetSelectionNCaret, 1) == 6,
            "carets track the widened and ordinary separators");
    History(editor, "A\r\rB", "A\r\r\n\rB\nB");
    for (const bool line : {false, true}) {
        TestEditor::ResetStream(editor, "AB\nCD", 0, 1, Scintilla::EndOfLine::Lf);
        editor->Send(SetMultipleSelection, 1);
        editor->Send(AddSelection, 4, 3);
        Menu(frame, line ? "Duplicate Line" : "Duplicate");
        const char* after = line ? "AB\nAB\nCD\nCD" : "AAB\nCCD";
        Require(TestEditor::Text(editor) == after && editor->Send(GetSelections) == 2,
                "duplication processes all independent selections");
        Require(editor->Send(GetSelectionNAnchor, 0) == 0 && editor->Send(GetSelectionNCaret, 0) == 1 &&
                    editor->Send(GetSelectionNAnchor, 1) == (line ? 6 : 4) &&
                    editor->Send(GetSelectionNCaret, 1) == (line ? 7 : 5),
                "all selection endpoints track original inserted bytes");
        History(editor, "AB\nCD", after);
    }
    TestEditor::ResetStream(editor, "AB\nCD", 0, 1);
    editor->Send(AddSelection, 4, 3);
    Menu(frame, "Transpose");
    Require(TestEditor::Text(editor) == "CD\nAB" && editor->Send(GetSelections) == 1,
            "transpose uses only the main caret and clears additional ranges");
    TestEditor::RequireSelection(editor, 3, 3, "multiple-selection transpose collapses at original computed start");
    History(editor, "AB\nCD", "CD\nAB");
    editor->Send(SetMultipleSelection, 0);
}
void VirtualSpaceDuplication(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    for (const char* label : {"Duplicate", "Duplicate Line"}) {
        TestEditor::ResetStream(editor, "AB\nCD", 2, 2, Scintilla::EndOfLine::Lf);
        editor->Send(SetVirtualSpaceOptions,
                     static_cast<uintptr_t>(std::to_underlying(Scintilla::VirtualSpace::UserAccessible)));
        editor->Send(SetSelectionNAnchorVirtualSpace, 0, 3);
        editor->Send(SetSelectionNCaretVirtualSpace, 0, 3);
        Menu(frame, label);
        Require(TestEditor::Text(editor) == "AB\nAB\nCD", "empty virtual-space range duplicates line without padding");
        // SelectionPosition::MoveForInsertDelete consumes three virtual columns
        // across the inserted LF and AB, without adding padding bytes.
        TestEditor::RequireSelection(editor, 5, 5, "original insert notifications consume virtual columns");
        Require(editor->Send(GetSelectionNAnchorVirtualSpace, 0) == 0 &&
                    editor->Send(GetSelectionNCaretVirtualSpace, 0) == 0,
                "original virtual columns become positions within inserted text");
        History(editor, "AB\nCD", "AB\nAB\nCD");
        for (const auto spaces : {1, 3, 4}) {
            TestEditor::ResetStream(editor, "中\nx", 3, 3, Scintilla::EndOfLine::CrLf);
            editor->Send(SetSelectionNAnchorVirtualSpace, 0, spaces);
            editor->Send(SetSelectionNCaretVirtualSpace, 0, spaces);
            Menu(frame, label);
            const auto expected = spaces == 1 ? 5 : 8;
            TestEditor::RequireSelection(editor, expected, expected,
                                         "duplicating a line from virtual space keeps CRLF and UTF-8 intact");
            History(editor, "中\nx", "中\r\n中\nx");
            TestEditor::RequireSelection(editor, expected, expected, "redo restores a complete character boundary");
        }
    }
    for (const bool reverse : {false, true}) {
        for (const bool newline : {false, true}) {
            const char* before = newline ? "A\r\n" : "中\nx";
            const auto start = newline ? 1 : 0;
            const auto end = newline ? 5 : 6;
            TestEditor::ResetStream(editor, before, reverse ? 3 : start, reverse ? start : 3);
            editor->Send(reverse ? SetSelectionNAnchorVirtualSpace : SetSelectionNCaretVirtualSpace, 0, 1);
            Menu(frame, "Duplicate");
            TestEditor::RequireSelection(editor, reverse ? end : start, reverse ? start : end,
                                         "virtual selection endpoint consumes a complete duplicated character");
            History(editor, before, newline ? "A\r\n\r\n" : "中中\nx");
            TestEditor::RequireSelection(editor, reverse ? end : start, reverse ? start : end,
                                         "Redo keeps the duplicated selection outside UTF-8 and CRLF");
        }
    }
    TestEditor::ResetStream(editor, "AB\nCD", 2, 2);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
    editor->Send(SetSelectionNAnchorVirtualSpace, 0, 2);
    editor->Send(SetSelectionNCaretVirtualSpace, 0, 4);
    Menu(frame, "Duplicate");
    Require(TestEditor::Text(editor) == "AB\nCD" && editor->Send(CanRedo) && !editor->Send(CanUndo) &&
                !editor->Send(GetModify),
            "nonempty virtual-only selection duplicates zero bytes and retains pending Redo");
    TestEditor::RequireSelection(editor, 2, 2, "virtual-only byte endpoints survive unchanged duplication");
    Require(editor->Send(GetSelectionNAnchorVirtualSpace, 0) == 2 &&
                editor->Send(GetSelectionNCaretVirtualSpace, 0) == 4,
            "unchanged virtual-only duplication retains distinct virtual endpoints");
    TestEditor::ResetStream(editor, "AB\nCD", 5, 5);
    editor->Send(SetSelectionNAnchorVirtualSpace, 0, 2);
    editor->Send(SetSelectionNCaretVirtualSpace, 0, 2);
    Menu(frame, "Transpose");
    Require(TestEditor::Text(editor) == "CD\nAB", "transpose ignores virtual columns when choosing logical line");
    TestEditor::RequireSelection(editor, 3, 3, "transpose resets caret to logical line start");
    Require(editor->Send(GetSelectionNCaretVirtualSpace, 0) == 0, "transpose clears virtual caret columns");
    editor->Send(SetVirtualSpaceOptions, 0);
    TestEditor::ResetStream(editor, "AB\nCD", 0, 0, Scintilla::EndOfLine::Lf);
    Rectangle(editor, 1, 4);
    Menu(frame, "Duplicate");
    Require(TestEditor::Text(editor) == "AB\nAB\nCD\nCD" && editor->Send(SelectionIsRectangle),
            "empty rectangle forces complete-line duplication for all ranges");
    Require(editor->Send(GetRectangularSelectionAnchor) == 1 && editor->Send(GetRectangularSelectionCaret) == 10,
            "empty rectangle extends over inserted physical lines at original column");
}
void ShapedSelections(EditorFrame* frame) {
    RectangleDuplication(frame);
    ThinDuplication(frame);
    ProtectedDuplication(frame);
    WholeLineDuplication(frame);
    MultipleSelectionDuplication(frame);
    VirtualSpaceDuplication(frame);
    std::puts("PASS: rectangle/multiple/virtual selections, exact endpoints and grouped history");
}
void WrappedLines(EditorFrame* frame) {
    auto* editor = frame->Editor();
    frame->SetSize(320, 300);
    TestEditor::ResetStream(editor,
                            "one two three four five six seven eight nine ten eleven twelve thirteen fourteen\nZ", 0,
                            30, Scintilla::EndOfLine::Lf);
    editor->Send(Message::SetWrapMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::Wrap::Word)));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (editor->Send(Message::WrapCount, 0) <= 1 && std::chrono::steady_clock::now() < deadline) {
        wxYield();
        wxMilliSleep(10);
    }
    Require(editor->Send(Message::WrapCount, 0) > 1, "fixture has actual wrapped display lines");
    Menu(frame, "Transpose");
    Require(TestEditor::Text(editor) ==
                    "one two three four five six seven eight nine ten eleven twelve thirteen fourteen\nZ" &&
                !editor->Send(Message::CanUndo),
            "first logical line transpose ignores wrapped display rows");
    TestEditor::RequireSelection(editor, 0, 30, "first logical line retains selection despite wrapping");
    Menu(frame, "Duplicate Line");
    Require(TestEditor::Text(editor) ==
                "one two three four five six seven eight nine ten eleven twelve thirteen fourteen\n"
                "one two three four five six seven eight nine ten eleven twelve thirteen fourteen\nZ",
            "line duplication copies complete logical line under display wrapping");
    TestEditor::RequireSelection(editor, 0, 30, "wrapping does not alter original duplication endpoints");
    TestEditor::ResetStream(editor,
                            "one two three four five six seven eight nine ten eleven twelve thirteen fourteen\nZ", 0, 3,
                            Scintilla::EndOfLine::Lf);
    Menu(frame, "Duplicate");
    Require(TestEditor::Text(editor) ==
                "oneone two three four five six seven eight nine ten eleven twelve thirteen fourteen\nZ",
            "selection duplication under wrapping retains exact selected-byte scope");
    TestEditor::RequireSelection(editor, 0, 3, "wrapped selection duplication retains endpoints");
    editor->Send(Message::SetWrapMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::Wrap::None)));
    std::puts("PASS: wrapping retains logical-line scope and first-line boundary");
}
void SavedBytes(EditorFrame* frame) {
    struct Fixture {
        const char* name;
        FileEncoding encoding;
        std::string before;
        std::array<std::string, 3> after;
    };
    const std::array<Fixture, 3> fixtures = {{
        {"utf8-bom",
         FileEncoding::Utf8,
         "\x{ef}\x{bb}\x{bf}中\r\nB",
         {"\x{ef}\x{bb}\x{bf}中中\r\nB", "\x{ef}\x{bb}\x{bf}中\r\n中\r\nB",
          "\x{ef}\x{bb}\x{bf}"
          "B\r\n中"}},
        {"gbk",
         FileEncoding::Gbk,
         "\x{d6}\x{d0}\r\nB",
         {"\x{d6}\x{d0}\x{d6}\x{d0}\r\nB", "\x{d6}\x{d0}\r\n\x{d6}\x{d0}\r\nB", "B\r\n\x{d6}\x{d0}"}},
        {"utf16le-bom",
         FileEncoding::Utf16Le,
         std::string("\x{ff}\x{fe}\x{2d}\x{4e}\r\0\n\0B\0", 10),
         {std::string("\x{ff}\x{fe}\x{2d}\x{4e}\x{2d}\x{4e}\r\0\n\0B\0", 12),
          std::string("\x{ff}\x{fe}\x{2d}\x{4e}\r\0\n\0\x{2d}\x{4e}\r\0\n\0B\0", 16),
          std::string("\x{ff}\x{fe}"
                      "B\0\r\0\n\0\x{2d}\x{4e}",
                      10)}},
    }};
    const std::array<const char*, 3> commands = {"Duplicate", "Duplicate Line", "Transpose"};
    const std::array<const char*, 3> text = {"中中\r\nB", "中\r\n中\r\nB", "B\r\n中"};
    const auto directory = TestFiles::TemporaryDirectory("duplicate-transpose");
    std::filesystem::create_directory(directory);
    for (const auto& fixture : fixtures) {
        for (size_t operation = 0; operation < commands.size(); ++operation) {
            const auto path = directory / (std::string(fixture.name) + std::to_string(operation) + ".txt");
            TestFiles::WriteBytes(path, fixture.before);
            auto* editor = frame->Editor();
            editor->Send(Message::SetSavePoint);
            Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened,
                    "encoded fixture opens through application file operation");
            editor->Send(Message::SetSel, operation == 2 ? 5 : 0, operation == 0 ? 3 : operation == 2 ? 5 : 0);
            Menu(frame, commands[operation]);
            Require(TestEditor::Text(editor) == text[operation] && frame->DocumentEncoding() == fixture.encoding,
                    "core commands preserve document codec and literal Unicode content");
            const TestFiles::EncodedFixture expected{fixture.name, fixture.encoding, fixture.before,
                                                     fixture.after[operation]};
            TestFiles::RequireSavedUndoRedo(frame, path, expected,
                                            {"Save produces independent original encoded bytes",
                                             "Undo and Save restore independent source bytes",
                                             "Redo and Save restore independent transformed bytes"});
            std::println("PASS: {} {} saved bytes/BOM/Undo/Redo", fixture.name, commands[operation]);
        }
    }
    std::filesystem::remove_all(directory);
}
void NativeKey(EditorFrame* frame, int key, bool control, bool alt, bool shift = false) {
#ifdef __WXMSW__
    auto* editor = frame->Editor();
    editor->SetFocus();
    wxYield();
    BYTE previous[256];
    Require(GetKeyboardState(previous), "read native test thread keyboard state");
    BYTE modified[256];
    std::copy(std::begin(previous), std::end(previous), std::begin(modified));
    modified[VK_CONTROL] = control ? 0x80 : 0;
    modified[VK_MENU] = alt ? 0x80 : 0;
    modified[VK_SHIFT] = shift ? 0x80 : 0;
    Require(SetKeyboardState(modified), "set native test thread shortcut modifiers");
    MSG message{};
    message.hwnd = static_cast<HWND>(editor->GetHandle());
    message.message = alt ? WM_SYSKEYDOWN : WM_KEYDOWN;
    message.wParam = key;
    // wxMSW reads Alt from the message context, including an unhandled accelerator.
    message.lParam = alt ? (LPARAM{KF_ALTDOWN} << 16) : 0;
    if (!frame->MSWTranslateMessage(&message))
        SendMessageW(message.hwnd, message.message, message.wParam, message.lParam);
    SendMessageW(message.hwnd, alt ? WM_SYSKEYUP : WM_KEYUP, key, message.lParam);
    SetKeyboardState(previous);
#else
    NativeKeys::Shortcut(frame, key, control, alt, shift);
#endif
    wxYield();
}
void Shortcuts(EditorFrame* frame) {
    auto* editor = frame->Editor();
    TestEditor::ResetStream(editor, "AB\nCD", 0, 1, Scintilla::EndOfLine::Lf);
    NativeKey(frame, 'D', false, true);
    Require(TestEditor::Text(editor) == "AAB\nCD", "native Alt+D duplicates selected bytes exactly once");
    History(editor, "AB\nCD", "AAB\nCD");
    TestEditor::ResetStream(editor, "AB\nCD", 0, 1, Scintilla::EndOfLine::Lf);
    NativeKey(frame, 'D', true, false);
    Require(TestEditor::Text(editor) == "AB\nAB\nCD", "native Ctrl+D duplicates complete caret line exactly once");
    History(editor, "AB\nCD", "AB\nAB\nCD");
    TestEditor::ResetStream(editor, "AB\nCD", 0, 4);
    NativeKey(frame, 'S', false, true);
    Require(TestEditor::Text(editor) == "CD\nAB", "native Alt+S transposes main caret line exactly once");
    History(editor, "AB\nCD", "CD\nAB");
    TestEditor::ResetStream(editor, "AB\nCD", 0, 1);
    NativeKey(frame, 'D', true, false, true);
    Require(TestEditor::Text(editor) == "CD", "native Ctrl+Shift+D remains original whole-line deletion");
    History(editor, "AB\nCD", "CD");
    TestEditor::ResetStream(editor, "0x10\nCD", 0, 4);
    NativeKey(frame, 'D', true, true);
    Require(TestEditor::Text(editor) == "16\nCD", "native Ctrl+Alt+D routes the original decimal conversion");
    History(editor, "0x10\nCD", "16\nCD");
    TestEditor::ResetStream(editor, "AB\nCD", 0, 4);
    NativeKey(frame, 'D', true, true);
    Require(TestEditor::Text(editor) == "AB\nCD", "Ctrl+Alt+D preserves nonnumeric bytes without duplication");
    History(editor, "AB\nCD", "AB\nCD");
    for (const auto& [key, gesture] :
         {std::pair{'D', "alt+shift+d"}, std::pair{'S', "alt+shift+s"}, std::pair{'D', "ctrl+alt+shift+d"}}) {
        using enum Scintilla::Message;
        TestEditor::ResetStream(editor, "AB\nCD", 0, 4);
        NativeKey(frame, key, std::string(gesture) == "ctrl+alt+shift+d", true, true);
        if (TestEditor::Text(editor) != "AB\nCD" || editor->Send(CanUndo))
            std::println(stderr, "Native {} produced <{}>; CanUndo={:d}", gesture, TestEditor::Text(editor).c_str(),
                         static_cast<long long>(editor->Send(CanUndo)));
        Require(TestEditor::Text(editor) == "AB\nCD" && !editor->Send(CanUndo),
                "extra modifiers do not route duplication/transposition");
    }
    std::puts("PASS: native Alt+D/Ctrl+D/Alt+S, distinct Ctrl+Shift+D/Ctrl+Alt+D and exact extra-modifier routing");
}
class DuplicateTransposeApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        settings_->values = OriginalSettings{};
        // Editor fixtures remove backing files before the remaining keyboard checks.
        settings_->values.fileWatching.mode = FileWatchingMode::None;
        settings_->values.wordWrap = false;
        settings_->values.warnLineEndings = false;
        settings_->values.fixLineEndings = false;
        settings_->values.fixTrailingBlanks = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "private compositor must present the owned editor before native scenarios");
                FirstSlice(frame);
                LineCommands(frame);
                StreamFixtures(frame);
                AvailabilityAndNoChange(frame);
                ShapedSelections(frame);
                WrappedLines(frame);
                SavedBytes(frame);
                Shortcuts(frame);
                PartialNativeDuplicate(frame);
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
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(DuplicateTransposeApp);
