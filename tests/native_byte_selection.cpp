#include "native_byte_allocation.h"
#include "editor/native_byte_history.h"

namespace NativeByteTest {
namespace {
using enum Scintilla::Message;

void CheckRejectedColumnReplacement(EditorControl& editor) {
    std::string original = "A ";
    const auto tail = AppendRawRuns(original);
    auto raw = tail;
    raw.insert(raw.begin(), {0, 1});
    const auto tabs = editor.Send(GetUseTabs);
    const auto indent = editor.Send(GetTabIndents);
    const auto paste = editor.Send(GetMultiPaste);
    editor.Send(SetUseTabs, 1);
    editor.Send(SetTabIndents, 0);
    for (const bool reverse : {false, true}) {
        const auto anchor = reverse ? 1 : 0;
        const auto caret = reverse ? 0 : 1;
        for (const std::string_view operation : {"replace", "tab", "swap", "paste", "each"}) {
            editor.Send(SetMultiPaste, std::to_underlying(operation == "each" ? Scintilla::MultiPaste::Each
                                                                              : Scintilla::MultiPaste::Once));
            EditorCoreObservation::SetNativeText(editor, original, raw);
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSavePoint);
            editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
            editor.Send(Undo);
            editor.Send(SetRectangularSelectionAnchor, anchor);
            editor.Send(SetRectangularSelectionCaret, caret);
            editor.Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
            const auto replace = [&] {
                if (operation == "replace")
                    editor.Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("X"));
                else if (operation == "tab")
                    editor.Send(Tab);
                else if (operation == "swap")
                    editor.SwapClipboard();
                else
                    editor.Send(Paste);
            };
            RejectAllocation(&editor, raw.size(), replace);
            const auto originalColumn = [&] {
                Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw &&
                            !editor.Send(CanUndo) && editor.Send(CanRedo) && !editor.Send(GetModify) &&
                            editor.Send(SelectionIsRectangle) && editor.Send(GetRectangularSelectionAnchor) == anchor &&
                            editor.Send(GetRectangularSelectionCaret) == caret,
                        "the single-row rectangle retains both corners, original bytes and history");
            };
            originalColumn();
            // Swap publishes the selection before editing the document.
            if (operation == "swap") editor.Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
            replace();
            const auto expected = (operation == "tab" ? "\t" : "X") + original.substr(1);
            const auto check = [&] {
                Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == tail,
                        "retry replaces just the selected native byte on one column row");
            };
            check();
            editor.Send(Undo);
            originalColumn();
            editor.Send(Redo);
            check();
        }
    }
    editor.Send(SetUseTabs, tabs);
    editor.Send(SetTabIndents, indent);
    editor.Send(SetMultiPaste, paste);
}

void CheckRejectedColumnInput(EditorControl& editor, bool multiple, size_t skip = 0) {
    std::string original = multiple ? "A \nb " : "A ";
    const auto tail = AppendRawRuns(original);
    auto raw = tail;
    raw.insert(raw.begin(), {0, 1});
    const std::string counted = multiple ? "X\nY" : std::string("X\0Z\r\n", 5);
    for (const bool direct : {true, false}) {
        if (!direct) {
            TestEditor::ResetStream(&editor, multiple ? "X\nY" : "XYZ", 0, 0);
            editor.Send(SetRectangularSelectionAnchor, 0);
            editor.Send(SetRectangularSelectionCaret, 3);
            editor.Send(Copy);
        }
        for (const bool column : {false, true}) {
            EditorCoreObservation::SetNativeText(editor, original, raw);
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSavePoint);
            if (column) {
                editor.Send(SetRectangularSelectionAnchor, 1);
                editor.Send(SetRectangularSelectionCaret, 0);
            } else {
                editor.Send(SetSel, 1, 0);
            }
            const auto replace = [&] {
                if (direct)
                    editor.Send(ReplaceRectangular, counted.size(), reinterpret_cast<intptr_t>(counted.data()));
                else
                    editor.Send(Paste);
            };
            RejectAllocation(&editor, raw.size() + (multiple ? 2 : 0), replace, skip);
            const auto checkOriginal = [&] {
                Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw &&
                            !editor.Send(CanUndo) && !editor.Send(GetModify) &&
                            bool(editor.Send(SelectionIsRectangle)) == column && editor.Send(GetAnchor) == 1 &&
                            !editor.Send(GetCurrentPos),
                        "rejected rectangular input preserves all the original bytes and the directed selection");
            };
            checkOriginal();
            if (multiple) {
                // Neither insertion may allocate its own snapshot after deleting A.
                const auto bytes =
                    CompletionAllocationFault::ByteVectorAllocationSize(raw.size() * sizeof(NativeByteRange));
                const CompletionAllocationFault::ScopedFailure failure(bytes);
                replace();
                Require(!failure.Injected(), "column replacement uses the reserved snapshots for both rows");
            } else {
                replace();
            }
            const auto expected =
                multiple ? "X \nY" + original.substr(3) : (direct ? counted.substr(0, 3) : "XYZ") + original.substr(1);
            auto kept = tail;
            for (auto& span : kept) {
                span.start += multiple ? 1 : 2;
                span.end += multiple ? 1 : 2;
            }
            const auto check = [&] {
                Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == kept &&
                            !editor.Send(GetCurrentPos) && !editor.Send(GetAnchor) &&
                            !editor.Send(SelectionIsRectangle),
                        "retried rectangular input keeps its counted bytes and returns to the insertion origin");
            };
            check();
            editor.Send(Undo);
            checkOriginal();
            editor.Send(Redo);
            check();
        }
    }
}

