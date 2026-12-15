#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include <array>
#include "editor_test_helpers.h"
#include "encoded_file_helpers.h"
#include "native_key_helpers.h"
#include "native_search_helpers.h"
#include "native_transform_helpers.h"
#include "number_radix_fixtures.h"
#include "settings/settings_store.h"
#include <wx/app.h>
#include <wx/modalhook.h>
#include <cstdio>
#include <print>
#include <utility>
#include <filesystem>
#include <memory>
#include <stdexcept>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void Menu(EditorFrame* frame, const char* label) {
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", label);
    Require(id != wxNOT_FOUND, "Edit menu exposes original number conversion command");
    NativeSearch::Command(frame, id);
}
void Reset(EditorControl* editor, std::string_view text, intptr_t anchor, intptr_t caret) {
    using enum Scintilla::Message;
    TestEditor::ResetStream(editor, "");
    editor->Send(AddText, text.size(), reinterpret_cast<intptr_t>(text.data()));
    editor->Send(SetSel, anchor, caret);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
}
template <typename Fixture> void ConversionCase(EditorFrame* frame, const Fixture& fixture, bool reverse) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto before = static_cast<intptr_t>(fixture.before.size());
    const auto after = static_cast<intptr_t>(fixture.after.size());
    Reset(editor, fixture.before, reverse ? before : 0, reverse ? 0 : before);
    Menu(frame, fixture.command);
    if (TestEditor::Text(editor) != fixture.after)
        std::println(stderr, "{}: expected <{}>, got <{}>", fixture.command,
                     fixture.after.substr(0, fixture.after.find('\0')), TestEditor::Text(editor).c_str());
    Require(TestEditor::Text(editor) == fixture.after, "conversion matches captured original bytes");
    TestEditor::RequireSelection(editor, reverse ? after : 0, reverse ? 0 : after,
                                 "converted endpoints match original direction");
    Require(editor->Send(GetModify) && editor->Send(CanUndo) && !editor->Send(CanRedo),
            "original replacement modifies history even when output is unchanged");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == fixture.before && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                editor->Send(CanRedo),
            "one Undo restores original bytes and save point");
    TestEditor::RequireSelection(editor, reverse ? before : 0, reverse ? 0 : before,
                                 "Undo restores original endpoints");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == fixture.after && editor->Send(GetModify), "one Redo restores converted bytes");
    TestEditor::RequireSelection(editor, 0, 0, "Redo matches original collapsed selection");
}
void Fixtures(EditorFrame* frame) {
    for (const auto& fixture : NumberRadixReference::fixtures)
        for (bool reverse : {false, true})
            ConversionCase(frame, fixture, reverse);
    std::puts(
        "PASS: 80 original runtime fixtures: all radices, scanner quirks, wraparound, NUL, direction and history");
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
void SelectionAndHistory(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    for (const auto& [before, after] : {std::pair{"15\rkeep\n16\r\n", "0xf\rkeep\n0x10\r\n"},
                                        {"abc\rkeep\nxyz\r\n", "abc\rkeep\nxyz\r\n"},
                                        {"\n\n\r\n", "\n\n\r\n"}}) {
        const auto length = static_cast<intptr_t>(std::string_view(before).size());
        const auto converted = static_cast<intptr_t>(std::string_view(after).size());
        Reset(editor, before, length, 0);
        const auto middle = editor->Send(MarkerAdd, 1, 0);
        const auto last = editor->Send(MarkerAdd, 3, 0);
        const auto check = [&] {
            Require(editor->Send(MarkerLineFromHandle, middle) == 1 && editor->Send(MarkerLineFromHandle, last) == 3,
                    "number conversion keeps bookmarks on the untouched row and final empty row");
        };
        Menu(frame, "To Hexadecimal");
        Require(TestEditor::Text(editor) == after, "convert numbers across mixed line endings");
        TestEditor::RequireSelection(editor, converted, 0, "select the converted rows backwards");
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "one Undo restores all rows even for identical output");
        TestEditor::RequireSelection(editor, length, 0, "Undo restores the original range");
        check();
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == after && !editor->Send(CanRedo), "Redo restores all converted rows");
        TestEditor::RequireSelection(editor, 0, 0, "Redo collapses at the original target start");
        check();
        editor->Send(MarkerDeleteHandle, middle);
        editor->Send(MarkerDeleteHandle, last);
    }
    for (const char* command : {"To Hexadecimal", "To Decimal", "To Binary", "To Octet"}) {
        const int id = frame->GetMenuBar()->FindMenuItem("Edit", command);
        TestEditor::ResetStream(editor, "plain text", 10, 0);
        editor->Send(InsertText, 10, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        Menu(frame, command);
        Require(TestEditor::Text(editor) == "plain text" && editor->Send(GetModify) && editor->Send(CanUndo) &&
                    !editor->Send(CanRedo),
                "captured unchanged-output replacement discards pending redo and leaves save point");
        TestEditor::RequireSelection(editor, 10, 0, "unchanged replacement retains reverse selection");
        editor->Send(Undo);
        Require(!editor->Send(GetModify), "Undo unchanged replacement restores save point");

        editor->Send(SetSel, 3, 3);
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(!frame->GetMenuBar()->IsEnabled(id), "empty selection disables original command");
        Menu(frame, command);
        Require(TestEditor::Text(editor) == "plain text" && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                    editor->Send(CanRedo),
                "empty command preserves bytes, history and save point");
        TestEditor::RequireSelection(editor, 3, 3, "empty command retains caret");

        TestEditor::ResetStream(editor, "12\n34");
        editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
        editor->Send(SetRectangularSelectionAnchor, 0);
        editor->Send(SetRectangularSelectionCaret, 5);
        RectangleFeedback feedback;
        Menu(frame, command);
        Require(feedback.count == 1 && TestEditor::Text(editor) == "12\n34" && !editor->Send(GetModify) &&
                    !editor->Send(CanUndo) && editor->Send(GetRectangularSelectionAnchor) == 0 &&
                    editor->Send(GetRectangularSelectionCaret) == 5,
                "original rectangle warns and preserves bytes, endpoints and save point");
        editor->Send(SetRectangularSelectionAnchor, 1);
        editor->Send(SetRectangularSelectionCaret, 1);
        Menu(frame, command);
        Require(feedback.count == 1, "empty rectangle returns before warning");
    }
    TestEditor::ResetStream(editor, "12 a 34", 0, 2, Scintilla::EndOfLine::CrLf);
    editor->Send(AddSelection, 7, 5);
    Menu(frame, "To Hexadecimal");
    Require(TestEditor::Text(editor) == "12 a 0xc\r\n0x22" && editor->Send(GetSelections) == 1,
            "captured multiple-selection text is concatenated and replaces only main selection");
    TestEditor::RequireSelection(editor, 5, 14, "multiple-selection replacement has captured main endpoints");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "12 a 34" && !editor->Send(GetModify),
            "multiple-selection replacement is one undo action");

    TestEditor::ResetStream(editor, "12 a 34", 0, 2);
    editor->Send(SetReadOnly, 1);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    const int hex = frame->GetMenuBar()->FindMenuItem("Edit", "To Hexadecimal");
    Require(frame->GetMenuBar()->IsEnabled(hex), "original read-only selection keeps conversion available");
    Menu(frame, "To Hexadecimal");
    Require(TestEditor::Text(editor) == "12 a 34" && !editor->Send(GetModify) && !editor->Send(CanUndo),
            "read-only core preserves original bytes and save point");
    TestEditor::RequireSelection(editor, 0, 3, "read-only replacement retains captured formatted endpoint");
    editor->Send(SetReadOnly, 0);
    for (const char* suffix : {"中", "😀", "\r\n"}) {
        for (bool reverse : {true, false}) {
            Reset(editor, std::string("12") + suffix, reverse ? 2 : 0, reverse ? 0 : 2);
            editor->Send(SetReadOnly, 1);
            Menu(frame, "To Hexadecimal");
            editor->Send(SetReadOnly, 0);
            TestEditor::RequireSelection(editor, reverse ? 2 : 0, reverse ? 0 : 2,
                                         "read-only conversion does not split the next character or CRLF");
            editor->Send(Clear);
            Require(TestEditor::Text(editor) == suffix, "deleting the selection preserves all adjacent bytes");
        }
    }

    TestEditor::ResetStream(editor, "head12tail", 4, 6);
    Menu(frame, "To Hexadecimal");
    Require(TestEditor::Text(editor) == "head0xctail", "exact selection preserves adjacent bytes");
    TestEditor::RequireSelection(editor, 4, 7, "partial-selection output retains exact boundary");
    std::puts("PASS: main/multiple/empty/reverse/rectangular/read-only selections, notification and pending redo");
}
void NativeShortcuts(EditorFrame* frame) {
    auto* editor = frame->Editor();
    struct Fixture {
        char key;
        const char* output;
    };
    for (const auto& fixture :
         {Fixture{'H', "0x10 0x2 0x8 0xa"}, Fixture{'D', "16 2 8 10"}, Fixture{'B', "0b10000 0b10 0b1000 0b1010"}}) {
        TestEditor::ResetStream(editor, "0x10 0b10 0O10 10", 0, 17);
        NativeKeys::Shortcut(frame, fixture.key, true, true);
        Require(TestEditor::Text(editor) == fixture.output, "original native Ctrl+Alt shortcut converts text");
    }
    const int octal = frame->GetMenuBar()->FindMenuItem("Edit", "To Octet");
    Require(!frame->GetMenuBar()->FindItem(octal)->GetItemLabel().Contains('\t'),
            "original To Octet has no accelerator");
    std::puts("PASS: native Ctrl+Alt+H/D/B and original shortcut-free To Octet availability");
}
void SavedBytes(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const auto directory = TestFiles::TemporaryDirectory() / std::filesystem::path(u8"wxnotepad-number-radix-中文");
    std::filesystem::create_directory(directory);
    const std::array<TestFiles::EncodedFixture, 3> fixtures = {{
        {"utf8", FileEncoding::Utf8, "\x{ef}\x{bb}\x{bf}中12\r\n", "\x{ef}\x{bb}\x{bf}中0xc\r\n"},
        {"gbk", FileEncoding::Gbk,
         "\x{d6}\x{d0}"
         "12\r\n",
         "\x{d6}\x{d0}"
         "0xc\r\n"},
        {"utf16", FileEncoding::Utf16Le,
         std::string("\x{ff}\x{fe}\x{2d}\x{4e}"
                     "1\0"
                     "2\0\r\0\n\0",
                     12),
         std::string("\x{ff}\x{fe}\x{2d}\x{4e}"
                     "0\0x\0c\0\r\0\n\0",
                     14)},
    }};
    for (const auto& fixture : fixtures) {
        using enum Scintilla::Message;
        const auto path = directory / (std::string(fixture.name) + ".txt");
        TestFiles::WriteBytes(path, fixture.before);
        editor->Send(SetSavePoint);
        Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened,
                "open encoded fixture through application");
        const auto eol = editor->Send(GetEOLMode);
        editor->Send(SelectAll);
        Menu(frame, "To Hexadecimal");
        Require(frame->DocumentEncoding() == fixture.encoding && editor->Send(GetEOLMode) == eol,
                "conversion preserves encoding and EOL metadata");
        TestFiles::RequireSavedUndoRedo(frame, path, fixture,
                                        {"independent UTF-8 BOM, GBK and UTF-16LE BOM disk bytes match",
                                         "Undo and Save restore independent original disk bytes",
                                         "Redo and Save restore independent converted disk bytes"});
    }
