#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include <string_view>
#include <array>
#include "file_helpers.h"
#include "native_search_helpers.h"
#include "native_transform_helpers.h"
#include "settings/settings_store.h"
#include <wx/app.h>
#include <wx/menu.h>
#include <cstdio>
#include <print>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <utility>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void Reset(EditorControl* editor, const char* text, intptr_t anchor, intptr_t caret,
           Scintilla::EndOfLine mode = Scintilla::EndOfLine::Lf) {
    TestEditor::ResetStream(editor, text, anchor, caret, mode);
}
int CommandId(EditorFrame* frame, bool merge) {
    const int id =
        frame->GetMenuBar()->FindMenuItem("Edit", merge ? "Merge Duplicate Lines" : "Remove Duplicate Lines");
    Require(id != wxNOT_FOUND, "native Edit menu exposes both original duplicate-line commands");
    return id;
}
void Command(EditorFrame* frame, bool merge) {
    NativeSearch::Command(frame, CommandId(frame, merge));
}
void NonadjacentGroups(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    for (const bool merge : {true, false}) {
        for (const auto& [mode, separator] : {std::pair{Scintilla::EndOfLine::Lf, "\n"},
                                              {Scintilla::EndOfLine::Cr, "\r"},
                                              {Scintilla::EndOfLine::CrLf, "\r\n"}}) {
            for (const std::string input : {"A\nB\nA\nC", "A\r\nB\rA\nC", "A\nB\nA\nC\nA"}) {
                const bool reverse = input.ends_with('A');
                Reset(editor, input.c_str(), reverse ? input.size() : 0, reverse ? 0 : input.size(), mode);
                const auto b = editor->Send(MarkerAdd, 1, 0);
                const auto c = editor->Send(MarkerAdd, 3, 0);
                const auto check = [&](const std::string& text, intptr_t first, intptr_t last) {
                    Require(TestEditor::Text(editor) == text,
                            "filtering keeps the original order of the surviving rows");
                    TestEditor::RequireSelection(editor, reverse ? text.size() : 0, reverse ? 0 : text.size(),
                                                 "filtering preserves the selection direction");
                    Require(editor->Send(MarkerLineFromHandle, b) == first &&
                                editor->Send(MarkerLineFromHandle, c) == last,
                            "the retained B and C rows keep their bookmark handles when filtering duplicates");
                };
                Command(frame, merge);
                const auto expected = (merge ? std::string("A") + separator : std::string{}) + "B" + separator + "C";
                check(expected, merge ? 1 : 0, merge ? 2 : 1);
                editor->Send(Undo);
                check(input, 1, 3);
                Require(!editor->Send(CanUndo), "one Undo restores the original filtered rows and separators");
                editor->Send(Redo);
                check(expected, merge ? 1 : 0, merge ? 2 : 1);
                editor->Send(MarkerDeleteHandle, b);
                editor->Send(MarkerDeleteHandle, c);
            }
        }
    }
    std::puts("PASS: native Merge/Remove nonadjacent duplicate groups retain original order");
}
void Range(EditorControl* editor, intptr_t anchor, intptr_t caret) {
    TestEditor::RequireSelection(editor, anchor, caret, "original selection direction and replacement extent");
}
void History(EditorControl* editor, std::string_view before, std::string_view after) {
    using enum Scintilla::Message;
    Require(editor->Send(CanUndo) && editor->Send(GetModify),
            "ordinary replacement records history even for identical bytes");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "one Undo restores original bytes and save point");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == after && !editor->Send(CanRedo) && editor->Send(GetModify),
            "one Redo restores complete replacement");
}
void NativeDuplicates(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    editor.Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    const auto check = [&](const std::string& input, const NativeByteRanges& ranges, unsigned options,
                           const std::string& expected, const NativeByteRanges& output) {
        EditorCoreObservation::SetNativeText(editor, input, ranges);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(SelectAll);
        editor.SortLines(SortOption::DontSort | options);
        Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == output,
                "duplicate filtering keeps native bytes distinct from Unicode text");
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == input && *editor.RawNativeBytes() == ranges && !editor.Send(CanUndo),
                "Undo restores the original lines and native ranges");
        editor.Send(Redo);
        Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == output,
                "Redo restores the filtered lines and native ranges");
    };
    // Only the middle line is raw C3 A9. The other two encode Unicode U+00E9.
    check("é\né\né", {{3, 5}}, SortOption::MergeDuplicate, "é\né", {{3, 5}});
    check("é\né\né", {{3, 5}}, SortOption::RemoveDuplicate, "é", {{0, 2}});
    check("é\né\né", {{3, 5}}, SortOption::RemoveUnique, "é\né", {});
    check("é\nB\n\né", {{0, 2}, {6, 8}}, SortOption::RemoveDuplicate, "B\n", {});
    check("é\nÉ\né", {{0, 2}, {3, 5}, {6, 8}}, SortOption::IgnoreCase | SortOption::MergeDuplicate, "é\nÉ",
          {{0, 2}, {3, 5}});
    EditorCoreObservation::SetNativeText(editor, "a\né\né", {{2, 4}});
    editor.Send(EmptyUndoBuffer);
    editor.Send(SelectAll);
    const auto first = editor.Send(MarkerAdd, 0, 0);
    const auto verify = [&](intptr_t offset) {
        Require(TestEditor::Text(&editor) == "a\né\né" &&
                    *editor.RawNativeBytes() == NativeByteRanges{{offset, offset + 2}} &&
                    editor.Send(MarkerLineFromHandle, first) == 0,
                "sorting byte-identical rows moves native provenance and keeps the untouched row bookmarked");
    };
    editor.SortLines();
    verify(5);
    editor.Send(Undo);
    verify(2);
    Require(!editor.Send(CanUndo), "the native row permutation undoes together");
    editor.Send(Redo);
    verify(5);
    editor.Send(MarkerDeleteHandle, first);
    for (const auto flags : {SortOption::MergeDuplicate, SortOption::RemoveDuplicate}) {
        EditorCoreObservation::SetNativeText(editor, "p\né\nx\né\nx", {{2, 4}});
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSel, editor.Send(GetLength), 2);
        const auto merge = flags == SortOption::MergeDuplicate;
        const auto expected = merge ? "p\nx\né\né" : "p\né\né";
        const auto raw = merge ? NativeByteRanges{{7, 9}} : NativeByteRanges{{5, 7}};
        editor.SortLines(flags);
        Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == raw,
                "filtering and reordering a partial block moves native bytes with the surviving text");
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == "p\né\nx\né\nx" && *editor.RawNativeBytes() == NativeByteRanges{{2, 4}} &&
                    !editor.Send(CanUndo),
                "Undo restores the original order, duplicate rows and native bytes");
        editor.Send(Redo);
        Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == raw,
                "Redo restores the sorted native suffix");
    }
    EditorCoreObservation::SetNativeText(editor, "p\ré\n\nq", {{2, 4}});
    editor.Send(SetSel, 2, 6);
    editor.SortLines();
    Require(TestEditor::Text(&editor) == "p\r\r\né\nq" && *editor.RawNativeBytes() == NativeByteRanges{{4, 6}},
            "widening a leading blank separator shifts native bytes with their line");
    editor.Send(Undo);
    Require(*editor.RawNativeBytes() == NativeByteRanges{{2, 4}}, "Undo restores native offsets before the empty line");
    editor.Send(Redo);
    Require(*editor.RawNativeBytes() == NativeByteRanges{{4, 6}}, "Redo restores native offsets after the empty line");
}

