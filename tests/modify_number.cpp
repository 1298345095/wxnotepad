#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include "app/localization.h"
#include "editor_test_helpers.h"
#include "encoded_file_helpers.h"
#include "native_key_helpers.h"
#include "modify_number_fixtures.h"
#include "settings/settings_store.h"
#include <wx/app.h>
#include <wx/modalhook.h>
#include <wx/msgdlg.h>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <vector>
namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void Reset(EditorControl* editor, std::string_view text, intptr_t anchor, intptr_t caret) {
    using enum Scintilla::Message;
    TestEditor::ResetStream(editor, "");
    editor->Send(AddText, text.size(), reinterpret_cast<intptr_t>(text.data()));
    editor->Send(SetSel, anchor, caret);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
}
void State(EditorControl* editor, const ModifyNumberReference::State& expected) {
    using enum Scintilla::Message;
    if (TestEditor::Text(editor) != expected.text)
        std::println(stderr, "Expected <{}>, got <{}>", expected.text, TestEditor::Text(editor));
    Require(TestEditor::Text(editor) == expected.text, "number command matches original document bytes");
    TestEditor::RequireSelection(editor, expected.anchor, expected.caret, "original anchor/caret and direction");
    Require(editor->Send(GetModify) == expected.modified && editor->Send(CanUndo) == expected.undo &&
                editor->Send(CanRedo) == expected.redo && editor->Send(GetSelections) == expected.selections,
            "number command matches original modified/save-point, Undo/Redo and selection count");
}
void OriginalFixtures(EditorControl* editor) {
    using enum Scintilla::Message;
    size_t index = 0;
    for (const auto& fixture : ModifyNumberReference::fixtures) {
        std::println("Original fixture {}: increase={:d}, reverse={:d}, input bytes={}", ++index, fixture.increase,
                     fixture.reverse, fixture.before.size());
        const auto size = static_cast<intptr_t>(fixture.before.size());
        Reset(editor, fixture.before, fixture.reverse ? size : 0, fixture.reverse ? 0 : size);
        Require(editor->ModifyNumber(fixture.increase), "stream number command is supported");
        State(editor, fixture.after);
        editor->Send(Undo);
        State(editor, fixture.undo);
        editor->Send(Redo);
        State(editor, fixture.redo);
    }
    std::puts("PASS: 156 original parse/format/boundary/direction/history runtime fixtures");
}
void MultiState(EditorControl* editor, const ModifyNumberReference::MultiState& expected) {
    using enum Scintilla::Message;
    State(editor, expected.primary);
    Require(editor->Send(GetMainSelection) == expected.main, "original main selection identity");
    for (intptr_t index = 0; index < expected.primary.selections; ++index) {
        const auto& range = expected.ranges[static_cast<size_t>(index)];
        Require(editor->Send(GetSelectionNAnchor, index) == range.anchor &&
                    editor->Send(GetSelectionNCaret, index) == range.caret &&
                    editor->Send(GetSelectionNAnchorVirtualSpace, index) == range.anchorVirtualSpace &&
                    editor->Send(GetSelectionNCaretVirtualSpace, index) == range.caretVirtualSpace,
                "original main and secondary selection ranges and virtual spaces");
    }
}
void SelectionAndHistory(EditorControl* editor) {
    using enum Scintilla::Message;
    for (const auto& fixture : ModifyNumberReference::selectionFixtures) {
        Reset(editor, fixture.before, fixture.anchor, fixture.caret);
        editor->Send(SetReadOnly, fixture.readOnly);
        Require(editor->ModifyNumber(fixture.increase), "supported original selection command");
        State(editor, fixture.after);
        editor->Send(SetReadOnly, 0);
        editor->Send(Undo);
        State(editor, fixture.undo);
        editor->Send(Redo);
        State(editor, fixture.redo);
    }
    for (const auto& fixture : ModifyNumberReference::multipleFixtures) {
        Reset(editor, "12 a 34", 0, 2);
        editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::CrLf));
        editor->Send(AddSelection, fixture.reverse ? 5 : 7, fixture.reverse ? 7 : 5);
        Require(editor->ModifyNumber(fixture.increase), "multiple selection command is supported");
        MultiState(editor, fixture.after);
        editor->Send(Undo);
        MultiState(editor, fixture.undo);
        editor->Send(Redo);
        MultiState(editor, fixture.redo);
    }
    for (const auto& fixture : ModifyNumberReference::pendingFixtures) {
        const auto size = static_cast<intptr_t>(fixture.before.size());
        Reset(editor, fixture.before, size, 0);
        editor->Send(InsertText, size, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        editor->Send(SetSel, size, 0);
        Require(editor->ModifyNumber(fixture.increase), "pending-Redo stream command is supported");
        State(editor, fixture.after);
    }
    Reset(editor, "12 a 34", 3, 3);
    Require(editor->ModifyNumber(true) && editor->ModifyNumber(false), "empty stream commands return silently");
    State(editor, {{"12 a 34", 7}, 3, 3, 0, 0, 0, 1});
    std::puts("PASS: captured Unicode, mixed EOL, read-only, multiple selections and pending Redo");
}
void NumberKey(EditorFrame* frame, int key, bool numlock) {
#ifdef __WXMSW__
    const int native = key == '='              ? VK_OEM_PLUS
                       : key == '-'            ? VK_OEM_MINUS
                       : key == WXK_NUMPAD_ADD ? VK_ADD
                                               : VK_SUBTRACT;
    Require(NativeSearch::WindowsShortcut(
                frame->Editor(), native,
                {{VK_CONTROL, 0x80}, {VK_MENU, 0x80}, {VK_SHIFT, 0}, {VK_NUMLOCK, static_cast<BYTE>(numlock)}}),
            "original native number shortcut is handled");
#else
    if (wxGetKeyState(WXK_NUMLOCK) != numlock) NativeKeys::Shortcut(frame, WXK_NUMLOCK, false);
    Require(wxGetKeyState(WXK_NUMLOCK) == numlock, "private native Num Lock state is observed");
    NativeKeys::Shortcut(frame, key, true, true);
#endif
}
void NativeShortcuts(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
#ifndef __WXMSW__
    const bool originalNumlock = wxGetKeyState(WXK_NUMLOCK);
#endif
    for (bool numlock : {false, true}) {
        for (int key : std::array<int, 4>{'=', '-', WXK_NUMPAD_ADD, WXK_NUMPAD_SUBTRACT}) {
            Reset(editor, "009", 3, 0);
            const auto zoom = editor->Send(GetZoom);
            NumberKey(frame, key, numlock);
            const char* expected = key == '=' || key == WXK_NUMPAD_ADD ? "010" : "008";
            Require(TestEditor::Text(editor) == expected && editor->Send(GetZoom) == zoom,
                    "OEM/keypad command preserves zoom and matches original with either Num Lock state");
            TestEditor::RequireSelection(editor, 3, 0, "native number shortcut retains reversed direction");
        }
    }
#ifndef __WXMSW__
    if (wxGetKeyState(WXK_NUMLOCK) != originalNumlock) NativeKeys::Shortcut(frame, WXK_NUMLOCK, false);
#endif
    for (bool alt : {false, true}) {
        Reset(editor, "009", 0, 3);
        NativeKeys::Shortcut(frame, '=', true, alt, true);
        Require(TestEditor::Text(editor) == "009" && !editor->Send(GetModify) && !editor->Send(CanUndo),
                "additional Shift never routes into original number commands");
    }
    std::puts("PASS: native OEM/keypad keys, Num Lock, reverse selection and exact modifiers");
}
class RectangleFeedback final : public wxModalDialogHook {
public:
    RectangleFeedback() { Register(); }
    int Enter(wxDialog* dialog) override {
        ++count;
        auto* message = dynamic_cast<wxMessageDialog*>(dialog);
        Require(message, "rectangular selection uses the existing public message dialog");
        text = message->GetMessage();
        return wxID_OK;
    }
    int count = 0;
    wxString text;
};
void Rectangle(EditorFrame* frame, uint16_t language) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    for (int key : {'=', '-'}) {
        Reset(editor, "12\n34", 0, 0);
        editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Rectangle));
        editor->Send(SetRectangularSelectionAnchor, 0);
        editor->Send(SetRectangularSelectionCaret, 5);
        RectangleFeedback feedback;
        NativeKeys::Shortcut(frame, key, true, true);
        const wxString expected = wxString::FromUTF8(
            language == 2052   ? "此操作不能在矩形选区内执行。"
            : language == 1028 ? "此操作不能在矩形選取範圍內執行。"
                               : "This operation can't be performed within a rectangular selection.");
        if (feedback.text != expected)
            std::println(stderr, "Rectangle text: expected <{}>, got <{}>", expected.utf8_string(),
                         feedback.text.utf8_string());
        Require(feedback.count == 1 && feedback.text == expected, "original rectangle warning is localized");
        State(editor, {{"12\n34", 5}, 0, 5, 0, 0, 0, 2});
        Require(editor->Send(GetRectangularSelectionAnchor) == 0 && editor->Send(GetRectangularSelectionCaret) == 5 &&
                    editor->Send(GetSelectionNAnchor, 0) == 0 && editor->Send(GetSelectionNCaret, 0) == 2 &&
                    editor->Send(GetSelectionNAnchor, 1) == 3 && editor->Send(GetSelectionNCaret, 1) == 5,
                "rectangle rejection retains captured main and secondary ranges");
        editor->Send(SetRectangularSelectionAnchor, 1);
        editor->Send(SetRectangularSelectionCaret, 1);
        NativeKeys::Shortcut(frame, key, true, true);
        Require(feedback.count == 1 && !editor->Send(GetModify) && !editor->Send(CanUndo),
                "empty rectangle returns before the warning and preserves history");
    }
    std::puts("PASS: native rectangle and empty-rectangle feedback in requested UI language");
}
void SavedBytes(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto directory = TestFiles::TemporaryDirectory() / "modify-number";
    std::filesystem::create_directory(directory);
    const std::string before = "L009R\r\nline\rtrailing\n";
    const std::string after = "L010R\r\nline\rtrailing\n";
    std::vector<TestFiles::EncodedFixture> fixtures;
    for (const auto encoding :
         {FileEncoding::Utf8, FileEncoding::Gbk, FileEncoding::Gb18030, FileEncoding::Big5, FileEncoding::Windows1252,
          FileEncoding::Dos437, FileEncoding::Windows932, FileEncoding::Windows949, FileEncoding::Windows1250,
          FileEncoding::Windows1251, FileEncoding::Iso8859_1, FileEncoding::Iso8859_15})
        fixtures.push_back({FindFileEncodingInfo(encoding).observationName, encoding, before, after});
    using namespace std::literals;
    fixtures.push_back({"utf16le", FileEncoding::Utf16Le,
                        std::string("\xff\xfeL\0"
                                    "0\0"
                                    "0\0"
                                    "9\0R\0\r\0\n\0l\0i\0n\0e\0\r\0t\0r\0a\0i\0l\0i\0n\0g\0\n\0"sv),
                        std::string("\xff\xfeL\0"
                                    "0\0"
                                    "1\0"
                                    "0\0R\0\r\0\n\0l\0i\0n\0e\0\r\0t\0r\0a\0i\0l\0i\0n\0g\0\n\0"sv)});
    fixtures.push_back({"utf16be", FileEncoding::Utf16Be,
                        std::string("\xfe\xff\0L\0"
                                    "0\0"
                                    "0\0"
                                    "9\0R\0\r\0\n\0l\0i\0n\0e\0\r\0t\0r\0a\0i\0l\0i\0n\0g\0\n"sv),
                        std::string("\xfe\xff\0L\0"
                                    "0\0"
                                    "1\0"
                                    "0\0R\0\r\0\n\0l\0i\0n\0e\0\r\0t\0r\0a\0i\0l\0i\0n\0g\0\n"sv)});
    for (const auto& fixture : fixtures) {
        const auto path = directory / (std::string(fixture.name) + ".txt");
        TestFiles::WriteBytes(path, fixture.before);
        editor->Send(SetSavePoint);
        Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened,
                "open delivered encoding through public document command");
        const auto eol = editor->Send(GetEOLMode);
        const auto bom = frame->DocumentHasBom();
        editor->Send(SetSel, 1, 4);
        Require(editor->ModifyNumber(true), "increment selected digits in encoded document");
        Require(frame->DocumentEncoding() == fixture.encoding && frame->DocumentHasBom() == bom &&
                    editor->Send(GetEOLMode) == eol,
                "number edit retains encoding/BOM/EOL identity");
        TestFiles::RequireSavedUndoRedo(frame, path, fixture,
                                        {"Save writes independent expected encoded bytes and mixed EOLs",
                                         "Undo and Save restore original encoded bytes",
                                         "Redo and Save restore incremented encoded bytes"});
    }