#ifdef __WXMSW__
    {
        using enum Scintilla::Message;
        const auto path = directory / "native-trails.txt";
        EditorControl control(frame);
        DocumentSession document(control);
        TestFiles::WriteBytes(path, "seed");
        const EncodingChoice gbk(FileEncoding::Gbk, false, true);
        Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path), gbk}).status == OpenStatus::Opened,
                "open a native GBK document for numeric conversion");
        EditorCoreObservation::SetNativeText(control, "12\x81Z", {{2, 4}});
        control.Send(SetSel, 2, 0);
        control.Send(SetReadOnly, 1);
        Require(control.ConvertNumberRadix(16), "attempt read-only conversion beside a GBK character");
        control.Send(SetReadOnly, 0);
        TestEditor::RequireSelection(&control, 2, 0, "read-only conversion keeps the GBK pair together");
        control.Send(Clear);
        Require(TestEditor::Text(&control) == "\x81Z" && *control.RawNativeBytes() == NativeByteRanges{{0, 2}},
                "deleting the selection preserves the adjacent GBK character and its byte range");
        // The first three bytes of the two GBK pairs also encode a single UTF-8 character.
        EditorCoreObservation::SetNativeText(control, "1\xe4\xb8\xadZ", {{1, 5}});
        control.Send(SetSel, 0, 1);
        control.Send(SetReadOnly, 1);
        Require(control.ConvertNumberRadix(16), "attempt read-only conversion beside two GBK characters");
        control.Send(SetReadOnly, 0);
        TestEditor::RequireSelection(&control, 0, 3, "a valid boundary between GBK pairs stays selectable");
        NativeTextCopy source{"\x81Z15 \x81_16 id17", {{0, 1}, {5, 6}}};
        control.PrepareHexReplacement(source);
        Require(source.raw == NativeByteRanges{{0, 2}, {5, 7}}, "GBK lead bytes consume their ASCII trails");
        EditorCoreObservation::SetNativeText(control, source.bytes, source.raw);
        control.Send(EmptyUndoBuffer);
        control.Send(SetSavePoint);
        control.Send(SelectAll);
        const std::string expected = "\x81Z0xf \x81_0x10 id17";
        Require(control.ConvertNumberRadix(16) && TestEditor::Text(&control) == expected &&
                    *control.RawNativeBytes() == NativeByteRanges{{0, 2}, {6, 8}},
                "GBK letter and underscore trails do not hide adjacent numbers");
        control.Send(Undo);
        Require(TestEditor::Text(&control) == source.bytes && *control.RawNativeBytes() == source.raw &&
                    !control.Send(GetModify),
                "Undo restores numbers and their native neighbors");
        control.Send(Redo);
        Require(document.Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == expected,
                "Redo and Save retain GBK bytes alongside converted numbers");
        // Removing just the lead bytes makes the remaining ASCII part of
        // an identifier or a numeric prefix again, even though it stays marked.
        NativeTextCopy joined{"\x81Z15 \x81_16 0\x81xFF \x81Z15", {{0, 1}, {5, 6}, {11, 12}, {16, 17}}};
        control.PrepareHexReplacement(joined);
        EditorCoreObservation::SetNativeText(control, joined.bytes, joined.raw);
        for (const auto lead : {11, 5, 0})
            control.Send(DeleteRange, lead, 1);
        const std::string standalone = "Z15 _16 0xFF \x81Z15";
        const auto remaining = control.RawNativeBytes();
        Require(TestEditor::Text(&control) == standalone &&
                    *remaining == NativeByteRanges{{0, 1}, {4, 5}, {9, 10}, {13, 15}},
                "retain three standalone ASCII bytes and one complete native character");
        control.Send(EmptyUndoBuffer);
        control.Send(SetSavePoint);
        control.Send(SelectAll);
        const std::string binary = "Z15 _16 0b11111111 \x81Z0b1111";
        Require(control.ConvertNumberRadix(2), "convert after deleting native leads");
        Require(TestEditor::Text(&control) == binary && *control.RawNativeBytes() == NativeByteRanges{{19, 21}},
                "respect restored identifiers and hexadecimal syntax while preserving the remaining GBK pair");
        control.Send(Undo);
        Require(TestEditor::Text(&control) == standalone && *control.RawNativeBytes() == *remaining &&
                    !control.Send(GetModify),
                "Undo restores the remaining marked bytes");
        control.Send(Redo);
        Require(document.Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == binary,
                "save converted numbers without changing the intact native character");
        EditorCoreObservation::SetNativeText(control, "\x81Z15", {{0, 2}});
        control.Send(SetSel, 4, 1);
        Require(control.ConvertNumberRadix(16) && TestEditor::Text(&control) == "\x81Z0xf" &&
                    *control.RawNativeBytes() == NativeByteRanges{{0, 2}},
                "a selection starting on a native trail keeps the original character intact");
    }
    TestFiles::CheckNativeTransform(frame, directory / "native.txt", "255 \xc2\x81", "0xff \xc2\x81",
                                    [](EditorControl& editor) {
                                        editor.Send(Message::SelectAll);
                                        editor.ConvertNumberRadix(16);
                                    });
    TestFiles::CheckNativeTransform(frame, directory / "multiple.txt", "255 \xc2\x81", "255 0xff\n\xc2\x81",
                                    [](EditorControl& editor) {
                                        editor.Send(Message::SetSel, 0, 3);
                                        editor.Send(Message::AddSelection, 6, 4);
                                        editor.ConvertNumberRadix(16);
                                    });