void NativeSortRuns(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    constexpr std::string_view prefix = "P\r";
    constexpr std::string_view suffix = "tail";
    constexpr std::string_view letters = "abcdefghijklmnopq";
    constexpr auto rowCount = static_cast<intptr_t>(letters.size());
    for (const auto& [mode, eol] : {std::pair{Scintilla::EndOfLine::Lf, "\n"},
                                    {Scintilla::EndOfLine::Cr, "\r"},
                                    {Scintilla::EndOfLine::CrLf, "\r\n"}}) {
        editor.Send(SetEOLMode, std::to_underlying(mode));
        const auto rows = [&](std::string_view order, std::string_view separator, bool duplicates) {
            NativeTextCopy text;
            text.bytes = prefix;
            for (const auto letter : order) {
                text.bytes.append(letter - 'a' + 1, letter);
                const auto offset = static_cast<intptr_t>(text.bytes.size());
                text.bytes += "é";
                text.raw.push_back({offset, offset + 2});
                text.bytes += separator;
                if (duplicates) {
                    text.bytes += "X";
                    text.bytes += separator;
                }
            }
            text.bytes += suffix;
            return text;
        };
        for (const auto& [separator, filter] : {std::pair{"\n", false}, {"\r", false}, {"\r\n", false}, {eol, true}}) {
            const auto input = rows(letters, separator, filter);
            const auto expected = rows(filter ? letters : "qponmlkjihgfedcba", eol, false);
            EditorCoreObservation::SetNativeText(editor, input.bytes, input.raw);
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSel, prefix.size(), input.bytes.size() - suffix.size());
            const auto stride = filter ? 2 : 1;
            const auto middle = editor.Send(MarkerAdd, 1 + rowCount / 2 * stride, 0);
            const auto outside = editor.Send(MarkerAdd, 1 + rowCount * stride, 0);
            const auto check = [&](const NativeTextCopy& text, intptr_t step) {
                Require(TestEditor::Text(&editor) == text.bytes && *editor.RawNativeBytes() == text.raw &&
                            editor.Send(MarkerLineFromHandle, middle) == 1 + rowCount / 2 * step &&
                            editor.Send(MarkerLineFromHandle, outside) == 1 + rowCount * step,
                        "native sort runs preserve the marked row and move each byte range with its text");
            };
            editor.SortLines(filter ? SortOption::RemoveDuplicate : SortOption::Descending);
            check(expected, 1);
            constexpr auto deleteAndInsert = 2;
            constexpr auto runsIncludingMarkedRow = 3;
            constexpr auto boundaryEndings = 3;
            const auto limit = runsIncludingMarkedRow * deleteAndInsert +
                               (std::string_view(separator) == eol ? 0 : boundaryEndings * deleteAndInsert);
            Require(editor.Send(GetUndoActions) <= limit,
                    "each unmarked run is written together instead of rebuilding native ranges for every row");
            editor.Send(Undo);
            check(input, stride);
            Require(!editor.Send(CanUndo), "one Undo restores both sides of the bookmarked row");
            editor.Send(Redo);
            check(expected, 1);
            editor.Send(MarkerDeleteHandle, middle);
            editor.Send(MarkerDeleteHandle, outside);
        }
    }
}
void EmptyRowEdges(EditorFrame* frame) {
    using enum Scintilla::Message;
    using enum Scintilla::EndOfLine;
    EditorControl editor(frame);
    for (const std::string input : {"X\rB\n\nX", "p\nX\rB\n\rX\n\nq"}) {
        const bool partial = input.starts_with("p");
        const auto start = partial ? 2 : 0;
        const auto row = partial ? 1 : 0;
        const auto expected = partial ? "p\n\nB\n\nq" : "\nB";
        Reset(&editor, input.c_str(), start, input.size() - start, Lf);
        const auto first = editor.Send(MarkerAdd, row + 1, 0);
        const auto second = editor.Send(MarkerAdd, row + 2, 0);
        const auto check = [&](const std::string& text, intptr_t line) {
            Require(TestEditor::Text(&editor) == text && editor.Send(MarkerLineFromHandle, first) == line &&
                        editor.Send(MarkerLineFromHandle, second) == line + 1,
                    "sorting a blank before a body keeps both row handles across a discarded CR");
        };
        editor.SortLines(SortOption::RemoveDuplicate);
        check(expected, row);
        editor.Send(Undo);
        check(input, row + 1);
        Require(!editor.Send(CanUndo), "Undo restores the original rows and separators in one step");
        editor.Send(Redo);
        check(expected, row);
        editor.Send(MarkerDeleteHandle, first);
        editor.Send(MarkerDeleteHandle, second);
    }
    for (const auto& [block, blankRow] : {std::pair{"X\n\nX", 2}, {"\r\nX\rX", 1}, {"X\r\nX\n\nX", 3}}) {
        const auto input = std::string("P\r") + block;
        for (const bool reverse : {false, true}) {
            Reset(&editor, input.c_str(), reverse ? input.size() : 2, reverse ? 2 : input.size(), Lf);
            const auto blank = editor.Send(MarkerAdd, blankRow, 0);
            const auto check = [&] {
                Require(TestEditor::Text(&editor) == "P\r" && editor.Send(MarkerLineFromHandle, blank) == 1,
                        "the sole surviving blank row retains its bookmark at EOF");
                Range(&editor, 2, 2);
            };
            editor.RemoveDuplicateLines();
            check();
            editor.Send(Undo);
            Require(TestEditor::Text(&editor) == input && !editor.Send(CanUndo) &&
                        editor.Send(MarkerLineFromHandle, blank) == blankRow,
                    "Undo returns the sole blank survivor's bookmark to its original row");
            editor.Send(Redo);
            check();
            editor.Send(MarkerDeleteHandle, blank);
        }
    }
    for (const auto& [mode, after] : {std::pair{Lf, "P\rB\n"}, {Cr, "P\rB\r"}, {CrLf, "P\rB\r\n"}}) {
        const std::string input = "P\rX\nB\n\nX";
        Reset(&editor, input.c_str(), input.size(), 2, mode);
        const auto blank = editor.Send(MarkerAdd, 3, 0);
        const auto check = [&](const std::string& text, intptr_t row) {
            if (editor.Send(MarkerLineFromHandle, blank) != row)
                std::println(stderr, "expected {:?} with bookmark {}, got {:?} with bookmark {}", text, row,
                             TestEditor::Text(&editor), editor.Send(MarkerLineFromHandle, blank));
            Require(TestEditor::Text(&editor) == text && editor.Send(MarkerLineFromHandle, blank) == row,
                    "a retained blank before the last duplicate stays bookmarked through Undo and Redo");
        };
        editor.RemoveDuplicateLines();
        check(after, 2);
        editor.Send(Undo);
        check(input, 3);
        editor.Send(Redo);
        check(after, 2);
        editor.Send(MarkerDeleteHandle, blank);
    }
    for (const auto& [mode, kept] : {std::pair{Lf, "\r\nB\n"}, {Cr, "\rB\r\n"}, {CrLf, "\r\nB\r\n"}}) {
        for (const auto block : {"X\n\nX\nB\nX\n", "X\r\r\nX\rB\rX\r\n", "X\r\n\nX\r\nB\nX\n"}) {
            const auto input = std::string("P\r") + block + "\nQ";
            const auto expected = std::string("P\r") + kept + "\nQ";
            Reset(&editor, input.c_str(), input.size() - 2, 2, mode);
            const auto blank = editor.Send(MarkerAdd, 2, 0);
            const auto body = editor.Send(MarkerAdd, 4, 0);
            const auto outside = editor.Send(MarkerAdd, 6, 0);
            const auto check = [&](const std::string& text, bool filtered) {
                const auto a = editor.Send(MarkerLineFromHandle, blank);
                const auto b = editor.Send(MarkerLineFromHandle, body);
                const auto c = editor.Send(MarkerLineFromHandle, outside);
                if (TestEditor::Text(&editor) != text || a != (filtered ? 1 : 2) || b != (filtered ? 2 : 4) ||
                    c != (filtered ? 3 : 6))
                    std::println(stderr, "input {:?}, expected {:?}, got {:?}, marks {}, {}, {}", input, text,
                                 TestEditor::Text(&editor), a, b, c);
                Require(TestEditor::Text(&editor) == text, "filtering preserves both surrounding line breaks");
                Require(a == (filtered ? 1 : 2) && b == (filtered ? 2 : 4) && c == (filtered ? 3 : 6),
                        "empty and nonempty rows keep their bookmarks on both sides of a filtered range");
            };
            editor.RemoveDuplicateLines();
            check(expected, true);
            editor.Send(Undo);
            check(input, false);
            editor.Send(Redo);
            check(expected, true);
            for (const auto marker : {blank, body, outside})
                editor.Send(MarkerDeleteHandle, marker);
        }
    }
}
void StreamFixtures(EditorFrame* frame) {
    // The pinned stream result "A\r\nB" loses the unselected LF row.
    for (const bool reverse : {false, true}) {
        auto* editor = frame->Editor();
        for (const bool whole : {true, false}) {
            const auto end = whole ? 4 : 6;
            Reset(editor, "A\rx\nx\n\nB", reverse ? end : 2, reverse ? 2 : end);
            if (whole) editor->SelectLines();
            Command(frame, false);
            Require(TestEditor::Text(editor) == "A\r\n\nB", "dropping all selected rows keeps the next empty line");
            Range(editor, 3, 3);
            History(editor, "A\rx\nx\n\nB", "A\r\n\nB");
            Range(editor, 3, 3);
        }
    }
    for (const bool merge : {true, false}) {
        auto* editor = frame->Editor();
        Reset(editor, "p\n\n\nq", 2, 3);
        editor->SelectLines();
        Command(frame, merge);
        const auto expected = merge ? "p\n\nq" : "p\nq";
        Require(TestEditor::Text(editor) == expected, "both selected empty lines participate in duplicate filtering");
        History(editor, "p\n\n\nq", expected);
    }
    struct Fixture {
        bool merge;
        const char* before;
        intptr_t anchor;
        intptr_t caret;
        const char* after;
        intptr_t resultAnchor;
        intptr_t resultCaret;
        Scintilla::EndOfLine mode = Scintilla::EndOfLine::Lf;
    };
    // Literal results from EditSortLines(DontSort | MergeDuplicate/RemoveDuplicate), 89b8b36.
    const std::array<Fixture, 23> fixtures = {{
        {true, "x\nx\n\nB", 0, 4, "x\r\n\nB", 0, 3, Scintilla::EndOfLine::Cr},
        {true, "A\nB\nA\nC\nA", 0, 9, "A\nB\nC", 0, 5},
        {false, "A\nB\nA\nC\nA", 9, 0, "B\nC", 3, 0},
        {true, "PRE\nA\nB\nA\nTAIL", 5, 10, "PRE\nA\nB\nTAIL", 4, 8},
        {false, "PRE\nA\nB\nA\nTAIL", 10, 5, "PRE\nB\nTAIL", 6, 4},
        {true, "PRE\nA\nB\nA\nTAIL", 5, 9, "PRE\nA\nB\nTAIL", 4, 8},
        {true, "a\nA\na\nB\nB", 0, 9, "a\nA\nB", 0, 5},
        {false, "a\nA\na\nB\nB", 0, 9, "A", 0, 1},
        {true, "\nA\n\nB\n", 0, 6, "\nA\nB\n", 0, 5},
        {false, "\nA\n\nB\n", 0, 6, "A\nB\n", 0, 4},
        {true, "A\nA\n", 0, 4, "A\n", 0, 2},
        {false, "A\nA\n", 0, 4, "", 0, 0},
        {true, "A\nA", 0, 3, "A", 0, 1},
        {false, "A\nA", 0, 3, "", 0, 0},
        {true, "A\r\nB\nA\rC", 0, 8, "A\r\nB\r\nC", 0, 7, Scintilla::EndOfLine::CrLf},
        {false, "A\r\nB\nA\rC", 8, 0, "B\r\nC", 4, 0, Scintilla::EndOfLine::CrLf},
        {true, "a\nb\na\n", 0, 6, "a\rb\r", 0, 4, Scintilla::EndOfLine::Cr},
        {false, "a\nb\na\n", 0, 6, "b\r", 0, 2, Scintilla::EndOfLine::Cr},
        {true, "中\n😀\n中\n尾", 0, 16, "中\n😀\n尾", 0, 12},
        {false, "中\n😀\n中\n尾", 16, 0, "😀\n尾", 8, 0},
        {true, "é\né\né\nX", 0, 12, "é\né\nX", 0, 8},
        {true, "A\nB", 1, 3, "A\nB", 0, 3},
        {false, "A\nB", 3, 1, "A\nB", 3, 0},
    }};
    auto* editor = frame->Editor();
    for (const auto& fixture : fixtures) {
        Reset(editor, fixture.before, fixture.anchor, fixture.caret, fixture.mode);
        Command(frame, fixture.merge);
        if (TestEditor::Text(editor) != fixture.after)
            std::println(stderr, "merge={:d} before=<{}> actual=<{}> expected=<{}>", fixture.merge, fixture.before,
                         TestEditor::Text(editor).c_str(), fixture.after);
        Require(TestEditor::Text(editor) == fixture.after, "literal original stream duplicate-line result");
        Range(editor, fixture.resultAnchor, fixture.resultCaret);
        Require(editor->Send(Message::GetEOLMode) == static_cast<intptr_t>(std::to_underlying(fixture.mode)),
                "current EOL mode survives");
        History(editor, fixture.before, fixture.after);
        Range(editor, fixture.resultAnchor, fixture.resultCaret);
    }
    std::puts("PASS: case-sensitive nonadjacent groups, empty/Unicode lines, partial/reversed endpoints, current EOL "
              "construction, final termination and identical replacement history");
}
void AvailabilityAndNoChange(EditorFrame* frame) {
    auto* editor = frame->Editor();
    for (const bool merge : {true, false}) {
        using enum Scintilla::Message;
        const int id = CommandId(frame, merge);
        Require(frame->GetMenuBar()->FindItem(id)->GetItemLabel().Find('\t') == wxNOT_FOUND,
                "original duplicate-line commands have no accelerator");
        for (const auto caret : {0, 1, 2}) {
            Reset(editor, "A\nA", 0, caret);
            frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
            Require(frame->GetMenuBar()->IsEnabled(id) == (caret == 2),
                    "original menu counts endpoint logical lines before end-at-start exclusion");
            if (merge)
                editor->MergeDuplicateLines();
            else
                editor->RemoveDuplicateLines();
            Require(TestEditor::Text(editor) == "A\nA" && !editor->Send(CanUndo) && !editor->Send(GetModify),
                    "caret and fewer than two effective lines return without replacement");
            Range(editor, 0, caret);
        }
        Reset(editor, "A\nB\nA\nC", 1, 7);
        editor->Send(SetReadOnly, 1);
        const auto revision = editor->DocumentRevision();
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(frame->GetMenuBar()->IsEnabled(id),
                "original duplicate-line menu remains enabled for read-only selection");
        Command(frame, merge);
        Require(TestEditor::Text(editor) == "A\nB\nA\nC" && !editor->Send(CanUndo) && !editor->Send(GetModify) &&
                    editor->DocumentRevision() == revision,
                "read-only core refuses byte changes, history and revision");
        Range(editor, 0, merge ? 5 : 3);
        editor->Send(SetReadOnly, 0);

        Reset(editor, "A\nB", 0, 0);
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        editor->Send(SetSel, 0, 2);
        Command(frame, merge);
        Require(editor->Send(CanRedo) && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "effective single-line early return preserves pending Redo and save point");
        editor->Send(SetSel, 0, 3);
        Command(frame, merge);
        Require(!editor->Send(CanRedo), "identical multiline replacement discards pending Redo");
        History(editor, "A\nB", "A\nB");
    }
    std::puts("PASS: original menu count, no accelerators, read-only selection repair, early no-op and pending Redo");
}
void Rectangle(EditorControl* editor, intptr_t anchor, intptr_t caret, intptr_t anchorVirtual = 0,
               intptr_t caretVirtual = 0) {
    using enum Scintilla::Message;
    editor->Send(SetRectangularSelectionAnchor, anchor);
    editor->Send(SetRectangularSelectionCaret, caret);
    editor->Send(SetRectangularSelectionAnchorVirtualSpace, anchorVirtual);
    editor->Send(SetRectangularSelectionCaretVirtualSpace, caretVirtual);
}
void RectangleDirection(EditorFrame* frame, bool reverse, bool merge) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Reset(editor, "A\nlong\nA\nlong\nTAIL", 0, 0);
    Rectangle(editor, reverse ? 12 : 1, reverse ? 1 : 12);
    Command(frame, merge);
    const char* after = merge ? "A  \nlong\nTAIL" : "TAIL";
    Require(TestEditor::Text(editor) == after,
            "rectangle reuses padding then compares complete lines, retaining original order");
    if (merge) {
        Require(editor->Send(SelectionIsRectangle) &&
                    editor->Send(GetRectangularSelectionAnchor) == (reverse ? 7 : 1) &&
                    editor->Send(GetRectangularSelectionCaret) == (reverse ? 1 : 7),
                "original rectangle endpoint columns and vertical direction restored over result lines");
    } else {
        Require(!editor->Send(SelectionIsRectangle), "empty replacement collapses rectangle to stream");
        Range(editor, 0, 0);
    }
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "A\nlong\nA\nlong\nTAIL" && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "one Undo combines rectangle padding and duplicate replacement");
    Require(editor->Send(SelectionIsRectangle) && editor->Send(GetRectangularSelectionAnchor) == (reverse ? 12 : 1) &&
                editor->Send(GetRectangularSelectionCaret) == (reverse ? 1 : 12),
            "core Undo restores original rectangular selection");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == after, "Redo restores padding plus duplicate replacement");
}
void Rectangles(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    editor->SetIndentationWidths(4, 4);
    for (const bool reverse : {false, true}) {
        Reset(editor, "p\rab\nab\n\nq", 0, 0);
        Rectangle(editor, reverse ? 7 : 3, reverse ? 3 : 7);
        Command(frame, false);
        Require(TestEditor::Text(editor) == "p\r\n\nq", "rectangle filtering keeps the next empty row");
        Range(editor, 3, 3);
        History(editor, "p\rab\nab\n\nq", "p\r\n\nq");
        Range(editor, 3, 3);
        for (const bool merge : {false, true}) {
            Reset(editor, "p\rabX\nabX\n\nq", 0, 0);
            Rectangle(editor, reverse ? 9 : 4, reverse ? 4 : 9);
            editor->Send(Clear);
            Require(TestEditor::Text(editor) == "p\rab\nab\n\nq" && editor->Send(GetSelections) == 2,
                    "clearing a column leaves two duplicate rows");
            Command(frame, merge);
            const auto expected = merge ? "p\rab\n\nq" : "p\r\n\nq";
            const auto after = merge ? 4 : 3;
            Require(TestEditor::Text(editor) == expected && editor->Send(GetSelections) == 1,
                    "filtering column carets preserves the following unselected blank row");
            Range(editor, after, after);
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "p\rab\nab\n\nq" && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Thin),
                    "Undo restores both column carets");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == expected, "Redo preserves the outside row");
            Range(editor, after, after);
        }
    }
    for (const bool reverse : {false, true})
        for (const bool merge : {true, false})
            RectangleDirection(frame, reverse, merge);
    Reset(editor, "AB\n\nA\nAB", 0, 0);
    Rectangle(editor, 0, 8, 0, 2);
    Command(frame, true);
    Require(TestEditor::Text(editor) == "AB\n\nA ",
            "rectangle padding skips truly empty lines before duplicate comparison");
    Require(editor->Send(GetRectangularSelectionAnchorVirtualSpace) == 0 &&
                editor->Send(GetRectangularSelectionCaretVirtualSpace) == 0,
            "original FindColumn restoration clears virtual columns");
    History(editor, "AB\n\nA\nAB", "AB\n\nA ");
    Reset(editor, "A\nA", 0, 0, Scintilla::EndOfLine::CrLf);
    Rectangle(editor, 0, 3);
    Command(frame, true);
    Require(TestEditor::Text(editor) == "A" && editor->Send(SelectionIsRectangle) &&
                editor->Send(GetRectangularSelectionAnchor) == 0 && editor->Send(GetRectangularSelectionCaret) == 1,
            "an unterminated result retains its single-line rectangle extent");
    History(editor, "A\nA", "A");
    for (const bool reverse : {false, true}) {
        Reset(editor, "prefix\nA\nA", 0, 0, Scintilla::EndOfLine::CrLf);
        Rectangle(editor, reverse ? 10 : 7, reverse ? 7 : 10);
        Command(frame, true);
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "prefix\nA" && editor->Send(SelectionIsRectangle) &&
                        editor->Send(GetSelections) == 1 &&
                        editor->Send(GetRectangularSelectionAnchor) == (reverse ? 8 : 7) &&
                        editor->Send(GetRectangularSelectionCaret) == (reverse ? 7 : 8),
                    "merging at EOF cannot expand the rectangle onto the preceding unselected line");
        };
        check();
        History(editor, "prefix\nA\nA", "prefix\nA");
        check();
    }
    std::puts("PASS: forward/reverse rectangle padding, full-line equality, skip-empty, virtual columns, original "
              "unterminated endpoint restoration, empty result and grouped history");
}
void SavedBytes(EditorFrame* frame) {
    const auto directory = TestFiles::TemporaryDirectory("duplicate-lines");
    std::filesystem::create_directory(directory);
    {
        using enum Scintilla::Message;
        EditorControl editor(frame);
        DocumentSession document(editor);
        const auto path = directory / "native.txt";
        TestFiles::WriteBytes(path, "seed");
        const EncodingChoice gbk(FileEncoding::Gbk, false, true);
        Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path), gbk}).status == OpenStatus::Opened,
                "open a native GBK document");
        EditorCoreObservation::SetNativeText(editor, "é\né\né", {{3, 5}});
        editor.Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
        editor.Send(SelectAll);
        editor.MergeDuplicateLines();
        Require(document.Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == "\xa8\xa6\n\xc3\xa9",
                "merge saves Unicode e-acute as GBK A8 A6 and the distinct native line as C3 A9");
    }
    struct Fixture {
        const char* name;
        FileEncoding encoding;
        std::string before;
        std::string merged;
        std::string removed;
    };
    const std::array<Fixture, 3> fixtures = {{
        {"utf8-bom", FileEncoding::Utf8, "\x{ef}\x{bb}\x{bf}中\r\nB\n中\rC", "\x{ef}\x{bb}\x{bf}中\r\nB\r\nC",
         "\x{ef}\x{bb}\x{bf}"
         "B\r\nC"},
        {"gbk", FileEncoding::Gbk, "\x{d6}\x{d0}\r\nB\n\x{d6}\x{d0}\rC", "\x{d6}\x{d0}\r\nB\r\nC", "B\r\nC"},
        {"utf16-bom", FileEncoding::Utf16Le,
         std::string("\x{ff}\x{fe}\x{2d}\x{4e}\x{0d}\0\x{0a}\0\x{42}\0\x{0a}\0\x{2d}\x{4e}\x{0d}\0"
                     "\x{43}\0",
                     18),
         std::string("\x{ff}\x{fe}\x{2d}\x{4e}\x{0d}\0\x{0a}\0\x{42}\0\x{0d}\0\x{0a}\0\x{43}\0", 16),
         std::string("\x{ff}\x{fe}\x{42}\0\x{0d}\0\x{0a}\0\x{43}\0", 10)},
    }};
    for (const auto& fixture : fixtures) {
        for (const bool merge : {true, false}) {
            using enum Scintilla::Message;
            const auto path = directory / (std::string(fixture.name) + (merge ? "-merge.txt" : "-remove.txt"));
            TestFiles::WriteBytes(path, fixture.before);
            frame->Editor()->Send(SetSavePoint);
            Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened,
                    "saved-byte fixture opens through application");
            auto* editor = frame->Editor();
            editor->Send(SetSel, 0, editor->Send(GetLength));
            Command(frame, merge);
            const auto& after = merge ? fixture.merged : fixture.removed;
            Require(frame->DocumentEncoding() == fixture.encoding && frame->Save().status == SaveStatus::Saved &&
                        TestFiles::Bytes(path) == after,
                    "Save preserves encoding/BOM with original current-mode EOL reconstruction");
            editor->Send(Undo);
            Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == fixture.before,
                    "one Undo and Save restores independent original disk bytes");
            editor->Send(Redo);
            Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == after,
                    "one Redo and Save restores independent transformed disk bytes");
            std::println("PASS: {} {} independent saved bytes, encoding/BOM/EOL and Undo/Redo", fixture.name,
                         merge ? "merge" : "remove");
        }
    }
    std::filesystem::remove_all(directory);
}
class DuplicateLinesApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        settings_->values = OriginalSettings{};
        settings_->values.wordWrap = false;
        settings_->values.warnLineEndings = false;
        settings_->values.fixLineEndings = false;
        settings_->values.fixTrailingBlanks = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        CallAfter([this, frame] {
            try {
                NonadjacentGroups(frame);
                EmptyRowEdges(frame);
                NativeDuplicates(frame);
                NativeSortRuns(frame);
                StreamFixtures(frame);
                AvailabilityAndNoChange(frame);
                Rectangles(frame);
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
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(DuplicateLinesApp);