void CheckRejectedColumnRows(EditorControl& editor) {
    std::string original = "AB \nCD ";
    const auto kept = AppendRawRuns(original);
    auto raw = kept;
    raw.insert(raw.begin(), {{0, 1}, {5, 6}});
    for (const bool direct : {true, false}) {
        if (!direct) {
            TestEditor::ResetStream(&editor, "XY\nPQ", 0, 0);
            editor.Send(SetRectangularSelectionAnchor, 0);
            editor.Send(SetRectangularSelectionCaret, 5);
            editor.Send(Copy);
        }
        for (const auto [anchor, caret] : {std::pair{0, 6}, {6, 0}, {2, 4}, {4, 2}}) {
            EditorCoreObservation::SetNativeText(editor, original, raw);
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSavePoint);
            editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
            editor.Send(Undo);
            editor.Send(SetRectangularSelectionAnchor, anchor);
            editor.Send(SetRectangularSelectionCaret, caret);
            const auto replace = [&] {
                if (direct)
                    editor.Send(ReplaceRectangular, 5, reinterpret_cast<intptr_t>("XY\nPQ"));
                else
                    editor.Send(Paste);
            };
            RejectAllocation(&editor, raw.size() + 2, replace, 1);
            const auto checkOriginal = [&] {
                Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw &&
                            !editor.Send(CanUndo) && editor.Send(CanRedo) && !editor.Send(GetModify) &&
                            editor.Send(SelectionIsRectangle) && editor.Send(GetRectangularSelectionAnchor) == anchor &&
                            editor.Send(GetRectangularSelectionCaret) == caret,
                        "rejecting a multi-row replacement keeps both native rows, corners and Redo");
            };
            checkOriginal();
            {
                // Without preparation, the second deletion allocates this snapshot after the first row is gone.
                const auto bytes =
                    CompletionAllocationFault::ByteVectorAllocationSize((raw.size() + 1) * sizeof(NativeByteRange));
                const CompletionAllocationFault::ScopedFailure failure(bytes);
                replace();
                Require(!failure.Injected(), "no second-row snapshot allocation after clearing the first row");
            }
            const auto check = [&] {
                Require(TestEditor::Text(&editor) == "XY \nPQ" + original.substr(6) && *editor.RawNativeBytes() == kept,
                        "multi-row replacement removes only selected native bytes");
            };
            check();
            editor.Send(Undo);
            checkOriginal();
            editor.Send(Redo);
            check();
        }
    }
}

void CheckColumnAtStreamRanges(EditorControl& editor) {
    const auto multiple = editor.Send(GetMultipleSelection);
    const auto additional = editor.Send(GetAdditionalSelectionTyping);
    const auto paste = editor.Send(GetMultiPaste);
    editor.Send(SetMultipleSelection, 1);
    std::string original = "AB \nCD ";
    const auto tail = AppendRawRuns(original);
    auto raw = tail;
    raw.insert(raw.begin(), {{0, 1}, {5, 6}});
    for (const bool direct : {true, false}) {
        if (!direct) {
            TestEditor::ResetStream(&editor, "XY\nPQ", 0, 0);
            editor.Send(SetRectangularSelectionAnchor, 0);
            editor.Send(SetRectangularSelectionCaret, 5);
            editor.Send(Copy);
        }
        for (const bool retain : {true, false}) {
            // Paste Each retains the second range even when typing would drop it.
            editor.Send(SetMultiPaste,
                        std::to_underlying(retain ? Scintilla::MultiPaste::Each : Scintilla::MultiPaste::Once));
            editor.Send(SetAdditionalSelectionTyping, direct && retain);
            EditorCoreObservation::SetNativeText(editor, original, raw);
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSavePoint);
            editor.Send(SetSel, 4, 6);
            editor.Send(AddSelection, 0, 2);
            const auto replace = [&] {
                if (direct)
                    editor.Send(ReplaceRectangular, 5, reinterpret_cast<intptr_t>("XY\nPQ"));
                else
                    editor.Send(Paste);
            };
            RejectAllocation(&editor, raw.size() + 2, replace, 1);
            const auto checkOriginal = [&] {
                Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw &&
                            !editor.Send(CanUndo) && !editor.Send(GetModify) && editor.Send(GetSelections) == 2 &&
                            editor.Send(GetMainSelection) == 1 && editor.Send(GetAnchor) == 2 &&
                            !editor.Send(GetCurrentPos),
                        "rejected column paste preserves both stream selections before filtering or deletion");
            };
            checkOriginal();
            replace();
            auto kept = tail;
            if (!retain) {
                for (auto& span : kept) {
                    span.start += 2;
                    span.end += 2;
                }
                kept.insert(kept.begin(), {7, 8});
            }
            const auto check = [&] {
                Require(TestEditor::Text(&editor) == "XY \nPQ" + original.substr(retain ? 6 : 4) &&
                            *editor.RawNativeBytes() == kept,
                        "pasting a column clears only the stream ranges retained by the command");
            };
            check();
            editor.Send(Undo);
            checkOriginal();
            editor.Send(Redo);
            check();
        }
    }
    editor.Send(SetAdditionalSelectionTyping, 1);
    const NativeByteRanges overlap{{1, 2}, {3, 4}, {5, 6}};
    EditorCoreObservation::SetNativeText(editor, "ABCD\nz", overlap);
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSel, 0, 2);
    editor.Send(AddSelection, 4, 4);
    editor.Send(SetSelectionNAnchor, 1, 1);
    Require(editor.Send(GetSelectionNEnd, 0) == 2 && editor.Send(GetSelectionNStart, 1) == 1,
            "stream ranges overlap on the native B");
    editor.Send(ReplaceRectangular, 3, reinterpret_cast<intptr_t>("X\nY"));
    const auto checkOverlap = [&] {
        Require(TestEditor::Text(&editor) == "X\nYz" && *editor.RawNativeBytes() == NativeByteRanges{{3, 4}},
                "overlap clears the shared byte once and retains the trailing native z");
    };
    checkOverlap();
    editor.Send(Undo);
    Require(TestEditor::Text(&editor) == "ABCD\nz" && *editor.RawNativeBytes() == overlap && !editor.Send(CanUndo),
            "Undo restores the native B and D at their own offsets after overlapping deletions");
    editor.Send(Redo);
    checkOverlap();
    editor.Send(SetAdditionalSelectionTyping, additional);
    editor.Send(SetMultipleSelection, multiple);
    editor.Send(SetMultiPaste, paste);
}

