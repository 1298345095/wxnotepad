#include "syntax_menu_helpers.h"
#include "diagnostics/print.h"
#include "native_renderer_helpers.h"
#include <print>
#include "native_completion_helpers.h"
#include "automatic_completion_reference.h"
#include <wx/vlbox.h>
namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}
void Type(EditorControl* editor, int ch) {
#ifdef __WXMSW__
    const auto handle = static_cast<HWND>(editor->GetHandle());
    const auto virtualKey = LOBYTE(VkKeyScanW(static_cast<wchar_t>(ch)));
    SendMessageW(handle, WM_KEYDOWN, virtualKey, 0);
    SendMessageW(handle, WM_CHAR, ch, 0);
    SendMessageW(handle, WM_KEYUP, virtualKey, 0);
#else
    auto* frame = wxDynamicCast(editor->GetParent(), EditorFrame);
    if (ch == '>')
        NativeKeys::Shortcut(frame, '.', false, false, true);
    else
        NativeKeys::Shortcut(frame, ch >= 'a' && ch <= 'z' ? ch - 'a' + 'A' : ch, false);
#endif
    wxYield();
}
void Key(EditorControl* editor, int key) {
#ifdef __WXMSW__
    NativeCompletion::Key(editor, key);
#else
    if (key == 9) {
        NativeKeys::Shortcut(wxDynamicCast(editor->GetParent(), EditorFrame), WXK_TAB, false);
        return;
    }
    NativeCompletion::Key(editor, key == 8    ? GDK_KEY_BackSpace
                                  : key == 9  ? GDK_KEY_Tab
                                  : key == 13 ? GDK_KEY_Return
                                  : key == 27 ? GDK_KEY_Escape
                                              : GDK_KEY_Down);
#endif
}
std::vector<std::string> Candidates(EditorControl* editor) {
    using enum Scintilla::Message;
    std::vector<std::string> words;
    intptr_t previous = -1;
    while (editor->Send(AutoCActive)) {
        const auto index = editor->Send(AutoCGetCurrent);
        if (index == previous) break;
        previous = index;
        const auto length = editor->Send(AutoCGetCurrentText);
        std::string text(length + 1, 0);
        editor->Send(AutoCGetCurrentText, 0, reinterpret_cast<intptr_t>(text.data()));
        text.pop_back();
        words.push_back(text);
        Key(editor, 40);
    }
    return words;
}
void Frozen(EditorFrame* frame) {
    auto* editor = frame->Editor();
    for (const auto& ref : automaticReference) {
        using enum Scintilla::Message;
        TestSyntax::SelectScheme(frame, ref.scheme, NativeSearch::Command);
        WordCompletionSettings settings;
        settings.fillUpMask = ref.fill;
        settings.latexInputMethod = ref.latex;
        editor->SetCompletionSettings(settings);
        const auto length = std::strlen(ref.before);
        TestEditor::ResetStream(editor, ref.before, length, length);
        editor->Send(Colourise, 0, -1);
        if (ref.readOnly) editor->Send(SetReadOnly, 1);
        if (*ref.popup) {
            constexpr int SuffixPrefixBytes = 2;
            editor->Send(SetSel, SuffixPrefixBytes, SuffixPrefixBytes);
            editor->Send(AutoCShow, SuffixPrefixBytes, reinterpret_cast<intptr_t>(ref.popup));
        }
        for (const auto& [key, ch] : ref.events) {
            if (key)
                Key(editor, ch);
            else
                Type(editor, ch);
        }
        if (TestEditor::Text(editor) != ref.after)
            std::print(stderr, "before=[{}] expected=[{}] actual=[{}]", ref.before, ref.after,
                       TestEditor::Text(editor).c_str());
        Require(TestEditor::Text(editor) == ref.after, "frozen original typing/confirmation bytes");
        TestEditor::RequireSelection(editor, ref.caret, ref.caret, "frozen original typing caret");
        Require(static_cast<bool>(editor->Send(AutoCActive)) == ref.active, "frozen original popup visibility");
        Require(Candidates(editor) == ref.items, "frozen original native candidate order");
        editor->Send(AutoCCancel);
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == ref.undo, "frozen original confirmation undo boundary");
        TestEditor::RequireSelection(editor, ref.undoAnchor, ref.undoCaret, "frozen original Undo selection");
        editor->Send(Redo);
        if (TestEditor::Text(editor) != ref.after)
            std::print(stderr, "before=[{}] expected=[{}] actual=[{}]", ref.before, ref.after,
                       TestEditor::Text(editor).c_str());
        Require(TestEditor::Text(editor) == ref.after, "redo restores frozen completion bytes");
    }
    std::puts("PASS: frozen original automatic candidates, Enter/Tab/Space, suffix caret, Undo/Redo and deletion");
}

