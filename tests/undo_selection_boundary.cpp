#include "native_fixture.h"
#include "native_key_helpers.h"
#include "native_search_helpers.h"
#include "protected_style.h"
#include "editor/platform/clipboard.h"
#include "settings/settings_store.h"
#include <array>
#include <chrono>
#include <cstdio>
#include <memory>
#include <print>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}

struct Sample {
    const char* text;
    const char* command;
    const char* edited;
    intptr_t caret;
};
// The two CRLF boundary results are frozen in delete_menu_reference.h from
// Notepad4 89b8b36. Navigation after a command must not replace its redo range.
constexpr std::array samples = {Sample{"first\r\nnext", "Delete Word Left", "firstnext", 5},
                                Sample{"first\r\n\r\nlast", "Delete Word Right", "first\r\nlast", 7}};
constexpr intptr_t InitialCaret = 7;

void CheckCommand(EditorFrame* frame, const Sample& sample, bool grouped) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestEditor::ResetStream(editor, sample.text, InitialCaret, InitialCaret);
    const int command = frame->GetMenuBar()->FindMenuItem("Edit", sample.command);
    Require(command != wxNOT_FOUND, "the actual deletion menu command exists");
    if (grouped) editor->Send(BeginUndoAction);
    // Deliberately stay in this native callback: a paint/status update must not
    // be required to finish recording the command's undo/redo selection.
    NativeSearch::ActivateCommand(frame, command);
    if (grouped) editor->Send(EndUndoAction);
    Require(TestEditor::Text(editor) == sample.edited && editor->Send(GetModify) && editor->Send(CanUndo),
            "the actual deletion changes the expected bytes and records one undoable edit");
    TestEditor::RequireSelection(editor, sample.caret, sample.caret, "deletion leaves the captured original caret");
    editor->Send(SetSel, 0, 0);
    NativeSearch::ActivateCommand(frame, wxID_UNDO);
    Require(TestEditor::Text(editor) == sample.text && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                editor->Send(CanRedo),
            "immediate native Undo restores original bytes and the save point");
    TestEditor::RequireSelection(editor, InitialCaret, InitialCaret, "Undo restores the original selection");
    editor->Send(SetSel, 1, 1);
    NativeSearch::ActivateCommand(frame, wxID_REDO);
    Require(TestEditor::Text(editor) == sample.edited && editor->Send(GetModify) && editor->Send(CanUndo) &&
                !editor->Send(CanRedo),
            "immediate native Redo restores edited bytes and the original history state");
    TestEditor::RequireSelection(editor, sample.caret, sample.caret,
                                 "Redo restores the completed command's selection despite intervening navigation");
}

void CheckLineCarets(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto check = [&](const char* before, intptr_t caret, const char* after, intptr_t expected, auto edit) {
        TestEditor::ResetStream(editor, before, caret, caret);
        edit();
        Require(TestEditor::Text(editor) == after, "line operation edits only the intended bytes");
        TestEditor::RequireSelection(editor, expected, expected, "line edits keep the caret after the character");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo), "one Undo restores the line");
        TestEditor::RequireSelection(editor, caret, caret, "Undo retains the original byte offset");
        editor->Send(Redo);
        TestEditor::RequireSelection(editor, expected, expected, "Redo keeps the caret after the character");
    };
    check("a中b", 2, "// a中b", 7, [&] { editor->ToggleLineComments("//", true); });
    check("// a中b", 5, "a中b", 4, [&] { editor->ToggleLineComments("//", true); });
    check("a中b", 2, "[a中b]", 5, [&] { editor->ModifyLines("[", "]"); });
    check("中\nabc", 1, "中  \nabc", 3, [&] { editor->PadWithSpaces(); });
    check("a中b", 2, "中b", 3, [&] { editor->StripFirstCharacter(); });
    check("a中b", 2, "a中", 4, [&] { editor->StripLastCharacter(); });
    check("ab\r\nc", 3, "b\r\nc", 3, [&] { editor->StripFirstCharacter(); });
    check(" 中", 2, "中", 3, [&] { editor->StripLeadingBlanks(); });
    check("中 ", 1, "中", 3, [&] { editor->StripTrailingBlanks(); });
    check("\n中", 2, "中", 3, [&] { editor->RemoveBlankLines(false); });
    TestEditor::ResetStream(editor, "中", 1, 1);
    editor->StripTrailingBlanks();
    editor->RemoveBlankLines(false);
    TestEditor::RequireSelection(editor, 1, 1, "no-op cleanup leaves byte offsets alone");
    editor->Send(SetReadOnly, 1);
    editor->StripFirstCharacter();
    editor->ModifyLines("[", "]");
    TestEditor::RequireSelection(editor, 1, 1, "rejected line edits leave byte offsets alone");
    editor->Send(SetReadOnly, 0);
    Require(!editor->Send(CanUndo), "no-op and rejected edits create no history");
    TestEditor::ResetStream(editor, "a中b文", 2, 2);
    editor->Send(AddSelection, 6, 6);
    editor->StripFirstCharacter();
    Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNAnchor, 0) == 3 &&
                editor->Send(GetSelectionNCaret, 0) == 3 && editor->Send(GetSelectionNAnchor, 1) == 7 &&
                editor->Send(GetSelectionNCaret, 1) == 7,
            "the line edit repairs both carets without dropping a selection");
}

void CheckLineSelectionEdges(EditorControl* editor) {
    using enum Scintilla::Message;
    for (const bool reverse : {false, true}) {
        for (const bool first : {false, true}) {
            const auto anchor = reverse ? 6 : 2;
            const auto caret = reverse ? 2 : 6;
            TestEditor::ResetStream(editor, "a中x文b", anchor, caret);
            if (first)
                editor->StripFirstCharacter();
            else
                editor->StripLastCharacter();
            Require(TestEditor::Text(editor) == (first ? "中x文b" : "a中x文"), "strip only the requested edge");
            const auto start = first ? 3 : 4;
            const auto end = start + 1;
            const auto check = [&] {
                TestEditor::RequireSelection(editor, reverse ? end : start, reverse ? start : end,
                                             "line edits exclude both partial UTF-8 characters");
            };
            check();
            editor->Send(Undo);
            TestEditor::RequireSelection(editor, anchor, caret, "Undo restores both partial character offsets");
            editor->Send(Redo);
            check();
            editor->Send(Clear);
            Require(TestEditor::Text(editor) == (first ? "中文b" : "a中文"),
                    "Delete after a line edit removes only the fully selected word");
        }
        TestEditor::ResetStream(editor, "ab\r\ncd", reverse ? 3 : 0, reverse ? 0 : 3);
        editor->StripFirstCharacter();
        TestEditor::RequireSelection(editor, reverse ? 1 : 0, reverse ? 0 : 1, "exclude an untouched partial CRLF");
        editor->Send(Clear);
        Require(TestEditor::Text(editor) == "\r\ncd", "Delete preserves the untouched line break");

        for (const char* input : {"a\nX\n中x文", "a\rX\n中x文"}) {
            TestEditor::ResetStream(editor, input, reverse ? 9 : 5, reverse ? 5 : 9);
            editor->Send(AddSelection, 3, 2);
            editor->StripLastCharacter();
            const auto check = [&] {
                Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNAnchor, 0) == (reverse ? 7 : 6) &&
                            editor->Send(GetSelectionNCaret, 0) == (reverse ? 6 : 7),
                        "a secondary selection keeps the same complete word whether or not two line breaks join");
            };
            check();
            editor->Send(Undo);
            Require(editor->Send(GetSelectionNStart, 0) == 5 && editor->Send(GetSelectionNEnd, 0) == 9,
                    "Undo restores the secondary byte offsets");
            editor->Send(Redo);
            check();
        }
    }
}

void CheckDisappearingSelectedRow(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto verify = [&](const char* input, const auto& strip) {
        TestEditor::ResetStream(editor, input, 2, 3);
        editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
        strip();
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "a\r\n\nb" && editor->Send(GetCurrentPos) == 3,
                    "removing the only character joins CR and LF");
            editor->Send(DeleteBackNotLine);
            Require(TestEditor::Text(editor) == "a\r\n\nb",
                    "the next blank row is not selected when the original row disappears");
        };
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == input && !editor->Send(CanUndo),
                "Undo restores the original row in one action");
        editor->Send(Redo);
        check();
    };
    verify("a\rX\n\nb", [&] { editor->StripFirstCharacter(); });
    verify("a\rX\n\nb", [&] { editor->StripLastCharacter(); });
    verify("a\r \n\nb", [&] { editor->StripLeadingBlanks(); });
    verify("a\r \n\nb", [&] { editor->StripTrailingBlanks(); });
    TestEditor::ResetStream(editor, "a\nX\n\nb", 2, 3);
    editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
    editor->StripFirstCharacter();
    editor->Send(DeleteBackNotLine);
    Require(TestEditor::Text(editor) == "a\n\nb", "a surviving empty row remains selected");
}

void CheckSelectedBlanks(EditorControl* editor) {
    using enum Scintilla::Message;
    for (const bool leading : {false, true}) {
        const auto input = leading ? " x\n中" : "x \n中";
        TestEditor::ResetStream(editor, input, 4, 4);
        editor->Send(AddSelection, 0, 2);
        if (leading)
            editor->StripLeadingBlanks();
        else
            editor->StripTrailingBlanks();
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "x\n中" && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetMainSelection) == 1 && editor->Send(GetAnchor) == 1 &&
                        editor->Send(GetCurrentPos) == 0,
                    "selected whitespace removal keeps the reversed main selection");
            Require(editor->Send(GetSelectionNCaret, 0) == 5 && editor->Send(GetSelectionNAnchor, 0) == 5,
                    "selected whitespace removal leaves the secondary caret past the complete character");
        };
        check();
        editor->Send(SetSel, 1, 1);
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == input && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetSelectionNCaret, 0) == 4 && editor->Send(GetSelectionNAnchor, 0) == 4,
                "Undo restores the original byte offset before whitespace removal");
        editor->Send(Redo);
        check();
    }
}

void CheckCollapsedCarets(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    for (const bool first : {true, false}) {
        TestEditor::ResetStream(editor, "ab\ncd", 1, 1);
        editor->Send(AddSelection, 4, 4);
        const auto edge = first ? 0 : 2;
        editor->Send(AddSelection, edge, edge);
        if (first)
            editor->StripFirstCharacter();
        else
            editor->StripLastCharacter();
        const auto after = first ? "b\ncd" : "a\ncd";
        Require(TestEditor::Text(editor) == after, "the character between the two carets is removed");
        wxKeyEvent event(wxEVT_CHAR);
        event.m_keyCode = 'X';
        event.m_uniChar = 'X';
        event.SetEventObject(editor);
        editor->GetEventHandler()->ProcessEvent(event);
        Require(TestEditor::Text(editor) == (first ? "Xb\ncXd" : "aX\ncXd"),
                "typing after carets meet must insert only once at each position");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == after && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetCurrentPos) == (first ? 0 : 1),
                "undoing typing restores two distinct carets");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "ab\ncd" && editor->Send(GetSelections) == 3 &&
                    editor->Send(GetCurrentPos) == edge && !editor->Send(CanUndo),
                "undoing the line edit restores the three original carets");
        editor->Send(Redo);
        Require(editor->Send(GetSelections) == 2 && editor->Send(GetCurrentPos) == (first ? 0 : 1),
                "redoing the line edit restores two distinct carets");
    }
    editor->Send(SetAdditionalSelectionTyping, typing);
    editor->Send(SetMultipleSelection, multiple);
}

void CheckJoinedCarets(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    for (const auto command : {Clear, DeleteBack, DeleteBackNotLine, Cut}) {
        TestEditor::ResetStream(editor, "a\rB\n", 2, 3);
        editor->Send(AddSelection, 4, 4);
        editor->Send(command);
        Require(TestEditor::Text(editor) == "a\r\n", "deleting a selection joins CR and LF");
        wxKeyEvent event(wxEVT_CHAR);
        event.m_keyCode = event.m_uniChar = 'X';
        event.SetEventObject(editor);
        editor->GetEventHandler()->ProcessEvent(event);
        Require(TestEditor::Text(editor) == "a\r\nX", "carets meeting beyond a joined CRLF insert only once");
        editor->Send(Undo);
        Require(editor->Send(GetSelections) == 1 && editor->Send(GetCurrentPos) == 3,
                "undoing typing restores the merged caret after CRLF");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "a\rB\n" && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetSelectionNAnchor, 0) == 2 && editor->Send(GetSelectionNCaret, 0) == 3 &&
                    editor->Send(GetCurrentPos) == 4 && !editor->Send(CanUndo),
                "undoing deletion restores the selection and separate caret");
        editor->Send(Redo);
        Require(editor->Send(GetSelections) == 1 && editor->Send(GetCurrentPos) == 3,
                "redoing deletion records the single repaired caret");
    }
    editor->Send(SetAdditionalSelectionTyping, typing);
    editor->Send(SetMultipleSelection, multiple);
}

