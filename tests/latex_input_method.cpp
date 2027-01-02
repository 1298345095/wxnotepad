#include "diagnostics/print.h"
#include "encoded_file_helpers.h"
#include "file_helpers.h"
#include "native_completion_helpers.h"
#include "native_transform_helpers.h"
#include "protected_style.h"
#include "syntax_menu_helpers.h"
#include "settings/settings_store.h"
#include <array>
#include <print>
#include <string>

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
class MenuVisit final : public wxEvtHandler {
public:
    MenuVisit(EditorFrame* frame, wxMenu* menu) : frame_(frame), menu_(menu) {
        frame_->Bind(wxEVT_MENU_OPEN, &MenuVisit::Opened, this);
    }
    ~MenuVisit() override { frame_->Unbind(wxEVT_MENU_OPEN, &MenuVisit::Opened, this); }
    bool opened = false;

private:
    void Opened(wxMenuEvent& event) {
        if (event.GetMenu() == menu_) {
            opened = true;
            wxTheApp->CallAfter([menu = menu_] {
#ifdef __WXMSW__
                (void)menu;
                EndMenu();
#else
                gtk_menu_popdown(GTK_MENU(menu->m_menu));
#endif
            });
        }
        event.Skip();
    }
    EditorFrame* frame_;
    wxMenu* menu_;
};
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
void CheckWithoutPopup(EditorFrame* frame) {
    auto* editor = frame->Editor();
    auto settings = editor->GetCompletionSettings();
    Reset(editor, "\\i", 2);
    Character(frame, 'n');
    Require(editor->Send(Message::AutoCActive), "LaTeX candidates appear before dismissal");
    editor->Send(Message::AutoCCancel);
    Tab(frame);
    Require(TestEditor::Text(editor) == "\u{2208}", "Tab converts a sequence after dismissing candidates");

    const auto saved = settings;
    settings.completeOption &= ~WordCompletionOption::CompleteWord;
    editor->SetCompletionSettings(settings);
    struct Sequence {
        std::string input;
        std::string output;
    };
    const std::array<Sequence, 4> sequences = {{
        {"x \\alpha", "x \u{03B1}"},
        {"\\:smile:", "\u{1F604}"},
        {"\\gvertneqq", "\u{2269}\u{FE00}"},
        {"\\unknowncommand", "\\unknowncommand\t"},
    }};
    for (const auto& sequence : sequences) {
        const auto caret = sequence.input.size();
        Reset(editor, sequence.input.c_str(), caret);
        Tab(frame);
        Require(TestEditor::Text(editor) == sequence.output, "Tab resolves pasted sequences without automatic words");
        const auto end = sequence.output.size();
        TestEditor::RequireSelection(editor, end, end, "Tab places the caret after the complete UTF-8 output");
        editor->Send(Message::Undo);
        Require(TestEditor::Text(editor) == sequence.input && !editor->Send(Message::CanUndo),
                "one Undo restores the pasted sequence");
        TestEditor::RequireSelection(editor, caret, caret, "Undo restores the pasted sequence caret");
    }
    const auto options = editor->Send(Message::GetVirtualSpaceOptions);
    editor->Send(Message::SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    Reset(editor, "\\alpha", 6);
    constexpr intptr_t gap = 3;
    editor->Send(Message::SetSelectionNAnchorVirtualSpace, 0, gap);
    editor->Send(Message::SetSelectionNCaretVirtualSpace, 0, gap);
    Tab(frame);
    Require(TestEditor::Text(editor) == "\\alpha   \t", "Tab in virtual space leaves the earlier command intact");
    editor->Send(Message::Undo);
    Require(TestEditor::Text(editor) == "\\alpha" && !editor->Send(Message::CanUndo) &&
                editor->Send(Message::GetSelectionNAnchorVirtualSpace, 0) == gap &&
                editor->Send(Message::GetSelectionNCaretVirtualSpace, 0) == gap,
            "one Undo restores the command and its virtual caret");
    editor->Send(Message::SetVirtualSpaceOptions, options);
    editor->SetCompletionSettings(saved);
}

void CheckExactCompletion(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto saved = editor->GetCompletionSettings();
    auto settings = saved;
    settings.fillUpMask |= CompletionFillUp::Tab;
    editor->SetCompletionSettings(settings);
    Reset(editor, "\\alpha", 6);
    editor->Send(AutoCShow, 5, reinterpret_cast<intptr_t>("alpha"));
    Require(editor->Send(AutoCActive), "show the exact LaTeX command before Tab");
    ::Tab(frame);
    Require(TestEditor::Text(editor) == "α" && !editor->Send(AutoCActive),
            "accepting an exact candidate with Tab still converts LaTeX");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "\\alpha" && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "one Undo restores the original command and save point");
    Reset(editor, "\\al!", 3);
    editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha"));
    Require(editor->Send(AutoCActive), "show a longer LaTeX command before Tab");
    ::Tab(frame);
    Require(TestEditor::Text(editor) == "α!" && !editor->Send(AutoCActive) && !editor->Send(GetUndoSequence),
            "one Tab completes and converts a partial LaTeX command");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "\\al!" && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "one Undo restores the typed prefix before both completion and conversion");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == "α!" && !editor->Send(CanRedo), "one Redo repeats the whole LaTeX completion");
    {
        TestEditor::ProtectedStyle style(editor);
        for (const bool emoji : {false, true}) {
            const auto input = emoji ? "\\:sm!" : "\\al!";
            const auto candidate = emoji ? "smile" : "alpha";
            const auto caret = emoji ? 4 : 3;
            Reset(editor, input, caret);
            style.Protect(emoji ? 1 : 0);
            editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>(candidate));
            Require(editor->Send(AutoCActive), "show a partial command after a protected introducer");
            ::Tab(frame);
            Require(TestEditor::Text(editor) == input && !editor->Send(CanUndo) && !editor->Send(GetModify) &&
                        !editor->Send(AutoCActive),
                    "Tab checks the whole command before inserting the completion suffix");
            TestEditor::RequireSelection(editor, caret, caret, "blocked conversion retains the partial command caret");
            Reset(editor, input, caret);
            style.Protect(caret);
            editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>(candidate));
            ::Tab(frame);
            Require(TestEditor::Text(editor) == (emoji ? "😄!" : "α!"),
                    "a protected suffix leaves the complete command writable");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == input && !editor->Send(CanUndo),
                    "one Undo restores the partial command");
        }
    }
    editor->SetCompletionSettings(saved);
}