void CheckCompletionBraces(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
    editor->SetCompletionSettings(WordCompletionSettings{});
    for (const bool styled : {true, false}) {
        for (const auto* prefix : {"// (\n", "/* ( */ ", "const char* s = \"(\"; ", "outer("}) {
            const auto before = std::string(prefix) + "fo)";
            const auto caret = static_cast<intptr_t>(before.size()) - 1;
            TestEditor::ResetStream(editor, before.c_str(), caret, caret);
            if (styled) editor->Send(Colourise, 0, -1);
            editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("foo()"));
            editor->Send(AutoCComplete);
            const auto expected = std::string(prefix) + (std::string_view(prefix) == "outer(" ? "foo())" : "foo()");
            if (TestEditor::Text(editor) != expected)
                std::println(stderr, "styled={} expected=[{}] actual=[{}]", styled, expected, TestEditor::Text(editor));
            Require(TestEditor::Text(editor) == expected,
                    "completion ignores opening parentheses in comments and strings");
            TestEditor::RequireSelection(editor, caret + 2, caret + 2, "completion leaves the caret inside the call");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo), "one Undo restores the prefix");
        }
    }
}

void Behavior(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const auto scheme = [&](const char* name) { TestSyntax::SelectScheme(frame, name, NativeSearch::Command); };
    const auto reset = [&](const char* text) {
        const auto length = std::strlen(text);
        TestEditor::ResetStream(editor, text, length, length);
        editor->Send(Message::Colourise, 0, -1);
    };
    WordCompletionSettings settings;
    scheme("Plain Text");
    const auto ignoreCase = frame->GetMenuBar()->FindMenuItem("Settings", "Auto Completion Ignore Case");
    Require(ignoreCase != wxNOT_FOUND, "original Ignore Case menu exists");
    reset("Alpha alpine a");
    Type(editor, 'l');
    Require(Candidates(editor) == std::vector<std::string>{"alpine"}, "default automatic completion matches case");
    NativeSearch::Command(frame, ignoreCase);
    Require(!editor->Send(Message::AutoCActive), "Ignore Case menu cancels the existing popup");
    reset("Alpha alpine a");
    Type(editor, 'l');
    Require(Candidates(editor) == std::vector<std::string>{"Alpha", "alpine"},
            "Ignore Case menu immediately changes automatic candidates");
    NativeSearch::Command(frame, ignoreCase);
    reset("Alpha alpine a");
    Type(editor, 'l');
    Require(Candidates(editor) == std::vector<std::string>{"alpine"},
            "turning Ignore Case off immediately restores case matching");
    reset("alpha alpine a");
    Type(editor, 'l');
    Key(editor, 40);
    Key(editor, 13);
    Require(TestEditor::Text(editor) == "alpha alpine alpine",
            "automatic native Down/Enter confirms selected document candidate");
    reset("alpha alpine a");
    Type(editor, 'l');
    Type(editor, 'p');
    Type(editor, 'h');
    Key(editor, 8);
    Require(editor->Send(Message::AutoCActive), "typing and deleting keep the list open at the live prefix");
    Key(editor, 13);
    Require(TestEditor::Text(editor) == "alpha alpine alpha",
            "confirm the prefix extended by typing and shortened by Backspace");
    reset("alpha alpine a");
    Type(editor, 'l');
    auto* list = wxDynamicCast(wxWindow::FindWindowByName("Completion candidates"), wxVListBox);
    Require(list && list->IsShown(), "automatic popup exposes the same native mouse list");
    const auto focus = wxWindow::FindFocus();
    NativeCompletion::DoubleClick(list,
                                  list->GetItemRect(1).GetPosition() + wxPoint(8, list->GetItemRect(1).height / 2));
    Require(TestEditor::Text(editor) == "alpha alpine alpine" && wxWindow::FindFocus() == focus,
            "automatic mouse selection confirms without stealing editor focus");
    settings.minWordLength = 3;
    editor->SetCompletionSettings(settings);
    reset("alpha alpine a");
    Type(editor, 'l');
    Require(!editor->Send(Message::AutoCActive), "minimum word length suppresses early popup");
    Type(editor, 'p');
    Require(editor->Send(Message::AutoCActive), "minimum word length triggers at original boundary");
    Key(editor, 27);
    Require(!editor->Send(Message::AutoCActive), "native Escape cancels typing popup");
    Type(editor, 'h');
    Require(editor->Send(Message::AutoCActive), "typing after Escape can reopen original sole-candidate popup");
    settings.minWordLength = 1;
    settings.minNumberLength = 0;
    editor->SetCompletionSettings(settings);
    reset("12345 12399 12");
    Type(editor, '3');
    Require(!editor->Send(Message::AutoCActive), "zero minimum number length disables number completion");
    settings.minNumberLength = 3;
    editor->SetCompletionSettings(settings);
    reset("12345 12399 12");
    Type(editor, '3');
    Require(Candidates(editor) == std::vector<std::string>{"12345", "12399"},
            "number completion uses original minimum without inserting");
    settings.completeScope = 8;
    editor->SetCompletionSettings(settings);
    reset("alpha alpine a");
    Type(editor, 'l');
    Require(!editor->Send(Message::AutoCActive), "plain-text completion scope is honored");
    scheme("C/C++");
    reset("// pri");
    Type(editor, 'n');
    Require(!editor->Send(Message::AutoCActive), "comment completion scope is honored");
    reset("\"pri");
    Type(editor, 'n');
    Require(!editor->Send(Message::AutoCActive), "string completion scope is honored");
    TestEditor::ResetStream(editor, "// pri", 6, 6);
    wxKeyEvent event(wxEVT_CHAR);
    event.m_keyCode = event.m_uniChar = 'n';
    event.SetEventObject(editor);
    editor->GetEventHandler()->ProcessEvent(event);
    Require(TestEditor::Text(editor) == "// prin" && !editor->Send(Message::AutoCActive),
            "typing before paint still respects disabled completion in comments");
    settings.completeScope = 15;
    settings.scanWordScope = 8;
    settings.completeOption = WordCompletionOption::CompleteWord | WordCompletionOption::ScanWordsInDocument |
                              WordCompletionOption::OnlyWordsInDocument;
    editor->SetCompletionSettings(settings);
    reset("// alpha\r\nalpine\r\na");
    Type(editor, 'l');
    Require(Candidates(editor) == std::vector<std::string>{"alpine"},
            "scan scope excludes document comments from code candidates");
    settings = WordCompletionSettings{};
    editor->SetCompletionSettings(settings);
    reset("pr");
    Type(editor, 'i');
    Require(editor->Send(Message::AutoCActive), "C++ keywords populate automatic popup");
    scheme("Plain Text");
    Require(!editor->Send(Message::AutoCActive), "switching schemes cancels stale candidates");
    reset("pr");
    Type(editor, 'i');
    Require(!editor->Send(Message::AutoCActive), "plain-text scheme does not retain C++ keyword data");
    reset("alpha alpine a");
    Type(editor, 'l');
    Require(editor->Send(Message::AutoCActive), "document words populate popup");
    reset("other a");
    Require(!editor->Send(Message::AutoCActive), "opening another document cancels stale candidates");
    Type(editor, 'l');
    Require(!editor->Send(Message::AutoCActive), "new document has no previous document words");
    reset("alpha alpine a");
    editor->Send(Message::SetReadOnly, 1);
    Type(editor, 'l');
    Require(TestEditor::Text(editor) == "alpha alpine a" && editor->Send(Message::AutoCActive),
            "original read-only typing preserves text while still offering candidates");
    reset("alpha a\r\nalpine a");
    editor->Send(Message::SetSel, 7, 7);
    editor->Send(Message::SetMultipleSelection, 1);
    editor->Send(Message::AddSelection, 17, 17);
    Type(editor, 'l');
    Require(!editor->Send(Message::AutoCActive), "multiple-selection input does not open completion popup");
    editor->Send(Message::SetMultipleSelection, 0);
    settings.completeOption &= ~WordCompletionOption::CompleteWord;
    editor->SetCompletionSettings(settings);
    reset("alpha alpine a");
    Type(editor, 'l');
    Require(!editor->Send(Message::AutoCActive), "disabled automatic completion suppresses typing popup");
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", "Complete Word"));
    Require(editor->Send(Message::AutoCActive),
            "manual command still uses shared collector when automatic mode is disabled");
    editor->Send(Message::AutoCCancel);
    settings = WordCompletionSettings{};
    settings.scanWordsTimeout = 50;
    editor->SetCompletionSettings(settings);
    constexpr size_t DocumentWordCount = 2'000'000;
    constexpr size_t WordsPerLine = 16;
    const std::string word = "alpha ";
    std::string longDocument;
    longDocument.reserve(DocumentWordCount * word.size() + 1);
    // Exercise the same 12 MB document scan without making each GUI paint
    // traverse a 12 MB single line under atomic coverage instrumentation.
    for (size_t i = 0; i < DocumentWordCount; ++i) {
        longDocument += word;
        if (i % WordsPerLine == WordsPerLine - 1) longDocument.back() = '\n';
    }
    longDocument += 'a';
    reset(longDocument.c_str());
    const auto started = std::chrono::steady_clock::now();
    Type(editor, 'l');
    const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    Require(editor->Send(Message::AutoCActive), "long document scan retains candidates before timeout");
    std::println(
        "PASS: 12 MB document scan with original 50 ms scan timeout; observed {:.3f} ms including native typing and UI",
        elapsed);
    std::puts("PASS: original minimum lengths, scopes, scan filtering, language/document changes, Escape, read-only "
              "and multiple selections");
}