void CheckPlainReplacementAtRanges(EditorControl& editor) {
    const auto multiple = editor.Send(GetMultipleSelection);
    const auto additional = editor.Send(GetAdditionalSelectionTyping);
    const auto paste = editor.Send(GetMultiPaste);
    editor.Send(SetMultipleSelection, 1);
    editor.Send(SetAdditionalSelectionTyping, 1);
    const auto tabs = editor.Send(GetUseTabs);
    const auto indent = editor.Send(GetTabIndents);
    editor.Send(SetUseTabs, 1);
    editor.Send(SetTabIndents, 0);
    std::string original = "A \nB ";
    const auto tail = AppendRawRuns(original);
    auto kept = tail;
    auto raw = kept;
    raw.insert(raw.begin(), {{0, 1}, {3, 4}});
    for (auto& span : kept) {
        --span.start;
        --span.end;
    }
    for (const bool column : {false, true}) {
        for (const std::string_view command : {"type", "tab", "each", "replace", "paste", "swap"}) {
            const bool each = command == "each" || command == "tab" || command == "type";
            editor.Send(SetMultiPaste,
                        std::to_underlying(each ? Scintilla::MultiPaste::Each : Scintilla::MultiPaste::Once));
            EditorCoreObservation::SetNativeText(editor, original, raw);
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSavePoint);
            editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
            editor.Send(Undo);
            if (column) {
                editor.Send(SetRectangularSelectionAnchor, 4);
                editor.Send(SetRectangularSelectionCaret, 0);
            } else {
                editor.Send(SetSel, 3, 4);
                editor.Send(AddSelection, 0, 1);
            }
            const auto replace = [&] {
                if (command == "replace")
                    editor.Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("X"));
                else if (command == "type")
                    TypeCharacter(editor, 'X');
                else if (command == "tab")
                    editor.Send(Tab);
                else if (command == "paste" || each)
                    editor.Send(Paste);
                else
                    editor.SwapClipboard();
            };
            editor.Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
            RejectAllocation(&editor, raw.size() + (each ? 2 : 1), replace, 1);
            const auto checkOriginal = [&] {
                Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw &&
                            !editor.Send(CanUndo) && editor.Send(CanRedo) && !editor.Send(GetModify) &&
                            editor.Send(GetSelections) == 2 && bool(editor.Send(SelectionIsRectangle)) == column &&
                            !editor.Send(GetCurrentPos),
                        "plain replacement reserves the insertion before removing either selected byte");
            };
            checkOriginal();
            if (command == "swap") editor.Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
            {
                // The insertion used to allocate after both deletions.
                const auto bytes =
                    CompletionAllocationFault::ByteVectorAllocationSize((raw.size() - 1) * sizeof(NativeByteRange));
                const CompletionAllocationFault::ScopedFailure failure(bytes);
                replace();
                Require(!failure.Injected(), "plain insertion reuses the prepared byte snapshot");
            }
            const auto check = [&] {
                Require(TestEditor::Text(&editor) == (command == "tab" ? "\t \n\t"
                                                      : each           ? "X \nX"
                                                                       : "X \n") +
                                                         original.substr(4) &&
                            *editor.RawNativeBytes() == (each ? tail : kept),
                        "plain replacement inserts at exactly the requested ranges");
            };
            check();
            editor.Send(Undo);
            checkOriginal();
            editor.Send(Redo);
            check();
        }
    }
    editor.Send(SetAdditionalSelectionTyping, additional);
    editor.Send(SetMultipleSelection, multiple);
    editor.Send(SetMultiPaste, paste);
    editor.Send(SetUseTabs, tabs);
    editor.Send(SetTabIndents, indent);
}

void CheckDeleteAtRanges(EditorControl& editor) {
    const auto multiple = editor.Send(GetMultipleSelection);
    const auto additional = editor.Send(GetAdditionalSelectionTyping);
    editor.Send(SetMultipleSelection, 1);
    editor.Send(SetAdditionalSelectionTyping, 1);
    for (const bool column : {false, true}) {
        // Deleting A from the rectangle also widens its preceding CR.
        std::string original = column ? "a\rA\nB\n" : "A \nB ";
        const auto suffix = original.size();
        auto kept = AppendRawRuns(original);
        auto raw = kept;
        if (column)
            raw.insert(raw.begin(), {{2, 3}, {4, 5}});
        else
            raw.insert(raw.begin(), {{0, 1}, {3, 4}});
        for (auto& span : kept) {
            span.start -= column ? 1 : 2;
            span.end -= column ? 1 : 2;
        }
        for (const auto command : {Clear, DeleteBack, DeleteBackNotLine, Cut}) {
            EditorCoreObservation::SetNativeText(editor, original, raw);
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSavePoint);
            editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
            editor.Send(Undo);
            if (column) {
                editor.Send(SetRectangularSelectionAnchor, 5);
                editor.Send(SetRectangularSelectionCaret, 2);
            } else {
                editor.Send(SetSel, 3, 4);
                editor.Send(AddSelection, 0, 1);
            }
            const auto erase = [&] { editor.Send(command); };
            RejectAllocation(&editor, raw.size() + (column ? 2 : 0), erase, 1);
            const auto checkOriginal = [&] {
                Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw &&
                            !editor.Send(CanUndo) && editor.Send(CanRedo) && !editor.Send(GetModify) &&
                            editor.Send(GetSelections) == 2 && bool(editor.Send(SelectionIsRectangle)) == column &&
                            editor.Send(GetCurrentPos) == (column ? 2 : 0),
                        "deletion retains all native selections and Redo on failure or Undo");
            };
            checkOriginal();
            {
                const auto bytes =
                    CompletionAllocationFault::ByteVectorAllocationSize((raw.size() + 1) * sizeof(NativeByteRange));
                const CompletionAllocationFault::ScopedFailure failure(bytes);
                erase();
                Require(!failure.Injected(), "deleting the next selection reuses the reserved storage");
            }
            const auto check = [&] {
                Require(TestEditor::Text(&editor) == (column ? "a\r\n\n\n" : " \n ") + original.substr(suffix) &&
                            *editor.RawNativeBytes() == kept && editor.Send(GetSelections) == 2 &&
                            editor.Send(GetSelectionEmpty),
                        "deletion clears each native selection and keeps the remaining runs");
            };
            check();
            editor.Send(Undo);
            checkOriginal();
            editor.Send(Redo);
            check();
        }
    }
    editor.Send(SetAdditionalSelectionTyping, additional);
    editor.Send(SetMultipleSelection, multiple);
}

