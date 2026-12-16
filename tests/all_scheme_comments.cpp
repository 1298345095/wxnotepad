#include "syntax_menu_helpers.h"
#include "diagnostics/print.h"
#include "editor_test_helpers.h"
#include "native_search_helpers.h"
#include "settings/settings_store.h"
#include <wx/app.h>
#include <wx/menu.h>
#include <memory>
#include <print>
#include <string>
#include <utility>

namespace {
void Require(bool value, const char* message) {
    if (!value) throw TestEditor::Failure(message);
}
void Text(EditorControl* editor, const char* expected, const char* message) {
    const auto actual = TestEditor::Text(editor);
    if (actual != expected)
        DiagnosticPrint::Print(stderr, "Expected comment text <{}>; actual <{}>\n", expected, actual);
    Require(actual == expected, message);
}
void Choose(EditorFrame* frame, int originalSchemeId) {
    const auto language = SyntaxFromOriginalSchemeId(originalSchemeId);
    Require(language.has_value(), "original comment scheme is reachable");
    TestSyntax::SelectScheme(frame, LanguageName(*language), NativeSearch::Command);
}
void Toggle(EditorFrame* frame, bool block) {
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", block ? "Toggle Block Comment" : "Toggle Line Comment");
    Require(id != wxNOT_FOUND, "comment command is in the Edit menu");
    NativeSearch::Command(frame, id);
}
void NewlineComments(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    struct Fixture {
        int schemeId;
        const char* commented;
        intptr_t anchor;
        intptr_t caret;
        const char* toggled;
        intptr_t toggledAnchor;
        intptr_t toggledCaret;
    };
    // Literal expectations follow pinned EditEncloseSelectionNewLine and the
    // original scheme identities; no catalog delimiter derives the answers.
    constexpr Fixture fixtures[] = {
        {39, "#cs\nalpha\n#ce\n", 4, 9, "alpha\n", 0, 5},
        {42, "\\begin{comment}\nalpha\n\\end{comment}\n", 16, 21,
         "\\begin{comment}\n\\begin{comment}\nalpha\n\\end{comment}\n\n\\end{comment}\n", 32, 37},
        {74, "comment {\nalpha\n}\n", 10, 15, "alpha\n", 0, 5},
        {57, "@ignore\nalpha\n@end ignore\n", 8, 13, "@ignore\n@ignore\nalpha\n@end ignore\n\n@end ignore\n", 16, 21},
        {40, "%{\nalpha\n%}\n", 3, 8, "alpha\n", 0, 5},
    };
    for (const auto& fixture : fixtures) {
        Choose(frame, fixture.schemeId);
        TestEditor::ResetStream(editor, "alpha", 0, 5, Scintilla::EndOfLine::Lf);
        Toggle(frame, true);
        Text(editor, fixture.commented, "original block markers occupy separate full lines");
        TestEditor::RequireSelection(editor, fixture.anchor, fixture.caret, "original newline block selection");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "alpha" && !editor->Send(GetModify) && !editor->Send(CanUndo),
                "newline block insertion is one undo restoring save point");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == fixture.commented, "newline block insertion is one redo");
        editor->Send(Colourise, 0, -1);
        Toggle(frame, true);
        // Independent pinned original capture: original-lf-comments.json.
        // LaTeX/Texinfo delimiter styles prevent removal, so they wrap again.
        Text(editor, fixture.toggled, "styled newline toggle matches the independently captured original");
        TestEditor::RequireSelection(editor, fixture.toggledAnchor, fixture.toggledCaret,
                                     "styled newline toggle retains original selection");
        editor->Send(Undo);
        Text(editor, fixture.commented, "one undo restores the first newline comment");
        TestEditor::RequireSelection(editor, fixture.anchor, fixture.caret, "newline toggle undo selection");
        editor->Send(Redo);
        Text(editor, fixture.toggled, "one redo restores the second original newline toggle");
        TestEditor::RequireSelection(editor, fixture.toggledAnchor, fixture.toggledCaret,
                                     "newline toggle redo selection");
    }
}
void ContextComments(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    struct Fixture {
        int schemeId;
        const char* source;
        intptr_t start;
        intptr_t end;
        bool block;
        const char* commented;
    };
    // These contexts are the original switch cases in EditToggleCommentLine
    // and EditToggleCommentBlock: line state for Inno/Vim, style for PHP.
    constexpr Fixture fixtures[] = {
        {47, "[Code]\nvalue\n", 7, 12, false, "[Code]\n// value\n"},
        {47, "[Setup]\nvalue\n", 8, 13, false, "[Setup]\n; value\n"},
        {47, "[Code]\nvalue\n", 7, 12, true, "[Code]\n{value}\n"},
        {59, "vim9script\nvar value = 1\n", 11, 24, false, "vim9script\n# var value = 1\n"},
        {59, "let value = 1\n", 0, 13, false, "\" let value = 1\n"},
        {29, "<?php\n$value = 1;\n", 6, 17, false, "<?php\n// $value = 1;\n"},
        {29, "<?php\n$value = 1;\n", 6, 17, true, "<?php\n/*$value = 1;*/\n"},
    };
    for (const auto& fixture : fixtures) {
        Choose(frame, fixture.schemeId);
        TestEditor::ResetStream(editor, fixture.source, fixture.start, fixture.end, Scintilla::EndOfLine::Lf);
        editor->Send(Colourise, 0, -1);
        Toggle(frame, fixture.block);
        Text(editor, fixture.commented, "comment command uses original current context");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == fixture.source && !editor->Send(GetModify) && !editor->Send(CanUndo),
                "context comment is one undo restoring original source and save point");
    }
}
void CommentsBeforePaint(EditorFrame* frame) {
    using enum Scintilla::Message;
    using enum SyntaxLanguage;
    auto* editor = frame->Editor();
    struct Fixture {
        SyntaxLanguage language;
        const char* before;
        const char* after;
        bool block = false;
    };
    bool matched = true;
    for (const auto& item :
         {Fixture{Html, "<script>\nrun();", "<script>\n// run();"}, Fixture{Html, "<style>\np{}", "<style>\n/*p{}*/"},
          Fixture{Php, "<?php\nrun();", "<?php\n/*run();*/", true},
          Fixture{InnoSetup, "[Code]\nvalue", "[Code]\n// value"},
          Fixture{Vim, "vim9script\nvar x = 1", "vim9script\n# var x = 1"}}) {
        TestSyntax::SelectScheme(frame, LanguageName(item.language), NativeSearch::Command);
        TestEditor::ResetStream(editor, item.before);
        editor->Send(SetSel, editor->Send(PositionFromLine, 1), editor->Send(GetLength));
        editor->Send(ClearDocumentStyle);
        editor->Send(StartStyling, 0);
        Toggle(frame, item.block);
        if (TestEditor::Text(editor) != item.after) {
            std::println(stderr, "comment before paint expected [{}] got [{}]", item.after, TestEditor::Text(editor));
            matched = false;
        }
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == item.before && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "one Undo restores the unpainted source");
    }
    Require(matched, "comment markers use the language at the selection before the next paint");
}
void CommentsAtDocumentEnd(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    struct Fixture {
        SyntaxLanguage language;
        const char* before;
        const char* line;
        const char* block;
    };
    using enum SyntaxLanguage;
    constexpr Fixture fixtures[] = {
        {Php, "<?php\nrun();", "<?php\n// run();", "<?php\nrun();/**/"},
        {Php, "<?php\nrun();\n", "<?php\nrun();\n//", "<?php\nrun();\n/**/"},
        {Php, "<?php\n?>\nfooter", "<?php\n?>\n<!--footer-->", "<?php\n?>\nfooter<!---->"},
        {Html, "<script>\nrun();", "<script>\n// run();", "<script>\nrun();/**/"},
        {Html, "<style>\np{}", "<style>\n/*p{}*/", "<style>\np{}/**/"},
        {Html, "<script></script>\ntext", "<script></script>\n<!--text-->", "<script></script>\ntext<!---->"},
    };
    for (const auto& fixture : fixtures) {
        TestSyntax::SelectScheme(frame, LanguageName(fixture.language), NativeSearch::Command);
        for (const bool block : {false, true}) {
            TestEditor::ResetStream(editor, fixture.before, 0, 0);
            editor->Send(Colourise, 0, -1);
            const auto end = editor->Send(GetLength);
            editor->Send(GotoPos, end);
            Toggle(frame, block);
            Text(editor, block ? fixture.block : fixture.line, "comments at EOF use the final character's language");
            editor->Send(Undo);
            Text(editor, fixture.before, "Undo restores the last line");
            TestEditor::RequireSelection(editor, end, end, "Undo restores the caret at EOF");
        }
    }
}