void CheckProtectedCompletion(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestEditor::ProtectedStyle style(editor);
    bool intact = true;
    for (const bool popup : {false, true}) {
        for (const auto pos : {0, 2, 5}) {
            Reset(editor, "\\alpha!", 6);
            style.Protect(pos);
            if (popup) {
                editor->Send(AutoCShow, 5, reinterpret_cast<intptr_t>("alpha"));
                Require(editor->Send(AutoCActive), "show a LaTeX candidate before pressing Tab");
            }
            ::Tab(frame);
            if (TestEditor::Text(editor) != "\\alpha!" || editor->Send(CanUndo) || editor->Send(GetModify) ||
                editor->Send(AutoCActive) || editor->Send(GetCurrentPos) != 6 || editor->Send(GetAnchor) != 6) {
                std::println(stderr, "Protected LaTeX byte {} popup={} yielded <{}>", pos, popup,
                             TestEditor::Text(editor));
                intact = false;
            }
        }
    }
    Reset(editor, "ab", 1);
    style.Protect(0);
    style.Protect(1);
    editor->Send(AutoCShow, 0, reinterpret_cast<intptr_t>("alpha"));
    Require(editor->Send(AutoCActive), "show a candidate without a typed prefix");
    Enter(frame);
    Require(TestEditor::Text(editor) == "ab" && !editor->Send(CanUndo) && !editor->Send(AutoCActive),
            "accepting a candidate cannot insert text inside a protected span");
    TestEditor::RequireSelection(editor, 1, 1, "blocked completion keeps its caret");
    Require(intact, "Tab consumes a protected LaTeX command without replacing it or inserting a tab");
    Reset(editor, "\\alpha!", 6);
    style.Protect(6);
    ::Tab(frame);
    Require(TestEditor::Text(editor) == "α!", "a protected suffix outside the command still allows completion");
}

