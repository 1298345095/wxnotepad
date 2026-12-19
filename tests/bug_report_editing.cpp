#include "app/editor_frame.h"
#include "diagnostics/print.h"
#include "editor/editor_control.h"
#include "editor/platform/custom_case.h"
#include "editor_test_helpers.h"
#include "encoded_file_helpers.h"
#include "file_helpers.h"
#include "native_key_helpers.h"
#include "native_fixture.h"
#include "settings/settings_store.h"
#include "settings/style_profile_io.h"
#include <SciLexer.h>
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/wx.h>
#include <memory>
#include <optional>
#include <chrono>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#ifdef __WXMSW__
#include <richedit.h>
#endif

namespace {
using enum Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw NativeFixture::Failure(message);
}
std::string RichText(EditorControl& editor, std::optional<unsigned> nativeCodePage = std::nullopt) {
    editor.CopyAsRtf(nativeCodePage);
    wxTheClipboard->UsePrimarySelection(false);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    do {
        {
            wxClipboardLocker lock;
            if (!!lock) {
#ifdef __WXMSW__
                wxCustomDataObject data(wxDataFormat("Rich Text Format"));
#else
                wxCustomDataObject data(wxDataFormat("text/rtf"));
#endif
                if (wxTheClipboard->GetData(data) && data.GetSize())
                    return std::string(static_cast<const char*>(data.GetData()), data.GetSize());
            }
        }
        wxYield();
        wxMilliSleep(10);
    } while (std::chrono::steady_clock::now() < deadline);
    throw NativeFixture::Failure("read actual native RTF bytes");
}
void InvalidCase(EditorFrame& frame) {
    auto* editor = frame.Editor();
    TestEditor::ResetStream(editor, "QUJD/2RlZg==", 0, 12);
    Require(editor->ConvertBase64(Base64Conversion::Decode), "decode the actual Base64 selection");
    const std::string original("ABC\x{ff}"
                               "def",
                               7);
    Require(TestEditor::Text(editor) == original, "Base64 produces the exact invalid UTF-8 bytes");
    const auto path = TestFiles::TemporaryDirectory("invalid-case.txt");
    Require(frame.SaveAs(TestFiles::Filename(path)).status == SaveStatus::Saved && TestFiles::Bytes(path) == original,
            "save the byte-preserving baseline through the actual document");
    editor->Send(EmptyUndoBuffer);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
    editor->Send(SetSel, 7, 0);
    editor->Send(CustomCaseMapping, CustomCaseCommand::Invert);
    Require(TestEditor::Text(editor) == original && editor->Send(GetAnchor) == 7 && editor->Send(GetCurrentPos) == 0 &&
                !editor->Send(GetModify) && !editor->Send(CanUndo) && editor->Send(CanRedo),
            "invalid UTF-8 Invert retains bytes, reversed selection, save point and pending Redo");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == original + "!", "Redo remains usable after rejected invalid-text mapping");
    editor->Send(Undo);
    Require(frame.Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == original,
            "saving after rejected mapping retains every original byte");
}
void RtfText(EditorControl& editor) {
    using namespace std::string_view_literals;
    editor.Send(SetLexer, SCLEX_CONTAINER);
    editor.Send(StyleClearAll);
    bool correct = true;
    for (const auto& [bytes, expected] : {
             std::pair{"a\0tail"sv, R"(a\u0?tail)"sv},
             std::pair{"b\x{ff}tail"sv, R"(b\u-3?tail)"sv},
             std::pair{"c\x{e2}\x{82}tail"sv, R"(c\u-3?tail)"sv},
             std::pair{"d😀tail"sv, R"(d\u-10179?\u-8704?tail)"sv},
         }) {
        TestEditor::ResetStream(&editor, "");
        editor.Send(AddText, bytes.size(), reinterpret_cast<intptr_t>(bytes.data()));
        editor.Send(SetSel, bytes.size(), 0);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        const auto rtf = RichText(editor);
        if (!rtf.contains(expected)) {
            DiagnosticPrint::Print(stderr, "RTF did not preserve <{}> in the selected text\n", expected);
            correct = false;
        }
        Require(TestEditor::Text(&editor) == bytes && editor.Send(GetCurrentPos) == 0 &&
                    editor.Send(GetAnchor) == static_cast<intptr_t>(bytes.size()) && !editor.Send(CanUndo) &&
                    !editor.Send(GetModify),
                "RTF serialization leaves the selected source bytes unchanged");
    }
    TestEditor::ResetStream(&editor, "😀tail", 8, 1);
    const auto clipped = RichText(editor);
    Require(clipped.contains(R"(\u-3?tail\par)") && !clipped.contains(R"(\u-3?\u-3?)"),
            "RTF emits one replacement for a clipped prefix, independent of its remaining byte count");
    TestEditor::ResetStream(&editor, "e😀tail", 0, 3);
    Require(editor.Send(GetSelectionEnd) == 3, "the selected byte range ends inside the emoji");
    const auto partial = RichText(editor);
    Require(partial.contains(R"(e\u-3?\par)") && !partial.contains(R"(\u-10179?)"),
            "RTF does not decode a character using bytes beyond the selected range");
    TestEditor::ResetStream(&editor, "before\nselected\nafter", 15, 7);
    editor.Send(AddSelection, 0, 0);
    Require(RichText(editor) == partial, "an empty main caret beside selected text must not export the entire file");
    TestEditor::ResetStream(&editor, "before\n\nafter", 7, 7);
    editor.SelectLines();
    Require(RichText(editor) == partial, "an empty line selection leaves the previous RTF clipboard intact");
    TestEditor::RequireThinRectangleUnchanged(
        &editor, [&] { Require(RichText(editor) == partial, "RTF copy skips the text between empty column carets"); },
        "copying a cleared column leaves the editor unchanged");
    Require(correct, "RTF uses complete UTF-16 units and carries text past embedded NULs");
}

