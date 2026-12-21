#include "diagnostics/print.h"
#include "native_key_helpers.h"
#include <print>
#include <array>
#include "settings/settings_store.h"
#include "encoded_file_helpers.h"
#include "native_transform_helpers.h"
#include <fstream>
#include <utility>
#include <sstream>
#include <string_view>

namespace {
using Scintilla::Message;
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void Menu(EditorFrame* frame, const char* label) {
    const int id = frame->GetMenuBar()->FindMenuItem("Tools", label);
    Require(id != wxNOT_FOUND, "native Web Tools menu exposes original URL command");
    NativeSearch::Command(frame, id);
}
void Encoding(EditorFrame* frame) {
    auto* editor = frame->Editor();
    TestEditor::ResetStream(editor, "A中文 😀B", 1, 12);
    Menu(frame, "URL Encode");
    Require(TestEditor::Text(editor) == "A%E4%B8%AD%E6%96%87%20%F0%9F%98%80B",
            "URL Encode uses original UTF-8 escapes");
    for (const auto command : {UrlConversion::Encode, UrlConversion::ComponentEncode, UrlConversion::Decode}) {
        const bool decode = command == UrlConversion::Decode;
        const auto input = decode ? "x%20中y" : "x 中y";
        TestEditor::ResetStream(editor, input, decode ? 5 : 3, 1);
        Require(editor->ConvertUrl(command) && TestEditor::Text(editor) == (decode ? "x 中y" : "x%E4%B8%ADy"),
                "URL conversion completes a split UTF-8 letter before trimming or decoding");
        TestEditor::RequireSelection(editor, decode ? 5 : 10, 1, "URL conversion selects the full reversed output");
        editor->Send(Message::Undo);
        Require(TestEditor::Text(editor) == input && !editor->Send(Message::CanUndo), "Undo restores the whole URL");
    }
    TestEditor::ResetStream(editor, "xéyZ", 4, 5);
    editor->Send(Message::AddSelection, 2, 2);
    Require(editor->ConvertUrl(UrlConversion::Encode) && TestEditor::Text(editor) == "xéZyZ",
            "URL input from another selection inserts after the letter containing the main caret");
    TestEditor::RequireSelection(editor, 3, 4, "URL insertion selects only the inserted text");
}
std::string Unhex(std::string_view text) {
    Require(text.size() % 2 == 0, "captured URL bytes contain complete hex pairs");
    std::string result;
    for (size_t index = 0; index < text.size(); index += 2) {
        const auto digit = [](char ch) {
            if (ch >= '0' && ch <= '9') return ch - '0';
            if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
            return -1;
        };
        const int high = digit(text[index]), low = digit(text[index + 1]);
        Require(high >= 0 && low >= 0, "captured URL bytes contain literal hex digits");
        result += static_cast<char>(high * 16 + low);
    }
    return result;
}
void PathEncoding(EditorFrame* frame) {
    // Additional UrlEscapeW(URL_ESCAPE_AS_UTF8) results checked on Windows.
    const auto check = [frame](const std::string& input, const std::string& expected) {
        auto* editor = frame->Editor();
        TestEditor::ResetStream(editor, input.c_str(), input.size(), 0);
        const auto actual = editor->UrlEncodedSelection();
        if (actual != expected)
            throw std::runtime_error("URL path " + input + " encoded as " + actual + ", expected " + expected);
        Menu(frame, "URL Encode");
        Require(TestEditor::Text(editor) == expected, "URL Encode uses Windows path and authority rules");
        TestEditor::RequireSelection(editor, expected.size(), 0, "normalized URL keeps its reversed selection");
        editor->Send(Message::Undo);
        Require(TestEditor::Text(editor) == input && !editor->Send(Message::GetModify),
                "Undo restores the original URL");
    };
    check(R"(/\foo bar/a b)", "/foo%20bar/a%20b");
    check(R"(foo:/\/host name/path x)", "foo://host%20name/path%20x");
    check(R"(foo:/foo/\a b)", "foo:/foo/%5Ca%20b");
    check(R"(https:/\foo bar/a b)", "https://foo bar/a%20b");
    check(R"(SNEWS://n.example\group name\article?a b)", "snews://n.example/group%20name/article?a b");
    check(R"(snews:a\b/c?d e#f g)", "snews:a%2Fb%2Fc?d e#f g");
    check(R"(SEARCH://a b\c d/e#x?y)", "search://a b/c%20d/e?y#x");
    check(R"(search-ms:a\b/c?x y#z)", "search-ms:a%2Fb%2Fc?x y#z");
    check(R"(KnownFolder://a b\c d/e#x?y)", "knownfolder:%2F%2Fa%20b%5Cc%20d%2Fe%23x%3Fy");
    check(R"(mk:\a b\c)", "mk:/a%20b%5Cc");
    check("mk://help topic", "mk://help%20topic");
    check("mk:abc/def?x y#1", "mk:abc/def?x y#1");
    check(R"(MK:@MSITStore:C:\a b.chm::/a b)", R"(mk:@MSITStore:C:\a b.chm::/a%20b)");
    check("mk:@a b", "mk:@a b");
    check("file:C:/a b", "file:///C:/a%20b");
    check("file:/tmp/a b", "file:///tmp/a%20b");
    check("FILE://Z|/a b", "file:///Z%7C/a%20b");
    check("file://1:/a b", "file://1:/a%20b");
    check("file:1|/a b", "file:///1%7C/a%20b");
    check("file://中|/a b", "file:///%E4%B8%AD%7C/a%20b");
    check("file://😀|/a b", "file://😀|/a%20b");
    check("file://///中|/a b", "file://中|/a%20b");
    check("file://é:/a b", "file:///%C3%A9:/a%20b");
    check("file://×:/a b", "file://×:/a%20b");
    check("file://中:/a b", "file://中:/a%20b");
    check("file://LOCALHOST/a b", "file:///a%20b");
    check("file://localhost", "file:///");
    check("file:///localhost/a b", "file:///localhost/a%20b");
    check("file:////server/share a", "file://server/share%20a");
    check("file://///server/share a", "file://server/share%20a");
    check("file://host name/a b", "file://host name/a%20b");
    check("file:relative/a b", "file:relative/a%20b");
    check("file://localhost///a b", "file:////a%20b");
    check("file:///tmp/A.TXT#1?x y", "file:///tmp/A.TXT%231?x y");
    check("file:#foo bar", "file:%23foo%20bar");
    check("file://abc.txt#x/doc z", "file://abc.txt#x/doc%20z");
    check("file:///tmp/a.XBAP#part one?x y", "file:///tmp/a.XBAP?x y#part one");
    check("file:///tmp/a.xhtml#x y", "file:///tmp/a.xhtml%23x%20y");
    check("file:///tmp/a.hTmL#foo bar?x y", "file:///tmp/a.hTmL?x y#foo bar");
    check("file:///tmp/a#b?x#y#z", "file:///tmp/a%23b?x#y#z");
    check("file:///tmp/a.txt#b#c.pdf#d", "file:///tmp/a.txt%23b%23c.pdf#d");
    check("file:///folder/中#文.docx#sec 2", "file:///folder/%E4%B8%AD%23%E6%96%87.docx#sec 2");
    check("file://host/share #example.html#section one?a#b", "file://host/share%20%23example.html?a#b#section one");
}
void Fixtures(EditorFrame* frame) {
    struct Fixture {
        std::string name, input, expected;
        unsigned commands;
        int anchor, caret, undoAnchor, undoCaret, redoAnchor, redoCaret;
        bool modified, canUndo, canRedo, undoModified, undoCanUndo, undoCanRedo, redoModified, redoCanUndo, redoCanRedo;
    };
    std::ifstream capture{std::filesystem::path(URL_REFERENCE_FIXTURES)};
    Require(capture.is_open(), "open independently captured URL reference fixtures");
    std::string line, countLabel;
    std::getline(capture, line); // Original revision/platform provenance.
    std::getline(capture, line); // Explicit command-bit meanings.
    std::getline(capture, line);
    unsigned capturedCaseCount = 0;
    std::istringstream count(line);
    Require(bool(count >> countLabel >> capturedCaseCount) && countLabel == "command_cases" && capturedCaseCount == 360,
            "read original URL command-case count");
    std::getline(capture, line); // Named tabular columns.
    auto* editor = frame->Editor();
    const auto requireState = [editor](bool modified, bool undo, bool redo) {
        using enum Scintilla::Message;
        Require(bool(editor->Send(GetModify)) == modified && bool(editor->Send(CanUndo)) == undo &&
                    bool(editor->Send(CanRedo)) == redo,
                "URL conversion preserves captured original modification and Undo/Redo state");
    };
    constexpr std::array<const char*, 3> labels = {{"URL Encode", "URL Component Encode", "URL Decode"}};
    unsigned commandCases = 0;
    while (std::getline(capture, line)) {
        Fixture fixture;
        std::istringstream row(line);
        Require(bool(row >> fixture.name >> fixture.input >> fixture.expected >> fixture.commands >> fixture.anchor >>
                     fixture.caret >> fixture.undoAnchor >> fixture.undoCaret >> fixture.redoAnchor >>
                     fixture.redoCaret >> fixture.modified >> fixture.canUndo >> fixture.canRedo >>
                     fixture.undoModified >> fixture.undoCanUndo >> fixture.undoCanRedo >> fixture.redoModified >>
                     fixture.redoCanUndo >> fixture.redoCanRedo),
                "read literal URL fixture bytes and state");
        row >> std::ws;
        Require(row.eof() && fixture.commands > 0 && fixture.commands < 8,
                "URL fixture has exact fields and command bits");
        const auto input = Unhex(fixture.input);
        const auto expected = Unhex(fixture.expected);
        for (unsigned command = 0; command < 3; ++command) {
            if (!(fixture.commands & (1U << command))) continue;
            ++commandCases;
            TestEditor::ResetStream(editor, "", 0, 0, Scintilla::EndOfLine::CrLf);
            editor->Send(Message::AddText, input.size(), reinterpret_cast<intptr_t>(input.data()));
            editor->Send(Message::SetSel, 0, static_cast<intptr_t>(input.size()));
            editor->Send(Message::EmptyUndoBuffer);
            editor->Send(Message::SetSavePoint);
            Menu(frame, labels[command]);
            if (TestEditor::Text(editor) != expected) {
                std::println(stderr, "URL fixture {} command {}: expected {:d} bytes, got {:d}", fixture.name.c_str(),
                             labels[command], expected.size(), TestEditor::Text(editor).size());
                throw std::runtime_error("native URL command matches captured original bytes");
            }
            TestEditor::RequireSelection(editor, fixture.anchor, fixture.caret, "captured original URL endpoints");
            requireState(fixture.modified, fixture.canUndo, fixture.canRedo);
            Require(editor->Send(Message::GetEOLMode) ==
                        static_cast<intptr_t>(std::to_underlying(Scintilla::EndOfLine::CrLf)),
                    "URL conversion preserves document EOL metadata");
            editor->Send(Message::Undo);
            Require(TestEditor::Text(editor) == input, "one Undo restores every original byte");
            requireState(fixture.undoModified, fixture.undoCanUndo, fixture.undoCanRedo);
            TestEditor::RequireSelection(editor, fixture.undoAnchor, fixture.undoCaret,
                                         "captured original Undo endpoints");
            editor->Send(Message::Redo);
            Require(TestEditor::Text(editor) == expected, "one Redo restores captured original URL bytes");
            requireState(fixture.redoModified, fixture.redoCanUndo, fixture.redoCanRedo);
            TestEditor::RequireSelection(editor, fixture.redoAnchor, fixture.redoCaret,
                                         "captured original Redo endpoints");
        }
    }
    Require(capture.eof() && commandCases == capturedCaseCount, "all independently captured URL command cases ran");
    std::println("PASS: {:d} independently captured URL command cases", commandCases);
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
void Rectangles(EditorFrame* frame, const char* label) {
    auto* editor = frame->Editor();
    for (bool empty : {false, true}) {
        using enum Scintilla::Message;
        TestEditor::ResetStream(editor, "a b\nc d");
        editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
        editor->Send(SetRectangularSelectionAnchor, 1);
        editor->Send(SetRectangularSelectionCaret, empty ? 1 : 6);
        RectangleFeedback feedback;
        Menu(frame, label);
        Require(feedback.count == (empty ? 0 : 1) && TestEditor::Text(editor) == "a b\nc d" && !editor->Send(CanUndo) &&
                    editor->Send(SelectionIsRectangle),
                "URL rejects nonempty rectangles with notification after its empty-input gate");
        Require(editor->Send(GetRectangularSelectionAnchor) == 1 &&
                    editor->Send(GetRectangularSelectionCaret) == (empty ? 1 : 6),
                "rectangle notification preserves endpoints");
    }
}

void State(EditorFrame* frame) {
    auto* editor = frame->Editor();
    TestEditor::ResetStream(editor, "%41\nkeep\r\n%42", 0, 13);
    const auto bookmark = editor->Send(Message::MarkerAdd, 1, 0);
    Menu(frame, "URL Decode");
    Require(TestEditor::Text(editor) == "A\nkeep\r\nB" && editor->Send(Message::MarkerLineFromHandle, bookmark) == 1,
            "decoding escaped text preserves the bookmark on the unchanged middle line");
    editor->Send(Message::Undo);
    Require(TestEditor::Text(editor) == "%41\nkeep\r\n%42" &&
                editor->Send(Message::MarkerLineFromHandle, bookmark) == 1 && !editor->Send(Message::CanUndo),
            "one Undo restores escaped bytes and the bookmark");
    editor->Send(Message::MarkerDeleteHandle, bookmark);
    TestEditor::ResetStream(editor, "a\r%0Ax%0D\nb", 9, 2);
    Menu(frame, "URL Decode");
    Require(TestEditor::Text(editor) == "a\r\nx\r\nb", "decoded newlines join both adjacent separators");
    TestEditor::RequireSelection(editor, 4, 3, "decoded selection excludes both joined CRLFs");
    editor->Send(Message::Undo);
    TestEditor::RequireSelection(editor, 9, 2, "Undo restores the reverse encoded selection");
    editor->Send(Message::Redo);
    TestEditor::RequireSelection(editor, 4, 3, "Redo keeps the decoded selection outside the joined CRLFs");
    for (const char* label : {"URL Encode", "URL Component Encode", "URL Decode"}) {
        using enum Scintilla::Message;
        const bool decode = std::string_view(label) == "URL Decode";
        TestEditor::ResetStream(editor, "Xa bY", 4, 1);
        Menu(frame, label);
        Require(TestEditor::Text(editor) == (decode ? "Xa bY" : "Xa%20bY"),
                "reversed URL selection preserves unaffected bytes");
        TestEditor::RequireSelection(editor, decode ? 4 : 6, 1, "main selection preserves reversed direction");
        TestEditor::ResetStream(editor, "Xa bY", 3, 3);
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(!frame->GetMenuBar()->IsEnabled(frame->GetMenuBar()->FindMenuItem("Tools", label)),
                "URL menu requires nonempty selection");
        Menu(frame, label);
        Require(TestEditor::Text(editor) == "Xa bY" && !editor->Send(CanUndo),
                "empty URL invocation leaves document and history unchanged");
        TestEditor::RequireSelection(editor, 3, 3, "empty selection retains its endpoints");
        for (const char* text : {" \t", "abc"}) {
            TestEditor::ResetStream(editor, text, 0, 0);
            editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
            editor->Send(Undo);
            editor->Send(SetSel, 0, text[0] == 'a' ? 3 : 2);
            Menu(frame, label);
            const bool unchanged = !decode && text[0] == ' ';
            Require(TestEditor::Text(editor) == text && bool(editor->Send(CanRedo)) == unchanged &&
                        bool(editor->Send(CanUndo)) != unchanged && bool(editor->Send(GetModify)) != unchanged,
                    "original no-change predicate controls pending Redo, Undo and save point");
        }
        TestEditor::ResetStream(editor, "Xa bY\nZa bW", 1, 4, Scintilla::EndOfLine::CrLf);
        editor->Send(SetMultipleSelection, 1);
        editor->Send(AddSelection, 10, 7);
        Menu(frame, label);
        Require(TestEditor::Text(editor) == (decode ? "Xa bY\nZa b\r\na bW" : "Xa bY\nZa%20b%0D%0Aa%20bW") &&
                    editor->Send(GetSelections) == 1,
                "all selected ranges feed original main-only replacement with document-EOL separators");
        TestEditor::RequireSelection(editor, 7, decode ? 15 : 23, "multiple-selection original result endpoints");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "Xa bY\nZa bW" && !editor->Send(CanUndo),
                "one Undo restores main-only multiple-selection edit");
        editor->Send(SetMultipleSelection, 0);
        Rectangles(frame, label);
        TestEditor::ResetStream(editor, "Xa bY", 4, 1);
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        editor->Send(SetSel, 4, 1);
        editor->Send(SetReadOnly, 1);
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(frame->GetMenuBar()->IsEnabled(frame->GetMenuBar()->FindMenuItem("Tools", label)),
                "selected read-only text keeps original URL menu availability");
        Menu(frame, label);
        Require(TestEditor::Text(editor) == "Xa bY" && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "read-only URL invocation retains bytes and save point");
        TestEditor::RequireSelection(editor, decode ? 4 : 5, 1, "original read-only result selection clamps to buffer");
        editor->Send(SetReadOnly, 0);
        Require(editor->Send(CanRedo), "read-only invocation preserves pending Redo");
    }
}
void Shortcuts(EditorFrame* frame) {
    auto* editor = frame->Editor();
    TestEditor::ResetStream(editor, "a b", 0, 3);
    NativeKeys::Shortcut(frame, 'E', true, false, true);
    Require(TestEditor::Text(editor) == "a%20b", "native Ctrl+Shift+E performs URL Encode");
    NativeKeys::Shortcut(frame, 'R', true, false, true);
    Require(TestEditor::Text(editor) == "a b", "native Ctrl+Shift+R performs URL Decode");
    for (const auto key : {'E', 'R'}) {
        TestEditor::ResetStream(editor, "a%20b", 0, 5);
        NativeKeys::Shortcut(frame, static_cast<unsigned char>(key), true, true, true);
        Require(TestEditor::Text(editor) == "a%20b" && !editor->Send(Message::CanUndo),
                "URL shortcuts require exact modifiers");
    }
    TestEditor::ResetStream(editor, "AbC", 0, 3);
    NativeKeys::Shortcut(frame, 'U', true);
    Require(TestEditor::Text(editor) == "abc", "existing Ctrl+U remains available alongside URL shortcuts");
}
void EncodeNativeBytes(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    const auto check = [&](const std::string& input, const NativeByteRanges& raw, const std::string& expected,
                           const NativeByteRanges& after) {
        EditorCoreObservation::SetNativeText(editor, input, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSel, input.size(), 0);
        Require(editor.ConvertUrl(UrlConversion::Encode), "URL Encode accepts a native selection");
        Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == after,
                "URL Encode keeps native bytes only in literal regions");
        TestEditor::RequireSelection(&editor, expected.size(), 0, "encoded native selection remains reversed");
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == input && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
                "Undo restores untrimmed text and native ranges");
        editor.Send(Redo);
        Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == after,
                "Redo restores native ranges in encoded output");
    };
    check(" a b#é?é ", {{5, 7}}, "a%20b?é#é", {{9, 11}});
    check("http://é/é?é", {{7, 9}, {10, 12}, {13, 15}}, "http://é/%C3%A9?é", {{7, 9}, {17, 19}});
    check("file:////é/a b#é?q=\xff", {{9, 11}, {16, 18}, {21, 22}}, "file://é/a%20b%23%C3%A9?q=\xff",
          {{7, 9}, {27, 28}});
    check("mailto:x?é", {{9, 11}}, "mailto:x%3F%C3%A9", {});
    check(R"(search://é\p q)", {{9, 11}}, "search://é/p%20q", {{9, 11}});
    check(R"(search-ms://é\p q)", {{12, 14}}, "search-ms://é/p%20q", {{12, 14}});
    check("knownfolder:x?é", {{14, 16}}, "knownfolder:x%3F%C3%A9", {});
    check("mk:@é/a b", {{4, 6}}, "mk:@é/a%20b", {{4, 6}});
    check("a?\xffé", {{3, 5}}, "a?\x{ef}\x{bf}\x{bd}é", {{5, 7}});
}

