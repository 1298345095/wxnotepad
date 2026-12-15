#include "diagnostics/print.h"
#include "native_search_helpers.h"
#include "native_key_helpers.h"
#include "syntax_menu_helpers.h"
#include "syntax/syntax_catalog.h"
#include "file_helpers.h"
#include "native_transform_helpers.h"
#include <array>
#include <fstream>
#include <sstream>
#include <tuple>
#include <utility>
#include <wx/menu.h>
#include <stdexcept>

namespace {
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
using enum Scintilla::Message;
constexpr std::array referenceLanguages = {
    SyntaxLanguage::Css,        SyntaxLanguage::Scss,       SyntaxLanguage::Less,
    SyntaxLanguage::Hss,        SyntaxLanguage::JavaScript, SyntaxLanguage::Jsx,
    SyntaxLanguage::TypeScript, SyntaxLanguage::Tsx,        SyntaxLanguage::Json};
constexpr std::array names = {"Css", "Scss", "Less", "Hss", "JavaScript", "Jsx", "TypeScript", "Tsx", "Json"};
std::string Unhex(const std::string& value) {
    if (value == "-") return {};
    return TestFiles::Unhex(value);
}
void Choose(EditorFrame* frame, SyntaxLanguage language) {
    const auto label = LanguageName(language);
    TestSyntax::WithSchemeOptions(label, [frame, &label] { TestSyntax::SelectScheme(frame, label); });
}
int Command(EditorFrame* frame, bool pretty) {
    return frame->GetMenuBar()->FindMenuItem("Tools", pretty ? "CSS/JS/JSON Pretty" : "CSS/JS/JSON Compress");
}
void UseTabs(EditorFrame* frame, bool tabs) {
    if (bool(frame->Editor()->Send(GetUseTabs)) != tabs) {
        const int id = frame->GetMenuBar()->FindMenuItem("Settings", "Insert Tabs as Spaces");
        Require(id != wxNOT_FOUND, "actual indentation setting is available");
        NativeSearch::Command(frame, id);
    }
    Require(bool(frame->Editor()->Send(GetUseTabs)) == tabs, "actual setting applies to the formatter's editor");
}
struct State {
    std::string bytes;
    intptr_t anchor, caret;
    bool modified, undo, redo;
    intptr_t selections, main, mode;
};
State ReadState(std::istringstream& row) {
    State state;
    Require(bool(row >> state.bytes >> state.anchor >> state.caret >> state.modified >> state.undo >> state.redo >>
                 state.selections >> state.main >> state.mode),
            "read frozen original formatter state");
    return state;
}
void Check(EditorControl* editor, State state) {
    auto expected = Unhex(state.bytes);
    const auto insertSpace = [&](size_t gap) {
        expected.insert(gap, 1, ' ');
        if (state.anchor > static_cast<intptr_t>(gap)) ++state.anchor;
        if (state.caret > static_cast<intptr_t>(gap)) ++state.caret;
    };
    // The original compressor joins binary signs to prefix operators.
    // Keep the independent capture and account for the two required spaces.
    if (expected.starts_with("a++ +++b;a-- ---b;")) {
        insertSpace(expected.find("+++") + 1);
        insertSpace(expected.find("---") + 1);
    }
    // The captured formatter turns this media condition into an and() function.
    // Pretty also splits the nested :not() pseudo-class. Keep captures frozen.
    if (expected.starts_with("@media screen and(min-width:")) {
        insertSpace(expected.find('('));
        if (const auto selector = expected.find("a: not([class]):hover"); selector != std::string::npos) {
            const auto space = selector + 2;
            expected.erase(space, 1);
            if (state.anchor > static_cast<intptr_t>(space)) --state.anchor;
            if (state.caret > static_cast<intptr_t>(space)) --state.caret;
        }
    }
    // Original Pretty inserts a text node before {foo} and a newline
    // after it. Keep the captured bytes intact on disk.
    if (expected.starts_with("<div a = 'x y'> {") && expected.ends_with("</div>")) {
        const auto oldEnd = static_cast<intptr_t>(expected.size());
        expected = "<div a = 'x y'>{foo}</div>";
        if (state.anchor == oldEnd) state.anchor = static_cast<intptr_t>(expected.size());
        if (state.caret == oldEnd) state.caret = static_cast<intptr_t>(expected.size());
    }
    const auto actual = TestEditor::Text(editor);
    if (actual != expected) std::println(stderr, "Formatter bytes: expected [{}], actual [{}]", expected, actual);
    Require(actual == expected, "formatter matches expected bytes");
    TestEditor::RequireSelection(editor, state.anchor, state.caret, "formatter matches expected anchor/caret");
    Require(bool(editor->Send(GetModify)) == state.modified && bool(editor->Send(CanUndo)) == state.undo &&
                bool(editor->Send(CanRedo)) == state.redo,
            "original modified/save-point and single Undo/Redo result");
    Require(editor->Send(GetSelections) == state.selections && editor->Send(GetMainSelection) == state.main &&
                editor->Send(GetSelectionMode) == state.mode,
            "original selection shape, count and main selection");
}
void CheckCssSpacing(EditorFrame* frame, const std::string& input, const auto& valid) {
    auto* editor = frame->Editor();
    const auto check = [&](intptr_t first, intptr_t last) {
        for (const bool pretty : {false, true}) {
            TestEditor::ResetStream(editor, input.c_str(), last, first);
            NativeSearch::Command(frame, Command(frame, pretty));
            const auto actual = TestEditor::Text(frame);
            if (!valid(actual))
                std::println(stderr, "CSS {} {}..{} produced <{}>", pretty ? "Pretty" : "Compress", first, last,
                             actual);
            Require(valid(actual), "CSS formatting preserves required token separators");
            if (actual != input) editor->Send(Undo);
            Require(TestEditor::Text(frame) == input && !editor->Send(CanUndo), "one Undo restores the CSS input");
        }
    };
    check(0, 0);
    constexpr std::string_view gap = "   ";
    for (auto pos = input.find(gap); pos != input.npos; pos = input.find(gap, pos + gap.size())) {
        const auto start = static_cast<intptr_t>(pos);
        const auto end = static_cast<intptr_t>(pos + gap.size());
        check(start, end);
        check(0, end);
        check(start, static_cast<intptr_t>(input.size()));
    }
}
void CssEscapedCharacters(EditorFrame* frame) {
    auto* editor = frame->Editor();
    Choose(frame, SyntaxLanguage::Css);
    bool correct = true;
    for (const auto* selector :
         {R"(.a\ b)",       R"(.a\+b)",      R"(.a\>b)",      R"(.a\,b)",   R"(.a\;b)",        R"(.a\!b)",
          R"(.a\~b)",       R"(.a\  b)",     R"(.a\\ b)",     R"(.a\+ b)",  R"(.\31  .child)", R"(.\31  b)",
          R"(.\000031  b)", R"(.a\20  #id)", R"(.\31 2)",     R"(.\31 .b)", ".\\31\n .child",  ".\\31\r b",
          ".\\31\r\n #id",  ".\\31\t b",     ".\\31\f .child"}) {
        const std::string input = std::string(selector) + " { color : red; }";
        using enum Scintilla::EndOfLine;
        const auto eol = input.contains("\r\n") ? CrLf : input.contains('\r') ? Cr : Lf;
        const auto check = [&](const std::string& source, size_t start, size_t end) {
            for (const bool pretty : {false, true}) {
                TestEditor::ResetStream(editor, source.c_str(), end, start, eol);
                NativeSearch::Command(frame, Command(frame, pretty));
                const auto actual = TestEditor::Text(frame);
                if (!actual.contains(selector)) {
                    std::println(stderr, "CSS {} {}..{} changed <{}> to <{}>", pretty ? "Pretty" : "Compress", start,
                                 end, selector, actual);
                    correct = false;
                }
                if (actual != source) editor->Send(Undo);
                Require(TestEditor::Text(frame) == source && !editor->Send(CanUndo), "Undo restores escaped CSS");
            }
        };
        // Leave a compressible gap on either side so each cut exercises a replacement.
        const std::string prefix = "a,    ";
        const auto prefixed = prefix + input;
        for (size_t cut = 0; cut < std::string_view(selector).size(); ++cut) {
            check(input, cut, cut ? input.size() : 0);
            check(prefixed, 0, prefix.size() + cut);
        }
    }
    Require(correct, "CSS escaped characters remain part of the selector");
}
void CssDescendantTypes(EditorFrame* frame) {
    Choose(frame, SyntaxLanguage::Css);
    for (const std::string selector :
         {":is([open] a:hover)", ":is(* a:hover)", ":is(:not(.gone) a:hover)", ":not([hidden] span)", ":has([open] a)",
          ":is([open] *)", ":is([open] :hover)", "[open] \\61", "* \\61", ":not(.gone) \\61", "[hidden] |a",
          "section |a", "* |a", ":is([open] |a)", "[open] svg|a", ":is([open] svg|a)", "section |*"}) {
        auto spaced = selector;
        spaced.insert(selector.find(' '), 2, ' ');
        CheckCssSpacing(frame, "@media print { " + spaced + " { color : red; } }",
                        [&](const std::string& text) { return text.contains(selector) || text.contains(spaced); });
    }
    for (const std::string selector : {"svg|a", "[lang|=en]", "col||td"}) {
        CheckCssSpacing(frame, selector + " { color : red; }", [&](const std::string& text) {
            return text.starts_with(selector) || (selector == "col||td" && text.starts_with("col || td"));
        });
    }
}
void CssNestedSelectors(EditorFrame* frame) {
    auto* editor = frame->Editor();
    Choose(frame, SyntaxLanguage::Css);
    bool correct = true;
    for (const std::string selector :
         {"a::before", "button::after", "a ::before", "a:not(button:hover)", "div:is(a:focus)", "a:has(span:hover)",
          ":where(a:hover)", "a:\\68 over", "a :is(b :focus)", "a:hover::before", ":is(a:not(b:hover):focus)"}) {
        const std::string prefix = "@media print {    ";
        const auto input = prefix + selector + " { color : red; } }";
        for (const bool pretty : {false, true}) {
            for (const auto end :
                 {size_t{0}, prefix.size() + selector.find(':') + 1, prefix.size() + selector.size()}) {
                TestEditor::ResetStream(editor, input.c_str(), end, 0);
                NativeSearch::Command(frame, Command(frame, pretty));
                const auto actual = TestEditor::Text(editor);
                if (!actual.contains(selector)) {
                    std::println(stderr, "Nested CSS {} {} changed <{}> to <{}>", pretty, end, selector, actual);
                    correct = false;
                }
                if (actual != input) editor->Send(Undo);
                Require(TestEditor::Text(editor) == input && !editor->Send(CanUndo), "undo restores the CSS selector");
            }
        }
    }
    Require(correct, "nested CSS pseudo selectors keep their colons");
    CheckCssSpacing(frame, "@media print { a:is(b   :focus) { color:red; } }", [](const std::string& text) {
        return text.contains("a:is(b :focus)") || text.contains("a:is(b   :focus)");
    });
    for (const auto function : {"selector", "SELECTOR"}) {
        const auto input = std::string("@supports ") + function + "(a:hover) { a { color:red; } }";
        CheckCssSpacing(frame, input, [](const std::string& text) { return text.contains("(a:hover)"); });
    }
    TestEditor::ResetStream(editor, "@media (orientation:landscape) and (width:40em) { a { color:red; } }");
    NativeSearch::Command(frame, Command(frame, true));
    const auto media = TestEditor::Text(editor);
    Require(media.contains("orientation: landscape") && media.contains("width: 40em"),
            "media conditions retain property spacing");
}
void PrettyAfterLineComment(EditorFrame* frame) {
    auto* editor = frame->Editor();
    bool correct = true;
    for (const auto& [language, source] : {
             std::pair{SyntaxLanguage::JavaScript, "const x=value // note\n.toString();"},
             std::pair{SyntaxLanguage::JavaScript, "fn(x // note\n, y);"},
             std::pair{SyntaxLanguage::JavaScript, "fn(x // note\n);"},
             std::pair{SyntaxLanguage::JavaScript, "const x=1 // note\n;run();"},
             std::pair{SyntaxLanguage::JavaScript, "let    x // note\n= 1;"},
             std::pair{SyntaxLanguage::JavaScript, "const x={a // note\n:1};"},
             std::pair{SyntaxLanguage::Json, "{\"x\":1 // note\n,\"y\":2}"},
             std::pair{SyntaxLanguage::Scss, "a {color:red // note\n;display:block;}"},
         }) {
        Choose(frame, language);
        using enum Scintilla::EndOfLine;
        for (const auto& [mode, eol] : {std::pair{Lf, "\n"}, std::pair{CrLf, "\r\n"}, std::pair{Cr, "\r"}}) {
            std::string input(source);
            const auto lineEnd = input.find('\n');
            const auto punctuation = input[lineEnd + 1];
            input.replace(lineEnd, 1, eol);
            TestEditor::ResetStream(editor, input.c_str(), 0, 0, mode);
            NativeSearch::Command(frame, Command(frame, true));
            const auto actual = TestEditor::Text(frame);
            const auto comment = std::string("// note") + eol;
            const auto pos = actual.find(comment);
            const auto next = pos == actual.npos ? actual.npos : actual.find_first_not_of(" \t", pos + comment.size());
            if (next == actual.npos || actual[next] != punctuation) {
                std::println(stderr, "Pretty swallowed punctuation after a line comment: <{}>", actual);
                correct = false;
            }
            if (actual != input) editor->Send(Undo);
            Require(TestEditor::Text(frame) == input && !editor->Send(CanUndo), "Undo restores the line comment");
        }
    }
    Require(correct, "Pretty retains the newline before punctuation after a line comment");
}
void CssSlashBeforeLineComment(EditorFrame* frame) {
    auto* editor = frame->Editor();
    bool correct = true;
    for (const auto language : {SyntaxLanguage::Scss, SyntaxLanguage::Less}) {
        Choose(frame, language);
        const std::string input = "a { font: 16px /   // note\n1.5 sans-serif; }";
        const auto gap = input.find("   ");
        const auto comment = input.find("//");
        for (const auto start : {size_t{0}, gap}) {
            for (const auto end : {comment, comment + 4, input.size()}) {
                for (const bool pretty : {false, true}) {
                    TestEditor::ResetStream(editor, input.c_str(), end, start, Scintilla::EndOfLine::Lf);
                    NativeSearch::Command(frame, Command(frame, pretty));
                    const auto actual = TestEditor::Text(frame);
                    const bool keepComment = pretty || end < input.size();
                    const bool separated = keepComment ? actual.contains("/ // note") || actual.contains("/   // note")
                                                       : actual.contains("/1.5");
                    if (!separated || !actual.contains("1.5 sans-serif")) {
                        std::println(stderr, "CSS {} {}..{} merged a slash with a comment in <{}>",
                                     pretty ? "Pretty" : "Compress", start, end, actual);
                        correct = false;
                    }
                    if (actual != input) editor->Send(Undo);
                    Require(TestEditor::Text(frame) == input && !editor->Send(CanUndo), "Undo restores the CSS slash");
                }
            }
        }
    }
    Require(correct, "a slash separating CSS values stays outside a line comment");
}
void Availability(EditorFrame* frame) {
    auto* bar = frame->GetMenuBar();
    const int parent = bar->FindMenuItem("Tools", "Web Tools");
    Require(parent != wxNOT_FOUND, "original Web Tools submenu is present");
    const auto* web = bar->FindItem(parent)->GetSubMenu();
    Require(web && web->GetMenuItemCount() >= 2 && web->FindItemByPosition(0)->GetId() == Command(frame, false) &&
                web->FindItemByPosition(1)->GetId() == Command(frame, true),
            "original Compress/Pretty hierarchy and order");
    for (const auto& syntax : SyntaxCatalog()) {
        Choose(frame, syntax.language);
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        const bool enabled = std::ranges::find(referenceLanguages, syntax.language) != referenceLanguages.end() &&
                             syntax.language != SyntaxLanguage::TypeScript && syntax.language != SyntaxLanguage::Tsx;
        if (bar->IsEnabled(Command(frame, false)) != enabled || bar->IsEnabled(Command(frame, true)) != enabled)
            std::println(stderr, "Availability: scheme={} expected={} Compress={} Pretty={}", syntax.name, enabled,
                         bar->IsEnabled(Command(frame, false)), bar->IsEnabled(Command(frame, true)));
        Require(bar->IsEnabled(Command(frame, false)) == enabled && bar->IsEnabled(Command(frame, true)) == enabled,
                "only original CodePretty-capable schemes enable the commands");
    }
}
void ProtectedFormatting(EditorFrame* frame) {
    Choose(frame, SyntaxLanguage::JavaScript);
    auto* editor = frame->Editor();
    const std::string input = "a/* keep */+b;";
    for (const bool whole : {true, false}) {
        TestEditor::ResetStream(editor, input.c_str(), whole ? 0 : input.size(), 0);
        editor->Send(Colourise, 0, input.size());
        const auto comment = editor->Send(GetStyleIndexAt, 4);
        Require(comment != editor->Send(GetStyleIndexAt, 0), "the comment has its own style");
        editor->Send(StyleSetChangeable, comment, 0);
        editor->Send(TextHeight);
        NativeSearch::Command(frame, Command(frame, false));
        Require(TestEditor::Text(editor) == input && !editor->Send(GetModify) && !editor->Send(CanUndo),
                "compression preserves protected comments in a selection or the whole document");
        editor->Send(StyleSetChangeable, comment, 1);
        editor->Send(TextHeight);
        NativeSearch::Command(frame, Command(frame, false));
        Require(TestEditor::Text(editor) == "a+b;", "the same comment can be compressed after unlocking");
    }
}
void PartialCharacters(EditorFrame* frame) {
    Choose(frame, SyntaxLanguage::JavaScript);
    auto* editor = frame->Editor();
    for (const bool pretty : {true, false}) {
        const auto input = pretty ? "x; 中=文;" : "x/*中文*/;";
        const auto end = pretty ? 10 : 9;
        const auto command = Command(frame, pretty);
        TestEditor::ResetStream(editor, input, end, 3);
        NativeSearch::Command(frame, command);
        const auto expected = TestEditor::Text(editor);
        const auto anchor = editor->Send(GetAnchor);
        const auto caret = editor->Send(GetCurrentPos);
        Require(expected != input, "the complete UTF-8 formatting sample changes the document");
        TestEditor::ResetStream(editor, input, end - 1, 4);
        NativeSearch::Command(frame, command);
        Require(TestEditor::Text(editor) == expected, "partial UTF-8 formatting matches the complete characters");
        TestEditor::RequireSelection(editor, anchor, caret, "formatting keeps the complete result selected");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == input && !editor->Send(CanUndo), "one Undo restores the UTF-8 sample");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == expected, "Redo preserves complete UTF-8 characters");
    }
}