void CheckDeleteAtCarets(EditorControl& editor) {
    const auto multiple = editor.Send(GetMultipleSelection);
    const auto additional = editor.Send(GetAdditionalSelectionTyping);
    editor.Send(SetMultipleSelection, 1);
    editor.Send(SetAdditionalSelectionTyping, 1);
    std::string original = "A\nB\n";
    auto kept = AppendRawRuns(original);
    auto raw = kept;
    raw.insert(raw.begin(), {{0, 1}, {2, 3}});
    for (auto& span : kept) {
        span.start -= 2;
        span.end -= 2;
    }
    for (const auto command : {DelWordRightEnd, DelWordLeft, DelLineRight, DelLineLeft, Clear}) {
        const bool left = command == DelWordLeft || command == DelLineLeft;
        const auto caret = left ? 1 : 0;
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor.Send(Undo);
        editor.Send(SetSel, caret, caret);
        editor.Send(AddSelection, caret + 2, caret + 2);
        const auto erase = [&] { editor.Send(command); };
        RejectAllocation(&editor, raw.size(), erase, 1);
        const auto checkOriginal = [&] {
            Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                        editor.Send(CanRedo) && !editor.Send(GetModify) && editor.Send(GetSelections) == 2 &&
                        editor.Send(GetSelectionNCaret, 0) == caret && editor.Send(GetCurrentPos) == caret + 2,
                    "rejected caret deletion keeps both lines, byte origins and Redo");
        };
        checkOriginal();
        {
            const auto bytes =
                CompletionAllocationFault::ByteVectorAllocationSize((raw.size() + 1) * sizeof(NativeByteRange));
            const CompletionAllocationFault::ScopedFailure failure(bytes);
            erase();
            Require(!failure.Injected(), "deleting another word reuses the prepared native history");
        }
        const auto check = [&] {
            Require(TestEditor::Text(&editor) == "\n\n" + original.substr(4) && *editor.RawNativeBytes() == kept &&
                        editor.Send(GetSelections) == 2 && editor.Send(GetSelectionNCaret, 0) == 0 &&
                        editor.Send(GetCurrentPos) == 1,
                    "both carets delete exactly one native letter");
        };
        check();
        editor.Send(Undo);
        checkOriginal();
        editor.Send(Redo);
        check();
    }
    editor.Send(SetAdditionalSelectionTyping, additional);
    editor.Send(SetMultipleSelection, multiple);
}

void CheckTypedEnclosuresAtRanges(EditorControl& editor) {
    const auto multiple = editor.Send(GetMultipleSelection);
    const auto additional = editor.Send(GetAdditionalSelectionTyping);
    editor.Send(SetMultipleSelection, 1);
    editor.Send(SetAdditionalSelectionTyping, 1);
    std::string original = "A \nB ";
    auto enclosed = AppendRawRuns(original);
    auto raw = enclosed;
    raw.insert(raw.begin(), {{0, 1}, {3, 4}});
    for (auto& span : enclosed) {
        span.start += 4;
        span.end += 4;
    }
    enclosed.insert(enclosed.begin(), {{1, 2}, {6, 7}});
    EditorCoreObservation::SetNativeText(editor, original, raw);
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSavePoint);
    editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor.Send(Undo);
    editor.Send(SetSel, 3, 4);
    editor.Send(AddSelection, 0, 1);
    const auto type = [&] { TypeCharacter(editor, '('); };
    RejectAllocation(&editor, raw.size() + 4, type, 1);
    const auto checkOriginal = [&] {
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                    editor.Send(CanRedo) && !editor.Send(GetModify) && editor.Send(GetSelections) == 2 &&
                    editor.Send(GetSelectionNCaret, 0) == 4 && editor.Send(GetAnchor) == 1 &&
                    !editor.Send(GetCurrentPos),
                "rejected punctuation retains both original selections and the Redo branch");
    };
    checkOriginal();
    {
        // The second selection used to allocate this snapshot after the first edit.
        const auto bytes =
            CompletionAllocationFault::ByteVectorAllocationSize((raw.size() + 1) * sizeof(NativeByteRange));
        const CompletionAllocationFault::ScopedFailure failure(bytes);
        type();
        Require(!failure.Injected(), "all delimiter insertions use the prepared snapshots");
    }
    const auto check = [&] {
        Require(TestEditor::Text(&editor) == "(A) \n(B)" + original.substr(4) && *editor.RawNativeBytes() == enclosed &&
                    editor.Send(GetSelections) == 2 && editor.Send(GetSelectionNCaret, 0) == 7 &&
                    editor.Send(GetAnchor) == 2 && editor.Send(GetCurrentPos) == 1,
                "both native selections keep their direction and byte origins inside the delimiters");
    };
    check();
    editor.Send(Undo);
    checkOriginal();
    editor.Send(Redo);
    check();
    const auto collecting = editor.Send(GetUndoCollection);
    for (const bool undo : {true, false}) {
        EditorCoreObservation::SetNativeText(editor, "abcde", {{0, 5}});
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetUndoCollection, undo);
        editor.Send(SetSel, 1, 2);
        editor.Send(AddSelection, 4, 3);
        TypeCharacter(editor, '[');
        const auto checkSplit = [&] {
            Require(TestEditor::Text(&editor) == "a[b]c[d]e" &&
                        *editor.RawNativeBytes() == NativeByteRanges{{0, 1}, {2, 3}, {4, 5}, {6, 7}, {8, 9}} &&
                        bool(editor.Send(CanUndo)) == undo,
                    "each delimiter splits the shared native run without losing an adjacent byte");
        };
        checkSplit();
        if (undo) {
            editor.Send(Undo);
            Require(TestEditor::Text(&editor) == "abcde" && *editor.RawNativeBytes() == NativeByteRanges{{0, 5}} &&
                        !editor.Send(CanUndo),
                    "one Undo rejoins the native bytes split by both pairs of delimiters");
            editor.Send(Redo);
            checkSplit();
        }
    }
    editor.Send(SetUndoCollection, collecting);
    editor.Send(SetAdditionalSelectionTyping, additional);
    editor.Send(SetMultipleSelection, multiple);
}