void CheckSplitCaretDeletion(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    enum class Shape { Single, Multiple, Lines };
    for (const auto command : {DelLineLeft, DelLineRight, DelWordLeft, DelWordRight, DelWordRightEnd}) {
        const bool left = command == DelLineLeft || command == DelWordLeft;
        for (const auto shape : {Shape::Single, Shape::Multiple, Shape::Lines}) {
            for (const auto split : {3, 4}) {
                TestEditor::ResetStream(editor, "a\n中\nZ\nb", split, split);
                if (shape != Shape::Single) {
                    editor->Send(AddSelection, left ? 7 : 6, left ? 6 : 7);
                    if (shape == Shape::Lines)
                        editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
                }
                editor->Send(command);
                const auto check = [&] {
                    Require(TestEditor::Text(editor) == (shape == Shape::Single ? "a\n\nZ\nb" : "a\n\n\nb") &&
                                editor->Send(GetSelectionNCaret, 0) == 2,
                            "word and line deletion from either UTF-8 trail byte removes the entire character");
                };
                check();
                editor->Send(Undo);
                Require(TestEditor::Text(editor) == "a\n中\nZ\nb" && !editor->Send(CanUndo) &&
                            editor->Send(GetSelectionNCaret, 0) == split,
                        "Undo restores the split caret before directional deletion");
                editor->Send(Redo);
                check();
            }
        }
        editor->Send(SetAdditionalSelectionTyping, 0);
        TestEditor::ResetStream(editor, "a\n中\nZ\nb", 3, 3);
        editor->Send(AddSelection, 7, 6);
        editor->Send(SetMainSelection, 0);
        editor->Send(command);
        Require(TestEditor::Text(editor) == "a\n\nZ\nb" && editor->Send(GetSelections) == 1,
                "only the retained split caret deletes its character");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "a\n中\nZ\nb" && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetCurrentPos) == 3 && !editor->Send(CanUndo),
                "Undo restores the selection filtered before deletion");
        editor->Send(SetAdditionalSelectionTyping, 1);
        TestEditor::ResetStream(editor, "a\n中\nb", 3, 3);
        TestEditor::ProtectedStyle locked(editor);
        locked.Protect(left ? 4 : 2);
        editor->Send(command);
        Require(TestEditor::Text(editor) == "a\n中\nb" && !editor->Send(CanUndo),
                "protection on the far side of the caret covers the complete character");
    }
    editor->Send(SetAdditionalSelectionTyping, typing);
    editor->Send(SetMultipleSelection, multiple);
}

void CheckFilteredStreamDeletion(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    const auto multiple = editor->Send(GetMultipleSelection);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 0);
    constexpr auto original = "ABC\nXYZ";
    bool correct = true;
    for (const auto command : {Clear, DelWordLeft, DelWordRight, DelWordRightEnd, DelLineLeft, DelLineRight, DeleteBack,
                               DeleteBackNotLine}) {
        const bool right =
            command == Clear || command == DelWordRight || command == DelWordRightEnd || command == DelLineRight;
        const auto after = command == Clear ? "ABC\nXZ" : right ? "ABC\nX" : "ABC\nYZ";
        for (const bool blocked : {true, false}) {
            TestEditor::ResetStream(editor, original, 2, 2);
            editor->Send(AddSelection, 5, 5);
            const auto intact = [&] {
                return editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                       editor->Send(GetSelectionNCaret, 0) == 2 && editor->Send(GetCurrentPos) == 5 &&
                       TestEditor::Text(editor) == original && !editor->Send(CanUndo);
            };
            Require(intact(), "prepare two stream carets with typing restricted to the last");
            TestEditor::ProtectedStyle locked(editor);
            if (blocked) locked.Protect(right ? 5 : 4);
            editor->Send(command);
            if (!blocked) {
                Require(TestEditor::Text(editor) == after && editor->Send(GetSelections) == 1,
                        "only a writable main deletion drops the other caret");
                editor->Send(Undo);
            }
            if (!intact()) {
                std::println(stderr, "filtered deletion {}, blocked={}, remaining={}", std::to_underlying(command),
                             blocked, editor->Send(GetSelections));
                correct = false;
            }
            if (!blocked) {
                editor->Send(Redo);
                Require(TestEditor::Text(editor) == after && editor->Send(GetSelections) == 1,
                        "Redo drops only the filtered secondary caret");
            }
        }
    }
    const auto spaces = editor->Send(GetVirtualSpaceOptions);
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    for (const auto command : {Clear, DeleteBack, DeleteBackNotLine}) {
        for (const bool reverse : {false, true}) {
            TestEditor::ResetStream(editor, original, 2, 1);
            const int caret = reverse ? 4 : 7;
            const int anchor = reverse ? 7 : 4;
            editor->Send(AddSelection, caret, anchor);
            editor->Send(reverse ? SetSelectionNAnchorVirtualSpace : SetSelectionNCaretVirtualSpace, 1, 2);
            TestEditor::ProtectedStyle locked(editor);
            locked.Protect(5);
            editor->Send(command);
            if (editor->Send(GetSelections) != 2 || editor->Send(GetMainSelection) != 1 ||
                editor->Send(GetSelectionNAnchor, 0) != 2 || editor->Send(GetSelectionNCaret, 0) != 1 ||
                editor->Send(GetCurrentPos) != caret || editor->Send(GetAnchor) != anchor ||
                editor->Send(reverse ? GetSelectionNAnchorVirtualSpace : GetSelectionNCaretVirtualSpace, 1) != 2 ||
                editor->Send(CanUndo) || TestEditor::Text(editor) != original) {
                std::println(stderr, "protected selection deletion {}, reverse={}, remaining={}",
                             std::to_underlying(command), reverse, editor->Send(GetSelections));
                correct = false;
            }
        }
    }
    TestEditor::ResetStream(editor, original, 2, 2);
    editor->Send(AddSelection, 7, 7);
    editor->Send(SetSelectionNCaretVirtualSpace, 1, 2);
    editor->Send(SetSelectionNAnchorVirtualSpace, 1, 2);
    editor->Send(DeleteBack);
    Require(editor->Send(GetSelections) == 1 && editor->Send(GetSelectionNCaretVirtualSpace, 0) == 1 &&
                !editor->Send(CanUndo) && TestEditor::Text(editor) == original,
            "a virtual Backspace remains a successful caret move without a text edit");
    editor->Send(SetVirtualSpaceOptions, spaces);
    editor->Send(SetAdditionalSelectionTyping, typing);
    editor->Send(SetMultipleSelection, multiple);
    Require(correct, "rejection and Undo preserve carets filtered by main-only deletion");
}
void CheckFilteredColumnDeletion(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    editor->Send(SetAdditionalSelectionTyping, 0);
    for (const auto command : {DelWordLeft, DelWordRight, DelWordRightEnd, DelLineLeft, DelLineRight}) {
        const bool left = command == DelWordLeft || command == DelLineLeft;
        TestEditor::ResetStream(editor, "ABC\nXYZ", 0, 0);
        editor->Send(SetRectangularSelectionAnchor, 1);
        editor->Send(SetRectangularSelectionCaret, 5);
        editor->Send(command);
        const auto check = [&] {
            Require(TestEditor::Text(editor) == (left ? "ABC\nYZ" : "ABC\nX") && editor->Send(GetSelections) == 1 &&
                        editor->Send(GetCurrentPos) == (left ? 4 : 5),
                    "a main-only deletion leaves exactly one caret on the edited row");
        };
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "ABC\nXYZ" && !editor->Send(CanUndo) &&
                    editor->Send(SelectionIsRectangle) && editor->Send(GetSelections) == 2,
                "Undo restores both rows of the filtered rectangle");
        editor->Send(Redo);
        check();
        Require(!editor->Send(SelectionIsRectangle), "Redo cannot restore the discarded corner");
    }
    editor->Send(SetAdditionalSelectionTyping, typing);
}

void CheckProtectedColumnDeletion(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    editor->Send(SetAdditionalSelectionTyping, 1);
    bool intact = true;
    for (const auto command : {Clear, DeleteBack, DeleteBackNotLine, DelLineLeft, DelLineRight, DelWordLeft,
                               DelWordRight, DelWordRightEnd}) {
        for (const bool reverse : {false, true}) {
            TestEditor::ResetStream(editor, "ABC\nXYZ", 0, 0);
            TestEditor::ProtectedStyle locked(editor);
            const int anchor = reverse ? 6 : 1;
            const int caret = reverse ? 1 : 6;
            const bool left = command == DelLineLeft || command == DelWordLeft;
            const bool right = command == DelLineRight || command == DelWordRight || command == DelWordRightEnd;
            const int offset = left ? 0 : right ? 2 : 1;
            locked.Protect(offset);
            locked.Protect(4 + offset);
            editor->Send(SetRectangularSelectionAnchor, anchor);
            editor->Send(SetRectangularSelectionCaret, caret);
            editor->Send(command);
            if (TestEditor::Text(editor) != "ABC\nXYZ" || editor->Send(CanUndo) ||
                !editor->Send(SelectionIsRectangle) || editor->Send(GetSelections) != 2 ||
                editor->Send(GetRectangularSelectionAnchor) != anchor ||
                editor->Send(GetRectangularSelectionCaret) != caret ||
                editor->Send(GetSelectionNStart, 1) != (reverse ? 1 : 5) ||
                editor->Send(GetSelectionNEnd, 1) != (reverse ? 2 : 6)) {
                std::println(stderr, "blocked column deletion {}, reverse={}", std::to_underlying(command), reverse);
                intact = false;
            }
        }
    }
    Require(intact, "blocked deletion preserves both corners and the selected bytes on every row");
    for (const auto command : {Clear, DeleteBack, DeleteBackNotLine, DelLineRight}) {
        TestEditor::ResetStream(editor, "ABC\nXYZ", 0, 0);
        TestEditor::ProtectedStyle locked(editor);
        locked.Protect(command == DelLineRight ? 2 : 1);
        editor->Send(SetRectangularSelectionAnchor, 1);
        editor->Send(SetRectangularSelectionCaret, 6);
        const auto check = [&] {
            Require(TestEditor::Text(editor) == (command == DelLineRight ? "ABC\nXY" : "ABC\nXZ") &&
                        editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNAnchor, 0) == 1 &&
                        editor->Send(GetSelectionNCaret, 0) == 2,
                    "a writable row can be deleted without collapsing the protected row");
        };
        editor->Send(command);
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "ABC\nXYZ" && !editor->Send(CanUndo) &&
                    editor->Send(SelectionIsRectangle) && editor->Send(GetRectangularSelectionAnchor) == 1 &&
                    editor->Send(GetRectangularSelectionCaret) == 6,
                "Undo restores the original rectangle after a partial deletion");
        editor->Send(Redo);
        check();
    }
    editor->Send(SetAdditionalSelectionTyping, typing);
}
void CheckSplitColumnDeletion(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    for (const bool keep : {true, false}) {
        editor->Send(SetAdditionalSelectionTyping, keep);
        for (const auto command : {DelWordLeft, DelWordRight, DelWordRightEnd, DelLineLeft, DelLineRight}) {
            const bool left = command == DelWordLeft || command == DelLineLeft;
            TestEditor::ResetStream(editor, "A\n中", 0, 0);
            editor->Send(SetRectangularSelectionAnchor, left ? 1 : 0);
            editor->Send(SetRectangularSelectionCaret, left ? 5 : 2);
            editor->Send(SetSelectionNAnchor, 1, 3);
            editor->Send(SetSelectionNCaret, 1, 3);
            Require(editor->Send(GetMainSelection) == 1 && editor->Send(GetSelectionNCaret, 1) == 3,
                    "the bottom row of the column splits the UTF-8 character");
            editor->Send(command);
            const auto check = [&] {
                Require(TestEditor::Text(editor) == (keep ? "\n" : "A\n") &&
                            editor->Send(GetSelections) == (keep ? 2 : 1) &&
                            editor->Send(GetCurrentPos) == (keep ? 1 : 2),
                        "directional deletion uses complete characters on retained column rows");
            };
            check();
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "A\n中" && !editor->Send(CanUndo) &&
                        editor->Send(SelectionIsRectangle) && editor->Send(GetSelections) == 2,
                    "one Undo restores the original column before directional deletion");
            editor->Send(Redo);
            check();
            if (!keep) {
                editor->Send(Undo);
                TestEditor::ProtectedStyle locked(editor);
                locked.Protect(left ? 4 : 2);
                // Style changes can reproject the rectangle from its corners.
                editor->Send(SetSelectionNAnchor, 1, 3);
                editor->Send(SetSelectionNCaret, 1, 3);
                Require(editor->Send(GetSelectionNCaret, 1) == 3, "the protected row has a split caret");
                editor->Send(command);
                Require(TestEditor::Text(editor) == "A\n中" && !editor->Send(CanUndo) &&
                            editor->Send(SelectionIsRectangle) && editor->Send(GetSelections) == 2 &&
                            editor->Send(GetSelectionNCaret, 1) == 3,
                        "a blocked main deletion preserves the whole column");
            }
        }
    }
    editor->Send(SetAdditionalSelectionTyping, typing);
    for (const auto command : {Clear, DeleteBack, DeleteBackNotLine, DelLineLeft, DelLineRight}) {
        const bool right = command == Clear || command == DelLineRight;
        for (const auto split : {4, 5}) {
            TestEditor::ResetStream(editor, "aA\r中\nbB", 0, 0);
            editor->Send(SetRectangularSelectionAnchor, 1);
            editor->Send(SetRectangularSelectionCaret, 8);
            editor->Send(SetSelectionNAnchor, 1, split);
            editor->Send(SetSelectionNCaret, 1, split);
            Require(editor->Send(GetSelections) == 3 && editor->Send(GetSelectionEmpty) &&
                        editor->Send(GetSelectionNCaret, 1) == split,
                    "the middle caret splits a UTF-8 character");
            editor->Send(command);
            const auto check = [&] {
                Require(TestEditor::Text(editor) == (right ? "a\r\n\nb" : "A\r\n\nB"),
                        "column deletion removes the entire character and keeps both adjacent row endings");
                Require(editor->Send(GetSelections) == 3 && editor->Send(GetSelectionNCaret, 1) == 3,
                        "the middle caret remains on its empty row");
            };
            check();
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "aA\r中\nbB" && !editor->Send(CanUndo) &&
                        editor->Send(SelectionIsRectangle),
                    "one Undo restores the original text and column");
            editor->Send(Redo);
            check();
        }
    }
}