void DecodeNativeBytes(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    const auto check = [&](const std::string& input, const NativeByteRanges& raw, const std::string& expected,
                           const NativeByteRanges& after) {
        EditorCoreObservation::SetNativeText(editor, input, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSel, input.size(), 0);
        Require(editor.ConvertUrl(UrlConversion::Decode), "URL Decode accepts a native selection");
        Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == after,
                "URL Decode preserves literal native spans while decoding neighboring escapes");
        TestEditor::RequireSelection(&editor, expected.size(), 0, "decoded native selection remains reversed");
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == input && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
                "one Undo restores the original escaped text and native ranges");
        editor.Send(Redo);
        Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == after,
                "Redo preserves native spans after URL Decode");
    };
    check("%41é%C3%A9é", {{3, 5}, {11, 13}}, "Aééé", {{1, 3}, {5, 7}});
    check("%20\xff%2B", {{3, 4}}, " \xff+", {{1, 2}});
    check("é", {{0, 2}}, "é", {{0, 2}});
    check("é%00", {{0, 2}}, std::string(48, '\0'), {});

    editor.Send(SetMultipleSelection, 1);
    editor.Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    EditorCoreObservation::SetNativeText(editor, "%41é|%42é", {{3, 5}, {9, 11}});
    editor.Send(SetSel, 0, 5);
    editor.Send(AddSelection, 11, 6);
    Require(editor.ConvertUrl(UrlConversion::Decode) && TestEditor::Text(&editor) == "%41é|Aé\nBé" &&
                *editor.RawNativeBytes() == NativeByteRanges{{3, 5}, {7, 9}, {11, 13}},
            "decoding gathered ranges accounts for separators and preserves the original unedited range");
}