#ifdef __WXMSW__
void PasteRtf(wxTextCtrl& rich) {
    const auto hwnd = static_cast<HWND>(rich.GetHandle());
    const auto format = ::RegisterClipboardFormatW(L"Rich Text Format");
    Require(::SendMessageW(hwnd, EM_CANPASTE, format, 0), "native RichEdit accepts the RTF format");
    ::SendMessageW(hwnd, EM_PASTESPECIAL, format, 0);
}
void RtfNativeEdges(EditorFrame& frame) {
    TestFiles::OpenEmptyAnsi(&frame, TestFiles::TemporaryDirectory("rtf-edges.txt"), FileEncoding::Gbk);
    auto& editor = *frame.Editor();
    constexpr unsigned gbk = 936;
    const std::string text = "A\xd6\xd0"
                             "B\x81\\C";
    const NativeByteRanges raw{{1, 3}, {4, 6}};
    editor.Send(TargetWholeDocument);
    editor.ReplaceTargetWithNativeBytes(text, raw);
    editor.Send(SetLexer, SCLEX_CONTAINER);
    editor.Send(StyleClearAll);
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSavePoint);
    const auto check = [&](intptr_t anchor, intptr_t caret, std::string_view expected) {
        editor.Send(SetSel, anchor, caret);
        Require(RichText(editor, gbk).contains(expected), "clipped GBK characters cannot absorb text or RTF controls");
        TestEditor::RequireSelection(&editor, anchor, caret, "RTF retains the clipped byte range");
        Require(TestEditor::Text(&editor) == text && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                    !editor.Send(GetModify),
                "exporting a partial character leaves the original native bytes intact");
    };
    check(0, 2, R"(A\u-3?\par)");
    check(4, 2, R"(\u-3?B\par)");
    check(5, 7, R"(\u-3?C\par)");
    check(4, 6, R"(\'81\'5c\par)");
    TestEditor::ResetStream(&editor, "A中B😀C", 0, 3);
    Require(RichText(editor, gbk).contains(R"(A\u-3?\par)"),
            "a partial UTF-8 selection cannot turn into an unrelated GBK character");
    editor.Send(SetSel, 7, 2);
    Require(RichText(editor, gbk).contains(R"(\u-3?B\u-3?\par)"),
            "ANSI export keeps text between two clipped Unicode characters");
    TestEditor::RequireSelection(&editor, 7, 2, "ANSI export leaves split selection endpoints unchanged");
    editor.Send(SetSel, 6, 8);
    Require(RichText(editor, gbk).contains(R"(\u-3?\par)"),
            "a range inside one Unicode character emits a single replacement");
}
#endif