void ScriptHeader(EditorFrame* frame) {
    auto* editor = frame->Editor();
    Choose(frame, SyntaxLanguage::JavaScript);
    for (const auto eol : {"\n", "\r", "\r\n"}) {
        const std::string header = std::string("#!/usr/bin/env -S node --no-warnings") + eol;
        const auto input = header + "/* remove */ const x = 1;";
        const auto expected = header + "const x=1;";
        for (const bool selected : {false, true}) {
            TestEditor::ResetStream(editor, input.c_str(), selected ? input.size() : 0, 0);
            NativeSearch::Command(frame, Command(frame, false));
            Require(TestEditor::Text(editor) == expected,
                    "compression preserves the interpreter line and its separator");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == input && !editor->Send(CanUndo), "undo restores the script body");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == expected, "redo keeps the script executable");
        }
    }
    constexpr auto header = "#!/usr/bin/env node";
    TestEditor::ResetStream(editor, header);
    NativeSearch::Command(frame, Command(frame, false));
    Require(TestEditor::Text(editor) == header && !editor->Send(CanUndo), "a header alone has nothing to compress");
}

void UnicodeCommentTemplates(EditorFrame* frame) {
    auto* editor = frame->Editor();
    Choose(frame, SyntaxLanguage::JavaScript);
    for (const char* separator : {"\xe2\x80\xa8", "\xe2\x80\xa9"}) {
        const std::string prefix = "x   =  1;// note";
        const auto suffix = std::string(separator) + "const t=`one\n    two   words`;";
        const auto script = prefix + suffix;
        for (const bool pretty : {false, true}) {
            for (const auto start : {size_t{0}, prefix.size() - 2, script.find("    two")}) {
                TestEditor::ResetStream(editor, script.c_str(), start, start ? script.size() : 0);
                NativeSearch::Command(frame, Command(frame, pretty));
                const auto actual = TestEditor::Text(editor);
                Require(actual.ends_with(suffix), "Unicode comment terminators preserve raw multiline template text");
                if (!start) Require(actual != script, "the code preceding the line comment is still formatted");
                if (actual == script) {
                    Require(!editor->Send(CanUndo), "skipping an ambiguous range leaves history untouched");
                    continue;
                }
                editor->Send(Undo);
                Require(TestEditor::Text(editor) == script && !editor->Send(CanUndo), "undo restores the template");
                editor->Send(Redo);
                Require(TestEditor::Text(editor) == actual, "redo preserves template spacing");
            }
            for (const auto& before :
                 {std::string("/*") + separator + "*/\n", std::string("const s='") + separator + "';\n"}) {
                const auto input = before + "x    =     1;";
                TestEditor::ResetStream(editor, input.c_str(), before.size(), input.size());
                NativeSearch::Command(frame, Command(frame, pretty));
                const auto actual = TestEditor::Text(editor);
                Require(actual.starts_with(before) && actual != input,
                        "a separator in a block comment or string permits formatting the next selection");
            }
        }
    }
}