void CheckTabExposedIndentation(EditorControl& editor) {
    const auto multiple = editor.Send(GetMultipleSelection);
    const auto tabs = editor.Send(GetUseTabs);
    const auto indent = editor.Send(GetTabIndents);
    const auto width = editor.Send(GetIndent);
    editor.Send(SetMultipleSelection, 1);
    editor.Send(SetUseTabs, 0);
    editor.Send(SetTabIndents, 1);
    editor.Send(SetIndent, 2);
    std::string original = "A z\nB z ";
    const auto kept = AppendRawRuns(original);
    auto raw = kept;
    raw.insert(raw.begin(), {{0, 2}, {4, 6}});
    for (const bool both : {false, true}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        if (both) {
            editor.Send(SetSel, 5, 4);
            editor.Send(AddSelection, 0, 1);
        } else {
            editor.Send(SetSel, 1, 0);
        }
        const auto tab = [&] { editor.Send(Tab); };
        RejectAllocation(&editor, raw.size() + (both ? 2 : 1), tab, 1);
        const auto checkOriginal = [&] {
            Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                        !editor.Send(GetModify) && editor.Send(GetSelections) == (both ? 2 : 1) &&
                        editor.Send(GetAnchor) == 1 && editor.Send(GetCurrentPos) == 0,
                    "rejected Tab retains the selected letters and their native spaces");
        };
        checkOriginal();
        {
            const auto bytes =
                CompletionAllocationFault::ByteVectorAllocationSize((raw.size() + 2) * sizeof(NativeByteRange));
            const CompletionAllocationFault::ScopedFailure failure(bytes, both ? 2 : 0);
            tab();
            Require(!failure.Injected(), "the exposed whitespace has its own prepared deletion record");
        }
        auto expected = kept;
        if (!both) expected.insert(expected.begin(), {4, 6});
        const auto check = [&] {
            Require(TestEditor::Text(&editor) == (both ? "  z\n  " + original.substr(6) : "  " + original.substr(2)) &&
                        *editor.RawNativeBytes() == expected && (!both || editor.Send(GetSelectionNCaret, 0) == 6) &&
                        editor.Send(GetCurrentPos) == 2,
                    "Tab replaces exposed indentation prefixes in document order");
        };
        check();
        editor.Send(Undo);
        checkOriginal();
        editor.Send(Redo);
        check();
    }
    editor.Send(SetIndent, width);
    editor.Send(SetTabIndents, indent);
    editor.Send(SetUseTabs, tabs);
    editor.Send(SetMultipleSelection, multiple);
}

void CheckBlockIndentHistory(EditorControl& editor) {
    const auto tabs = editor.Send(GetUseTabs);
    const auto indent = editor.Send(GetIndent);
    editor.Send(SetUseTabs, 0);
    editor.Send(SetIndent, 2);
    const std::string block = "    A\n    B";
    std::string original = block + "\n";
    const auto tail = AppendRawRuns(original);
    auto raw = tail;
    raw.insert(raw.begin(), {{0, 4}, {6, 10}});
    for (const auto command : {LineIndent, LineDedent, Tab, BackTab}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor.Send(Undo);
        editor.Send(SetSel, block.size(), 0);
        const auto change = [&] { editor.Send(command); };
        RejectAllocation(&editor, raw.size() + 2, change, 1);
        const auto checkOriginal = [&] {
            Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                        editor.Send(CanRedo) && !editor.Send(GetModify) &&
                        editor.Send(GetAnchor) == std::ssize(block) && !editor.Send(GetCurrentPos),
                    "rejected block indentation retains both native prefixes, selection and Redo");
        };
        checkOriginal();
        {
            const auto bytes =
                CompletionAllocationFault::ByteVectorAllocationSize((raw.size() - 1) * sizeof(NativeByteRange));
            const CompletionAllocationFault::ScopedFailure failure(bytes);
            change();
            Require(!failure.Injected(), "the final prefix is inserted without allocating another snapshot");
        }
        const bool forward = command == LineIndent || command == Tab;
        const std::string padding(forward ? 6 : 2, ' ');
        const auto expected = padding + "A\n" + padding + "B" + original.substr(block.size());
        auto kept = tail;
        for (auto& span : kept) {
            span.start += forward ? 4 : -4;
            span.end += forward ? 4 : -4;
        }
        const auto check = [&] {
            Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == kept,
                    "block indentation replaces both native prefixes in one step");
        };
        check();
        editor.Send(Undo);
        checkOriginal();
        editor.Send(Redo);
        check();
    }
    editor.Send(SetIndent, indent);
    editor.Send(SetUseTabs, tabs);
}

void CheckMixedMainReplacement(EditorControl& editor) {
    const auto multiple = editor.Send(GetMultipleSelection);
    const auto additional = editor.Send(GetAdditionalSelectionTyping);
    const auto paste = editor.Send(GetMultiPaste);
    editor.Send(SetMultipleSelection, 1);
    editor.Send(SetAdditionalSelectionTyping, 1);
    editor.Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Once));
    std::string original = "A \rBC\nD ";
    auto kept = AppendRawRuns(original);
    auto raw = kept;
    raw.insert(raw.begin(), {{0, 1}, {3, 5}, {6, 7}});
    for (auto& span : kept) {
        span.start -= 3;
        span.end -= 3;
    }
    for (const bool direct : {true, false}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor.Send(Undo);
        editor.Send(SetSel, 0, 1);
        editor.Send(AddSelection, 7, 6);
        editor.Send(AddSelection, 3, 4);
        editor.Send(AddSelection, 4, 5);
        const auto marker = editor.Send(MarkerAdd, 1, 0);
        editor.Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
        const auto replace = [&] {
            if (direct)
                editor.Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("X"));
            else
                editor.Send(Paste);
        };
        RejectAllocation(&editor, raw.size() + 1, replace, 1);
        const auto checkOriginal = [&] {
            Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                        editor.Send(CanRedo) && !editor.Send(GetModify) && editor.Send(GetSelections) == 4 &&
                        editor.Send(GetAnchor) == 5 && editor.Send(GetCurrentPos) == 4 &&
                        editor.Send(MarkerLineFromHandle, marker) == 1,
                    "rejected mixed-row replacement preserves both adjacent and disjoint ranges");
        };
        checkOriginal();
        {
            const auto bytes =
                CompletionAllocationFault::ByteVectorAllocationSize(raw.size() * sizeof(NativeByteRange));
            const CompletionAllocationFault::ScopedFailure failure(bytes);
            replace();
            Require(!failure.Injected(), "clearing the last disjoint span reuses the prepared snapshot");
        }
        const auto check = [&] {
            Require(TestEditor::Text(&editor) == " \rX\n" + original.substr(7) && *editor.RawNativeBytes() == kept &&
                        editor.Send(MarkerLineFromHandle, marker) == 1 && editor.Send(GetCurrentPos) == 3,
                    "the main mixed row retains its marker while ranges on either side are removed");
        };
        check();
        editor.Send(Undo);
        checkOriginal();
        editor.Send(Redo);
        check();
        editor.Send(MarkerDeleteHandle, marker);
    }
    editor.Send(SetAdditionalSelectionTyping, additional);
    editor.Send(SetMultipleSelection, multiple);
    editor.Send(SetMultiPaste, paste);
}

