#include "diagnostics/print.h"
#include "status_helpers.h"
#include "app/editor_frame.h"
#include <array>
#include "native_search_helpers.h"
#include "native_transform_helpers.h"
#include "protected_style.h"
#include "file_helpers.h"
#include "settings/settings_store.h"
#include "tab_settings_helpers.h"
#include <wx/app.h>
#include <wx/ffile.h>
#include <wx/modalhook.h>
#include <chrono>
#include <utility>
#include <cstdio>
#include <print>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void Menu(EditorFrame* frame, const char* label) {
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", label);
    Require(id != wxNOT_FOUND, "Edit menu exposes original tab conversion command");
    NativeSearch::Command(frame, id);
}
void NativeKey(EditorControl* editor, char key, bool shift, bool alt) {
#ifdef __WXMSW__
    NativeSearch::WindowsShortcut(editor, key,
                                  {{VK_CONTROL, 0x80}, {VK_SHIFT, shift ? 0x80 : 0}, {VK_MENU, alt ? 0x80 : 0}});
#else
    wxString focusFile;
    Require(wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &focusFile), "native keys require private display helper");
    bool received = false;
    wxEvtHandler observer;
    observer.Bind(wxEVT_KEY_UP, [&received, key](wxKeyEvent& event) {
        if (event.GetKeyCode() == key || event.GetKeyCode() == key + ('a' - 'A')) received = true;
        event.Skip();
    });
    editor->PushEventHandler(&observer);
    {
        wxFFile request(focusFile, "wb");
        request.Write(wxString("key:ctrl+") + (shift ? "shift+" : "") + (alt ? "alt+" : "") +
                      wxString::Format("%c", key + ('a' - 'A')));
    }
    // Unix wxStopWatch uses UTC time, which can jump during native input.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!received && std::chrono::steady_clock::now() < deadline) {
        wxYield();
        wxMilliSleep(10);
    }
    editor->PopEventHandler(false);
    Require(received, "native conversion shortcut release reaches editor");
#endif
    wxYield();
}
void Range(EditorControl* editor, intptr_t anchor, intptr_t caret) {
    Require(editor->Send(Message::GetAnchor) == anchor && editor->Send(Message::GetCurrentPos) == caret,
            "result selection matches original expanded range and direction");
}
struct ConversionFixture {
    const char* command;
    int width;
    const char* before;
    const char* after;
};

void CheckConversion(EditorFrame* frame, const ConversionFixture& fixture, bool backwards) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto beforeLength = static_cast<intptr_t>(std::char_traits<char>::length(fixture.before));
    const auto afterLength = static_cast<intptr_t>(std::char_traits<char>::length(fixture.after));
    TestEditor::ResetStream(editor, fixture.before, backwards ? beforeLength : 0, backwards ? 0 : beforeLength);
    editor->Send(SetTabWidth, fixture.width);
    const auto first = editor->Send(MarkerAdd, 0, 0);
    const auto checkBookmark = [&] {
        Require(editor->Send(MarkerLineFromHandle, first) == 0, "tab conversion retains the first row's bookmark");
    };
    Menu(frame, fixture.command);
    if (TestEditor::Text(editor) != fixture.after)
        std::println(stderr, "{} width {:d}: expected <{}>, got <{}>", fixture.command, fixture.width, fixture.after,
                     TestEditor::Text(editor).c_str());
    Require(TestEditor::Text(editor) == fixture.after, "conversion matches literal original output");
    checkBookmark();
    Range(editor, backwards ? afterLength : 0, backwards ? 0 : afterLength);
    if (std::string(fixture.before) != fixture.after) {
        Require(editor->Send(GetModify), "changed conversion leaves save point");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == fixture.before && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "one Undo restores original bytes and save point");
        checkBookmark();
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == fixture.after && editor->Send(GetModify),
                "one Redo restores the entire conversion");
        checkBookmark();
    } else {
        Require(!editor->Send(CanUndo) && !editor->Send(GetModify),
                "unchanged conversion retains history and save point");
    }
    editor->Send(MarkerDeleteHandle, first);
}