void LineCommentFallback(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestSyntax::SelectScheme(frame, LanguageName(SyntaxLanguage::Html), NativeSearch::Command);
    for (const auto& [anchor, caret] : {std::pair{0, 7}, std::pair{7, 2}}) {
        const char* original = "alpha\r\nbeta\r\nnext";
        TestEditor::ResetStream(editor, original, anchor, caret);
        editor->Send(Colourise, 0, -1);
        Toggle(frame, false);
        Text(editor, "<!--alpha-->\r\nbeta\r\nnext", "line comments exclude an unselected following HTML line");
        TestEditor::RequireSelection(editor, anchor < caret ? 4 : 9, anchor < caret ? 9 : 4,
                                     "the enclosed line retains the stream direction");
        editor->Send(Undo);
        Text(editor, original, "one undo restores the HTML source");
        TestEditor::RequireSelection(editor, anchor, caret, "undo restores the original stream endpoints");
        editor->Send(Redo);
        Text(editor, "<!--alpha-->\r\nbeta\r\nnext", "redo leaves the following line outside the comment");
    }
    TestEditor::ResetStream(editor, "alpha\n\nnext", 0, 6);
    editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
    Toggle(frame, false);
    Text(editor, "<!--alpha\n-->\nnext", "an explicitly selected empty line belongs inside the HTML comment");
    TestEditor::ResetStream(editor, "alpha\nbeta", 6, 6);
    Toggle(frame, false);
    Text(editor, "alpha\n<!--beta-->", "a caret at the start of the next line comments that line");
}