void CheckNativeBackslash(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    // The backslash is the trail of a GBK character inserted by a hex replacement.
    const std::string pair = "\x81\\";
    const NativeByteRanges raw{{0, 2}};
    const auto prepare = [&](const std::string& input) {
        editor->Send(AutoCCancel);
        EditorCoreObservation::SetNativeText(*editor, input, raw);
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        editor->Send(SetSel, input.size(), static_cast<intptr_t>(input.size()));
    };
    prepare(pair + "i");
    Character(frame, 'n');
    const bool popup = editor->Send(AutoCActive);
    editor->Send(AutoCCancel);
    prepare(pair + "alpha");
    ::Tab(frame);
    const bool intact = TestEditor::Text(editor) == pair + "alpha\t" && *editor->RawNativeBytes() == raw;
    if (popup || !intact) std::println(stderr, "GBK trail: popup={}, intact={}", popup, intact);
    Require(!popup && intact, "a native backslash trail neither starts LaTeX completion nor gets replaced on Tab");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == pair + "alpha" && *editor->RawNativeBytes() == raw && !editor->Send(GetModify),
            "Undo removes just the ordinary Tab");
    prepare(pair + "\\alpha");
    ::Tab(frame);
    Require(TestEditor::Text(editor) == pair + "α" && *editor->RawNativeBytes() == raw,
            "a literal backslash after a GBK character still starts a command");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == pair + "\\alpha" && *editor->RawNativeBytes() == raw,
            "Undo restores the literal command after a GBK character");
    // Deleting only the lead byte leaves a marked but standalone backslash.
    const auto removeLead = [&](const std::string& command) {
        prepare(pair + command);
        editor->Send(DeleteRange, 0, 1);
        editor->Send(GotoPos, editor->Send(GetLength));
        Require(*editor->RawNativeBytes() == NativeByteRanges{{0, 1}}, "retain the remaining byte after deletion");
    };
    removeLead("i");
    Character(frame, 'n');
    const bool asciiPopup = editor->Send(AutoCActive);
    editor->Send(AutoCCancel);
    removeLead("alpha");
    ::Tab(frame);
    Require(asciiPopup && TestEditor::Text(editor) == "α",
            "a marked ASCII backslash still starts LaTeX completion and Tab replacement");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "\\alpha" && *editor->RawNativeBytes() == NativeByteRanges{{0, 1}},
            "Undo restores the standalone backslash");
}
#ifdef __WXMSW__
void CheckJoinedNativePairs(EditorFrame* frame) {
    using enum Scintilla::Message;
    TestFiles::OpenEmptyAnsi(frame, TestFiles::TemporaryDirectory("gbk-command.txt"), FileEncoding::Gbk);
    auto* editor = frame->Editor();
    const auto prepare = [&](const std::string& command) {
        editor->Send(AutoCCancel);
        NativeTextCopy original{"\x81\x81\x81\\" + command, {{0, 4}}};
        editor->PrepareHexReplacement(original);
        EditorCoreObservation::SetNativeText(*editor, original.bytes, original.raw);
        Require(editor->IsNativeTrailByte(1) && !editor->IsNativeTrailByte(2) && editor->IsNativeTrailByte(3),
                "two adjacent GBK characters have distinct lead and trail bytes");
        editor->Send(DeleteRange, 2, 1);
        Require(*editor->RawNativeBytes() == NativeByteRanges{{0, 3}}, "retain both the pair and orphan trail");
        editor->Send(GotoPos, editor->Send(GetLength));
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
    };
    prepare("i");
    Character(frame, 'n');
    const bool popup = editor->Send(AutoCActive);
    prepare("alpha");
    ::Tab(frame);
    const bool converted =
        TestEditor::Text(editor) == "\x81\x81α" && *editor->RawNativeBytes() == NativeByteRanges{{0, 2}};
    if (!popup || !converted) std::println(stderr, "joined native pairs: popup={}, converted={}", popup, converted);
    Require(popup && converted, "a complete GBK pair cannot consume the following standalone backslash");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "\x81\x81\\alpha" && *editor->RawNativeBytes() == NativeByteRanges{{0, 3}} &&
                !editor->Send(GetModify),
            "Undo restores the command and the full native span");
}
#endif
void Toggle(EditorFrame* frame, int id, bool enabled) {
    auto* editor = frame->Editor();
    Reset(editor, "selected command", 16);
    editor->Send(Message::SetSel, 16, 3);
    wxMenu* settingsMenu = nullptr;
    Require(frame->GetMenuBar()->FindItem(id, &settingsMenu) && settingsMenu, "toggle belongs to Settings menu");
    {
        MenuVisit visit(frame, settingsMenu);
        frame->PopupMenu(settingsMenu, wxPoint(12, 12));
        Require(visit.opened, "the actual native Settings menu opens without choosing a command");
    }
    Require(frame->GetMenuBar()->IsChecked(id) != enabled, "opening the menu only observes the actual state");
    Require(TestEditor::Text(editor) == "selected command" && !editor->Send(Message::CanUndo) &&
                !editor->Send(Message::GetModify),
            "opening Settings leaves text, save point and undo history untouched");
    TestEditor::RequireSelection(editor, 16, 3, "opening Settings preserves a reversed selection");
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
        const auto config = TestFiles::TemporaryDirectory("wxnotepad.ini");
        constexpr auto OriginalSettings = "[Settings]\nSaveSettings=0\nLaTeXInputMethod=0\nAutoCFillUpMask=13\n";
        TestFiles::WriteBytes(config, OriginalSettings);
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(config));
        auto* frame = new EditorFrame(settings_.get());
#ifdef __WXMSW__
        frame->ShowWithoutActivating();
#else
        frame->Show();
#endif
        NativeKeys::AfterPresentation(frame, [this, frame, config](bool presented) {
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
                CheckWithoutPopup(frame);
                CheckExactCompletion(frame);
                CheckProtectedCompletion(frame);
                CheckNativeBackslash(frame);
                Require(TestFiles::Bytes(config) == OriginalSettings,
                        "opening Settings and toggling input do not write configuration");
                Reset(frame->Editor(), "\\i", 2);
                Character(frame, 'n');
                Require(frame->Editor()->Send(Message::AutoCActive), "enabled typing opens the live LaTeX popup");
                NativeSearch::Command(frame, id);
                Require(!frame->Editor()->Send(Message::AutoCActive), "disabling cancels the existing LaTeX popup");
                Check(frame, false);
                Toggle(frame, id, true);
                Check(frame, true);
#ifdef __WXMSW__
                CheckJoinedNativePairs(frame);
#endif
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