void SavedBytes(EditorFrame* frame) {
    const auto directory = TestFiles::TemporaryDirectory("wxnotepad-url-conversion");
    std::filesystem::create_directory(directory);
    {
        EditorControl editor(frame);
        DocumentSession document(editor);
        const auto path = directory / "native.txt";
        TestFiles::WriteBytes(path, "seed");
        const EncodingChoice gbk(FileEncoding::Gbk, false, true);
        Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path), gbk}).status == OpenStatus::Opened,
                "open a native GBK document for URL decoding");
        EditorCoreObservation::SetNativeText(editor, "é%20%C3%A9", {{0, 2}});
        editor.Send(Message::SelectAll);
        Require(editor.ConvertUrl(UrlConversion::Decode) && document.Save().status == SaveStatus::Saved &&
                    TestFiles::Bytes(path) == "\xc3\xa9 \xa8\xa6",
                "URL Decode saves literal native bytes and decoded Unicode with separate encodings");
        NativeTextCopy joined{"%4\x{81}A %\x{81}C3%\x{81}A9 \x{81}A", {{2, 4}, {6, 8}, {10, 12}, {14, 16}}};
        EditorCoreObservation::SetNativeText(editor, joined.bytes, joined.raw);
        for (const auto lead : {10, 6, 2})
            editor.Send(Message::DeleteRange, lead, 1);
        const std::string escaped = "%4A %C3%A9 \x{81}A";
        const auto original = editor.RawNativeBytes();
        Require(TestEditor::Text(&editor) == escaped && *original == NativeByteRanges{{2, 3}, {5, 6}, {8, 9}, {11, 13}},
                "deleting leads leaves marked ASCII inside percent escapes and one intact GBK pair");
        editor.Send(Message::SetSel, escaped.size(), 0);
        editor.Send(Message::EmptyUndoBuffer);
        editor.Send(Message::SetSavePoint);
        Require(editor.ConvertUrl(UrlConversion::Decode) && TestEditor::Text(&editor) == "J é \x{81}A" &&
                    *editor.RawNativeBytes() == NativeByteRanges{{5, 7}},
                "decode percent escapes across standalone ASCII marks and preserve the native pair");
        TestEditor::RequireSelection(&editor, 7, 0, "decoded selection remains reversed");
        editor.Send(Message::Undo);
        Require(TestEditor::Text(&editor) == escaped && *editor.RawNativeBytes() == *original &&
                    !editor.Send(Message::GetModify),
                "Undo restores the literal escapes and marked bytes");
        editor.Send(Message::Redo);
        Require(document.Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == "J \xa8\xa6 \x{81}A",
                "save both the decoded character and untouched GBK pair");
        EditorCoreObservation::SetNativeText(editor, "a b?éé", {{4, 6}});
        editor.Send(Message::SelectAll);
        Require(editor.ConvertUrl(UrlConversion::Encode) && document.Save().status == SaveStatus::Saved &&
                    TestFiles::Bytes(path) == "a%20b?\xc3\xa9\xa8\xa6",
                "URL Encode saves untouched native query bytes independently of adjacent Unicode");