void PrettyUnarySigns(EditorFrame* frame) {
    auto* editor = frame->Editor();
    Choose(frame, SyntaxLanguage::JavaScript);
    for (const auto* expression : {"+ +y", "- -y", "+ ++y", "- --y", "+ +1", "- -1"}) {
        const std::string source = std::string("const x=") + expression + ";";
        for (const bool selected : {false, true}) {
            TestEditor::ResetStream(editor, source.c_str(), selected ? source.size() - 1 : 0, 0);
            NativeSearch::Command(frame, Command(frame, true));
            const auto actual = TestEditor::Text(editor);
            Require(actual.contains(expression) && actual != source, "Pretty keeps unary signs separate");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == source && !editor->Send(CanUndo), "Undo restores unary signs");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == actual, "Redo keeps unary signs separate");
        }
    }
}
void PrettyPartialTemplates(EditorFrame* frame) {
    auto* editor = frame->Editor();
    Choose(frame, SyntaxLanguage::JavaScript);
    bool correct = true;
    for (const std::string suffix : {"tail", "${y}", "\\n", "", "  text"}) {
        const std::string source = "const result=tag`head${x+1}" + suffix + "`;";
        const auto dollar = source.find('$');
        const auto afterBrace = source.find('}') + 1;
        for (const auto start : {dollar, dollar + 1, dollar + 2}) {
            for (const auto end : {afterBrace, source.size()}) {
                TestEditor::ResetStream(editor, source.c_str(), end, start);
                NativeSearch::Command(frame, Command(frame, true));
                const auto actual = TestEditor::Text(editor);
                if (!actual.contains("tag`head${x + 1}" + suffix + "`")) {
                    std::println(stderr, "Pretty {}..{} changed <{}> to <{}>", start, end, source, actual);
                    correct = false;
                }
                editor->Send(Undo);
                Require(TestEditor::Text(editor) == source && !editor->Send(CanUndo), "undo restores the template");
                editor->Send(Redo);
                Require(TestEditor::Text(editor) == actual, "redo keeps the literal suffix");
            }
        }
    }
    Require(correct, "partial Pretty preserves the literal following an interpolation");
}
void PrettyJsxChildren(EditorFrame* frame) {
    auto* editor = frame->Editor();
    Choose(frame, SyntaxLanguage::Jsx);
    bool correct = true;
    for (const std::string body : {"{name}", "Hi {name} world", "({name})", "{a}{name}!", "<br/>{name} end",
                                   "{name}<b>!</b>", " {name}  ", "{name}!"}) {
        const auto markup = "<p>" + body + "</p>";
        const auto input = "const view=" + markup + ";";
        const auto open = input.find("{name}");
        const auto close = open + std::string_view("{name}").size();
        for (const auto& [start, end] : {std::pair{size_t{0}, size_t{0}}, std::pair{open, input.size()},
                                         std::pair{size_t{0}, close}, std::pair{open, close}}) {
            TestEditor::ResetStream(editor, input.c_str(), end, start, Scintilla::EndOfLine::Lf);
            NativeSearch::Command(frame, Command(frame, true));
            const auto actual = TestEditor::Text(editor);
            if (!actual.contains(markup)) {
                std::println(stderr, "JSX Pretty {}..{} changed <{}> to <{}>", start, end, markup, actual);
                correct = false;
            }
            if (actual == input) continue;
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == input && !editor->Send(CanUndo), "undo restores JSX children");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == actual, "redo preserves JSX child spacing");
        }
    }
    Require(correct, "Pretty preserves JSX text next to child expressions");
    TestEditor::ResetStream(editor, "const view=<p>{n+1} items <b>{n+2}</b></p>;");
    NativeSearch::Command(frame, Command(frame, true));
    Require(TestEditor::Text(editor).contains("<p>{n + 1} items <b>{n + 2}</b></p>"),
            "Pretty still formats JavaScript expressions inside nested JSX");
}
void TemplateContinuations(EditorFrame* frame) {
    auto* editor = frame->Editor();
    bool correct = true;
    for (const auto language : {SyntaxLanguage::JavaScript, SyntaxLanguage::Jsx}) {
        Choose(frame, language);
        for (const auto eol : {"\n", "\r", "\r\n"}) {
            const std::string line = std::string("one\\") + eol + "two";
            for (const auto& literal : {"String.raw`" + line + "`", "tag`" + line + "${x}`", "<p>" + line + "</p>",
                                        "<p title='" + line + "'/>", "<p title=\"" + line + "\"/>"}) {
                if (literal.starts_with('<') && language != SyntaxLanguage::Jsx) continue;
                const std::string input = "const result   =   " + literal + ";";
                TestEditor::ResetStream(editor, input.c_str());
                NativeSearch::Command(frame, Command(frame, false));
                const auto result = TestEditor::Text(editor);
                if (!result.contains(line) || result == input) {
                    std::println(stderr, "Compressed literal <{}> to <{}>", literal, result);
                    correct = false;
                }
                editor->Send(Undo);
                Require(TestEditor::Text(editor) == input, "undo restores the original literal");
                editor->Send(Redo);
                Require(TestEditor::Text(editor) == result, "redo preserves literal line endings");
            }
        }
    }
    Require(correct, "compression must keep raw template and JSX backslashes and line endings");
}

