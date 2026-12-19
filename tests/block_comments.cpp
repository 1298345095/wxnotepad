#include "syntax_menu_helpers.h"
#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include <array>
#include "native_search_helpers.h"
#include "native_key_helpers.h"
#include "protected_style.h"
#include "file_helpers.h"
#include "settings/settings_store.h"
#include "syntax/syntax_scheme.h"
#include <SciLexer.h>
#include <wx/modalhook.h>
#include <wx/app.h>
#include <wx/menu.h>
#include <wx/ffile.h>
#include <chrono>
#include <cstdio>
#include <print>
#include <stdexcept>
#include <utility>

namespace {
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void Text(EditorControl* editor, const char* expected, const char* message) {
    const auto actual = TestEditor::Text(editor);
    if (actual != expected) std::println(stderr, "expected=<{}> actual=<{}>", expected, actual.c_str());
    Require(actual == expected, message);
}
void Choose(EditorFrame* frame, const char* language) {
    TestSyntax::SelectScheme(frame, language, NativeSearch::Command);
}
void Toggle(EditorFrame* frame) {
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", "Toggle Block Comment"));
}
void Cases(EditorFrame* frame) {
    auto* editor = frame->Editor();
    struct Case {
        const char* before;
        intptr_t anchor;
        intptr_t caret;
        const char* after;
        intptr_t newAnchor;
        intptr_t newCaret;
    };
    const std::array<Case, 39> cases = {{
        {"/*中文*/", 3, 3, "中文", 3, 3},
        {"/*中文*/", 4, 6, "中文", 0, 6},
        {"/*中文*/", 6, 4, "中文", 6, 0},
        {"/*a\r\nb*/", 4, 4, "a\r\nb", 3, 3},
        {"/*a\r\nb*/", 4, 2, "a\r\nb", 3, 0},
        {"a\r/**/\nb", 4, 4, "a\r\nb", 3, 3},
        {"a\r/*\nx\r*/\nb", 7, 4, "a\r\nx\r\nb", 4, 3},
        {"", 0, 0, "/**/", 2, 2},
        {"alpha", 5, 0, "/*alpha*/", 7, 2},
        {"中文", 0, 6, "/*中文*/", 2, 8},
        {"/*alpha*/", 2, 7, "alpha", 0, 5},
        {"/*alpha*/ tail", 3, 5, "alpha tail", 1, 3},
        {"/*alpha*/ tail", 5, 3, "alpha tail", 3, 1},
        {"/*alpha*/ tail", 0, 14, "/*/*alpha*/ tail*/", 2, 16},
        {"/*alpha*/", 9, 9, "/*alpha*//**/", 11, 11},
        {"/*outer /*inner*/ rest*/", 12, 12, "/*outer inner rest*/", 10, 10},
        {"/*outer /*inner*/ rest*/", 4, 12, "/*outer inner rest*/", 4, 10},
        {"/*alpha", 4, 4, "/*al/**/pha", 6, 6},
        {"// /*alpha*/\nnext", 7, 7, "// alpha\nnext", 5, 5},
        {"/** @param x */", 6, 6, "* @param x ", 4, 4},
        {"/*a*//**b*/", 2, 9, "/*/*a*//**b*/*/", 4, 11},
        {"/*a*//*b*/", 0, 0, "a/*b*/", 0, 0},
        {"/*a*//*b*/", 1, 1, "a/*b*/", 0, 0},
        {"/*a*//*b*/", 3, 3, "a/*b*/", 1, 1},
        {"/*a*//*b*/", 4, 4, "a/*b*/", 1, 1},
        {"/*a*//*b*/", 5, 5, "/*a*/b", 5, 5},
        {"/*a*//*b*/", 6, 6, "/*a*/b", 5, 5},
        {"/*a*//*b*/", 9, 9, "/*a*/b", 6, 6},
        {"/*a*//*b*/", 4, 5, "a/*b*/", 1, 1},
        {"/*a*//*b*/", 5, 4, "a/*b*/", 1, 1},
        {"/*a*//*b*/", 5, 6, "/*a*/b", 5, 5},
        {"/*a*//*b*/", 6, 5, "/*a*/b", 5, 5},
        {"/*/abc*/", 2, 2, "/abc", 0, 0},
        {"/*abc/*/", 5, 5, "abc/", 3, 3},
        {"/*/abc/*/", 7, 2, "/abc/", 5, 0},
        {"/*/abc/*/", 0, 9, "/abc/", 0, 5},
        {"/*/abc/*//*x*/", 1, 1, "/abc//*x*/", 0, 0},
        {"/*x*//*/abc/*/", 13, 13, "/*x*//abc/", 10, 10},
        {"//alpha", 3, 3, "//a/**/lpha", 5, 5},
    }};
    for (const char* language : {"C/C++", "JSON"}) {
        Choose(frame, language);
        {
            using enum Scintilla::Message;
            TestEditor::ResetStream(editor, "/*x*/\n中", 7, 7);
            editor->Send(AddSelection, 2, 3);
            editor->Send(Colourise, 0, -1);
            Toggle(frame);
            const auto check = [&] {
                Text(editor, "x\n中", "uncomment only the selected block");
                Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                            editor->Send(GetAnchor) == 1 && editor->Send(GetCurrentPos) == 0 &&
                            editor->Send(GetSelectionNCaret, 0) == 5 && editor->Send(GetSelectionNAnchor, 0) == 5,
                        "removing delimiters repairs a secondary caret inside an untouched character");
            };
            check();
            editor->Send(Undo);
            Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNCaret, 0) == 7 &&
                        editor->Send(GetSelectionNAnchor, 0) == 7 && !editor->Send(GetModify),
                    "Undo restores the secondary byte offset before uncommenting");
            editor->Send(Redo);
            check();
        }
        for (const auto& item : cases) {
            using enum Scintilla::Message;
            TestEditor::ResetStream(editor, item.before, item.anchor, item.caret);
            editor->Send(Colourise, 0, -1);
            Toggle(frame);
            Text(editor, item.after, "original style-dependent insertion or innermost delimiter removal");
            TestEditor::RequireSelection(editor, item.newAnchor, item.newCaret, "original block-comment selection");
            Require(editor->Send(CanUndo) && editor->Send(GetModify), "comment edit creates history");
            editor->Send(Undo);
            Text(editor, item.before, "one Undo restores whole original comment operation");
            TestEditor::RequireSelection(editor, item.anchor, item.caret, "Undo restores original comment endpoints");
            Require(!editor->Send(CanUndo) && !editor->Send(GetModify), "Undo restores save point");
            editor->Send(Redo);
            Text(editor, item.after, "one Redo restores whole comment operation");
            TestEditor::RequireSelection(editor, item.newAnchor, item.newCaret,
                                         "Redo restores block-comment selection");
        }
    }
    for (const auto* language : {"C/C++", "JSON", "Rust", "JavaScript"}) {
        Choose(frame, language);
        for (const auto& item :
             {Case{"// /*a\n/*b*/", 5, 5, "// /*/**/a\n/*b*/", 7, 7},
              Case{"// /*a\r\n// b*/", 5, 5, "// /*/**/a\r\n// b*/", 7, 7},
              Case{"// /*a\r/*b*/", 9, 9, "// /*a\rb", 7, 7}, Case{"/*a\n// b\nc*/", 7, 7, "a\n// b\nc", 5, 5}}) {
            using enum Scintilla::Message;
            TestEditor::ResetStream(editor, item.before, item.anchor, item.caret);
            editor->Send(Colourise, 0, -1);
            Toggle(frame);
            Text(editor, item.after, "line comment boundaries separate independent block markers");
            TestEditor::RequireSelection(editor, item.newAnchor, item.newCaret, "caret follows the edited marker");
            editor->Send(Undo);
            Text(editor, item.before, "Undo restores both comments");
            editor->Send(Redo);
            Text(editor, item.after, "Redo keeps the next comment intact");
        }
    }
    for (const auto* language : {"Rust", "Kotlin Source", "Swift Source"}) {
        Choose(frame, language);
        using enum Scintilla::Message;
        constexpr auto nested = "/*a/*b*/c*/";
        for (const auto& item : {Case{nested, 2, 2, "a/*b*/c", 0, 0}, Case{nested, 8, 8, "a/*b*/c", 6, 6},
                                 Case{nested, 5, 5, "/*abc*/", 3, 3}, Case{nested, 9, 2, "a/*b*/c", 7, 0},
                                 Case{"/*a/*b*//*c*/d*/", 10, 10, "/*a/*b*/cd*/", 8, 8}}) {
            TestEditor::ResetStream(editor, item.before, item.anchor, item.caret);
            editor->Send(Colourise, 0, -1);
            Toggle(frame);
            Text(editor, item.after, "nested comments remove the innermost pair containing the entire selection");
            TestEditor::RequireSelection(editor, item.newAnchor, item.newCaret, "selection follows the nested body");
            editor->Send(Undo);
            Text(editor, item.before, "Undo restores both levels of comment markers");
            TestEditor::RequireSelection(editor, item.anchor, item.caret, "Undo restores the nested selection");
            editor->Send(Redo);
            Text(editor, item.after, "Redo removes only the chosen level");
        }
    }
    Choose(frame, "Web Source Code");
    for (const auto caret : {6, 7, 8, 9, 10, 11}) {
        using enum Scintilla::Message;
        TestEditor::ResetStream(editor, "<!--a--><!--b-->", caret, caret);
        editor->Send(Colourise, 0, -1);
        Toggle(frame);
        Text(editor, caret < 8 ? "a<!--b-->" : "<!--a-->b", "the HTML marker under the caret owns the edit");
        editor->Send(Undo);
        Text(editor, "<!--a--><!--b-->", "Undo restores both adjacent HTML comments");
        TestEditor::RequireSelection(editor, caret, caret, "Undo restores the caret inside the HTML delimiter");
    }
    constexpr std::string_view declaration = "<!DOCTYPE html --alpha-->";
    constexpr auto start = static_cast<intptr_t>(declaration.find("--"));
    constexpr auto end = static_cast<intptr_t>(declaration.rfind('>'));
    for (auto caret = start; caret < end; ++caret) {
        using enum Scintilla::Message;
        TestEditor::ResetStream(editor, declaration.data(), caret, caret);
        editor->Send(Colourise, 0, -1);
        Toggle(frame);
        constexpr auto expected = "<!DOCTYPE html alpha>";
        Text(editor, expected, "identical SGML delimiters are paired within the comment under the caret");
        editor->Send(Undo);
        Text(editor, declaration.data(), "Undo restores the SGML comment");
        TestEditor::RequireSelection(editor, caret, caret, "Undo restores the SGML caret");
        editor->Send(Redo);
        Text(editor, expected, "Redo strips only the original SGML pair");
    }
    std::puts("PASS: empty/reversed/UTF-8 selections, partial/outside ranges, caret/EOF, line/doc styles, innermost "
              "and crossing delimiters, grouped Undo/Redo");
}
void NestedMarkers(EditorControl* editor) {
    using enum SyntaxLanguage;
    using enum Scintilla::Message;
    for (const auto language : {Cangjie, Dart, FSharp, Haskell, Julia, Mathematica, Matlab, Nim, OCaml, Octave,
                                PowerBuilder, Scala, Typst, Wasm}) {
        ApplySyntaxLanguage(*editor, language);
        const auto& syntax = SyntaxFor(language);
        const auto separate = syntax.blockCommentNewLine;
        const std::string separator = separate ? "\n" : "";
        const auto open = syntax.blockCommentOpen + separator;
        const auto close = syntax.blockCommentClose + separator;
        const auto body = "a" + separator + open + "b" + separator + close + "c" + separator;
        const auto input = open + body + close;
        const auto caret = static_cast<intptr_t>(open.size());
        TestEditor::ResetStream(editor, input.c_str(), caret, caret, Scintilla::EndOfLine::Lf);
        editor->Send(Colourise, 0, -1);
        editor->ToggleBlockComments(syntax.blockCommentOpen, syntax.blockCommentClose, syntax.commentStyleLast,
                                    separate);
        Text(editor, body.c_str(), "the active lexer permits nested block markers");
        editor->Send(Undo);
        Text(editor, input.c_str(), "Undo restores nested delimiters and line breaks");
    }
}
void PendingStyles(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Choose(frame, "C/C++");
    std::string body;
    for (int i = 0; i < 2048; ++i)
        body += "some text in a comment\n";
    const auto longComment = "/*" + body + "*/";
    const auto middle = static_cast<intptr_t>(body.size() / 2);
    TestEditor::ResetStream(editor, longComment.c_str(), middle, middle);
    editor->Send(ClearDocumentStyle);
    editor->Send(StartStyling, 0);
    editor->ToggleBlockComments("/*", "*/", SyntaxFor(SyntaxLanguage::Cpp).commentStyleLast);
    Text(editor, body.c_str(), "scan both ways through a long unpainted block comment");
    editor->Send(Undo);
    Text(editor, longComment.c_str(), "one Undo restores both distant markers");
    TestEditor::RequireSelection(editor, middle, middle, "Undo returns to the middle of the comment");
    bool removed = true;
    for (const auto* scheme : {"C/C++", "JSON", "Web Source Code"}) {
        Choose(frame, scheme);
        const bool html = std::string_view(scheme) == "Web Source Code";
        const auto before = html ? "<!--a\nbody\nb--> tail" : "/*a\nbody\nb*/ tail";
        const auto caret = html ? 7 : 5;
        for (const bool partial : {false, true}) {
            TestEditor::ResetStream(editor, before, caret, caret);
            editor->Send(ClearDocumentStyle);
            editor->Send(StartStyling, 0);
            if (partial) editor->Send(Colourise, 0, editor->Send(PositionFromLine, 2));
            Require(editor->Send(GetEndStyled) < editor->Send(GetLength), "closing line is pending");
            NativeSearch::ActivateCommand(frame, frame->GetMenuBar()->FindMenuItem("Edit", "Toggle Block Comment"));
            if (TestEditor::Text(editor) != "a\nbody\nb tail") {
                std::println(stderr, "{} pending block comment (partial={}): [{}]", scheme, partial,
                             TestEditor::Text(editor));
                removed = false;
            }
            editor->Send(Undo);
            Text(editor, before, "Undo restores the unpainted comment");
            TestEditor::RequireSelection(editor, caret, caret, "Undo restores the caret in the unpainted comment");
        }
    }
    Require(removed, "uncomment through a pending closing delimiter before paint");
}
void PausedStyles(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Choose(frame, "C/C++");
    const auto& syntax = SyntaxFor(SyntaxLanguage::Cpp);
    TestEditor::ResetStream(editor, "/*alpha*/", 4, 4);
    editor->Send(Colourise, 0, -1);
    editor->Send(SetLexer, SCLEX_CONTAINER);
    Require(editor->Send(GetStyleIndexAt, 4) != 0, "pausing lexer retains existing comment styles");
    Require(editor->ToggleBlockComments(syntax.blockCommentOpen, syntax.blockCommentClose, syntax.commentStyleLast),
            "public block-comment operation accepts retained styles");
    Text(editor, "alpha", "paused lexer still removes delimiters when current styles classify comment");
    constexpr std::string_view adjacent = "--a----b--";
    constexpr auto second = static_cast<intptr_t>(adjacent.find("--b"));
    for (intptr_t caret = 0; caret < static_cast<intptr_t>(adjacent.size()); ++caret) {
        TestEditor::ResetStream(editor, adjacent.data(), caret, caret);
        editor->Send(StartStyling, 0);
        editor->Send(SetStyling, adjacent.size(), 1);
        editor->ToggleBlockComments("--", "--", 1);
        Text(editor, caret < second ? "a--b--" : "--a--b",
             "one style run can contain multiple non-overlapping pairs of identical markers");
    }
    TestEditor::ResetStream(editor, "/*alpha*/", 4, 4);
    editor->Send(ClearDocumentStyle);
    Require(editor->Send(GetStyleIndexAt, 4) == 0, "paused unstyled fixture has default style");
    Require(editor->ToggleBlockComments(syntax.blockCommentOpen, syntax.blockCommentClose, syntax.commentStyleLast),
            "public block-comment operation accepts pending styles");
    Text(editor, "/*al/**/pha*/", "paused unstyled comment inserts delimiters without forcing highlighting");
    TestEditor::RequireSelection(editor, 6, 6, "paused insertion uses original enclosure selection");
    ApplySyntaxLanguage(*editor, SyntaxLanguage::Cpp);
    std::puts("PASS: public command uses retained or pending styles while highlighting is paused");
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
void ProtectedDelimiters(EditorControl* editor) {
    using enum Scintilla::Message;
    TestEditor::ProtectedStyle style(editor);
    TestEditor::ResetStream(editor, "alpha\nbeta", 4, 2);
    style.Protect(4);
    style.Protect(5);
    editor->ToggleBlockComments("/*", "*/", 0, false, true);
    Require(TestEditor::Text(editor) == "alpha\nbeta" && !editor->Send(CanUndo) &&
                editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Stream),
            "a protected line end blocks the fallback without switching to line selection");
    TestEditor::RequireSelection(editor, 4, 2, "blocked line comment fallback preserves the original stream");
    for (const bool whole : {false, true}) {
        TestEditor::ResetStream(editor, "abcdef", 1, 4);
        style.Protect(3);
        style.Protect(4);
        editor->ToggleBlockComments("/*", "*/", 0, whole);
        Require(TestEditor::Text(editor) == "abcdef" && !editor->Send(CanUndo),
                "protected closing position also blocks insertion of the opening delimiter");
        TestEditor::RequireSelection(editor, 1, 4, "blocked comment preserves the original selection");
        const std::string input = whole ? "  /*\r\nabc\n*/\r\n" : "/*abc*/";
        const auto start = static_cast<intptr_t>(input.find("abc"));
        for (const auto position : {size_t{0}, input.size() - 1}) {
            TestEditor::ResetStream(editor, input.c_str(), start + 3, start);
            editor->Send(StartStyling, 0);
            editor->Send(SetStyling, input.size(), 1);
            style.Protect(position);
            editor->ToggleBlockComments("/*", "*/", TestEditor::ProtectedStyle::locked, whole);
            Require(TestEditor::Text(editor) == input && !editor->Send(CanUndo) && !editor->Send(GetModify),
                    "protection on either delimiter prevents both deletions, including indentation and line endings");
            TestEditor::RequireSelection(editor, start + 3, start,
                                         "blocked uncomment preserves the reversed selection");
        }
    }
}
void Protection(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", "Toggle Block Comment");
    for (const char* language : {"Python", "Plain Text"}) {
        Choose(frame, language);
        TestEditor::ResetStream(editor, "alpha", 0, 5);
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(!frame->GetMenuBar()->IsEnabled(id), "original NoBlockComment disables native menu");
        wxCommandEvent command(wxEVT_MENU, id);
        frame->GetEventHandler()->ProcessEvent(command);
        Text(editor, "alpha", "unavailable block command preserves bytes");
        TestEditor::RequireSelection(editor, 0, 5, "unavailable block command preserves selection");
        Require(!editor->Send(CanUndo) && !editor->Send(GetModify), "unavailable command preserves history");
    }
    Choose(frame, "C/C++");
    TestEditor::RequireThinRectangleUnchanged(
        editor,
        [&] {
            Require(!editor->ToggleBlockComments("/*", "*/", 0, false, true),
                    "line comment fallback rejects a thin rectangle before expanding to whole lines");
        },
        "fallback block insertion preserves thin rectangular carets");
    {
        RectangleFeedback feedback;
        TestEditor::RequireThinRectangleUnchanged(
            editor, [&] { Toggle(frame); }, "block insertion preserves thin rectangular carets");
        Require(feedback.count == 1, "block insertion warns for a thin rectangle");
    }
    TestEditor::ResetStream(editor, "alpha", 0, 5);
    Toggle(frame);
    editor->Send(Undo);
    editor->Send(SetSel, 0, 5);
    editor->Send(SetReadOnly, 1);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame->GetMenuBar()->IsEnabled(id), "original block-comment menu remains available in read-only mode");
    Toggle(frame);
    Text(editor, "alpha", "core protects read-only insertion bytes");
    TestEditor::RequireSelection(editor, 2, 5, "read-only enclosure retains original selection repair");
    Require(!editor->Send(CanUndo) && !editor->Send(CanRedo) && !editor->Send(GetModify),
            "read-only mode suppresses undo/redo availability and retains save point");
    Require(editor->Send(GetStatus) == static_cast<intptr_t>(std::to_underlying(Scintilla::Status::OutsideDocument)),
            "original host reports rejected out-of-range suffix through message status");
    editor->Send(SetStatus, static_cast<uintptr_t>(std::to_underlying(Scintilla::Status::Ok)));
    editor->Send(SetReadOnly, 0);
    Require(editor->Send(CanRedo), "read-only insertion preserves pending redo after unlocking");
    TestEditor::ResetStream(editor, "/*alpha*/", 4, 4);
    editor->Send(Colourise, 0, -1);
    editor->Send(SetReadOnly, 1);
    Toggle(frame);
    Text(editor, "/*alpha*/", "core protects read-only removal bytes");
    TestEditor::RequireSelection(editor, 4, 4, "read-only removal retains core selection");
    Require(!editor->Send(CanUndo) && !editor->Send(GetModify), "read-only removal preserves history");
    TestEditor::ResetStream(editor, "/*中文*/", 3, 3);
    editor->Send(Colourise, 0, -1);
    editor->Send(SetReadOnly, 1);
    Toggle(frame);
    Text(editor, "/*中文*/", "read-only removal retains complete characters");
    TestEditor::RequireSelection(editor, 3, 3, "rejected removal preserves the original byte offset");
    TestEditor::ResetStream(editor, "alpha\nbeta", 0, 5);
    Toggle(frame);
    editor->Send(Undo);
    editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
    editor->Send(SetRectangularSelectionAnchor, 0);
    editor->Send(SetRectangularSelectionCaret, 7);
    Require(!editor->ToggleBlockComments("/*", "*/", 0, false, true),
            "line comment fallback cannot collapse a multi-row rectangle to its main row");
    RectangleFeedback feedback;
    Toggle(frame);
    Require(feedback.count == 1, "rectangle insertion reports original unsupported enclosure");
    Text(editor, "alpha\nbeta", "rectangle rejection preserves bytes");
    Require(!editor->Send(CanUndo) && editor->Send(CanRedo) && !editor->Send(GetModify) &&
                editor->Send(GetRectangularSelectionAnchor) == 0 && editor->Send(GetRectangularSelectionCaret) == 7,
            "rectangle rejection preserves history, save point, pending redo and selection");
    TestEditor::ResetStream(editor, "/*alpha\nbeta*/");
    editor->Send(Colourise, 0, -1);
    editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
    editor->Send(SetRectangularSelectionAnchor, 2);
    editor->Send(SetRectangularSelectionCaret, 10);
    Toggle(frame);
    Text(editor, "alpha\nbeta", "original uncomment runs before rectangular enclosure rejection");
    Require(feedback.count == 1 && editor->Send(SelectionIsRectangle),
            "rectangle removal keeps original mode without feedback");
    std::puts(
        "PASS: original language availability, read-only selection/history and rectangle insertion/removal behavior");
}
void MultipleSelections(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Choose(frame, "C/C++");
    TestEditor::ResetStream(editor, "alpha beta", 0, 5);
    editor->Send(AddSelection, 10, 6);
    editor->Send(SetMainSelection, 0);
    Toggle(frame);
    Text(editor, "/*alpha*/ beta", "enclosure edits main selection");
    Require(editor->Send(GetSelections) == 1, "original enclosure resets to one selection");
    TestEditor::RequireSelection(editor, 2, 7, "main enclosure selection");
    TestEditor::ResetStream(editor, "/*alpha*/ beta", 4, 4);
    editor->Send(AddSelection, 14, 10);
    editor->Send(SetMainSelection, 0);
    editor->Send(Colourise, 0, -1);
    Toggle(frame);
    Text(editor, "alpha beta", "uncomment removes main enclosing comment");
    Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNAnchor, 1) == 6 &&
                editor->Send(GetSelectionNCaret, 1) == 10,
            "original deletion preserves and adjusts additional selections");
    TestEditor::RequireSelection(editor, 2, 2, "uncomment main caret adjustment");
    TestEditor::ResetStream(editor, "a /*中文*/", 0, 1);
    editor->Send(AddSelection, 5, 8);
    editor->Send(Colourise, 0, -1);
    Toggle(frame);
    Text(editor, "a 中文", "removal keeps the text of both ranges");
    TestEditor::RequireSelection(editor, 8, 2, "reversed main range expands to complete characters");
    Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                editor->Send(GetSelectionNAnchor, 0) == 0 && editor->Send(GetSelectionNCaret, 0) == 1,
            "adjusting the main range preserves the secondary selection");
    std::puts("PASS: original operation-specific multiple-selection behavior");
}
void SavedBytes(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const auto directory = TestFiles::TemporaryDirectory("wxnotepad-block-comment");
    std::filesystem::create_directory(directory);
    struct Fixture {
        const char* name;
        FileEncoding encoding;
        std::string before;
        std::string after;
    };
    const std::array<Fixture, 3> fixtures = {{
        {"utf8", FileEncoding::Utf8, "\x{ef}\x{bb}\x{bf}中文\r\nB\nlast", "\x{ef}\x{bb}\x{bf}/*中文\r\nB\nlast*/"},
        {"gbk", FileEncoding::Gbk, "\x{d6}\x{d0}\x{ce}\x{c4}\rB\r\nlast\n",
         "/*\x{d6}\x{d0}\x{ce}\x{c4}\rB\r\nlast\n*/"},
        {"utf16", FileEncoding::Utf16Le,
         std::string("\x{ff}\x{fe}\x{2d}\x{4e}\x{87}\x{65}\x{0d}\0\x{0a}\0\x{42}\0", 12),
         std::string("\x{ff}\x{fe}/\0*\0\x{2d}\x{4e}\x{87}\x{65}\x{0d}\0\x{0a}\0\x{42}\0*\0/\0", 20)},
    }};
    for (const char* extension : {"cpp", "json"}) {
        for (const auto& fixture : fixtures) {
            using enum SaveStatus;
            using enum Scintilla::Message;
            const auto path = directory / (std::string(fixture.name) + "." + extension);
            TestFiles::WriteBytes(path, fixture.before);
            editor->Send(SetSavePoint);
            Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened,
                    "open block-comment fixture through application");
            editor->Send(SelectAll);
            Toggle(frame);
            Require(frame->Save().status == Saved && TestFiles::Bytes(path) == fixture.after,
                    "block insertion Save preserves independent encoded/BOM/mixed-EOL bytes");
            editor->Send(Undo);
            Require(frame->Save().status == Saved && TestFiles::Bytes(path) == fixture.before,
                    "one insertion Undo saves original bytes");
            editor->Send(Redo);
            Require(frame->Save().status == Saved && TestFiles::Bytes(path) == fixture.after,
                    "one insertion Redo saves commented bytes");
            editor->Send(Colourise, 0, -1);
            Toggle(frame);
            Require(frame->Save().status == Saved && TestFiles::Bytes(path) == fixture.before,
                    "styled block removal Save restores original independent bytes");
            editor->Send(Undo);
            Require(frame->Save().status == Saved && TestFiles::Bytes(path) == fixture.after,
                    "one removal Undo saves commented bytes");
            editor->Send(Redo);
            Require(frame->Save().status == Saved && TestFiles::Bytes(path) == fixture.before,
                    "one removal Redo saves original bytes");
        }
    }
    std::filesystem::remove_all(directory);
    std::puts("PASS: C++/JSON insertion/removal and Undo/Redo save independent UTF-8 BOM, GBK and UTF-16LE BOM bytes "
              "with mixed EOLs and final newline");
}
void NativeKey(EditorControl* editor, bool shift = false, bool alt = false) {
#ifdef __WXMSW__
    const bool handled = NativeSearch::WindowsShortcut(
        editor, 'Q', {{VK_CONTROL, 0x80}, {VK_SHIFT, shift ? 0x80 : 0}, {VK_MENU, alt ? 0x80 : 0}});
    Require(handled || shift || alt, "native Ctrl+Q accelerator is handled");
#else
    wxString focusFile;
    NativeKeys::FocusEditor(static_cast<EditorFrame*>(wxGetTopLevelParent(editor)), "wxnotepad", focusFile);
    bool received = false;
    wxEvtHandler observer;
    observer.Bind(wxEVT_KEY_UP, [&received](wxKeyEvent& event) {
        if (event.GetKeyCode() == 'Q') received = true;
        event.Skip();
    });
    editor->PushEventHandler(&observer);
    {
        wxFFile request(focusFile, "wb");
        request.Write(wxString("key:ctrl+") + (shift ? "shift+" : "") + (alt ? "alt+" : "") + "q");
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!received && std::chrono::steady_clock::now() < deadline) {
        wxYield();
        wxMilliSleep(10);
    }
    editor->PopEventHandler(false);
    Require(received, "native private-display Q release reaches editor");
#endif
    wxYield();
}
void Keys(EditorFrame* frame) {
    auto* editor = frame->Editor();
    for (const char* language : {"C/C++", "JSON"}) {
        TestSyntax::SelectScheme(frame, language, NativeSearch::Command);
        TestEditor::ResetStream(editor, "alpha", 0, 5);
        NativeKey(editor);
        Require(TestEditor::Text(editor) == "/*alpha*/", "native Ctrl+Q uses language block delimiters");
        editor->Send(Scintilla::Message::Colourise, 0, -1);
        NativeKey(editor);
        Require(TestEditor::Text(editor) == "alpha", "native Ctrl+Q removes styled comment");
        NativeKey(editor, true);
        NativeKey(editor, false, true);
        Require(TestEditor::Text(editor) == "alpha", "Shift or Alt added to Ctrl+Q leaves comments unchanged");
    }
    std::puts("PASS: native Ctrl+Q and exact Shift/Alt modifiers for C++ and JSON");
}
class BlockCommentsApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        settings_->values = OriginalSettings{};
        settings_->values.warnLineEndings = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "native block-comment view is presented before menu and keyboard actions");
                TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
                auto* editor = frame->Editor();
                TestEditor::ResetStream(editor, "alpha", 0, 5);
                const int id = frame->GetMenuBar()->FindMenuItem("Edit", "Toggle Block Comment");
                Require(id != wxNOT_FOUND, "Edit menu exposes Toggle Block Comment");
                NativeSearch::Command(frame, id);
                Require(TestEditor::Text(editor) == "/*alpha*/", "C++ selection uses original block delimiters");
                TestEditor::RequireSelection(editor, 2, 7, "selected content remains selected");
                TestEditor::ResetStream(editor, "/*alpha*/", 4, 4);
                editor->Send(Scintilla::Message::Colourise, 0, -1);
                NativeSearch::Command(frame, id);
                Require(TestEditor::Text(editor) == "alpha",
                        "caret inside styled comment removes enclosing delimiters");
                TestEditor::RequireSelection(editor, 2, 2, "uncomment uses core selection adjustment");
                Keys(frame);
                Cases(frame);
                NestedMarkers(frame->Editor());
                PendingStyles(frame);
                PausedStyles(frame);
                ProtectedDelimiters(editor);
                Protection(frame);
                MultipleSelections(frame);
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
wxIMPLEMENT_APP(BlockCommentsApp);