void CheckInsertionAtMixedRows(EditorControl& editor) {
    const auto multiple = editor.Send(GetMultipleSelection);
    const auto additional = editor.Send(GetAdditionalSelectionTyping);
    const auto paste = editor.Send(GetMultiPaste);
    const auto overtype = editor.Send(GetOvertype);
    const auto tabs = editor.Send(GetUseTabs);
    editor.Send(SetUseTabs, 0);
    editor.Send(SetMultipleSelection, 1);
    editor.Send(SetAdditionalSelectionTyping, 1);
    editor.Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Each));
    std::string original = "a\rB\nc\r \n";
    auto kept = AppendRawRuns(original);
    auto raw = kept;
    raw.insert(raw.begin(), {{2, 3}, {6, 7}});
    for (auto& span : kept) {
        span.start += 2;
        span.end += 2;
    }
    enum class Mode { Paste, Type, Replace, Overtype };
    for (const auto mode : {Mode::Paste, Mode::Type, Mode::Replace, Mode::Overtype}) {
        editor.Send(SetOvertype, mode == Mode::Overtype);
        const bool overwrite = mode == Mode::Replace || mode == Mode::Overtype;
        for (const bool virtualSpace : {true, false}) {
            if (overwrite && virtualSpace) continue;
            EditorCoreObservation::SetNativeText(editor, original, raw);
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSavePoint);
            editor.Send(SetSel, 2, virtualSpace || mode == Mode::Replace ? 3 : 2);
            const int second = virtualSpace ? 7 : 6;
            editor.Send(AddSelection, second, mode == Mode::Replace ? 7 : second);
            if (virtualSpace) {
                editor.Send(SetSelectionNAnchorVirtualSpace, 1, 1);
                editor.Send(SetSelectionNCaretVirtualSpace, 1, 1);
            }
            editor.Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
            const auto insert = [&] {
                if (mode == Mode::Paste)
                    editor.Send(Paste);
                else
                    TypeCharacter(editor, 'X');
            };
            const auto separators = overwrite ? 2 : mode == Mode::Type && virtualSpace ? 1 : 0;
            RejectAllocation(&editor, raw.size() + 2 + separators, insert, 1);
            const auto checkOriginal = [&] {
                Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw &&
                            !editor.Send(CanUndo) && !editor.Send(GetModify) && editor.Send(GetSelections) == 2 &&
                            editor.Send(GetSelectionNCaretVirtualSpace, 1) == (virtualSpace ? 1 : 0),
                        "insertion retains both mixed rows and virtual space on failure and Undo");
            };
            checkOriginal();
            {
                const auto count = virtualSpace || overwrite ? raw.size() - 1 : raw.size() + 1;
                const auto bytes = CompletionAllocationFault::ByteVectorAllocationSize(count * sizeof(NativeByteRange));
                const CompletionAllocationFault::ScopedFailure failure(bytes);
                insert();
                Require(!failure.Injected(), "every destination retains its prepared storage");
            }
            auto expected = overwrite ? NativeByteRanges(raw.begin() + 2, raw.end()) : kept;
            if (!virtualSpace && !overwrite) expected.insert(expected.begin(), {{3, 4}, {8, 9}});
            const auto check = [&] {
                const auto prefix = overwrite ? "a\rX\nc\rX\n" : virtualSpace ? "a\rX\nc\r  X\n" : "a\rXB\nc\rX \n";
                Require(TestEditor::Text(&editor) == prefix + original.substr(8) &&
                            *editor.RawNativeBytes() == expected,
                        "each caret inserts on its own row without merging CR and LF");
            };
            check();
            editor.Send(Undo);
            checkOriginal();
            editor.Send(Redo);
            check();
        }
    }
    editor.Send(SetOvertype, overtype);
    editor.Send(SetUseTabs, tabs);
    editor.Send(SetAdditionalSelectionTyping, additional);
    editor.Send(SetMultipleSelection, multiple);
    editor.Send(SetMultiPaste, paste);
}

void CheckMixedColumnInput(EditorControl& editor) {
    std::string original = "z\rA\nb\nc ";
    auto kept = AppendRawRuns(original);
    auto raw = kept;
    raw.insert(raw.begin(), {2, 3});
    EditorCoreObservation::SetNativeText(editor, original, raw);
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSavePoint);
    editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor.Send(Undo);
    editor.Send(SetSel, 3, 2);
    const auto replace = [&] {
        constexpr char rows[] = "X\r\nY\nZ";
        editor.Send(ReplaceRectangular, sizeof(rows) - 1, reinterpret_cast<intptr_t>(rows));
    };
    // The temporary LF and the three input rows share the same buffers.
    RejectAllocation(&editor, raw.size() + 4, replace, 1);
    Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                editor.Send(CanRedo) && !editor.Send(GetModify) && editor.Send(GetAnchor) == 3 &&
                editor.Send(GetCurrentPos) == 2,
            "rejected column paste preserves the mixed line endings and pending Redo");
    replace();
    for (auto& span : kept) {
        span.start += 2;
        span.end += 2;
    }
    const auto check = [&] {
        Require(TestEditor::Text(&editor) == "z\rX\nYb\nZ" + original.substr(6) && *editor.RawNativeBytes() == kept &&
                    editor.Send(GetCurrentPos) == 2 && editor.Send(GetAnchor) == 2,
                "column paste removes only the temporary LF after writing all rows");
    };
    check();
    editor.Send(Undo);
    Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
            "one Undo restores the mixed row and raw bytes");
    editor.Send(Redo);
    check();
}

void CheckPublishedColumnSnapshot() {
    NativeByteHistory history;
    history.Reset(std::make_shared<const NativeByteRanges>(NativeByteRanges{{0, 12}}));
    history.ReserveRangeEdits(4);
    const auto insert = [&](intptr_t at) {
        history.BeforeChange(0, false, false, false, true, at, 1);
        history.AfterChange(true, at, 1);
    };
    insert(1);
    const auto first = history.Snapshot();
    insert(5);
    insert(9);
    insert(13);
    history.FinishRangeEdits();
    Require(*first == NativeByteRanges{{0, 1}, {2, 13}} &&
                *history.Snapshot() == NativeByteRanges{{0, 1}, {2, 5}, {6, 9}, {10, 13}, {14, 16}},
            "later column edits leave a retained native byte snapshot intact");
}

