#include "syntax_menu_helpers.h"
#include "diagnostics/print.h"
#include "status_helpers.h"
#include "app/editor_frame.h"
#include "editor/editor_control.h"
#include "editor/editor_ids.h"
#include "editor/occurrence_marking.h"
#include "document/document_session.h"
#include "file_helpers.h"
#include "file_command_driver.h"
#include "native_key_helpers.h"
#include "syntax_test_helpers.h"
#include "syntax/syntax_scheme.h"
#include "tab_settings_helpers.h"
#include "settings/settings_store.h"
#include <memory>
#include <SciLexer.h>
#include <wx/app.h>
#include <wx/menu.h>
#include <wx/statusbr.h>
#include <array>
#include <cstdio>
#include <print>
#include <cstring>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
using Scintilla::Message;
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void CheckFinalLink(EditorControl* editor) {
    using enum Scintilla::Message;
    ApplySyntaxLanguage(*editor, SyntaxLanguage::PlainText);
    constexpr auto link = std::to_underlying(Scintilla::IndicatorNumbers::Link);
    constexpr std::string_view input = "https://host/path,tail";
    constexpr auto comma = input.find(',');
    TestEditor::ResetStream(editor, input.data());
    const auto linked = [&](size_t pos) {
        editor->Send(Colourise, 0, -1);
        return editor->Send(IndicatorValueAt, link, pos) != 0;
    };
    Require(linked(comma), "the comma inside a URL is part of the link");
    editor->Send(DeleteRange, comma + 1, input.size() - comma - 1);
    Require(!linked(comma) && linked(comma - 1), "deleting the suffix excludes trailing punctuation");
    editor->Send(Undo);
    Require(linked(comma), "Undo includes the internal comma again");
    editor->Send(Redo);
    Require(!linked(comma) && linked(comma - 1), "Redo restyles the surviving end of the document");
    TestEditor::ResetStream(editor, "see https://example.org/");
    constexpr int mark = 37;
    editor->Send(SetIndicatorCurrent, EditorIndicator::Occurrence);
    editor->Send(SetIndicatorValue, mark);
    editor->Send(Colourise, 0, -1);
    editor->Send(IndicatorFillRange, 0, 3);
    Require(editor->Send(GetIndicatorCurrent) == EditorIndicator::Occurrence &&
                editor->Send(GetIndicatorValue) == mark &&
                editor->Send(IndicatorValueAt, EditorIndicator::Occurrence, 0) == mark &&
                !editor->Send(IndicatorValueAt, link, 0) && editor->Send(IndicatorValueAt, link, 4),
            "colouring a link preserves the caller's indicator and value for the next fill");
    constexpr std::string_view prefix = "See ";
    constexpr auto first = std::ssize(prefix);
    for (const std::string_view host : {"www", "wwW", "wWw", "wWW", "Www", "WwW", "WWw", "WWW"}) {
        for (const auto suffix : {".x", ".example.invalid/Next?url=https://other.invalid/Page"}) {
            const auto text = std::string(prefix) + std::string(host) + suffix;
            TestEditor::ResetStream(editor, text.c_str());
            editor->Send(Colourise, 0, -1);
            Require(editor->Send(IndicatorValueAt, link, first) && editor->Send(IndicatorStart, link, first) == first &&
                        editor->Send(IndicatorEnd, link, first) == std::ssize(text),
                    "all cases of a www prefix keep the entire outer link");
        }
    }
    TestEditor::ResetStream(editor, "aWwW.example.invalid/path");
    Require(!linked(1), "a mixed-case www inside an identifier does not start a link");
    for (const std::string_view address : {"https://[::1]", "https://[2001:db8::1]:8443/path", "https://host/x[1]",
                                           "https://host/path(one)", "https://host/part"}) {
        for (const auto suffix : {"", " ", "].", "]next", ")."}) {
            const auto text = "[" + std::string(address) + suffix;
            TestEditor::ResetStream(editor, text.c_str());
            editor->Send(Colourise, 0, -1);
            const auto end = editor->Send(IndicatorEnd, link, 1);
            if (end != 1 + std::ssize(address))
                std::println(stderr, "URL in '{}' ends at {} instead of {}", text, end, 1 + address.size());
            Require(editor->Send(IndicatorValueAt, link, 1) && end == 1 + std::ssize(address),
                    "URL includes paired brackets but excludes the surrounding prose");
        }
    }
}
void MarkupValues(EditorControl* editor) {
    using enum Scintilla::Message;
    constexpr std::string_view input = "<input switch width=123>";
    for (const auto language : {SyntaxLanguage::Html, SyntaxLanguage::Xml}) {
        ApplySyntaxLanguage(*editor, language);
        TestEditor::ResetStream(editor, input.data(), 0, 0);
        editor->Send(Colourise, 0, -1);
        Require(editor->Send(GetStyleIndexAt, input.find("switch")) == SCE_H_ATTRIBUTE,
                "the current attribute list recognizes switch");
        Require(editor->Send(GetStyleIndexAt, input.find("123")) == SCE_H_VALUE &&
                    editor->Send(StyleGetFore, SCE_H_NUMBER) == editor->Send(StyleGetFore, SCE_H_VALUE),
                "numeric attributes share the value style in HTML and XML");
    }
}
void EmbeddedScriptOperators(EditorControl* editor) {
    using enum Scintilla::Message;
    constexpr std::string_view input = "<script>\nlet a = i++ / 2; let b = j-- / 3; const pattern = /abc/;\n</script>";
    ApplySyntaxLanguage(*editor, SyntaxLanguage::Html);
    TestEditor::ResetStream(editor, input.data(), 0, 0);
    for (const auto start : {size_t{0}, input.find("/ 2")}) {
        editor->Send(Colourise, start, -1);
        Require(editor->Send(GetStyleIndexAt, input.find("/ 2")) == js_style(SCE_JS_OPERATOR) &&
                    editor->Send(GetStyleIndexAt, input.find("/ 3")) == js_style(SCE_JS_OPERATOR),
                "postfix increment and decrement allow division in an embedded script");
        Require(editor->Send(GetStyleIndexAt, input.find("/abc/")) == js_style(SCE_JS_REGEX),
                "a regular expression after assignment retains its own style");
    }
}
void EmbeddedClosingTags(EditorControl* editor) {
    using enum Scintilla::Message;
    constexpr std::string_view script =
        "<script>\nconst hit = x</scripture/.test(s);\nconst n = 123;\n</ScRiPt >\n<div>after</div>";
    constexpr std::string_view style =
        "<style>\n.box { --fragment: </style-preview>;\nz-index: 123; }\n</StYlE\t>\n<div>after</div>";
    for (const auto language : {SyntaxLanguage::Html, SyntaxLanguage::Php}) {
        ApplySyntaxLanguage(*editor, language);
        for (const auto input : {script, style}) {
            TestEditor::ResetStream(editor, input.data(), 0, 0);
            const auto number = input == script ? js_style(SCE_JS_NUMBER) : css_style(SCE_CSS_NUMBER);
            const auto check = [&](size_t start) {
                editor->Send(Colourise, start, -1);
                Require(editor->Send(GetStyleIndexAt, input.find("123")) == number,
                        "a longer tag name cannot end embedded JavaScript or CSS");
                Require(editor->Send(GetStyleIndexAt, input.find("div")) == SCE_H_TAG,
                        "mixed-case closing tags with whitespace restore markup styles");
            };
            for (const auto start : {size_t{0}, input.find("</"), input.find("123")})
                check(start);
            const auto end = input.find(input == script ? "ure/" : "-preview");
            const auto checkClosed = [&] {
                editor->Send(Colourise, end, -1);
                Require(editor->Send(GetStyleIndexAt, input.find("123") + 1) == SCE_H_DEFAULT,
                        "completing the earlier end tag returns the next line to markup");
            };
            editor->Send(InsertText, end, reinterpret_cast<intptr_t>(">"));
            checkClosed();
            editor->Send(Undo);
            check(end);
            editor->Send(Redo);
            checkClosed();
        }
    }
}
void AnchorAttributes(EditorFrame* frame) {
    auto* editor = frame->Editor();
    for (const auto language : {SyntaxLanguage::Html, SyntaxLanguage::Xml, SyntaxLanguage::Php}) {
        ApplySyntaxLanguage(*editor, language);
        const std::string source = "#target\n<!-- <a name='target'> -->\n"
                                   "<div title=\"prefix name='target' suffix\"></div>\n"
                                   "<script>const s = \" name='target' \";</script>\n";
        for (const auto styled : {false, true}) {
            const auto check = [&](const std::string& text, const char* attribute) {
                TestEditor::ResetStream(editor, text.c_str(), 0, 7);
                if (styled) editor->Send(Message::Colourise, 0, -1);
                Require(frame->OpenSelection(true), "resolve a local markup fragment");
                if (attribute) {
                    TestEditor::RequireSelection(editor, text.rfind(attribute), text.size() - 1,
                                                 "only real attributes participate in name-before-id navigation");
                } else {
                    TestEditor::RequireSelection(editor, 0, 7, "ignore anchors in comments, strings and tag content");
                }
            };
            check(source, nullptr);
            check(source + "<i id='target'>", "id=");
            check(source + "<i id='target'>\n<a NAME='target'>", "NAME=");
            for (const std::string attribute : {"name", "id"}) {
                const auto text =
                    "#target\n<!-- " + attribute + "='unfinished --><i " + attribute + "=\"target\"><!-- ' -->";
                TestEditor::ResetStream(editor, text.c_str(), 0, 7);
                if (styled) editor->Send(Message::Colourise, 0, -1);
                Require(frame->OpenSelection(true), "resolve a target between two commented quotes");
                const auto first = text.rfind(attribute + "=");
                TestEditor::RequireSelection(editor, first, text.find('>', first),
                                             "comment text cannot hide a later anchor attribute");
            }
            const std::string overlapping =
                "<!-- href='#unfinished --><a href='#part;two'>go</a>\n<i id='part'>\n<i id='part;two'>";
            const auto part = overlapping.find("part");
            TestEditor::ResetStream(editor, overlapping.c_str(), part, part);
            if (styled) editor->Send(Message::Colourise, 0, -1);
            Require(frame->OpenSelection(true), "resolve a local href after a commented example");
            TestEditor::RequireSelection(editor, overlapping.rfind("id="), overlapping.size() - 1,
                                         "a commented quote cannot truncate a later local href");
            if (language != SyntaxLanguage::Xml) {
                for (const auto eol : {"\n", "\r", "\r\n"}) {
                    const auto text = std::string("<a href=#part;") + eol + " title='go'>go</a>\n<i id=part>";
                    const auto hash = text.find('#');
                    const auto end = text.find(';') + 1;
                    for (const auto& [anchor, caret] :
                         {std::pair{end, end}, std::pair{hash, end}, std::pair{end, hash}}) {
                        TestEditor::ResetStream(editor, text.c_str(), anchor, caret);
                        if (styled) editor->Send(Message::Colourise, 0, -1);
                        Require(frame->OpenSelection(true), "resolve a local href ending at a line break");
                        TestEditor::RequireSelection(editor, anchor, caret,
                                                     "a line break cannot shorten a selected fragment to another ID");
                    }
                }
                for (const std::string href : {"href=#part;two", "HREF = #part,two"}) {
                    const auto fragment = href.substr(href.find('#') + 1);
                    const auto text = "<a " + href + ">go</a>\n<i id=part>\n<i id=" + fragment + ">";
                    for (const auto caret : {text.find("part"), text.find("two"), text.find('>')}) {
                        TestEditor::ResetStream(editor, text.c_str(), caret, caret);
                        if (styled) editor->Send(Message::Colourise, 0, -1);
                        Require(frame->OpenSelection(true), "resolve an unquoted local href");
                        TestEditor::RequireSelection(editor, text.rfind("id="), text.size() - 1,
                                                     "an unquoted href preserves its full fragment");
                    }
                }
            }
            for (const auto& [href, name] :
                 {std::pair{"href='#part;two'", "part;two"}, std::pair{"HREF = \"#part,two\"", "part,two"},
                  std::pair{"href='#part two'", "part two"}}) {
                const auto text = std::string("<a ") + href + ">go</a>\n<i id='part'>\n<i id='" + name + "'>";
                for (const auto caret : {text.find("part"), text.find("two")}) {
                    TestEditor::ResetStream(editor, text.c_str(), caret, caret);
                    if (styled) editor->Send(Message::Colourise, 0, -1);
                    Require(frame->OpenSelection(true), "resolve a local href from either side of its punctuation");
                    TestEditor::RequireSelection(editor, text.rfind("id="), text.size() - 1,
                                                 "a quoted href retains the entire local fragment");
                }
            }
            for (const std::string text : {"<a href='#part;two'>go</a>\n<i id='part'>\n<i id\r\n = 'part;two'>",
                                           "<a href=\n  '#part;two'>go</a>\n<i id='part'>\n<i id='part;two'>",
                                           "<a href\r\n =\n '#part;two'>go</a>\n<i id='part'>\n<i id='part;two'>",
                                           "<a href='#part;two'>go</a>\n<i id='part'>\n<i id=\n  'part;two'>"}) {
                const auto caret = text.find("part");
                TestEditor::ResetStream(editor, text.c_str(), caret, caret);
                if (styled) editor->Send(Message::Colourise, 0, -1);
                Require(frame->OpenSelection(true), "resolve a local href across attribute whitespace");
                TestEditor::RequireSelection(editor, text.rfind("id"), text.size() - 1,
                                             "line breaks around an equals sign preserve the complete attribute");
            }
            const std::string missing = "<a href='#part;'>go</a>\n<i id='part'>";
            const auto first = missing.find('#');
            const auto last = missing.find(';') + 1;
            TestEditor::ResetStream(editor, missing.c_str(), last, first);
            if (styled) editor->Send(Message::Colourise, 0, -1);
            Require(frame->OpenSelection(true), "resolve an explicitly selected local href");
            TestEditor::RequireSelection(editor, last, first, "an unmatched href cannot fall back to a shorter ID");
            editor->Send(Message::SetSel, first, last - 1);
            Require(frame->OpenSelection(true), "resolve a partial selection inside a local href");
            TestEditor::RequireSelection(editor, missing.find("id="), missing.size() - 1,
                                         "a partial selection still requests the selected fragment only");
        }
    }
}
void Detection(EditorFrame* frame) {
    using enum SyntaxLanguage;
    struct Fixture {
        const char* name;
        const char* text;
        SyntaxLanguage language;
    };
    for (const auto& fixture : {Fixture{"untyped", " <html><body/></html>", Html},
                                {"declaration", "\n<?xml version=\"1.0\"?><Root/>", Xml},
                                {"doctype", "<!DOCTYPE html><html/>", Html},
                                {"schema", "<!DOCTYPE schema><schema/>", Xsd},
                                {"guess", "<Root/>", Xml},
                                {"embedded", "<!-- header --><HTML/>", Html},
                                {"sample.cfg", "<?xml version=\"1.0\"?><Root/>", Xml},
                                {"sample.cfg.in", "<?xml version=\"1.0\"?><Root/>", Xml},
                                {"sample.conf.in", "<html/>", Config},
                                {"sample.conf", "<html/>", Config},
                                {"sample.txt", "<html/>", PlainText},
                                {"sample.cpp", "<html/>", Cpp},
                                {"page.asp", "<%@ Language=\"JavaScript\" %>", AspJs},
                                {"page.aspx", "<%@ Page Language=\"VB\" %>", AspxVb},
                                {"page.jsp", "<html/>", Jsp},
                                {"page.jspx", "<jsp:root/>", Jspx},
                                {"image.SVG", "<svg/>", Svg}}) {
        const auto path = TestFiles::TemporaryDirectory(fixture.name);
        TestFiles::WriteBytes(path, fixture.text);
        DocumentSession document(*frame->Editor());
        Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path)}).status == OpenStatus::Opened,
                "prefix fixture Open must succeed");
        if (document.EffectiveLanguage() != fixture.language) {
            std::println(stderr, "fixture={} expected={} actual={}", fixture.name, SyntaxFor(fixture.language).name,
                         SyntaxFor(document.EffectiveLanguage()).name);
            throw std::runtime_error("original filename and prefix precedence must select the effective dialect");
        }
    }
}
void ChooseCanonicalMarkup(EditorFrame* frame, const char* name, const char* dialect) {
    const int id = TestSyntax::QuickSchemeCommand(*frame->GetMenuBar()->GetMenu(4), name);
    Require(id != wxNOT_FOUND, "canonical markup family is present in the original quick menu");
    TestSyntax::Command(frame, id);
    const auto* expected = TestSyntax::SchemeDefinition(dialect);
    Require(expected && frame->DocumentLanguageOverride() == expected->language,
            "canonical family selection retains the independently expected sniffed dialect");
    TestSyntax::CheckSchemeMarks(frame);
}
void ManualCanonicalMarkup(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const auto path = TestFiles::TemporaryDirectory("manual-markup.txt");
    const std::string text = "<%@ Language=\"VBScript\" %>\r\n<% value = 1 %>";
    TestFiles::WriteBytes(path, text);
    Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
            "manual markup fixture opens as plain text");
    ChooseCanonicalMarkup(frame, "Web Source Code", "ASP VBScript");
    std::array<char, 8> property{};
    editor->Send(Message::GetProperty, reinterpret_cast<uintptr_t>("lexer.lang"),
                 reinterpret_cast<intptr_t>(property.data()));
    // Pinned Styles.cpp::Style_SelectLexer sniffs the canonical Web choice;
    // its independently specified HtmlOption_HtmlVBScript bytes are 0e20.
    Require(std::string(property.data()) == "\x{0e}\x{20}" &&
                StatusMetadata(frame).Contains("ASP VBScript (override)") && TestEditor::Text(editor) == text &&
                !frame->DocumentIsModified() && !editor->Send(Message::CanUndo) && TestFiles::Bytes(path) == text,
            "canonical Web menu choice sniffs VBScript without changing clean text, history or disk");
    TestSyntax::SelectScheme(frame, "ASP JavaScript", TestSyntax::Command);
    editor->Send(Message::GetProperty, reinterpret_cast<uintptr_t>("lexer.lang"),
                 reinterpret_cast<intptr_t>(property.data()));
    Require(std::string(property.data()) == "\x{0e}\x{10}" &&
                StatusMetadata(frame).Contains("ASP JavaScript (override)"),
            "explicit dialect choice overrides the conflicting document directive");
    const auto xml = TestFiles::TemporaryDirectory("manual-schema.txt");
    TestFiles::WriteBytes(xml, "<!DOCTYPE schema><schema/>");
    Require(frame->Open(TestFiles::Filename(xml), FileEncoding::Utf8).status == OpenStatus::Opened,
            "manual XML fixture opens as plain text");
    ChooseCanonicalMarkup(frame, "XML Document", "XML Schema");
    editor->Send(Message::GetProperty, reinterpret_cast<uintptr_t>("lexer.lang"),
                 reinterpret_cast<intptr_t>(property.data()));
    Require(std::string(property.data()) == "\x{01}\x{10}" && StatusMetadata(frame).Contains("XML Schema (override)") &&
                !frame->DocumentIsModified() && !editor->Send(Message::CanUndo),
            "canonical XML menu choice sniffs schema while retaining original XML options and clean state");
}
void ManualMarkupFamilies(EditorFrame* frame) {
    struct Fixture {
        const char* name;
        const char* choice;
        const char* text;
        const char* dialect;
        const char* options;
        int tabWidth;
    };
    // Original Style_SelectLexer keeps pLex (selected scheme) separate from
    // np2LexLangIndex (sniffed status/dialect), even for conflicting headers.
    for (const auto& fixture :
         {Fixture{"xml-html.txt", "XML Document", "<!DOCTYPE html><html/>", "Web Source Code", "\x{01}\x{10}", 4},
          {"xml-asp.txt", "XML Document", "<%@ Language=\"VBScript\" %>", "ASP VBScript", "\x{01}\x{10}", 4},
          {"web-schema.txt", "Web Source Code", "<!DOCTYPE schema><schema/>", "XML Schema", "\x{0e}\x{10}", 2}}) {
        const auto path = TestFiles::TemporaryDirectory(fixture.name);
        TestFiles::WriteBytes(path, fixture.text);
        Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
                "cross-family manual fixture opens");
        ChooseCanonicalMarkup(frame, fixture.choice, fixture.dialect);
        auto* editor = frame->Editor();
        std::array<char, 8> property{};
        editor->Send(Message::GetProperty, reinterpret_cast<uintptr_t>("lexer.lang"),
                     reinterpret_cast<intptr_t>(property.data()));
        if (std::string(property.data()) != fixture.options ||
            !StatusMetadata(frame).Contains(wxString(fixture.dialect) + " (override)") ||
            editor->Send(Message::GetTabWidth) != fixture.tabWidth)
            std::println(stderr, "Markup family: file={} choice={} property={:02x}{:02x} tabs={:d} status='{}'",
                         fixture.name, fixture.choice, static_cast<unsigned char>(property[0]),
                         static_cast<unsigned char>(property[1]), editor->Send(Message::GetTabWidth),
                         StatusMetadata(frame).utf8_str().data());
        Require(editor->Send(Message::GetLexer) == SCLEX_HTML && std::string(property.data()) == fixture.options &&
                    StatusMetadata(frame).Contains(wxString(fixture.dialect) + " (override)") &&
                    editor->Send(Message::GetTabWidth) == fixture.tabWidth,
                "canonical markup retains chosen lexer family/settings while displaying sniffed dialect");
        NativeDialogs::FileCommandDriver driver(NativeDialogs::FileDialogProfile::Save, wxID_CANCEL);
        TestSyntax::Command(frame, wxID_SAVEAS);
        driver.Stop();
        Require(driver.choosers == 1 && driver.initialType.StartsWith(wxString(fixture.choice) + " (") &&
                    TestEditor::Text(editor) == fixture.text && !frame->DocumentIsModified() &&
                    TestFiles::Bytes(path) == fixture.text && !editor->Send(Message::CanUndo),
                "native Save As starts with chosen scheme filter and Cancel preserves clean document");
        const auto saved = TestFiles::TemporaryDirectory(std::string("saved-") + fixture.name);
        NativeDialogs::FileCommandDriver save(NativeDialogs::FileDialogProfile::Save, wxID_CANCEL,
                                              TestFiles::Filename(saved));
        TestSyntax::Command(frame, wxID_SAVEAS);
        save.Stop();
        if (!std::filesystem::is_regular_file(saved))
            std::println(stderr, "Markup save: requested='{}' actual='{}' initial_type='{}'",
                         TestFiles::Filename(saved).utf8_str().data(), frame->DocumentPath().utf8_str().data(),
                         save.initialType.utf8_str().data());
        Require(save.choosers == 1 && save.initialType.StartsWith(wxString(fixture.choice) + " (") &&
                    TestFiles::Bytes(saved) == fixture.text &&
                    StatusMetadata(frame).Contains(wxString(fixture.dialect) + " (override)"),
                "saving with current family filter preserves sniffed dialect and exact bytes");
    }
}
void AutomaticMarkupFamilies(EditorFrame* frame) {
    // Style_UpdateLexerLang sniffs .xml, while ordinary .html keeps Web's
    // default language. In both cases the matched filename selects the family.
    const auto html = TestFiles::TemporaryDirectory("automatic-directive.html");
    const auto xml = TestFiles::TemporaryDirectory("automatic-directive.xml");
    for (const auto& path : {html, xml}) {
        TestFiles::WriteBytes(path, "<%@ Language=\"VBScript\" %>");
        Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
                "automatic markup family fixture opens");
        std::array<char, 8> property{};
        frame->Editor()->Send(Message::GetProperty, reinterpret_cast<uintptr_t>("lexer.lang"),
                              reinterpret_cast<intptr_t>(property.data()));
        const bool isXml = path == xml;
        const wxString family = isXml ? "XML Document" : "Web Source Code";
        Require(std::string(property.data()) == (isXml ? "\x{01}\x{10}" : "\x{0e}\x{10}") &&
                    StatusMetadata(frame).Contains(isXml ? "ASP VBScript" : "Web Source Code") &&
                    !StatusMetadata(frame).Contains("override") &&
                    frame->Editor()->Send(Message::GetTabWidth) == (isXml ? 4 : 2),
                "automatic XML sniff retains filename family and HTML does not acquire a manual-only sniff");
        NativeDialogs::FileCommandDriver driver(NativeDialogs::FileDialogProfile::Save, wxID_CANCEL);
        TestSyntax::Command(frame, wxID_SAVEAS);
        driver.Stop();
        Require(driver.choosers == 1 && driver.initialType.StartsWith(family + " (") && !frame->DocumentIsModified(),
                "automatic markup native Save As filter follows original filename family");
    }
}
void AutomaticSniffedFamilies(EditorFrame* frame) {
    struct Fixture {
        const char* name;
        const char* text;
        const char* family;
        const char* dialect;
        const char* options;
        int tabWidth;
    };
    // Pinned Styles.cpp keeps the prefix/filename-selected pLex while storing
    // Style_GetDocTypeLanguage in np2LexLangIndex. Only WEB promotes XML to HTML.
    for (const auto& fixture :
         {Fixture{"sample.cfg", R"(<?xml version="1.0"?><root><!-- <%@ Language="VBScript" %> --></root>)",
                  "XML Document", "ASP VBScript", "\x{01}\x{10}", 4},
          {"unknown-markup", R"(<?xml version="1.0"?><root><!-- <%@ Language="VBScript" %> --></root>)", "XML Document",
           "ASP VBScript", "\x{01}\x{10}", 4},
          {"page.asp", "<!DOCTYPE schema><schema/>", "Web Source Code", "XML Schema", "\x{0e}\x{10}", 2},
          {"page.aspx", "<!DOCTYPE schema><schema/>", "Web Source Code", "XML Schema", "\x{0e}\x{10}", 2},
          {"web-promotion.cfg", "<?xml version=\"1.0\"?><!DOCTYPE html><html/>", "Web Source Code", "Web Source Code",
           "\x{0e}\x{10}", 2}}) {
        const auto path = TestFiles::TemporaryDirectory(fixture.name);
        TestFiles::WriteBytes(path, fixture.text);
        Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
                "automatic document-type fixture opens");
        auto* editor = frame->Editor();
        std::array<char, 8> property{};
        editor->Send(Message::GetProperty, reinterpret_cast<uintptr_t>("lexer.lang"),
                     reinterpret_cast<intptr_t>(property.data()));
        if (std::string(property.data()) != fixture.options || editor->Send(Message::GetTabWidth) != fixture.tabWidth)
            std::println(stderr, "Automatic markup: file={} property={:02x}{:02x} tabs={:d} status='{}'", fixture.name,
                         static_cast<unsigned char>(property[0]), static_cast<unsigned char>(property[1]),
                         editor->Send(Message::GetTabWidth), StatusMetadata(frame).utf8_str().data());
        Require(std::string(property.data()) == fixture.options &&
                    editor->Send(Message::GetTabWidth) == fixture.tabWidth &&
                    StatusMetadata(frame).Contains(fixture.dialect) && !StatusMetadata(frame).Contains("override"),
                "automatic header sniff preserves selected family/options/settings and effective dialect");
        NativeDialogs::FileCommandDriver cancel(NativeDialogs::FileDialogProfile::Save, wxID_CANCEL);
        TestSyntax::Command(frame, wxID_SAVEAS);
        cancel.Stop();
        Require(cancel.choosers == 1 && cancel.initialType.StartsWith(wxString(fixture.family) + " (") &&
                    !frame->DocumentIsModified() && TestEditor::Text(editor) == fixture.text &&
                    TestFiles::Bytes(path) == fixture.text,
                "automatic sniffed dialect retains original native family filter and clean text/disk");
        // Native Windows dialogs can append the current default to an
        // unregistered extension. Choose a filename within the asserted filter.
        const auto extension = std::string_view(fixture.family) == "XML Document" ? ".xml" : ".html";
        const auto saved = TestFiles::TemporaryDirectory(std::string("saved-automatic-") + fixture.name + extension);
        NativeDialogs::FileCommandDriver save(NativeDialogs::FileDialogProfile::Save, wxID_CANCEL,
                                              TestFiles::Filename(saved));
        TestSyntax::Command(frame, wxID_SAVEAS);
        save.Stop();
        if (!std::filesystem::is_regular_file(saved))
            std::println(stderr, "Automatic markup save: requested='{}' actual='{}' initial_type='{}'",
                         TestFiles::Filename(saved).utf8_str().data(), frame->DocumentPath().utf8_str().data(),
                         save.initialType.utf8_str().data());
        editor->Send(Message::GetProperty, reinterpret_cast<uintptr_t>("lexer.lang"),
                     reinterpret_cast<intptr_t>(property.data()));
        Require(save.choosers == 1 && save.initialType.StartsWith(wxString(fixture.family) + " (") &&
                    std::string(property.data()) == fixture.options &&
                    editor->Send(Message::GetTabWidth) == fixture.tabWidth &&
                    StatusMetadata(frame).Contains(fixture.dialect) &&
                    frame->DocumentPath() == TestFiles::Filename(saved) && TestFiles::Bytes(saved) == fixture.text &&
                    !frame->DocumentIsModified(),
                "automatic current-family Save As retains effective dialect/options/settings and exact bytes");
    }
}
using TestFiles::Unhex;
void OriginalOracle(EditorFrame* frame) {
    std::ifstream input(std::filesystem::path(MARKUP_REFERENCE));
    Require(input.is_open(), "independently captured original style/fold fixture must open");
    std::string line;
    size_t rows = 0;
    while (std::getline(input, line)) {
        if (line.empty() || line.front() == '#') continue;
        std::istringstream row(line);
        std::string name, state, deleted, textHex, styleHex, foldText;
        std::getline(row, name, '\t');
        std::getline(row, state, '\t');
        std::getline(row, deleted, '\t');
        std::getline(row, textHex, '\t');
        std::getline(row, styleHex, '\t');
        std::getline(row, foldText);
        auto* editor = frame->Editor();
        const auto text = Unhex(textHex);
        if (state == "base") {
            editor->Send(Message::SetSavePoint);
            const auto path = TestFiles::TemporaryDirectory(name);
            TestFiles::WriteBytes(path, text);
            Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened,
                    "original markup fixture Open must succeed");
        } else if (state == "edit") {
            editor->Send(Message::GotoPos, std::stoul(deleted));
            wxKeyEvent event(wxEVT_KEY_DOWN);
            event.m_keyCode = WXK_DELETE;
            event.SetEventObject(editor);
            editor->GetEventHandler()->ProcessEvent(event);
        } else {
            TestSyntax::Command(frame, state == "undo" ? wxID_UNDO : wxID_REDO);
        }
        TestSyntax::Paint(frame);
        Require(TestEditor::Text(editor) == text, "incremental edit/Undo/Redo bytes must match the original");
        const auto styles = Unhex(styleHex);
        Require(styles.size() == text.size(), "original styles must cover every UTF-8 byte");
        for (size_t position = 0; position < styles.size(); ++position) {
            if (editor->Send(Message::GetStyleIndexAt, position) != static_cast<unsigned char>(styles[position])) {
                std::println(stderr, "fixture={} state={} position={:d} expected={:d} actual={:d}", name.c_str(),
                             state.c_str(), position, static_cast<unsigned char>(styles[position]),
                             editor->Send(Message::GetStyleIndexAt, position));
                throw std::runtime_error("markup styles must match independent original observations");
            }
        }
        std::istringstream folds(foldText);
        size_t foldLine = 0;
        while (std::getline(folds, line, ',')) {
            if ((editor->Send(Message::GetFoldLevel, foldLine) & 0xffff) != std::stoi(line)) {
                std::println(stderr, "fixture={} state={} line={:d} expected={:d} actual={:d}", name.c_str(),
                             state.c_str(), foldLine, std::stoi(line), editor->Send(Message::GetFoldLevel, foldLine));
                throw std::runtime_error("markup folds must match independent original observations");
            }
            ++foldLine;
        }
        ++rows;
    }
    Require(rows == 44, "all eleven original fixtures and four editing states must run");
    std::puts("PASS: 44 independent original markup style/fold states including incremental edit and Undo/Redo");
}
void Commands(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    struct Fixture {
        const char* before;
        const char* token;
        const char* after;
    };
    for (const auto& fixture :
         {Fixture{"<p>value</p>", "value", "<p><!--value--></p>"},
          {"<script>const value = 1;</script>", "const", "<script>/*const*/ value = 1;</script>"},
          {"<style>.value {color:red}</style>", "color", "<style>.value {/*color*/:red}</style>"}}) {
        TestEditor::ResetStream(editor, fixture.before, 0, 0);
        TestSyntax::SelectScheme(frame, "Web Source Code", TestSyntax::Command);
        editor->Send(Colourise, 0, -1);
        const auto start = std::string(fixture.before).find(fixture.token);
        editor->Send(SetSel, start, start + std::strlen(fixture.token));
        TestSyntax::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", "Toggle Block Comment"));
        Require(TestEditor::Text(editor) == fixture.after,
                "comment delimiters must follow the original embedded region");
        TestSyntax::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", "Toggle Block Comment"));
        Require(TestEditor::Text(editor) == fixture.before, "second toggle must remove the embedded region comment");
        TestSyntax::Command(frame, wxID_UNDO);
        Require(TestEditor::Text(editor) == fixture.after, "Undo restores the full embedded comment operation");
    }
    struct LineFixture {
        const char* scheme;
        const char* before;
        const char* after;
    };
    for (const auto& fixture : {LineFixture{"Web Source Code", "<script>\nconst value = (1);\n</script>\n",
                                            "<script>\n// const value = (1);\n</script>\n"},
                                {"ASP VBScript", "<%\nvalue = 1\n%>\n", "<%\n' value = 1\n%>\n"}}) {
        TestEditor::ResetStream(editor, fixture.before, 0, 0);
        TestSyntax::SelectScheme(frame, fixture.scheme, TestSyntax::Command);
        editor->Send(Colourise, 0, -1);
        editor->Send(GotoPos, std::string(fixture.before).find("value"));
        TestSyntax::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", "Toggle Line Comment"));
        Require(TestEditor::Text(editor) == fixture.after, "line comments follow original embedded JS/VB regions");
        TestSyntax::Command(frame, wxID_UNDO);
        Require(TestEditor::Text(editor) == fixture.before, "embedded line comment is one Undo action");
    }
    struct Boundary {
        const char* scheme;
        const char* before;
        const char* selection;
        const char* after;
        bool block;
    };
    for (const auto& fixture : {
             Boundary{"Web Source Code", "<script>run()</script>", "run()", "<script>/*run()*/</script>", true},
             Boundary{"Web Source Code", "<style>p{}</style>", "p{}", "<style>/*p{}*/</style>", true},
             Boundary{"Web Source Code", "<script>\nrun()\n</script>", "run()\n", "<script>\n// run()\n</script>",
                      false},
             Boundary{"Web Source Code", "<style>\r\np{}\r\n</style>", "p{}\r\n", "<style>\r\n/*p{}*/\r\n</style>",
                      false},
             Boundary{"ASP VBScript", "<%\nvalue = 1\n%>", "value = 1\n", "<%\n' value = 1\n%>", false},
         }) {
        TestSyntax::SelectScheme(frame, fixture.scheme, TestSyntax::Command);
        const auto start = std::string_view(fixture.before).find(fixture.selection);
        const auto end = start + std::strlen(fixture.selection);
        const auto command = fixture.block ? "Toggle Block Comment" : "Toggle Line Comment";
        for (const bool reverse : {false, true}) {
            TestEditor::ResetStream(editor, fixture.before, reverse ? end : start, reverse ? start : end);
            editor->Send(Colourise, 0, -1);
            TestSyntax::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", command));
            if (TestEditor::Text(editor) != fixture.after)
                std::println(stderr, "Unexpected {} at embedded boundary: {}", command, TestEditor::Text(editor));
            Require(TestEditor::Text(editor) == fixture.after,
                    "the closing tag cannot determine the comment style for selected code");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == fixture.before, "Undo restores the embedded text and markup");
        }
    }
    const std::string braces = "<script>\nconst value = (1);\n</script>\n";
    TestEditor::ResetStream(editor, braces.c_str(), 0, 0);
    TestSyntax::SelectScheme(frame, "Web Source Code", TestSyntax::Command);
    editor->Send(Colourise, 0, -1);
    editor->Send(GotoPos, braces.find('('));
    TestSyntax::Command(frame, frame->GetMenuBar()->FindMenuItem("Search", "Find Matching Brace"));
    Require(editor->Send(GetCurrentPos) == static_cast<intptr_t>(braces.find(')')) && !editor->Send(GetModify) &&
                !editor->Send(CanUndo),
            "shared brace command uses embedded JavaScript token styles without editing");
}
void NativeTabsAndFoldedFind(EditorFrame* frame) {
    auto* editor = frame->Editor();
    editor->Send(Message::SetSavePoint);
    Require(frame->NewDocument(), "New must reset markup file settings");
    const auto choose = [frame](const char* name) { TestSyntax::SelectScheme(frame, name, TestSyntax::Command); };
    choose("Web Source Code");
    TabDialog::Show(frame, [](wxDialog* dialog) {
        TabDialog::Width(dialog, "Scheme Tab Width")->SetValue(6);
        TabDialog::Width(dialog, "Scheme Indentation Width")->SetValue(3);
    });
    choose("ASP JavaScript");
    Require(editor->Send(Message::GetTabWidth) == 6 && editor->Send(Message::GetIndent) == 3,
            "ASP must share changes made in the native HTML Scheme tab controls");
    choose("XML Document");
    Require(editor->Send(Message::GetTabWidth) == 4 && editor->Send(Message::GetUseTabs),
            "XML retains original global 4/4 tabs defaults");
    TabDialog::Show(frame, [](wxDialog* dialog) { TabDialog::Width(dialog, "Global Tab Width")->SetValue(7); });
    choose("SVG");
    Require(editor->Send(Message::GetTabWidth) == 7, "SVG shares XML global inheritance");
    TabDialog::File(frame, 9, 5, true);
    choose("JSPX");
    Require(editor->Send(Message::GetTabWidth) == 9 && editor->Send(Message::GetIndent) == 5,
            "file tab override survives a markup dialect switch");
    choose("Web Source Code");
    const std::string text = "<html>\n<body>\n<p>needle</p>\n</body>\n</html>\n";
    TestEditor::ResetStream(editor, text.c_str(), 0, 0);
    editor->Send(Message::Colourise, 0, -1);
    TestSyntax::Command(frame, frame->GetMenuBar()->FindMenuItem("View", "All Levels"));
    Require(!editor->Send(Message::GetLineVisible, 2), "shared Collapse All hides nested markup");
    NativeSearch::Command(frame, wxID_FIND);
    auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame), wxTextCtrl);
    Require(query, "native Find exposes its query control");
    query->SetValue("needle");
    NativeSearch::NativeF3(query);
    Require(editor->Send(Message::GetSelectionStart) == static_cast<intptr_t>(text.find("needle")) &&
                editor->Send(Message::GetLineVisible, 2) && TestEditor::Text(editor) == text &&
                !editor->Send(Message::GetModify) && !editor->Send(Message::CanUndo),
            "native folded Find reveals the exact markup match without editing or history");
    query->SetValue("body");
    auto* findAll = wxDynamicCast(wxWindow::FindWindowByName("Find All", frame), wxButton);
    Require(findAll, "native Find exposes Find All");
    NativeSearch::Click(wxDynamicCast(query->GetParent(), wxDialog), findAll->GetId());
    const auto openingMark =
        editor->Send(Message::IndicatorValueAt, EditorIndicator::Occurrence, static_cast<intptr_t>(text.find("body")));
    const auto closingMark =
        editor->Send(Message::IndicatorValueAt, EditorIndicator::Occurrence, static_cast<intptr_t>(text.rfind("body")));
    Require(openingMark && closingMark && editor->Occurrences().FindAllCount() == 2 &&
                TestEditor::Text(editor) == text && !editor->Send(Message::GetModify),
            "shared occurrence marks cover opening and closing markup tags without editing");
    NativeSearch::Click(wxDynamicCast(query->GetParent(), wxDialog), wxID_CANCEL);
    NativeSearch::RevealAllFolds(frame);
    Require(editor->Send(Message::GetLineVisible, 3), "shared Expand All restores markup visibility");
    std::puts("PASS: native HTML/XML tabs, alias/file precedence and folded markup Find");
}
void NativeFiles(SettingsStore& settings) {
    auto* frame = new EditorFrame(&settings);
    frame->ShowWithoutActivating();
    auto* editor = frame->Editor();
    editor->Send(Message::SetSavePoint);
    Require(frame->NewDocument(), "New before native file workflow succeeds");
    const std::string text = "<html>\n<body>value</body>\n</html>\n";
    editor->Send(Message::AddText, text.size(), reinterpret_cast<intptr_t>(text.data()));
    const auto html = TestFiles::TemporaryDirectory("native.html");
    const auto xml = TestFiles::TemporaryDirectory("native.xml");
    const auto file = [&](int id, const std::filesystem::path& path, const char* type) {
        NativeDialogs::FileCommandDriver driver(
            id == wxID_OPEN ? NativeDialogs::FileDialogProfile::Open : NativeDialogs::FileDialogProfile::Save,
            wxID_CANCEL, path.empty() ? wxString{} : TestFiles::Filename(path), {}, type);
        TestSyntax::Command(frame, id);
        driver.Stop();
        Require(driver.choosers == 1, "file command must use one native file dialog");
    };
    file(wxID_SAVE, html, "All Files");
    Require(TestFiles::Bytes(html) == text && StatusMetadata(frame).Contains("Web Source Code"),
            "native first Save selects HTML and preserves independent disk bytes");
    file(wxID_SAVEAS, xml, "XML Document");
    Require(TestFiles::Bytes(xml) == text && StatusMetadata(frame).Contains("XML Document (override)"),
            "native XML filter forces XML with exact saved bytes");
    file(wxID_SAVEAS, {}, "Web Source Code");
    Require(frame->DocumentPath() == TestFiles::Filename(xml) &&
                StatusMetadata(frame).Contains("XML Document (override)"),
            "native cancelled Save As preserves current markup dialect");
    file(wxID_OPEN, html, "");
    Require(StatusMetadata(frame).Contains("Web Source Code") && !StatusMetadata(frame).Contains("override"),
            "native different-path Open resets markup to Automatic");
    TestSyntax::SelectScheme(frame, "SVG", TestSyntax::Command);
    Require(frame->Open(TestFiles::Filename(html)).status == OpenStatus::Opened &&
                StatusMetadata(frame).Contains("SVG (override)"),
            "same-path reopen retains the selected markup dialect");
    TestSyntax::SelectScheme(frame, "Automatic", TestSyntax::Command);
    Require(StatusMetadata(frame).Contains("Web Source Code") && TestEditor::Text(editor) == text,
            "explicit Automatic restores HTML without changing text");
    std::puts("PASS: native first Save, XML filter, cancel, Open, same-path override and Automatic");
    frame->Destroy();
}
#ifdef __WXGTK__
class BlockFirstFileAccept final : private wxTimer {
public:
    BlockFirstFileAccept() {
        constexpr int FindChooserIntervalMs = 10;
        Start(FindChooserIntervalMs);
    }
    BlockFirstFileAccept(const BlockFirstFileAccept&) = delete;
    BlockFirstFileAccept& operator=(const BlockFirstFileAccept&) = delete;
    BlockFirstFileAccept(BlockFirstFileAccept&&) = delete;
    BlockFirstFileAccept& operator=(BlockFirstFileAccept&&) = delete;
    ~BlockFirstFileAccept() override {
        Stop();
        if (!chooser_) return;
        ClearBusyCursor();
        g_signal_remove_emission_hook(g_signal_lookup("clicked", GTK_TYPE_BUTTON), clickHook_);
        g_signal_handlers_disconnect_by_data(chooser_, this);
        Unblock();
        g_object_unref(chooser_);
    }
    int responses = 0;
    int clicksWhileBusy = 0;

private:
    void Notify() override {
        if (chooser_) {
            ClearBusyCursor();
            return;
        }
        GList* windows = gtk_window_list_toplevels();
        for (GList* item = windows; item; item = item->next) {
            auto* widget = GTK_WIDGET(item->data);
            if (!GTK_IS_FILE_CHOOSER(widget)) continue;
            if (!GTK_IS_DIALOG(widget)) continue;
            if (!gtk_widget_get_visible(widget)) continue;
            chooser_ = GTK_WIDGET(g_object_ref(widget));
            // Run the injected veto before GTK's own response handlers, then
            // restore them so subsequent clicks use real native validation.
            const auto signal = g_signal_lookup("response", GTK_TYPE_DIALOG);
            // GSignalMatchType is a bitmask; combined enumerators are valid.
            // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
            const auto match = static_cast<GSignalMatchType>(G_SIGNAL_MATCH_ID | G_SIGNAL_MATCH_UNBLOCKED);
            while (const auto handler = g_signal_handler_find(widget, match, signal, 0, nullptr, nullptr, nullptr)) {
                g_signal_handler_block(widget, handler);
                handlers_.push_back(handler);
            }
            g_signal_connect(widget, "response", G_CALLBACK(OnResponse), this);
            clickHook_ = g_signal_add_emission_hook(g_signal_lookup("clicked", GTK_TYPE_BUTTON), 0, CountBusyClicks,
                                                    this, nullptr);
            Stop();
            break;
        }
        g_list_free(windows);
    }
    static void OnResponse(GtkDialog* dialog, gint response, gpointer data) {
        auto& self = *static_cast<BlockFirstFileAccept*>(data);
        if (response != GTK_RESPONSE_ACCEPT) return;
        ++self.responses;
        if (self.responses == 1) {
            g_signal_stop_emission_by_name(dialog, "response");
            self.Unblock();
            // Keep GTK's progress cursor across several 100ms driver polls.
            // A retry must wait, rather than restart asynchronous validation.
            auto* cursor = gdk_cursor_new_for_display(gtk_widget_get_display(self.chooser_), GDK_WATCH);
            gdk_window_set_cursor(gtk_widget_get_window(self.chooser_), cursor);
            g_object_unref(cursor);
            self.busy_ = true;
            constexpr int BusyValidationMs = 400;
            self.StartOnce(BusyValidationMs);
        }
    }
    static gboolean CountBusyClicks(GSignalInvocationHint*, guint, const GValue* values, gpointer data) {
        auto& self = *static_cast<BlockFirstFileAccept*>(data);
        auto* accept = gtk_dialog_get_widget_for_response(GTK_DIALOG(self.chooser_), GTK_RESPONSE_ACCEPT);
        // Observe the click before GTK can intercept its resulting response.
        if (self.busy_ && g_value_get_object(values) == accept) ++self.clicksWhileBusy;
        return TRUE;
    }
    void ClearBusyCursor() {
        if (!busy_) return;
        if (auto* window = gtk_widget_get_window(chooser_)) gdk_window_set_cursor(window, nullptr);
        busy_ = false;
    }
    void Unblock() {
        for (const auto handler : handlers_)
            if (g_signal_handler_is_connected(chooser_, handler)) g_signal_handler_unblock(chooser_, handler);
        handlers_.clear();
    }
    GtkWidget* chooser_ = nullptr;
    std::vector<gulong> handlers_;
    bool busy_ = false;
    gulong clickHook_ = 0;
};
#endif
class MarkupApp final : public wxApp {
public:
    bool OnInit() override {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(TestFiles::TemporaryDirectory("markup.ini")));
        settings_->values = OriginalSettings{};
        settings_->values.favoriteSchemes = "25 26"; // Original XML and Web native filter choices.
        // Preserve the frozen oracle's original host configuration. Favorite
        // preferences belong to the separate native file-dialog workflow.
        auto* frame = new EditorFrame;
        frame->ShowWithoutActivating();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "private compositor presents the markup editor before native style assertions");
