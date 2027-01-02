#include "diagnostics/print.h"
#include "status_helpers.h"
#include "app/editor_frame.h"
#include <array>
#include "editor/editor_control.h"
#include "syntax_language_test_helpers.h"
#include "file_helpers.h"
#include "settings/settings_store.h"
#include "file_command_driver.h"
#include "tab_settings_helpers.h"
#include "native_paint_helpers.h"
#include "native_key_helpers.h"
#include "native_search_helpers.h"
#include "native_transform_helpers.h"
#include <SciLexer.h>
#include <wx/wx.h>
#include <wx/statusbr.h>
#include <cstdio>
#include <print>
#include <utility>
#include <sstream>
#include <fstream>
#include <memory>
#include <string_view>
#include <wx/textctrl.h>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}
using TestLanguages::Choose;
struct Dialect {
    const char* name;
    SyntaxLanguage language;
    const char* property;
};
constexpr std::array<Dialect, 3> dialects = {{
    {"GitHub GFM", SyntaxLanguage::MarkdownGitHub, "0"},
    {"GitLab GLFM", SyntaxLanguage::MarkdownGitLab, "1"},
    {"Pandoc", SyntaxLanguage::MarkdownPandoc, "2"},
}};
void MarkdownFontSizes(EditorControl* editor, const Dialect& dialect, intptr_t fontSize) {
    using enum Scintilla::Message;
    for (int style = 0; style <= SCE_MARKDOWN_HARD_LINE_BREAK; ++style) {
        // Independent pinned stlDefault.cpp global roles: margin/Fold -2pt,
        // control characters -1pt; all other Markdown styles inherit 12pt.
        const int offset = style == std::to_underlying(Scintilla::StylesCommon::LineNumber) ||
                                   style == std::to_underlying(Scintilla::StylesCommon::FoldDisplayText)
                               ? 2
                           : style == std::to_underlying(Scintilla::StylesCommon::ControlChar) ? 1
                                                                                               : 0;
        const auto expectedSize = fontSize - offset * Scintilla::FontSizeMultiplier;
        const auto actualSize = editor->Send(StyleGetSizeFractional, style);
        if (actualSize != expectedSize)
            std::println(stderr, "Markdown dialect={} style={} expectedSize={} actualSize={} bodySize={}", dialect.name,
                         style, expectedSize, actualSize, fontSize);
        Require(actualSize == expectedSize,
                "Markdown styles retain the base font and the original smaller Fold Ellipsis font");
    }
}
void Workflows(EditorFrame* frame, SettingsStore& settings) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    editor->Send(SetSavePoint);
    constexpr auto defaultStyle = static_cast<uintptr_t>(std::to_underlying(Scintilla::StylesCommon::Default));
    const auto fontSize = editor->Send(StyleGetSizeFractional, defaultStyle);
    Require(fontSize == 12 * Scintilla::FontSizeMultiplier, "Markdown fixture retains its explicit 12pt body font");
    const char* text = "# First\nbody\n## Second\nneedle\n";
    for (const auto& dialect : dialects) {
        const auto path = TestFiles::TemporaryDirectory("workflow.md");
        TestFiles::WriteBytes(path, text);
        Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened, "Markdown workflow must Open");
        Choose(frame, dialect.name);
        std::array<char, 8> property{};
        editor->Send(GetProperty, reinterpret_cast<uintptr_t>("lexer.lang"),
                     reinterpret_cast<intptr_t>(property.data()));
        Require(editor->Send(GetLexer) == SCLEX_MARKDOWN && std::string(property.data()) == dialect.property,
                "native Markdown choice must install the original lexer and dialect property");
        Require(editor->Send(GetTabWidth) == 7 && editor->Send(GetIndent) == 3 && !editor->Send(GetUseTabs),
                "Markdown dialects inherit the selected global indentation defaults");
        Require(editor->Send(StyleGetStrike, SCE_MARKDOWN_STRIKEOUT) &&
                    editor->Send(StyleGetUnderline, SCE_MARKDOWN_SUBSCRIPT) &&
                    editor->Send(StyleGetEOLFilled, SCE_MARKDOWN_BLOCKQUOTE) &&
                    editor->Send(StyleGetItalic, SCE_MARKDOWN_EM_ASTERISK) &&
                    editor->Send(StyleGetBold, SCE_MARKDOWN_HEADER1) &&
                    editor->Send(StyleGetFore, SCE_MARKDOWN_PLAIN_LINK) == 0x008064 &&
                    editor->Send(StyleGetFore, SCE_H_TAG) == 0x008064,
                "Markdown installs original line flags, emphasis, headings, links and embedded HTML attributes");
        MarkdownFontSizes(editor, dialect, fontSize);
        Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                    StatusMetadata(frame).Contains(wxString(dialect.name) + " (override)"),
                "same-path reopen retains the explicit Markdown dialect");
        Choose(frame, "Plain Text");
        Require(editor->Send(GetLexer) == SCLEX_NULL && !editor->Send(StyleGetStrike, SCE_MARKDOWN_STRIKEOUT) &&
                    !editor->Send(StyleGetUnderline, SCE_MARKDOWN_SUBSCRIPT) &&
                    !editor->Send(StyleGetEOLFilled, SCE_MARKDOWN_BLOCKQUOTE),
                "highlight suspension clears obsolete Markdown line flags and filled backgrounds");
        Choose(frame, dialect.name);
        Require(TestEditor::Text(editor) == text && !editor->Send(CanUndo) && !frame->DocumentIsModified(),
                "dialect changes and highlight resume preserve document bytes and history");
        TestSyntax::Command(frame, frame->GetMenuBar()->FindMenuItem("View", "All Levels"));
        Require(!editor->Send(GetLineVisible, 1), "Markdown heading collapse hides the body");
        Choose(frame, "Plain Text");
        Require(editor->Send(GetLineVisible, 1) &&
                    !(static_cast<unsigned>(editor->Send(GetFoldLevel, 0)) &
                      static_cast<unsigned>(std::to_underlying(Scintilla::FoldLevel::HeaderFlag))),
                "highlight suspension clears obsolete heading folds and reveals their hidden text");
        Choose(frame, dialect.name);
        TestSyntax::Command(frame, frame->GetMenuBar()->FindMenuItem("View", "All Levels"));
        NativeSearch::RevealAllFolds(frame);
        Require(editor->Send(GetLineVisible, 1), "Markdown heading expand restores the body");
        TestEditor::ResetStream(editor, "text\n");
        TestSyntax::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", "Toggle Line Comment"));
        Require(TestEditor::Text(editor) == "text\n" && !editor->Send(CanUndo),
                "Markdown has no original line-comment delimiter");
        editor->Send(SetSel, 0, 4);
        TestSyntax::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", "Toggle Block Comment"));
        Require(TestEditor::Text(editor) == "<!--text-->\n", "Markdown block comments retain original HTML delimiters");
        TestSyntax::Command(frame, wxID_UNDO);
        Require(TestEditor::Text(editor) == "text\n", "Markdown comments remain undoable");
        editor->Send(SetSavePoint);
        TabDialog::Show(frame, [](wxDialog* dialog) {
            TabDialog::Toggle(TabDialog::Option(dialog, "Use Global Tab Settings"), false);
            Require(TabDialog::Width(dialog, "Scheme Tab Width")->GetValue() == 4 &&
                        TabDialog::Width(dialog, "Scheme Indentation Width")->GetValue() == 4,
                    "Markdown retains original independent 4/4 defaults");
            TabDialog::Width(dialog, "Scheme Tab Width")->SetValue(5);
            TabDialog::Width(dialog, "Scheme Indentation Width")->SetValue(2);
        });
        for (const auto& other : dialects) {
            Choose(frame, other.name);
            Require(editor->Send(GetTabWidth) == 5 && editor->Send(GetIndent) == 2,
                    "all Markdown dialects share the original Markdown tab settings");
        }
        SettingsStore reloaded(settings.Path());
        const auto saved = reloaded.values.indentation
                               .schemeTabs[static_cast<size_t>(std::to_underlying(SyntaxLanguage::MarkdownGitHub))];
        Require(saved.tabWidth == 5 && saved.indentWidth == 2 && !saved.useGlobal,
                "native Tab Settings persists to the shared original Markdown section");
        settings.values.indentation
            .schemeTabs[static_cast<size_t>(std::to_underlying(SyntaxLanguage::MarkdownGitHub))] = OriginalTabs{};
        Require(settings.SaveSchemeTabs(dialect.language), "Markdown tab defaults must restore through every dialect");
        const std::string bytes = std::string("\x{EF}\x{BB}\x{BF}") + "# UTF-8 \x{E7}\x{95}\x{8C}\r\n" + text;
        TestFiles::WriteBytes(path, bytes);
        Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened, "BOM Markdown must Open");
        Choose(frame, dialect.name);
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == bytes,
                "ordinary Markdown Save preserves BOM, Unicode and mixed EOL bytes");
        const auto current = TestFiles::TemporaryDirectory("current.txt");
        Require(frame->SaveAs(TestFiles::Filename(current)).status == SaveStatus::Saved &&
                    StatusMetadata(frame).Contains(dialect.name) && TestFiles::Bytes(current) == bytes,
                "current-scheme Save As retains explicit dialect and exact saved bytes");
        const auto renamed = TestFiles::TemporaryDirectory("renamed.md");
        Require(frame->SaveAs(TestFiles::Filename(renamed), {}, SaveType::AllFiles).status == SaveStatus::Saved &&
                    StatusMetadata(frame).Contains("GitHub GFM") && TestFiles::Bytes(renamed) == bytes,
                "All Files Save As recognizes Markdown with original default GitHub dialect");
        const auto explicitPath = TestFiles::TemporaryDirectory("explicit.txt");
        Require(frame->SaveAs(TestFiles::Filename(explicitPath), {}, dialect.language).status == SaveStatus::Saved &&
                    StatusMetadata(frame).Contains(dialect.name) && TestFiles::Bytes(explicitPath) == bytes,
                "explicit Markdown Save As type overrides conflicting extension and preserves bytes");
        Require(frame->NewDocument(), "clean Markdown allows New");
        Choose(frame, dialect.name);
        TestEditor::Append(frame, text);
        const auto first = TestFiles::TemporaryDirectory("first.md");
        Require(frame->SaveFirst(TestFiles::Filename(first)).status == SaveStatus::Saved &&
                    StatusMetadata(frame).Contains(dialect.name) && TestFiles::Bytes(first) == text,
                "first Save retains selected dialect and typed Markdown bytes");
        const auto nativePath = TestFiles::TemporaryDirectory(std::string(dialect.name) + ".md");
        NativeDialogs::FileCommandDriver nativeSave(NativeDialogs::FileDialogProfile::Save, wxID_CANCEL,
                                                    TestFiles::Filename(nativePath));
        TestSyntax::Command(frame, wxID_SAVEAS);
        nativeSave.Stop();
        Require(nativeSave.choosers == 1 && nativeSave.initialType.StartsWith("Markdown (*.") &&
                    nativeSave.initialType.Contains("*.md") && TestFiles::Bytes(nativePath) == text &&
                    StatusMetadata(frame).Contains(dialect.name),
                "native Save As uses the shared Markdown extension filter and preserves selected dialect");
    }
    for (const auto* extension : {"md", "MARKDOWN", "mdown", "mkdn", "mkd", "litcoffee", "rmd", "jmd"}) {
        const auto path = TestFiles::TemporaryDirectory(std::string("extra.") + extension);
        TestFiles::WriteBytes(path, "<!DOCTYPE html><html/>\n");
        NativeDialogs::FileCommandDriver open(NativeDialogs::FileDialogProfile::Open, wxID_CANCEL,
                                              TestFiles::Filename(path));
        TestSyntax::Command(frame, wxID_OPEN);
        open.Stop();
        Require(open.choosers == 1 && editor->Send(GetLexer) == SCLEX_MARKDOWN &&
                    StatusMetadata(frame).Contains("GitHub GFM"),
                "all original Markdown extensions take precedence over markup header sniffing in native Open");
    }
    std::puts(
        "PASS: Markdown recognition, dialect lifecycle, styles/fonts, folds, comments, shared tabs and saved bytes");
}
void NativeStylesAndFoldSearch(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Choose(frame, "Pandoc");
    const char* sample = "# Native Markdown\nH~2~O x^2^ ~~strike~~ *emphasis* **strong**\n\n> filled "
                         "quote\n\n---\n\n## Nested\nneedle\n";
    TestEditor::ResetStream(editor, sample);
    TestSyntax::Paint(frame);
    NativePaint::Complete(editor);
    TestSyntax::Style(editor, std::string_view(sample).find("^2^"), SCE_MARKDOWN_SUPERSCRIPT);
    const auto position = std::string_view(sample).find("^2^");
    const auto x = static_cast<int>(editor->Send(PointXFromPosition, 0, position));
    const auto y = static_cast<int>(editor->Send(PointYFromPosition, 0, position));
    const auto width = static_cast<int>(editor->Send(PointXFromPosition, 0, position + 3)) - x;
    const wxRect area(x, y, width, static_cast<int>(editor->Send(TextHeight, 1)));
    const auto overlined = NativePaint::Read(editor, area);
    editor->Send(StyleSetOverline, SCE_MARKDOWN_SUPERSCRIPT, false);
    NativePaint::Complete(editor);
    const auto plain = NativePaint::Read(editor, area);
    Require(overlined != plain, "original superscript overline must draw on the actual native editor surface");
    editor->Send(StyleSetOverline, SCE_MARKDOWN_SUPERSCRIPT, true);
    NativePaint::Complete(editor);
    std::println(
        "Native Markdown dpi={:d} scale={:.2f} default-point-size={:d} text-height={:d} overline-pixels-observed=1",
        editor->GetDPI().y, editor->GetContentScaleFactor(),
        editor->Send(StyleGetSizeFractional,
                     static_cast<uintptr_t>(std::to_underlying(Scintilla::StylesCommon::Default))),
        editor->Send(TextHeight, 1));
    wxString samplePath;
    if (wxGetEnv("WXNOTEPAD_MARKDOWN_SAMPLE", &samplePath) && !samplePath.empty()) {
        const wxRect sampleArea(0, 0, std::min(editor->GetClientSize().x, 700),
                                std::min(editor->GetClientSize().y, 260));
        const auto pixels = NativePaint::Read(editor, sampleArea);
        wxImage image(sampleArea.width, sampleArea.height);
        for (size_t index = 0; index < pixels.size(); ++index) {
            image.GetData()[index * 3] = pixels[index].Red();
            image.GetData()[index * 3 + 1] = pixels[index].Green();
            image.GetData()[index * 3 + 2] = pixels[index].Blue();
        }
        Require(image.SaveFile(samplePath, wxBITMAP_TYPE_PNG), "native Markdown style sample must save");
    }
    TestSyntax::Command(frame, frame->GetMenuBar()->FindMenuItem("View", "All Levels"));
    Require(!editor->Send(GetLineVisible, 8), "Markdown search target starts folded");
    editor->Send(GotoPos, 0);
    TestSyntax::Command(frame, wxID_FIND);
    auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame), wxTextCtrl);
    Require(query, "native Find must expose its query");
    query->SetValue("needle");
    NativeSearch::NativeF3(query);
    const auto found = std::string_view(sample).find("needle");
    NativeSearch::Selection(editor, static_cast<intptr_t>(found), static_cast<intptr_t>(found + 6),
                            "native Find selects the hidden Markdown match");
    Require(editor->Send(GetLineVisible, 8), "search unfolds the matched Markdown heading body");
    wxDynamicCast(query->GetParent(), wxDialog)->Hide();
    TestSyntax::Command(frame, frame->GetMenuBar()->FindMenuItem("Search", "Goto Block Start"));
    // Independently observed for this sample with original command 40485.
    constexpr intptr_t originalBlockStartByte = 90;
    NativeSearch::Selection(editor, originalBlockStartByte, originalBlockStartByte,
                            "Markdown block navigation matches the original heading byte position");
    Require(TestEditor::Text(editor) == sample && !editor->Send(CanUndo) && !frame->DocumentIsModified(),
            "folding, native search, navigation and style rendering preserve bytes, history and save point");
    std::puts("PASS: actual native overline rendering, retained style sample, folding/search and navigation");
}
void OriginalOracle(EditorFrame* frame) {
    const auto rows = TestLanguages::OriginalStyleFoldStates(
        frame, std::filesystem::path(MARKDOWN_REFERENCE),
        [frame](const std::string& name, const std::string& text) {
            const auto path = TestFiles::TemporaryDirectory("oracle.md");
            TestFiles::WriteBytes(path, text);
            Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened,
                    "original Markdown fixture Open must succeed");
            Choose(frame, name.c_str());
        },
        [](EditorFrame* frame) {
            using enum Scintilla::Message;
            auto* editor = frame->Editor();
            TestSyntax::Paint(frame);
            NativePaint::Complete(editor);
            // Scroll through the actual viewport to complete styling below the
            // initial visible page; do not replace incremental styling with Colourise.
            const auto firstVisible = editor->Send(GetFirstVisibleLine);
            editor->Send(SetFirstVisibleLine, editor->Send(GetLineCount));
            TestSyntax::Paint(frame);
            NativePaint::Complete(editor);
            editor->Send(SetFirstVisibleLine, firstVisible);
            TestSyntax::Paint(frame);
            NativePaint::Complete(editor);
        },
        "Markdown styles must match independent original observations",
        "Markdown folds must match independent original observations");
    Require(rows == 48, "all three original dialects and four editing states must run");
    std::puts(
        "PASS: 48 independent original Markdown dialect style/fold states including incremental edit and Undo/Redo");
}
void LinkTargets(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto checkDelimiters = [&] {
        const auto check = [&](const std::string& link, const std::string& name) {
            const auto text = link + "\n\n<a id='" + name + "'>";
            const auto caret = static_cast<intptr_t>(link.find("two"));
            TestEditor::ResetStream(editor, text.c_str(), caret, caret);
            editor->Send(Colourise, 0, -1);
            const auto open = [&] {
                Require(frame->OpenSelection(true), "open the local Markdown fragment");
                TestEditor::RequireSelection(editor, static_cast<intptr_t>(text.find("id=")),
                                             static_cast<intptr_t>(text.size() - 1),
                                             "link delimiters and escapes preserve the complete destination");
            };
            open();
            if (link.contains("<#")) {
                editor->Send(SetSel, link.rfind('>'), link.find('#'));
                open();
            }
        };
        check("[jump](<#part);two>)", "part);two");
        check("[jump](<#part(;two>)", "part(;two");
        check(R"([jump](<#part\>two>))", "part>two");
        check(R"([jump](<#part\<two> 'title'))", "part<two");
        check(R"([jump](<#part\\\>two>))", R"(part\\>two)");
        check(R"([jump](<#part\two\\>))", R"(part\two\\)");
        check(R"([jump](<#part\two\>))", R"(part\two\)");
        check("[jump](#part;two \"chapter (\")", "part;two");
        check("[jump](#part;two 'chapter (')", "part;two");
        check("[jump](#part;two (chapter (1)))", "part;two");
    };
    const std::string source = "[jump](#target)\n\n<a id='target'>\n";
    const auto start = static_cast<intptr_t>(source.find("id="));
    for (const auto& dialect : dialects) {
        Choose(frame, dialect.name);
        TestEditor::ResetStream(editor, source.c_str(), 10, 10);
        editor->Send(Colourise, 0, -1);
        Require(editor->Send(GetStyleIndexAt, 10) == SCE_MARKDOWN_PAREN_LINK, "lexer recognizes the local fragment");
        Require(frame->OpenSelection(), "resolve an anchor from inside a styled Markdown destination");
        TestEditor::RequireSelection(editor, start, start + 11, "caret navigation excludes Markdown delimiters");
        for (const auto style : {SCE_MARKDOWN_PAREN_LINK, SCE_MARKDOWN_ANGLE_LINK, SCE_MARKDOWN_PLAIN_LINK})
            Require(editor->Send(StyleGetHotSpot, style), "Markdown destinations inherit the global link hotspot");
        Require(!editor->Send(StyleGetHotSpot, SCE_MARKDOWN_LINK_TEXT), "the displayed label is not a destination");
        checkDelimiters();
        Choose(frame, "Plain Text");
        Require(!editor->Send(StyleGetHotSpot, SCE_MARKDOWN_PAREN_LINK), "leaving Markdown clears link hotspots");
        checkDelimiters();
    }
}
void NativeUrlRanges(EditorControl* editor) {
    using enum Scintilla::Message;
    constexpr auto link = std::to_underlying(Scintilla::IndicatorNumbers::Link);
    bool correct = true;
    const auto check = [&](const std::string& text, intptr_t first, intptr_t last) {
        const auto lead = static_cast<intptr_t>(text.find('\x81'));
        EditorCoreObservation::SetNativeText(*editor, text, {{lead, lead + 2}});
        Require(editor->IsNativeTrailByte(lead + 1), "URL fixture contains one retained GBK pair");
        editor->Send(Colourise, 0, -1);
        const auto begin = editor->Send(IndicatorStart, link, first);
        const auto end = editor->Send(IndicatorEnd, link, first);
        if (!editor->Send(IndicatorValueAt, link, first) || begin != first || end != last) {
            std::println(stderr, "GBK trail '{}' at {}: link {}..{}, expected {}..{}", text[lead + 1], lead + 1, begin,
                         end, first, last);
            correct = false;
        }
    };
    for (const char trail : {']', '[', '\\', '|', '^'}) {
        const auto address = std::string("https://host/\x81") + trail + "/path";
        check(address + "]next", 0, std::ssize(address));
    }
    for (const auto* address : {"https://host/path", "WWW.example.invalid/path"}) {
        const auto text = std::string("\x81w") + address;
        check(text, 2, std::ssize(text));
    }
    EditorCoreObservation::SetNativeText(*editor, "\x81Www.example.invalid", {{0, 2}});
    editor->Send(Colourise, 0, -1);
    Require(correct && !editor->Send(IndicatorValueAt, link, 1),
            "GBK trail bytes cannot delimit, extend or introduce a link");
}
void NativeLinkDelimiters(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto path = TestFiles::TemporaryDirectory("titles.txt");
    TestFiles::WriteBytes(path, "seed");
    const EncodingChoice gbk(FileEncoding::Gbk, false, true);
    Require(frame->OpenRestartDocument(TestFiles::Filename(path), gbk, std::nullopt, false, 0, 0).status ==
                OpenStatus::Opened,
            "open a GBK document with inline links");
    NativeUrlRanges(editor);
    const std::string plain = "\x81](#part;two)\n<i id='part;two'>";
    EditorCoreObservation::SetNativeText(*editor, plain, {{0, 2}});
    const auto caret = static_cast<intptr_t>(plain.find("part"));
    editor->Send(GotoPos, caret);
    Require(frame->OpenSelection(true), "handle plain text after a GBK character");
    TestEditor::RequireSelection(editor, caret, caret, "a trail byte cannot introduce an inline link");
    for (const auto* title : {"'\x81\\'", "\"\x81\\\"", "(\x81\\)"}) {
        const auto text = std::string("[go](#part;two ") + title + ")\n<i id='part'>\n<i id='part;two'>";
        const auto lead = static_cast<intptr_t>(text.find('\x81'));
        EditorCoreObservation::SetNativeText(*editor, text, {{lead, lead + 2}});
        Require(editor->IsNativeTrailByte(lead + 1), "a GBK title ends with a backslash trail byte");
        editor->Send(GotoPos, text.find("part"));
        Require(frame->OpenSelection(true), "resolve a link followed by a GBK title");
        TestEditor::RequireSelection(editor, text.rfind("id="), text.size() - 1,
                                     "a trail byte cannot escape the closing title delimiter");
    }
#ifdef __WXMSW__
    // GBK 81 7C and 81 60 contain the two ASCII-looking token delimiters.
    for (const auto& [trail, character] : {std::pair{'|', "亅"}, std::pair{'`', "乣"}}) {
        const auto text = std::string("#left\x81") + trail + "right\n<i id='left" + character + "right'>";
        const auto lead = static_cast<intptr_t>(text.find('\x81'));
        EditorCoreObservation::SetNativeText(*editor, text, {{lead, lead + 2}});
        for (const auto pos : {text.find("left"), text.find("right")}) {
            editor->Send(GotoPos, pos);
            Require(frame->OpenSelection(true), "resolve the complete native fragment on either side of a GBK pair");
            TestEditor::RequireSelection(editor, text.find("id="), text.size() - 1,
                                         "a GBK trail byte cannot split a caret target");
        }
    }
    // C3 A9 means 茅 in GBK and é in UTF-8. Only the name contains native bytes.
    for (const bool native : {false, true}) {
        const auto text = std::string(native ? "#茅" : "#é") + "\n<a name='\xc3\xa9'>\n<i id='é'>";
        const auto lead = static_cast<intptr_t>(text.find("\xc3\xa9", text.find('\n')));
        EditorCoreObservation::SetNativeText(*editor, text, {{lead, lead + 2}});
        editor->Send(SetSel, 0, text.find('\n'));
        Require(frame->OpenSelection(true), "resolve a fragment among mixed GBK and UTF-8 attributes");
        const auto start = text.find(native ? "name=" : "id=");
        TestEditor::RequireSelection(editor, start, text.find('>', start),
                                     "anchor values compare decoded characters even when the stored bytes agree");
    }
#endif
}
class MarkdownApp final : public wxApp {
public:
    bool OnInit() override {
        wxInitAllImageHandlers();
        settings_ =
            std::make_unique<SettingsStore>(TestFiles::Filename(TestFiles::TemporaryDirectory("wxnotepad.ini")));
        settings_->values = OriginalSettings{};
        settings_->values.wordWrap = false;
        settings_->values.warnLineEndings = false;
        settings_->values.indentation.detectIndentation = false;
        settings_->values.indentation.globalTabs = {7, 3, true};
        auto* frame = new EditorFrame(settings_.get());
        TestEditor::UseFixedWidthFont(frame->Editor());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "native Markdown view is presented before observing incremental styling");
                OriginalOracle(frame);
                Workflows(frame, *settings_);
                NativeStylesAndFoldSearch(frame);
                LinkTargets(frame);
                NativeLinkDelimiters(frame);
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}", error.what());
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
wxIMPLEMENT_APP(MarkdownApp);
