#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include <array>
#include "native_key_helpers.h"
#include "protected_style.h"
#include "file_helpers.h"
#include "settings/settings_store.h"
#include <wx/app.h>
#include <wx/menu.h>
#include <wx/ffile.h>
#include "steady_stopwatch.h"
#include <wx/modalhook.h>
#include <cstdio>
#include <print>
#include <memory>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void Join(EditorFrame* frame, bool paragraphs) {
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", paragraphs ? "Join Paragraphs" : "Join Lines");
    Require(id != wxNOT_FOUND, "native Edit menu exposes the original join command");
    NativeSearch::Command(frame, id);
}
void Set(EditorControl* editor, const char* text, intptr_t anchor, intptr_t caret,
         Scintilla::EndOfLine mode = Scintilla::EndOfLine::Lf) {
    TestEditor::ResetStream(editor, text, anchor, caret, mode);
}
void Range(EditorControl* editor, intptr_t anchor, intptr_t caret) {
    TestEditor::RequireSelection(editor, anchor, caret, "original selection endpoints and direction");
}
void Fixtures(EditorFrame* frame) {
    // Literal expectations from pinned Editor::LinesJoin / EditJoinLinesEx.
    struct Fixture {
        bool paragraphs;
        const char* before;
        intptr_t anchor;
        intptr_t caret;
        const char* after;
        intptr_t afterAnchor;
        intptr_t afterCaret;
        bool modified = true;
        Scintilla::EndOfLine mode = Scintilla::EndOfLine::Lf;
    };
    const std::array<Fixture, 25> fixtures = {{
        // The normalized leading break must stay distinct from the preceding CR.
        {true, "a\r\r\n\r\nB", 7, 2, "a\r\r\nB", 5, 2},
        {true, "A\n中Z", 3, 0, "A 中Z", 5, 0},
        {false, "a\r\n  b\nc", 1, 8, "a   b c", 2, 7},
        {false, "ab\ncd\nef", 1, 4, "ab cd\nef", 1, 4},
        {false, "ab\ncd\nef", 4, 1, "ab cd\nef", 4, 1},
        {false, "ab\ncd", 0, 3, "ab cd", 0, 2},
        {false, "a \nb\t\nc", 0, 7, "a b\t c", 0, 6},
        {false, "a\t\nb", 0, 4, "a\t b", 0, 4},
        {false, "a\n", 0, 2, "a ", 0, 1},
        {false, "abc", 1, 3, "abc", 1, 3, false},
        {false, "A\nB", 1, 1, "A\nB", 1, 1, false},
        {false, "中\r\n😀\r尾\n", 0, 14, "中 😀 尾 ", 0, 12},
        {true, "  A\nB\nTAIL", 2, 5, "  A B\nTAIL", 0, 5},
        {true, "  A\nB\nTAIL", 5, 2, "  A B\nTAIL", 5, 0},
        {true, "A\nB\nC", 0, 4, "A BC", 0, 3},
        {true, "A\n", 0, 2, "A\n", 0, 2, false},
        {true, "A\r\n", 0, 3, "A\r\n", 0, 3, false},
        {true, "A\n\n", 0, 3, "A", 0, 1},
        {true, "A\n\nB", 4, 0, "A\n\nB", 4, 0},
        {true, "\n\nA", 0, 3, "\nA", 0, 2},
        {true, "A\n \nB", 0, 5, "A   B", 0, 5},
        {true, "中\r\n😀\n\n尾", 0, 14, "中 😀\r\n\r\n尾", 0, 15, true, Scintilla::EndOfLine::CrLf},
        {true, "A\n\nB\r\nC", 0, 7, "A\r\rB C", 0, 6, true, Scintilla::EndOfLine::Cr},
        {true, "A\nB", 0, 3, "A B", 0, 3},
        {true, "A\nB", 1, 1, "A\nB", 1, 1, false},
    }};
    auto* editor = frame->Editor();
    for (const auto& fixture : fixtures) {
        using enum Scintilla::Message;
        Set(editor, fixture.before, fixture.anchor, fixture.caret, fixture.mode);
        if (fixture.anchor == fixture.caret) {
            if (fixture.paragraphs)
                Require(editor->JoinParagraphs(), "empty paragraph command is supported");
            else
                editor->JoinLines();
        } else {
            Join(frame, fixture.paragraphs);
        }
        if (TestEditor::Text(editor) != fixture.after)
            std::println(stderr, "join paragraphs={:d} before=<{}> actual=<{}> expected=<{}>", fixture.paragraphs,
                         fixture.before, TestEditor::Text(editor).c_str(), fixture.after);
        Require(TestEditor::Text(editor) == fixture.after, "original literal join bytes");
        Range(editor, fixture.afterAnchor, fixture.afterCaret);
        Require(editor->Send(GetEOLMode) == static_cast<intptr_t>(std::to_underlying(fixture.mode)),
                "join retains EOL mode");
        Require(!!editor->Send(CanUndo) == fixture.modified && !!editor->Send(GetModify) == fixture.modified,
                "original unchanged-result history and save point");
        if (fixture.modified) {
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == fixture.before && !editor->Send(CanUndo) && !editor->Send(GetModify),
                    "one Undo restores bytes and save point");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == fixture.after && !editor->Send(CanRedo) && editor->Send(GetModify),
                    "one Redo restores whole join");
        }
    }
    std::puts(
        "PASS: partial/reversed/end-at-line-start selections, mixed EOLs, Unicode, paragraph runs, trailing EOLs, "
        "unterminated lines, unchanged and identical-replacement history, one-step Undo/Redo");
}
void NativeKey(EditorFrame* frame, bool shift, bool alt = false) {
    auto* editor = frame->Editor();
#ifdef __WXMSW__
    const bool handled = NativeSearch::WindowsShortcut(
        editor, 'J', {{VK_CONTROL, 0x80}, {VK_SHIFT, shift ? 0x80 : 0}, {VK_MENU, alt ? 0x80 : 0}});
    Require(handled || alt, "native original Ctrl+J shortcut is handled");
#else
    wxString focusFile;
    Require(wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &focusFile), "native keys use private display helper");
    NativeKeys::FocusEditor(frame, "wxnotepad", focusFile);
    bool received = false;
    wxEvtHandler observer;
    observer.Bind(wxEVT_KEY_UP, [&received](wxKeyEvent& event) {
        if (event.GetKeyCode() == 'J') received = true;
        event.Skip();
    });
    editor->PushEventHandler(&observer);
    {
        wxFFile request(focusFile, "wb");
        request.Write(wxString("key:ctrl+") + (shift ? "shift+" : "") + (alt ? "alt+" : "") + "j");
    }
    TestClock::StopWatch wait;
    while (!received && wait.Time() < 3000) {
        wxYield();
        wxMilliSleep(10);
    }
    editor->PopEventHandler(false);
    Require(received, "native private-display J release reaches editor");