#ifdef __WXGTK__
                if (wxGetenv("WXNOTEPAD_TEST_BLOCK_FILE_ACCEPT")) {
                    BlockFirstFileAccept blocker;
                    NativeFiles(*settings_);
                    Require(blocker.responses >= 2, "a blocked first response must be followed by native acceptance");
                    Require(blocker.clicksWhileBusy == 0, "accept must not restart GTK's pending validation");
                    std::puts("PASS: vetoed native file response is retried after GTK finishes validation");
                    result_ = 0;
                    frame->Destroy();
                    ExitMainLoop();
                    return;
                }
#endif
                const auto path = TestFiles::TemporaryDirectory("sample.html");
                TestFiles::WriteBytes(path, "<html>\n<body id=\"page\">&amp;</body>\n</html>\n");
                DocumentSession document(*frame->Editor());
                Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path)}).status == OpenStatus::Opened,
                        "HTML Open must succeed");
                Require(LanguageName(document.Language()) == "Web Source Code",
                        "HTML Open must automatically choose the original Web Source Code scheme");
                Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened,
                        "HTML frame Open must succeed");
                Require(frame->Editor()->Send(Message::GetTabWidth) == 2 &&
                            frame->Editor()->Send(Message::GetIndent) == 2 &&
                            !frame->Editor()->Send(Message::GetUseTabs),
                        "HTML must use independent original 2/2 spaces defaults");
                Detection(frame);
                OriginalOracle(frame);
                Commands(frame);
                NativeTabsAndFoldedFind(frame);
                NativeFiles(*settings_);
                // Keep the new family fixtures independent of the tab and
                // Find dialog preferences exercised on the original frame.
                auto* families = new EditorFrame;
                families->ShowWithoutActivating();
                AutomaticMarkupFamilies(families);
                AutomaticSniffedFamilies(families);
                ManualCanonicalMarkup(families);
                ManualMarkupFamilies(families);
                CheckFinalLink(families->Editor());
                MarkupValues(families->Editor());
                EmbeddedScriptOperators(families->Editor());
                EmbeddedClosingTags(families->Editor());
                AnchorAttributes(families);
                families->Destroy();
                result_ = 0;
                std::puts("PASS: original markup document association");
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
wxIMPLEMENT_APP(MarkupApp);