void WrapBoundaries(EditorControl* editor, bool backwards) {
    using enum Scintilla::Message;
    const auto check = [&](const char* before, intptr_t end, int column, const char* after, intptr_t newEnd) {
        TestEditor::ResetStream(editor, before, backwards ? end : 0, backwards ? 0 : end, Scintilla::EndOfLine::Lf);
        Require(editor->WrapToColumn(column), "wrap partial selection");
        if (TestEditor::Text(editor) != after)
            std::println(stderr, "Partial wrap: expected <{}>, got <{}>", after, TestEditor::Text(editor));
        Require(TestEditor::Text(editor) == after, "partial wrap keeps adjacent words separated");
        Range(editor, backwards ? newEnd : 0, backwards ? 0 : newEnd);
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo), "undo partial wrap");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == after, "redo partial wrap");
    };
    check("aa  bb  cc", 8, 80, "aa bb cc", 6);
    check("a  b\t中", 5, 80, "a b 中", 4);
    check("aa bb cc", 6, 4, "aa\nbb cc", 6);
    check("aa  bb  cc", 7, 80, "aa bb cc", 5);
    check("aa  bb \r\ncc", 7, 80, "aa bb\r\ncc", 5);
}

void SelectionBoundaries(EditorFrame* frame, bool backwards) {
    auto* editor = frame->Editor();
    TestEditor::ResetStream(editor, "A\t中Z", backwards ? 3 : 0, backwards ? 0 : 3);
    Menu(frame, "Untabify Selection");
    Require(TestEditor::Text(editor) == "A   中Z", "untabifying keeps the adjacent UTF-8 character");
    Range(editor, backwards ? 7 : 0, backwards ? 0 : 7);
    editor->Send(Message::Undo);
    Require(TestEditor::Text(editor) == "A\t中Z" && !editor->Send(Message::CanUndo),
            "Undo restores the tab and complete UTF-8 character");
    TestEditor::ResetStream(editor, "xx\tA\n \tBtail", backwards ? 8 : 2, backwards ? 2 : 8);
    Menu(frame, "Untabify Selection");
    Require(TestEditor::Text(editor) == "xx  A\n    Btail", "first line expands but exact final byte boundary remains");
    Range(editor, backwards ? 11 : 0, backwards ? 0 : 11);
    TestEditor::ResetStream(editor, "    A\n    Btail", backwards ? 9 : 2, backwards ? 2 : 9);
    Menu(frame, "Tabify Selection");
    Require(TestEditor::Text(editor) == "\tA\n    Btail", "partial final space run flushes literally");
    Range(editor, backwards ? 6 : 0, backwards ? 0 : 6);
    TestEditor::ResetStream(editor, "xx\tA\n \tBtail", backwards ? 5 : 2, backwards ? 2 : 5);
    Menu(frame, "Untabify Selection");
    Require(TestEditor::Text(editor) == "xx  A\n \tBtail", "end at line start excludes all next-line text");
    Range(editor, backwards ? 6 : 0, backwards ? 0 : 6);
}