void PartialComments(EditorFrame* frame) {
    auto* editor = frame->Editor();
    bool correct = true;
    for (const auto& [language, marked, expected] : {
             std::tuple{SyntaxLanguage::JavaScript, "[x   = 1;/* keep\n]run(); */", "x=1;/* keep\nrun(); */"},
             std::tuple{SyntaxLanguage::Json, "[{ \"x\": 1 }/* keep\r\n]true */", "{\"x\":1}/* keep\r\ntrue */"},
             std::tuple{SyntaxLanguage::Css, "[a { color: red; }/* keep\r].b {} */", "a{color:red;}/* keep\r.b {} */"},
             std::tuple{SyntaxLanguage::JavaScript, "/* no[te */const  x = 1;]", "/* note */const x=1;"},
             std::tuple{SyntaxLanguage::JavaScript, "[const  x = 1;/* no]te */", "const x=1;/* note */"},
             std::tuple{SyntaxLanguage::JavaScript, "/* a *[/let  x = 1;/]* b */", "/* a */let x=1;/* b */"},
             std::tuple{SyntaxLanguage::JavaScript, "/* a */[/* b */let  x = 1;]", "/* a */let x=1;"},
             std::tuple{SyntaxLanguage::JavaScript, "/[*/ note */let  x = 1;]", "/*/ note */let x=1;"},
             std::tuple{SyntaxLanguage::JavaScript, "/*[/ note */let  x = 1;]", "/*/ note */let x=1;"},
             std::tuple{SyntaxLanguage::JavaScript, "/* a /[/* b */let  x = 1;]", "/* a //* b */let x=1;"},
             std::tuple{SyntaxLanguage::JavaScript, "[let  x = 1;/*/ no]te */", "let x=1;/*/ note */"},
             std::tuple{SyntaxLanguage::JavaScript, "[let  x = 1;/*/]/* b */", "let x=1;/*//* b */"},
             std::tuple{SyntaxLanguage::Css, "/*[/ note */a { color: red; }]", "/*/ note */a{color:red;}"},
             std::tuple{SyntaxLanguage::Json, "[{ \"x\": 1 }/*/ no]te */", "{\"x\":1}/*/ note */"},
             std::tuple{SyntaxLanguage::JavaScript, "/* a *[ gap ]/ disabled(); */", "/* a * gap / disabled(); */"},
             std::tuple{SyntaxLanguage::Css, "/* a *[ gap ]/ .hidden {} */", "/* a * gap / .hidden {} */"},
             std::tuple{SyntaxLanguage::Json, "/* a *[ gap ]/ false */ true", "/* a * gap / false */ true"},
             std::tuple{SyntaxLanguage::JavaScript, "/* a *[ gap ]b */", "/* a *b */"},
             std::tuple{SyntaxLanguage::JavaScript, "[x  = a /   /* no]te */ b;", "x=a/ /* note */ b;"},
             std::tuple{SyntaxLanguage::JavaScript, "x = a /[   /* no]te */ b;", "x = a / /* note */ b;"},
             std::tuple{SyntaxLanguage::JavaScript, "[x  = a /   // no]te\nb;", "x=a/ // note\nb;"},
             std::tuple{SyntaxLanguage::JavaScript, "x = a /[   // no]te\nb;", "x = a / // note\nb;"},
             std::tuple{SyntaxLanguage::JavaScript, "[x  = a /   /* omit */ /* no]te */ b;", "x=a/ /* note */ b;"},
             std::tuple{SyntaxLanguage::Css, "/* a[bc */a { color: red; }]", "/* abc */a{color:red;}"},
             std::tuple{SyntaxLanguage::Css, "div/* a[bc */   .card { color: red; }]",
                        "div/* abc */ .card{color:red;}"},
             std::tuple{SyntaxLanguage::Css, "[div   /* a]bc */.card{}", "div /* abc */.card{}"},
             std::tuple{SyntaxLanguage::Css, "div/* a[bc */.card { color: red; }]", "div/* abc */.card{color:red;}"},
             std::tuple{SyntaxLanguage::Css, "a { border: 1px/* a[bc */   solid red; }]",
                        "a { border: 1px/* abc */ solid red;}"},
             std::tuple{SyntaxLanguage::Json, "[{ \"x\": 1 }/* a]bc */", "{\"x\":1}/* abc */"},
             std::tuple{SyntaxLanguage::JavaScript, "[let  x = 1;// no]te\nrun();", "let x=1;// note\nrun();"},
             std::tuple{SyntaxLanguage::JavaScript, "[let  x = 1;/]/ note", "let x=1;// note"},
             std::tuple{SyntaxLanguage::JavaScript, "[let  x = 1;// TODO: re]view", "let x=1;// TODO: review"},
             std::tuple{SyntaxLanguage::JavaScript, "[let  x = 1;// TO]DO: review", "let x=1;// TODO: review"},
             std::tuple{SyntaxLanguage::JavaScript, "// TO[DO: review\nlet  x = 1;]", "// TODO: review\nlet x=1;"},
             std::tuple{SyntaxLanguage::JavaScript, "/* TO[DO: review */let  x = 1;]", "/* TODO: review */let x=1;"},
             std::tuple{SyntaxLanguage::JavaScript, "// n[ote\r\nlet  x = 1;]", "// note\r\nlet x=1;"},
             std::tuple{SyntaxLanguage::JavaScript, "// one\n[// two\nlet  x = 1;]", "// one\nlet x=1;"},
             std::tuple{SyntaxLanguage::Scss, "// no[te\na { color: red; }]", "// note\na{color:red;}"},
             std::tuple{SyntaxLanguage::Json, "// n[ote\n{ \"x\": 1 }]", "// note\n{\"x\":1}"},
             std::tuple{SyntaxLanguage::Json, "[{ \"x\": 1 }// n]ote", "{\"x\":1}// note"},
         }) {
        Choose(frame, language);
        std::string input(marked);
        const auto start = input.find('[');
        input.erase(start, 1);
        const auto end = input.find(']');
        input.erase(end, 1);
        TestEditor::ResetStream(editor, input.c_str(), end, start);
        editor->Send(ClearDocumentStyle);
        editor->Send(StartStyling, 0);
        NativeSearch::Command(frame, Command(frame, false));
        const auto actual = TestEditor::Text(editor);
        if (actual != expected) {
            std::println(stderr, "Compressed <{}> to <{}>, expected <{}>", marked, actual, expected);
            correct = false;
        }
        if (input == expected) Require(!editor->Send(CanUndo), "unchanged comments create no undo step");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == input && !editor->Send(CanUndo), "Undo restores partial comments");
        if (input != expected) {
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == expected, "Redo keeps partial comment delimiters");
        }
    }
    Require(correct, "compression retains delimiters and line endings of partially selected comments");
}