void RtfEscaping(EditorControl& editor) {
    TestEditor::ResetStream(&editor, "text", 0, 4);
    editor.Send(SetLexer, SCLEX_CONTAINER);
    editor.Send(StyleSetFont, std::to_underlying(Scintilla::StylesCommon::Default),
                reinterpret_cast<intptr_t>(R"(Test{Family}\Face)"));
    editor.Send(StyleClearAll);
    bool correct = RichText(editor).contains(R"(Test\{Family\}\\Face;)");
    if (!correct) DiagnosticPrint::Print(stderr, "RTF font contains unescaped controls\n");
    const auto fontTable = [&](const char* face) {
        editor.Send(StyleSetFont, std::to_underlying(Scintilla::StylesCommon::Default),
                    reinterpret_cast<intptr_t>(face));
        editor.Send(StyleClearAll);
        constexpr unsigned westernAnsi = 1252;
        return RichText(editor, westernAnsi);
    };
    const auto longFace = fontTable("Noto Sans Mono CJK SC ExtraLight");
    const auto unicodeFace = fontTable("中文 Mono");
    Require(longFace.contains("Noto Sans Mono CJK SC ExtraLight;"), "long font families survive RTF export");
    Require(unicodeFace.contains(R"(\u20013?\u25991? Mono;)"),
            "font families outside the document code page survive RTF export");
    Require(fontTable("A;😀B").contains(R"(A\u59?\u-10179?\u-8704?B;)"),
            "a semicolon inside a font name cannot end the entry before a supplementary character");
#ifdef __WXMSW__
    editor.Send(StyleSetFont, std::to_underlying(Scintilla::StylesCommon::Default),
                reinterpret_cast<intptr_t>("Consolas"));
    editor.Send(StyleClearAll);
    editor.Send(SetTabWidth, 4);
    editor.Send(SetUseTabs, 0);
    // Second bytes of 表, 府 and 扶 are respectively a backslash,
    // opening brace and closing brace in Shift-JIS.
    constexpr unsigned shiftJis = 932;
    constexpr unsigned gb18030 = 54936;
    struct Sample {
        unsigned page;
        const char* input;
        const char* expected;
    };
    for (const auto& [page, input, expected] : {
             Sample{shiftJis, "A表B", "A表B"},
             Sample{shiftJis, "A府扶B", "A府扶B"},
             Sample{shiftJis, "A日\tB", "A日  B"},
             Sample{shiftJis, "A表\tB", "A表  B"},
             Sample{gb18030, "A乗\tB😀\tC", "A乗  B😀  C"},
         }) {
        TestEditor::ResetStream(&editor, input);
        editor.Send(SelectAll);
        const auto rtf = RichText(editor, page);
        Require(rtf.contains("\\ansicpg" + std::to_string(page)), "RTF names the document code page");
        wxTextCtrl rich(editor.GetParent(), wxID_ANY, {}, wxDefaultPosition, wxDefaultSize,
                        wxTE_MULTILINE | wxTE_RICH2);
        PasteRtf(rich);
        auto actual = rich.GetValue().utf8_string();
        if (actual.ends_with('\n')) actual.pop_back();
        if (actual != expected) {
            DiagnosticPrint::Print(stderr, "RTF pasted <{}> instead of <{}>\n", actual, expected);
            correct = false;
        }
    }
#endif
    Require(correct, "RTF escapes font controls and preserves DBCS characters and tab stops");
}