void WhitespaceBookmarks(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    constexpr auto tabs = "\tA\rkeep\n\tB\r\nend";
    constexpr auto spaces = "    A\rkeep\n    B\r\nend";
    constexpr ConversionFixture fixtures[] = {
        {"Untabify Selection", 4, tabs, spaces},
        {"Tabify Selection", 4, spaces, tabs},
        {"Compress Whitespace", 4, spaces, "A\rkeep\nB\r\nend"},
    };
    for (const auto& [command, width, before, after] : fixtures) {
        editor->Send(SetTabWidth, width);
        const auto length = static_cast<intptr_t>(std::string_view(before).size());
        TestEditor::ResetStream(editor, before, length, 0);
        const auto unchanged = editor->Send(MarkerAdd, 1, 0);
        const auto changed = editor->Send(MarkerAdd, 2, 0);
        const auto last = editor->Send(MarkerAdd, 3, 0);
        const auto bookmarks = [&] {
            Require(editor->Send(MarkerLineFromHandle, unchanged) == 1 &&
                        editor->Send(MarkerLineFromHandle, changed) == 2 &&
                        editor->Send(MarkerLineFromHandle, last) == 3,
                    "whitespace conversion preserves bookmarks on changed and untouched rows");
        };
        Menu(frame, command);
        Require(TestEditor::Text(editor) == after, "convert whitespace on two nonadjacent rows");
        Range(editor, std::string_view(after).size(), 0);
        bookmarks();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo), "undo whitespace conversion once");
        Range(editor, length, 0);
        bookmarks();
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == after && !editor->Send(CanRedo), "redo whitespace conversion once");
        bookmarks();
        for (const auto handle : {unchanged, changed, last})
            editor->Send(MarkerDeleteHandle, handle);
        TestEditor::ProtectedStyle style(editor);
        TestEditor::ResetStream(editor, before, 0, length);
        style.Protect(0);
        Menu(frame, command);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo),
                "a protected first row prevents edits to later rows");
    }
}
void Conversions(EditorFrame* frame) {
    auto* editor = frame->Editor();
    // Literal results from the pinned EditSpacesToTabs/EditTabsToSpaces rules.
    const std::array<ConversionFixture, 19> fixtures = {{
        // Incomplete UTF-8 prefixes take one UTF-16 unit in the original conversion.
        {"Tabify Selection", 4, "A\xe2\x82  Z", "A\xe2\x82\tZ"},
        {"Untabify Selection", 4, "A\xe2\x82\tZ", "A\xe2\x82  Z"},
        {"Tabify Selection", 4, "\xf0\x9f\x98   Z", "\xf0\x9f\x98\tZ"},
        {"Untabify Selection", 4, "\xf0\x9f\x98\tZ", "\xf0\x9f\x98   Z"},
        {"Tabify Selection", 4, "A\xff  Z", "A\xff\tZ"},
        {"Untabify Selection", 4, "A\xff\tZ", "A\xff  Z"},
        {"Tabify Selection", 4, "abc d", "abc d"},
        {"Tabify Selection", 4, "abc  d", "abc\t d"},
        {"Tabify Selection", 4, " \t  X\t Y\r\n    Z\n \r  ", "\t  X\t Y\r\n\tZ\n \r  "},
        {"Tabify Selection", 4, "   ", "   "},
        {"Tabify Selection", 4, "    ", "\t"},
        {"Tabify Selection", 4, "\t ", "\t "},
        {"Tabify Selection", 4, "😀  X\n中   Y", "😀\tX\n中\tY"},
        {"Tabify Selection", 1, "  X", "\t X"},
        {"Tabify Indent", 4, "    A   B\r\n \tC\tD", "\tA   B\r\n\tC\tD"},
        {"Tabify Indent", 4, "😀  X\n中   Y", "😀  X\n中   Y"},
        {"Untabify Selection", 4, "\tA\tB\r\n \tC\n😀\tX\rD\tY", "    A   B\r\n    C\n😀  X\rD   Y"},
        {"Untabify Indent", 4, "\tA\tB\r\n \tC\n😀\tX\rD\tY", "    A\tB\r\n    C\n😀\tX\rD\tY"},
        {"Untabify Selection", 3, "😀\tX\n\tY", "😀 X\n   Y"},
    }};
    for (const auto& fixture : fixtures) {
        for (bool backwards : {false, true}) {
            CheckConversion(frame, fixture, backwards);
        }
    }
    editor->Send(Message::SetTabWidth, 4);
    for (bool backwards : {false, true}) {
        SelectionBoundaries(frame, backwards);
        WrapBoundaries(frame->Editor(), backwards);
    }
    std::puts("PASS: literal tab stops, partial runs, existing Tabs, mixed EOLs, UTF-16 units, exact boundaries, "
              "direction and Undo/Redo");
    WhitespaceBookmarks(frame);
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
void Protection(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    editor->Send(SetTabWidth, 4);
    TestEditor::ResetStream(editor, "word\nx  y", 4, 0);
    editor->Send(AddSelection, 9, 9);
    editor->WrapToColumn(2);
    Require(TestEditor::Text(editor) == "word\nx  y" && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2,
            "wrapping cannot expand an empty main range into an unselected line");
    for (const char* command : {"Tabify Selection", "Untabify Selection", "Tabify Indent", "Untabify Indent"}) {
        constexpr auto mixed = "word\n    \tX";
        TestEditor::ResetStream(editor, mixed, 0, 4);
        editor->Send(AddSelection, 11, 11);
        Menu(frame, command);
        Require(TestEditor::Text(editor) == mixed && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2,
                "tab conversion cannot expand an empty main range into an unselected line");
        TestEditor::ResetStream(editor, "abc d", 1, 4);
        editor->Send(InsertText, 5, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        editor->Send(SetSel, 4, 1);
        Menu(frame, command);
        Require(TestEditor::Text(editor) == "abc d" && !editor->Send(CanUndo) && editor->Send(CanRedo) &&
                    !editor->Send(GetModify),
                "true no-change conversion retains pending redo and save point");
        Range(editor, 4, 1);
        const int id = frame->GetMenuBar()->FindMenuItem("Edit", command);
        editor->Send(SetSel, 2, 2);
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(!frame->GetMenuBar()->IsEnabled(id), "original empty-selection menu is disabled");
        wxCommandEvent empty(wxEVT_MENU, id);
        frame->GetEventHandler()->ProcessEvent(empty);
        Range(editor, 2, 2);
        Require(TestEditor::Text(editor) == "abc d" && editor->Send(CanRedo), "empty command retains text and redo");
        editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
        editor->Send(SetRectangularSelectionAnchor, 2);
        editor->Send(SetRectangularSelectionCaret, 2);
        RectangleFeedback feedback;
        frame->GetEventHandler()->ProcessEvent(empty);
        Require(feedback.count == 0, "empty rectangle returns before rectangular feedback");
        TestEditor::ResetStream(editor, "    A\n\tB", 0, 5);
        editor->Send(InsertText, 8, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
        editor->Send(SetRectangularSelectionAnchor, 1);
        editor->Send(SetRectangularSelectionCaret, 8);
        const auto anchor = editor->Send(GetRectangularSelectionAnchor);
        const auto caret = editor->Send(GetRectangularSelectionCaret);
        Menu(frame, command);
        Require(feedback.count == 1 && TestEditor::Text(editor) == "    A\n\tB" &&
                    editor->Send(GetRectangularSelectionAnchor) == anchor &&
                    editor->Send(GetRectangularSelectionCaret) == caret && !editor->Send(CanUndo) &&
                    editor->Send(CanRedo) && !editor->Send(GetModify),
                "nonempty rectangle warns and preserves bytes, endpoints, history and save point");
        const bool toTabs = std::string(command).starts_with("Tabify");
        TestEditor::ResetStream(editor, toTabs ? "    A\nlast" : "\tA\nlast", 1, toTabs ? 5 : 2);
        const auto original = TestEditor::Text(editor);
        editor->Send(SetReadOnly, 1);
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(frame->GetMenuBar()->IsEnabled(id),
                "original conversion menu remains enabled for a read-only selection");
        Menu(frame, command);
        Require(TestEditor::Text(editor) == original && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "protected core preserves read-only text, history and save point");
        Range(editor, 0, toTabs ? 2 : 5);
    }
    editor->Send(SetReadOnly, 0);
    std::puts("PASS: no-change, empty/rectangular guard order, feedback, pending redo and literal read-only selection "
              "repair");
}
void CheckNativeColumns(EditorFrame* frame, const std::filesystem::path& path) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    DocumentSession document(editor);
    TestFiles::WriteBytes(path, "seed");
    const EncodingChoice western(FileEncoding::Windows1252, false, true);
    Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path), western}).status == OpenStatus::Opened,
            "open a native Windows-1252 document");
    editor.Send(SetTabWidth, 4);
    editor.Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    EditorCoreObservation::SetNativeText(editor, "a\tb\n\té\tc", {{5, 7}});
    editor.Send(EmptyUndoBuffer);
    editor.Send(SelectAll);
    editor.TabsToSpaces();
    Require(TestEditor::Text(&editor) == "a   b\n    é  c" && *editor.RawNativeBytes() == NativeByteRanges{{10, 12}},
            "expansion on multiple rows retains native bytes between converted tabs");
    editor.Send(Undo);
    Require(TestEditor::Text(&editor) == "a\tb\n\té\tc" && *editor.RawNativeBytes() == NativeByteRanges{{5, 7}} &&
                !editor.Send(CanUndo),
            "one Undo restores the native range on its original row");
    // C3 A9 represents two Windows-1252 letters and just one UTF-8 scalar.
    const auto check = [&](const char* input, intptr_t rawStart, const char* expected, auto operation,
                           intptr_t width = 2) {
        const NativeByteRanges raw{{rawStart, rawStart + width}};
        EditorCoreObservation::SetNativeText(editor, input, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(SelectAll);
        operation();
        const bool correct = TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == raw;
        if (!correct)
            std::println(stderr, "Native columns: expected <{}>, got <{}>", expected, TestEditor::Text(&editor));
        editor.Send(Undo);
        return correct && TestEditor::Text(&editor) == input && *editor.RawNativeBytes() == raw;
    };
    const bool spaces = check("é\tX", 0, "é  X", [&] { editor.TabsToSpaces(); });
    const bool tabs = check("é  X", 0, "é\tX", [&] { editor.SpacesToTabs(); });
    const bool wrap = check("é X", 0, "é\nX", [&] { editor.WrapToColumn(3); });
    const bool next = check("X é", 2, "X\né", [&] { editor.WrapToColumn(3); });
    Require(spaces && tabs && wrap && next, "native text sets tab stops and both word widths without rewriting bytes");

    const EncodingChoice gbk(FileEncoding::Gbk, false, true);
    Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path), gbk}).status == OpenStatus::Opened,
            "open a native GBK document");
    editor.Send(SetTabWidth, 4);
    editor.Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    const bool expand = check("\x81@\tX", 0, "\x81@   X", [&] { editor.TabsToSpaces(); });
    const bool compress = check("\x81@   X", 0, "\x81@\tX", [&] { editor.SpacesToTabs(); });
    const bool firstWord = check("\x81@ X", 0, "\x81@ X", [&] { editor.WrapToColumn(3); });
    const bool lastWord = check("X \x81@", 2, "X \x81@", [&] { editor.WrapToColumn(3); });
    Require(expand && compress && firstWord && lastWord, "one GBK pair occupies one column in either word");
    const bool isolated = check("\x81!\tX", 0, "\x81!  X", [&] { editor.TabsToSpaces(); });
    const bool isolatedTabs = check("\x81!  X", 0, "\x81!\tX", [&] { editor.SpacesToTabs(); });
    const bool punctuation = check("\x81! X", 0, "\x81!\nX", [&] { editor.WrapToColumn(3); });
    const bool invalidTrail = check("\x81\xff\tX", 0, "\x81\xff  X", [&] { editor.TabsToSpaces(); });
    Require(isolated && isolatedTabs && punctuation && invalidTrail,
            "an isolated GBK lead cannot consume punctuation or another invalid byte");
    const EncodingChoice gb18030(FileEncoding::Gb18030, false, true);
    Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path), gb18030}).status == OpenStatus::Opened,
            "open a native GB18030 document");
    editor.Send(SetTabWidth, 4);
    editor.Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    const bool pair = check("\x81@\tX", 0, "\x81@   X", [&] { editor.TabsToSpaces(); });
    const bool bmp = check("\x81\x35\xf4\x37\tX", 0, "\x81\x35\xf4\x37   X", [&] { editor.TabsToSpaces(); }, 4);
    const bool supplementary =
        check("\x94\x39\xfc\x36\tX", 0, "\x94\x39\xfc\x36  X", [&] { editor.TabsToSpaces(); }, 4);
    const bool collapse = check("\x94\x39\xfc\x36  X", 0, "\x94\x39\xfc\x36\tX", [&] { editor.SpacesToTabs(); }, 4);
    const bool reflow = check("\x94\x39\xfc\x36 X", 0, "\x94\x39\xfc\x36 X", [&] { editor.WrapToColumn(4); }, 4);
    Require(pair && bmp && supplementary && collapse && reflow,
            "tab conversion and wrapping use the UTF-16 width of retained GB18030 text");
}