void MarkerLikeText(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Choose(frame, 39);
    constexpr auto adjacent = "#cs\na\n#ce\n#cs\nb\n#ce\n";
    for (const bool second : {false, true}) {
        const auto line = second ? 3 : 0;
        const std::string_view text = adjacent;
        const auto start = second ? text.rfind("#cs") : 0;
        for (const std::string_view delimiter : {"#cs", "#ce"}) {
            const auto marker = static_cast<intptr_t>(text.find(delimiter, start));
            for (intptr_t offset = 0; offset < static_cast<intptr_t>(delimiter.size()); ++offset) {
                const auto caret = marker + offset;
                TestEditor::ResetStream(editor, adjacent, caret, caret, Scintilla::EndOfLine::Lf);
                editor->Send(Colourise, 0, -1);
                const auto body = editor->Send(MarkerAdd, line + 1, 0);
                const auto check = [&] {
                    Text(editor, second ? "#cs\na\n#ce\nb\n" : "a\n#cs\nb\n#ce\n",
                         "a caret within a standalone marker removes only the containing block");
                    Require(editor->Send(MarkerLineFromHandle, body) == line, "uncomment preserves the body bookmark");
                };
                Toggle(frame, true);
                check();
                editor->Send(Undo);
                Text(editor, adjacent, "Undo restores both standalone markers");
                TestEditor::RequireSelection(editor, caret, caret, "Undo restores the caret inside the marker");
                Require(editor->Send(MarkerLineFromHandle, body) == line + 1 && !editor->Send(CanUndo),
                        "one Undo restores the bookmarked body to its original line");
                editor->Send(Redo);
                check();
                editor->Send(MarkerDeleteHandle, body);
            }
        }
    }
    constexpr auto spaced = "#cs  \nalpha\n  #ce  \nnext";
    for (const auto caret : {16, 17, 18}) {
        TestEditor::ResetStream(editor, spaced, caret, caret, Scintilla::EndOfLine::Lf);
        editor->Send(Colourise, 0, -1);
        Toggle(frame, true);
        Text(editor, "alpha\nnext", "trailing whitespace belongs to the standalone closing marker");
        editor->Send(Undo);
        Text(editor, spaced, "Undo restores the whitespace around both markers");
    }
    const auto check = [&](const std::string& body) {
        const std::string original = "#cs\r\n" + body + "#ce\r\nnext";
        const auto start = static_cast<intptr_t>(original.find("alpha"));
        TestEditor::ResetStream(editor, original.c_str(), start + 5, start, Scintilla::EndOfLine::CrLf);
        editor->Send(Colourise, 0, -1);
        Toggle(frame, true);
        const bool retained = TestEditor::Text(editor) == body + "next";
        if (!retained) std::println(stderr, "Uncommented text: <{}>", TestEditor::Text(editor));
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == original && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "one Undo restores the original delimiter lines and body");
        return retained;
    };
    const bool opening = check("#csharp\r\nalpha\r\n");
    const bool closing = check("alpha\r\n#ceiling\r\n");
    const bool inlineText = check("about #cs\r\nalpha\r\nabout #ce\r\n");
    Require(opening && closing && inlineText, "only complete standalone delimiters can remove whole lines");
}

