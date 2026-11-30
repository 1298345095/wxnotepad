#include "diagnostics/print.h"
#include "native_completion_helpers.h"
#include "syntax_menu_helpers.h"
#include "settings/settings_store.h"
#include <print>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}
void Character(EditorFrame* frame, char ch) {
#ifdef __WXMSW__
    const auto handle = static_cast<HWND>(frame->Editor()->GetHandle());
    SendMessageW(handle, WM_KEYDOWN, LOBYTE(VkKeyScanW(ch)), 0);
    SendMessageW(handle, WM_CHAR, ch, 0);
    SendMessageW(handle, WM_KEYUP, LOBYTE(VkKeyScanW(ch)), 0);
    wxYield();
#else
    NativeKeys::Shortcut(frame, ch - 'a' + 'A', false);
#endif
}
void Tab(EditorFrame* frame) {
#ifdef __WXMSW__
    NativeCompletion::Key(frame->Editor(), VK_TAB);
#else
    NativeKeys::Shortcut(frame, WXK_TAB, false);
#endif
}
void Enter(EditorFrame* frame) {
#ifdef __WXMSW__
    NativeCompletion::Key(frame->Editor(), VK_RETURN);
#else
    NativeCompletion::Key(frame->Editor(), GDK_KEY_Return);
#endif
}
void Reset(EditorControl* editor, const char* text, intptr_t caret) {
    editor->Send(Message::AutoCCancel);
    TestEditor::ResetStream(editor, text, caret, caret);
    editor->Send(Message::Colourise, 0, -1);
}
void Check(EditorFrame* frame, bool enabled) {
    auto* editor = frame->Editor();
    // Pinned original automaticReference: \\in + Tab with fill-up Tab disabled
    // becomes U+2208 when LaTeX input is enabled; disabled input remains literal.
    Reset(editor, "\\i", 2);
    Character(frame, 'n');
    Require(TestEditor::Text(editor) == "\\in", "typing preserves the literal input command before Tab");
    TestEditor::RequireSelection(editor, 3, 3, "typed command keeps the input caret");
    Require(static_cast<bool>(editor->Send(Message::AutoCActive)) == enabled,
            "Settings toggle immediately controls LaTeX candidates in Plain Text");
    Tab(frame);
    const auto expected = enabled ? "\u{2208}" : "\\in\t";
    Require(TestEditor::Text(editor) == expected && !editor->Send(Message::AutoCActive),
            "enabled native Tab converts LaTeX while disabled native Tab inserts the original tab");
    TestEditor::RequireSelection(editor, enabled ? 3 : 4, enabled ? 3 : 4, "Tab keeps the expected UTF-8 caret");
    editor->Send(Message::Undo);
    Require(TestEditor::Text(editor) == "\\in", "one Undo restores literal command after either Tab behavior");
    TestEditor::RequireSelection(editor, 3, 3, "Tab Undo restores the input caret");

    Reset(editor, "alpha alpine a", 14);
    Character(frame, 'l');
    Require(NativeCompletion::Candidates(editor) == std::vector<std::string>{"alpha", "alpine"},
            "ordinary document completion keeps its candidates with either LaTeX state");
    Enter(frame);
    Require(TestEditor::Text(editor) == "alpha alpine alpine", "ordinary Enter completion works in either state");
    TestEditor::RequireSelection(editor, 19, 19, "ordinary completion retains its caret");
    editor->Send(Message::Undo);
    Require(TestEditor::Text(editor) == "alpha alpine al", "ordinary completion remains one undo action");
}
void Toggle(EditorFrame* frame, int id, bool enabled) {
    auto* editor = frame->Editor();
    Reset(editor, "selected command", 16);
    editor->Send(Message::SetSel, 16, 3);
    NativeSearch::Command(frame, id);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame->GetMenuBar()->IsChecked(id) == enabled, "menu check reflects the actual live completion state");
    Require(TestEditor::Text(editor) == "selected command" && !editor->Send(Message::CanUndo) &&
                !editor->Send(Message::GetModify),
            "toggling LaTeX input leaves text, save point and undo history untouched");
    TestEditor::RequireSelection(editor, 16, 3, "toggling preserves a reversed selection");
}
class LatexApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        settings_->values.completion = {};
        settings_->values.completion.fillUpMask &= ~CompletionFillUp::Tab;
        auto* frame = new EditorFrame(settings_.get());
#ifdef __WXMSW__
        frame->ShowWithoutActivating();
#else
        frame->Show();
#endif
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "native editor is presented");
                TestSyntax::SelectScheme(frame, "Plain Text", NativeSearch::Command);
                frame->Editor()->Send(Message::SetUseTabs, 1);
                frame->Editor()->Send(Message::SetTabIndents, 0);
                const int id = frame->GetMenuBar()->FindMenuItem("Settings", "Enable LaTeX Input Method");
                Require(id != wxNOT_FOUND, "Settings offers the original LaTeX toggle");
                frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
                Require(!frame->GetMenuBar()->IsChecked(id), "LaTeX input defaults off");
                Check(frame, false);
                Toggle(frame, id, true);
                Check(frame, true);
                Reset(frame->Editor(), "\\i", 2);
                Character(frame, 'n');
                Require(frame->Editor()->Send(Message::AutoCActive), "enabled typing opens the live LaTeX popup");
                NativeSearch::Command(frame, id);
                Require(!frame->Editor()->Send(Message::AutoCActive), "disabling cancels the existing LaTeX popup");
                Check(frame, false);
                Toggle(frame, id, true);
                Check(frame, true);
                std::puts("PASS: native LaTeX Settings toggle, literal/converted Tab, selection, Undo and ordinary "
                          "completion in both states");
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            }
            frame->Editor()->Send(Message::SetSavePoint);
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
    int result_ = 1;
    std::unique_ptr<SettingsStore> settings_;
};
} // namespace
wxIMPLEMENT_APP(LatexApp);
