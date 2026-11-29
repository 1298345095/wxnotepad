#include "diagnostics/print.h"
#include "editor_test_helpers.h"
#include "native_search_helpers.h"
#include "settings/settings_store.h"
#include <wx/app.h>
#include <wx/menu.h>
#include <memory>

namespace {
void Require(bool value, const char* message) {
    if (!value) throw TestEditor::Failure(message);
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