void WholeLineBlocks(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Choose(frame, 39);
    for (const std::string_view block : {"#cs\nalpha\n#ce\n", "  #cs\r\nalpha\n  #ce\r\n", "#cs\ralpha\n#ce  \r"}) {
        const auto input = std::string(block) + "next";
        const auto end = static_cast<intptr_t>(block.size());
        for (const bool reverse : {false, true}) {
            const auto anchor = reverse ? end : 0;
            const auto caret = reverse ? 0 : end;
            TestEditor::ResetStream(editor, input.c_str(), anchor, caret, Scintilla::EndOfLine::Lf);
            editor->Send(Colourise, 0, -1);
            Toggle(frame, true);
            Text(editor, "alpha\nnext", "a complete selection includes the closing marker's line ending");
            TestEditor::RequireSelection(editor, reverse ? 6 : 0, reverse ? 0 : 6, "the body stays selected");
            editor->Send(Undo);
            Text(editor, input.c_str(), "Undo restores both marker lines with their original separators");
            TestEditor::RequireSelection(editor, anchor, caret, "Undo restores the complete comment selection");
            editor->Send(Redo);
            Text(editor, "alpha\nnext", "Redo retains the line after the closing marker");
        }
    }
    constexpr std::string_view beyond = "#cs\nalpha\n#ce\nnext";
    const auto pastMarker = static_cast<intptr_t>(beyond.find("next") + 1);
    TestEditor::ResetStream(editor, beyond.data(), 0, pastMarker, Scintilla::EndOfLine::Lf);
    editor->Send(Colourise, 0, -1);
    Toggle(frame, true);
    Text(editor, "#cs\n#cs\nalpha\n#ce\nn\n#ce\next", "selection beyond the marker line encloses the entire range");
    editor->Send(Undo);
    Text(editor, beyond.data(), "Undo restores both the existing comment and the following text");
    struct Fixture {
        const char* text;
        intptr_t anchor;
        intptr_t caret;
        const char* commented;
        Scintilla::EndOfLine mode = Scintilla::EndOfLine::Lf;
    };
    constexpr Fixture fixtures[] = {
        {"\nalpha\n\nnext", 0, 1, "#cs\r\n\nalpha\n#ce\r\n\nnext", Scintilla::EndOfLine::Cr},
        {"alpha\nnext", 0, 0, "#cs\nalpha\n#ce\nnext"},
        {"alpha\n\nnext", 6, 6, "alpha\n#cs\n\n#ce\nnext"},
        {"alpha\n\nnext", 0, 6, "#cs\nalpha\n\n#ce\nnext"},
        {"alpha\r\n\r\nnext", 7, 0, "#cs\nalpha\r\n\r\n#ce\nnext"},
    };
    for (const auto& fixture : fixtures) {
        TestEditor::ResetStream(editor, fixture.text, fixture.anchor, fixture.caret, fixture.mode);
        editor->SelectLines();
        const auto anchor = editor->Send(GetAnchor);
        const auto caret = editor->Send(GetCurrentPos);
        Toggle(frame, true);
        Text(editor, fixture.commented, "whole-line blocks retain each selected line break inside the markers");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == fixture.text && !editor->Send(CanUndo),
                "one undo removes both standalone markers");
        TestEditor::RequireSelection(editor, anchor, caret, "undo restores the original whole-line endpoints");
        editor->Send(Redo);
        Text(editor, fixture.commented, "redo restores the complete block");
        editor->Send(Colourise, 0, -1);
        Toggle(frame, true);
        Text(editor, fixture.text, "removing whole-line markers restores the original separators");
    }
}