void CheckCountedColumnRows(EditorControl& editor) {
    std::string original = "a\nb ";
    const auto raw = AppendRawRuns(original);
    const std::string row("中\0Z", sizeof("中\0Z") - 1);
    for (const bool skipFirst : {false, true}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(SetSel, 0, 0);
        const auto input = skipFirst ? "\n" + row : row;
        const auto insert = [&] {
            editor.Send(ReplaceRectangular, input.size(), reinterpret_cast<intptr_t>(input.data()));
        };
        RejectAllocation(&editor, raw.size() + (skipFirst ? 2 : 1), insert);
        Require(!editor.Send(GetCurrentPos) && !editor.Send(GetAnchor),
                "rejecting a column insertion leaves the original caret before any skipped rows");
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
                "rejecting the first column insertion leaves the original bytes intact");
        const auto revision = editor.DocumentRevision();
        insert();
        Require(editor.DocumentRevision() == revision + 1, "a counted row emits a single document edit");
        const auto expected = std::string(original).insert(skipFirst ? 2 : 0, row);
        auto shifted = raw;
        for (auto& range : shifted) {
            range.start += row.size();
            range.end += row.size();
        }
        const auto check = [&] {
            Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == shifted &&
                        !editor.Send(GetCurrentPos) && !editor.Send(GetAnchor),
                    "a counted column row is inserted without splitting a UTF-8 character across edits");
        };
        check();
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == original && !editor.Send(CanUndo) && *editor.RawNativeBytes() == raw &&
                    !editor.Send(GetAnchor) && !editor.Send(GetCurrentPos),
                "one Undo removes the complete counted row");
        editor.Send(Redo);
        check();
    }
}

void CheckRejectedSingleRowReplacement(EditorControl& editor) {
    std::string original;
    const auto raw = AppendRawRuns(original);
    editor.Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    for (const auto command : {ReplaceRectangular, NewLine}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(SetSel, original.size(), 0);
        const auto marker = editor.Send(MarkerAdd, 0, 0);
        const auto replace = [&] {
            if (command == NewLine)
                editor.Send(NewLine);
            else
                editor.Send(ReplaceRectangular, 2, reinterpret_cast<intptr_t>("\nX"));
        };
        RejectAllocation(&editor, 2 * raw.size() + 1, replace);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                    !editor.Send(GetModify) && editor.Send(GetAnchor) == editor.Send(GetLength) &&
                    editor.Send(GetCurrentPos) == 0 && editor.Send(MarkerLineFromHandle, marker) == 0,
                "a rejected row replacement leaves the original selection and clean history intact");
        replace();
        Require(TestEditor::Text(&editor) == (command == NewLine ? "\n" : "\nX") && editor.RawNativeBytes()->empty() &&
                    editor.Send(MarkerLineFromHandle, marker) == (command == NewLine ? 1 : 0),
                "retry replaces all native bytes and retains the bookmark on the caret row");
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                    editor.Send(MarkerLineFromHandle, marker) == 0,
                "one Undo restores the native runs without clearing the first row");
        editor.Send(MarkerDeleteHandle, marker);
    }
}

void CheckRejectedSingleRowTyping(EditorControl& editor) {
    std::string original;
    const auto raw = AppendRawRuns(original);
    for (const auto& [ch, close] : {std::pair{'X', '\0'}, std::pair{'(', ')'}, std::pair{'[', ']'}, std::pair{'{', '}'},
                                    std::pair{'"', '"'}, std::pair{'\'', '\''}, std::pair{'`', '`'}}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSel, original.size(), 0);
        editor.Send(SetSavePoint);
        editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor.Send(Undo);
        const auto marker = editor.Send(MarkerAdd, 0, 0);
        const auto type = [&] { TypeCharacter(editor, ch); };
        const auto reject = [&](size_t size) {
            RejectAllocation(&editor, size, type);
            Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                        editor.Send(CanRedo) && !editor.Send(GetModify) &&
                        editor.Send(GetAnchor) == editor.Send(GetLength) && !editor.Send(GetCurrentPos) &&
                        editor.Send(MarkerLineFromHandle, marker) == 0,
                    "rejected typing over the only row preserves the original selection and pending Redo");
        };
        reject(raw.size() * 2 + 1);
        if (close) {
            reject(raw.size());
            reject(raw.size() + 1);
        }
        editor.Send(Redo);
        Require(TestEditor::Text(&editor) == original + "!", "the original Redo remains usable");
        editor.Send(Undo);
        type();
        auto expected = close ? raw : NativeByteRanges{};
        for (auto& range : expected) {
            ++range.start;
            ++range.end;
        }
        const auto check = [&] {
            Require(TestEditor::Text(&editor) == (close ? ch + original + close : "X") &&
                        *editor.RawNativeBytes() == expected && editor.Send(MarkerLineFromHandle, marker) == 0,
                    "retried typing over the only row keeps only the enclosed native bytes");
        };
        check();
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
                "one Undo restores the native bytes after retrying single-row typing");
        editor.Send(Redo);
        check();
        editor.Send(MarkerDeleteHandle, marker);
    }
}