#endif
    wxYield();
}
void Shortcuts(EditorFrame* frame) {
    auto* editor = frame->Editor();
    Set(editor, "A\n\nB", 0, 4);
    NativeKey(frame, false);
    Require(TestEditor::Text(editor) == "A B", "native Ctrl+J invokes core join");
    Set(editor, "A\n\nB", 0, 4);
    NativeKey(frame, true);
    Require(TestEditor::Text(editor) == "A\n\nB" && editor->Send(Message::GetModify),
            "native Ctrl+Shift+J invokes paragraph join identical-byte replacement");
    for (bool shift : {false, true}) {
        Set(editor, "A\n\nB", 0, 4);
        NativeKey(frame, shift, true);
        Require(TestEditor::Text(editor) == "A\n\nB" && !editor->Send(Message::CanUndo),
                "additional Alt modifier does not route either join command");
    }
    std::puts("PASS: native Ctrl+J, Ctrl+Shift+J and exact extra-modifier routing");
}
class RectangleFeedback final : public wxModalDialogHook {
public:
    RectangleFeedback() { Register(); }
    int Enter(wxDialog*) override {
        ++count;
        return wxID_OK;
    }
    int count = 0;
};
void PendingRedo(EditorControl* editor) {
    using enum Scintilla::Message;
    editor->Send(AddText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
    Require(!editor->Send(CanUndo) && editor->Send(CanRedo) && !editor->Send(GetModify),
            "fixture has pending redo at original save point");
}
void JoinEmptyRows(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    for (const char preceding : {'\n', '\r'}) {
        const std::string prefix{'p', preceding};
        const auto before = prefix + "\r\n\nq";
        for (const auto& [anchor, caret] : {std::pair{2, 4}, {4, 2}, {2, 3}, {4, 3}, {2, 5}}) {
            const bool joinBoth = caret == 5;
            Set(editor, before.c_str(), anchor, caret);
            const auto empty = editor->Send(MarkerAdd, 1, 1);
            const auto tail = editor->Send(MarkerAdd, 3, 1);
            const auto check = [&] {
                Require(TestEditor::Text(editor) == prefix + (joinBoth ? " q" : " \nq"),
                        "join inserts one space at the selected empty row");
                const auto position = joinBoth ? 3 : 2;
                Range(editor, position, position);
                Require(editor->Send(MarkerLineFromHandle, empty) == 1 &&
                            editor->Send(MarkerLineFromHandle, tail) == (joinBoth ? 1 : 2),
                        "joining empty rows keeps bookmarks off the preceding row");
            };
            Join(frame, false);
            check();
            Require(editor->Send(GetTargetStart) == 2 && editor->Send(GetTargetEnd) == 3,
                    "joined target includes the new space");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) &&
                        editor->Send(MarkerLineFromHandle, empty) == 1,
                    "Undo restores all three separators and the empty row bookmark");
            Range(editor, anchor, caret);
            editor->Send(Redo);
            check();
            editor->Send(MarkerDeleteHandle, empty);
            editor->Send(MarkerDeleteHandle, tail);
        }
        TestEditor::ProtectedStyle style(editor);
        Set(editor, before.c_str(), 2, 5);
        style.Protect(4);
        editor->JoinLines();
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo),
                "a protected later break prevents the entire join");
    }
}
void ParagraphBookmarks(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    struct Fixture {
        const char* before;
        const char* after;
    };
    const Fixture leadingBreaks[] = {
        {"p\n\nq", "p\n q"},    {"p\r\r\nq", "p\r q"}, {"p\n\rq\nr", "p\n q r"},
        {"p\n\n\nq", "p\n\nq"}, {"p\n\n\n", "p\n"},    {"p\r\r\n\nq", "p\r\r\nq"},
    };
    for (const bool backwards : {false, true}) {
        for (const auto& [before, after] : leadingBreaks) {
            const auto end = static_cast<intptr_t>(std::string_view(before).size());
            Set(editor, before, backwards ? end : 2, backwards ? 2 : end);
            const auto blank = editor->Send(MarkerAdd, 1, 0);
            const auto check = [&] {
                Require(TestEditor::Text(editor) == after && editor->Send(MarkerLineFromHandle, blank) == 1,
                        "joining from an empty row keeps its bookmark on the resulting row");
            };
            Join(frame, true);
            check();
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) &&
                        editor->Send(MarkerLineFromHandle, blank) == 1,
                    "Undo keeps the bookmark on the empty first row of a paragraph selection");
            Range(editor, backwards ? end : 2, backwards ? 2 : end);
            editor->Send(Redo);
            check();
            editor->Send(MarkerDeleteHandle, blank);
        }
    }
    for (const bool normalized : {false, true}) {
        const auto before = normalized ? "A\n\nB\n\nC" : "A\n\nB\nD\n\nC";
        const auto after = normalized ? "A\n\nB\n\nC" : "A\n\nB D\n\nC";
        const auto length = normalized ? 7 : 9;
        Set(editor, before, length, 0);
        const auto middle = editor->Send(MarkerAdd, 2, 0);
        const auto last = editor->Send(MarkerAdd, normalized ? 4 : 5, 0);
        const auto check = [&] {
            Require(TestEditor::Text(editor) == after && editor->Send(GetModify),
                    "joining paragraphs records the original normalized result");
            Require(editor->Send(MarkerLineFromHandle, middle) == 2 && editor->Send(MarkerLineFromHandle, last) == 4,
                    "joining paragraphs retains bookmarks across normalized breaks");
        };
        Join(frame, true);
        check();
        Range(editor, length, 0);
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) && !editor->Send(GetModify) &&
                    editor->Send(MarkerLineFromHandle, middle) == 2 &&
                    editor->Send(MarkerLineFromHandle, last) == (normalized ? 4 : 5),
                "one Undo restores paragraph bookmarks and the save point");
        Range(editor, length, 0);
        editor->Send(Redo);
        check();
        editor->Send(MarkerDeleteHandle, middle);
        editor->Send(MarkerDeleteHandle, last);
    }
    for (const auto mode : {Scintilla::EndOfLine::Lf, Scintilla::EndOfLine::Cr, Scintilla::EndOfLine::CrLf}) {
        const std::string eol = mode == Scintilla::EndOfLine::Lf   ? "\n"
                                : mode == Scintilla::EndOfLine::Cr ? "\r"
                                                                   : "\r\n";
        for (const auto* separators : {"\n\n\n", "\r\n\n", "\r\r\n\n", "\n\r", "\r\r"}) {
            const auto before = "A" + std::string(separators) + "B\nC";
            const auto after = "A" + eol + eol + "B C";
            Set(editor, before.c_str(), 0, before.size(), mode);
            const auto row = editor->Send(GetLineCount) - 2;
            const auto blank = editor->Send(MarkerAdd, 1, 0);
            const auto paragraph = editor->Send(MarkerAdd, row, 0);
            const auto check = [&] {
                Require(TestEditor::Text(editor) == after && editor->Send(MarkerLineFromHandle, blank) == 1 &&
                            editor->Send(MarkerLineFromHandle, paragraph) == 2,
                        "normalizing a paragraph separator retains the blank row and following paragraph bookmarks");
            };
            Join(frame, true);
            check();
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) &&
                        editor->Send(MarkerLineFromHandle, blank) == 1 &&
                        editor->Send(MarkerLineFromHandle, paragraph) == row,
                    "Undo restores the original paragraph break and bookmarks");
            editor->Send(Redo);
            check();
            editor->Send(MarkerDeleteHandle, blank);
            editor->Send(MarkerDeleteHandle, paragraph);
        }
    }
}
void ParagraphSelectionEnd(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    for (const bool backwards : {false, true}) {
        for (const auto* breaks : {"\r\n\n", "\r\n\r\n", "\r\r\n"}) {
            for (const bool blank : {true, false}) {
                const std::string prefix = "p\r";
                const std::string suffix = blank ? "\nq" : "q";
                const auto before = prefix + breaks + suffix;
                const auto after = prefix + (blank ? "\n" : "") + suffix;
                const auto end = static_cast<intptr_t>(before.size() - suffix.size());
                Set(editor, before.c_str(), backwards ? end : 2, backwards ? 2 : end);
                const auto outside = editor->Send(MarkerAdd, 3, 0);
                const auto check = [&] {
                    Require(TestEditor::Text(editor) == after,
                            "joining selected breaks preserves the first unselected row");
                    Require(editor->Send(MarkerLineFromHandle, outside) == 1,
                            "the bookmark follows the first unselected row");
                    Range(editor, blank ? 3 : 2, blank ? 3 : 2);
                };
                editor->JoinParagraphs();
                check();
                editor->Send(Undo);
                Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) &&
                            editor->Send(MarkerLineFromHandle, outside) == 3,
                        "Undo restores the bookmark on the first unselected row");
                Range(editor, backwards ? end : 2, backwards ? 2 : end);
                editor->Send(Redo);
                check();
                editor->Send(MarkerDeleteHandle, outside);
            }
        }
    }
}
void JoinBoundaries(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    for (const bool reverse : {false, true}) {
        Set(editor, "中a\nb文", reverse ? 7 : 1, reverse ? 1 : 7);
        editor->JoinLines();
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "中a b文", "join only the selected break");
            TestEditor::RequireSelection(editor, reverse ? 6 : 3, reverse ? 3 : 6,
                                         "joined selection excludes partial UTF-8 characters");
        };
        check();
        editor->Send(Undo);
        Range(editor, reverse ? 7 : 1, reverse ? 1 : 7);
        editor->Send(Redo);
        check();
        editor->Send(Clear);
        Require(TestEditor::Text(editor) == "中文", "Delete after Join preserves both boundary characters");
    }
    Set(editor, "ABC\nDEF", 0, 0);
    editor->Send(TargetWholeDocument);
    editor->Send(DeleteRange, 3, 4);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    editor->Send(LinesJoin);
    Require(TestEditor::Text(editor) == "ABC" && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "a target left beyond EOF by deletion cannot append a spurious space");
    Set(editor, "A\r\nB\nC", 0, 0);
    editor->Send(TargetWholeDocument);
    editor->Send(DeleteRange, 4, 2);
    editor->Send(EmptyUndoBuffer);
    editor->Send(LinesJoin);
    Require(TestEditor::Text(editor) == "A B" && editor->Send(GetTargetEnd) == 3,
            "Join only processes the remaining part of a shortened target");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "A\r\nB" && !editor->Send(CanUndo),
            "one Undo restores the surviving separator");
    Set(editor, "A \r\nB", 3, 3);
    editor->JoinLines();
    Require(TestEditor::Text(editor) == "A \r\nB" && !editor->Send(CanUndo) && editor->Send(GetTargetStart) == 3 &&
                editor->Send(GetTargetEnd) == 3,
            "an empty target inside CRLF cannot join unselected lines");
    for (const bool startInside : {false, true}) {
        Set(editor, "A \r\nB", startInside ? 5 : 2, 3);
        editor->JoinLines();
        Require(TestEditor::Text(editor) == "A B" && editor->Send(GetTargetStart) == 2 &&
                    editor->Send(GetTargetEnd) == (startInside ? 3 : 2),
                "Join Lines counts a partially selected CRLF once and keeps the target ordered");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "A \r\nB" && !editor->Send(CanUndo),
                "one Undo restores a partially selected CRLF");
        Range(editor, startInside ? 5 : 2, 3);
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == "A B", "Redo restores the complete join");
    }
    const auto multiple = editor->Send(GetMultipleSelection);
    editor->Send(SetMultipleSelection, 1);
    for (const bool reverse : {false, true}) {
        Set(editor, "A \r\nBC", reverse ? 4 : 2, reverse ? 2 : 4);
        editor->Send(AddSelection, 4, 4);
        editor->Send(SetMainSelection, 0);
        Require(editor->Send(GetSelections) == 2, "prepare a CRLF range and its trailing caret");
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "A BC" && editor->Send(GetSelections) == 1 &&
                        editor->Send(GetCurrentPos) == 2 && editor->Send(GetSelectionEmpty),
                    "Join Lines merges carets that meet after deleting a selected CRLF");
        };
        editor->JoinLines();
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "A \r\nBC" && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetMainSelection) == 0 && editor->Send(GetAnchor) == (reverse ? 4 : 2) &&
                    editor->Send(GetSelectionNCaret, 1) == 4,
                "Undo restores both destinations before joining lines");
        editor->Send(Redo);
        check();
        editor->Send(Clear);
        Require(TestEditor::Text(editor) == "A C", "Delete after joining removes one character");
    }
    editor->Send(SetMultipleSelection, multiple);
    for (const bool reverse : {false, true}) {
        Set(editor, "ABC\nABC", 0, 0);
        editor->Send(SetRectangularSelectionAnchor, reverse ? 6 : 1);
        editor->Send(SetRectangularSelectionCaret, reverse ? 1 : 6);
        editor->Send(TargetWholeDocument);
        editor->Send(LinesJoin);
        const auto check = [&] {
            Require(
                TestEditor::Text(editor) == "ABC ABC" && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetSelectionNStart, reverse) == 1 && editor->Send(GetSelectionNEnd, reverse) == 2 &&
                    editor->Send(GetSelectionNStart, !reverse) == 5 && editor->Send(GetSelectionNEnd, !reverse) == 6,
                "Join and Redo keep the two original selections on the joined row");
        };
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "ABC\nABC" && editor->Send(SelectionIsRectangle) && !editor->Send(CanUndo),
                "Undo restores the separate rows and rectangle");
        editor->Send(Redo);
        check();
        editor->Send(Clear);
        Require(TestEditor::Text(editor) == "AC AC", "Delete after Redo removes only the original columns");
    }
}
void Protection(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const int lineId = frame->GetMenuBar()->FindMenuItem("Edit", "Join Lines");
    const int paragraphId = frame->GetMenuBar()->FindMenuItem("Edit", "Join Paragraphs");
    {
        TestEditor::ProtectedStyle style(editor);
        for (const bool startInside : {false, true}) {
            Set(editor, "A\r\nB", startInside ? 4 : 0, 2);
            style.Protect(startInside ? 1 : 2);
            editor->JoinLines();
            Require(TestEditor::Text(editor) == "A\r\nB" && !editor->Send(CanUndo),
                    "Join Lines cannot consume the protected half of a partially selected CRLF");
        }
    }
    Set(editor, "A\nB", 1, 1);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(!frame->GetMenuBar()->IsEnabled(lineId) && !frame->GetMenuBar()->IsEnabled(paragraphId),
            "both original join menus require a nonempty selection");
    for (bool paragraphs : {false, true}) {
        Set(editor, paragraphs ? "A\n" : "ABC", 0, 2);
        PendingRedo(editor);
        editor->Send(SetSel, 0, 2);
        const auto before = TestEditor::Text(editor);
        Join(frame, paragraphs);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) && editor->Send(CanRedo) &&
                    !editor->Send(GetModify),
                "true no-op join preserves pending redo and save point");
        Range(editor, 0, 2);
    }
    for (bool backwards : {false, true}) {
        Set(editor, "aa\nbb\ncc", 0, 0);
        PendingRedo(editor);
        editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
        editor->Send(SetRectangularSelectionAnchor, backwards ? 8 : 0);
        editor->Send(SetRectangularSelectionCaret, backwards ? 0 : 8);
        const auto anchor = editor->Send(GetRectangularSelectionAnchor);
        const auto caret = editor->Send(GetRectangularSelectionCaret);
        RectangleFeedback feedback;
        Join(frame, false);
        Require(feedback.count == 0 && TestEditor::Text(editor) == "aa\nbb\ncc" &&
                    editor->Send(GetTargetStart) == (backwards ? 0 : 6) &&
                    editor->Send(GetTargetEnd) == (backwards ? 2 : 8),
                "rectangular line join uses the main line range, without warning or whole-rectangle expansion");
        Join(frame, true);
        Require(feedback.count == 1 && TestEditor::Text(editor) == "aa\nbb\ncc" && !editor->Send(CanUndo) &&
                    editor->Send(CanRedo) && !editor->Send(GetModify) &&
                    editor->Send(GetRectangularSelectionAnchor) == anchor &&
                    editor->Send(GetRectangularSelectionCaret) == caret,
                "paragraph rectangle warning preserves direction, text, save point and pending redo");
        editor->Send(SetRectangularSelectionAnchor, 0);
        editor->Send(SetRectangularSelectionCaret, 6);
        Require(editor->JoinParagraphs() && feedback.count == 1,
                "empty rectangular paragraph selection returns before unsupported-rectangle feedback");
    }
    for (bool paragraphs : {false, true}) {
        Set(editor, "  A\nB", 2, 5);
        editor->Send(SetReadOnly, 1);
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(frame->GetMenuBar()->IsEnabled(lineId) && frame->GetMenuBar()->IsEnabled(paragraphId),
                "original join menus retain selection-only availability on read-only text");
        Join(frame, paragraphs);
        Require(TestEditor::Text(editor) == "  A\nB" && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "core protects read-only bytes and history");
        Range(editor, paragraphs ? 0 : 2, 5);
    }
    editor->Send(SetReadOnly, 0);
    std::puts("PASS: original selection-only availability, read-only protection/endpoint repair, main-range rectangle "
              "line join, paragraph warning ordering and pending redo");
}
void SavedBytes(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const auto directory = TestFiles::TemporaryDirectory("wxnotepad-join");
    std::filesystem::create_directory(directory);
    struct Fixture {
        const char* name;
        FileEncoding encoding;
        std::string before;
        std::string lines;
        std::string paragraphs;
    };
    using namespace std::string_literals;
    const std::array<Fixture, 5> fixtures = {{
        {"embedded-nul", FileEncoding::Utf8, "A\n\0B\n\n\0C\nD"s, "A \0B \0C D"s, "A \0B\n\n\0C D"s},
        {"utf8", FileEncoding::Utf8, "\x{ef}\x{bb}\x{bf}中\r\n\n尾", "\x{ef}\x{bb}\x{bf}中 尾",
         "\x{ef}\x{bb}\x{bf}中\n\n尾"},
        {"gbk-leading", FileEncoding::Gbk, "\r\n\x{d6}\x{d0}\n\x{ce}\x{c4}", " \x{d6}\x{d0} \x{ce}\x{c4}",
         " \x{d6}\x{d0} \x{ce}\x{c4}"},
        {"gbk", FileEncoding::Gbk, "\x{d6}\x{d0}\r\n\x{ce}\x{c4}", "\x{d6}\x{d0} \x{ce}\x{c4}",
         "\x{d6}\x{d0} \x{ce}\x{c4}"},
        {"utf16", FileEncoding::Utf16Le,
         std::string("\x{ff}\x{fe}"
                     "A\0\r\0\n\0\r\0\n\0B\0",
                     14),
         std::string("\x{ff}\x{fe}"
                     "A\0 \0B\0",
                     8),
         std::string("\x{ff}\x{fe}"
                     "A\0\n\0\n\0B\0",
                     10)},
    }};
    for (const auto& fixture : fixtures) {
        for (bool paragraphs : {false, true}) {
            using enum Scintilla::Message;
            const auto path = directory / (std::string(fixture.name) + (paragraphs ? "-paragraphs.txt" : "-lines.txt"));
            TestFiles::WriteBytes(path, fixture.before);
            editor->Send(SetSavePoint);
            Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened,
                    "open encoded join fixture through application");
            editor->Send(SetEOLMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::EndOfLine::Lf)));
            editor->Send(SelectAll);
            Join(frame, paragraphs);
            const auto& after = paragraphs ? fixture.paragraphs : fixture.lines;
            Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == after,
                    "independent saved join bytes retain encoding, BOM and exact generated EOLs");
            editor->Send(Undo);
            Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == fixture.before,
                    "one Undo saves exact independent original bytes");
            editor->Send(Redo);
            Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == after,
                    "one Redo saves exact independent joined bytes");
        }
    }
    std::filesystem::remove_all(directory);
    std::puts("PASS: independent UTF-8 BOM, GBK and UTF-16LE BOM saved bytes and saved Undo/Redo");
}
class JoinLinesApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        settings_->values.warnLineEndings = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        CallAfter([this, frame] {
            using enum Scintilla::Message;
            try {
                auto* editor = frame->Editor();
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("a\r\n  b\nc"));
                editor->Send(SetSel, 1, 8);
                Join(frame, false);
                Require(TestEditor::Text(editor) == "a   b c", "target-based join retains next-line indentation");
                std::puts("PASS: original native Join Lines command");
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("  a\r\n b\n\nc\r\r\nlast"));
                editor->Send(SetEOLMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::EndOfLine::Lf)));
                editor->Send(SetSel, 2, 17);
                Join(frame, true);
                Require(TestEditor::Text(editor) == "  a  b\n\nc\n\nlast",
                        "paragraph join expands first line and emits current-mode paragraph separators");
                std::puts("PASS: original native Join Paragraphs command");
                Fixtures(frame);
                Shortcuts(frame);
                JoinEmptyRows(frame);
                ParagraphBookmarks(frame);
                ParagraphSelectionEnd(frame);
                JoinBoundaries(frame);
                Protection(frame);
                SavedBytes(frame);
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
            }
            frame->Editor()->Send(SetSavePoint);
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
    int result_ = 0;
};
} // namespace
wxIMPLEMENT_APP(JoinLinesApp);