#ifdef __WXMSW__
void CheckNativeWhitespaceEdits(EditorFrame* frame, const std::filesystem::path& path) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    DocumentSession document(editor);
    TestFiles::WriteBytes(path, "seed");
    const EncodingChoice nativeGbk(FileEncoding::Gbk, false, true);
    Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path), nativeGbk}).status == OpenStatus::Opened,
            "open a document with a known native code page");
    TestFiles::WriteBytes(path, "x\t\xc2\n\x81");
    Require(document.Load(DocumentLoad::ReloadLargeFileMode{}).status == OpenStatus::Opened,
            "reload two isolated native lead bytes");
    editor.Send(DeleteRange, 3, 1); // Joining the raw bytes makes them look like valid UTF-8.
    editor.Send(SetTabWidth, 4);
    const auto check = [&](std::string_view prefix) {
        const auto start = static_cast<intptr_t>(prefix.size());
        if (*editor.RawNativeBytes() != NativeByteRanges{{start, start + 2}})
            throw std::runtime_error(
                std::format("expected native-byte marker at [{}..{}) after prefix <{}>", start, start + 2, prefix));
        Require(document.Save().status == SaveStatus::Saved &&
                    TestFiles::Bytes(path) == std::string(prefix) + "\xc2\x81",
                "Save retains the native bytes even when they also form valid UTF-8");
    };
    check("x\t");
    editor.Send(SelectAll);
    editor.TabsToSpaces();
    check("x   ");
    editor.Send(Undo);
    check("x\t");
    editor.Send(Redo);
    check("x   ");
    editor.Send(SelectAll);
    editor.SpacesToTabs();
    check("x\t");
    editor.Send(Undo);
    editor.Send(SelectAll);
    editor.WrapToColumn(80);
    check("x ");
    editor.Send(Undo);
    check("x   ");
    editor.Send(SetSel, 0, 0);
    editor.CompressWhitespace();
    check("x ");
    editor.Send(Undo);
    check("x   ");
    for (auto mode : {AlignmentMode::Left, AlignmentMode::Right, AlignmentMode::Center, AlignmentMode::Justify,
                      AlignmentMode::JustifyParagraph}) {
        editor.Send(SelectAll);
        Require(editor.AlignLines(mode) == AlignmentResult::Complete, "align the line with a native byte pair");
        const std::string_view prefix = mode == AlignmentMode::Left     ? "x "
                                        : mode == AlignmentMode::Right  ? "  x "
                                        : mode == AlignmentMode::Center ? " x "
                                                                        : "x   ";
        check(prefix);
        editor.Send(Undo);
        check("x   ");
        editor.Send(Redo);
        check(prefix);
        editor.Send(Undo);
    }
}
#endif
void SavedBytes(EditorFrame* frame) {
    using namespace std::string_literals;
    auto* editor = frame->Editor();
    const auto directory = TestFiles::TemporaryDirectory("wxnotepad-tab-conversion");
    std::filesystem::create_directory(directory);
    struct Fixture {
        const char* name;
        const char* command;
        FileEncoding encoding;
        std::string before;
        std::string after;
    };
    const std::array<Fixture, 8> fixtures = {{
        {"utf8-bom", "Untabify Selection", FileEncoding::Utf8, "\x{ef}\x{bb}\x{bf}😀\tX\r\n \t中\nlast\t",
         "\x{ef}\x{bb}\x{bf}😀  X\r\n    中\nlast    "},
        {"gbk", "Untabify Selection", FileEncoding::Gbk, "\x{d6}\x{d0}\tX\rY\t\n", "\x{d6}\x{d0}   X\rY   \n"},
        {"utf16-bom", "Untabify Selection", FileEncoding::Utf16Le,
         std::string("\x{ff}\x{fe}\x{2d}\x{4e}\x{09}\0X\0\r\0\n\0\x{09}\0B\0", 16),
         std::string("\x{ff}\x{fe}\x{2d}\x{4e} \0 \0 \0X\0\r\0\n\0 \0 \0 \0 \0B\0", 26)},
        {"tabify-nul", "Tabify Selection", FileEncoding::Utf8, "    A\0\0KEEP\0"s, "\tA\0\0KEEP\0"s},
        {"untabify-nul", "Untabify Selection", FileEncoding::Utf8, "\tA\0\0KEEP\0"s, "    A\0\0KEEP\0"s},
        {"tabify-utf8", "Tabify Selection", FileEncoding::Utf8, "\x{ef}\x{bb}\x{bf}    中\r\n  A  \n",
         "\x{ef}\x{bb}\x{bf}\t中\r\n  A\t \n"},
        {"tabify-indent-gbk", "Tabify Indent", FileEncoding::Gbk, "    \x{d6}\x{d0}   X\rY   Z",
         "\t\x{d6}\x{d0}   X\rY   Z"},
        {"untabify-indent-utf8", "Untabify Indent", FileEncoding::Utf8, " \tA\tB\n\tC", "    A\tB\n    C"},
    }};
    for (const auto& fixture : fixtures) {
        using enum Scintilla::Message;
        const auto path = directory / (std::string(fixture.name) + ".cpp");
        TestFiles::WriteBytes(path, fixture.before);
        editor->Send(SetSavePoint);
        Require(frame->Open(wxString::FromUTF8(path.string()), fixture.encoding).status == OpenStatus::Opened,
                "open encoded file through application");
        TabDialog::File(frame, 4, 2, false);
        Require(editor->Send(GetTabWidth) == 4, "conversion uses effective document tab width");
        editor->Send(SelectAll);
        Menu(frame, fixture.command);
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == fixture.after,
                "Save preserves independent encoding/BOM bytes, mixed EOLs and final newline");
        Require(frame->DocumentEncoding() == fixture.encoding && StatusMetadata(frame).Contains("C/C++"),
                "conversion preserves document encoding and language");
        editor->Send(Undo);
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == fixture.before,
                "one Undo and Save restore independent original bytes");
        editor->Send(Redo);
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == fixture.after,
                "one Redo and Save restore independent converted bytes");
    }
    CheckNativeColumns(frame, directory / "native-columns.txt");