#ifdef __WXMSW__
    const auto native = directory / "native.txt";
    TestFiles::OpenEmptyAnsi(frame, native, FileEncoding::Gbk);
    Reset(editor, "7中", 0, 4);
    Require(editor->ModifyNumber(false) && TestEditor::Text(editor) == "006",
            "an ignored GBK suffix contributes two bytes to the decimal width");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "7中" && !editor->Send(GetModify), "Undo restores the GBK source");
    // GBK 81 58 and 81 78 contain X and x only as trail bytes.
    for (const std::string suffix : {"\u4e46", "\u4e81"}) {
        const auto source = "19" + suffix;
        Reset(editor, source, source.size(), 0);
        Require(editor->ModifyNumber(true), "increase decimal before a GBK suffix");
        if (TestEditor::Text(editor) != "0020")
            std::println(stderr, "GBK decimal increase: actual={}", TestEditor::Text(editor));
        Require(TestEditor::Text(editor) == "0020", "a native trail cannot select hexadecimal arithmetic");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == source && !editor->Send(GetModify), "Undo restores the native suffix");
        Reset(editor, source, 0, source.size());
        Require(editor->ModifyNumber(false) && TestEditor::Text(editor) == "0018",
                "a native trail cannot select hexadecimal decrement");
    }
    Reset(editor, "19\u4e46x", 0, 6);
    Require(editor->ModifyNumber(true) && TestEditor::Text(editor) == "0x1a",
            "a real lowercase x after a native character still selects lowercase hexadecimal");
    TestFiles::OpenEmptyAnsi(frame, native, FileEncoding::Windows1252);
    std::string input = "1";
    for (int i = 0; i < 30; ++i)
        input += "é";
    Reset(editor, input, input.size(), 0);
    Require(editor->ModifyNumber(true) && TestEditor::Text(editor) == std::string(30, '0') + "2",
            "31 CP1252 bytes are still eligible even when the UTF-8 selection exceeds the buffer");
    TestEditor::RequireSelection(editor, 31, 0, "native width determines the reversed output selection");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == input && !editor->Send(GetModify), "Undo restores the complete native suffix");
    input += "é";
    Reset(editor, input, 0, input.size());
    Require(editor->ModifyNumber(true) && TestEditor::Text(editor) == input && !editor->Send(CanUndo),
            "32 CP1252 bytes still exceed the original input limit");