void CheckOverlappingClipboard(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    for (const bool reverse : {false, true}) {
        for (const auto command : {Copy, Cut}) {
            TestEditor::ResetStream(editor, "0123456789", 1, 2, Scintilla::EndOfLine::Lf);
            editor->Send(AddSelection, 5, 3);
            editor->Send(SetSelectionNAnchor, 0, reverse ? 8 : 1);
            editor->Send(SetSelectionNCaret, 0, reverse ? 1 : 8);
            Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNStart, 0) == 1 &&
                        editor->Send(GetSelectionNEnd, 0) == 8 && editor->Send(GetSelectionNStart, 1) == 3,
                    "the first selection contains the second");
            editor->Send(command);
            const auto clip = EditorClipboard::ReadPlainText(*editor);
            if (clip != "1234567") std::println(stderr, "nested clipboard={:?}", clip.value_or("<empty>"));
            Require(clip == "1234567", "the clipboard includes every selected byte exactly once in document order");
            if (command == Cut) {
                Require(TestEditor::Text(editor) == "089", "Cut removes the union of the two ranges");
                editor->Send(Undo);
            }
            Require(TestEditor::Text(editor) == "0123456789" && !editor->Send(CanUndo) &&
                        editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNCaret, 0) == (reverse ? 1 : 8) &&
                        editor->Send(GetSelectionNStart, 1) == 3 && editor->Send(GetSelectionNEnd, 1) == 5,
                    "Copy and undoing Cut preserve both directed selections");
        }
    }
    TestEditor::ResetStream(editor, "0123456789", 1, 2, Scintilla::EndOfLine::Lf);
    editor->Send(AddSelection, 3, 8);
    editor->Send(AddSelection, 10, 9);
    editor->Send(SetSelectionNCaret, 0, 6);
    editor->Send(Cut);
    Require(EditorClipboard::ReadPlainText(*editor) == "1234567\n9" && TestEditor::Text(editor) == "08",
            "crossing selections share one clipboard segment and a separate range keeps its separator");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "0123456789" && editor->Send(GetSelections) == 3 && !editor->Send(CanUndo),
            "one Undo restores all three selections");
    for (const auto* ending : {"\n", "\r\n"}) {
        const auto before = std::string("a\rbc") + ending + "\nd";
        const auto end = before.size() - 2;
        TestEditor::ResetStream(editor, before.c_str(), 2, 3, Scintilla::EndOfLine::Lf);
        editor->Send(AddSelection, end, 3);
        editor->Send(SetMainSelection, 0);
        editor->CutLine();
        Require(TestEditor::Text(editor) == "a\r\n\nd",
                "an extra selection inside the cut row must not remove the following blank row");
        Require(EditorClipboard::ReadPlainText(*editor) == std::string("bc") + ending,
                "the clipboard contains the whole row once, including its line ending");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetMainSelection) == 0 && editor->Send(GetAnchor) == 2 &&
                    editor->Send(GetCurrentPos) == 3 && editor->Send(GetSelectionNAnchor, 1) == 3 &&
                    editor->Send(GetSelectionNCaret, 1) == static_cast<intptr_t>(end) && !editor->Send(CanUndo),
                "Undo restores the two independent ranges before Cut Line expanded its row");
        TestEditor::ResetStream(editor, before.c_str(), 2, 3, Scintilla::EndOfLine::Lf);
        editor->Send(AddSelection, 1, 2);
        editor->Send(SetMainSelection, 0);
        editor->CutLine();
        Require(TestEditor::Text(editor) == "a\nd",
                "deleting the preceding CR in the same cut leaves no CR to complete");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && editor->Send(GetSelections) == 2 && !editor->Send(CanUndo),
                "one Undo restores the cut row and the selected preceding CR");
        editor->Send(SetAdditionalSelectionTyping, 0);
        editor->CutLine();
        Require(TestEditor::Text(editor) == "a\r\n\nd" && editor->Send(GetSelections) == 1,
                "a filtered secondary range leaves the preceding CR in place");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo),
                "Undo restores the cut row with secondary typing disabled");
        editor->Send(SetAdditionalSelectionTyping, 1);
    }
    editor->Send(SetAdditionalSelectionTyping, 0);
    for (const bool tagged : {false, true}) {
        for (const bool protectedSecondary : {false, true}) {
            TestEditor::ResetStream(editor, "a\nbc\nde", 2, 3, Scintilla::EndOfLine::Lf);
            editor->Send(AddSelection, 7, 6);
            editor->Send(SetMainSelection, 0);
            TestEditor::ProtectedStyle locked(editor);
            if (protectedSecondary) locked.Protect(6);
            editor->Send(CopyText, 4, reinterpret_cast<intptr_t>("keep"));
            editor->Send(LineCut, tagged);
            Require(TestEditor::Text(editor) == "a\nde" && editor->Send(GetSelections) == 1 &&
                        EditorClipboard::ReadPlainText(*editor) == "bc\n",
                    "Cut Line publishes only the deleted row regardless of its line tag or filtered protection");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "a\nbc\nde" && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetMainSelection) == 0 && editor->Send(GetSelectionNCaret, 1) == 7 &&
                        !editor->Send(CanUndo),
                    "Undo restores the extra selection filtered by Cut Line");
        }
    }
    for (const bool keep : {false, true}) {
        editor->Send(SetAdditionalSelectionTyping, keep);
        for (const bool tagged : {false, true}) {
            TestEditor::ResetStream(editor, "\nAB", 0, 0, Scintilla::EndOfLine::Lf);
            editor->Send(SetRectangularSelectionAnchor, 0);
            editor->Send(SetRectangularSelectionCaret, 2);
            editor->Send(LineCut, tagged);
            const auto clip = EditorClipboard::Read(*editor, [] { return true; });
            Require(TestEditor::Text(editor) == "\nB" && clip && clip->rectangular && !clip->lineCopy &&
                        clip->text.starts_with("\nA"),
                    "Cut Line preserves the empty first row of a column even if only the main row has text");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "\nAB" && editor->Send(SelectionIsRectangle) &&
                        editor->Send(GetSelections) == 2 && !editor->Send(CanUndo),
                    "Undo restores the column spanning an empty row");
            TestEditor::ResetStream(editor, "a\nBC\nd", 2, 3, Scintilla::EndOfLine::Lf);
            editor->Send(AddSelection, 1, 1);
            editor->Send(SetMainSelection, 0);
            editor->Send(LineCut, tagged);
            const auto row = EditorClipboard::Read(*editor, [] { return true; });
            Require(TestEditor::Text(editor) == "a\nd" && row && !row->rectangular && row->lineCopy == tagged &&
                        row->text == "BC\n" && editor->Send(GetSelections) == (keep ? 2 : 1),
                    "an empty stream caret contributes no separator to the cut row");
            TestEditor::ResetStream(editor, "aa\nbc\nde", 4, 4, Scintilla::EndOfLine::Lf);
            editor->Send(AddSelection, 1, 0);
            editor->Send(SetMainSelection, 0);
            constexpr auto lines = std::to_underlying(Scintilla::SelectionMode::Lines);
            editor->Send(SetSelectionMode, lines);
            editor->Send(LineCut, tagged);
            const auto cut = EditorClipboard::Read(*editor, [] { return true; });
            Require(TestEditor::Text(editor) == (keep ? "a\nde" : "aa\nde") && cut &&
                        cut->text == (keep ? "a\nbc\n" : "bc\n") && cut->lineCopy == (tagged && !keep) &&
                        editor->Send(GetSelections) == (keep ? 2 : 1),
                    "Cut Line in line mode expands only the main range and respects additional typing");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "aa\nbc\nde" && editor->Send(GetSelectionMode) == lines &&
                        editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 0 &&
                        editor->Send(GetSelectionNCaret, 1) == 1 && !editor->Send(CanUndo),
                    "Undo restores the original line mode and secondary selection");
            editor->Send(Redo);
            Require(editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Stream) &&
                        !editor->Send(GetMoveExtendsSelection) && editor->Send(GetSelections) == (keep ? 2 : 1),
                    "Redo keeps the surviving carets without extending the line selection");
            editor->Send(Undo);
            TestEditor::ProtectedStyle locked(editor);
            locked.Protect(0);
            editor->Send(CopyText, 4, reinterpret_cast<intptr_t>("keep"));
            editor->Send(LineCut, tagged);
            Require(TestEditor::Text(editor) == (keep ? "aa\nbc\nde" : "aa\nde") &&
                        EditorClipboard::ReadPlainText(*editor) == (keep ? "keep" : "bc\n"),
                    "a protected secondary range blocks Cut Line only when it would be removed");
        }
    }
    editor->Send(SetAdditionalSelectionTyping, 0);
    for (const auto command : {Cut, CutAllowLine}) {
        for (const bool blank : {false, true}) {
            const auto* input = blank ? "p\n\r\nq" : "p\nAB\r\nq";
            TestEditor::ResetStream(editor, input, 2, 2, Scintilla::EndOfLine::Lf);
            editor->Send(AddSelection, 1, 0);
            editor->Send(SetMainSelection, 0);
            editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
            TestEditor::ProtectedStyle locked(editor);
            if (!blank) locked.Protect(0);
            editor->Send(CopyText, 4, reinterpret_cast<intptr_t>("keep"));
            editor->Send(command);
            Require(TestEditor::Text(editor) == "p\nq" && editor->Send(GetSelections) == 1 &&
                        EditorClipboard::ReadPlainText(*editor) == (blank ? "\r\n" : "AB\r\n"),
                    "Cut checks and publishes only the main row when secondary text is filtered");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == input && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetMainSelection) == 0 && !editor->Send(CanUndo),
                    "Undo restores the secondary text selection after a main-row cut");
        }
        for (const bool eof : {false, true}) {
            const auto* input = eof ? "p\n" : "p\n\r\nq";
            TestEditor::ResetStream(editor, input, 2, 2, Scintilla::EndOfLine::Lf);
            editor->Send(AddSelection, 1, 0);
            editor->Send(SetMainSelection, 0);
            editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
            TestEditor::ProtectedStyle locked(editor);
            if (!eof) locked.Protect(3);
            editor->Send(CopyText, 4, reinterpret_cast<intptr_t>("keep"));
            editor->Send(command);
            Require(TestEditor::Text(editor) == input && editor->Send(GetSelections) == 2 && !editor->Send(CanUndo) &&
                        EditorClipboard::ReadPlainText(*editor) == "keep",
                    "a protected or absent terminator cannot publish the filtered secondary text");
        }
    }
    for (const auto command : {Cut, Clear, DeleteBack, DeleteBackNotLine}) {
        for (const bool secondary : {false, true}) {
            TestEditor::ResetStream(editor, "a\rbc\r\n\nd", 3, 3, Scintilla::EndOfLine::Lf);
            if (secondary) editor->Send(AddSelection, 7, 7);
            editor->Send(SetMainSelection, 0);
            editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
            const auto count = secondary ? 2 : 1;
            Require(editor->Send(GetSelections) == count && !editor->Send(GetSelectionEmpty), "prepare line selection");
            editor->Send(command);
            if (command == Cut)
                Require(EditorClipboard::ReadPlainText(*editor) == "bc\r\n",
                        "Cut publishes the main line including its actual terminator after filtering");
            Require(TestEditor::Text(editor) == "a\r\n\nd", "a line deletion preserves the next blank row");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "a\rbc\r\n\nd" && !editor->Send(CanUndo) &&
                        editor->Send(GetSelections) == count && editor->Send(GetMainSelection) == 0,
                    "Undo restores all ranges before filtering the line selection");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == "a\r\n\nd" && editor->Send(GetSelections) == 1 &&
                        editor->Send(GetAnchor) == editor->Send(GetCurrentPos),
                    "Redo leaves one caret and preserves the following blank row");
        }
    }
    editor->Send(SetMultipleSelection, multiple);
    editor->Send(SetAdditionalSelectionTyping, typing);
}

