#include "diagnostics/print.h"
#include "editor_test_helpers.h"
#include <print>
#include "native_search_helpers.h"
#include "native_key_helpers.h"
#include "custom_case_fixtures.h"
#include "encoded_file_helpers.h"
#include "editor/platform/custom_case.h"
#include "native_transform_helpers.h"
#include "settings/settings_store.h"
#include <wx/wx.h>
#include <utility>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}
void ReferenceFixtures(EditorFrame* frame) {
    auto* editor = frame->Editor();
    for (const auto& fixture : CustomCaseFixtures) {
        using enum Scintilla::Message;
        TestEditor::ResetStream(editor, fixture.before);
        editor->Send(SetSel, 0, editor->Send(GetLength));
        const int id = frame->GetMenuBar()->FindMenuItem("Edit", fixture.command);
        NativeSearch::Command(frame, id);
        if (TestEditor::Text(editor) != fixture.after) {
            std::println(stderr, "{}: before={} actual={} expected={}", fixture.command, fixture.before,
                         TestEditor::Text(editor).c_str(), fixture.after);
            throw TestEditor::Failure("custom case matches original Windows fixture");
        }
        const bool changed = std::string_view(fixture.before) != fixture.after;
        Require(bool(editor->Send(GetModify)) == changed && bool(editor->Send(CanUndo)) == changed,
                "original changed and unchanged results preserve history and save point");
        TestEditor::RequireSelection(editor, 0, static_cast<intptr_t>(std::string_view(fixture.after).size()),
                                     "original conversion updates UTF-8 selection endpoints");
        if (changed) {
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == fixture.before && !editor->Send(GetModify),
                    "one Undo restores original text and save point");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == fixture.after && editor->Send(GetModify),
                    "one Redo restores mapped text");
        }
    }
    std::puts("PASS: 36 literal original Windows custom-case fixtures and history");
}
#ifdef __WXMSW__
void NativeMappings(EditorFrame* frame) {
    using enum Scintilla::Message;
    struct Fixture {
        int command;
        std::string before;
        std::string after;
    };
    const std::string raw = "\xc2\x81";
    const Fixture fixtures[] = {
        {CustomCaseCommand::Sentence, "oNE " + raw + " TWO. three", "One " + raw + " two. Three"},
        {CustomCaseCommand::Title, "oNE " + raw + " tWO", "One " + raw + " Two"},
        {CustomCaseCommand::Fullwidth, "A" + raw + "B", "Ａ" + raw + "Ｂ"},
        {CustomCaseCommand::Halfwidth, "Ａ" + raw + "Ｂ", "A" + raw + "B"},
        {CustomCaseCommand::Hiragana, "ア" + raw + "カ", "あ" + raw + "か"},
        {CustomCaseCommand::Katakana, "あ" + raw + "か", "ア" + raw + "カ"},
        {CustomCaseCommand::TraditionalChinese, "汉" + raw + "语", "漢" + raw + "語"},
        {CustomCaseCommand::SimplifiedChinese, "漢" + raw + "語", "汉" + raw + "语"},
    };
    EditorControl editor(frame);
    bool passed = true;
    for (const auto& [command, before, after] : fixtures) {
        const auto matches = [&](const std::string& expected) {
            const auto start = static_cast<intptr_t>(expected.find(raw));
            return TestEditor::Text(&editor) == expected &&
                   *editor.RawNativeBytes() == NativeByteRanges{{start, start + 2}};
        };
        const auto start = static_cast<intptr_t>(before.find(raw));
        EditorCoreObservation::SetNativeText(editor, before, {{start, start + 2}});
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(SetSel, before.size(), 0);
        editor.Send(CustomCaseMapping, command);
        if (!matches(after)) {
            std::println(stderr, "command {} failed to map text around a native byte pair", command);
            passed = false;
            continue;
        }
        TestEditor::RequireSelection(&editor, after.size(), 0, "mapping keeps a reversed native selection");
        editor.Send(Undo);
        Require(matches(before) && !editor.Send(GetModify), "Undo restores the native bytes and save point");
        editor.Send(Redo);
        Require(matches(after), "Redo preserves the native bytes at their mapped offset");
    }
    Require(passed, "all custom mappings keep native byte markers");

    const std::string mixed = "A\x1a" + raw + "B\x1a" + raw + "C";
    EditorCoreObservation::SetNativeText(editor, mixed, {{2, 4}, {6, 8}});
    editor.Send(SelectAll);
    editor.Send(CustomCaseMapping, CustomCaseCommand::Fullwidth);
    Require(TestEditor::Text(&editor) == "Ａ\x1a" + raw + "Ｂ\x1a" + raw + "Ｃ" &&
                *editor.RawNativeBytes() == NativeByteRanges{{4, 6}, {10, 12}},
            "literal SUB controls remain distinct from both native runs after expansion");

    const auto nul = std::string("A\0", 2) + raw + " WORD";
    EditorCoreObservation::SetNativeText(editor, nul, {{2, 4}});
    editor.Send(EmptyUndoBuffer);
    editor.Send(SelectAll);
    editor.Send(CustomCaseMapping, CustomCaseCommand::Sentence);
    Require(TestEditor::Text(&editor) == nul && !editor.Send(CanUndo),
            "the unchanged prefix before NUL still suppresses a mapped suffix beyond native bytes");
}
#endif