#ifdef __WXMSW__
    CheckNativeWhitespaceEdits(frame, directory / "raw.txt");
#endif
    std::filesystem::remove_all(directory);
    std::puts("PASS: effective file tab settings; independent UTF-8 BOM, GBK and UTF-16LE BOM saves; language and "
              "one-step Undo/Redo");
}
class TabConversionApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        settings_->values.warnLineEndings = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        CallAfter([this, frame] {
            try {
                using enum Scintilla::Message;
                auto* editor = frame->Editor();
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("a   b"));
                editor->Send(SetTabWidth, 4);
                editor->Send(SelectAll);
                Menu(frame, "Tabify Selection");
                Require(TestEditor::Text(editor) == "a\tb", "Tabify Selection uses original tab stops");
                std::puts("PASS: native Tabify Selection uses original tab stops");
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("😀\tX\r\n \tY"));
                editor->Send(SelectAll);
                Menu(frame, "Untabify Selection");
                Require(TestEditor::Text(editor) == "😀  X\r\n    Y",
                        "Untabify Selection counts original UTF-16 units and resets at each EOL");
                std::puts("PASS: native Untabify Selection uses original UTF-16 tab stops");
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("    A   B\r\n \tC\tD"));
                editor->Send(SelectAll);
                Menu(frame, "Tabify Indent");
                Require(TestEditor::Text(editor) == "\tA   B\r\n\tC\tD", "Tabify Indent preserves interior blanks");
                Menu(frame, "Untabify Indent");
                Require(TestEditor::Text(editor) == "    A   B\r\n    C\tD", "Untabify Indent preserves interior Tabs");
                std::puts("PASS: native leading-only menus preserve interior whitespace");
                editor->SetFocus();
                wxYield();
                for (bool indent : {false, true}) {
                    editor->Send(SetText, 0, reinterpret_cast<intptr_t>("    A   B"));
                    editor->Send(SelectAll);
                    NativeKey(editor, 'T', !indent, indent);
                    Require(TestEditor::Text(editor) == (indent ? "\tA   B" : "\tA\tB"),
                            "original exact Tabify shortcut selects the correct variant");
                    NativeKey(editor, 'S', !indent, indent);
                    Require(TestEditor::Text(editor) == "    A   B",
                            "original exact Untabify shortcut restores blanks");
                    NativeKey(editor, 'T', true, true);
                    NativeKey(editor, 'S', true, true);
                    Require(TestEditor::Text(editor) == "    A   B",
                            "additional modifiers do not dispatch conversions");
                }
                std::puts("PASS: all four actual native shortcuts and extra-modifier exclusion");
                Conversions(frame);
                Protection(frame);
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
wxIMPLEMENT_APP(TabConversionApp);
