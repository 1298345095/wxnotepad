#include "syntax/syntax_detection.h"
#include "diagnostics/print.h"
#include "syntax_language_test_helpers.h"
#include "native_paint_helpers.h"
#include "native_renderer_helpers.h"
#include "settings/settings_store.h"
#include "native_dialog_helpers.h"
#include "tab_settings_helpers.h"
#include <wx/wx.h>
#include <array>
#include <cstdio>
#include <tuple>

namespace {
using Scintilla::Message;
using TestLanguages::Choose;
using TestLanguages::Require;

void Paint(EditorFrame* frame) {
    auto* editor = frame->Editor();
    NativePaint::Complete(editor);
    const auto length = editor->Send(Message::GetLength);
    if (editor->Send(Message::GetEndStyled) < length) {
        // The source fixture can extend below the Windows viewport at
        // high DPI. Scroll its final byte into view to receive real native
        // incremental styling, then restore the original viewport and selection.
        const auto firstLine = editor->Send(Message::GetFirstVisibleLine);
        editor->Send(Message::ScrollRange, length, length);
        NativePaint::Complete(editor);
        editor->Send(Message::SetFirstVisibleLine, firstLine);
        NativePaint::Complete(editor);
    }
    Require(editor->Send(Message::GetEndStyled) >= length, "native rendering styles the whole script fixture");
}
std::array<TestLanguages::SchemeFixture, 2> Schemes() {
    return {{{"Swift Source", LanguageForPath("sample.swift"), SCLEX_SWIFT, "swift",
              R"(struct Sample {
    func run() {
        print(42)
    }
}
)",
              "//", "/*", "*/", "Swift Source"},
             {"Zig Source", LanguageForPath("sample.zig"), SCLEX_ZIG, "zig",
              R"(const Sample = struct {
    fn run() void {
        print(42);
    }
};
)",
              "//", nullptr, nullptr, "Zig Source"}}};
}
void Recognition(EditorFrame* frame) {
    for (const auto& [suffix, lexer] :
         {std::pair{"swift", SCLEX_SWIFT}, {"SWIFT", SCLEX_SWIFT}, {"zig", SCLEX_ZIG}, {"ZiG", SCLEX_ZIG}}) {
        const auto path = TestFiles::TemporaryDirectory(std::string("recognition.") + suffix);
        TestFiles::WriteBytes(path, "// source 界\n");
        Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened, "source document opens");
        Require(frame->Editor()->Send(Message::GetLexer) == lexer,
                "every original Swift/Zig extension selects its dedicated lexer");
    }
    SyntaxExtensions ambiguous = {{LanguageForPath("file.swift"), "shared"}, {LanguageForPath("file.zig"), "shared"}};
    Require(LanguageForPath("file.shared", ambiguous) == LanguageForPath("file.swift") &&
                LanguageForPath("file.shared", ambiguous, "82,75") == LanguageForPath("file.zig"),
            "ambiguous associations retain original default and configured favorite priorities");
    Require(LanguageForPath("file.unknown") == SyntaxLanguage::PlainText &&
                LanguageForPath("file.cpp") == SyntaxLanguage::Cpp,
            "unknown extensions and existing language recognition remain unchanged");
}
void Choosers(EditorFrame* frame, SettingsStore& settings) {
    settings.values.favoriteSchemes = "75,82,2";
    const std::array favorites = {"Swift Source", "Zig Source", "Java Source"};
    TestLanguages::ScriptChoosers(frame, settings, Schemes(), favorites);
}
void OriginalOracle(EditorFrame* frame) {
    const auto rows = TestLanguages::OriginalStyleFoldStates(
        frame, std::filesystem::path(SWIFT_ZIG_REFERENCE),
        [frame](const std::string& name, const std::string& text) {
            const auto path = TestFiles::TemporaryDirectory(name);
            TestFiles::WriteBytes(path, text);
            Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened,
                    "independent original script fixture opens");
        },
        Paint, "every original script style byte matches", "every original script fold level matches");
    Require(rows == 16, "four complete/incomplete source fixtures each replay edit, Undo and Redo");
}
void Operations(EditorFrame* frame) {
    const auto rows =
        TestLanguages::OriginalScriptOperations(frame, std::filesystem::path(SWIFT_ZIG_OPERATIONS_REFERENCE), Paint);
    Require(rows == 34, "all independent script completion, insertion, comment and protection operations run");
}
void Workflows(EditorFrame* frame, SettingsStore& settings) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto font = editor->Send(StyleGetSizeFractional, static_cast<uintptr_t>(Scintilla::StylesCommon::Default));
    for (const auto& fixture : Schemes()) {
        editor->Send(SetSavePoint);
        Choose(frame, "Automatic");
        const auto path = TestFiles::TemporaryDirectory(std::string("workflow.") + fixture.extension);
        TestFiles::WriteBytes(path, fixture.text);
        Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened, "script workflow opens");
        Paint(frame);
        Require(editor->Send(GetTabWidth) == 7 && editor->Send(GetIndent) == 3 && !editor->Send(GetUseTabs),
                "scripts inherit global tab settings");
        TestLanguages::ResumeHighlighting(frame, fixture, path, font);
        const auto numberStyle = fixture.lexer == SCLEX_SWIFT ? SCE_SWIFT_NUMBER : SCE_ZIG_NUMBER;
        Require(editor->Send(StyleGetFore, numberStyle) == 0x0000ff,
                "Default theme retains the pinned original number color");
        const auto dark = frame->GetMenuBar()->FindMenuItem("Settings", "Dark");
        Require(dark != wxNOT_FOUND, "Settings Appearance Color Mode Dark command exists");
        TestSyntax::Command(frame, dark);
        Require(editor->Send(StyleGetFore, numberStyle) == 0x4c4cf8 &&
                    editor->Send(StyleGetSizeFractional, static_cast<uintptr_t>(Scintilla::StylesCommon::Default)) ==
                        font,
                "Dark uses the distributed original number color and inherits the code font");
        const auto light = frame->GetMenuBar()->FindMenuItem("Settings", "Light");
        Require(light != wxNOT_FOUND, "Settings Appearance Color Mode Light command exists");
        TestSyntax::Command(frame, light);

        TestLanguages::ScriptSchemeHistory(frame, fixture, Paint);
        TabDialog::Show(frame, [](wxDialog* dialog) {
            Require(TabDialog::Option(dialog, "Use Global Tab Settings")->GetValue(),
                    "original source schemes inherit global tab settings by default");
            TabDialog::Toggle(TabDialog::Option(dialog, "Use Global Tab Settings"), false);
            Require(TabDialog::Width(dialog, "Scheme Tab Width")->GetValue() == 4 &&
                        TabDialog::Width(dialog, "Scheme Indentation Width")->GetValue() == 4,
                    "original source schemes retain independent 4/4 defaults");
            TabDialog::Width(dialog, "Scheme Tab Width")->SetValue(5);
            TabDialog::Width(dialog, "Scheme Indentation Width")->SetValue(2);
        });
        Require(editor->Send(GetTabWidth) == 5 && editor->Send(GetIndent) == 2,
                "native Tab Settings apply to each source scheme");
        SettingsStore reloaded(settings.Path());
        const auto& saved = reloaded.values.schemeTabs[static_cast<size_t>(std::to_underlying(fixture.language))];
        Require(saved.tabWidth == 5 && saved.indentWidth == 2 && !saved.useGlobal,
                "native scheme tab overrides persist under the original identity");
        const auto variables = TestFiles::TemporaryDirectory(std::string("variables.") + fixture.extension);
        const std::string variableText = R"(# tab-width: 6; c-basic-offset: 2; indent-tabs-mode: nil
)";
        TestFiles::WriteBytes(variables, variableText + fixture.text);
        Require(frame->Open(TestFiles::Filename(variables)).status == OpenStatus::Opened &&
                    editor->Send(GetTabWidth) == 6 && editor->Send(GetIndent) == 2 && !editor->Send(GetUseTabs),
                "file variables override scheme tab settings");
        TestLanguages::SaveNaming(frame, fixture, path);
        const auto savedBytes = TestFiles::Bytes(path);
        Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                    frame->ReloadAsUtf8().status == OpenStatus::Opened && editor->Send(GetLexer) == fixture.lexer &&
                    TestFiles::Bytes(path) == savedBytes && !editor->Send(CanUndo),
                "source-encoding reload retains scheme, actual bytes and clean replacement history");
        Require(frame->NewDocument(), "clean script permits New");
        Require(frame->OpenRestartDocument(TestFiles::Filename(path), EncodingChoice{FileEncoding::Utf8, true},
                                           fixture.language, false, 0, 0)
                            .status == OpenStatus::Opened &&
                    editor->Send(GetLexer) == fixture.lexer && frame->DocumentHasUtf8Bom(),
                "script restart restores override and BOM identity");
    }
    TestLanguages::NativeFiles(frame, Schemes());
}
void SchemeSwitches(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    for (const auto& fixture : Schemes()) {
        Choose(frame, "TypeScript");
        Choose(frame, fixture.name);
        Require(editor->Send(GetPropertyInt, reinterpret_cast<uintptr_t>("lexer.lang")) == 0,
                "Swift/Zig installation clears preceding dialect properties");
        TestEditor::ResetStream(editor, "alpha alpine al", 15, 15);
        TestSyntax::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", "Complete Word"));
        Require(editor->Send(AutoCActive), "document completion opens the real native popup");
        Choose(frame, "Plain Text");
        Require(!editor->Send(AutoCActive) && !editor->Send(CanUndo),
                "scheme switch clears completion without adding history");
        TestEditor::ResetStream(editor, "pri", 3, 3);
        TestSyntax::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", "Complete Word"));
        Require(!editor->Send(AutoCActive) && TestEditor::Text(editor) == "pri",
                "Plain Text does not retain Swift/Zig keyword lists");
        Choose(frame, "C/C++");
        TestEditor::ResetStream(editor, "comptime\n", 0, 0);
        Paint(frame);
        Require(editor->Send(GetStyleIndexAt, 0) == SCE_C_IDENTIFIER,
                "returning to an existing lexer does not retain Zig keywords");
        Choose(frame, "Automatic");
        editor->Send(SetSavePoint);
    }
}
void LargeDocuments(EditorFrame* frame) {
    using enum Scintilla::Message;
    constexpr size_t LargeDocumentBytes = 33U * 1024U * 1024U;
    const std::string comment = "// " + std::string(124, 'x') + "\n";
    for (const auto& fixture : Schemes()) {
        Choose(frame, "Automatic");
        const auto path = TestFiles::TemporaryDirectory(std::string("large.") + fixture.extension);
        std::string bytes = fixture.text;
        bytes.reserve(LargeDocumentBytes + comment.size());
        while (bytes.size() <= LargeDocumentBytes)
            bytes += comment;
        TestFiles::WriteBytes(path, bytes);
        Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened,
                "large source document opens through the actual application");
        NativePaint::Complete(frame->Editor());
        auto* editor = frame->Editor();
        Require(editor->Send(GetLength) == static_cast<intptr_t>(bytes.size()) &&
                    editor->Send(GetLexer) == fixture.lexer &&
                    editor->Send(GetStyleIndexAt, 0) == (fixture.lexer == SCLEX_SWIFT ? SCE_SWIFT_WORD : SCE_ZIG_WORD),
                "source documents above 32 MiB retain their original lexer and token styles");
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == bytes && !editor->Send(CanUndo),
                "large source Save preserves independently read bytes and history");
    }
}
class SwiftZigApp final : public wxApp {
public:
    bool OnInit() override {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
#ifdef __WXMSW__
        if (wxGetenv("WXNOTEPAD_SWIFT_ZIG_DPI96"))
            Require(SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_UNAWARE) != nullptr,
                    "script fixture enters process-local complementary 96 DPI mode");
#endif
        wxInitAllImageHandlers();
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(TestFiles::TemporaryDirectory("Notepad4.ini")));
        settings_->values.warnLineEndings = false;
        settings_->values.detectIndentation = false;
        settings_->values.wordWrap = false;
        auto* frame = new EditorFrame(settings_.get());
        TestRenderer::Select(frame->Editor());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "owned native script frame is presented");
                Recognition(frame);
                Choosers(frame, *settings_);
                Choose(frame, "Automatic");
                OriginalOracle(frame);
                Operations(frame);
                settings_->values.globalTabs = {7, 3, true};
                Workflows(frame, *settings_);
                SchemeSwitches(frame);
                LargeDocuments(frame);
                std::puts("PASS: original script styles/folds/edits/completion and document workflows");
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
wxIMPLEMENT_APP(SwiftZigApp);