void CheckLineEditsWithCarets(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    const auto select = [&](int caret, int anchor) {
        TestEditor::ResetStream(editor, "p\nAB\r\nq", 4, 2, Scintilla::EndOfLine::Lf);
        editor->Send(AddSelection, caret, anchor);
        editor->Send(SetMainSelection, 0);
        editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
    };
    for (const int extra : {0, 7}) {
        select(extra, extra);
        editor->Send(Copy);
        Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNCaret, 1) == extra,
                "copying the selected row retains unrelated carets");
        Require(EditorClipboard::ReadPlainText(*editor) == "AB\r\n",
                "the clipboard contains the selected row's actual line ending");
        TestEditor::ResetStream(editor, "dest", 2, 2, Scintilla::EndOfLine::Lf);
        editor->Send(Paste);
        Require(TestEditor::Text(editor) == "AB\ndest",
                "an empty secondary caret cannot add a blank row to the line clipboard");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "dest" && !editor->Send(CanUndo), "one Undo removes the copied row");
        for (const auto command : {Cut, Clear, DeleteBack, DeleteBackNotLine}) {
            select(extra, extra);
            editor->Send(command);
            if (command == Cut)
                Require(EditorClipboard::ReadPlainText(*editor) == "AB\r\n",
                        "Cut publishes the same complete row as Copy");
            Require(TestEditor::Text(editor) == "p\nq" && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetSelectionNCaret, 1) == (extra ? 3 : 0),
                    "deleting the selected row preserves the other caret and removes the terminator");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "p\nAB\r\nq" && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetMainSelection) == 0 && editor->Send(GetSelectionNCaret, 1) == extra &&
                        !editor->Send(CanUndo),
                    "Undo restores both line-mode ranges");
        }
    }
    for (const auto command : {LineDelete, Clear, DeleteBack, DeleteBackNotLine, Cut}) {
        TestEditor::ResetStream(editor, "p\nAB\r\nq", 6, 6, Scintilla::EndOfLine::Lf);
        editor->Send(AddSelection, 0, 0);
        editor->Send(AddSelection, 2, 4);
        editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
        Require(editor->Send(GetSelections) == 3 && editor->Send(GetMainSelection) == 2 &&
                    editor->Send(GetMoveExtendsSelection),
                "the main row ends at the first caret with an unrelated caret in between");
        editor->Send(command);
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "p\nq" && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetCurrentPos) == 2 && editor->Send(GetSelectionNCaret, 1) == 0,
                    "merging the deleted row into the first caret keeps it main");
            Require(!editor->Send(GetMoveExtendsSelection), "deleting the entire row ends selection extension");
        };
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "p\nAB\r\nq" && editor->Send(GetSelections) == 3 &&
                    editor->Send(GetMainSelection) == 2 && !editor->Send(CanUndo),
                "Undo restores the original main range and separate carets");
        editor->Send(Redo);
        check();
    }
    TestEditor::ResetStream(editor, "p\nAB\r\nqr", 6, 6, Scintilla::EndOfLine::Lf);
    editor->Send(AddSelection, 0, 0);
    editor->Send(AddSelection, 3, 3);
    editor->Send(LineDelete);
    Require(TestEditor::Text(editor) == "p\nqr", "Delete Line removes just the main caret row");
    editor->Send(Clear);
    Require(TestEditor::Text(editor) == "\nr", "the following Delete acts once at each surviving caret");
    editor->Send(Undo);
    Require(editor->Send(GetSelections) == 2 && editor->Send(GetCurrentPos) == 2,
            "Undo returns to distinct stream carets with the merged caret main");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "p\nAB\r\nqr" && editor->Send(GetSelections) == 3 &&
                editor->Send(GetCurrentPos) == 3 && !editor->Send(CanUndo),
            "Undo restores all three carets before Delete Line");
    editor->Send(Redo);
    Require(editor->Send(GetSelections) == 2 && editor->Send(GetCurrentPos) == 2,
            "Redo restores only the surviving stream carets");
    select(7, 6);
    editor->Send(Clear);
    Require(TestEditor::Text(editor) == "p\n\r\n",
            "two ranges containing text still delete their own bytes without expanding either range");
    editor->Send(SetAdditionalSelectionTyping, typing);
    editor->Send(SetMultipleSelection, multiple);
}

void CheckSecondaryLineCharacters(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    const auto select = [&] {
        TestEditor::ResetStream(editor, "AB\nx中z", 0, 2, Scintilla::EndOfLine::Lf);
        editor->Send(AddSelection, 5, 6);
        editor->Send(SetMainSelection, 0);
        editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
    };
    for (const auto command : {Clear, DeleteBack, DeleteBackNotLine, Cut, Copy}) {
        select();
        editor->Send(command);
        if (command == Copy || command == Cut)
            Require(EditorClipboard::ReadPlainText(*editor) == "AB\n中",
                    "the secondary range contributes one complete character to the clipboard");
        if (command != Copy) {
            Require(TestEditor::Text(editor) == "\nxz", "a line selection cannot split a secondary UTF-8 character");
            editor->Send(Undo);
        }
        Require(TestEditor::Text(editor) == "AB\nx中z" && !editor->Send(CanUndo) &&
                    editor->Send(GetSelectionNCaret, 1) == 5 && editor->Send(GetSelectionNAnchor, 1) == 6,
                "Copy and Undo preserve the original secondary byte range");
    }
    const auto paste = editor->Send(GetMultiPaste);
    for (const auto mode : {Scintilla::MultiPaste::Once, Scintilla::MultiPaste::Each}) {
        select();
        editor->Send(SetMultiPaste, std::to_underlying(mode));
        editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("Z"));
        editor->Send(Paste);
        Require(TestEditor::Text(editor) == (mode == Scintilla::MultiPaste::Once ? "Z\nxz" : "Z\nxZz"),
                "both paste modes remove the entire secondary character before inserting");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "AB\nx中z" && editor->Send(GetSelectionNCaret, 1) == 5 &&
                    !editor->Send(CanUndo),
                "one Undo restores the partial range before Paste");
    }
    editor->Send(SetMultiPaste, paste);
    TestEditor::ResetStream(editor, "a中\nq", 0, 1, Scintilla::EndOfLine::Lf);
    editor->Send(AddSelection, 2, 3);
    editor->Send(SetMainSelection, 0);
    editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
    editor->Send(Cut);
    Require(TestEditor::Text(editor) == "\nq" && EditorClipboard::ReadPlainText(*editor) == "a中",
            "merging an overlapping secondary range cannot consume an extra line ending");
    editor->Send(Undo);
    Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNCaret, 1) == 2 &&
                editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Lines),
            "Undo restores the overlapping line-mode ranges");
    {
        TestEditor::ProtectedStyle locked(editor);
        for (const auto command : {Cut, Clear, DeleteBack, Paste}) {
            select();
            locked.Protect(4);
            editor->Send(CopyText, 4, reinterpret_cast<intptr_t>("keep"));
            Require(!editor->CanPasteText(true), "Paste checks the entire secondary character");
            editor->Send(command);
            Require(TestEditor::Text(editor) == "AB\nx中z" && !editor->Send(CanUndo) &&
                        editor->Send(GetSelectionNCaret, 1) == 5 && EditorClipboard::ReadPlainText(*editor) == "keep",
                    "a protected leading byte blocks the entire operation before clipboard publication");
        }
    }
    editor->Send(SetAdditionalSelectionTyping, typing);
    editor->Send(SetMultipleSelection, multiple);
}

void CheckColumnLineDeletion(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    editor->Send(SetAdditionalSelectionTyping, 1);
    for (const bool backwards : {false, true}) {
        for (const bool redo : {false, true}) {
            TestEditor::ResetStream(editor, "aA\nbB\ncC\ndD", 0, 0, Scintilla::EndOfLine::Lf);
            editor->Send(SetRectangularSelectionAnchor, backwards ? 8 : 1);
            editor->Send(SetRectangularSelectionCaret, backwards ? 1 : 8);
            editor->Send(LineDelete);
            if (redo) {
                editor->Send(Undo);
                Require(TestEditor::Text(editor) == "aA\nbB\ncC\ndD" && editor->Send(SelectionIsRectangle) &&
                            editor->Send(GetRectangularSelectionCaret) == (backwards ? 1 : 8) && !editor->Send(CanUndo),
                        "Undo restores the rectangle before deleting the caret row");
                editor->Send(Redo);
            }
            Require(TestEditor::Text(editor) == (backwards ? "bB\ncC\ndD" : "aA\nbB\ndD"),
                    "Delete Line only removes the rectangle's caret row");
            editor->Send(Clear);
            Require(TestEditor::Text(editor) == (backwards ? "b\nc\ndD" : "a\nb\ndD"),
                    "the remaining column still selects just the original uppercase letters after Delete Line");
        }
    }
    editor->Send(SetAdditionalSelectionTyping, typing);
}

void CheckPartialColumnText(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto select = [&] {
        TestEditor::ResetStream(editor, "aA\r中\nbB", 0, 0, Scintilla::EndOfLine::Lf);
        editor->Send(SetRectangularSelectionAnchor, 0);
        editor->Send(SetRectangularSelectionCaret, 8);
        editor->Send(SetSelectionNAnchor, 1, 4);
        editor->Send(SetSelectionNCaret, 1, 5);
    };
    for (const auto command : {Copy, Cut, Clear, DeleteBack, DeleteBackNotLine}) {
        select();
        editor->Send(command);
        if (command == Copy || command == Cut) {
            Require(EditorClipboard::ReadPlainText(*editor) == "a\n中\nb",
                    "the clipboard contains the entire middle character");
        }
        if (command == Copy) {
            Require(TestEditor::Text(editor) == "aA\r中\nbB" && !editor->Send(CanUndo) &&
                        editor->Send(GetSelectionNAnchor, 1) == 4 && editor->Send(GetSelectionNCaret, 1) == 5,
                    "Copy leaves the byte selection intact");
            continue;
        }
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "A\r\n\nB" && editor->Send(GetSelections) == 3 &&
                        editor->Send(GetSelectionNCaret, 1) == 3,
                    "clearing a partial column range removes the complete middle character");
        };
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "aA\r中\nbB" && !editor->Send(CanUndo) &&
                    editor->Send(SelectionIsRectangle),
                "one Undo restores all column text");
        editor->Send(Redo);
        check();
    }
    {
        TestEditor::ProtectedStyle locked(editor);
        for (const auto edge : {3, 5}) {
            select();
            locked.Protect(edge);
            editor->Send(CopyText, 4, reinterpret_cast<intptr_t>("keep"));
            for (const auto command : {Cut, Clear, DeleteBack, DeleteBackNotLine}) {
                editor->Send(command);
                Require(TestEditor::Text(editor) == "aA\r中\nbB" && !editor->Send(CanUndo) &&
                            editor->Send(GetSelectionNAnchor, 1) == 4 && editor->Send(GetSelectionNCaret, 1) == 5 &&
                            EditorClipboard::ReadPlainText(*editor) == "keep",
                        "a protected character edge blocks deletion before any row or clipboard changes");
            }
        }
    }
    for (const auto command : {Cut, Clear, DeleteBack, DeleteBackNotLine}) {
        for (bool empty : {false, true}) {
            if (empty && command == Cut) continue;
            TestEditor::ResetStream(editor, "中X", 0, 0);
            editor->Send(SetRectangularSelectionAnchor, 0);
            editor->Send(SetRectangularSelectionCaret, empty ? 0 : 3);
            editor->Send(SetSelectionNAnchor, 0, empty ? 2 : 1);
            editor->Send(SetSelectionNCaret, 0, 2);
            editor->Send(command);
            Require(TestEditor::Text(editor) == "X" &&
                        (command != Cut || EditorClipboard::ReadPlainText(*editor) == "中"),
                    "a single-row column removes the complete character");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "中X" && !editor->Send(CanUndo) && editor->Send(SelectionIsRectangle),
                    "one Undo restores the single-row column");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == "X", "Redo removes the complete character again");
        }
    }
    for (const auto command : {DelLineLeft, DelLineRight}) {
        TestEditor::ResetStream(editor, "aA\nx中y\nbB", 0, 0);
        editor->Send(SetRectangularSelectionAnchor, 0);
        editor->Send(SetRectangularSelectionCaret, 10);
        editor->Send(SetSelectionNAnchor, 1, 5);
        editor->Send(SetSelectionNCaret, 1, 6);
        editor->Send(command);
        const auto expected = command == DelLineLeft ? "A\ny\nB" : "a\nx\nb";
        Require(TestEditor::Text(editor) == expected, "line deletion from a partial column keeps complete characters");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "aA\nx中y\nbB" && !editor->Send(CanUndo),
                "Undo restores the row fragments");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == expected, "Redo deletes each complete fragment");
    }
}

void CheckPartialColumnReplacement(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto oldPaste = editor->Send(GetMultiPaste);
    const auto oldTyping = editor->Send(GetAdditionalSelectionTyping);
    editor->Send(SetAdditionalSelectionTyping, 1);
    enum class Edit { Type, Overtype, PasteEach, PasteOnce, Replace, Swap };
    for (const auto command :
         {Edit::Type, Edit::Overtype, Edit::PasteEach, Edit::PasteOnce, Edit::Replace, Edit::Swap}) {
        const bool each = command == Edit::Type || command == Edit::Overtype || command == Edit::PasteEach;
        const auto apply = [&] {
            if (command == Edit::Type || command == Edit::Overtype) {
                const auto oldOvertype = editor->Send(GetOvertype);
                editor->Send(SetOvertype, command == Edit::Overtype);
                wxKeyEvent event(wxEVT_CHAR);
                event.m_keyCode = event.m_uniChar = 'Z';
                event.SetEventObject(editor);
                editor->GetEventHandler()->ProcessEvent(event);
                editor->Send(SetOvertype, oldOvertype);
            } else if (command == Edit::Replace) {
                editor->Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("Z"));
            } else if (command == Edit::Swap) {
                editor->SwapClipboard();
            } else {
                editor->Send(SetMultiPaste,
                             std::to_underlying(command == Edit::PasteEach ? Scintilla::MultiPaste::Each
                                                                           : Scintilla::MultiPaste::Once));
                editor->Send(Paste);
            }
        };
        const auto select = [&] {
            TestEditor::ResetStream(editor, "aA\n中M\nbB", 0, 0, Scintilla::EndOfLine::Lf);
            editor->Send(SetRectangularSelectionAnchor, 0);
            editor->Send(SetRectangularSelectionCaret, 9);
            editor->Send(SetSelectionNAnchor, 1, 4);
            editor->Send(SetSelectionNCaret, 1, 5);
            editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("Z"));
        };
        select();
        apply();
        const auto expected = each ? "ZA\nZM\nZB" : command == Edit::PasteOnce ? "ZA\nM\nB" : "A\nM\nZB";
        if (TestEditor::Text(editor) != expected)
            std::println(stderr, "edit {} actual={:?}", std::to_underlying(command), TestEditor::Text(editor));
        Require(TestEditor::Text(editor) == expected, "column replacement removes complete characters from every row");
        if (command == Edit::Swap)
            Require(EditorClipboard::ReadPlainText(*editor) == "a\n中\nb",
                    "Swap copies exactly the removed characters");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "aA\n中M\nbB" && !editor->Send(CanUndo) &&
                    editor->Send(SelectionIsRectangle),
                "Undo restores all rows of the original column");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == expected, "Redo restores the complete replacement");
        if (each) {
            select();
            editor->Send(SetRectangularSelectionCaret, 8);
            editor->Send(SetSelectionNAnchor, 1, 4);
            editor->Send(SetSelectionNCaret, 1, 4);
            apply();
            const auto inserted = command == Edit::Overtype ? "ZA\nZM\nZB" : "ZaA\n中ZM\nZbB";
            Require(TestEditor::Text(editor) == inserted, "column carets insert after or over the complete character");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "aA\n中M\nbB" && !editor->Send(CanUndo),
                    "Undo restores the split caret row");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == inserted, "Redo inserts at a complete character boundary");
        }
        TestEditor::ProtectedStyle locked(editor);
        select();
        locked.Protect(3);
        if (command == Edit::PasteOnce || command == Edit::PasteEach)
            Require(!editor->Send(CanPaste), "Paste is disabled when alignment would include protected text");
        apply();
        Require(TestEditor::Text(editor) == "aA\n中M\nbB" && !editor->Send(CanUndo) &&
                    editor->Send(GetSelectionNAnchor, 1) == 4 && editor->Send(GetSelectionNCaret, 1) == 5 &&
                    EditorClipboard::ReadPlainText(*editor) == "Z",
                "replacement cannot remove a protected edge of a partially selected character");
    }
    editor->Send(SetMultiPaste, oldPaste);
    editor->Send(SetAdditionalSelectionTyping, oldTyping);
}