#endif
    std::filesystem::remove_all(directory);
    std::puts("PASS: all delivered encoding kinds retain exact saved bytes and mixed EOLs through Undo/Redo");
}
class ModifyNumberApp final : public wxApp {
public:
    bool OnInit() override {
        uint16_t language = 1033;
        if (argc > 1) {
            unsigned long value = 0;
            Require(wxString(argv[1]).ToULong(&value), "requested UI language is numeric");
            language = static_cast<uint16_t>(value);
        }
        AppLocalization::Initialize(language);
        settings_ = std::make_unique<SettingsStore>();
        settings_->values.warnLineEndings = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame, language](bool ready) {
            try {
                Require(ready, "owned editor is presented");
                auto* editor = frame->Editor();
                TestEditor::ResetStream(editor, "009", 0, 3);
                NativeKeys::Shortcut(frame, '=', true, true);
                Require(TestEditor::Text(editor) == "010", "Ctrl+Alt+OEM plus increases selected decimal with width");
                if (language == 1033) {
                    Reset(editor, "x12éy", 1, 4);
                    Require(editor->ModifyNumber(true) && TestEditor::Text(editor) == "x0013y",
                            "number padding and replacement both include the full UTF-8 suffix");
                    editor->Send(Scintilla::Message::Undo);
                    Require(TestEditor::Text(editor) == "x12éy" && !editor->Send(Scintilla::Message::CanUndo),
                            "Undo restores the full number and suffix");
                    OriginalFixtures(editor);
                    SelectionAndHistory(editor);
                    NativeShortcuts(frame);
                }
                Rectangle(frame, language);
                if (language == 1033) SavedBytes(frame);
                result_ = 0;
                std::puts("PASS: original increase/decrease numbers");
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
wxIMPLEMENT_APP(ModifyNumberApp);
