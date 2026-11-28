#include "diagnostics/print.h"
#include "editor_test_helpers.h"
#include "native_search_helpers.h"
#include "native_key_helpers.h"
#include "settings/settings_store.h"
#include <wx/wx.h>
#include <fstream>
#include <sstream>

namespace {
using enum Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}
std::string Unhex(const std::string& hex) {
    std::string result;
    for (size_t index = 0; index < hex.size(); index += 2)
        result += static_cast<char>(std::stoi(hex.substr(index, 2), nullptr, 16));
    return result;
}
void OriginalFixtures(EditorFrame* frame) {
    auto* editor = frame->Editor();
    std::ifstream stream(std::filesystem::path(WIDTH_KANA_REFERENCE));
    Require(bool(stream), "independent original reference opens");
    std::string line;
    int count = 0;
    while (std::getline(stream, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream fields(line);
        int command;
        std::string name, inputHex, outputHex;
        fields >> command >> name >> inputHex >> outputHex;
        const auto before = Unhex(inputHex), after = Unhex(outputHex);
        TestEditor::ResetStream(editor, "");
        editor->Send(AddText, before.size(), reinterpret_cast<intptr_t>(before.data()));
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        editor->Send(SetSel, 0, before.size());
        editor->Send(CustomCaseMapping, command);
        if (TestEditor::Text(editor) != after) {
            std::println(stderr, "command={} fixture={}", command, name);
            throw TestEditor::Failure("width/kana output matches independently captured original bytes");
        }
        const bool changed = before != after;
        Require(bool(editor->Send(GetModify)) == changed && bool(editor->Send(CanUndo)) == changed,
                "original changed/unchanged history and save point");
        TestEditor::RequireSelection(editor, 0, static_cast<intptr_t>(after.size()),
                                     "original UTF-8 selection endpoint after width/kana mapping");
        if (changed) {
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before && !editor->Send(GetModify),
                    "Undo restores original bytes and save point");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == after && editor->Send(GetModify), "Redo restores mapped bytes");
        }
        ++count;
    }
    Require(count == 44, "all independent original width/kana samples execute");
    std::puts("PASS: 44 independent original width/kana outputs, NUL gates and Undo/Redo");
}
class WidthKanaApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        settings_->values.warnLineEndings = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "private compositor presents owned editor");
                OriginalFixtures(frame);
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
wxIMPLEMENT_APP(WidthKanaApp);