void CheckPartialColumnTransform(EditorControl* editor) {
    using enum Scintilla::Message;
    for (const auto command : {SelectionDuplicate, UpperCase, LowerCase}) {
        const bool lower = command == LowerCase;
        const auto before = lower ? "A0\nＡ1\nB2" : "a0\nａ1\nb2";
        const auto after = command == SelectionDuplicate ? "aa0\nａａ1\nbb2" : lower ? "a0\nａ1\nb2" : "A0\nＡ1\nB2";
        for (const bool reverse : {false, true}) {
            const auto select = [&] {
                TestEditor::ResetStream(editor, before, 0, 0);
                editor->Send(SetRectangularSelectionAnchor, reverse ? 9 : 0);
                editor->Send(SetRectangularSelectionCaret, reverse ? 0 : 9);
                editor->Send(SetSelectionNAnchor, 1, reverse ? 5 : 4);
                editor->Send(SetSelectionNCaret, 1, reverse ? 4 : 5);
            };
            select();
            editor->Send(command);
            Require(TestEditor::Text(editor) == after, command == SelectionDuplicate
                                                           ? "Duplicate copies the full-width letter exactly once"
                                                           : "case conversion maps the complete full-width letter");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) && editor->Send(SelectionIsRectangle),
                    "one Undo restores the original column");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == after, "Redo transforms complete characters");
            TestEditor::ProtectedStyle locked(editor);
            select();
            if (command == SelectionDuplicate) {
                locked.Protect(5);
                locked.Protect(6);
                editor->Send(command);
                Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) &&
                            editor->Send(GetSelectionNStart, 1) == 4 && editor->Send(GetSelectionNEnd, 1) == 5,
                        "Duplicate checks the insertion point after the complete character");
                select();
                locked.Protect(5);
                editor->Send(command);
                Require(TestEditor::Text(editor) == after, "Duplicate can copy protected bytes at a writable edge");
                continue;
            }
            locked.Protect(reverse ? 3 : 5);
            editor->Send(command);
            Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) &&
                        editor->Send(GetSelectionNStart, 1) == 4 && editor->Send(GetSelectionNEnd, 1) == 5,
                    "a protected edge prevents case mapping on every row");
        }
    }
    TestEditor::ProtectedStyle locked(editor);
    TestEditor::ResetStream(editor, "中X", 1, 2);
    locked.Protect(0);
    editor->Send(SelectionDuplicate);
    Require(TestEditor::Text(editor) == "中中X",
            "a stream range can duplicate a whole protected character at its edge");
}

void CheckStaleReplacement(EditorControl* editor) {
    using enum Scintilla::Message;
    for (const auto command : {ReplaceTarget, ReplaceTargetMinimal, ReplaceTargetRE}) {
        TestEditor::ResetStream(editor, "ABCtail", 2, 1);
        editor->Send(SetTargetRange, 1, 7);
        editor->Send(DeleteRange, 3, 4);
        editor->Send(SetSavePoint);
        editor->Send(SetStatus, std::to_underlying(Scintilla::Status::Ok));
        const auto inserted = editor->Send(command, 1, reinterpret_cast<intptr_t>("X"));
        Require(TestEditor::Text(editor) == "ABC" && !inserted && !editor->Send(GetModify),
                "a failed deletion cannot turn target replacement into a plain insertion");
        Require(editor->Send(GetStatus) == std::to_underlying(Scintilla::Status::OutsideDocument) &&
                    editor->Send(GetTargetStart) == 1 && editor->Send(GetTargetEnd) == 7,
                "a stale target end reports the same error as a stale start and preserves the requested range");
        editor->Send(SetStatus, std::to_underlying(Scintilla::Status::Ok));
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "ABCtail" && !editor->Send(CanUndo),
                "rejecting a stale replacement leaves the previous edit at the top of history");
    }
}

void CheckSingleRowReplacement(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto width = editor->Send(GetTabWidth);
    const auto tabs = editor->Send(GetUseTabs);
    editor->Send(SetTabWidth, 4);
    editor->Send(SetUseTabs, 1);
    for (const auto command : {ReplaceTarget, ReplaceTargetMinimal, AutoCShow}) {
        TestEditor::ResetStream(editor, "   ", 3, 3);
        const auto marker = editor->Send(MarkerAdd, 0, 0);
        const auto choose = editor->Send(AutoCGetChooseSingle);
        if (command == AutoCShow) {
            editor->Send(SetSelectionNAnchorVirtualSpace, 0, 1);
            editor->Send(SetSelectionNCaretVirtualSpace, 0, 1);
            editor->Send(AutoCSetChooseSingle, 1);
            editor->Send(command, 0, reinterpret_cast<intptr_t>("X"));
            editor->Send(AutoCSetChooseSingle, choose);
        } else {
            editor->Send(SetTargetRange, 3, 3);
            editor->Send(SetTargetStartVirtualSpace, 1);
            editor->Send(command, 1, reinterpret_cast<intptr_t>("X"));
        }
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "\tX", "compress the expanded indentation into a tab");
            Require(editor->Send(MarkerLineFromHandle, marker) == 0,
                    "realizing a virtual column preserves the only row's bookmark");
        };
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "   " && !editor->Send(CanUndo) &&
                    editor->Send(MarkerLineFromHandle, marker) == 0,
                "Undo restores the original indentation and bookmark");
        editor->Send(Redo);
        check();
        editor->Send(MarkerDeleteHandle, marker);
    }
    editor->Send(SetTabWidth, width);
    editor->Send(SetUseTabs, tabs);
    const auto flags = editor->Send(GetSearchFlags);
    editor->Send(SetSearchFlags, std::to_underlying(Scintilla::FindOption::RegExp | Scintilla::FindOption::Posix));
    for (const auto command : {ReplaceTarget, ReplaceTargetMinimal, ReplaceTargetRE, ReplaceSel}) {
        TestEditor::ResetStream(editor, "XY", 2, 0);
        const auto marker = editor->Send(MarkerAdd, 0, 0);
        editor->Send(TargetWholeDocument);
        Require(editor->Send(SearchInTarget, 6, reinterpret_cast<intptr_t>("(X)(Y)")) == 0, "capture the only row");
        const std::string_view text = command == ReplaceTargetRE ? R"(\2-\1)" : "Y-X";
        const auto inserted = editor->Send(command, text.size(), reinterpret_cast<intptr_t>(text.data()));
        if (command != ReplaceSel)
            Require(inserted == 3 && editor->Send(GetTargetStart) == 0 && editor->Send(GetTargetEnd) == 3,
                    "the replacement target spans the expanded text");
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "Y-X" && editor->Send(MarkerLineFromHandle, marker) == 0,
                    "rewriting the only row preserves its bookmark handle");
            const auto caret = command == ReplaceSel ? 3 : 0;
            TestEditor::RequireSelection(editor, caret, caret, "replacement keeps the command's caret placement");
        };
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "XY" && !editor->Send(CanUndo) &&
                    editor->Send(MarkerLineFromHandle, marker) == 0,
                "one Undo restores the original single row and bookmark");
        TestEditor::RequireSelection(editor, 2, 0, "Undo restores the original reversed selection");
        editor->Send(Redo);
        check();
        editor->Send(MarkerDeleteHandle, marker);
    }
    editor->Send(SetSearchFlags, flags);
}

void CheckSingleRowExpansion(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto flags = editor->Send(GetSearchFlags);
    const auto convert = editor->Send(GetPasteConvertEndings);
    editor->Send(SetPasteConvertEndings, 1);
    editor->Send(SetSearchFlags, std::to_underlying(Scintilla::FindOption::RegExp | Scintilla::FindOption::Posix));
    for (const auto command : {ReplaceTarget, ReplaceTargetMinimal, ReplaceTargetRE, ReplaceSel, Paste}) {
        for (const auto& [rows, converted] : {std::pair{"one\ntwo", "one\ntwo"}, std::pair{"\r\n", "\n"},
                                              std::pair{"one\r\ntwo\rthree\n", "one\ntwo\nthree\n"}}) {
            TestEditor::ResetStream(editor, "XY", 2, 0, Scintilla::EndOfLine::Lf);
            const auto marker = editor->Send(MarkerAdd, 0, 0);
            editor->Send(TargetWholeDocument);
            Require(editor->Send(SearchInTarget, 6, reinterpret_cast<intptr_t>("(X)(Y)")) == 0, "capture the only row");
            const std::string_view expected = command == Paste ? converted : rows;
            if (command == Paste) {
                editor->Send(CopyText, std::string_view(rows).size(), reinterpret_cast<intptr_t>(rows));
                editor->Send(Paste);
            } else {
                const auto inserted = editor->Send(command, expected.size(), reinterpret_cast<intptr_t>(rows));
                if (command != ReplaceSel)
                    Require(inserted == static_cast<intptr_t>(expected.size()) && !editor->Send(GetTargetStart) &&
                                editor->Send(GetTargetEnd) == inserted,
                            "the expanded replacement target covers all new rows");
            }
            const auto check = [&] {
                Require(TestEditor::Text(editor) == expected, "the replacement preserves all requested line breaks");
                Require(editor->Send(MarkerLineFromHandle, marker) == editor->Send(GetLineCount) - 1,
                        "the original bookmark follows the last inserted row just as it does inside the document");
                const auto caret = command == ReplaceSel || command == Paste ? editor->Send(GetLength) : 0;
                TestEditor::RequireSelection(editor, caret, caret, "multiline replacement retains command caret rules");
            };
            check();
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "XY" && !editor->Send(CanUndo) &&
                        editor->Send(MarkerLineFromHandle, marker) == 0,
                    "Undo restores the original bookmarked single row");
            TestEditor::RequireSelection(editor, 2, 0, "Undo restores the reversed single-row selection");
            editor->Send(Redo);
            check();
            editor->Send(MarkerDeleteHandle, marker);
        }
    }
    editor->Send(SetPasteConvertEndings, convert);
    editor->Send(SetSearchFlags, flags);
}

void CheckReversedTargetReplacement(EditorControl* editor) {
    using enum Scintilla::Message;
    for (const std::string_view text : {"R!", "!L"}) {
        TestEditor::ResetStream(editor, "LXYR", 4, 4);
        editor->Send(SetTargetRange, 3, 1);
        editor->Send(ReplaceTargetMinimal, text.size(), reinterpret_cast<intptr_t>(text.data()));
        const auto actual = TestEditor::Text(editor);
        if (actual != "L" + std::string(text) + "R")
            std::println(stderr, "reversed minimal replacement [{}] yielded [{}]", text, actual);
        Require(actual == "L" + std::string(text) + "R", "minimal replacement ignores bytes outside both edges");
    }
    for (const auto command : {ReplaceTargetMinimal, ReplaceTarget, ReplaceTargetRE}) {
        TestEditor::ResetStream(editor, "a\rXY\nb", 4, 2);
        if (command == ReplaceTargetRE) {
            const auto flags = editor->Send(GetSearchFlags);
            editor->Send(SetSearchFlags, std::to_underlying(Scintilla::FindOption::RegExp));
            editor->Send(SetTargetRange, 6, 0);
            Require(editor->Send(SearchInTarget, 2, reinterpret_cast<intptr_t>("XY")) == 2,
                    "a reversed search still finds the preceding match");
            editor->Send(SetSearchFlags, flags);
        }
        const auto middle = editor->Send(MarkerAdd, 1, 0);
        const auto following = editor->Send(MarkerAdd, 2, 0);
        // The LF just outside the target is not a common prefix.
        editor->Send(SetTargetRange, 4, 2);
        const auto inserted = editor->Send(command, 2, reinterpret_cast<intptr_t>("\nZ"));
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "a\r\nZ\nb" && editor->Send(MarkerLineFromHandle, middle) == 1 &&
                        editor->Send(MarkerLineFromHandle, following) == 2,
                    "a reversed target replaces only its own text and keeps both bookmarks");
        };
        check();
        Require(inserted == 2 && editor->Send(GetTargetStart) == 2 && editor->Send(GetTargetEnd) == 4,
                "a reversed target reports the inserted range in document order");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "a\rXY\nb" && !editor->Send(CanUndo) &&
                    editor->Send(MarkerLineFromHandle, middle) == 1 &&
                    editor->Send(MarkerLineFromHandle, following) == 2,
                "one Undo restores the original reversed target edit");
        TestEditor::RequireSelection(editor, 4, 2, "Undo restores the independent reversed selection");
        editor->Send(Redo);
        check();
        editor->Send(MarkerDeleteHandle, middle);
        editor->Send(MarkerDeleteHandle, following);
    }
    TestEditor::ResetStream(editor, "LXYR", 4, 4);
    editor->Send(SetTargetRange, 3, 1);
    editor->ReplaceTargetWithNativeBytes("AB", {{0, 2}});
    Require(TestEditor::Text(editor) == "LABR" && *editor->RawNativeBytes() == NativeByteRanges{{1, 3}},
            "native byte origins use the lower target endpoint");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "LXYR" && editor->RawNativeBytes()->empty(), "undo reversed native target");
    editor->Send(Redo);
    Require(*editor->RawNativeBytes() == NativeByteRanges{{1, 3}}, "redo reversed native target");
    TestEditor::ResetStream(editor, "X\nY\nZ", 5, 0);
    const auto marker = editor->Send(MarkerAdd, 1, 0);
    editor->Send(SetTargetRange, 5, 0);
    editor->ReplaceTargetPreservingLines("A\nB\nC", {});
    Require(TestEditor::Text(editor) == "A\nB\nC" && editor->Send(MarkerLineFromHandle, marker) == 1,
            "line-preserving replacement plans from the lower target endpoint");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "X\nY\nZ" && editor->Send(MarkerLineFromHandle, marker) == 1,
            "Undo retains the middle bookmark on a reversed multiline target");
    editor->Send(MarkerDeleteHandle, marker);
}