void CheckAdjacentEnter(EditorControl& editor) {
    const auto multiple = editor.Send(GetMultipleSelection);
    const auto additional = editor.Send(GetAdditionalSelectionTyping);
    const auto eol = editor.Send(GetEOLMode);
    editor.Send(SetMultipleSelection, 1);
    editor.Send(SetAdditionalSelectionTyping, 1);
    editor.Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::CrLf));
    std::string original = "a\rBC\nz ";
    auto kept = AppendRawRuns(original);
    auto raw = kept;
    raw.insert(raw.begin(), {2, 4});
    for (auto& span : kept) {
        span.start += 2;
        span.end += 2;
    }
    for (const bool reverse : {false, true}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor.Send(Undo);
        editor.Send(SetSel, reverse ? 4 : 2, 3);
        editor.Send(AddSelection, 3, reverse ? 2 : 4);
        const auto marker = editor.Send(MarkerAdd, 1, 0);
        const auto enter = [&] { editor.Send(NewLine); };
        RejectAllocation(&editor, raw.size() + 3, enter, 1);
        const auto checkOriginal = [&] {
            Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                        editor.Send(CanRedo) && !editor.Send(GetModify) && editor.Send(GetSelections) == 2 &&
                        editor.Send(GetAnchor) == (reverse ? 2 : 4) && editor.Send(GetCurrentPos) == 3 &&
                        editor.Send(MarkerLineFromHandle, marker) == 1,
                    "rejected Enter keeps both adjacent selections and the original mixed row");
        };
        checkOriginal();
        {
            const auto bytes =
                CompletionAllocationFault::ByteVectorAllocationSize(raw.size() * sizeof(NativeByteRange));
            const CompletionAllocationFault::ScopedFailure failure(bytes);
            enter();
            Require(!failure.Injected(), "both CRLF insertions reuse the prepared snapshots");
        }
        const auto check = [&] {
            Require(TestEditor::Text(&editor) == "a\r\r\n\r\n" + original.substr(4) &&
                        *editor.RawNativeBytes() == kept && editor.Send(GetSelections) == 2 &&
                        editor.Send(GetCurrentPos) == (reverse ? 4 : 6) &&
                        editor.Send(MarkerLineFromHandle, marker) == 3,
                    "Enter inserts one CRLF per adjacent selection and carries the row marker");
        };
        check();
        editor.Send(Undo);
        checkOriginal();
        editor.Send(Redo);
        check();
        editor.Send(MarkerDeleteHandle, marker);
    }
    editor.Send(SetEOLMode, eol);
    editor.Send(SetAdditionalSelectionTyping, additional);
    editor.Send(SetMultipleSelection, multiple);
}

void CheckRejectedMixedRowKeys(EditorControl& editor) {
    const auto savedMode = editor.Send(GetEOLMode);
    const auto tabs = editor.Send(GetUseTabs);
    const auto indent = editor.Send(GetTabIndents);
    editor.Send(SetUseTabs, 1);
    editor.Send(SetTabIndents, 0);
    std::string original = "a\r";
    const auto start = static_cast<intptr_t>(original.size());
    const auto body = AppendRawRuns(original);
    const auto end = static_cast<intptr_t>(original.size());
    original += '\n';
    const auto tail = AppendRawRuns(original);
    auto raw = body;
    raw.insert(raw.end(), tail.begin(), tail.end());
    using enum Scintilla::EndOfLine;
    for (const auto& [key, mode] : {std::pair{'X', Lf}, std::pair{'(', Lf}, std::pair{'\t', Lf}, std::pair{'\n', Lf},
                                    std::pair{'\n', Cr}, std::pair{'\n', CrLf}}) {
        editor.Send(SetEOLMode, std::to_underlying(mode));
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(SetSel, end, start);
        editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor.Send(Undo);
        const auto marker = editor.Send(MarkerAdd, 1, 0);
        const auto type = [&] {
            if (key == '\n')
                editor.Send(NewLine);
            else if (key == '\t')
                editor.Send(Tab);
            else
                TypeCharacter(editor, key);
        };
        const auto reject = [&](size_t count, size_t skip = 0) {
            RejectAllocation(&editor, count, type, skip);
            Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                        editor.Send(CanRedo) && !editor.Send(GetModify) && editor.Send(GetAnchor) == end &&
                        editor.Send(GetCurrentPos) == start && editor.Send(MarkerLineFromHandle, marker) == 1,
                    "rejected key between CR and LF preserves the row, selection and pending Redo");
        };
        reject(raw.size() + body.size() + 1);
        if (key == '(') reject(body.size());
        const auto slots = (key == '(' ? raw.size() : tail.size()) + 1;
        reject(slots);
        reject(slots, 1);
        editor.Send(Redo);
        Require(TestEditor::Text(&editor) == original + "!", "the pending Redo remains usable after a rejected key");
        editor.Send(Undo);
        type();
        const auto replacement = key == '('    ? "(" + original.substr(start, end - start) + ")"
                                 : key == '\n' ? "\r\n"
                                               : std::string(1, key);
        const auto shift = static_cast<intptr_t>(replacement.size()) - (end - start);
        NativeByteRanges expected;
        if (key == '(')
            for (const auto& range : body)
                expected.push_back({range.start + 1, range.end + 1});
        for (const auto& range : tail)
            expected.push_back({range.start + shift, range.end + shift});
        const auto check = [&] {
            Require(TestEditor::Text(&editor) == original.substr(0, start) + replacement + original.substr(end) &&
                        *editor.RawNativeBytes() == expected &&
                        editor.Send(MarkerLineFromHandle, marker) == (key == '\n' ? 2 : 1),
                    "retrying a key retains the adjacent line endings, bookmark and remaining native runs");
        };
        check();
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
                "Undo restores the complete mixed row after retry");
        editor.Send(Redo);
        check();
        editor.Send(MarkerDeleteHandle, marker);
    }
    editor.Send(SetEOLMode, savedMode);
    editor.Send(SetUseTabs, tabs);
    editor.Send(SetTabIndents, indent);
}
} // namespace

void CheckSelectionEdits(EditorControl& editor) {
    CheckRejectedSingleRowReplacement(editor);
    CheckRejectedColumnReplacement(editor);
    CheckRejectedColumnInput(editor, false);
    CheckRejectedColumnInput(editor, true);
    CheckRejectedColumnInput(editor, true, 1);
    CheckRejectedColumnRows(editor);
    CheckColumnAtStreamRanges(editor);
    CheckPlainReplacementAtRanges(editor);
    CheckTypedEnclosuresAtRanges(editor);
    CheckDeleteAtRanges(editor);
    CheckDeleteAtCarets(editor);
    CheckTabExposedIndentation(editor);
    CheckBlockIndentHistory(editor);
    CheckMixedMainReplacement(editor);
    CheckInsertionAtMixedRows(editor);
    CheckMixedColumnInput(editor);
    CheckPublishedColumnSnapshot();
    CheckCountedColumnRows(editor);
    CheckRejectedSingleRowTyping(editor);
    CheckAdjacentEnter(editor);
    CheckRejectedMixedRowKeys(editor);
}
} // namespace NativeByteTest
