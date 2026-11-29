#include "diagnostics/print.h"
#include "native_renderer_helpers.h"
#include "syntax_language_test_helpers.h"
#include <wx/wx.h>
#include <algorithm>
#include <charconv>

namespace {
using Scintilla::Message;
using TestLanguages::Require;

void OpenOriginalFixture(EditorFrame* frame, const std::string& name, const std::string& text) {
    const auto first = name.find('|');
    const auto last = name.rfind('|');
    Require(first != std::string::npos && last > first, "original fixture records explicit scheme identity");
    const int identity = std::stoi(name.substr(0, first));
    const auto label = name.substr(first + 1, last - first - 1);
    const auto definition = std::ranges::find_if(SyntaxCatalog(), [&](const SyntaxDefinition& syntax) {
        return label == syntax.name && identity == syntax.original.schemeId;
    });
    Require(definition != SyntaxCatalog().end(), "captured original identity and dialect are delivered together");
    static unsigned serial = 0;
    const auto path = TestFiles::TemporaryDirectory("original-all-schemes-" + std::to_string(serial++) + ".txt");
    TestFiles::WriteBytes(path, text);
    Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened, "original source sample opens");
    // Explicit selection is essential for .m/.r/.v/.fs and shared-lexer dialects.
    TestLanguages::Choose(frame, label.c_str());
    Require(frame->Editor()->Send(Message::GetLexer) == definition->lexer,
            "explicit original scheme installs its dedicated lexer");
}

class AllSchemesApp final : public wxApp {
public:
    bool OnInit() override {
        constexpr unsigned GroupCount = 6;
        unsigned group = GroupCount;
        if (argc == 2) {
            const auto argument = argv[1].ToStdString();
            const auto parsed = std::from_chars(argument.data(), argument.data() + argument.size(), group);
            if (parsed.ec != std::errc{} || parsed.ptr != argument.data() + argument.size()) group = GroupCount;
        }
        if (group >= GroupCount) {
            std::fputs("FAIL: select one original fixture group 0..5\n", stderr);
            return false;
        }
        wxInitAllImageHandlers();
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(TestFiles::TemporaryDirectory("Notepad4.ini")));
        settings_->values.warnLineEndings = false;
        settings_->values.detectIndentation = false;
        settings_->values.wordWrap = false;
        auto* frame = new EditorFrame(settings_.get());
        TestRenderer::Select(frame->Editor());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame, group](bool presented) {
            try {
                Require(presented, "owned original-language replay frame is presented");
                const auto directory = std::filesystem::path(ALL_SCHEMES_REFERENCE_DIR);
                const auto suffix = std::to_string(group) + ".tsv";
                const auto styles = TestLanguages::OriginalStyleFoldStates(
                    frame, directory / ("all_schemes_styles_" + suffix),
                    [frame](const auto& name, const auto& text) { OpenOriginalFixture(frame, name, text); },
                    TestLanguages::PaintScript, "every independent original style byte matches",
                    "every independent original fold level matches");
                Require(styles == 80, "ten schemes replay complete/incomplete syntax and edit/Undo/Redo");
                const auto operations = TestLanguages::OriginalScriptOperations(
                    frame, directory / ("all_schemes_operations_" + suffix), TestLanguages::PaintScript);
                constexpr std::array<size_t, GroupCount> OperationCounts = {104, 102, 105, 107, 107, 119};
                Require(operations == OperationCounts[group],
                        "all original completion/insertion/indent/comment operations replay");
                std::println("PASS: original schemes group {}: {} style/fold states, {} editing operations", group,
                             styles, operations);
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
wxIMPLEMENT_APP(AllSchemesApp);