void CheckTrimmedReplacement(EditorControl* editor) {
    using enum Scintilla::Message;
    TestEditor::ResetStream(editor, "中!", 3, 3);
    editor->Send(TargetWholeDocument);
    Require(editor->Send(ReplaceTargetMinimal, 4, reinterpret_cast<intptr_t>("严!")) == 1 &&
                editor->Send(GetTargetStart) == 2 && editor->Send(GetTargetEnd) == 3,
            "minimal replacement keeps the byte count of a shared UTF-8 prefix");
    const auto checkCaret = [&] {
        Require(TestEditor::Text(editor) == "严!", "minimal replacement changes the requested Chinese character");
        TestEditor::RequireSelection(editor, 3, 3, "a trimmed target cannot strand the caret inside a character");
    };
    checkCaret();
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "中!" && !editor->Send(CanUndo), "undo a one-byte UTF-8 difference");
    editor->Send(Redo);
    checkCaret();
    TestEditor::ResetStream(editor, "a\rXY\nb", 4, 2);
    const auto marker = editor->Send(MarkerAdd, 1, 0);
    editor->Send(TargetWholeDocument);
    const auto inserted = editor->Send(ReplaceTargetMinimal, 5, reinterpret_cast<intptr_t>("a\rZ\nb"));
    Require(inserted == 1 && editor->Send(GetTargetStart) == 2 && editor->Send(GetTargetEnd) == 3,
            "the minimal target covers just the changed row body");
    const auto check = [&] {
        Require(TestEditor::Text(editor) == "a\rZ\nb" && editor->Send(MarkerLineFromHandle, marker) == 1,
                "trimming a common prefix and suffix retains the mixed row bookmark");
    };
    check();
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "a\rXY\nb" && !editor->Send(CanUndo) &&
                editor->Send(MarkerLineFromHandle, marker) == 1,
            "one Undo restores the original bookmarked body");
    editor->Send(Redo);
    check();
    editor->Send(MarkerDeleteHandle, marker);
}

void CheckMixedTargetReplacement(EditorControl* editor) {
    using enum Scintilla::Message;
    for (const auto command : {ReplaceTarget, ReplaceTargetMinimal, ReplaceSel}) {
        for (const std::string_view replacement : {"\nX", "X\r", "\nX\r", "\n", "\r", "\n\r", "\nA\nB\r"}) {
            TestEditor::ResetStream(editor, "a\rXY\nb", 4, 2);
            const auto middle = editor->Send(MarkerAdd, 1, 0);
            const auto following = editor->Send(MarkerAdd, 2, 0);
            const auto check = [&](std::string_view text, intptr_t last) {
                Require(TestEditor::Text(editor) == text && editor->Send(MarkerLineFromHandle, middle) == last - 1 &&
                            editor->Send(MarkerLineFromHandle, following) == last,
                        "joining either or both outer separators preserves the replaced row and following bookmark");
            };
            const auto expected = "a\r" + std::string(replacement) + "\nb";
            const auto last = replacement == "\nA\nB\r" ? 3 : 2;
            editor->Send(SetTargetRange, 2, 4);
            editor->Send(command, replacement.size(), reinterpret_cast<intptr_t>(replacement.data()));
            check(expected, last);
            editor->Send(Undo);
            check("a\rXY\nb", 2);
            Require(!editor->Send(CanUndo), "one Undo restores the entire mixed row");
            editor->Send(Redo);
            check(expected, last);
            editor->Send(MarkerDeleteHandle, middle);
            editor->Send(MarkerDeleteHandle, following);
        }
    }
    const auto flags = editor->Send(GetSearchFlags);
    editor->Send(SetSearchFlags, std::to_underlying(Scintilla::FindOption::RegExp | Scintilla::FindOption::Posix));
    for (const auto command : {ReplaceTarget, ReplaceTargetRE, ReplaceTargetMinimal}) {
        TestEditor::ResetStream(editor, "a\rXY\nb", 4, 2);
        const auto marker = editor->Send(MarkerAdd, 1, 0);
        editor->Send(TargetWholeDocument);
        Require(editor->Send(SearchInTarget, 6, reinterpret_cast<intptr_t>("(X)(Y)")) == 2,
                "find both captures on the mixed-ending row");
        const std::string_view text = command == ReplaceTargetRE ? R"(\2-\1)" : "Y-X";
        const auto inserted = editor->Send(command, text.size(), reinterpret_cast<intptr_t>(text.data()));
        Require(inserted == 3 && editor->Send(GetTargetStart) == 2 && editor->Send(GetTargetEnd) == 5 &&
                    TestEditor::Text(editor) == "a\rY-X\nb",
                "all target replacements report the expanded match and preserve both line endings");
        Require(editor->Send(MarkerLineFromHandle, marker) == 1,
                command == ReplaceTargetRE ? "regex replacement preserves the matched row marker"
                                           : "literal replacement preserves the matched row marker");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "a\rXY\nb" && !editor->Send(CanUndo) &&
                    editor->Send(MarkerLineFromHandle, marker) == 1,
                "one Undo restores both original captures and the marker");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == "a\rY-X\nb" && editor->Send(MarkerLineFromHandle, marker) == 1,
                "Redo preserves the marker on the replaced row");
        editor->Send(MarkerDeleteHandle, marker);

        TestEditor::ResetStream(editor, "a\r \nb", 5, 4);
        const auto blank = editor->Send(MarkerAdd, 1, 0);
        editor->Send(TargetWholeDocument);
        Require(editor->Send(SearchInTarget, 3, reinterpret_cast<intptr_t>("(a)")) == 0, "capture the first byte");
        editor->Send(SetTargetRange, 3, 3);
        editor->Send(SetTargetStartVirtualSpace, 1);
        editor->Send(SetTargetEndVirtualSpace, 1);
        const std::string_view insertion = command == ReplaceTargetRE ? R"(\1)" : "a";
        Require(editor->Send(command, insertion.size(), reinterpret_cast<intptr_t>(insertion.data())) == 1 &&
                    editor->Send(GetTargetStart) == 4 && editor->Send(GetTargetEnd) == 5,
                "the physical target follows the expanded indentation");
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "a\r  a\nb" && editor->Send(MarkerLineFromHandle, blank) == 1,
                    "virtual replacement retains the original row and bookmark");
            TestEditor::RequireSelection(editor, 7, 6, "the independent selection follows the original suffix");
        };
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "a\r \nb" && !editor->Send(CanUndo) &&
                    editor->Send(MarkerLineFromHandle, blank) == 1,
                "one Undo restores the original blank line and bookmark");
        editor->Send(Redo);
        check();
        editor->Send(MarkerDeleteHandle, blank);
    }
    TestEditor::ResetStream(editor, "a\rXZY\nb", 5, 2);
    editor->Send(SetTargetRange, 2, 5);
    Require(editor->Send(ReplaceTargetMinimal, 3, reinterpret_cast<intptr_t>("XZY")) == 0 && !editor->Send(CanUndo) &&
                editor->Send(GetTargetStart) == 5 && editor->Send(GetTargetEnd) == 5,
            "an identical minimal replacement leaves no undo step");
    editor->Send(SetTargetRange, 2, 5);
    Require(editor->Send(ReplaceTargetMinimal, 3, reinterpret_cast<intptr_t>("X-Y")) == 1 &&
                editor->Send(GetTargetStart) == 3 && editor->Send(GetTargetEnd) == 4 &&
                TestEditor::Text(editor) == "a\rX-Y\nb",
            "minimal replacement excludes the common prefix and suffix from its result");
    TestEditor::ResetStream(editor, "a\r\\t\nb", 4, 2);
    editor->Send(TargetWholeDocument);
    Require(editor->Send(SearchInTarget, 4, reinterpret_cast<intptr_t>("(..)")) == 2,
            "capture a literal backslash before a mixed line ending");
    Require(editor->Send(ReplaceTargetRE, 4, reinterpret_cast<intptr_t>(R"(\n\1)")) == 3 &&
                TestEditor::Text(editor) == "a\r\n\\t\nb",
            "a leading LF joins CR without expanding the captured backslash twice");
    editor->Send(SetSearchFlags, flags);
}

void CheckMixedRowReplacement(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto eol = editor->Send(GetEOLMode);
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    struct Replacement {
        const char* original;
        const char* replacement;
        const char* expected;
        intptr_t lastLine;
    };
    // Inserting lines at column zero moves the bookmark with the original
    // line. The mixed-ending case must behave like the plain LF control.
    constexpr std::array cases = {
        Replacement{"a\rXY\nb", "abc", "a\rabc\nb", 2},
        Replacement{"a\nXY\nb", "a\nc", "a\na\nc\nb", 3},
        Replacement{"a\rXY\nb", "a\nc", "a\ra\nc\nb", 3},
    };
    enum class Edit { PasteText, Replace, Swap };
    for (const auto command : {Edit::PasteText, Edit::Replace, Edit::Swap}) {
        for (const bool reverse : {false, true}) {
            for (const auto& [original, replacement, expected, last] : cases) {
                TestEditor::ResetStream(editor, original, reverse ? 4 : 2, reverse ? 2 : 4);
                const auto middle = editor->Send(MarkerAdd, 1, 0);
                const auto following = editor->Send(MarkerAdd, 2, 0);
                const auto check = [&](const char* text, intptr_t anchor, intptr_t caret, intptr_t lastLine) {
                    Require(TestEditor::Text(editor) == text, "replacement edits the text on the middle row");
                    TestEditor::RequireSelection(editor, anchor, caret, "replacement keeps the expected selection");
                    Require(editor->Send(MarkerLineFromHandle, middle) == lastLine - 1 &&
                                editor->Send(MarkerLineFromHandle, following) == lastLine,
                            command == Edit::Swap ? "Swap keeps bookmarks on their mixed-ending rows"
                                                  : "replacement keeps bookmarks on their mixed-ending rows");
                };
                if (command == Edit::Replace) {
                    editor->Send(ReplaceSel, 0, reinterpret_cast<intptr_t>(replacement));
                } else {
                    editor->Send(CopyText, 3, reinterpret_cast<intptr_t>(replacement));
                    if (command == Edit::Swap) {
                        editor->SwapClipboard();
                        Require(EditorClipboard::ReadPlainText(*editor) == "XY", "Swap publishes the original row");
                    } else {
                        editor->Send(Paste);
                    }
                }
                const int anchor = command == Edit::Swap && !reverse ? 2 : 5;
                const int caret = command == Edit::Swap && reverse ? 2 : 5;
                check(expected, anchor, caret, last);
                editor->Send(Undo);
                check(original, reverse ? 4 : 2, reverse ? 2 : 4, 2);
                Require(!editor->Send(CanUndo), "one Undo restores the selected row");
                editor->Send(Redo);
                check(expected, anchor, caret, last);
            }
        }
    }
    const auto checkBlock = [&](Edit command, bool lines) {
        const int anchor = lines ? 5 : 6;
        TestEditor::ResetStream(editor, "a\rX\nY\n\nb", anchor, 2, Scintilla::EndOfLine::Lf);
        if (lines) editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
        const auto blank = editor->Send(MarkerAdd, 3, 0);
        if (command == Edit::Replace) {
            editor->Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("Z\n"));
        } else {
            editor->Send(CopyText, 2, reinterpret_cast<intptr_t>("Z\n"));
            if (command == Edit::Swap) {
                editor->SwapClipboard();
                Require(EditorClipboard::ReadPlainText(*editor) == "X\nY\n", "Swap publishes the complete block");
            } else {
                editor->Send(Paste);
            }
        }
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "a\rZ\n\nb" && editor->Send(MarkerLineFromHandle, blank) == 2,
                    "the blank line after a replaced block keeps its bookmark");
            TestEditor::RequireSelection(editor, 4, command == Edit::Swap ? 2 : 4,
                                         "the replacement span includes the terminator");
        };
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "a\rX\nY\n\nb" && editor->Send(MarkerLineFromHandle, blank) == 3 &&
                    !editor->Send(CanUndo),
                "one Undo restores the original lines and the following bookmark");
        TestEditor::RequireSelection(editor, anchor, 2, "Undo restores the selected block");
        editor->Send(Redo);
        check();
    };
    for (const auto command : {Edit::PasteText, Edit::Replace, Edit::Swap}) {
        checkBlock(command, false);
        checkBlock(command, true);
    }
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    const auto paste = editor->Send(GetMultiPaste);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Once));
    for (const auto command : {Edit::PasteText, Edit::Replace, Edit::Swap}) {
        for (const int mainEnd : {3, 4, 5}) {
            TestEditor::ResetStream(editor, "za\rXY\nb", 0, 1, Scintilla::EndOfLine::Lf);
            if (mainEnd < 5) editor->Send(AddSelection, 5, mainEnd);
            editor->Send(AddSelection, mainEnd, 3);
            const auto marker = editor->Send(MarkerAdd, 1, 0);
            if (command == Edit::Replace) {
                editor->Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("Q"));
            } else {
                editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("Q"));
                if (command == Edit::Swap)
                    editor->SwapClipboard();
                else
                    editor->Send(Paste);
            }
            const auto check = [&] {
                Require(TestEditor::Text(editor) == "a\rQ\nb" && editor->Send(MarkerLineFromHandle, marker) == 1,
                        "replacing the main row preserves its bookmark after deleting an earlier range");
                Require(editor->Send(GetSelections) == 1 && editor->Send(GetSelectionEnd) == 3 &&
                            editor->Send(GetSelectionStart) == (command == Edit::Swap ? 2 : 3),
                        "the replacement follows the shifted insertion point");
            };
            check();
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "za\rXY\nb" && editor->Send(MarkerLineFromHandle, marker) == 1 &&
                        editor->Send(GetSelections) == (mainEnd == 5 ? 2 : 3) &&
                        editor->Send(GetCurrentPos) == mainEnd && !editor->Send(CanUndo),
                    "one Undo restores all ranges and the bookmark on the original row");
            editor->Send(Redo);
            check();
        }
    }
    editor->Send(SetMultiPaste, paste);
    editor->Send(SetAdditionalSelectionTyping, typing);
    editor->Send(SetMultipleSelection, multiple);
    editor->Send(SetEOLMode, eol);
}

