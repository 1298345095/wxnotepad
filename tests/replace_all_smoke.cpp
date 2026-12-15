#include "diagnostics/print.h"
#include "editor/editor_control.h"
#include <array>
#include "app/editor_frame.h"
#include "file_helpers.h"
#include "native_search_helpers.h"
#include "native_transform_helpers.h"
#include "native_paint_helpers.h"
#include "protected_style.h"
#include "settings/settings_store.h"
#include <wx/wx.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/dialog.h>
#include <wx/statusbr.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <cstdio>
#include <print>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <memory>

namespace {
using NativeSearch::Command;
using NativeSearch::NativeF3;
using NativeSearch::Text;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void Click(wxWindow* parent, int id) {
    auto* button = wxDynamicCast(parent->FindWindow(id), wxButton);
    Require(button && button->IsShown(), "Replace view must expose Replace All");
    NativeSearch::Click(parent, id);
}
void Toggle(wxCheckBox* option, bool checked) {
    Require(option, "Replace view must share the active search options");
    NativeSearch::Toggle(option, checked);
    Require(option->GetValue() == checked, "native checkbox must retain its requested value");
}
using TestFiles::Filename;
void CheckMixedRowBookmarks(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    SearchSession search(editor);
    editor.Send(SetText, 0, reinterpret_cast<intptr_t>("a\rX\nb"));
    editor.Send(EmptyUndoBuffer);
    const auto middle = editor.Send(MarkerAdd, 1, 0);
    const auto last = editor.Send(MarkerAdd, 2, 0);
    const auto check = [&](const char* expected) {
        Require(Text(&editor) == expected, "replacement preserves the mixed line endings");
        Require(editor.Send(MarkerLineFromHandle, middle) == 1 && editor.Send(MarkerLineFromHandle, last) == 2,
                "replacing the text between CR and LF keeps each bookmark on its row");
    };
    search.Configure({"X", "word", {}, false});
    const auto result = search.ReplaceAll();
    Require(result.status == ReplaceAllStatus::Completed && result.count == 1, "replace one complete row");
    check("a\rword\nb");
    editor.Send(Undo);
    check("a\rX\nb");
    Require(!editor.Send(CanUndo), "one undo restores the original row");
    editor.Send(Redo);
    check("a\rword\nb");
    for (const bool regex : {false, true}) {
        editor.Send(SetText, 0, reinterpret_cast<intptr_t>("p\rb\na\n\nq"));
        editor.Send(EmptyUndoBuffer);
        const auto blank = editor.Send(MarkerAdd, 3, 0);
        const auto following = editor.Send(MarkerAdd, 4, 0);
        search.Configure({R"(b\na\n)", R"(word\n)", {.regularExpression = regex, .transformBackslashes = true}, false});
        const auto outcome = search.ReplaceAll();
        Require(outcome.status == ReplaceAllStatus::Completed && outcome.count == 1, "replace two complete rows");
        const auto verify = [&](const char* text, intptr_t line) {
            Require(Text(&editor) == text, "a blank row still follows the replacement");
            Require(editor.Send(MarkerLineFromHandle, blank) == line &&
                        editor.Send(MarkerLineFromHandle, following) == line + 1,
                    "replacing complete rows preserves both bookmarks outside the match");
        };
        verify("p\rword\n\nq", 2);
        editor.Send(Undo);
        verify("p\rb\na\n\nq", 3);
        editor.Send(Redo);
        verify("p\rword\n\nq", 2);
    }
}
void CheckJoinedRegexCursor(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    SearchSession search(editor);
    const auto check = [&](const char* before, const char* query, const char* replacement, const char* expected,
                           size_t count) {
        for (const bool selected : {false, true}) {
            editor.Send(SetText, 0, reinterpret_cast<intptr_t>(before));
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSel, editor.Send(GetLength), 0);
            search.Configure({query, replacement, {.regularExpression = true}, false});
            const auto result = selected ? search.ReplaceInSelection() : search.ReplaceAll();
            if (result.count != count || Text(&editor) != expected)
                std::println(stderr, "pattern {}, count {}, text {:?}", query, result.count, Text(&editor));
            Require(result.count == count && Text(&editor) == expected,
                    "a newly formed CRLF does not hide the next match or its captures");
            editor.Send(Undo);
            Require(Text(&editor) == before && !editor.Send(CanUndo), "Undo restores all matches at a joined newline");
            editor.Send(Redo);
            Require(Text(&editor) == expected, "Redo restores the evaluated replacements");
        }
    };
    check("a\r\n\n\nb", R"((\r)?\n)", "$1", "a\rb", 3);
    check("aX\nb", R"(X|\n)", R"(\r)", "a\r\rb", 2);
    check("aX\nword!", R"(X|\n(\w+))", R"($1\r)", "a\rword\r!", 2);
    check("a\rX\nb", R"(X|\n)", "", "a\rb", 2);
    check("aX\nb", R"(X|\b\n)", R"(\r)", "a\r\nb", 1);
    check("aX\nb", R"(X|^\n)", R"(\r)", "a\r\nb", 1);
    check("aX\nb", R"(X|\n|^Z)", R"(\r)", "a\r\rb", 2);
    check("aX\nword!", R"(X|^(\n)|\n(\w+))", R"($1$2\r)", "a\rword\r!", 2);
    check("a\rX\nb", R"(^X|\n)", "", "a\rb", 2);
    check("aX\n\nZ", R"(X|\n|^Z)", R"(\r)", "a\r\r\r\r", 4);
    check("aX\nb", R"(X|(?=\n))", R"(\r)", "a\r\r\nb", 2);
    check("aX\n\nb", R"(X|(?=\n))", R"(\r)", "a\r\r\n\r\nb", 3);
    check("aX\nword!", R"(X|(?=\n(\w+)))", R"($1\r)", "a\rword\r\nword!", 2);
    check("aX\nb", R"(X|$)", R"(\r)", "a\r\r\nb\r", 3);
    check("a\nX\n\nb", R"(^X\n|^(?=\n))", R"(\r)", "a\n\r\r\nb", 2);
    check("a\n\n\n\nb", R"(^\n)", R"(\r)", "a\n\r\r\rb", 3);
    check("a\n\r\n\n\nb", R"(^\r?\n)", R"(\r)", "a\n\r\r\rb", 3);
    check("a\nX\n\nword!", R"(^X\n|^\n(\w+))", R"($1\r)", "a\n\rword\r!", 2);
    check("a\nX\n\nword!\nX\n\nZ!", R"(^X\n|^\n(\w+))", R"($1\r)", "a\n\rword\r!\n\rZ\r!", 4);
    check("a\nX\r\n\nLONG\nb\nZ\nend", R"(\n([A-Z]+)\r?\n)", R"(\r[$1]\r)", "a\r[X]\r\r[LONG]\rb\r[Z]\rend", 3);
    check("a\nX\n\nLONG\nb", R"(\n([A-Z]+)\n)", R"(\r\n$1\r)", "a\r\nX\r\r\nLONG\rb", 2);
    check("a\nX\n\nb", R"(^X\n|^(?<=X\n)\n)", R"(\r)", "a\n\r\nb", 1);
    check("aX\nb", R"(X|\n(?=[^x]))", R"(\r)", "a\r\rb", 2);
    check("aX\nb", R"(X|\n|\^)", R"(\r)", "a\r\rb", 2);
    check("aX\nb", R"(X|\n|[\b])", R"(\r)", "a\r\rb", 2);
    check("aX\nb", R"(X|\n|\Q(?<=\E)", R"(\r)", "a\r\rb", 2);
    editor.Send(SetText, 0, reinterpret_cast<intptr_t>("a\rX\nword!"));
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSel, 3, 0);
    search.Configure({R"(X|(?=\n(\w+)))", "$1", {.regularExpression = true}, false});
    Require(search.ReplaceInSelection().count == 2 && Text(&editor) == "a\rword\nword!" &&
                editor.Send(GetAnchor) == 6 && editor.Send(GetCurrentPos) == 0,
            "a zero-width match at the selection end can inspect the unselected suffix");
    editor.Send(Undo);
    Require(Text(&editor) == "a\rX\nword!" && !editor.Send(CanUndo), "Undo restores the deleted selection tail");
    editor.Send(SetText, 0, reinterpret_cast<intptr_t>("aX\nword!"));
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSel, 2, 0);
    search.Configure({R"(X|(?=\n(\w+)))", R"($1\r)", {.regularExpression = true}, false});
    Require(search.ReplaceInSelection().count == 1 && Text(&editor) == "a\r\nword!",
            "a saved insertion must still fall inside the live selection after replacing its last byte");
    editor.Send(Undo);
    {
        TestEditor::ProtectedStyle protection(&editor);
        protection.Protect(2);
        Require(search.ReplaceAll().count == 2 && Text(&editor) == "a\rword\r\nword!",
                "a zero-width match may insert at the edge of a protected LF");
    }

    editor.Send(SetText, 0, reinterpret_cast<intptr_t>("aX\nword!"));
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSel, 5, 1);
    search.Configure({R"(X|\n(\w+))", R"($1\r)", {.regularExpression = true}, false});
    Require(search.ReplaceInSelection().count == 1 && Text(&editor) == "a\r\nword!",
            "a capture extending past the selection cannot be queued");
    editor.Send(Undo);
    {
        TestEditor::ProtectedStyle protection(&editor);
        protection.Protect(5);
        Require(search.ReplaceAll().count == 1 && Text(&editor) == "a\r\nword!",
                "a capture containing protected bytes cannot be queued");
    }

    EditorCoreObservation::SetNativeText(editor, "aX\né!", {{3, 5}});
    editor.Send(EmptyUndoBuffer);
    search.Configure({R"(X|\n(.))", R"($1\r)", {.regularExpression = true}, false});
    Require(search.ReplaceAll().count == 2 && Text(&editor) == "a\ré\r!" &&
                *editor.RawNativeBytes() == NativeByteRanges{{2, 4}},
            "an adjacent capture retains its native byte range");
    editor.Send(Undo);
    Require(Text(&editor) == "aX\né!" && *editor.RawNativeBytes() == NativeByteRanges{{3, 5}},
            "Undo restores native bytes at the original offset");
}
void CheckConsecutiveLineEndings(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    SearchSession search(editor);
    struct RowReplacement {
        const char* replacement;
        const char* expected;
        intptr_t lastStart;
    };
    const RowReplacement rows[] = {
        {R"(\r)", "a\n\r\r\rb", 4},
        {R"(Y\r)", "a\nY\rY\rY\rb", 6},
        {R"($1\r)", "a\nX\r\r\rb", 5},
    };
    for (const auto& [replacement, expected, lastStart] : rows) {
        const auto before = "a\nX\n\n\nb";
        editor.Send(SetText, 0, reinterpret_cast<intptr_t>(before));
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSel, 6, 2);
        const auto first = editor.Send(MarkerAdd, 1, 0);
        const auto middle = editor.Send(MarkerAdd, 2, 0);
        const auto last = editor.Send(MarkerAdd, 4, 0);
        search.Configure({R"(^(X)?\n)", replacement, {.regularExpression = true}, false});
        const auto result = search.ReplaceInSelection();
        Require(result.count == 3 && Text(&editor) == expected, "replace adjacent rows with optional bodies");
        const auto check = [&] {
            if (editor.Send(MarkerLineFromHandle, first) != 1 || editor.Send(MarkerLineFromHandle, middle) != 2 ||
                editor.Send(MarkerLineFromHandle, last) != 4)
                std::println(stderr, "replacement {}, text {:?}, markers {} {} {}", replacement, Text(&editor),
                             editor.Send(MarkerLineFromHandle, first), editor.Send(MarkerLineFromHandle, middle),
                             editor.Send(MarkerLineFromHandle, last));
            Require(editor.Send(MarkerLineFromHandle, first) == 1 && editor.Send(MarkerLineFromHandle, middle) == 2 &&
                        editor.Send(MarkerLineFromHandle, last) == 4,
                    "adjacent replacements preserve the original row bookmarks");
        };
        const auto checkSelection = [&] {
            Require(editor.Send(GetAnchor) == editor.Send(GetLength) - 1 && editor.Send(GetCurrentPos) == lastStart,
                    "the reversed selection moves once per row including the changed body");
        };
        checkSelection();
        check();
        editor.Send(Undo);
        Require(Text(&editor) == before && !editor.Send(CanUndo) && editor.Send(GetAnchor) == 6 &&
                    editor.Send(GetCurrentPos) == 2,
                "one Undo restores all matched rows and the original selection");
        check();
        editor.Send(Redo);
        checkSelection();
        check();
        editor.Send(MarkerDeleteHandle, first);
        editor.Send(MarkerDeleteHandle, middle);
        editor.Send(MarkerDeleteHandle, last);
    }
    EditorCoreObservation::SetNativeText(editor, "a\nX\n\né", {{5, 7}});
    editor.Send(EmptyUndoBuffer);
    search.Configure({R"(^X?\n(?=(.?)))", R"($1\r)", {.regularExpression = true}, false});
    Require(search.ReplaceAll().count == 2 && Text(&editor) == "a\n\ré\ré" &&
                *editor.RawNativeBytes() == NativeByteRanges{{3, 5}, {6, 8}},
            "a captured native character is copied to the correct row in a combined replacement");
    editor.Send(Undo);
    Require(Text(&editor) == "a\nX\n\né" && *editor.RawNativeBytes() == NativeByteRanges{{5, 7}},
            "Undo restores the original native byte range");
    for (const auto pattern : {R"(\r?\n)", R"(\R)", R"((?<eol>\r\n|\n))"}) {
        editor.Send(SetText, 0, reinterpret_cast<intptr_t>("a\r\n\n\nb\nc"));
        editor.Send(EmptyUndoBuffer);
        const auto middle = editor.Send(MarkerAdd, 1, 0);
        const auto last = editor.Send(MarkerAdd, 4, 0);
        search.Configure({pattern, R"(\r)", {.regularExpression = true}, false});
        const auto result = search.ReplaceAll();
        Require(result.count == 4 && Text(&editor) == "a\r\r\rb\rc", "replace both CRLF and LF and resume after a run");
        const auto check = [&] {
            Require(editor.Send(MarkerLineFromHandle, middle) == 1 && editor.Send(MarkerLineFromHandle, last) == 4,
                    "consecutive mixed regex matches preserve the original rows");
        };
        check();
        editor.Send(Undo);
        Require(Text(&editor) == "a\r\n\n\nb\nc" && !editor.Send(CanUndo), "Undo restores mixed separators");
        check();
        editor.Send(Redo);
        check();
        editor.Send(MarkerDeleteHandle, middle);
        editor.Send(MarkerDeleteHandle, last);
    }
    editor.Send(SetText, 0, reinterpret_cast<intptr_t>("a\r\n\n\nb"));
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSel, 4, 1);
    search.Configure({R"(\r?\n(?=\n))", R"(\r)", {.regularExpression = true}, false});
    Require(search.ReplaceInSelection().count == 2 && Text(&editor) == "a\r\r\nb",
            "lookahead can inspect the LF after the selection");
    editor.Send(Undo);
    Require(Text(&editor) == "a\r\n\n\nb" && !editor.Send(CanUndo), "Undo restores the selected mixed run");
    Require(search.ReplaceAll().count == 2 && Text(&editor) == "a\r\r\nb",
            "an adjacent LF failing the lookahead remains unchanged");
    for (const bool regex : {false, true}) {
        for (const bool selected : {false, true}) {
            editor.Send(SetText, 0, reinterpret_cast<intptr_t>("a\n\n\nb"));
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSel, 4, 1);
            const auto middle = editor.Send(MarkerAdd, 1, 0);
            const auto last = editor.Send(MarkerAdd, 3, 0);
            search.Configure({R"(\n)", R"(\r)", {.regularExpression = regex, .transformBackslashes = !regex}, false});
            const auto result = selected ? search.ReplaceInSelection() : search.ReplaceAll();
            Require(result.count == 3 && Text(&editor) == "a\r\r\rb", "each consecutive LF is replaced exactly once");
            Require(editor.Send(GetAnchor) == (selected ? 4 : 3) && editor.Send(GetCurrentPos) == 3,
                    "adjacent replacements move the reversed selection once per match");
            const auto check = [&] {
                Require(editor.Send(MarkerLineFromHandle, middle) == 1 && editor.Send(MarkerLineFromHandle, last) == 3,
                        "successive LF to CR replacements preserve each logical row");
            };
            check();
            editor.Send(Undo);
            Require(Text(&editor) == "a\n\n\nb" && !editor.Send(CanUndo) && editor.Send(GetAnchor) == 4 &&
                        editor.Send(GetCurrentPos) == 1,
                    "one Undo restores all three LFs and the original selection");
            check();
            editor.Send(Redo);
            Require(Text(&editor) == "a\r\r\rb" && editor.Send(GetAnchor) == (selected ? 4 : 3) &&
                        editor.Send(GetCurrentPos) == 3,
                    "Redo restores the replacement and its final selection");
            check();
            editor.Send(MarkerDeleteHandle, middle);
            editor.Send(MarkerDeleteHandle, last);
        }
        editor.Send(SetText, 0, reinterpret_cast<intptr_t>("a\n\n\nb"));
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSel, 3, 1);
        Require(search.ReplaceInSelection().count == 2 && Text(&editor) == "a\r\r\nb",
                "a run of consecutive LFs stops at the selection limit");
        editor.Send(Undo);
        Require(Text(&editor) == "a\n\n\nb" && !editor.Send(CanUndo), "one Undo restores the selected LFs");

        TestEditor::ProtectedStyle protection(&editor);
        protection.Protect(2);
        Require(search.ReplaceAll().count == 2 && Text(&editor) == "a\r\n\rb",
                "a protected LF interrupts the run without hiding later matches");
        editor.Send(Undo);
        Require(Text(&editor) == "a\n\n\nb" && !editor.Send(CanUndo), "one Undo restores both editable LFs");
    }
}
void CheckMultilineReplacement(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    SearchSession search(editor);
    for (const bool regex : {false, true}) {
        editor.Send(SetText, 0, reinterpret_cast<intptr_t>("a\nX\n\nX\nb"));
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSel, 7, 1);
        const auto blank = editor.Send(MarkerAdd, 2, 0);
        const auto second = editor.Send(MarkerAdd, 3, 0);
        const auto last = editor.Send(MarkerAdd, 4, 0);
        search.Configure(
            {R"(\nX\n)", R"(\rword\r)", {.regularExpression = regex, .transformBackslashes = !regex}, false});
        const auto result = search.ReplaceInSelection();
        Require(result.count == 2 && Text(&editor) == "a\rword\r\rword\rb", "replace both multiline matches");
        const auto check = [&] {
            Require(editor.Send(MarkerLineFromHandle, blank) == 2 && editor.Send(MarkerLineFromHandle, second) == 3 &&
                        editor.Send(MarkerLineFromHandle, last) == 4,
                    "each row keeps its marker across adjacent multiline matches");
        };
        check();
        Require(editor.Send(GetAnchor) == 13 && editor.Send(GetCurrentPos) == 7,
                "the reversed selection moves once per multiline match");
        editor.Send(Undo);
        Require(Text(&editor) == "a\nX\n\nX\nb" && !editor.Send(CanUndo), "Undo restores both multiline matches");
        check();
        editor.Send(Redo);
        check();
        editor.Send(MarkerDeleteHandle, blank);
        editor.Send(MarkerDeleteHandle, second);
        editor.Send(MarkerDeleteHandle, last);
    }
    for (const auto& [original, extended] : {std::pair{"kept", "first\nkept"},
                                             {"kept", "first\r\nsecond\rkept"},
                                             {"kept", "\n\nkept"},
                                             {"kept", "kept prefix\nkept"},
                                             {"first\nkept", "first\nmiddle\nkept"},
                                             {"first\nkept", "first\r\nmiddle\rkept"}}) {
        for (const auto prepend : {false, true}) {
            const auto before = prepend ? original : extended;
            const auto after = prepend ? extended : original;
            editor.Send(SetText, 0, reinterpret_cast<intptr_t>(before));
            editor.Send(EmptyUndoBuffer);
            const auto marker = editor.Send(MarkerAdd, editor.Send(GetLineCount) - 1, 0);
            search.Configure({before, after, {}, false});
            Require(search.ReplaceAll().count == 1, "replace a whole document with an unchanged suffix");
            const auto check = [&](const char* text) {
                Require(Text(&editor) == text &&
                            editor.Send(MarkerLineFromHandle, marker) == editor.Send(GetLineCount) - 1,
                        "a retained last row keeps its bookmark when adding or removing a prefix");
            };
            check(after);
            editor.Send(Undo);
            check(before);
            editor.Send(Redo);
            check(after);
            editor.Send(MarkerDeleteHandle, marker);
        }
    }
    for (const bool capture : {false, true}) {
        EditorCoreObservation::SetNativeText(editor, "a\né", {{2, 4}});
        editor.Send(EmptyUndoBuffer);
        const auto marker = editor.Send(MarkerAdd, 1, 0);
        search.Configure({wxString::FromUTF8("a\n(é)"),
                          wxString::FromUTF8(capture ? "a\nnew\n$1" : "a\nnew\né"),
                          {.regularExpression = true},
                          false});
        const auto expected = capture ? NativeByteRanges{{6, 8}} : NativeByteRanges{};
        Require(search.ReplaceAll().count == 1 && Text(&editor) == "a\nnew\né" &&
                    *editor.RawNativeBytes() == expected && editor.Send(MarkerLineFromHandle, marker) == 2,
                "a retained suffix keeps its marker but only captures retain native bytes");
        editor.Send(Undo);
        Require(Text(&editor) == "a\né" && *editor.RawNativeBytes() == NativeByteRanges{{2, 4}} &&
                    editor.Send(MarkerLineFromHandle, marker) == 1 && !editor.Send(CanUndo),
                "Undo restores the suffix and its native bytes together");
        editor.Send(MarkerDeleteHandle, marker);
    }
    struct SelectedBlock {
        const char* original;
        const char* extended;
        const char* suffix;
    };
    const SelectedBlock blocks[] = {
        {"head\nkept", "head\nnew\nkept", "\ntail"},     {"head\nke", "head\nnew\nke", "pt\ntail"},
        {"head\nkept", "head\r\nnew\rkept", "\r\ntail"}, {"head", "head\nnew", "\ntail"},
        {"head", "head\r\nnew\r\nsecond", "\rtail"},
    };
    for (const auto& [original, extended, suffix] : blocks) {
        for (const bool add : {false, true}) {
            const auto before = add ? original : extended;
            const auto after = add ? extended : original;
            const auto input = std::string(before) + suffix;
            const auto expected = std::string(after) + suffix;
            editor.Send(SetText, 0, reinterpret_cast<intptr_t>(input.c_str()));
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSel, std::string_view(before).size(), 0);
            const auto head = editor.Send(MarkerAdd, 0, 0);
            const auto tail = editor.Send(MarkerAdd, editor.Send(GetLineCount) - 1, 0);
            const auto kept = std::string_view(original).contains('\n')
                                  ? editor.Send(MarkerAdd, editor.Send(GetLineCount) - 2, 0)
                                  : -1;
            search.Configure({before, after, {}, false});
            Require(search.ReplaceInSelection().count == 1, "replace a selected block before an untouched line");
            const auto verify = [&](const std::string& text) {
                if (kept >= 0)
                    Require(editor.Send(MarkerLineFromHandle, kept) == editor.Send(GetLineCount) - 2,
                            "a retained row keeps its bookmark even when only its prefix is selected");
                Require(Text(&editor) == text && editor.Send(MarkerLineFromHandle, head) == 0 &&
                            editor.Send(MarkerLineFromHandle, tail) == editor.Send(GetLineCount) - 1,
                        "a selected block retains the first and the following row's bookmarks");
                Require(editor.Send(GetAnchor) ==
                                static_cast<intptr_t>(text.size() - std::string_view(suffix).size()) &&
                            editor.Send(GetCurrentPos) == 0,
                        "the reversed selection excludes the untouched suffix");
            };
            verify(expected);
            editor.Send(Undo);
            verify(input);
            editor.Send(Redo);
            verify(expected);
            editor.Send(MarkerDeleteHandle, head);
            editor.Send(MarkerDeleteHandle, tail);
            if (kept >= 0) editor.Send(MarkerDeleteHandle, kept);
        }
    }
    struct FinalRow {
        const char* before;
        const char* after;
        int row;
    };
    const FinalRow cases[] = {
        {"a\r\nb", "first\nsecond\r\n", 1},
        {"a\nb\r\n", "first\r\nsecond", 1},
        {"a\nb", "a\nb\r", 1},
        {"a\nb\r", "a\nb", 1},
        {"a", "first\r\n", 0},
        {"a", "a\r\nsecond", 0},
        {"a\n", "a\nsecond\n", 0},
        {"a\nsecond\n", "a\n", 0},
        {"a\r\n", "a\nsecond\r\nlast", 0},
        {"a\nsecond", "a", 0},
        {"a", "first\nsecond\n", 0},
        {"first\r\nsecond\r\n", "first", 0},
        {"a\r\n", "first", 0},
        {"a", "a\n", 0},
        {"a\r", "a", 0},
    };
    for (const auto& [before, after, row] : cases) {
        editor.Send(SetText, 0, reinterpret_cast<intptr_t>(before));
        editor.Send(EmptyUndoBuffer);
        const auto marker = editor.Send(MarkerAdd, row, 0);
        search.Configure({before, after, {}, false});
        Require(search.ReplaceAll().count == 1, "replace one match at EOF");
        const auto check = [&](const char* expected) {
            if (Text(&editor) != expected || editor.Send(MarkerLineFromHandle, marker) != row)
                std::println(stderr, "before {:?}, after {:?}, expected {:?}, actual {:?}, marker {}", before, after,
                             expected, Text(&editor), editor.Send(MarkerLineFromHandle, marker));
            Require(Text(&editor) == expected && editor.Send(MarkerLineFromHandle, marker) == row,
                    "changing the final terminator preserves the last body and its bookmark");
        };
        check(after);
        editor.Send(Undo);
        check(before);
        Require(!editor.Send(CanUndo), "one Undo restores the original terminators");
        editor.Send(Redo);
        check(after);
        editor.Send(MarkerDeleteHandle, marker);
    }
    for (const auto& [before, after] : {std::pair{"\n", "\r\n"},
                                        {"\r\n", "\n"},
                                        {"\r", "\n"},
                                        {"\n", "\r"},
                                        {"X\r\rY", "xx\n\nyy"},
                                        {"X\rZ\rY", "xx\n\nyy"},
                                        {"X\r\n\r\nY", "xx\nZ\ryy"},
                                        {"X\n\nY", "xx\r\ryy"}}) {
        const auto original = "a" + std::string(before) + "b";
        const auto expected = "a" + std::string(after) + "b";
        editor.Send(SetText, 0, reinterpret_cast<intptr_t>(original.c_str()));
        editor.Send(EmptyUndoBuffer);
        const auto line = editor.Send(GetLineCount) - 1;
        const auto middle = editor.Send(MarkerAdd, 1, 0);
        const auto marker = editor.Send(MarkerAdd, line, 0);
        search.Configure({before, after, {}, false});
        const auto result = search.ReplaceAll();
        Require(result.status == ReplaceAllStatus::Completed && result.count == 1,
                "one search replacement changes the line ending format");
        const auto check = [&](const auto& text) {
            if (Text(&editor) != text || editor.Send(MarkerLineFromHandle, marker) != line ||
                editor.Send(MarkerLineFromHandle, middle) != 1)
                std::println(stderr, "from {:?} to {:?}, expected {:?}, actual {:?}, markers {}, {} (last {})",
                             original, expected, text, Text(&editor), editor.Send(MarkerLineFromHandle, middle),
                             editor.Send(MarkerLineFromHandle, marker), line);
            Require(Text(&editor) == text && editor.Send(MarkerLineFromHandle, marker) == line &&
                        editor.Send(MarkerLineFromHandle, middle) == 1,
                    "replacing line endings retains the following row's bookmark");
        };
        check(expected);
        editor.Send(Undo);
        check(original);
        Require(!editor.Send(CanUndo), "one Undo restores all original separators");
        editor.Send(Redo);
        check(expected);
        editor.Send(MarkerDeleteHandle, marker);
        editor.Send(MarkerDeleteHandle, middle);
    }
    for (const bool regex : {false, true}) {
        search.Configure({regex ? R"(X(\rkeep\n)Y)" : R"(X\rkeep\nY)",
                          regex ? "long$1word" : R"(long\rkeep\nword)",
                          {.regularExpression = regex, .transformBackslashes = true},
                          false});
        for (const bool selected : {false, true}) {
            editor.Send(SetText, 0, reinterpret_cast<intptr_t>("aX\rkeep\nYb"));
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSel, 9, 1);
            const auto middle = editor.Send(MarkerAdd, 1, 0);
            const auto following = editor.Send(MarkerAdd, 2, 0);
            const auto check = [&](const char* text) {
                Require(Text(&editor) == text && editor.Send(MarkerLineFromHandle, middle) == 1 &&
                            editor.Send(MarkerLineFromHandle, following) == 2,
                        "multiline replacement keeps bookmarks on unchanged and edited rows");
            };
            const auto result = selected ? search.ReplaceInSelection() : search.ReplaceAll();
            Require(result.status == ReplaceAllStatus::Completed && result.count == 1,
                    "literal and captured multiline matches count once");
            check("along\rkeep\nwordb");
            if (selected)
                Require(editor.Send(GetAnchor) == 15 && editor.Send(GetCurrentPos) == 1,
                        "the replacement preserves the reversed selection");
            editor.Send(Undo);
            check("aX\rkeep\nYb");
            Require(!editor.Send(CanUndo) && editor.Send(GetAnchor) == 9 && editor.Send(GetCurrentPos) == 1,
                    "one Undo restores the complete match and its original endpoints");
            editor.Send(Redo);
            check("along\rkeep\nwordb");
            editor.Send(MarkerDeleteHandle, middle);
            editor.Send(MarkerDeleteHandle, following);
        }
    }
    // Both rows contain C3 A9, but only the first is marked as native bytes.
    // Swapping the captures must move that distinction without moving the row.
    const std::string text = "é\né";
    for (const bool all : {false, true}) {
        EditorCoreObservation::SetNativeText(editor, text, {{0, 2}});
        editor.Send(EmptyUndoBuffer);
        editor.Send(SelectAll);
        const auto marker = editor.Send(MarkerAdd, 1, 0);
        search.Configure({wxString::FromUTF8(R"((é)(\n)(é))"), "$3$2$1", {.regularExpression = true}, false});
        const auto check = [&](intptr_t start) {
            Require(Text(&editor) == text && *editor.RawNativeBytes() == NativeByteRanges{{start, start + 2}} &&
                        editor.Send(MarkerLineFromHandle, marker) == 1,
                    "cross-row captures move native byte provenance while retaining identical text and bookmarks");
        };
        Require(all ? search.ReplaceAll().changed : search.ReplaceOne().changed,
                "swapping identical UTF-8 and native bytes is a real change");
        check(3);
        editor.Send(Undo);
        check(0);
        Require(!editor.Send(CanUndo), "the two capture replacements undo together");
        editor.Send(Redo);
        check(3);
        editor.Send(MarkerDeleteHandle, marker);
    }
}
void CheckColumnReplacement(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    SearchSession search(editor);
    search.Configure({"X", "", {}, false});
    for (const bool reverse : {false, true}) {
        const auto anchor = reverse ? 11 : 1;
        const auto caret = reverse ? 1 : 11;
        editor.Send(SetText, 0, reinterpret_cast<intptr_t>("abc\nXabc\nabc"));
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSel, 0, 0);
        editor.Send(SetRectangularSelectionAnchor, anchor);
        editor.Send(SetRectangularSelectionCaret, caret);
        Require(editor.Send(GetSelections) == 3 && editor.Send(GetSelectionNStart, 1) == 5 &&
                    editor.Send(GetSelectionNEnd, 1) == 6,
                "the middle range selects a before deletion");
        const auto result = search.ReplaceAll();
        Require(result.status == ReplaceAllStatus::Completed && result.count == 1, "remove the middle row prefix");
        const auto check = [&](const char* message) {
            const auto first = reverse ? 2 : 0;
            const auto last = reverse ? 0 : 2;
            Require(!editor.Send(SelectionIsRectangle) && editor.Send(GetMainSelection) == 2 &&
                        Text(&editor) == "abc\nabc\nabc" && editor.Send(GetSelections) == 3 &&
                        editor.Send(GetSelectionNStart, first) == 1 && editor.Send(GetSelectionNEnd, first) == 2 &&
                        editor.Send(GetSelectionNAnchor, 1) == (reverse ? 5 : 4) &&
                        editor.Send(GetSelectionNCaret, 1) == (reverse ? 4 : 5) &&
                        editor.Send(GetSelectionNStart, last) == 9 && editor.Send(GetSelectionNEnd, last) == 10,
                    message);
        };
        check("the three ranges still select b, a, b after Replace All");
        editor.Send(Undo);
        Require(Text(&editor) == "abc\nXabc\nabc" && !editor.Send(CanUndo) && editor.Send(SelectionIsRectangle) &&
                    editor.Send(GetRectangularSelectionAnchor) == anchor &&
                    editor.Send(GetRectangularSelectionCaret) == caret,
                "one Undo restores the original column");
        editor.Send(Redo);
        check("the three ranges still select b, a, b after Redo");
    }
    editor.Send(SetText, 0, reinterpret_cast<intptr_t>("Xabc\nXabc\nXabc"));
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSel, 0, 0);
    editor.Send(SetRectangularSelectionAnchor, 2);
    editor.Send(SetRectangularSelectionCaret, 13);
    const auto aligned = [&] {
        Require(Text(&editor) == "abc\nabc\nabc" && editor.Send(SelectionIsRectangle) &&
                    editor.Send(GetRectangularSelectionAnchor) == 1 && editor.Send(GetRectangularSelectionCaret) == 10,
                "removing the same prefix on each row keeps a rectangle");
    };
    Require(search.ReplaceAll().count == 3, "remove all three row prefixes");
    aligned();
    editor.Send(Undo);
    editor.Send(Redo);
    aligned();
    editor.Send(SetText, 0, reinterpret_cast<intptr_t>("ab\rX\ncd"));
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSel, 0, 0);
    editor.Send(SetRectangularSelectionAnchor, 0);
    editor.Send(SetRectangularSelectionCaret, 6);
    Require(search.ReplaceAll().count == 1, "remove the row separating CR and LF");
    const auto joined = [&] {
        Require(Text(&editor) == "ab\r\ncd" && editor.Send(GetSelections) == 3 &&
                    editor.Send(GetSelectionNAnchor, 1) == 4 && editor.Send(GetSelectionNCaret, 1) == 4,
                "the middle caret stays outside the joined CRLF");
    };
    joined();
    editor.Send(Undo);
    editor.Send(Redo);
    joined();
}
void CheckProtectedMatches(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    SearchSession search(editor);
    TestEditor::ProtectedStyle protection(&editor);
    for (const bool inSelection : {false, true}) {
        editor.Send(SetText, 0, reinterpret_cast<intptr_t>("aaa"));
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        protection.Protect(0);
        search.Configure({"aa", "X", {}, false});
        editor.Send(SetSel, 0, 2);
        const auto single = search.ReplaceOne();
        Require(!single.changed && single.next && single.next->status == FindStatus::Found && single.next->start == 1 &&
                    single.next->end == 3 && Text(&editor) == "aaa",
                "skipping a protected match keeps an overlapping editable match available");
        editor.Send(SetSel, 3, 0);
        const auto all = inSelection ? search.ReplaceInSelection() : search.ReplaceAll();
        Require(all.status == ReplaceAllStatus::Completed && all.count == 1 && Text(&editor) == "aX",
                "only an actual replacement consumes the whole match");
        editor.Send(Undo);
        Require(Text(&editor) == "aaa" && !editor.Send(CanUndo) && !editor.Send(GetModify),
                "Undo restores the editable suffix of a skipped match");
        editor.Send(SetText, 0, reinterpret_cast<intptr_t>("abc"));
        editor.Send(EmptyUndoBuffer);
        protection.Protect(2);
        search.Configure({"a.*|b", "X", {.regularExpression = true}, false});
        editor.Send(SetSel, 0, 3);
        const auto alternative = inSelection ? search.ReplaceInSelection() : search.ReplaceAll();
        Require(alternative.count == 1 && Text(&editor) == "aXc",
                "a protected match reaching EOF does not hide an editable regex alternative");
    }
    for (const bool inSelection : {false, true}) {
        editor.Send(SetText, 0, reinterpret_cast<intptr_t>("abc abc"));
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        for (intptr_t pos = 0; pos < 3; ++pos)
            protection.Protect(pos);
        search.Configure({"(?=b)", "X", {.regularExpression = true}, false});
        Require(search.FindAll().count == 2, "zero-width searches can inspect protected text");
        editor.Send(SetSel, 1, 1);
        const auto single = search.ReplaceOne();
        Require(!single.changed && !single.editFailed && single.next && single.next->start == 5 &&
                    Text(&editor) == "abc abc" && !editor.Send(CanUndo),
                "Replace skips a zero-width insertion inside a protected span");
        search.Configure({"(?=a|b|c| )", "X", {.regularExpression = true}, false});
        editor.Send(SetSel, 7, 0);
        const auto all = inSelection ? search.ReplaceInSelection() : search.ReplaceAll();
        Require(all.status == ReplaceAllStatus::Completed && all.count == 5 && Text(&editor) == "XabcX XaXbXc",
                "empty replacements are allowed at both protected edges but never inside");
        editor.Send(Undo);
        Require(Text(&editor) == "abc abc" && !editor.Send(CanUndo) && !editor.Send(GetModify),
                "one Undo restores the editable zero-width insertions");
    }
    for (const bool regex : {false, true}) {
        for (const bool inSelection : {false, true}) {
            editor.Send(SetText, 0, reinterpret_cast<intptr_t>("one one one"));
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSavePoint);
            protection.Protect(5);
            search.Configure({regex ? "(one)" : "one", regex ? "<$1>" : "X", {.regularExpression = regex}, false});
            Require(search.FindAll().count == 3, "protected text remains searchable");
            editor.Send(SetSel, 4, 7);
            const auto single = search.ReplaceOne();
            Require(!single.changed && !single.editFailed && single.next && single.next->start == 8 &&
                        Text(&editor) == "one one one" && !editor.Send(CanUndo),
                    "Replace skips a match with a protected interior and finds the next match");
            editor.Send(SetSel, 11, 0);
            const auto all = inSelection ? search.ReplaceInSelection() : search.ReplaceAll();
            Require(all.status == ReplaceAllStatus::Completed && all.count == 2 &&
                        Text(&editor) == (regex ? "<one> one <one>" : "X one X"),
                    "bulk replacements edit and count only unprotected matches");
            editor.Send(Undo);
            Require(Text(&editor) == "one one one" && !editor.Send(CanUndo) && !editor.Send(GetModify),
                    "one Undo restores both editable matches");
        }
    }
}
class ReplaceAllApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        settings_->values = OriginalSettings{};
        // Mixed-EOL warning choices are covered by mixed_line_ending_open.
        settings_->values.warnLineEndings = false;
        settings_->values.selectOption &= ~4;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        CallAfter([this, frame] {
            try {
                NativeSearch::AcceptFeedback feedback;
                CheckMixedRowBookmarks(frame);
                CheckMultilineReplacement(frame);
                CheckConsecutiveLineEndings(frame);
                CheckJoinedRegexCursor(frame);
                CheckColumnReplacement(frame);
                CheckProtectedMatches(frame);
                using Scintilla::Message;
                auto* editor = frame->Editor();
                editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("one ONE one"));
                editor->Send(Message::EmptyUndoBuffer);
                editor->Send(Message::SetSavePoint);
                editor->Send(Message::SetSel, 11, 8);
                Command(frame, wxID_REPLACE);
                auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame), wxTextCtrl);
                auto* replacement = wxDynamicCast(wxWindow::FindWindowByName("Replacement text", frame), wxTextCtrl);
                Require(query && replacement, "Replace menu must expose query and replacement");
                auto* dialog = wxDynamicCast(query->GetParent(), wxDialog);
                query->SetValue("one");
                replacement->SetValue("oneone");
                const int readOnly = frame->GetMenuBar()->FindMenuItem("File", "Read Only Mode");
                Command(frame, readOnly);
                Require(!dialog->FindWindow(wxID_REPLACE)->IsEnabled() &&
                            !dialog->FindWindow(wxID_REPLACE_ALL)->IsEnabled() &&
                            dialog->FindWindow(wxID_FORWARD)->IsEnabled(),
                        "switching to read-only disables replacements while keeping search enabled");
                Command(frame, readOnly);
                Require(dialog->FindWindow(wxID_REPLACE_ALL)->IsEnabled(), "writable mode restores Replace All");
                editor->Send(Message::GotoPos, 0);
                NativeF3(query);
                Require(editor->Send(Message::GetSelectionStart) == 0 && editor->Send(Message::GetSelectionEnd) == 3,
                        "native F3 must search from the modeless Replace view");
                editor->Send(Message::SetSel, 11, 8);
                Click(dialog, wxID_REPLACE_ALL);
                Require(Text(editor) == "oneone oneone oneone",
                        "Replace All must visit original matches once across the full document");
                auto* result = wxDynamicCast(wxWindow::FindWindowByName("Replacement result", dialog), wxStaticText);
                NativePaint::Complete(editor);
                Require(result && result->GetLabel() == "3 replacements", "Replace All must report its exact count");
                Command(frame, wxID_UNDO);
                NativePaint::Complete(editor);
                Require(result->GetLabel().empty(), "Undo clears the previous replacement count");
                Require(Text(editor) == "one ONE one" && !editor->Send(Message::GetModify) &&
                            !editor->Send(Message::CanUndo) && editor->Send(Message::CanRedo),
                        "one Undo must restore all bytes and the original savepoint");
                Command(frame, wxID_REDO);
                Require(Text(editor) == "oneone oneone oneone" && editor->Send(Message::GetModify),
                        "one Redo must restore the complete replacement");
                std::puts("PASS: native full-document Replace All, exact count and grouped Undo/Redo");
                const auto replace = [&](const char* before, const char* find, const char* with, const char* expected,
                                         const char* count) {
                    using enum Scintilla::Message;
                    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(before));
                    editor->Send(EmptyUndoBuffer);
                    editor->Send(SetSavePoint);
                    editor->Send(SetSel, editor->Send(GetLength), 0);
                    query->SetValue(wxString::FromUTF8(find));
                    replacement->SetValue(wxString::FromUTF8(with));
                    Click(dialog, wxID_REPLACE_ALL);
                    Require(Text(editor) == expected, "Replace All must produce the explicit literal result");
                    Require(result->GetLabel() == count, "Replace All must count original non-overlapping matches");
                    Command(frame, wxID_UNDO);
                    Require(Text(editor) == before && !editor->Send(GetModify) && !editor->Send(CanUndo),
                            "one Undo must restore this full replacement");
                    Command(frame, wxID_REDO);
                    Require(Text(editor) == expected && editor->Send(GetModify),
                            "one Redo must restore this full replacement");
                };
                replace("aaaaa", "aa", "X", "XXa", "2 replacements");
                replace("aaaa", "aa", "", "", "2 replacements");
                replace("abcabcabc", "abc", "x", "xxx", "3 replacements");
                replace("[a].*[a].*", "[a].*", "$1\\tail", "$1\\tail$1\\tail", "2 replacements");
                replace("中文😀中文😀", "中文😀", "好", "好好", "2 replacements");
                replace("Straße STRASSE", "STRASSE", "Straße", "Straße Straße", "2 replacements");
                std::puts(
                    "PASS: adjacent/overlapping matches, growth, shrink, deletion, literal punctuation and Unicode");
                editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("one one one"));
                editor->Send(Message::EmptyUndoBuffer);
                editor->Send(Message::SetSavePoint);
                editor->Send(Message::GotoPos, 11);
                editor->Send(Message::AddText, 1, reinterpret_cast<intptr_t>("!"));
                Command(frame, wxID_UNDO);
                editor->Send(Message::SetSel, 11, 8);
                const auto unchanged = [&](const char* find, const char* with, const char* count) {
                    using enum Scintilla::Message;
                    query->SetValue(find);
                    replacement->SetValue(with);
                    Click(dialog, wxID_REPLACE_ALL);
                    Require(Text(editor) == "one one one" && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                                editor->Send(CanRedo),
                            "no-op Replace All must preserve savepoint, undo and redo history");
                    Require(editor->Send(GetAnchor) == 11 && editor->Send(GetCurrentPos) == 8,
                            "no-op Replace All must preserve selection direction and byte range");
                    Require(result->GetLabel() == count, "no-op Replace All must report its exact count");
                };
                unchanged("missing", "X", "0 replacements");
                Command(frame, frame->GetMenuBar()->FindMenuItem("Search", "Save Find Text"));
                NativePaint::Complete(editor);
                Require(query->GetValue() == "missing" && result->GetLabel().empty(),
                        "saving selected text as the next query clears the old replacement result only");
                unchanged("one", "one", "3 replacements");
                auto* findAll = wxDynamicCast(wxWindow::FindWindowByName("Find All", frame), wxButton);
                auto* matches = wxDynamicCast(wxWindow::FindWindowByName("Find All result", frame), wxStaticText);
                Require(findAll && matches, "Replace exposes the independent Find All count");
                Click(dialog, findAll->GetId());
                replacement->SetValue("different");
                Require(result->GetLabel() == "3 replacements", "a draft retains the submitted replacement count");
                Click(dialog, findAll->GetId());
                Require(result->GetLabel().empty() && matches->GetLabel() == "3 matches" &&
                            editor->Send(Message::IndicatorValueAt, 8, 0),
                        "submitting a different replacement clears only the stale replacement count");
                unchanged("one", "one", "3 replacements");
                unchanged("", "X", "3 replacements");
                query->SetValue("one ");
                editor->Send(Message::GotoPos, 0);
                Click(dialog, wxID_FORWARD);
                Require(result->GetLabel().empty(), "submitting another search clears the previous replacement count");
                editor->Send(Message::SetSel, 11, 8);
                unchanged("one", "one", "3 replacements");
                Require(frame->NewDocument(), "New must succeed after a no-op replacement");
                NativePaint::Complete(editor);
                Require(result->GetLabel().empty(), "New clears the prior document's no-op replacement count");
                query->SetValue("one");
                Click(dialog, wxID_REPLACE_ALL);
                Require(Text(editor).empty() && !editor->Send(Message::CanUndo) &&
                            result->GetLabel() == "0 replacements",
                        "Replace All must use the live empty document after New");
                std::puts("PASS: zero matches, byte-identical matches, empty query and New preserve editing history");
                const auto path = TestFiles::TemporaryDirectory() /
                                  ("wxnotepad-replace-all-" + std::to_string(wxGetProcessId()) + ".txt");
                const std::array<unsigned char, 30> before = {{0xff, 0xfe, 'o', 0, 'n', 0, 'e', 0, '\r', 0,
                                                               '\n', 0,    'o', 0, 'n', 0, 'e', 0, '\n', 0,
                                                               'l',  0,    'a', 0, 's', 0, 't', 0, '\r', 0}};
                {
                    std::ofstream file(path, std::ios::binary);
                    file.write(reinterpret_cast<const char*>(before.data()), before.size());
                }
                Require(frame->Open(Filename(path)).status == OpenStatus::Opened, "UTF-16LE fixture must open");
                NativePaint::Complete(editor);
                Require(result->GetLabel().empty(), "Open clears replacement feedback for the empty document");
                query->SetValue("one");
                replacement->SetValue(wxString::FromUTF8("好"));
                Click(dialog, wxID_REPLACE_ALL);
                Require(Text(editor) == "好\r\n好\nlast\r" && result->GetLabel() == "2 replacements",
                        "Replace All must preserve untouched mixed newline bytes");
                Command(frame, wxID_SAVE);
                const std::array<unsigned char, 22> expected = {{0xff, 0xfe, 0x7d, 0x59, '\r', 0, '\n', 0,
                                                                 0x7d, 0x59, '\n', 0,    'l',  0, 'a',  0,
                                                                 's',  0,    't',  0,    '\r', 0}};
                const std::string bytes = [&] {
                    std::ifstream file(path, std::ios::binary);
                    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
                }();
                Require(bytes == std::string(reinterpret_cast<const char*>(expected.data()), expected.size()) &&
                            frame->DocumentEncoding() == FileEncoding::Utf16Le && frame->DocumentHasBom() &&
                            !editor->Send(Message::GetModify),
                        "Save must preserve UTF-16LE, BOM, mixed EOL and exact replaced bytes");
                Command(frame, wxID_UNDO);
                Require(Text(editor) == "one\r\none\nlast\r" && editor->Send(Message::GetModify),
                        "Undo after Save must restore original text away from the new savepoint");
                Command(frame, wxID_REDO);
                Require(Text(editor) == "好\r\n好\nlast\r" && !editor->Send(Message::GetModify),
                        "Redo after Save must restore exact text and the new savepoint");
                std::filesystem::remove(path);
                std::puts("PASS: Save preserves independent UTF-16LE/BOM/mixed-EOL bytes and Undo/Redo savepoints");
                auto* matchCase = wxDynamicCast(wxWindow::FindWindowByName("Match case", dialog), wxCheckBox);
                auto* wholeWord = wxDynamicCast(wxWindow::FindWindowByName("Whole word", dialog), wxCheckBox);
                auto* wrap = wxDynamicCast(wxWindow::FindWindowByName("Wrap around", dialog), wxCheckBox);
                Toggle(matchCase, true);
                Toggle(wrap, false);
                replace("one ONE one", "one", "X", "X ONE X", "2 replacements");
                Toggle(wholeWord, true);
                replace("one someone one_one one.", "one", "X", "X someone one_one X.", "2 replacements");
                Toggle(matchCase, false);
                replace("One someone one_one ONE.", "one", "X", "X someone one_one X.", "2 replacements");
                Toggle(wholeWord, false);
                replace("one someone one_one one.", "one", "X", "X someX X_X X.", "5 replacements");
                std::puts(
                    "PASS: Replace All follows native case/whole-word options independently of wrap and selection");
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
    std::unique_ptr<SettingsStore> settings_;
};
} // namespace
wxIMPLEMENT_APP(ReplaceAllApp);