void SupplementaryLatex(EditorFrame* frame) {
    using enum Message;
    auto* editor = frame->Editor();
    TestSyntax::SelectScheme(frame, "Plain Text", NativeSearch::Command);
    WordCompletionSettings settings;
    settings.latexInputMethod = true;
    settings.fillUpMask &= ~CompletionFillUp::Tab;
    editor->SetCompletionSettings(settings);
    TestEditor::ResetStream(editor, "\\bb", 3, 3);
    editor->Send(Colourise, 0, -1);
    Type(editor, 'i');
    Require(TestEditor::Text(editor) == "\\bbi" && editor->Send(AutoCActive),
            "native typing opens LaTeX candidates for a supplementary character");

    // Pinned LaTeXInputData.h maps \\bbi to U+1D55A using two UTF-16 code units.
    constexpr auto Expected = "\x{f0}\x{9d}\x{95}\x{9a}";
    Key(editor, 9);
    Require(TestEditor::Text(editor) == Expected && !editor->Send(AutoCActive),
            "native Tab converts the complete surrogate pair and closes the popup");
    TestEditor::RequireSelection(editor, 4, 4, "supplementary LaTeX completion caret uses UTF-8 byte positions");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "\\bbi", "one Undo restores the complete LaTeX input sequence");
    TestEditor::RequireSelection(editor, 4, 4, "LaTeX conversion Undo restores the input caret");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == Expected, "Redo restores the complete supplementary character");
    // The replacement undo group captures the Redo selection before the final caret move.
    TestEditor::RequireSelection(editor, 0, 0, "LaTeX conversion Redo restores the grouped replacement selection");
    std::puts("PASS: native Tab LaTeX surrogate-pair conversion, UTF-8 caret and Undo/Redo");
}

class CompletionApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        TestRenderer::Select(frame->Editor());
#ifdef __WXMSW__
        frame->ShowWithoutActivating();
#else
        frame->Show();
#endif
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "native editor is presented");
                auto* editor = frame->Editor();
                TestEditor::ResetStream(editor, "alpha alpine a", 14, 14);
                Type(editor, 'l');
                Require(editor->Send(Message::AutoCActive), "typing opens original shared candidate popup");
                Require(TestEditor::Text(editor) == "alpha alpine al", "typing does not auto-insert sole candidate");
                std::puts("PASS: native typing opens original completion popup without inserting");
                Frozen(frame);
                CheckCompletionBraces(frame);
                Behavior(frame);
                SupplementaryLatex(frame);
            } catch (const std::exception& e) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", e.what());
                result_ = 1;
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
    int result_ = 0;
};
} // namespace
wxIMPLEMENT_APP(CompletionApp);