void NewlineBoundaries(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Choose(frame, 39);
    for (const auto& [mode, markers] : {std::pair{Scintilla::EndOfLine::Cr, "#cs\r#ce\r\n"},
                                        {Scintilla::EndOfLine::Lf, "#cs\n#ce\n"},
                                        {Scintilla::EndOfLine::CrLf, "#cs\r\n#ce\r\n"}}) {
        constexpr auto original = "p\n\n\nq";
        const auto commented = std::string("p\n") + markers + "\n\nq";
        TestEditor::ResetStream(editor, original, 2, 2, mode);
        const auto blank = editor->Send(MarkerAdd, 1, 0);
        const auto next = editor->Send(MarkerAdd, 2, 0);
        const auto check = [&](bool enclosed) {
            Text(editor, enclosed ? commented.c_str() : original,
                 "adjacent markers preserve both original blank lines");
            const auto line = enclosed ? 3 : 1;
            Require(editor->Send(MarkerLineFromHandle, blank) == line &&
                        editor->Send(MarkerLineFromHandle, next) == line + 1,
                    "the original empty row and its neighbour keep their bookmarks");
        };
        Toggle(frame, true);
        check(true);
        editor->Send(Undo);
        check(false);
        editor->Send(Redo);
        check(true);
        editor->Send(Colourise, 0, -1);
        Toggle(frame, true);
        check(false);
        editor->Send(Undo);
        check(true);
        editor->Send(Redo);
        check(false);
        editor->Send(MarkerDeleteHandle, blank);
        editor->Send(MarkerDeleteHandle, next);
    }
    struct Fixture {
        Scintilla::EndOfLine eol;
        const char* text;
        intptr_t anchor;
        intptr_t caret;
        const char* commented;
        intptr_t newAnchor;
        intptr_t newCaret;
    };
    constexpr Fixture fixtures[] = {
        {Scintilla::EndOfLine::Lf, "abcdef", 2, 4, "ab\n#cs\ncd\n#ce\nef", 7, 9},
        {Scintilla::EndOfLine::Cr, "abcdef", 4, 2, "ab\r#cs\rcd\r#ce\ref", 9, 7},
        {Scintilla::EndOfLine::CrLf, "abcdef", 2, 4, "ab\r\n#cs\r\ncd\r\n#ce\r\nef", 9, 11},
        {Scintilla::EndOfLine::Lf, "", 0, 0, "#cs\n#ce\n", 4, 4},
        {Scintilla::EndOfLine::Lf, "alpha", 2, 2, "al\n#cs\n\n#ce\npha", 7, 7},
        {Scintilla::EndOfLine::Lf, "中xy", 1, 3, "#cs\n中\n#ce\nxy", 4, 7},
        {Scintilla::EndOfLine::Lf, "alpha\r\nnext", 6, 0, "#cs\nalpha\r\n#ce\nnext", 11, 4},
        {Scintilla::EndOfLine::Lf, "alpha\r\nnext", 6, 6, "alpha\r\n#cs\n#ce\nnext", 11, 11},
        {Scintilla::EndOfLine::Cr, "\nalpha\n\nnext", 0, 7, "#cs\r\n\nalpha\n#ce\r\n\nnext", 5, 12},
        {Scintilla::EndOfLine::Cr, "\nnext", 0, 0, "#cs\r#ce\r\n\nnext", 4, 4},
    };
    for (const auto& fixture : fixtures) {
        TestEditor::ResetStream(editor, fixture.text, fixture.anchor, fixture.caret, fixture.eol);
        Toggle(frame, true);
        Text(editor, fixture.commented, "original partial-line and empty newline insertion");
        TestEditor::RequireSelection(editor, fixture.newAnchor, fixture.newCaret,
                                     "original newline caret and reversed selection adjustment");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == fixture.text && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "partial-line newline insertion remains one undo");
    }
    for (const auto input : {"a\r#cs\n\n#ce\nb", "a\r#cs\n#ce\n\nb"}) {
        TestEditor::ResetStream(editor, input, 6, 6, Scintilla::EndOfLine::Lf);
        editor->Send(Colourise, 0, -1);
        Toggle(frame, true);
        Text(editor, "a\r\n\nb", "uncomment preserves an empty row inside or after the block");
        TestEditor::RequireSelection(editor, 3, 3, "whole-line uncomment keeps the caret outside CRLF");
        editor->Send(Undo);
        Text(editor, input, "one Undo restores the original delimiters and separators");
        TestEditor::RequireSelection(editor, 6, 6, "Undo restores caret between the markers");
        editor->Send(Redo);
        TestEditor::RequireSelection(editor, 3, 3, "Redo keeps the caret outside CRLF");
    }
    constexpr auto mixed = "a\r#cs\n\nx\r#ce\r\n\nb";
    TestEditor::ResetStream(editor, mixed, 8, 7, Scintilla::EndOfLine::Lf);
    editor->Send(Colourise, 0, -1);
    Toggle(frame, true);
    Text(editor, "a\r\n\nx\r\n\nb", "neither delimiter consumes a neighboring blank row");
    TestEditor::RequireSelection(editor, 5, 4, "the reversed selection follows the uncommented text");
    editor->Send(Undo);
    Text(editor, mixed, "Undo restores LF and CRLF delimiter endings together");
    editor->Send(Redo);
    Text(editor, "a\r\n\nx\r\n\nb", "Redo preserves both blank rows");
    TestEditor::RequireSelection(editor, 5, 4, "Redo keeps the reversed selection on the body");
    TestEditor::ResetStream(editor, "  #cs\nalpha\n #ce\nnext", 6, 11, Scintilla::EndOfLine::Lf);
    editor->Send(Colourise, 0, -1);
    Toggle(frame, true);
    Require(TestEditor::Text(editor) == "alpha\nnext", "newline removal includes delimiter indentation and EOL");
    TestEditor::RequireSelection(editor, 0, 5, "indented newline removal selection");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "  #cs\nalpha\n #ce\nnext" && !editor->Send(GetModify),
            "both indented delimiter lines are restored by one undo");
    TestEditor::ResetStream(editor, "alpha", 0, 5, Scintilla::EndOfLine::Lf);
    editor->Send(SetReadOnly, 1);
    Toggle(frame, true);
    Require(TestEditor::Text(editor) == "alpha" && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "newline enclosure uses original core read-only protection");
    TestEditor::RequireSelection(editor, 4, 5, "read-only newline enclosure retains original selection repair");
    editor->Send(SetReadOnly, 0);
    editor->Send(SetStatus, static_cast<uintptr_t>(std::to_underlying(Scintilla::Status::Ok)));
}
void LineMarkerBoundaries(EditorControl* editor) {
    using enum Scintilla::Message;
    // Pinned Edit.cpp::EditToggleLineComments uses _strnicmp and the trailing
    // marker space requires an ASCII control/space boundary when uncommenting.
    TestEditor::ResetStream(editor, "DNL alpha", 4, 4);
    Require(editor->ToggleLineComments("dnl ", false), "case-insensitive line comment accepted");
    Require(TestEditor::Text(editor) == "alpha", "original m4 marker is case insensitive");
    TestEditor::RequireSelection(editor, 0, 0, "original case-insensitive removal caret");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "DNL alpha" && !editor->Send(GetModify),
            "marker removal is one undo restoring original spelling and save point");
    TestEditor::ResetStream(editor, "dnlvalue", 0, 8);
    Require(editor->ToggleLineComments("dnl ", false), "mandatory-space marker accepted");
    Require(TestEditor::Text(editor) == "dnl dnlvalue", "original m4 marker requires a whitespace boundary");
    TestEditor::ResetStream(editor, "--value", 0, 7);
    Require(editor->ToggleLineComments("-- ", false), "SQL mandatory-space marker accepted");
    Require(TestEditor::Text(editor) == "-- --value", "original SQL marker requires a whitespace boundary");
    TestEditor::ResetStream(editor, "dnl\talpha", 0, 9);
    Require(editor->ToggleLineComments("dnl ", false), "tab boundary is accepted");
    Require(TestEditor::Text(editor) == "\talpha", "only one literal pad space is removed");
}
class AllSchemeCommentsApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        settings_->values = OriginalSettings{};
        settings_->values.warnLineEndings = false;
        auto* frame = new EditorFrame(settings_.get());
        CallAfter([this, frame] {
            try {
                NewlineComments(frame);
                ContextComments(frame);
                CommentsBeforePaint(frame);
                CommentsAtDocumentEnd(frame);
                LineCommentFallback(frame);
                WholeLineBlocks(frame);
                NewlineBoundaries(frame);
                MarkerLikeText(frame);
                LineMarkerBoundaries(frame->Editor());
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
wxIMPLEMENT_APP(AllSchemeCommentsApp);