void CheckLineRangeEnter(EditorControl* editor) {
    using enum Scintilla::Message;
    constexpr auto lines = std::to_underlying(Scintilla::SelectionMode::Lines);
    for (const bool extra : {false, true}) {
        TestEditor::ResetStream(editor, "a\n\nb", 2, 2);
        if (extra) {
            editor->Send(AddSelection, 4, 4);
            editor->Send(SetMainSelection, 0);
        }
        editor->Send(SetSelectionMode, lines);
        editor->Send(NewLine);
        const auto check = [&] {
            Require(editor->Send(GetLineCount) == (extra ? 5 : 4) &&
                        editor->Send(GetCurrentPos) == editor->Send(PositionFromLine, 2) &&
                        editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Stream) &&
                        !editor->Send(GetMoveExtendsSelection),
                    "Enter on a selected blank row leaves ordinary carets");
        };
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "a\n\nb" && !editor->Send(CanUndo) &&
                    editor->Send(GetSelectionMode) == lines && editor->Send(GetSelections) == (extra ? 2 : 1),
                "Undo restores the selected blank row before Enter");
        editor->Send(Redo);
        check();
        editor->Send(CharRight);
        Require(editor->Send(GetSelectionEmpty) && editor->Send(GetCurrentPos) == editor->Send(PositionFromLine, 3),
                "Right after Enter does not select the following line");
    }
    for (const bool whole : {false, true}) {
        constexpr auto original = "a\rX\nY\r\n\nb";
        TestEditor::ResetStream(editor, original, whole ? 5 : 7, 2);
        if (whole) editor->Send(SetSelectionMode, lines);
        const auto blank = editor->Send(MarkerAdd, 3, 0);
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "a\r\r\n\nb" && editor->Send(GetCurrentPos) == 4 &&
                        editor->Send(MarkerLineFromHandle, blank) == 2,
                    "Enter keeps the bookmark on the untouched blank row after the selected block");
        };
        editor->Send(NewLine);
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == original && !editor->Send(CanUndo) &&
                    editor->Send(MarkerLineFromHandle, blank) == 3 && editor->Send(GetAnchor) == (whole ? 5 : 7),
                "Undo restores the selected block and its following blank row");
        editor->Send(Redo);
        check();
    }
    for (const bool adjacent : {true, false}) {
        const auto before = adjacent ? "ab\nc\nd" : "a\rb\nc\rd\ne";
        TestEditor::ResetStream(editor, before, adjacent ? 0 : 2, 3);
        editor->Send(AddSelection, adjacent ? 3 : 6, adjacent ? 4 : 7);
        editor->Send(SetSelectionMode, lines);
        const auto marker = editor->Send(MarkerAdd, adjacent ? 2 : 3, 0);
        const auto check = [&] {
            Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                        editor->Send(GetSelectionNCaret, 0) == editor->Send(PositionFromLine, adjacent ? 1 : 2) &&
                        editor->Send(GetSelectionNCaret, 1) == editor->Send(PositionFromLine, adjacent ? 2 : 5) &&
                        editor->Send(GetLineCount) == (adjacent ? 4 : 7),
                    "Enter inserts a separate break for each retained range in line mode");
            Require(editor->Send(MarkerLineFromHandle, marker) == (adjacent ? 3 : 5),
                    "Enter keeps the bookmark on its original row after both insertions");
            Require(editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Stream) &&
                        !editor->Send(GetMoveExtendsSelection),
                    "Enter finishes the line selection before recording the new carets");
        };
        editor->Send(NewLine);
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetSelectionMode) == lines && !editor->Send(CanUndo) &&
                    editor->Send(MarkerLineFromHandle, marker) == (adjacent ? 2 : 3),
                "Undo restores the two line-mode ranges before Enter");
        editor->Send(Redo);
        check();
    }
}

void CheckSingleRowEnter(EditorControl* editor, Scintilla::EndOfLine mode) {
    using enum Scintilla::Message;
    const std::string eol = mode == Scintilla::EndOfLine::Lf ? "\n" : mode == Scintilla::EndOfLine::Cr ? "\r" : "\r\n";
    enum class Shape { Stream, Adjacent, Lines, Column, VirtualEnd };
    for (const auto shape : {Shape::Stream, Shape::Adjacent, Shape::Lines, Shape::Column, Shape::VirtualEnd}) {
        const bool adjacent = shape == Shape::Adjacent;
        for (const bool reverse : {false, true}) {
            const auto anchor = reverse ? 2 : 0;
            const auto caret = adjacent ? 1 : 2 - anchor;
            TestEditor::ResetStream(editor, "XY", anchor, caret, mode);
            if (adjacent) editor->Send(AddSelection, 2 - anchor, 1);
            if (shape == Shape::Lines)
                editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
            if (shape == Shape::Column) {
                editor->Send(SetRectangularSelectionAnchor, anchor);
                editor->Send(SetRectangularSelectionCaret, caret);
            }
            if (shape == Shape::VirtualEnd)
                editor->Send(reverse ? SetSelectionNAnchorVirtualSpace : SetSelectionNCaretVirtualSpace, 0, 3);
            const auto selectionMode = editor->Send(GetSelectionMode);
            const auto marker = editor->Send(MarkerAdd, 0, 0);
            const auto check = [&] {
                const int count = adjacent ? 2 : 1;
                Require(TestEditor::Text(editor) == (adjacent ? eol + eol : eol) &&
                            editor->Send(GetSelections) == count,
                        "Enter replaces each selected part of the only row with the document EOL");
                if (editor->Send(MarkerLineFromHandle, marker) != count)
                    std::println(stderr, "lost bookmark with shape={} eol={}", std::to_underlying(shape),
                                 std::to_underlying(mode));
                Require(editor->Send(MarkerLineFromHandle, marker) == count,
                        "Enter keeps the only row's bookmark on the last new line");
                for (int i = 0; i < count; ++i) {
                    const auto position = editor->Send(PositionFromLine, reverse ? count - i : i + 1);
                    Require(editor->Send(GetSelectionNAnchor, i) == position &&
                                editor->Send(GetSelectionNCaret, i) == position,
                            "each original range owns the caret after its own line break");
                }
            };
            editor->Send(NewLine);
            check();
            editor->Send(Undo);
            Require(
                TestEditor::Text(editor) == "XY" && !editor->Send(CanUndo) &&
                    editor->Send(GetSelectionMode) == selectionMode && editor->Send(GetSelectionNAnchor, 0) == anchor &&
                    editor->Send(GetSelectionNCaret, 0) == caret && editor->Send(GetSelections) == (adjacent ? 2 : 1) &&
                    editor->Send(MarkerLineFromHandle, marker) == 0,
                "Undo restores the selections and the only row's bookmark before Enter");
            editor->Send(Redo);
            check();
            editor->Send(MarkerDeleteHandle, marker);
        }
    }
}

void CheckMixedRowEnter(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto eol = editor->Send(GetEOLMode);
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    const bool indent = editor->AutoIndentEnabled();
    for (const bool autoIndent : {false, true}) {
        editor->SetAutoIndent(autoIndent);
        for (const auto mode : {Scintilla::EndOfLine::Lf, Scintilla::EndOfLine::Cr, Scintilla::EndOfLine::CrLf}) {
            editor->Send(SetEOLMode, std::to_underlying(mode));
            CheckSingleRowEnter(editor, mode);
            CheckLineRangeEnter(editor);
            for (const bool reverse : {false, true}) {
                TestEditor::ResetStream(editor, "a\rXY\nb", reverse ? 4 : 2, reverse ? 2 : 4);
                const auto middle = editor->Send(MarkerAdd, 1, 0);
                const auto last = editor->Send(MarkerAdd, 2, 0);
                const auto check = [&] {
                    Require(TestEditor::Text(editor) == "a\r\r\n\nb" && editor->Send(GetCurrentPos) == 4 &&
                                editor->Send(GetAnchor) == 4,
                            "Enter replaces the selected row without consuming either adjacent line ending");
                    Require(editor->Send(MarkerLineFromHandle, middle) == 2 &&
                                editor->Send(MarkerLineFromHandle, last) == 3,
                            "Enter keeps the replaced row's bookmark on the new caret line");
                };
                editor->Send(NewLine);
                check();
                editor->Send(Undo);
                Require(TestEditor::Text(editor) == "a\rXY\nb" && !editor->Send(CanUndo) &&
                            editor->Send(GetAnchor) == (reverse ? 4 : 2) &&
                            editor->Send(GetCurrentPos) == (reverse ? 2 : 4) &&
                            editor->Send(MarkerLineFromHandle, middle) == 1 &&
                            editor->Send(MarkerLineFromHandle, last) == 2,
                        "one Undo restores the directed row and both bookmarks before Enter");
                editor->Send(Redo);
                check();
                constexpr auto original = "a\rb\nc\rd\ne";
                TestEditor::ResetStream(editor, original, reverse ? 7 : 2, reverse ? 6 : 3);
                editor->Send(AddSelection, reverse ? 2 : 7, reverse ? 3 : 6);
                const auto firstRow = editor->Send(MarkerAdd, 1, 0);
                const auto thirdRow = editor->Send(MarkerAdd, 3, 0);
                const auto checkMultiple = [&] {
                    Require(TestEditor::Text(editor) == "a\r\r\n\nc\r\r\n\ne" && editor->Send(GetSelections) == 2 &&
                                editor->Send(GetSelectionNCaret, 0) == (reverse ? 9 : 4) &&
                                editor->Send(GetSelectionNCaret, 1) == (reverse ? 4 : 9),
                            "Enter keeps each caret on its own replacement line");
                    Require(editor->Send(MarkerLineFromHandle, firstRow) == 2 &&
                                editor->Send(MarkerLineFromHandle, thirdRow) == 5,
                            "multi-selection Enter retains both bookmarks on their respective caret lines");
                };
                editor->Send(NewLine);
                checkMultiple();
                editor->Send(Undo);
                Require(TestEditor::Text(editor) == original && !editor->Send(CanUndo) &&
                            editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                            editor->Send(MarkerLineFromHandle, firstRow) == 1 &&
                            editor->Send(MarkerLineFromHandle, thirdRow) == 3,
                        "Undo restores both marked rows before multi-selection Enter");
                editor->Send(Redo);
                checkMultiple();
                TestEditor::ResetStream(editor, "a\rXY\nb", reverse ? 4 : 2, 3);
                editor->Send(AddSelection, reverse ? 2 : 4, 3);
                const auto joint = editor->Send(MarkerAdd, 1, 0);
                const auto following = editor->Send(MarkerAdd, 2, 0);
                const auto checkAdjacent = [&] {
                    Require(editor->Send(GetLineCount) == 5 && editor->Send(GetSelections) == 2 &&
                                editor->Send(GetSelectionNCaret, reverse) == editor->Send(PositionFromLine, 2) &&
                                editor->Send(GetSelectionNCaret, !reverse) == editor->Send(PositionFromLine, 3),
                            "adjacent replacements each insert a complete line break on a mixed-ending row");
                    Require(editor->Send(MarkerLineFromHandle, joint) == 3 &&
                                editor->Send(MarkerLineFromHandle, following) == 4,
                            "Enter retains the jointly replaced row's marker on the last new line");
                };
                editor->Send(NewLine);
                checkAdjacent();
                editor->Send(Undo);
                Require(TestEditor::Text(editor) == "a\rXY\nb" && !editor->Send(CanUndo) &&
                            editor->Send(MarkerLineFromHandle, joint) == 1 &&
                            editor->Send(MarkerLineFromHandle, following) == 2,
                        "one Undo restores the jointly replaced row and its markers");
                editor->Send(Redo);
                checkAdjacent();
            }
        }
    }
    editor->SetAutoIndent(true);
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    TestEditor::ResetStream(editor, "  x\rb\nc", 3, 3);
    editor->Send(AddSelection, 5, 4);
    const auto marker = editor->Send(MarkerAdd, 1, 0);
    const auto checkIndented = [&] {
        Require(TestEditor::Text(editor) == "  x\n  \r\r\n\nc" && editor->Send(GetSelectionNCaret, 0) == 6 &&
                    editor->Send(GetSelectionNCaret, 1) == 9 && editor->Send(MarkerLineFromHandle, marker) == 3,
                "indenting an earlier caret shifts the temporary separator on a later row");
    };
    editor->Send(NewLine);
    checkIndented();
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "  x\rb\nc" && !editor->Send(CanUndo) &&
                editor->Send(MarkerLineFromHandle, marker) == 1,
            "one Undo removes the indentation and restores the marked row");
    editor->Send(Redo);
    checkIndented();
    editor->Send(SetAdditionalSelectionTyping, typing);
    editor->Send(SetMultipleSelection, multiple);
    editor->Send(SetEOLMode, eol);
    editor->SetAutoIndent(indent);
}