#endif
    std::filesystem::remove_all(directory);
    std::puts("PASS: encoded disk bytes, BOM/EOL metadata and saved Undo/Redo");
}
class NumberRadixApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        settings_->values.warnLineEndings = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "private compositor must present the owned editor before native scenarios");
                auto* editor = frame->Editor();
                TestEditor::ResetStream(editor, "0 255 256", 0, 9);
                Menu(frame, "To Hexadecimal");
                Require(TestEditor::Text(editor) == "0 0xff 0x100", "hexadecimal matches original runtime fixture");
                std::puts("PASS: native hexadecimal command matches original runtime fixture");
                TestEditor::ResetStream(editor, "aé|15", 1, 2, Scintilla::EndOfLine::Lf);
                editor->Send(Message::AddSelection, 6, 4);
                Require(editor->ConvertNumberRadix(16) && TestEditor::Text(editor) == "aé|é\n0xf",
                        "radix conversion gathers complete secondary characters and replaces only the main selection");
                editor->Send(Message::Undo);
                Require(TestEditor::Text(editor) == "aé|15" && !editor->Send(Message::CanUndo),
                        "one Undo restores the main selection bytes");
                Fixtures(frame);
                SelectionAndHistory(frame);
                NativeShortcuts(frame);
                SavedBytes(frame);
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
wxIMPLEMENT_APP(NumberRadixApp);