#ifdef __WXMSW__
        // C3 A9 is GBK for 茅 when marked, and UTF-8 for é elsewhere.
        EditorCoreObservation::SetNativeText(editor, "xéy", {{1, 3}});
        editor.Send(Message::SetSel, 2, 1);
        editor.Send(Message::AddSelection, 2, 3);
        Require(editor.ConvertUrl(UrlConversion::ComponentEncode) && TestEditor::Text(&editor) == "x%E8%8C%85y" &&
                    editor.RawNativeBytes()->empty(),
                "component encoding gathers a split GBK character once and replaces both halves");
        editor.Send(Message::Undo);
        Require(TestEditor::Text(&editor) == "xéy" && *editor.RawNativeBytes() == NativeByteRanges{{1, 3}},
                "Undo restores the joined GBK input and its native range");
        const std::string mixed = " http://é/éé#é?é ";
        const NativeByteRanges raw{{8, 10}, {11, 13}, {16, 18}, {19, 21}};
        EditorCoreObservation::SetNativeText(editor, mixed, raw);
        editor.Send(Message::SetSel, mixed.size(), 0);
        editor.Send(Message::EmptyUndoBuffer);
        const auto action = editor.UrlEncodedSelection();
        Require(editor.ConvertUrl(UrlConversion::Encode), "encode a mixed GBK and UTF-8 selection");
        Require(TestEditor::Text(&editor) == "http://é/%E8%8C%85%C3%A9?é#é" &&
                    *editor.RawNativeBytes() == NativeByteRanges{{7, 9}, {26, 28}, {29, 31}},
                "URL Encode escapes decoded native path bytes and preserves literal host, query and fragment ranges");
        Require(action == "http://茅/%E8%8C%85%C3%A9?茅#茅", "selection actions receive decoded native URL literals");
        editor.Send(Message::Undo);
        Require(TestEditor::Text(&editor) == mixed && *editor.RawNativeBytes() == raw,
                "one Undo restores all native spans and trimmed whitespace");
        EditorCoreObservation::SetNativeText(editor, "éé", {{0, 2}});
        editor.Send(Message::SelectAll);
        Require(editor.ConvertUrl(UrlConversion::ComponentEncode) && TestEditor::Text(&editor) == "%E8%8C%85%C3%A9" &&
                    editor.RawNativeBytes()->empty(),
                "component encoding uses the native page only for marked bytes");
        for (const bool marked : {false, true}) {
            const std::string input = marked ? "é中中中中%00" : "中中中中中%00";
            const NativeByteRanges ranges = marked ? NativeByteRanges{{0, 2}} : NativeByteRanges{};
            EditorCoreObservation::SetNativeText(editor, input, ranges);
            editor.Send(Message::SetSel, input.size(), 0);
            editor.Send(Message::EmptyUndoBuffer);
            Require(editor.ConvertUrl(UrlConversion::Decode) && TestEditor::Text(&editor) == std::string(48, '\0') &&
                        editor.RawNativeBytes()->empty(),
                    "decoded NUL uses 13 original GBK bytes instead of 17 or 18 core bytes");
            TestEditor::RequireSelection(&editor, 48, 0, "NUL replacement keeps the direction and native length");
            editor.Send(Message::Undo);
            Require(TestEditor::Text(&editor) == input && *editor.RawNativeBytes() == ranges,
                    "one Undo restores all native bytes after a decoded NUL");
        }
        EditorCoreObservation::SetNativeText(editor, "file:///a.xbap#é", {{15, 17}});
        editor.Send(Message::SelectAll);
        Require(editor.ConvertUrl(UrlConversion::Encode) && TestEditor::Text(&editor) == "file:///a.xbap#é" &&
                    *editor.RawNativeBytes() == NativeByteRanges{{15, 17}},
                "XBAP fragments retain their literal GBK bytes");