void LongPartialComments(EditorFrame* frame) {
    auto* editor = frame->Editor();
    Choose(frame, SyntaxLanguage::JavaScript);
    std::string prefix = "/*";
    for (int line = 0; line < 4096; ++line)
        prefix += "a long block comment\n";
    for (const auto& [left, right, retained] : {
             std::tuple{"continued", " still */", " still */"},
             std::tuple{"*/", "/* drop */", ""},
             std::tuple{"*//", "*/ note */", "*/ note */"},
             std::tuple{"*//*", "/ note */", "/ note */"},
             std::tuple{"*", "/", "/"},
             std::tuple{"*//**/", "/* drop */", ""},
         }) {
        const auto before = prefix + left;
        const auto input = before + right + "let  x = 1;";
        const auto expected = before + retained + "let x=1;";
        TestEditor::ResetStream(editor, input.c_str(), input.size(), before.size());
        editor->Send(Colourise, 0, input.size());
        editor->FormatCode(CodeFormatting::Compress, SyntaxFor(SyntaxLanguage::JavaScript));
        Require(TestEditor::Text(editor) == expected, "partial compression honors long adjacent comment boundaries");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == input && !editor->Send(CanUndo), "undo restores long partial comments");
    }
}
void FormatBookmarks(EditorFrame* frame) {
    auto* editor = frame->Editor();
    Choose(frame, SyntaxLanguage::JavaScript);
    const auto format = [&](const std::string& compact, const std::string& pretty, bool expand) {
        const auto& input = expand ? compact : pretty;
        const auto& expected = expand ? pretty : compact;
        const auto row = compact.find('\n') == compact.npos ? 0 : 1;
        for (const bool whole : {false, true}) {
            const auto anchor = whole ? 3 : static_cast<intptr_t>(input.size());
            const auto caret = whole ? 3 : 0;
            TestEditor::ResetStream(editor, input.c_str(), anchor, caret, Scintilla::EndOfLine::Lf);
            const auto marker = editor->Send(MarkerAdd, row, 0);
            editor->Send(SetStatus, std::to_underlying(Scintilla::Status::RegEx));
            NativeSearch::Command(frame, Command(frame, expand));
            const auto check = [&](const std::string& text) {
                if (TestEditor::Text(editor) != text)
                    std::println(stderr, "Pretty {}, whole {}, expected {:?}, actual {:?}", expand, whole, text,
                                 TestEditor::Text(editor));
                Require(TestEditor::Text(editor) == text, "formatting produces the expected code and line breaks");
                Require(editor->Send(MarkerLineFromHandle, marker) == row,
                        "formatting keeps the final code row bookmarked");
            };
            check(expected);
            TestEditor::RequireSelection(editor, whole ? 0 : expected.size(), 0,
                                         "formatting keeps the command selection");
            editor->Send(Undo);
            check(input);
            TestEditor::RequireSelection(editor, anchor, caret, "Undo restores the original selection");
            Require(!editor->Send(CanUndo), "the complete formatting operation undoes in one step");
            editor->Send(Redo);
            check(expected);
            editor->Send(MarkerDeleteHandle, marker);
        }
    };
    for (const bool expand : {false, true}) {
        format("const s=`a\nb`+1", "const s = `a\nb` + 1", expand);
        format("const s=`a\nb`+1;", "const s = `a\nb` + 1;\n", expand);
        format("const s=1;", "const s = 1;\n", expand);
    }
}
void EmptyMainRange(EditorFrame* frame) {
    auto* editor = frame->Editor();
    Choose(frame, SyntaxLanguage::JavaScript);
    constexpr auto input = "let  x = 1; // keep\nif(x){x++;}";
    bool intact = true;
    for (const bool pretty : {false, true}) {
        TestEditor::ResetStream(editor, input, 0, 0);
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        editor->Send(SetSel, 6, 5);
        editor->Send(AddSelection, 0, 0);
        Require(editor->Send(GetMainSelection) == 1 && !editor->Send(GetSelectionEmpty) && editor->Send(CanRedo),
                "a secondary range and a pending edit accompany the empty main caret");
        NativeSearch::Command(frame, Command(frame, pretty));
        if (TestEditor::Text(editor) != input || editor->Send(GetModify) || editor->Send(CanUndo) ||
            !editor->Send(CanRedo) || editor->Send(GetSelections) != 2 || editor->Send(GetMainSelection) != 1 ||
            editor->Send(GetSelectionNAnchor, 0) != 6 || editor->Send(GetSelectionNCaret, 0) != 5) {
            std::println(stderr, "Empty main range, pretty={}: [{}]", pretty, TestEditor::Text(editor));
            intact = false;
            continue;
        }
        TestEditor::RequireSelection(editor, 0, 0, "the empty main caret stays in place");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == std::string(input) + "!", "the original edit remains redoable");
    }
    Require(intact, "a secondary selection must not trigger whole-document formatting");
}

void CapturedCommands(EditorFrame* frame) {
    std::ifstream source{std::filesystem::path(CODE_FORMAT_REFERENCE)};
    Require(source.is_open(), "open independent original formatter observations");
    auto* editor = frame->Editor();
    Choose(frame, SyntaxLanguage::JavaScript);
    for (const bool pretty : {false, true}) {
        TestEditor::RequireThinRectangleUnchanged(
            editor, [&] { NativeSearch::Command(frame, Command(frame, pretty)); },
            "formatting cannot rewrite text between empty rectangular carets");
        constexpr auto input = "let x = 1;\n\nif(x){x++;}";
        TestEditor::ResetStream(editor, input, 11, 11);
        editor->SelectLines();
        NativeSearch::Command(frame, Command(frame, pretty));
        Require(TestEditor::Text(editor) == input && !editor->Send(CanUndo),
                "formatting a selected empty line preserves the surrounding code");
    }
    std::string line, current;
    std::getline(source, line);
    unsigned cases = 0;
    while (std::getline(source, line)) {
        std::istringstream row(line);
        std::string language, mode, bytes;
        bool pretty, tabs;
        unsigned eol;
        intptr_t anchor, caret;
        Require(bool(row >> language >> pretty >> eol >> tabs >> mode >> bytes >> anchor >> caret),
                "read original formatter input");
        if (language != current) {
            const auto found = std::ranges::find(names, language);
            Require(found != names.end(), "original reference names a delivered scheme");
            Choose(frame, referenceLanguages[static_cast<size_t>(found - names.begin())]);
            current = language;
        }
        const auto input = Unhex(bytes);
        TestEditor::ResetStream(editor, input.c_str(), anchor, caret);
        editor->Send(SetEOLMode, eol);
        editor->Send(SetTabWidth, 2);
        UseTabs(frame, tabs);
        if (mode == "multiple" || mode == "empty-main") {
            editor->Send(SetMultipleSelection, 1);
            editor->Send(AddSelection, 7, 4);
            editor->Send(SetMainSelection, 0);
        }
        if (mode == "rectangle") {
            editor->Send(SetSelectionMode, 1);
            editor->Send(SetRectangularSelectionAnchor, anchor);
            editor->Send(SetRectangularSelectionCaret, caret);
        }
        editor->Send(SetReadOnly, mode == "readonly");
        // The command must style unseen bytes itself; do not paint this input first.
        editor->Send(ClearDocumentStyle);
        editor->Send(StartStyling, 0);
        auto after = ReadState(row), undo = ReadState(row), redo = ReadState(row);
        // The original expands an empty main range to the entire document
        // despite the secondary selection. Preserve both ranges and the input.
        if (mode == "empty-main") {
            const State untouched{bytes, anchor, caret, false, false, false, 2, 0, 0};
            after = untouched;
            undo = untouched;
            redo = untouched;
        }
        try {
            NativeSearch::Command(frame, Command(frame, pretty));
            Check(editor, after);
            editor->Send(Undo);
            Check(editor, undo);
            editor->Send(Redo);
            Check(editor, redo);
        } catch (...) {
            std::println(stderr, "Original formatter sample {}: scheme={} pretty={} mode={} input={}", cases, language,
                         pretty, mode, bytes);
            throw;
        }
        ++cases;
    }
    Require(source.eof() && cases == 2604, "replay every captured original formatter observation");
    std::println("PASS: {} original byte/selection/history formatting observations", cases);
}
FileEncoding Encoding(const std::string& name) {
    if (name == "utf-16le") return FileEncoding::Utf16Le;
    if (name == "utf-16be") return FileEncoding::Utf16Be;
    if (name == "gbk") return FileEncoding::Gbk;
    if (name == "big5") return FileEncoding::Big5;
    if (name == "windows-1252") return FileEncoding::Windows1252;
    return FileEncoding::Utf8;
}
#ifdef __WXMSW__
void NativeTransforms(EditorFrame* frame) {
    const auto directory = TestFiles::TemporaryDirectory("native-code-format");
    std::filesystem::create_directory(directory);
    const auto path = directory / "identifiers.js";
    EditorControl editor(frame);
    DocumentSession document(editor);
    TestFiles::WriteBytes(path, "seed");
    const EncodingChoice gbk(FileEncoding::Gbk, false, true);
    Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path), gbk}).status == OpenStatus::Opened,
            "open a native GBK script");
    editor.Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    bool correct = true;
    for (const auto command : {CodeFormatting::Compress, CodeFormatting::Pretty}) {
        for (const auto pair : {"\x81\\", "\x81{", "\x81|"}) {
            const std::string input = std::string("x   =   ") + pair + ";";
            const bool pretty = command == CodeFormatting::Pretty;
            const std::string expected = std::string(pretty ? "x = " : "x=") + pair + (pretty ? ";\n" : ";");
            EditorCoreObservation::SetNativeText(editor, input, {{8, 10}});
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSel, 0, 0);
            editor.FormatCode(command, SyntaxFor(SyntaxLanguage::JavaScript));
            const intptr_t start = pretty ? 4 : 2;
            if (TestEditor::Text(&editor) != expected ||
                *editor.RawNativeBytes() != NativeByteRanges{{start, start + 2}}) {
                std::println(stderr, "GBK formatter pretty={} trail={} output={}", pretty, pair[1],
                             TestEditor::Text(&editor));
                correct = false;
                continue;
            }
            editor.Send(Undo);
            Require(TestEditor::Text(&editor) == input && !editor.Send(CanUndo), "undo restores the native identifier");
            editor.Send(Redo);
            Require(document.Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == expected,
                    "redo saves the complete GBK pair");
        }
    }
    Require(correct, "formatting keeps GBK identifiers intact even when a trail byte resembles punctuation");
    TestFiles::CheckNativeTransform(
        frame, directory / "native.js", "x   =   \"\xc2\x81\";", "x=\"\xc2\x81\";", [](EditorControl& editor) {
            editor.FormatCode(CodeFormatting::Compress, SyntaxFor(SyntaxLanguage::JavaScript));
        });
    TestFiles::CheckNativeTransform(
        frame, directory / "pretty.js", "x=\"\xc2\x81\";", "x = \"\xc2\x81\";\n", [](EditorControl& editor) {
            editor.Send(SelectAll);
            editor.FormatCode(CodeFormatting::Pretty, SyntaxFor(SyntaxLanguage::JavaScript));
        });
}
#endif
void CapturedFiles(EditorFrame* frame) {
    auto* editor = frame->Editor();
    editor->Send(SetReadOnly, 0);
    editor->Send(SetSavePoint);
    std::ifstream source{std::filesystem::path(CODE_FORMAT_FILES_REFERENCE)};
    Require(source.is_open(), "open original encoded file observations");
    const auto directory = TestFiles::TemporaryDirectory("code-format");
    std::filesystem::create_directory(directory);
    const auto path = directory / "fixture.json";
    std::string line;
    std::getline(source, line);
    unsigned cases = 0;
    while (std::getline(source, line)) {
        std::istringstream row(line);
        std::string encoding, bytes, after, saved;
        bool pretty, modified, undo, redo;
        unsigned eol;
        intptr_t anchor, caret;
        Require(bool(row >> encoding >> pretty >> eol >> bytes >> after >> saved >> anchor >> caret >> modified >>
                     undo >> redo),
                "read original file input and result");
        const auto input = Unhex(bytes);
        const bool sameLength = encoding == "same-length";
        if (sameLength) {
            TestEditor::ResetStream(editor, input.c_str(), static_cast<intptr_t>(input.size()), 0);
        } else {
            TestFiles::WriteBytes(path, input);
            Require(frame->Open(TestFiles::Filename(path), Encoding(encoding)).status == OpenStatus::Opened,
                    "open encoded original input through the application");
            editor->Send(SetSel, 0, editor->Send(GetLength));
            editor->Send(EmptyUndoBuffer);
            editor->Send(SetSavePoint);
        }
        Choose(frame, SyntaxLanguage::Json);
        editor->Send(SetEOLMode, eol);
        editor->Send(SetTabWidth, 2);
        UseTabs(frame, false);
        const auto identity = frame->DocumentEncoding();
        const bool bom = frame->DocumentHasBom();
        NativeSearch::Command(frame, Command(frame, pretty));
        Check(editor, {after, anchor, caret, modified, undo, redo, 1, 0, 0});
        Require(frame->DocumentEncoding() == identity && frame->DocumentHasBom() == bom,
                "formatting preserves encoding and BOM identity");
        if (!sameLength) {
            Require(frame->Save().status == SaveStatus::Saved, "save through actual document transaction");
            Require(TestFiles::Bytes(path) == Unhex(saved), "saved bytes equal the independent original file");
            Require(!editor->Send(GetModify), "saving establishes the real save point");
            Require(frame->Open(TestFiles::Filename(path), identity).status == OpenStatus::Opened,
                    "reopen the actual saved file");
            Require(TestEditor::Text(editor) == Unhex(after) && frame->DocumentEncoding() == identity &&
                        frame->DocumentHasBom() == bom && !editor->Send(GetModify),
                    "saved document reopens unchanged");
        }
        ++cases;
    }
    Require(source.eof() && cases == 46, "replay every original encoded-file and equal-length observation");
    std::println("PASS: {} original saved-file/encoding/BOM and equal-length observations", cases);
}
class CodeFormatApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "private compositor presents the owned application");
                EmptyMainRange(frame);
                FormatBookmarks(frame);
                PartialCharacters(frame);
                ProtectedFormatting(frame);
                ScriptHeader(frame);
                UnicodeCommentTemplates(frame);
                PrettyUnarySigns(frame);
                PrettyPartialTemplates(frame);
                PrettyJsxChildren(frame);
                TemplateContinuations(frame);
                PartialComments(frame);
                LongPartialComments(frame);
                CssNestedSelectors(frame);
                CssDescendantTypes(frame);
                PrettyAfterLineComment(frame);
                CssSlashBeforeLineComment(frame);
                CssEscapedCharacters(frame);
