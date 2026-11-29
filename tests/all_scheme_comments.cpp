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
void Choose(EditorFrame* frame, int originalSchemeId) {
    const auto language = SyntaxFromOriginalSchemeId(originalSchemeId);
    Require(language.has_value(), "original comment scheme is reachable");
    const int id = frame->GetMenuBar()->FindMenuItem("Scheme", LanguageName(*language));
    Require(id != wxNOT_FOUND, "original comment scheme is in the native menu");
    NativeSearch::Command(frame, id);
}
void Toggle(EditorFrame* frame, bool block) {
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", block ? "Toggle Block Comment" : "Toggle Line Comment");
    Require(id != wxNOT_FOUND, "comment command is in the Edit menu");
    NativeSearch::Command(frame, id);
}
void NewlineComments(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    struct Fixture {
        int schemeId;
        const char* commented;
        intptr_t anchor;
        intptr_t caret;
    };
    // Literal expectations follow pinned EditEncloseSelectionNewLine and the
    // original scheme identities; no catalog delimiter derives the answers.
    constexpr Fixture fixtures[] = {
        {39, "#cs\nalpha\n#ce\n", 4, 9},       {42, "\\begin{comment}\nalpha\n\\end{comment}\n", 16, 21},
        {74, "comment {\nalpha\n}\n", 10, 15}, {57, "@ignore\nalpha\n@end ignore\n", 8, 13},
        {40, "%{\nalpha\n%}\n", 3, 8},
    };
    for (const auto& fixture : fixtures) {
        Choose(frame, fixture.schemeId);
        TestEditor::ResetStream(editor, "alpha", 0, 5, Scintilla::EndOfLine::Lf);
        Toggle(frame, true);
        Require(TestEditor::Text(editor) == fixture.commented, "original block markers occupy separate full lines");
        TestEditor::RequireSelection(editor, fixture.anchor, fixture.caret, "original newline block selection");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "alpha" && !editor->Send(GetModify) && !editor->Send(CanUndo),
                "newline block insertion is one undo restoring save point");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == fixture.commented, "newline block insertion is one redo");
        editor->Send(Colourise, 0, -1);
        Toggle(frame, true);
        Require(TestEditor::Text(editor) == "alpha\n", "newline uncomment removes both complete delimiter lines");
        TestEditor::RequireSelection(editor, 0, 5, "newline uncomment preserves selected source");
    }
}
void ContextComments(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    struct Fixture {
        int schemeId;
        const char* source;
        intptr_t start;
        intptr_t end;
        bool block;
        const char* commented;
    };
    // These contexts are the original switch cases in EditToggleCommentLine
    // and EditToggleCommentBlock: line state for Inno/Vim, style for PHP.
    constexpr Fixture fixtures[] = {
        {47, "[Code]\nvalue\n", 7, 12, false, "[Code]\n// value\n"},
        {47, "[Setup]\nvalue\n", 8, 13, false, "[Setup]\n; value\n"},
        {47, "[Code]\nvalue\n", 7, 12, true, "[Code]\n{value}\n"},
        {59, "vim9script\nvar value = 1\n", 11, 24, false, "vim9script\n# var value = 1\n"},
        {59, "let value = 1\n", 0, 13, false, "\" let value = 1\n"},
        {29, "<?php\n$value = 1;\n", 6, 17, false, "<?php\n// $value = 1;\n"},
        {29, "<?php\n$value = 1;\n", 6, 17, true, "<?php\n/*$value = 1;*/\n"},
    };
    for (const auto& fixture : fixtures) {
        Choose(frame, fixture.schemeId);
        TestEditor::ResetStream(editor, fixture.source, fixture.start, fixture.end, Scintilla::EndOfLine::Lf);
        editor->Send(Colourise, 0, -1);
        Toggle(frame, fixture.block);
        Require(TestEditor::Text(editor) == fixture.commented, "comment command uses original current context");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == fixture.source && !editor->Send(GetModify) && !editor->Send(CanUndo),
                "context comment is one undo restoring original source and save point");
    }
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
                NewlineComments(frame);
                ContextComments(frame);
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