void CheckRectangleAtEnd(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto mode = editor->Send(GetEOLMode);
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    for (const bool direct : {true, false}) {
        if (!direct) {
            TestEditor::ResetStream(editor, "X\n\nZ", 0, 0);
            editor->Send(SetRectangularSelectionAnchor, 0);
            editor->Send(SetRectangularSelectionCaret, 4);
            editor->Send(Copy);
        }
        TestEditor::ResetStream(editor, "a\r", 0, 0);
        if (direct)
            editor->Send(ReplaceRectangular, 4, reinterpret_cast<intptr_t>("X\n\nZ"));
        else
            editor->Send(Paste);
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "Xa\r\r\nZ" && editor->Send(GetLineCount) == 3 &&
                        editor->Send(GetCurrentPos) == 0,
                    "extending a rectangle beyond a final CR retains its blank middle row");
        };
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "a\r" && !editor->Send(CanUndo),
                "the appended row belongs to the rectangle's undo step");
        editor->Send(Redo);
        check();
    }
    editor->Send(SetEOLMode, mode);
}

void CheckOrderedCarets(EditorControl* editor) {
    using enum Scintilla::Message;
    using Clock = std::chrono::steady_clock;
    constexpr intptr_t count = 12000;
    const std::string text(count, 'a');
    TestEditor::ResetStream(editor, text.c_str(), 0, 0);
    editor->Occurrences().FindAll("a", Scintilla::FindOption::MatchCase, false, false, true);
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    while (editor->Occurrences().Pending() && Clock::now() < deadline) {
        wxYield();
        wxMilliSleep(1);
    }
    Require(editor->Send(GetSelections) == count, "prepare ordered selections for the line edit");
    for (intptr_t i = 0; i < count; ++i)
        editor->Send(SetSelectionNCaret, i, i);
    editor->Send(SetMainSelection, 1);
    const auto begin = Clock::now();
    editor->StripFirstCharacter();
    std::println(stderr, "stripping with {} carets took {} ms", count,
                 std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - begin).count());
    const auto check = [&] {
        Require(editor->Send(GetLength) == count - 1 && editor->Send(GetSelections) == count - 1 &&
                    editor->Send(GetMainSelection) == 0,
                "the main caret merges into the first caret");
        for (intptr_t i = 0; i < count - 1; ++i)
            Require(editor->Send(GetSelectionNAnchor, i) == i && editor->Send(GetSelectionNCaret, i) == i,
                    "later carets retain their document order");
    };
    check();
    editor->Send(Undo);
    Require(editor->Send(GetSelections) == count && editor->Send(GetMainSelection) == 1 &&
                TestEditor::Text(editor) == text && !editor->Send(CanUndo),
            "undo restores the two neighboring carets and the original main index");
    editor->Send(Redo);
    check();
    editor->Send(Undo);
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    editor->Send(SetAdditionalSelectionTyping, 1);
    editor->Send(SetMainSelection, count - 1);
    const auto deletion = Clock::now();
    editor->Send(DelLineRight);
    std::println(stderr, "deleting to line end with {} carets took {} ms", count,
                 std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - deletion).count());
    Require(!editor->Send(GetLength) && editor->Send(GetSelections) == 1 && !editor->Send(GetCurrentPos),
            "overlapping deletions merge every caret into the first one");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == text && editor->Send(GetSelections) == count &&
                editor->Send(GetMainSelection) == count - 1 && !editor->Send(CanUndo),
            "undo restores the last main caret and all preceding positions");
    editor->Send(Redo);
    Require(!editor->Send(GetLength) && editor->Send(GetSelections) == 1, "redo retains one caret");
    editor->Send(Undo);
    for (intptr_t i = 0; i < count; ++i) {
        const auto position = count - 1 - i;
        editor->Send(SetSelectionNAnchor, i, position);
        editor->Send(SetSelectionNCaret, i, position);
    }
    editor->Send(SetMainSelection, count - 1);
    const auto descending = Clock::now();
    editor->StripFirstCharacter();
    std::println(stderr, "stripping with {} descending carets took {} ms", count,
                 std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - descending).count());
    const auto checkDescending = [&] {
        Require(editor->Send(GetSelections) == count - 1 && editor->Send(GetMainSelection) == count - 2,
                "the last main caret merges with its descending neighbor");
        for (intptr_t i = 0; i < count - 1; ++i)
            Require(editor->Send(GetSelectionNCaret, i) == count - 2 - i &&
                        editor->Send(GetSelectionNAnchor, i) == count - 2 - i,
                    "merging descending carets preserves their creation order");
    };
    checkDescending();
    editor->Send(Undo);
    Require(editor->Send(GetSelections) == count && editor->Send(GetMainSelection) == count - 1 &&
                editor->Send(GetCurrentPos) == 0 && !editor->Send(CanUndo),
            "Undo restores the descending carets and main index");
    editor->Send(Redo);
    checkDescending();
    editor->Send(Undo);
    // Insert a reverse text selection between the two carets that will meet.
    editor->Send(SetSelectionNAnchor, count - 3, 1);
    editor->Send(SetSelectionNCaret, count - 3, 1);
    editor->Send(SetSelectionNAnchor, count - 2, count);
    editor->Send(SetSelectionNCaret, count - 2, count - 1);
    const auto mixed = Clock::now();
    editor->StripFirstCharacter();
    std::println(stderr, "stripping with {} mixed ranges took {} ms", count,
                 std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - mixed).count());
    const auto checkMixed = [&] {
        Require(editor->Send(GetSelections) == count - 1 && editor->Send(GetMainSelection) == count - 3 &&
                    editor->Send(GetCurrentPos) == 0 && editor->Send(GetSelectionNAnchor, count - 2) == count - 1 &&
                    editor->Send(GetSelectionNCaret, count - 2) == count - 2,
                "the two carets merge across a retained reverse selection");
    };
    checkMixed();
    editor->Send(Undo);
    Require(editor->Send(GetSelections) == count && editor->Send(GetMainSelection) == count - 1 &&
                editor->Send(GetSelectionNAnchor, count - 2) == count && !editor->Send(CanUndo),
            "Undo restores all mixed ranges and the last main caret");
    editor->Send(Redo);
    checkMixed();
    editor->Send(Undo);
    // Alternate between the two ends of the line, leaving the first
    // and third carets on opposite sides of the removed character.
    const auto positionAt = [](intptr_t i) { return i % 2 ? count - 1 - i / 2 : i / 2; };
    for (intptr_t i = 0; i < count; ++i) {
        editor->Send(SetSelectionNAnchor, i, positionAt(i));
        editor->Send(SetSelectionNCaret, i, positionAt(i));
    }
    editor->Send(SetMainSelection, 2);
    const auto interleaved = Clock::now();
    editor->StripFirstCharacter();
    std::println(stderr, "stripping with {} interleaved carets took {} ms", count,
                 std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - interleaved).count());
    const auto checkInterleaved = [&] {
        Require(editor->Send(GetSelections) == count - 1 && !editor->Send(GetMainSelection),
                "the interleaved main caret transfers to the earliest matching caret");
        for (intptr_t i = 0; i < count - 1; ++i) {
            const auto expected = i ? positionAt(i < 2 ? i : i + 1) - 1 : 0;
            Require(editor->Send(GetSelectionNAnchor, i) == expected && editor->Send(GetSelectionNCaret, i) == expected,
                    "the surviving carets keep their interleaved order");
        }
    };
    checkInterleaved();
    editor->Send(Undo);
    Require(editor->Send(GetSelections) == count && editor->Send(GetMainSelection) == 2 && !editor->Send(CanUndo),
            "Undo restores the interleaved main caret");
    editor->Send(Redo);
    checkInterleaved();
    editor->Send(SetAdditionalSelectionTyping, typing);
    editor->Send(ClearSelections);
}

void CheckDirectEdits(EditorControl* editor) {
    using enum Scintilla::Message;
    struct Edit {
        Scintilla::Message message;
        const char* after;
        intptr_t anchor;
        intptr_t caret;
    };
    for (const auto& [message, after, anchor, caret] :
         {Edit{InsertText, "Xabcde", 3, 3}, Edit{AppendText, "abcdeX", 4, 2}, Edit{DeleteRange, "bcde", 3, 1}}) {
        for (const bool grouped : {false, true}) {
            TestEditor::ResetStream(editor, "abcde", 4, 2);
            if (grouped) editor->Send(BeginUndoAction);
            if (message == DeleteRange)
                editor->Send(DeleteRange, 0, 1);
            else
                editor->Send(message, message == AppendText ? 1 : 0, reinterpret_cast<intptr_t>("X"));
            TestEditor::RequireSelection(editor, anchor, caret, "the direct edit updates the original selection");
            if (grouped) {
                editor->Send(SetSel, 1, 2);
                editor->Send(EndUndoAction);
            }
            editor->Send(SetSel, 0, 0);
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "abcde" && !editor->Send(CanUndo), "Undo restores the original bytes");
            TestEditor::RequireSelection(editor, 4, 2, "Undo restores the directed range before a direct edit");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == after, "Redo restores the direct edit");
            TestEditor::RequireSelection(editor, grouped ? 1 : anchor, grouped ? 2 : caret,
                                         "Redo uses the completed message or outer group's selection");
        }
    }
}

void CheckGroupedEdits(EditorControl* editor) {
    using enum Scintilla::Message;
    for (bool first : {true, false}) {
        TestEditor::ResetStream(editor, "abc\ndef", 7, 0);
        if (first)
            editor->StripFirstCharacter();
        else
            editor->StripLastCharacter();
        TestEditor::RequireSelection(editor, 5, 0, "stripping keeps a reverse selection");
        editor->Send(SetSel, 1, 1);
        editor->Send(Undo);
        TestEditor::RequireSelection(editor, 7, 0, "Undo restores the original range");
        editor->Send(Redo);
        TestEditor::RequireSelection(editor, 5, 0, "Redo restores the range before navigation");
    }
}

class UndoSelectionFixture {
public:
    bool Start() {
        auto* frame = std::make_unique<EditorFrame>(&settings_).release();
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool ready) {
            try {
                Require(ready, "the owned editor is natively presented");
                CheckGroupedEdits(frame->Editor());
                CheckDirectEdits(frame->Editor());
                CheckLineCarets(frame->Editor());
                CheckLineSelectionEdges(frame->Editor());
                CheckDisappearingSelectedRow(frame->Editor());
                CheckSelectedBlanks(frame->Editor());
                CheckCollapsedCarets(frame->Editor());
                CheckJoinedCarets(frame->Editor());
                CheckSplitCaretDeletion(frame->Editor());
                CheckFilteredStreamDeletion(frame->Editor());
                CheckFilteredColumnDeletion(frame->Editor());
                CheckProtectedColumnDeletion(frame->Editor());
                CheckSplitColumnDeletion(frame->Editor());
                CheckSecondaryLineCharacters(frame->Editor());
                CheckColumnLineDeletion(frame->Editor());
                CheckPartialColumnText(frame->Editor());
                CheckOverlappingClipboard(frame->Editor());
                CheckLineEditsWithCarets(frame->Editor());
                CheckPartialColumnReplacement(frame->Editor());
                CheckPartialColumnTransform(frame->Editor());
                CheckStaleReplacement(frame->Editor());
                CheckReversedTargetReplacement(frame->Editor());
                CheckTrimmedReplacement(frame->Editor());
                CheckSingleRowReplacement(frame->Editor());
                CheckSingleRowExpansion(frame->Editor());
                CheckMixedTargetReplacement(frame->Editor());
                CheckMixedRowReplacement(frame->Editor());
                CheckMixedRowEnter(frame->Editor());
                CheckRectangleAtEnd(frame->Editor());
                CheckOrderedCarets(frame->Editor());
                for (const auto& sample : samples)
                    for (const bool grouped : {false, true})
                        CheckCommand(frame, sample, grouped);
                std::puts("PASS: command-boundary redo selections survive navigation without a UI update");
                result_ = 0;
            } catch (const std::exception& error) {
                std::fprintf(stderr, "FAIL: %s\n", error.what());
            }
            frame->Editor()->Send(Scintilla::Message::SetSavePoint);
            frame->Destroy();
            wxTheApp->ExitMainLoop();
        });
        return true;
    }
    int Run() const {
        wxTheApp->OnRun();
        return result_;
    }

private:
    SettingsStore settings_;
    int result_ = 1;
};
} // namespace
WXNOTEPAD_NATIVE_FIXTURE(UndoSelectionFixture)
