#include "diagnostics/print.h"
#include "editor_test_helpers.h"
#include "native_key_helpers.h"
#include "native_search_helpers.h"
#include "settings/settings_store.h"
#include <wx/wx.h>

namespace {
using enum Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}
class ChineseConversionApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "owned conversion editor must be presented");
                auto* editor = frame->Editor();
                TestEditor::ResetStream(editor, "汉", 0, 3);
                editor->Send(CustomCaseMapping, 40214);
                Require(TestEditor::Text(editor) == "漢", "Simplified to Traditional matches original Chinese text");
                TestEditor::RequireSelection(editor, 0, 3, "Chinese conversion keeps selected result");
                Require(editor->Send(GetModify) && editor->Send(CanUndo), "Chinese conversion creates one edit");
                editor->Send(Undo);
                Require(TestEditor::Text(editor) == "汉" && !editor->Send(GetModify),
                        "Chinese conversion Undo restores original and save point");
                editor->Send(Redo);
                Require(TestEditor::Text(editor) == "漢", "Chinese conversion Redo restores result");
                TestEditor::ResetStream(editor, "头发", 0, 6);
                editor->Send(CustomCaseMapping, 40214);
#ifdef __WXMSW__
                Require(TestEditor::Text(editor) == "頭髮", "Windows prefers original contextual ELS conversion");
#else
                Require(TestEditor::Text(editor) == "頭發", "Linux follows approved original NLS fallback conversion");
#endif
                const int simplified = frame->GetMenuBar()->FindMenuItem("Tools", "Chinese Traditional to Simplified");
                const int traditional = frame->GetMenuBar()->FindMenuItem("Tools", "Chinese Simplified to Traditional");
                Require(simplified != wxNOT_FOUND && traditional != wxNOT_FOUND,
                        "Tools exposes both original Chinese conversion commands");
                TestEditor::ResetStream(editor, "漢", 0, 3);
                NativeSearch::Command(frame, simplified);
                Require(TestEditor::Text(editor) == "汉", "Traditional to Simplified menu converts selected Chinese");
                TestEditor::ResetStream(editor, "汉", 0, 3);
                NativeSearch::Command(frame, traditional);
                Require(TestEditor::Text(editor) == "漢", "Simplified to Traditional menu converts selected Chinese");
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
wxIMPLEMENT_APP(ChineseConversionApp);