#ifdef __WXMSW__
                NativeTransforms(frame);
#endif
                auto* bar = frame->GetMenuBar();
                TestSyntax::SelectScheme(frame, LanguageName(SyntaxLanguage::Json));
                const int command = bar->FindMenuItem("Tools", "CSS/JS/JSON Compress");
                Require(command != wxNOT_FOUND, "Tools/Web Tools exposes original CSS/JS/JSON Compress");
                TestEditor::ResetStream(frame->Editor(), "{ \"a\": 1 }");
                NativeSearch::Command(frame, command);
                Require(TestEditor::Text(frame) == "{\"a\":1}", "original JSON compression bytes");
                const int pretty = bar->FindMenuItem("Tools", "CSS/JS/JSON Pretty");
                Require(pretty != wxNOT_FOUND, "Tools/Web Tools exposes original CSS/JS/JSON Pretty");
                frame->Editor()->Send(Scintilla::Message::SetEOLMode, 2);
                frame->Editor()->Send(Scintilla::Message::SetUseTabs, 0);
                frame->Editor()->Send(Scintilla::Message::SetTabWidth, 2);
                NativeSearch::Command(frame, pretty);
                Require(TestEditor::Text(frame) == "{\n  \"a\": 1\n}\n", "original JSON pretty bytes");
                Availability(frame);
                Choose(frame, SyntaxLanguage::Css);
                for (const auto* directive : {"@media screen and", "@supports not", "@container card"}) {
                    const auto input = std::string(directive) + "   (width: 40em) { .test { color: red; } }";
                    CheckCssSpacing(frame, input, [directive](const std::string& text) {
                        return text.starts_with(std::string(directive) + " (") ||
                               text.starts_with(std::string(directive) + "   (");
                    });
                }
                for (const auto& [property, left, right] :
                     {std::tuple{"border", "1px", "solid"}, std::tuple{"margin", "10px", "-2px"},
                      std::tuple{"font-family", "Open", "Sans"}, std::tuple{"padding", "0", "12px"},
                      std::tuple{"font-family", "Open-", "Sans"}, std::tuple{"font-family", "Open", "\\Sans"}}) {
                    const auto input = std::string("a { ") + property + ": " + left + "   " + right + "; }";
                    CheckCssSpacing(frame, input, [=](const std::string& text) {
                        return text.contains(std::string(left) + " " + right) ||
                               text.contains(std::string(left) + "   " + right);
                    });
                }
                for (const char sign : {'+', '-'}) {
                    const auto expression = std::string("100%   ") + sign + "   2px";
                    const auto input = "a { width: calc(" + expression + "); color: red; }";
                    CheckCssSpacing(frame, input, [sign](const std::string& text) {
                        return text.contains(std::string(" ") + sign + " ");
                    });
                }
                for (const auto* selector : {"a:hover", "a:not(.off)", "button:focus-visible", "a   :hover"}) {
                    const auto input = std::string("@media print { ") + selector + " { color: red; } }";
                    CheckCssSpacing(frame, input, [selector](const std::string& text) {
                        return text.contains(selector) ||
                               (std::string_view(selector) == "a   :hover" && text.contains("a :hover"));
                    });
                }
                bool selectorsCorrect = true;
                for (const auto* source :
                     {"@media (width >= 600px) { a { color: red; } }",
                      "@container (width <= 900px) { b { margin: 1px; } }", "foo[class~=item] { color: red; }"}) {
                    const std::string input(source);
                    const auto equals = input.find('=');
                    const auto op = input.substr(equals - 1, 2);
                    for (const auto end : {size_t{0}, equals}) {
                        TestEditor::ResetStream(frame->Editor(), source, end, 0);
                        NativeSearch::Command(frame, pretty);
                        const auto actual = TestEditor::Text(frame);
                        if (!actual.contains(op) || (end && !actual.ends_with(input.substr(end - 1))) ||
                            (op == "~=" && !actual.starts_with("foo[class~=item]"))) {
                            std::println(stderr, "CSS Pretty split {} at {} in <{}>", op, end, actual);
                            selectorsCorrect = false;
                        }
                        if (actual != input) frame->Editor()->Send(Undo);
                        Require(TestEditor::Text(frame) == input, "Undo restores the CSS comparison");
                    }
                }
                for (const auto* selector : {"div   /**/.card", "div/**/   .card", "div   /**/[hidden]",
                                             "div/**/   :hover", "div/**/   span"}) {
                    const auto rule = std::string(selector) + " { color: red; }";
                    CheckCssSpacing(frame, rule, [](std::string text) {
                        const auto comment = text.find("/**/");
                        if (comment != text.npos) text.erase(comment, 4);
                        return text.starts_with("div ");
                    });
                }
                for (const auto* selector : {"&#main", "&[hidden]", "&&", "&.card", "&:hover", "& #main", "& [hidden]",
                                             "& .card", "& :hover", "& span"}) {
                    const auto rule = std::string(".parent { ") + selector + " { color : red; } }";
                    const auto ampersand = rule.find('&');
                    for (const auto id : {command, pretty}) {
                        for (const auto end : {size_t{0}, ampersand + 1}) {
                            TestEditor::ResetStream(frame->Editor(), rule.c_str(), end, 0);
                            NativeSearch::Command(frame, id);
                            const auto actual = TestEditor::Text(frame);
                            if (!actual.contains(selector)) {
                                std::println(stderr, "Nested CSS <{}> end={} produced <{}>", selector, end, actual);
                                selectorsCorrect = false;
                            }
                            if (actual != rule) frame->Editor()->Send(Undo);
                            Require(TestEditor::Text(frame) == rule, "Undo restores the nested selector");
                        }
                    }
                }
                for (const auto* newline : {"\n", "\r\n", "\r"}) {
                    const auto rule = std::string("@media print { a   :hover") + newline + "{ color: red; } }";
                    CheckCssSpacing(frame, rule, [](const std::string& text) {
                        return text.contains("a :hover") || text.contains("a   :hover");
                    });
                }
                CheckCssSpacing(
                    frame, "@media print { a   :hover,\n/* ; } */\nbutton\n{ color: red; } }",
                    [](const std::string& text) { return text.contains("a :hover") || text.contains("a   :hover"); });
                for (const auto selector : {"div .card", ".menu :hover", "article [hidden]", ".grid *", "[open] a",
                                            "nav #item", ":is(a) .icon", ".parent.card", ".parent:hover"}) {
                    const auto input = std::string(selector) + " { color : red; }";
                    for (const auto id : {command, pretty}) {
                        TestEditor::ResetStream(frame->Editor(), input.c_str());
                        NativeSearch::Command(frame, id);
                        const auto actual = TestEditor::Text(frame);
                        const auto expected = std::string(selector) + (id == pretty ? " {" : "{");
                        if (!actual.starts_with(expected)) {
                            std::println(stderr, "{} changed selector <{}> to <{}>",
                                         id == pretty ? "Pretty" : "Compress", selector, actual);
                            selectorsCorrect = false;
                        }
                        frame->Editor()->Send(Undo);
                        Require(TestEditor::Text(frame) == input, "one Undo restores CSS selection and rule");
                    }
                }
                for (const auto& [input, expected] : {
                         std::pair{"a/**/.b { color:red; }", "a.b{"},
                         std::pair{"h1/**/.b { color:red; }", "h1.b{"},
                         std::pair{"a /**/.b { color:red; }", "a .b{"},
                         std::pair{"a/**/\n.b { color:red; }", "a .b{"},
                         std::pair{"a > .b { color:red; }", "a>.b{"},
                     }) {
                    TestEditor::ResetStream(frame->Editor(), input);
                    NativeSearch::Command(frame, command);
                    Require(TestEditor::Text(frame).starts_with(expected), "CSS comments alone do not imply descent");
                }
                bool commentsCorrect = true;
                for (const auto& [source, separated] : {
                         std::pair{"a { border:1px/**/solid; }", "border:1px solid"},
                         std::pair{"a { margin:10px/**/-2px; }", "margin:10px -2px"},
                         std::pair{"a { padding:0/**/12px; }", "padding:0 12px"},
                         std::pair{"a { margin:0/**/.5em; }", "margin:0 .5em"},
                         std::pair{"a { font-family:Open-/**/Sans; }", "Open- Sans"},
                         std::pair{"a { font-family:Open/**/\\Sans; }", "Open \\Sans"},
                         std::pair{"@media screen and/**/(width:40em) { a { color:red; } }", "and ("},
                         std::pair{"@supports not/**/(display:grid) { a { color:red; } }", "not ("},
                         std::pair{"@container card/**/(width:40em) { a { color:red; } }", "card ("},
                     }) {
                    const std::string input(source);
                    const auto gap = input.find("/**/");
                    for (const auto& [first, last] : {std::pair{gap, gap + 4}, std::pair{size_t{0}, gap + 4},
                                                      std::pair{gap, input.size()}, std::pair{size_t{0}, size_t{0}}}) {
                        TestEditor::ResetStream(frame->Editor(), input.c_str(), last, first);
                        NativeSearch::Command(frame, command);
                        const auto actual = TestEditor::Text(frame);
                        if (!actual.contains(separated)) {
                            std::println(stderr, "CSS comment {}..{} in <{}> produced <{}>", first, last, input,
                                         actual);
                            commentsCorrect = false;
                        }
                        frame->Editor()->Send(Undo);
                        Require(TestEditor::Text(frame) == input, "Undo restores the selected CSS comment");
                    }
                }
                Require(commentsCorrect, "removing CSS comments preserves separate values and conditions");
                for (const auto* suffix : {".card", ":hover", "[hidden]", "span"}) {
                    const auto rule = std::string("div   ") + suffix + " { color : red; }";
                    const auto ruleEnd = static_cast<intptr_t>(rule.size());
                    for (const auto& [first, last] : {std::pair<intptr_t, intptr_t>{3, 6}, {0, 6}, {3, ruleEnd}}) {
                        for (const auto id : {command, pretty}) {
                            TestEditor::ResetStream(frame->Editor(), rule.c_str(), last, first);
                            NativeSearch::Command(frame, id);
                            const auto actual = TestEditor::Text(frame);
                            if (!actual.starts_with(std::string(id == pretty ? "div   " : "div ") + suffix)) {
                                std::println(stderr, "Partial CSS {} {}..{} produced <{}>",
                                             id == pretty ? "Pretty" : "Compress", first, last, actual);
                                selectorsCorrect = false;
                            }
                            if (actual != rule) frame->Editor()->Send(Undo);
                            Require(TestEditor::Text(frame) == rule && !frame->Editor()->Send(CanUndo),
                                    "one Undo restores a partially formatted descendant selector");
                        }
                    }
                }
                Require(selectorsCorrect, "CSS formatting distinguishes descendants from compound selectors");
                Choose(frame, SyntaxLanguage::JavaScript);
                for (const char* newline : {"\n", "\r\n", "\r", "/*\n*/"}) {
                    const auto input = std::string("function f() { return") + newline + " 42; }";
                    TestEditor::ResetStream(frame->Editor(), input.c_str());
                    NativeSearch::Command(frame, command);
                    const auto terminator = newline[0] == '/' ? "\n" : newline;
                    Require(TestEditor::Text(frame) == std::string("function f(){return") + terminator + "42;}",
                            "JavaScript compression preserves the restricted return production");
                }
                for (const char* separator : {"\xe2\x80\xa8", "\xe2\x80\xa9"}) {
                    for (const char* comment : {"// note", "/// TODO: note"}) {
                        const std::string prefix = "x   =   1;";
                        const auto suffix = std::string(separator) + "run();const t=`one\n  two`;";
                        const auto script = prefix + comment + suffix;
                        for (const bool selected : {false, true}) {
                            TestEditor::ResetStream(frame->Editor(), script.c_str(), selected ? script.size() : 0, 0);
                            NativeSearch::Command(frame, command);
                            Require(TestEditor::Text(frame) == "x=1;" + suffix,
                                    "compressed line comments retain executable code after a Unicode separator");
                            frame->Editor()->Send(Undo);
                            Require(TestEditor::Text(frame) == script, "undo restores the Unicode line comment");
                            frame->Editor()->Send(Redo);
                            Require(TestEditor::Text(frame) == "x=1;" + suffix,
                                    "redo keeps multiline template content");
                        }
                    }
                    const auto input = std::string("let a = 1 /*") + separator + "*/ ++b;";
                    TestEditor::ResetStream(frame->Editor(), input.c_str());
                    NativeSearch::Command(frame, command);
                    Require(TestEditor::Text(frame) == std::string("let a=1") + separator + "++b;",
                            "a Unicode line separator in a block comment keeps prefix increment on the next line");
                }
                bool prettyCorrect = true;
                for (const auto& [source, expected] : {
                         std::pair{"function f(){return\n42;}", "return\n  42;"},
                         std::pair{"function f(){return\r\n(x);}", "return\n  (x);"},
                         std::pair{"let x=1\n++x;", "1\n++x;"},
                         std::pair{"const s=1 .toString();", "1 .toString()"},
                         std::pair{"const ok=/a/ instanceof RegExp;", "/a/ instanceof RegExp"},
                         std::pair{"const ok=value$ instanceof Object;", "value$ instanceof Object"},
                         std::pair{R"(const \u0061=1;)", R"(const \u0061)"},
                         std::pair{R"(const ok=\u{61} instanceof Map;)", R"(\u{61} instanceof Map)"},
                         std::pair{R"(const a\u{62}c=2;)", R"(a\u{62}c)"},
                         std::pair{"const x=1\rconst y=2;", "1\nconst y"},
                         std::pair{"function* f(){yield\nvalue;}", "yield\n  value;"},
                         std::pair{"function f(){return /*note*/\nvalue;}", "/*note*/\n  value;"},
                     }) {
                    TestEditor::ResetStream(frame->Editor(), source, 0, 0, Scintilla::EndOfLine::Lf);
                    frame->Editor()->Send(SetUseTabs, 0);
                    frame->Editor()->Send(SetTabWidth, 2);
                    NativeSearch::Command(frame, pretty);
                    const auto actual = TestEditor::Text(frame);
                    if (!actual.contains(expected)) {
                        std::println(stderr, "Pretty <{}> lost <{}>", actual, expected);
                        prettyCorrect = false;
                    }
                    frame->Editor()->Send(Undo);
                    Require(TestEditor::Text(frame) == source, "one Undo restores the unformatted JavaScript");
                }
                Require(prettyCorrect, "Pretty retains JavaScript statement and token boundaries");
                bool edgesCorrect = true;
                for (const std::string escape : {R"(\u{62})", R"(\u{1D49C})"}) {
                    const std::string prefix = "const x=1;const a";
                    const auto input = prefix + escape + "c=2;";
                    for (size_t split = 1; split < escape.size(); ++split) {
                        const auto cut = prefix.size() + split;
                        for (const auto& [first, last] : {std::pair{size_t{0}, cut}, std::pair{cut, input.size()}}) {
                            TestEditor::ResetStream(frame->Editor(), input.c_str(), last, first);
                            NativeSearch::Command(frame, pretty);
                            const auto actual = TestEditor::Text(frame);
                            if (!actual.contains("a" + escape + "c") || !actual.starts_with(input.substr(0, first)) ||
                                !actual.ends_with(input.substr(last))) {
                                std::println(stderr, "Partial Pretty {}..{} broke identifier in <{}>", first, last,
                                             actual);
                                edgesCorrect = false;
                            }
                            if (actual != input) frame->Editor()->Send(Undo);
                            Require(TestEditor::Text(frame) == input, "Undo restores the escaped identifier");
                        }
                    }
                }
                for (const std::string op : {"=>", "?.", "===", "!==", ">>>=", "**=", "&&=", "||=",
                                             "?"
                                             "?=",
                                             "+=", "<="}) {
                    const std::string prefix = "const f=x";
                    const auto input = prefix + op + "value;";
                    for (size_t split = 1; split < op.size(); ++split) {
                        const auto end = prefix.size() + split;
                        TestEditor::ResetStream(frame->Editor(), input.c_str(), end, 0);
                        NativeSearch::Command(frame, pretty);
                        const auto actual = TestEditor::Text(frame);
                        if (!actual.contains(op) || !actual.ends_with(input.substr(end))) {
                            std::println(stderr, "Partial Pretty split {} at {} in <{}>", op, split, actual);
                            edgesCorrect = false;
                        }
                        if (actual != input) frame->Editor()->Send(Undo);
                        Require(TestEditor::Text(frame) == input, "Undo restores the partially formatted operator");
                    }
                }
                for (const auto& [selection, expected] : {
                         std::pair{"const[   ]item=1;", "const   item=1;"},
                         std::pair{"const[ item=123;]next();", "const item = 123;\nnext();"},
                         std::pair{"[const ok=value ]instanceof Map;", "const ok = value instanceof Map;"},
                         std::pair{"[let x=1;\n  ]use(x);", "let x = 1;\n  use(x);"},
                         std::pair{"function f(){return[\n  1+2;]}", "function f(){return\n  1 + 2;\n}"},
                         std::pair{"function f(){[return\n]42;}", "function f(){return\n42;}"},
                     }) {
                    std::string input(selection);
                    const auto start = input.find('[');
                    const auto end = input.find(']') - 1;
                    input.erase(start, 1);
                    input.erase(end, 1);
                    TestEditor::ResetStream(frame->Editor(), input.c_str(), end, start, Scintilla::EndOfLine::Lf);
                    NativeSearch::Command(frame, pretty);
                    const auto actual = TestEditor::Text(frame);
                    if (actual != expected) {
                        std::println(stderr, "Partial Pretty <{}>, expected <{}>", actual, expected);
                        edgesCorrect = false;
                    }
                    if (actual != input) frame->Editor()->Send(Undo);
                    Require(TestEditor::Text(frame) == input && !frame->Editor()->Send(CanUndo),
                            "partial Pretty preserves history or undoes in one step");
                }
                Require(edgesCorrect, "partial Pretty retains the separators next to unformatted JavaScript");
                struct Compression {
                    const char* source;
                    const char* expected;
                };
                const std::array boundaries = {
                    Compression{"a+++b/* gap */ + c;", "a++ +b+c;"},
                    Compression{"a---b/* gap */ - c;", "a-- -b-c;"},
                    Compression{"a+++b;   x = 1;", "a++ +b;x=1;"},
                    Compression{"  a+++b/* gap */ + c;", "a++ +b+c;"},
                    Compression{"total = a + ++b;", "total=a+ ++b;"},
                    Compression{"total = a - --b;", "total=a- --b;"},
                    Compression{"a++ + /**/++b; a-- - /**/--b;", "a++ + ++b;a-- - --b;"},
                    Compression{"total = a+/**/++b;", "total=a+ ++b;"},
                    Compression{"const s = 1 .toString();", "const s=1 .toString();"},
                    Compression{"const s = 42/**/.toFixed(1);", "const s=42 .toFixed(1);"},
                    Compression{"const n = a / /b/.test(s);", "const n=a/ /b/.test(s);"},
                    Compression{"const n = a / /* gap */ /b/.test(s);", "const n=a/ /b/.test(s);"},
                    Compression{"const ok = /a/ instanceof RegExp;", "const ok=/a/ instanceof RegExp;"},
                    Compression{"const ok = value$ instanceof Object;", "const ok=value$ instanceof Object;"},
                    Compression{"for (let $/**/of list) use($);", "for(let $ of list)use($);"},
                    Compression{R"(const \u0061 = 1;)", R"(const \u0061=1;)"},
                    Compression{R"(const ok = \u{61} instanceof Map;)", R"(const ok=\u{61} instanceof Map;)"},
                    Compression{"const ok = a < !--b;", "const ok=a< !--b;"},
                    Compression{"const ok = a <! --b;", "const ok=a<! --b;"},
                    Compression{"const x = 3.14 / 2;", "const x=3.14/2;"},
                    Compression{"const y = 1..toString();", "const y=1..toString();"},
                };
                bool correct = true;
                for (const auto& sample : boundaries) {
                    TestEditor::ResetStream(frame->Editor(), sample.source);
                    NativeSearch::Command(frame, command);
                    const auto actual = TestEditor::Text(frame);
                    if (actual != sample.expected) {
                        std::println(stderr, "Compressed <{}>, expected <{}>", actual, sample.expected);
                        correct = false;
                    }
                }
                Require(correct, "JavaScript compression preserves token boundaries across whitespace and comments");
                for (const auto& sample : {
                         Compression{"const[   value = 1 ];", "const value=1;"},
                         Compression{"const[/**/]value = 1;", "const value = 1;"},
                         Compression{R"(const[/**/]\u0061 = 1;)", R"(const \u0061 = 1;)"},
                         Compression{R"(\u{61}[/**/]instanceof Map;)", R"(\u{61} instanceof Map;)"},
                         Compression{"a <[/**/]!--b;", "a < !--b;"},
                         Compression{"a <![/**/]--b;", "a <! --b;"},
                         Compression{"a +[/**/]+b;", "a + +b;"},
                         Compression{"[const n = 12  ].toString();", "const n=12 .toString();"},
                         Compression{"const n = a /[   /b/.test(s) ];", "const n = a / /b/.test(s);"},
                         Compression{"const[  \n  ]name = 42;", "const\nname = 42;"},
                     }) {
                    std::string source(sample.source);
                    const auto start = source.find('[');
                    const auto end = source.find(']') - 1;
                    source.erase(start, 1);
                    source.erase(end, 1);
                    TestEditor::ResetStream(frame->Editor(), source.c_str(), end, start);
                    NativeSearch::Command(frame, command);
                    const auto actual = TestEditor::Text(frame);
                    if (actual != sample.expected)
                        std::println(stderr, "Compressed <{}>, expected <{}>", actual, sample.expected);
                    Require(actual == sample.expected, "partial compression preserves JavaScript separators");
                    frame->Editor()->Send(Undo);
                    Require(TestEditor::Text(frame) == source, "one Undo restores the selected source");
                }
                CapturedFiles(frame);
                CapturedCommands(frame);
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            }
            frame->Editor()->Send(Scintilla::Message::SetSavePoint);
            frame->Destroy();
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
wxIMPLEMENT_APP(CodeFormatApp);
