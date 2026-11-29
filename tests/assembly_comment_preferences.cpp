#include "diagnostics/print.h"
#include "editor_test_helpers.h"
#include "file_helpers.h"
#include "native_search_helpers.h"
#include "settings/settings_store.h"
#include <wx/app.h>
#include <wx/menu.h>
#include <wx/modalhook.h>
#include <memory>
#include <optional>

namespace {
void Require(bool value, const char* message) {
    if (!value) throw TestEditor::Failure(message);
}
void Toggle(EditorFrame* frame) {
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", "Toggle Line Comment");
    Require(id != wxNOT_FOUND, "Assembly exposes the original line-comment command");
    NativeSearch::Command(frame, id);
}
void Reset(EditorControl* editor) {
    using enum Scintilla::Message;
    editor->Send(SetUndoSelectionHistory, 0);
    TestEditor::ResetStream(editor, "alpha\nbeta", 5, 0, Scintilla::EndOfLine::CrLf);
    editor->Send(SetUndoSelectionHistory, 3);
}
class RectangleFeedback final : public wxModalDialogHook {
public:
    RectangleFeedback() { Register(); }
    int Enter(wxDialog*) override {
        ++count;
        return wxID_OK;
    }
    int count = 0;
};
struct Fixture {
    std::optional<int> imported;
    int saved;
    const char* unspaced;
    intptr_t unspacedAnchor;
    const char* spaced;
    intptr_t spacedAnchor;
};
// Independent Notepad4 capture_assembly_comments.py, exact pinned binary:
// c4ae363348fe833b39c9d9b77f1f0b85565f140f7c5e52c51a0b91cf896227d9.
// Original LoadSettings clamps imported values, and SetIntEx omits default zero.
constexpr Fixture Fixtures[] = {
    {std::nullopt, 0, ";alpha\nbeta", 7, "; alpha\nbeta", 8},
    {-4, 0, ";alpha\nbeta", 7, "; alpha\nbeta", 8},
    {0, 0, ";alpha\nbeta", 7, "; alpha\nbeta", 8},
    {1, 1, "# alpha\nbeta", 8, "# alpha\nbeta", 8},
    {2, 2, "//alpha\nbeta", 8, "// alpha\nbeta", 9},
    {3, 3, "@ alpha\nbeta", 8, "@ alpha\nbeta", 8},
    {9, 3, "@ alpha\nbeta", 8, "@ alpha\nbeta", 8},
};
void Comments(EditorFrame* frame, const char* expected, intptr_t anchor) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Reset(editor);
    Toggle(frame);
    if (TestEditor::Text(editor) != expected)
        DiagnosticPrint::Print(stderr, "Expected <{}>; actual <{}>\n", expected, TestEditor::Text(editor));
    Require(TestEditor::Text(editor) == expected && editor->Send(GetModify) && editor->Send(CanUndo) &&
                !editor->Send(CanRedo),
            "saved Assembly preference chooses original exact marker and mandatory spacing");
    TestEditor::RequireSelection(editor, anchor, 0, "original Assembly reverse-selection adjustment");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "alpha\nbeta" && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                editor->Send(CanRedo),
            "one Assembly comment Undo restores bytes and save point");
    TestEditor::RequireSelection(editor, 5, 0, "original Assembly Undo selection");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == expected && editor->Send(GetModify) && editor->Send(CanUndo) &&
                !editor->Send(CanRedo),
            "one Assembly comment Redo restores exact configured-marker bytes");
    TestEditor::RequireSelection(editor, 0, 0, "original Assembly Redo selection");
    // Removal uses the same saved marker, including its mandatory-space boundary.
    editor->Send(SetSel, anchor, 0);
    Toggle(frame);
    Require(TestEditor::Text(editor) == "alpha\nbeta", "Assembly toggles its configured marker off");
}
void Protection(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Reset(editor);
    editor->Send(SetReadOnly, 1);
    Toggle(frame);
    Require(TestEditor::Text(editor) == "alpha\nbeta" && !editor->Send(GetModify) && !editor->Send(CanUndo),
            "configured Assembly comment respects original read-only protection");
    TestEditor::RequireSelection(editor, 6, 0, "read-only comment retains original selection repair");
    Reset(editor);
    Toggle(frame);
    editor->Send(Undo);
    editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Rectangle));
    editor->Send(SetRectangularSelectionAnchor, 0);
    editor->Send(SetRectangularSelectionCaret, 7);
    RectangleFeedback feedback;
    Toggle(frame);
    Require(feedback.count == 1 && TestEditor::Text(editor) == "alpha\nbeta" && !editor->Send(GetModify) &&
                !editor->Send(CanUndo) && editor->Send(CanRedo) && editor->Send(GetRectangularSelectionAnchor) == 0 &&
                editor->Send(GetRectangularSelectionCaret) == 7,
            "original rectangle rejection preserves exact bytes, selection, save point and pending redo");
    Reset(editor);
}
void Preferences(EditorFrame* frame, SettingsStore& settings) {
    using enum Scintilla::Message;
    const auto path = TestFiles::TemporaryDirectory("assembly-preferences.ini");
    const int assembly = frame->GetMenuBar()->FindMenuItem("Scheme", LanguageName(SyntaxLanguage::Assembly));
    Require(assembly != wxNOT_FOUND, "Assembly is reachable through its actual Scheme menu");
    NativeSearch::Command(frame, assembly);
    for (const auto& fixture : Fixtures) {
        for (const bool space : {false, true}) {
            std::string ini = "[Settings]\nSaveSettings=0\nWordWrap=0\nDetectIndentation=0\nKeepUnknown=73\n";
            ini += space ? "AutoInsertMask=511\n" : "AutoInsertMask=255\n";
            if (fixture.imported) ini += "AsmLineCommentChar=" + std::to_string(*fixture.imported) + "\n";
            TestFiles::WriteBytes(path, ini);
            SettingsStore imported(TestFiles::Filename(path));
            settings.values = imported.values;
            settings.values.warnLineEndings = false;
            const auto* expected = space ? fixture.spaced : fixture.unspaced;
            const auto anchor = space ? fixture.spacedAnchor : fixture.unspacedAnchor;
            Comments(frame, expected, anchor);
            Protection(frame);
            Require(imported.Save(false), "automatic profile save succeeds with SaveSettings disabled");
            IniDocument disabled(TestFiles::Filename(path));
            Require(disabled.Load() && disabled.ReadInt("AsmLineCommentChar", -100) == fixture.imported.value_or(-100),
                    "SaveSettings disabled preserves the original stored marker value");
            Require(imported.Save(true), "explicit Save Settings Now persists Assembly preference");
            IniDocument saved(TestFiles::Filename(path));
            Require(saved.Load() && saved.ReadInt("KeepUnknown", 0) == 73,
                    "Assembly preference saving retains unrelated original settings");
            Require(saved.ReadInt("AsmLineCommentChar", 0) == fixture.saved &&
                        (fixture.saved != 0 || !saved.FindValue("AsmLineCommentChar", "Settings")),
                    "original Assembly setting saves normalized nondefaults and omits semicolon default");
            SettingsStore reloaded(TestFiles::Filename(path));
            settings.values = reloaded.values;
            settings.values.warnLineEndings = false;
            Comments(frame, expected, anchor);
        }
    }
    frame->Editor()->Send(SetSavePoint);
}
class AssemblyPreferencesApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ =
            std::make_unique<SettingsStore>(TestFiles::Filename(TestFiles::TemporaryDirectory("assembly-frame.ini")));
        auto* frame = new EditorFrame(settings_.get());
        CallAfter([this, frame] {
            try {
                Preferences(frame, *settings_);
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
wxIMPLEMENT_APP(AssemblyPreferencesApp);
