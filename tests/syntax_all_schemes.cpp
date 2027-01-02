#include "diagnostics/print.h"
#include "native_renderer_helpers.h"
#include "syntax_language_test_helpers.h"
#include "log_field_helpers.h"
#include <wx/wx.h>
#include <algorithm>
#include <charconv>

namespace {
using Scintilla::Message;
using TestLanguages::Require;

void Command(EditorFrame* frame, int id) {
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    NativeSearch::ActivateCommand(frame, id);
    NativePaint::Complete(frame->Editor());
}

class PendingPaint final : public wxEvtHandler {
public:
    explicit PendingPaint(EditorControl* editor) : editor_(editor) { editor_->PushEventHandler(this); }
    ~PendingPaint() override { editor_->PopEventHandler(false); }
    bool ProcessEvent(wxEvent& event) override {
        const bool handled = wxEvtHandler::ProcessEvent(event);
        if (event.GetEventType() == wxEVT_PAINT) paintedRevision_ = editor_->DocumentRevision();
        return handled;
    }
    void Complete(EditorFrame* frame) {
        // Preserve the edit's queued partial damage before an observation
        // helper requests a full repaint. This is the original native flow.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (paintedRevision_ != editor_->DocumentRevision() && std::chrono::steady_clock::now() < deadline) {
            editor_->Update();
            wxYield();
            if (paintedRevision_ != editor_->DocumentRevision()) wxMilliSleep(1);
        }
        Require(paintedRevision_ == editor_->DocumentRevision(), "pending original edit damage is painted");
        NativePaint::Complete(frame->Editor());
    }

private:
    EditorControl* editor_;
    std::optional<uint64_t> paintedRevision_;
};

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
    TestLanguages::Choose(frame, label.c_str(), Command);
    Require(frame->Editor()->Send(Message::GetLexer) == definition->lexer,
            "explicit original scheme installs its dedicated lexer");
}

void OriginalColumn(EditorControl* editor, const std::array<std::string, 7>& fields, size_t column, Message message) {
    const auto& name = fields[0];
    const auto& state = fields[1];
    std::string line;
    std::istringstream values(fields[column]);
    size_t index = 0;
    while (std::getline(values, line, ',')) {
        const auto expected = std::stol(line);
        const auto actual = editor->Send(message, index);
        if (actual != expected) {
            std::println(stderr, "fixture_hex={} state_hex={} line={} column={} expected={} actual={}",
                         TestLog::Hex(name), TestLog::Hex(state), index, column, expected, actual);
            throw TestEditor::Failure("every independent original fold level and line state matches");
        }
        ++index;
    }
    Require(index == static_cast<size_t>(editor->Send(Message::GetLineCount)),
            "original folds and line states cover the whole document");
}

size_t OriginalStates(EditorFrame* frame, const std::filesystem::path& reference, PendingPaint& paint) {
    std::ifstream input(reference);
    Require(input.is_open(), "independently captured original style/fold fixture opens");
    auto* editor = frame->Editor();
    std::string line;
    size_t rows = 0;
    while (std::getline(input, line)) {
        if (line.empty() || line.front() == '#') continue;
        std::istringstream row(line);
        std::array<std::string, 7> fields;
        for (auto& field : fields)
            std::getline(row, field, '\t');
        const auto& name = fields[0];
        const auto& state = fields[1];
        const auto text = TestLanguages::Unhex(fields[3]);
        if (state == "base") {
            editor->Send(Message::SetSavePoint);
            OpenOriginalFixture(frame, name, text);
        } else if (state == "edit") {
            // The capture uses this public byte edit directly. An extra Goto
            // would invalidate the fold-highlight margin before the edit.
            editor->Send(Message::DeleteRange, std::stoul(fields[2]), 1);
        } else {
            Command(frame, state == "undo" ? wxID_UNDO : wxID_REDO);
        }
        paint.Complete(frame);
        Require(TestEditor::Text(editor) == text, "incremental edit/Undo/Redo bytes match the original");
        const auto styles = TestLanguages::Unhex(fields[4]);
        Require(styles.size() == text.size(), "original styles cover every UTF-8 byte");
        TestLanguages::OriginalStyleBytes(editor, styles, name, state, "every independent original style byte matches");
        for (const auto& [column, message] :
             {std::pair{size_t{5}, Message::GetFoldLevel}, std::pair{size_t{6}, Message::GetLineState}}) {
            OriginalColumn(editor, fields, column, message);
        }
        ++rows;
    }
    return rows;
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
        settings_ =
            std::make_unique<SettingsStore>(TestFiles::Filename(TestFiles::TemporaryDirectory("wxnotepad.ini")));
        settings_->values.warnLineEndings = false;
        settings_->values.indentation.detectIndentation = false;
        settings_->values.wordWrap = false;
        auto* frame = new EditorFrame(settings_.get());
        TestRenderer::Select(frame->Editor());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame, group](bool presented) {
            try {
                Require(presented, "owned original-language replay frame is presented");
                PendingPaint pending(frame->Editor());
                const auto directory = std::filesystem::path(ALL_SCHEMES_REFERENCE_DIR);
                const auto suffix = std::to_string(group) + ".tsv";
                const auto styles = OriginalStates(frame, directory / ("all_schemes_styles_" + suffix), pending);
                Require(styles == 80, "ten schemes replay complete/incomplete syntax and edit/Undo/Redo");
                const auto operations = TestLanguages::OriginalScriptOperations(
                    frame, directory / ("all_schemes_operations_" + suffix),
                    [](EditorFrame* target) { NativePaint::Complete(target->Editor()); }, Command);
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