void EmbeddedNulHistory(EditorFrame* frame) {
    auto* editor = frame->Editor();
    // Notepad4 89b8b36 Edit.cpp:1596 compares Title/Sentence through the first
    // UTF-16 NUL, after mapping the complete length-aware selection.
    for (const auto& [label, before] :
         {std::pair{"Sentence Case", std::string("\0ABC", 4)}, std::pair{"Title Case", std::string("A\0b", 3)},
          std::pair{"Sentence Case", std::string("A\0b", 3)}, std::pair{"Title Case", std::string("\0ABC", 4)},
          std::pair{"Title Case", std::string("A\0B", 3)}}) {
        using enum Scintilla::Message;
        TestEditor::ResetStream(editor, "");
        editor->Send(AddText, before.size(), reinterpret_cast<intptr_t>(before.data()));
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        Require(TestEditor::Text(editor) == before, "length-aware setup retains literal embedded NUL bytes");
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        editor->Send(SetSel, before.size(), 0);
        NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", label));
        Require(TestEditor::Text(editor) == before, "original NUL-sensitive no-change gate retains literal bytes");
        TestEditor::RequireSelection(editor, static_cast<intptr_t>(before.size()), 0,
                                     "NUL-sensitive no-change gate retains reversed endpoints");
        Require(!editor->Send(GetModify) && !editor->Send(CanUndo) && editor->Send(CanRedo),
                "NUL-sensitive no-change gate retains save point and pending redo");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == before + "!" && editor->Send(GetModify),
                "pending redo executes after unchanged NUL-sensitive conversion");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(GetModify),
                "Undo restores original embedded NUL bytes and save point");
    }
    std::puts("PASS: embedded NUL Title/Sentence no-change bytes, reversed endpoints, save point and pending redo");
}
void EmbeddedNulChanges(EditorFrame* frame) {
    auto* editor = frame->Editor();
    struct Fixture {
        const char* label;
        std::string before;
        std::string after;
    };
    // Literal results captured with the pinned EditMapTextCase Windows APIs,
    // original UTF-16 loops and original no-change gate (zh-SG reference host).
    for (const auto& fixture : {Fixture{"Title Case", std::string("a\0b", 3), std::string("A\0B", 3)},
                                Fixture{"Sentence Case", std::string("a\0b", 3), std::string("A\0b", 3)},
                                Fixture{"Invert Case", std::string("a\0b", 3), std::string("A\0B", 3)},
                                Fixture{"Invert Case", std::string("A\0b", 3), std::string("a\0B", 3)},
                                Fixture{"Invert Case", std::string("\0ABC", 4), std::string("\0abc", 4)},
                                Fixture{"Title Case", std::string("a\0𐐀B", 7), std::string("A\0𐐀B", 7)},
                                Fixture{"Sentence Case", std::string("a\0𐐀B", 7), std::string("A\0𐐨b", 7)},
                                Fixture{"Invert Case", std::string("a\0𐐀B", 7), std::string("A\0𐐀b", 7)}}) {
        using enum Scintilla::Message;
        TestEditor::ResetStream(editor, "");
        editor->Send(AddText, fixture.before.size(), reinterpret_cast<intptr_t>(fixture.before.data()));
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        Require(TestEditor::Text(editor) == fixture.before, "length-aware setup retains NUL and supplementary bytes");
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        editor->Send(SetSel, 0, static_cast<intptr_t>(fixture.before.size()));
        NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", fixture.label));
        Require(TestEditor::Text(editor) == fixture.after, "embedded NUL mapping matches literal original bytes");
        TestEditor::RequireSelection(editor, 0, static_cast<intptr_t>(fixture.after.size()),
                                     "changed embedded NUL mapping retains full UTF-8 endpoints");
        Require(editor->Send(GetModify) && editor->Send(CanUndo) && !editor->Send(CanRedo),
                "changed embedded NUL mapping replaces pending redo and leaves the save point");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == fixture.before && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                    editor->Send(CanRedo),
                "one Undo restores original embedded NUL bytes and save point");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == fixture.after && editor->Send(GetModify),
                "one Redo restores literal mapped embedded NUL bytes");
    }
    std::puts("PASS: embedded NUL word boundaries and per-command UTF-16 behavior, endpoints, save point, Undo/Redo");
}
void Shortcuts(EditorFrame* frame) {
    auto* editor = frame->Editor();
    for (const auto& [key, expected] : {std::pair{'U', "Ab"}, std::pair{'I', "Ab"}, std::pair{'O', "Ab"}}) {
        TestEditor::ResetStream(editor, "aB", 0, 2);
        NativeKeys::Shortcut(frame, key, true, true);
        if (TestEditor::Text(editor) != expected)
            std::println(stderr, "native Ctrl+Alt+{:c}: actual={} expected={}", key, TestEditor::Text(editor).c_str(),
                         expected);
        Require(TestEditor::Text(editor) == expected, "exact native custom-case shortcut invokes conversion");
        TestEditor::ResetStream(editor, "aB", 0, 2);
        NativeKeys::Shortcut(frame, key, true, true, true);
        Require(TestEditor::Text(editor) == "aB" && !editor->Send(Message::CanUndo),
                "additional Shift does not invoke custom-case shortcut");
    }
    std::puts("PASS: native Ctrl+Alt+U/I/O and exact extra-Shift routing");
}
void UnchangedHistory(EditorFrame* frame, const char* label, int mapping) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", label);
    TestEditor::ResetStream(editor, "中😀\r\n", 0, 9);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
    NativeSearch::Command(frame, id);
    Require(!editor->Send(CanUndo) && editor->Send(CanRedo) && !editor->Send(GetModify),
            "unchanged custom mapping preserves clean pending redo");
    TestEditor::RequireSelection(editor, 0, 9, "unchanged custom mapping retains range");
    const auto multiple = editor->Send(GetMultipleSelection);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetSel, 7, 3);
    editor->Send(AddSelection, 3, 0);
    editor->Send(SetSelectionNCaret, 1, 9);
    editor->Send(SetMainSelection, 0);
    NativeSearch::Command(frame, id);
    Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 0 && editor->Send(GetAnchor) == 7 &&
                editor->Send(GetCurrentPos) == 3 && editor->Send(GetSelectionNAnchor, 1) == 0 &&
                editor->Send(GetSelectionNCaret, 1) == 9 && !editor->Send(CanUndo) && editor->Send(CanRedo) &&
                !editor->Send(GetModify),
            "an unchanged mapping preserves the nested reversed selection and pending redo");
    editor->Send(SetMultipleSelection, multiple);
    editor->Send(SetSel, 3, 3);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(!frame->GetMenuBar()->IsEnabled(id), "empty selection disables original custom menu");
    editor->Send(CustomCaseMapping, mapping);
    TestEditor::RequireSelection(editor, 3, 3, "empty custom mapping retains caret");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == "中😀\r\n!", "unchanged and empty mapping retain executable redo");
}
void ReadOnlyHistory(EditorFrame* frame, const char* label, int mapping) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", label);
    TestEditor::ResetStream(editor, "aB", 0, 2);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
    editor->Send(SetSel, 0, 2);
    editor->Send(SetReadOnly, 1);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame->GetMenuBar()->IsEnabled(id), "read-only selection retains original menu enablement");
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(editor) == "aB" && !editor->Send(GetModify) && !editor->Send(CanUndo),
            "read-only mapping retains text and save point");
    // Both bytes differ in aB -> Ab, so the original trimmed replacement
    // repairs the endpoint by -2 after the read-only insertion returns zero.
    TestEditor::RequireSelection(editor, 0, 0, "read-only mapping retains original rejected-insertion repair");
    editor->Send(SetReadOnly, 0);
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == "aB!", "read-only mapping retains pending redo");
    TestEditor::ResetStream(editor, "ab", 0, 2);
    editor->Send(SetReadOnly, 1);
    NativeSearch::Command(frame, id);
    TestEditor::RequireSelection(editor, 0, mapping == 40208 ? 0 : 1,
                                 "read-only endpoint follows each command's original trimmed replacement");
    editor->Send(SetReadOnly, 0);
}
void MultipleSelections(EditorFrame* frame, const char* label, int mapping) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", label);
    TestEditor::ResetStream(editor, "İA", 3, 0);
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(editor) == (mapping == 40208 ? "İa" : "Ia"),
            "reversed selection uses Windows custom mappings");
    TestEditor::RequireSelection(editor, mapping == 40208 ? 3 : 2, 0, "reversed range follows contraction");
    TestEditor::ResetStream(editor, "İA x İB", 0, 3);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(AddSelection, 6, 9);
    editor->Send(AddSelection, 4, 4);
    editor->Send(SetMainSelection, 0);
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(editor) == (mapping == 40208 ? "İa x İb" : "Ia x Ib") &&
                editor->Send(GetSelections) == 3 && editor->Send(GetMainSelection) == 0,
            "custom mapping preserves multiple forward reversed and empty ranges");
    Require(editor->Send(GetSelectionNAnchor, 0) == 0 &&
                editor->Send(GetSelectionNCaret, 0) == (mapping == 40208 ? 3 : 2) &&
                editor->Send(GetSelectionNAnchor, 1) == (mapping == 40208 ? 9 : 7) &&
                editor->Send(GetSelectionNCaret, 1) == (mapping == 40208 ? 6 : 5) &&
                editor->Send(GetSelectionNAnchor, 2) == (mapping == 40208 ? 4 : 3) &&
                editor->Send(GetSelectionNCaret, 2) == (mapping == 40208 ? 4 : 3),
            "multiple-selection endpoints preserve original core repair after contraction");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "İA x İB" && !editor->Send(GetModify),
            "multiple custom conversions share one Undo group");
}
void RectangularSelections(EditorFrame* frame, const char* label, int mapping) {
    auto* editor = frame->Editor();
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", label);
    for (const bool reversed : {false, true}) {
        using enum Scintilla::Message;
        TestEditor::ResetStream(editor, "aß\nbé");
        editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
        editor->Send(SetRectangularSelectionAnchor, reversed ? 7 : 0);
        editor->Send(SetRectangularSelectionCaret, reversed ? 0 : 7);
        NativeSearch::Command(frame, id);
        Require(TestEditor::Text(editor) == (mapping == 40208 ? "Aß\nBÉ" : "Aß\nBé") &&
                    editor->Send(GetSelections) == 2,
                "custom case maps original rectangle rows independently");
        const int rectangleCaret = mapping == 40208 ? 4 : 7;
        TestEditor::RequireSelection(editor, reversed ? rectangleCaret : 1, reversed ? 1 : rectangleCaret,
                                     "rectangle retains original automatic endpoint movement");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "aß\nbé" && !editor->Send(GetModify),
                "rectangle custom conversion shares one Undo group");
    }
    TestEditor::RequireVirtualRectangleUnchanged(
        editor, [frame, id] { NativeSearch::Command(frame, id); },
        "virtual-only rectangle keeps original columns and history");
}
void SelectionAndHistory(EditorFrame* frame) {
    for (const auto& [label, mapping] :
         {std::pair{"Invert Case", 40208}, std::pair{"Title Case", 40210}, std::pair{"Sentence Case", 40209}}) {
        const int id = frame->GetMenuBar()->FindMenuItem("Edit", label);
        const char* expectedLabel = "&Sentence Case\tCtrl+Alt+O";
        if (mapping == 40208)
            expectedLabel = "In&vert Case\tCtrl+Alt+U";
        else if (mapping == 40210)
            expectedLabel = "Title &Case\tCtrl+Alt+I";
        Require(frame->GetMenuBar()->FindItem(id)->GetItemLabel() == expectedLabel,
                "custom menu retains original mnemonic and exact accelerator label");
        UnchangedHistory(frame, label, mapping);
        ReadOnlyHistory(frame, label, mapping);
        MultipleSelections(frame, label, mapping);
        RectangularSelections(frame, label, mapping);
    }
    std::puts("PASS: empty, reversed, multiple, rectangular, virtual-space, read-only and unchanged history outcomes");
}
void SavedBytes(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const auto directory = TestFiles::TemporaryDirectory("custom-case");
    std::filesystem::create_directory(directory);
#ifdef __WXMSW__
    TestFiles::CheckNativeTransform(frame, directory / "native.txt", "oNE \xc2\x81 TWO", "One \xc2\x81 two",
                                    [](EditorControl& control) {
                                        control.Send(Message::SelectAll);
                                        control.Send(Message::CustomCaseMapping, CustomCaseCommand::Sentence);
                                    });
#endif
    for (const auto& [label, mapping] :
         {std::pair{"Invert Case", 40208}, std::pair{"Title Case", 40210}, std::pair{"Sentence Case", 40209}}) {
        std::string utf8After = "\x{ef}\x{bb}\x{bf}É i a\r\n";
        std::string utf16After("\x{ff}\x{fe}\x{41}\0\x{62}\0 \0\x{69}\0\r\0\n\0", 14);
        if (mapping == 40208) {
            utf8After = "\x{ef}\x{bb}\x{bf}É İ a\r\n";
            utf16After = std::string("\x{ff}\x{fe}\x{41}\0\x{62}\0 \0\x{30}\x{01}\r\0\n\0", 14);
        } else if (mapping == 40210) {
            utf8After = "\x{ef}\x{bb}\x{bf}É I A\r\n";
            utf16After = std::string("\x{ff}\x{fe}\x{41}\0\x{62}\0 \0\x{49}\0\r\0\n\0", 14);
        }
        const std::array<TestFiles::EncodedFixture, 3> fixtures{{
            {"utf8", FileEncoding::Utf8, "\x{ef}\x{bb}\x{bf}é İ A\r\n", utf8After},
            {"gbk", FileEncoding::Gbk, "aB \x{d6}\x{d0}\r\n", "Ab \x{d6}\x{d0}\r\n"},
            {"utf16", FileEncoding::Utf16Le, std::string("\x{ff}\x{fe}\x{61}\0\x{42}\0 \0\x{30}\x{01}\r\0\n\0", 14),
             utf16After},
        }};
        for (const auto& fixture : fixtures) {
            using enum Scintilla::Message;
            const auto path = directory / fixture.name;
            TestFiles::WriteBytes(path, fixture.before);
            editor->Send(SetSavePoint);
            Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened,
                    "open custom-case fixture through application file command");
            const auto bom = frame->DocumentHasBom();
            const auto eol = editor->Send(GetEOLMode);
            editor->Send(SelectAll);
            NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", label));
            TestFiles::RequireSavedUndoRedo(frame, path, fixture,
                                            {"custom case saves independently reopened expected bytes",
                                             "Undo saves independently reopened original bytes",
                                             "Redo saves independently reopened mapped bytes"});
            Require(frame->DocumentEncoding() == fixture.encoding && frame->DocumentHasBom() == bom &&
                        editor->Send(GetEOLMode) == eol && !editor->Send(GetModify),
                    "custom mapping retains encoding BOM EOL and saved state");
        }
        const auto path = directory / "unrepresentable";
        TestFiles::WriteBytes(path, "\x{a8}\x{a6}"); // GBK é has no uppercase É.
        Require(frame->Open(TestFiles::Filename(path), FileEncoding::Gbk).status == OpenStatus::Opened,
                "open GBK custom-case loss fixture");
        editor->Send(Message::SelectAll);
        NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", label));
        Require(TestEditor::Text(editor) == "É", "all three custom commands produce original unrepresentable É");
        bool asked = false;
        Require(frame->Save([&asked] {
                         asked = true;
                         return EncodingLossChoice::Cancel;
                     }).status == SaveStatus::Cancelled &&
                    asked && TestFiles::Bytes(path) == "\x{a8}\x{a6}" && editor->Send(Message::GetModify),
                "GBK loss cancellation preserves disk bytes and unsaved custom case");
        Require(frame->Save([] { return EncodingLossChoice::Replace; }).status == SaveStatus::Saved &&
                    TestFiles::Bytes(path) == "?" && TestEditor::Text(editor) == "É" &&
                    !editor->Send(Message::GetModify),
                "GBK replacement retains existing explicit-loss behavior");
    }
    std::puts("PASS: each custom command saves exact UTF-8 GBK UTF-16 bytes, Undo/Redo and GBK loss decisions");
}
void Menus(EditorFrame* frame) {
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", "Invert Case");
    Require(id != wxNOT_FOUND, "Convert exposes original Invert Case");
    auto* editor = frame->Editor();
    TestEditor::ResetStream(editor, "aB Straße 𐐀", 0, 16);
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(editor) == "Ab sTRAßE 𐐀", "Invert follows original UTF-16 character casing");
    const int title = frame->GetMenuBar()->FindMenuItem("Edit", "Title Case");
    Require(title != wxNOT_FOUND, "Convert exposes original Title Case");
    TestEditor::ResetStream(editor, "123ABC DON'T O’NEILL foo_bar FOO-BAR");
    editor->Send(Message::SelectAll);
    NativeSearch::Command(frame, title);
    Require(TestEditor::Text(editor) == "123Abc Don't O’neill Foo_Bar Foo-Bar",
            "Title follows original NLS word and apostrophe rules");
    const int sentence = frame->GetMenuBar()->FindMenuItem("Edit", "Sentence Case");
    Require(sentence != wxNOT_FOUND, "Convert exposes original Sentence Case");
    TestEditor::ResetStream(editor, "a.b:a;b!b?b/b@b#b");
    editor->Send(Message::SelectAll);
    NativeSearch::Command(frame, sentence);
    Require(TestEditor::Text(editor) == "A.B:a;B!B?B/b@b#b", "Sentence follows original terminators");
}
class CustomCaseApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        settings_->values.warnLineEndings = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "private compositor must present the owned editor before native scenarios");
                EmbeddedNulHistory(frame);
                EmbeddedNulChanges(frame);
                Menus(frame);
                ReferenceFixtures(frame);
                Shortcuts(frame);
                SelectionAndHistory(frame);
                SavedBytes(frame);
#ifdef __WXMSW__
                NativeMappings(frame);
#endif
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
wxIMPLEMENT_APP(CustomCaseApp);