void RtfCharsets(EditorControl& editor) {
    TestEditor::ResetStream(&editor, "A表B");
    editor.Send(SelectAll);
    editor.Send(SetLexer, SCLEX_CONTAINER);
    constexpr auto base = std::to_underlying(Scintilla::StylesCommon::Default);
    editor.Send(StyleSetFont, base, reinterpret_cast<intptr_t>("Consolas"));
    editor.Send(StyleSetCharacterSet, base, std::to_underlying(Scintilla::CharacterSet::Russian));
    editor.Send(StyleClearAll);
    editor.Send(StyleSetCharacterSet, 1, std::to_underlying(Scintilla::CharacterSet::ShiftJis));
    editor.Send(StartStyling, 0);
    editor.Send(SetStyling, 1, 0);
    editor.Send(SetStyling, 3, 1);
    editor.Send(SetStyling, 1, 0);
    constexpr unsigned shiftJis = 932;
    const auto rtf = RichText(editor, shiftJis);
#ifdef __WXMSW__
    const auto pastedText = [&] {
        wxTextCtrl rich(editor.GetParent(), wxID_ANY, {}, wxDefaultPosition, wxDefaultSize,
                        wxTE_MULTILINE | wxTE_RICH2);
        PasteRtf(rich);
        auto actual = rich.GetValue().utf8_string();
        if (actual.ends_with('\n')) actual.pop_back();
        return actual;
    };
    Require(rtf.contains(R"(\'95\'5c)") && pastedText() == "A表B",
            "a matching character set retains the native Shift-JIS pair and pastes its text");
#endif
    Require(rtf.contains(R"(\fcharset204 Consolas;)") && rtf.contains(R"(\fcharset128 Consolas;)"),
            "RTF represents both character sets of a shared font family");
    for (const auto styledBytes : {1U, 2U}) {
        editor.Send(StartStyling, 1);
        editor.Send(SetStyling, styledBytes, 1);
        editor.Send(SetStyling, 3 - styledBytes, 0);
        Require(editor.Send(GetStyleIndexAt, 1) == 1 && editor.Send(GetStyleIndexAt, 3) == 0,
                "the style changes inside the three UTF-8 bytes of the same character");
        Require(RichText(editor, shiftJis) == rtf,
                "a style change on a continuation byte preserves the first byte's font and the complete character");
    }
#ifdef __WXMSW__
    constexpr unsigned westernAnsi = 1252;
    constexpr unsigned gb18030 = 54936;
    for (const auto& [page, text] :
         {std::pair{shiftJis, "A表B"}, std::pair{westernAnsi, "AéB"}, std::pair{gb18030, "A😀B"}}) {
        TestEditor::ResetStream(&editor, text);
        editor.Send(SelectAll);
        editor.Send(StartStyling, 0);
        editor.Send(SetStyling, editor.Send(GetLength), 0);
        Require(RichText(editor, page).contains(R"(\fcharset204 Consolas;)") && pastedText() == text,
                "a font's Russian character set cannot reinterpret the document's native bytes");
    }
#endif
}
void RtfTabs(EditorControl& editor) {
    TestEditor::ResetStream(&editor, "x\tY\tZ", 0, 5);
    editor.Send(SetTabWidth, 4);
    editor.Send(SetUseTabs, 0);
    editor.Send(StyleClearAll);
    Require(RichText(editor).contains("x   Y   Z"),
            "successive expanded tabs advance to the correct four-column stops");
    Require(TestEditor::Text(&editor) == "x\tY\tZ" && !editor.Send(GetModify) && !editor.Send(CanUndo),
            "RTF export retains document text and history");
    struct Fixture {
        const char* prefix;
        const char* expected;
    };
    for (const auto& [prefix, expected] :
         {Fixture{"ab", "A B   C"}, Fixture{"line\r\nxy", "A B   C"}, Fixture{"\tx", "A  B   C"},
          Fixture{"中", "A  B   C"}, Fixture{"😀", "A  B   C"}}) {
        const auto text = std::string(prefix) + "A\tB\tC\nD\tE";
        const auto start = static_cast<intptr_t>(std::string_view(prefix).size());
        const auto end = static_cast<intptr_t>(text.size());
        TestEditor::ResetStream(&editor, text.c_str(), end, start);
        editor.Send(SetTabWidth, 4);
        editor.Send(SetUseTabs, 0);
        const auto rtf = RichText(editor);
        Require(rtf.contains(expected) && rtf.contains("D   E"),
                "partial RTF starts at the document column and resets tab stops after a newline");
        TestEditor::RequireSelection(&editor, end, start, "RTF tab expansion preserves the reverse selection");
    }
    TestEditor::ResetStream(&editor, "x😀\tZ", 2, 7);
    Require(RichText(editor).contains(R"(\u-3?  Z)"), "a clipped leading character advances only one column");
}
void RtfBackground(EditorControl& editor) {
    TestEditor::ResetStream(&editor, "a\nbb\nc", 0, 6);
    editor.Send(SetLexer, SCLEX_CONTAINER);
    editor.Send(StyleClearAll);
    editor.Send(StyleSetBack, 1, 0x0000ff);
    editor.Send(StyleSetEOLFilled, 1, 1);
    editor.Send(StartStyling, 0);
    editor.Send(SetStyling, 2, 1);
    editor.Send(SetStyling, 4, 0);
    Require(editor.Send(GetStyleIndexAt, 1) == 1 && editor.Send(StyleGetEOLFilled, 1),
            "the first real newline has the explicit EOL-filled red style");
    const auto rtf = RichText(editor);
    const auto red = rtf.find("\\pard\\box\\cbpat3");
    const auto white = rtf.find("\\pard\\box\\cbpat2", red);
    Require(red != std::string::npos && white != std::string::npos && red < white,
            "RTF uses the newline's style for the first paragraph and restores the next background");
    Require(TestEditor::Text(&editor) == "a\nbb\nc" && !editor.Send(GetModify) && !editor.Send(CanUndo),
            "paragraph styling export retains source bytes and history");
    for (const auto* prefix : {"a", "a\nb", "a\r\nb", "a\rb"}) {
        const auto bytes = std::string(prefix) + "x";
        const auto exportPrefix = [&](const std::string& document) {
            TestEditor::ResetStream(&editor, document.c_str(), 0, static_cast<intptr_t>(bytes.size()));
            editor.Send(StartStyling, 0);
            editor.Send(SetStyling, bytes.size() - 1, 0);
            editor.Send(SetStyling, 1, 1);
            return RichText(editor);
        };
        const auto partial = exportPrefix(bytes + "tail");
        Require(partial.contains(R"(\highlight3 x)"), "the last selected character has its own highlight");
        Require(exportPrefix(bytes) == partial,
                "an unterminated final character cannot set the entire paragraph background at EOF");
    }
    TestEditor::ResetStream(&editor, "a\r\ntail", 0, 2);
    editor.Send(StartStyling, 0);
    editor.Send(SetStyling, 2, 1);
    editor.Send(SetStyling, 1, 0);
    Require(RichText(editor).contains(R"(\pard\box\cbpat3)"),
            "a selected CR sets the paragraph background even when its LF is outside the range");
    TestEditor::ResetStream(&editor, "a\nb\n", 0, 4);
    editor.Send(StyleSetBack, 2, 0x00ff00);
    editor.Send(StyleSetEOLFilled, 2, 0);
    editor.Send(StartStyling, 0);
    editor.Send(SetStyling, 2, 2);
    editor.Send(SetStyling, 2, 1);
    const auto mixed = RichText(editor);
    Require(mixed.contains(R"(\highlight4 a\par)") && mixed.contains(R"(\cbpat3\highlight0)"),
            "the new filled paragraph clears the previous character highlight");
#ifdef __WXMSW__
    wxTextCtrl rich(editor.GetParent(), wxID_ANY, {}, wxDefaultPosition, wxDefaultSize, wxTE_MULTILINE | wxTE_RICH2);
    PasteRtf(rich);
    wxTextAttr firstStyle, secondStyle;
    Require(rich.GetStyle(0, firstStyle) && rich.GetStyle(2, secondStyle), "read native pasted styles");
    Require(firstStyle.GetBackgroundColour() == *wxGREEN && secondStyle.GetBackgroundColour() != *wxGREEN,
            "highlight does not bleed into a new paragraph");
#endif
    for (const auto* eol : {"\n", "\r\n", "\r"}) {
        for (const bool terminated : {false, true}) {
            const std::string first = std::string("a") + eol;
            const std::string text = first + "bb" + (terminated ? eol : "");
            TestEditor::ResetStream(&editor, text.c_str(), 0, static_cast<intptr_t>(text.size()));
            editor.Send(StartStyling, 0);
            editor.Send(SetStyling, first.size(), 1);
            editor.Send(SetStyling, text.size() - first.size(), 0);
            const auto actual = RichText(editor);
            const auto filled = actual.find("\\pard\\box\\cbpat3");
            const auto normal = actual.find("\\pard\\box\\cbpat2", filled);
            Require(filled != std::string::npos && normal != std::string::npos && filled < normal,
                    "each newline form fills its real paragraph and resets the final full or partial line");
        }
    }
}
void CustomColours() {
    const auto path = TestFiles::TemporaryDirectory("spaced-colours.ini");
    TestFiles::WriteBytes(
        path, "[Custom Colors]\n01= \t#112233 \t\n02=#445566\n03=#12AB34 ; note\n04=#80123456\n05=#-80000001\n");
    FontSettings fonts;
    SyntaxExtensions extensions;
    Require(StyleProfileIO::Import(TestFiles::Filename(path), fonts, extensions), "import the real style profile");
    Require(fonts.customColours[0] == 0x112233 && fonts.customColours[1] == 0x445566,
            "custom colours accept surrounding whitespace without changing adjacent values");
    const auto loaded = StyleProfileIO::Load(TestFiles::Filename(path), StyleTheme::Default, fonts);
    Require(loaded.customColours[0] == 0x112233 && loaded.customColours[1] == 0x445566,
            "theme loading and explicit import use the same whitespace-tolerant colour parser");
    Require(fonts.customColours[2] == 0x12ab34 && fonts.customColours[3] == 0xffffff && fonts.customColours[4] == 0 &&
                fonts.customColours == loaded.customColours,
            "palette entries accept the original signed hex prefix on import and theme load");
}
class EditingBugFixture {
public:
    bool Start() {
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(TestFiles::TemporaryDirectory("editing.ini")));
        settings_->values.warnLineEndings = false;
        auto* frame = std::make_unique<EditorFrame>(settings_.get()).release();
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) { Execute(*frame, presented); });
        return true;
    }
    int Run() {
        wxTheApp->OnRun();
        return result_;
    }

private:
    void Execute(EditorFrame& frame, bool presented) noexcept {
        try {
            Require(presented, "the owned editor is natively presented");
            if (const auto mode = wxTheApp->argc > 1 ? wxString(wxTheApp->argv[1]).utf8_string() : std::string("case");
                mode == "case")
                InvalidCase(frame);
            else if (mode == "rtf-text") {
                RtfText(*frame.Editor());
                RtfEscaping(*frame.Editor());
                RtfCharsets(*frame.Editor());
#ifdef __WXMSW__
                RtfNativeEdges(frame);
#endif
            } else if (mode == "rtf-tabs")
                RtfTabs(*frame.Editor());
            else if (mode == "rtf-background")
                RtfBackground(*frame.Editor());
            else if (mode == "colours")
                CustomColours();
            else
                throw NativeFixture::Failure("unknown editing regression");
            result_ = 0;
        } catch (const std::exception& error) {
            DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
        }
        frame.Destroy();
        wxTheApp->ExitMainLoop();
    }
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 1;
};
} // namespace
WXNOTEPAD_NATIVE_FIXTURE(EditingBugFixture);