#endif
    }
    const std::array<TestFiles::EncodedFixture, 3> fixtures = {{
        {"utf8", FileEncoding::Utf8,
         "\x{ef}\x{bb}\x{bf}"
         "A B\r\n",
         "\x{ef}\x{bb}\x{bf}"
         "A%20B"},
        {"gbk", FileEncoding::Gbk, "\x{d6}\x{d0}", "%E4%B8%AD"},
        {"utf16", FileEncoding::Utf16Le,
         std::string("\x{ff}\x{fe}"
                     "A\0 \0B\0",
                     8),
         std::string("\x{ff}\x{fe}"
                     "A\0%\0"
                     "2\0"
                     "0\0B\0",
                     12)},
    }};
    for (const auto& fixture : fixtures) {
        const auto path = directory / (std::string(fixture.name) + ".txt");
        TestFiles::WriteBytes(path, fixture.before);
        frame->Editor()->Send(Message::SetSavePoint);
        Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened,
                "open encoded URL fixture through application");
        frame->Editor()->Send(Message::SelectAll);
        Menu(frame, "URL Encode");
        TestFiles::RequireSavedUndoRedo(frame, path, fixture,
                                        {"URL Save preserves independent encoding/BOM bytes",
                                         "URL Undo restores independent encoded input",
                                         "URL Redo restores independent encoded output"});
    }
    std::filesystem::remove_all(directory);
}
class UrlApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame(&settings_);
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "private compositor must present the owned editor before native scenarios");
                Encoding(frame);
                Fixtures(frame);
                PathEncoding(frame);
                State(frame);
                Shortcuts(frame);
                EncodeNativeBytes(frame);
                DecodeNativeBytes(frame);
                SavedBytes(frame);
                std::puts("PASS: original URL conversion");
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            }
            frame->Editor()->Send(Message::SetSavePoint);
            frame->Destroy();
        });
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }

private:
    SettingsStore settings_;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(UrlApp);
