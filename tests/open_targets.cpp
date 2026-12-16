#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include "app/file_favorites.h"
#include <print>
#include "editor/editor_control.h"
#include "SciLexer.h"
#include "editor_test_helpers.h"
#include "encoded_file_helpers.h"
#include "native_transform_helpers.h"
#include "native_key_helpers.h"
#include "turkish_ctype.h"
#include "file_helpers.h"
#include "open_target_windows.h"
#include "open_target_manager.h"
#include <wx/wx.h>
#include <wx/menu.h>
#include <wx/filename.h>
#include <wx/modalhook.h>
#include <wx/stdpaths.h>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <cstring>
#include <vector>
#include <wx/weakref.h>
#ifdef __WXMSW__
#include <objbase.h>
#include "native_published_file.h"
#else
#include <sys/stat.h>
#endif
#ifdef __WXGTK__
#include <gio/gio.h>
#endif
#include <stdexcept>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
class TargetFeedback final : public wxModalDialogHook {
public:
    int shown = 0;
    TargetFeedback() { Register(); }
    int Enter(wxDialog* dialog) override {
        if (dialog->GetTitle() == "Could not open target") {
            ++shown;
            return wxID_OK;
        }
        return wxID_NONE;
    }
};
std::filesystem::path NativePath(const wxString& name) {
#ifdef __WXMSW__
    return std::filesystem::path(name.ToStdWstring());
#else
    return std::filesystem::path(name.utf8_string());
#endif
}
std::filesystem::path Directory() {
    wxString name;
    Require(wxGetEnv("WXNOTEPAD_OPEN_TARGET_ROOT", &name), "owned fixture directory must be configured");
    return NativePath(name);
}
std::string PublishedTargetBytes(const std::filesystem::path& marker) {
#ifdef __WXMSW__
    return NativePublishedFile::Read(marker);
#else
    return TestFiles::Bytes(marker);
#endif
}
void FavoriteTargets(const std::filesystem::path& folder) {
    const auto name = TestFiles::Filename(folder);
    const auto subfolder = folder / "archives.LNK";
    std::filesystem::create_directory(subfolder);
    const auto entry = TestFiles::Filename(subfolder);
    Require(FileFavorites::Resolve(entry) == entry, "a directory with a shortcut suffix is still a directory");
    Require(FileFavorites::DisplayName(entry) == "archives.LNK", "a favorite directory keeps its complete name");
#ifdef __WXMSW__
    const auto literal = folder / "favorite-%WXNOTEPAD_FAVORITE_TOKEN%.txt";
    TestFiles::WriteBytes(literal, "selected");
    TestFiles::WriteBytes(folder / "favorite-expanded.txt", "unrelated");
    const auto document = TestFiles::Filename(literal);
    wxUnsetEnv("WXNOTEPAD_FAVORITE_TOKEN");
    Require(FileFavorites::Add(name, "literal", document).empty(), "create a favorite for a literal filename");
    Require(wxSetEnv("WXNOTEPAD_FAVORITE_TOKEN", "expanded"), "set a matching environment variable");
    const auto restored = FileFavorites::Resolve(TestFiles::Filename(folder / "literal.lnk"));
    Require(FileFavorites::DisplayName(TestFiles::Filename(folder / "literal.lnk")) == "literal",
            "a Windows shortcut hides its own suffix");
    Require(restored == document, "a favorite must still open the selected file after an environment change");
    Require(FileFavorites::Add(name, "second", document).empty(), "create a favorite with an active variable");
    Require(FileFavorites::Resolve(TestFiles::Filename(folder / "second.lnk")) == document,
            "an active environment variable must not redirect Add Current File");
    std::filesystem::remove(literal);
    Require(FileFavorites::Resolve(TestFiles::Filename(folder / "literal.lnk")) ==
                TestFiles::Filename(folder / "favorite-expanded.txt"),
            "retain environment expansion for a shortcut without a literal target");
    wxUnsetEnv("WXNOTEPAD_FAVORITE_TOKEN");
#else
    const auto document = TestFiles::Filename(folder / "parent.txt");
    const auto file = folder / R"(native\name.txt)";
    TestFiles::WriteBytes(file, "literal backslash");
    const auto favorites = folder / "native-favorites";
    std::filesystem::create_directory(favorites);
    const auto directory = TestFiles::Filename(favorites);
    const auto label = FileFavorites::DefaultName(TestFiles::Filename(file));
    const auto added = FileFavorites::Add(directory, label, TestFiles::Filename(file));
    const auto missing = favorites / "deleted.txt";
    const auto loop = FileFavorites::Add(directory, "deleted.txt", TestFiles::Filename(missing));
    Require(added.empty() &&
                FileFavorites::Resolve(TestFiles::Filename(favorites / file.filename())) == TestFiles::Filename(file),
            "a legal POSIX filename works as its default favorite name");
    Require(!loop.empty() && !std::filesystem::is_symlink(missing), "a favorite cannot point at itself");
    const auto alias = folder / "favorites-alias";
    std::filesystem::create_directory_symlink(favorites, alias);
    Require(!FileFavorites::Add(TestFiles::Filename(alias), "deleted.txt", TestFiles::Filename(missing)).empty() &&
                !std::filesystem::is_symlink(missing),
            "a directory alias cannot conceal a favorite pointing at itself");
    Require(FileFavorites::Add(directory, "other", TestFiles::Filename(missing)).empty() &&
                FileFavorites::Resolve(TestFiles::Filename(favorites / "other")) == TestFiles::Filename(missing),
            "a different favorite can still point at a missing file");
    Require(FileFavorites::Add(name, "label.lnk", document).empty(), "add a POSIX favorite with a shortcut suffix");
    const auto restored = FileFavorites::Resolve(TestFiles::Filename(folder / "label.lnk"));
    TestFiles::WriteBytes(folder / "imported.lnk", "Windows shortcut data");
    std::filesystem::create_symlink("imported.lnk", folder / "indirect");
    const auto imported = FileFavorites::Resolve(TestFiles::Filename(folder / "indirect"));
    std::filesystem::create_symlink("missing/../parent.txt", folder / "invalid");
    const auto invalid = FileFavorites::Resolve(TestFiles::Filename(folder / "invalid"));
    const auto pipe = folder / "named-pipe";
    Require(mkfifo(pipe.c_str(), 0600) == 0, "create a named pipe without opening it");
    std::filesystem::create_symlink(pipe, folder / "pipe-favorite");
    std::filesystem::create_symlink(std::string("invalid-\xff"), folder / "encoding-favorite");
    const auto special = FileFavorites::Resolve(TestFiles::Filename(folder / "pipe-favorite"));
    const auto malformed = FileFavorites::Resolve(TestFiles::Filename(folder / "encoding-favorite"));
    if (special || malformed)
        std::println(stderr, "Unsupported favorites: pipe={} invalid encoding={}", special.has_value(),
                     malformed.has_value());
    Require(!special && !malformed, "unsupported favorites must not reach file opening or missing-file creation");
    if (restored != document || imported || invalid)
        std::println(stderr, "Favorite: restored={} imported={} invalid={}", restored == document, imported.has_value(),
                     invalid.has_value());
    Require(restored == document && !imported && !invalid,
            "resolve favorite targets without confusing link labels, imported shortcuts or missing parents");
#endif
}

void FileTarget(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const auto folder = Directory();
    const std::string contents = "first\nabcd中文\nlast\n";
    for (const auto& filename : {"target.txt", "目标 file.txt", "cwd-only.txt", "target.cpp", "name)", "log42", "lo"})
        std::ofstream(folder / NativePath(wxString::FromUTF8(filename)), std::ios::binary) << contents;
    std::filesystem::create_directory(folder / "documents");
    std::ofstream(folder / "documents" / "parent.txt") << "source\n";
    std::ofstream(folder / "documents" / "doc-only.txt", std::ios::binary) << contents;
    Require(frame->Open(TestFiles::Filename(folder / "parent.txt")).status == OpenStatus::Opened,
            "source document opens normally");
    const int command = frame->GetMenuBar()->FindMenuItem("Tools", "Open File, Folder, Link, etc.");
    const auto run = [&](const wxString& input, intptr_t anchor, intptr_t caret, const std::string& filename,
                         int expectedPosition, bool hotspot = false, NativeByteRanges raw = {}) {
        std::println("BEGIN: native file target {}", input.utf8_str().data());
        std::filesystem::remove(folder / "child-received");
        const auto source = input.utf8_string();
        if (raw.empty()) {
            editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(source.c_str()));
        } else {
            editor->Send(Message::ClearAll);
            EditorCoreObservation::SetNativeText(*editor, source, raw);
        }
        editor->Send(Message::EmptyUndoBuffer);
        editor->Send(Message::SetSavePoint);
        if (!hotspot) editor->Send(Message::AppendText, 2, reinterpret_cast<intptr_t>("\n!"));
        editor->Send(Message::BeginUndoAction);
        editor->Send(Message::AppendText, 1, reinterpret_cast<intptr_t>("?"));
        editor->Send(Message::EndUndoAction);
        editor->Send(Message::Undo);
        editor->Send(Message::SetSel, anchor, caret);
        if (editor->Send(Message::GetLexer) == SCLEX_MARKDOWN) {
            editor->Send(Message::Colourise, 0, -1);
            Require(editor->Send(Message::StyleGetHotSpot, editor->Send(Message::GetStyleIndexAt, caret)),
                    "the file destination is a highlighted Markdown link");
        }
        if (hotspot) {
            editor->Send(Message::StyleSetHotSpot, 0, true);
        }
        NativeSearch::Command(frame, command);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!std::filesystem::exists(folder / "child-received") && std::chrono::steady_clock::now() < deadline) {
            wxYield();
            wxMilliSleep(10);
        }
        Require(std::filesystem::exists(folder / "child-received"),
                "selection action must launch an independent editor");
        Require(PublishedTargetBytes(folder / "child-received") ==
                    filename + "\n" + std::to_string(expectedPosition) + "\n",
                "child loads the independently specified disk file and caret location");
        const auto retained = source + (hotspot ? "" : "\n!");
        Require(TestEditor::Text(frame) == retained && (editor->Send(Message::GetModify) != 0) == !hotspot &&
                    editor->Send(Message::CanRedo),
                "launch retains source bytes, dirty state and pending redo");
        TestEditor::RequireSelection(editor, anchor, caret, "launch retains source selection");
        Require(*editor->RawNativeBytes() == raw, "opening a target preserves literal native bytes");
        editor->Send(Message::Redo);
        Require(TestEditor::Text(frame) == retained + "?", "launch preserves usable source undo/redo history");
        if (hotspot) editor->Send(Message::StyleSetHotSpot, 0, false);
        std::println("PASS: file target {} -> {} position {:d}", source.c_str(), filename.c_str(), expectedPosition);
    };
    run("target.txt:2:4", 0, 14, "target.txt", 9);
    run("target.txt(2,4)", 0, 15, "target.txt", 9);
    run("\"target.txt\"(2,4)", 0, 17, "target.txt", 9);
    run("target.txt:2", 0, 12, "target.txt", 6);
    run("log42:2", 0, 7, "log42", 6);
    run("target.txt(2)", 0, 13, "target.txt", 6);
    run("target.txt:2:6.", 0, 15, "target.txt", 13);
    run("target.txt:2:4\tignored", 0, 22, "target.txt", 9);
    run("target.txt:2:4\nignored", 0, 22, "target.txt", 9);
    run("prefix target.txt(2,4): warning", 10, 10, "target.txt", 9);
    run("prefix target.txt(2,4): warning", 20, 20, "target.txt", 9);
    run("target.txt(2,6)", 14, 14, "target.txt", 13);
    std::ofstream(folder / "log42(2,4)", std::ios::binary) << contents;
    run("log42(2,4)", 1, 1, "log42(2,4)", 0);
    std::ofstream(folder / "log42(2,4).txt", std::ios::binary) << contents;
    run("log42(2,4).txt", 1, 1, "log42(2,4).txt", 0);
    run("log42(2,4).txt", 12, 12, "log42(2,4).txt", 0);
    std::ofstream(folder / "42", std::ios::binary) << contents;
    run("target.txt,42", 12, 12, "42", 0);
    run("prefix target.txt:2:4 suffix", 10, 10, "target.txt", 9);
    std::filesystem::create_directory(folder / "logs(test");
    std::ofstream(folder / "logs(test" / "target.txt", std::ios::binary) << contents;
    run("logs(test/target.txt", 12, 12, "target.txt", 0);
    run("[alt](./target.txt)", 12, 12, "target.txt", 0);
    run("[a](./)[b](./target.txt)", 16, 16, "target.txt", 0);
    run("[alt](target.txt)", 6, 6, "target.txt", 0);
    std::ofstream(folder / "selected target.txt", std::ios::binary) << contents;
    run("[alt](<selected target.txt> 'title')", 18, 18, "selected target.txt", 0);
    run("[alt](selected%20target.txt)", 10, 10, "selected target.txt", 0);
    run("[alt](selected%20target.txt(2,4))", 10, 10, "selected target.txt", 9);
    run("[alt](selected%20target.txt:2:6)", 10, 10, "selected target.txt", 13);
    run("[alt](./%E7%9B%AE%E6%A0%87%20file.txt:2)", 15, 15, "目标 file.txt", 6);
    run("[alt](./%E7%9B%AE%E6%A0%87%20file.txt)", 15, 15, "目标 file.txt", 0);
    std::ofstream(folder / "selected%20target.txt", std::ios::binary) << contents;
    run("[alt](selected%20target.txt)", 10, 10, "selected%20target.txt", 0);
    run("[alt](selected%20target.txt:2:4)", 10, 10, "selected%20target.txt", 9);
    run("[alt](./target.txt \"Read more\")", 9, 9, "target.txt", 0);
    run("[a](log42)[b](target.txt(2,4))", 18, 18, "target.txt", 9);
    for (const std::string filename : {",log42", "log42;"}) {
        std::ofstream(folder / filename, std::ios::binary) << contents;
        run(wxString::FromUTF8(filename), 0, filename.size(), filename, 0);
        run(wxString::FromUTF8(filename + ":2"), 0, filename.size() + 2, filename, 6);
    }
    run("\"log42;\"", 0, 8, "log42;", 0);
    run("  ',log42:2'  ", 0, 14, ",log42", 6);
    std::ofstream(folder / ";", std::ios::binary) << contents;
    run(";", 0, 1, ";", 0);
    run("',log42':2:4", 0, 12, ",log42", 9);
    FavoriteTargets(folder);
#ifndef __WXMSW__
    std::ofstream(folder / "note", std::ios::binary) << contents;
    std::ofstream(folder / "note.", std::ios::binary) << contents;
    run("note.", 0, 5, "note.", 0);
    std::ofstream(folder / "note ", std::ios::binary) << contents;
    run("note ", 0, 5, "note ", 0);
    const auto real = folder / "actual";
    std::filesystem::create_directories(real / "child");
    std::filesystem::create_directory_symlink(real / "child", folder / "alias");
    std::ofstream(real / "through-link.txt", std::ios::binary) << contents;
    std::ofstream(folder / "through-link.txt", std::ios::binary) << "wrong file";
    const wxString linked = "alias/../through-link.txt";
    run(linked, 0, linked.size(), "through-link.txt", 0);
    wxSetEnv("WXNOTEPAD_OPEN_ALIAS", TestFiles::Filename(folder / "alias"));
    const wxString expanded = "$WXNOTEPAD_OPEN_ALIAS/../through-link.txt";
    run(expanded, 0, expanded.size(), "through-link.txt", 0);
#endif
    run("target.cpp", 0, 10, "target.cpp", 0);
    {
        const TurkishCtype locale;
        TestFiles::WriteBytes(folder / "target.FCGI", contents);
        run("target.FCGI", 0, 11, "target.FCGI", 0);
    }
    run("name)", 0, 5, "name)", 0);
    const auto quoted = "  '" + TestFiles::Filename(folder / NativePath(wxString::FromUTF8("目标 file.txt"))) + "'  ";
    run(quoted, 0, static_cast<intptr_t>(quoted.utf8_string().size()), "目标 file.txt", 0);
    run(wxString::FromUTF8("目标 file.txt"), 3, 3, "目标 file.txt", 0, true);
    run("log42\ntarget.txt\nlo", 8, 8, "target.txt", 0, true);
    wxSetEnv("WXNOTEPAD_OPEN_DIR", TestFiles::Filename(folder));
#ifdef __WXMSW__
    const wxString variable = "%WXNOTEPAD_OPEN_DIR%/target.txt";
#else
    const wxString variable = "$WXNOTEPAD_OPEN_DIR/target.txt";
#endif
    run(variable, 0, static_cast<intptr_t>(variable.utf8_string().size()), "target.txt", 0);
#ifdef __WXMSW__
    // Both files exist. Only the first apparent UTF-8 character is literal CP1252.
    TestFiles::OpenEmptyAnsi(frame, folder / "native.txt", FileEncoding::Windows1252);
    const auto input = wxString::FromUTF8("xéé.txt");
    const std::string expected = "x\u00c3\u00a9é.txt";
    TestFiles::WriteBytes(folder / NativePath(input), contents);
    TestFiles::WriteBytes(folder / NativePath(wxString::FromUTF8(expected)), contents);
    run(input, 5, 5, expected, 0, false, {{1, 3}});
    run(input, 9, 0, expected, 0, false, {{1, 3}});
#endif
    editor->Send(Message::SetSavePoint);
    const auto source = folder / "documents" / "links.md";
    TestFiles::WriteBytes(source, "source\n");
    TestFiles::WriteBytes(folder / "documents" / "other file.txt", contents);
    Require(frame->Open(TestFiles::Filename(source)).status == OpenStatus::Opened &&
                editor->Send(Message::GetLexer) == SCLEX_MARKDOWN,
            "open a Markdown source next to its linked file");
    run("[go](other%20file.txt:2:4)", 8, 8, "other file.txt", 9);
    run("[go](other%20file.txt)", 21, 5, "other file.txt", 0);
    editor->Send(Message::SetSavePoint);
    Require(frame->Open(TestFiles::Filename(folder / "documents" / "parent.txt")).status == OpenStatus::Opened,
            "relative-target source opens in its own directory");
    run("doc-only.txt", 0, 12, "doc-only.txt", 0);
    run("cwd-only.txt", 0, 12, "cwd-only.txt", 0);
    std::puts("PASS: native file targets, original location shapes, Unicode, selected boundaries, "
              "caret/Markdown/hotspot and native environment");
}
void Anchor(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const int open = frame->GetMenuBar()->FindMenuItem("Tools", "Open File, Folder, Link, etc.");
    Require(open != wxNOT_FOUND, "Tools selection action must exist");
    const int folder = frame->GetMenuBar()->FindMenuItem("File", "Open Containing Folder");
    Require(folder != wxNOT_FOUND, "File containing-folder action must exist");
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(!frame->GetMenuBar()->FindItem(open)->IsEnabled() && !frame->GetMenuBar()->FindItem(folder)->IsEnabled(),
            "empty untitled document disables original path actions");
    const std::string text = "#target\n<element id=\"target\">\n<a name='target'>\n";
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(text.c_str()));
    editor->Send(Message::EmptyUndoBuffer);
    editor->Send(Message::SetSavePoint);
    editor->Send(Message::SetSel, 0, 7);
    NativeSearch::Command(frame, open);
    TestEditor::RequireSelection(editor, 33, 46, "name anchor precedes id anchor in original search order");
    editor->Send(Message::SetSel, 3, 3);
    NativeSearch::Command(frame, open);
    TestEditor::RequireSelection(editor, 33, 46, "caret-local anchor uses original target extraction");
    Require(TestEditor::Text(frame) == text && !editor->Send(Message::GetModify) && !editor->Send(Message::CanUndo),
            "anchor action preserves all text and history");
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("#target\n<element id=\"target\">\n"));
    editor->Send(Message::SetSel, 0, 7);
    NativeSearch::Command(frame, open);
    TestEditor::RequireSelection(editor, 17, 28, "id anchor is used when no name anchor exists");
    const std::string similar =
        "#target\n<a data-name='target'>\n<a name='target-extra'>\n<i id=targeted>\n<i id='Target'>\n<i ID=target>";
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(similar.c_str()));
    editor->Send(Message::SetSel, 0, 7);
    NativeSearch::Command(frame, open);
    const auto attribute = static_cast<intptr_t>(similar.find("ID=target"));
    TestEditor::RequireSelection(editor, attribute, attribute + 9,
                                 "anchor navigation selects the exact attribute and ID");
    for (const auto& [fragment, id] :
         {std::pair{"%E4%B8%AD%e6%96%87", "中文"}, std::pair{"one%20two", "one two"},
          std::pair{"part%2Btwo%2E", "part+two."}, std::pair{"one%2520two", "one%20two"}}) {
        const auto link = std::string("[go](#") + fragment + ")\n<a id='wrong'>\n<i id='" + id + "'>";
        editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(link.c_str()));
        editor->Send(Message::GotoPos, link.find('%'));
        Require(frame->OpenSelection(true), "handle a percent-encoded local fragment");
        TestEditor::RequireSelection(editor, link.rfind("id="), link.size() - 1,
                                     "local fragments decode percent-encoded UTF-8 and punctuation once");
    }
    struct AnchorCase {
        const char* fragment;
        const char* unrelated;
        const char* attribute;
    };
    for (const auto& item : {AnchorCase{"part%20two", "name=part two", "id='part two'"},
                             AnchorCase{"%27part%27", "name='part'", R"(id="'part'")"},
                             AnchorCase{"%22part%22", R"(name="part")", R"(id='"part"')"},
                             AnchorCase{"part%3Etwo", "name=part>two", "id='part>two'"}}) {
        const auto link =
            std::string("[go](#") + item.fragment + ")\n<a " + item.unrelated + ">\n<i " + item.attribute + ">";
        editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(link.c_str()));
        editor->Send(Message::GotoPos, link.find('%'));
        Require(frame->OpenSelection(true), "open a local fragment containing attribute delimiters");
        TestEditor::RequireSelection(editor, link.rfind("id="), link.size() - 1,
                                     "a decoded fragment must match one complete attribute value");
    }
    const std::string literal = "#part%20two\n<a name='part two'>\n<i id='part%20two'>";
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(literal.c_str()));
    editor->Send(Message::SetSel, 0, literal.find('\n'));
    Require(frame->OpenSelection(true), "resolve a literal percent sign in an ID");
    TestEditor::RequireSelection(editor, literal.find("id="), literal.size() - 1, "literal IDs precede decoding");
    for (const std::string fragment : {"#part%00suffix", "#part%ff", "#part%"}) {
        const auto link = fragment + "\n<i id='part'>";
        editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(link.c_str()));
        editor->Send(Message::SetSel, 0, fragment.size());
        Require(frame->OpenSelection(true), "ignore malformed local fragments");
        TestEditor::RequireSelection(editor, 0, fragment.size(), "a malformed escape cannot match a truncated ID");
    }
    const auto embedded = std::string("[go](#part") + '\0' + "suffix)\n<i id='part'>";
    editor->Send(Message::ClearAll);
    editor->Send(Message::AddText, embedded.size(), reinterpret_cast<intptr_t>(embedded.data()));
    for (const auto caret : {embedded.find("part"), embedded.find("suffix")}) {
        editor->Send(Message::GotoPos, caret);
        Require(frame->OpenSelection(true), "ignore an embedded NUL in a Markdown target");
        TestEditor::RequireSelection(editor, caret, caret, "an embedded NUL cannot shorten a destination");
    }
    const auto end = embedded.find(')');
    editor->Send(Message::SetSel, end, embedded.find('#'));
    Require(frame->OpenSelection(true), "ignore an embedded NUL in a selected link");
    TestEditor::RequireSelection(editor, end, embedded.find('#'), "retain the selected malformed destination");
    editor->Send(Message::SetSel, embedded.find('#'), embedded.find("suffix") + 1);
    Require(frame->OpenSelection(true), "ignore a selected text fragment containing a NUL");
    TestEditor::RequireSelection(editor, embedded.find('#'), embedded.find("suffix") + 1,
                                 "plain selected text cannot resolve a truncated anchor");
    for (const std::string name : {"part:two", "part@two", "part:", "part;", "part."}) {
        const auto fragment = "#" + name + "\n<i id='" + name + "'>";
        editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(fragment.c_str()));
        const auto start = static_cast<intptr_t>(fragment.find("id="));
        for (const bool containingFolder : {true, false}) {
            editor->Send(Message::SetSel, 0, static_cast<intptr_t>(name.size() + 1));
            Require(frame->OpenSelection(containingFolder), "local fragment handled without a desktop handler");
            TestEditor::RequireSelection(editor, start, static_cast<intptr_t>(fragment.size() - 1),
                                         "URI punctuation is part of the local anchor");
        }
    }
    for (const std::string name : {"https://example.invalid/page", "www.example.invalid", "part/https://host/next"}) {
        const auto source = "See #" + name + "\n<i id='" + name + "'>";
        TestEditor::ResetStream(editor, source.c_str());
        for (const auto pos : {source.find('#'), source.find('\n') - 1}) {
            editor->Send(Message::GotoPos, pos);
            Require(frame->OpenSelection(true), "resolve a local anchor containing a highlighted URL");
            TestEditor::RequireSelection(editor, source.rfind("id="), source.size() - 1,
                                         "a highlighted URL inside a fragment keeps the leading hash");
        }
    }
    for (const std::string link : {"  '#part;'  ", "<#part;>", " #part; "}) {
        const auto source = link + "\n<i id='part'>\n<i id='part;'>";
        editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(source.c_str()));
        editor->Send(Message::SetSel, 0, static_cast<intptr_t>(link.size()));
        NativeSearch::Command(frame, open);
        TestEditor::RequireSelection(editor, static_cast<intptr_t>(source.rfind("id=")),
                                     static_cast<intptr_t>(source.size() - 1),
                                     "outer delimiters preserve punctuation inside a local fragment");
    }
    const std::string markdown = "[one](#first)[two](#part(2))\n<i id='part(2)'>";
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(markdown.c_str()));
    editor->Send(Message::GotoPos, markdown.find("part"));
    NativeSearch::Command(frame, open);
    TestEditor::RequireSelection(editor, markdown.find("id="), markdown.size() - 1,
                                 "a Markdown fragment resolves locally with balanced parentheses");
    constexpr int incompleteLinks = 32'000;
    std::string longLine;
    for (int i = 0; i < incompleteLinks; ++i)
        longLine += "](";
    longLine += "[go](#target)\n<i id='target'>";
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(longLine.c_str()));
    editor->Send(Message::GotoPos, longLine.find("target"));
    Require(frame->OpenSelection(true), "resolve a fragment after incomplete links");
    TestEditor::RequireSelection(editor, longLine.rfind("id="), longLine.size() - 1,
                                 "an incomplete prefix cannot hide a complete Markdown destination");
    for (const std::string prefix : {"[bad](<#open ", "[bad](<#open\\>text ", "[dir](<#path\\>) "}) {
        const auto link = prefix + "[go](<#part;two>)\n<i id='part'>\n<i id='part;two'>";
        editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(link.c_str()));
        for (const auto caret : {link.find("part"), link.find("two")}) {
            editor->Send(Message::GotoPos, caret);
            Require(frame->OpenSelection(true), "resolve a bracketed link after an earlier opening bracket");
            TestEditor::RequireSelection(editor, link.rfind("id="), link.size() - 1,
                                         "an earlier angle bracket cannot consume the current destination");
        }
    }
    for (const auto& [destination, id] :
         {std::pair{R"(#path\)", R"(path\)"}, std::pair{R"(#path\>item\)", R"(path>item\)"},
          std::pair{R"(#path\<item\>)", "path<item>"}}) {
        const auto link = std::string("[go](<") + destination + ">)\n<i id='" + id + "'>";
        editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(link.c_str()));
        editor->Send(Message::GotoPos, link.find("path"));
        Require(frame->OpenSelection(true), "resolve a bracketed target with escaped characters");
        TestEditor::RequireSelection(editor, link.rfind("id="), link.size() - 1,
                                     "a trailing backslash preserves escaped angle brackets inside the target");
    }
    for (const auto& [destination, id] :
         {std::pair{"#part](#inner)", "part](#inner)"}, std::pair{"<#part](#inner)>", "part](#inner)"},
          std::pair{"<#part](#inner>", "part](#inner"}, std::pair{R"(#part\((#inner))", "part((#inner)"}}) {
        const auto link =
            std::string("[one](#first)[two](") + destination + " 'title')\n<i id='inner'>\n<i id='" + id + "'>";
        editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(link.c_str()));
        for (const auto caret : {link.find("part"), link.find("inner")}) {
            editor->Send(Message::GotoPos, caret);
            Require(frame->OpenSelection(true), "resolve a fragment containing a link delimiter");
            TestEditor::RequireSelection(editor, link.rfind("id="), link.size() - 1,
                                         "a literal ]( inside the destination does not begin another link");
        }
    }
    for (const auto& [destination, id] :
         {std::pair{R"(#part\)two)", "part)two"}, std::pair{R"(#part\(two)", "part(two"},
          std::pair{R"(#part\(two\))", "part(two)"}, std::pair{R"(#part(two\)more))", "part(two)more)"}}) {
        const auto link = std::string("[go](") + destination + " 'title')\n<i id='" + id + "'>";
        editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(link.c_str()));
        for (const auto pos : {link.find("part"), link.find("two")}) {
            editor->Send(Message::GotoPos, pos);
            Require(frame->OpenSelection(true), "handle a local Markdown fragment");
            TestEditor::RequireSelection(editor, link.find("id="), link.size() - 1,
                                         "escaped parentheses are literal parts of the Markdown destination");
        }
    }
    const std::string titled = "[go](#part;two 'section')\n<i id='part;two'>";
    for (const std::string suffix : {";", ".", ","}) {
        const auto link = "[go](#part" + suffix + ")\n<i id='part'>";
        editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(link.c_str()));
        const auto caret = link.find("part");
        editor->Send(Message::GotoPos, caret);
        Require(frame->OpenSelection(true), "handle an unmatched Markdown fragment locally");
        TestEditor::RequireSelection(editor, caret, caret, "unmatched fragments cannot fall back to shorter IDs");
    }
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(titled.c_str()));
    for (const auto caret : {titled.find("part"), titled.find("two")}) {
        editor->Send(Message::GotoPos, caret);
        NativeSearch::Command(frame, open);
        TestEditor::RequireSelection(editor, titled.find("id="), titled.size() - 1,
                                     "Markdown keeps punctuation inside the fragment and excludes the link title");
    }
    for (const std::string destination : {"<#part;two>", "  #part;two  ", "  <#part;two>  \"title\""}) {
        const auto link = "[go](" + destination + ")\n<i id='part;two'>";
        editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(link.c_str()));
        editor->Send(Message::GotoPos, link.find("two"));
        NativeSearch::Command(frame, open);
        TestEditor::RequireSelection(editor, link.find("id="), link.size() - 1,
                                     "angle brackets and surrounding whitespace delimit the Markdown destination");
    }
    editor->Send(Message::SetSavePoint);
    const auto path = Directory() / "anchors.md";
    const std::string highlighted = "[see](#part;)\n<i id='part'>";
    TestFiles::WriteBytes(path, highlighted);
    Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                editor->Send(Message::GetLexer) == SCLEX_MARKDOWN,
            "open a Markdown source with its actual link styling");
    editor->Send(Message::Colourise, 0, -1);
    const auto offset = highlighted.find("part");
    editor->Send(Message::GotoPos, offset);
    const auto style = editor->Send(Message::GetStyleIndexAt, offset);
    Require(editor->Send(Message::StyleGetHotSpot, style), "the Markdown destination is a native hotspot");
    Require(frame->OpenSelection(true), "handle a styled Markdown fragment locally");
    TestEditor::RequireSelection(editor, offset, offset, "a styled Markdown link cannot select a shorter anchor");
    const auto first = highlighted.find('#');
    const auto last = highlighted.find(')');
    for (const bool reversed : {false, true}) {
        const auto anchor = reversed ? last : first;
        const auto caret = reversed ? first : last;
        editor->Send(Message::SetSel, anchor, caret);
        Require(frame->OpenSelection(true), "handle an explicitly selected Markdown fragment locally");
        TestEditor::RequireSelection(editor, anchor, caret, "the selected destination keeps its trailing semicolon");
    }
    editor->Send(Message::SetSel, first, last - 1);
    Require(frame->OpenSelection(true), "a partial selection still requests only the selected anchor");
    TestEditor::RequireSelection(editor, highlighted.find("id="), highlighted.size() - 1,
                                 "a shorter explicit selection can resolve a different anchor");
    std::puts("PASS: native selection action, name/id anchor priority, source state and original menu availability");
}
void DesktopTargetCase(EditorFrame* frame, const std::string& input, const std::string& expected, intptr_t caret = -1,
                       intptr_t anchor = -1) {
    auto* editor = frame->Editor();
    const auto marker = Directory() / "desktop-received";
    std::filesystem::remove(marker);
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(input.c_str()));
    if (anchor < 0) anchor = caret < 0 ? 0 : caret;
    if (caret < 0) caret = std::ssize(input);
    editor->Send(Message::SetSel, anchor, caret);
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Tools", "Open File, Folder, Link, etc."));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!std::filesystem::exists(marker) && std::chrono::steady_clock::now() < deadline) {
        wxYield();
        wxMilliSleep(10);
    }
    Require(std::filesystem::exists(marker), "desktop association must receive the target through a real child");
    const auto received = PublishedTargetBytes(marker);
    if (received != expected + "\n")
        std::println(stderr, "desktop received [{}] expected [{}]", received.c_str(), expected.c_str());
    Require(received == expected + "\n", "desktop association receives exact independently specified target");
    Require(TestEditor::Text(frame) == input, "desktop action preserves source bytes");
    TestEditor::RequireSelection(editor, anchor, caret, "desktop action preserves source selection");
    std::println("PASS: desktop input {} -> {}", input.c_str(), expected.c_str());
}
void MailTargets(EditorFrame* frame) {
    DesktopTargetCase(frame, "reader@example.invalid", "mailto:reader@example.invalid");
    DesktopTargetCase(frame, "mailto:reader@example.invalid?subject=test%20value",
                      "mailto:reader@example.invalid?subject=test%20value");
    std::puts("PASS: real mailto handler preserves bare email and explicit mail URI bytes");
}
void CheckSchemeBounds(EditorFrame* frame) {
    constexpr auto link = std::to_underlying(Scintilla::IndicatorNumbers::Link);
    auto* editor = frame->Editor();
    bool correct = true;
    for (const int length : {1, 2, 3, 30, 31, 32, 33, 64}) {
        const auto address = std::string(length, 'a') + "://host/first,second";
        for (const auto& prefix : {std::string{}, std::string{"See "}, std::string{"https://example.invalid "}}) {
            const auto input = prefix + address;
            const auto first = static_cast<intptr_t>(prefix.size());
            const auto caret = first + length + 4;
            TestEditor::ResetStream(editor, input.c_str(), caret, caret);
            Require(frame->OpenSelection(true), "resolve the indicator without shell dispatch");
            const bool marked = editor->Send(Message::IndicatorValueAt, link, caret);
            const auto start = editor->Send(Message::IndicatorStart, link, caret);
            const auto end = editor->Send(Message::IndicatorEnd, link, caret);
            const bool valid = length >= 2 && length <= 32;
            if (marked != valid || (marked && (start != first || end != std::ssize(input)))) {
                std::println(stderr, "scheme length {} at {} marked={} span={}..{}", length, first, marked, start, end);
                correct = false;
            }
        }
    }
    Require(correct, "measure only the scheme name and never turn a long name into a different short scheme");
}
void DesktopTarget(EditorFrame* frame, const wxString& scheme, const wxString& extension,
                   bool standardSchemes = false) {
    const auto run = [frame](const std::string& input, const std::string& expected, intptr_t caret = -1) {
        DesktopTargetCase(frame, input, expected, caret);
    };
    const auto protocol = scheme.utf8_string();
    // Exercise a plain-text command before the event loop can paint the new URL.
    auto* editor = frame->Editor();
    CheckSchemeBounds(frame);
    const auto address = protocol + "://host/path(one)";
    const auto sentence = "See (" + address + ").";
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(sentence.c_str()));
    const auto first = sentence.find(address);
    editor->Send(Message::SetSel, first, first);
    Require(frame->OpenSelection(true), "check a URL without opening a browser");
    constexpr auto link = std::to_underlying(Scintilla::IndicatorNumbers::Link);
    Require(editor->Send(Message::IndicatorValueAt, link, first) &&
                editor->Send(Message::IndicatorStart, link, first) == static_cast<intptr_t>(first) &&
                editor->Send(Message::IndicatorEnd, link, first) == static_cast<intptr_t>(first + address.size()),
            "the command resolves a complete plain-text URL before paint");
    run(protocol + "://host:4321/path%20name", protocol + "://host:4321/path%20name");
    run("[" + protocol + "://[2001:db8::1]/path]next", protocol + "://[2001:db8::1]/path", 3);
    const auto nested = protocol + "://host/one," + protocol + "://host/two";
    run(nested + "\tmore", nested, std::ssize(nested));
    run(nested, nested, std::ssize(nested));
    const auto parameters = protocol + "://host/one;v=2";
    run(parameters + "\r\nnext", parameters, std::ssize(parameters));
    run(parameters + " after", parameters, std::ssize(parameters));
    run("[alt](" + protocol + "://host/selected%20target.txt)", protocol + "://host/selected%20target.txt", 12);
    run(protocol + "://host/path(one)", protocol + "://host/path(one)");
    run(sentence, address, 10);
    run(protocol + "://host/one,two).", protocol + "://host/one,two", 5);
    run("[alt](" + protocol + "://host/path(one))", protocol + "://host/path(one)", 12);
    run("[alt](" + protocol + "://host/page\nunrelated)", protocol + "://host/page", 12);
    run("[alt](" + protocol + "://host/path;v=2 \"Read more\")", protocol + "://host/path;v=2", 12);
    run("[alt](" + protocol + "://host/path; \"Read more\").", protocol + "://host/path;", 12);
    run("[alt](<" + protocol + "://host/end.>)", protocol + "://host/end.", 12);
    run("[alt](" + protocol + "://host/?q=one,two,)", protocol + "://host/?q=one,two,", 12);
    run("prefix(" + protocol + "://host/target", protocol + "://host/target");
    if (standardSchemes) {
        run("https://example.invalid:4321/path%20name", "https://example.invalid:4321/path%20name");
        run("https://example.invalid/path(one)", "https://example.invalid/path(one)");
        run("[alt](https://example.invalid/path(one))", "https://example.invalid/path(one)", 12);
        run("prefix(https://example.invalid/target", "https://example.invalid/target");
        run("//example.invalid/path%20name", "http://example.invalid/path%20name");
        const std::string mail = "mailto:reader@example.invalid?body=https://other.invalid/Page";
        run(mail, mail, mail.find("other"));
        DesktopTargetCase(frame, mail, "https://other.invalid/Page", std::ssize(mail), mail.find("https"));
        const std::string relative = "//example.invalid/next?url=https://other.invalid/page";
        run(relative, "http:" + relative);
        const auto sentenceWithLink = "See " + relative + " here";
        run(sentenceWithLink, "http:" + relative, sentenceWithLink.find("other"));
        run("//https://other.invalid/page", "https://other.invalid/page", 6);
        run("www.example.invalid/next?url=https://other.invalid/page",
            "http://www.example.invalid/next?url=https://other.invalid/page");
        const std::string mixed = "WwW.example.invalid/Next?url=https://other.invalid/Page";
        run(mixed, "http://" + mixed);
        run(mixed, "http://" + mixed, mixed.find("other"));
        run("WWW.example.invalid:1234/Path?q=A@B", "http://WWW.example.invalid:1234/Path?q=A@B");
        run("www.example.invalid/path", "http://www.example.invalid/path");
        run("www.example.invalid:1234/path?q=a@b", "http://www.example.invalid:1234/path?q=a@b");
        run("www.reader@example.invalid", "mailto:www.reader@example.invalid");
        MailTargets(frame);
        std::puts(
            "PASS: real standard-scheme handlers preserve explicit URLs, Markdown, mail, www and relative protocols");
    }
    const auto unsupported = NativePath("external" + extension);
    std::ofstream(Directory() / unsupported) << "owned unsupported target\n";
    const auto file = TestFiles::Filename(Directory() / unsupported);
    run(file.utf8_string(), file.utf8_string());
#ifdef __WXGTK__
    const auto directory = TestFiles::Filename(Directory() / "documents");
    run(directory.utf8_string(), directory.utf8_string());
#endif
    const auto marker = Directory() / "desktop-received";
    std::filesystem::remove(marker);
    const auto uri = protocol + "://host/has-no-containing-folder";
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(uri.c_str()));
    editor->Send(Message::SetSel, 0, static_cast<intptr_t>(uri.size()));
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Tools", "Open Containing Folder"));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (!std::filesystem::exists(marker) && std::chrono::steady_clock::now() < deadline) {
        wxYield();
        wxMilliSleep(10);
    }
    Require(!std::filesystem::exists(marker), "Open Containing Folder must not launch a URI handler");
    TestEditor::RequireSelection(editor, 0, static_cast<intptr_t>(uri.size()), "a non-file retains its selection");
    std::puts("PASS: controlled real desktop handlers preserve URI ports, encoding and unsupported files");
}
#ifdef __WXMSW__
void PublishExplorerRequest(const std::filesystem::path& path, const std::string& bytes) {
    auto staging = path;
    staging += ".tmp";
    std::ofstream output;
    output.exceptions(std::ios::badbit | std::ios::failbit);
    output.open(staging, std::ios::binary);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    output.close();
    // The observer must never see the final name while its writer is open.
    std::filesystem::rename(staging, path);
}
void PublishedExplorerRequest() {
    const auto path = Directory() / "request-publication.check";
    auto staging = path;
    staging += ".tmp";
    const std::string bytes = "directory/目标\n\n1234\ncancelled\n";
    const auto raw =
        CreateFileW(staging.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    Require(raw != INVALID_HANDLE_VALUE, "owned request staging lock must open");
    std::unique_ptr<void, decltype(&CloseHandle)> lock(raw, &CloseHandle);
    bool rejected = false;
    try {
        PublishExplorerRequest(path, bytes);
    } catch (const std::ios_base::failure&) {
        rejected = true;
    }
    Require(rejected && !std::filesystem::exists(path), "failed staging write must not publish a request name");
    lock.reset();
    std::filesystem::remove(staging);
    PublishExplorerRequest(path, bytes);
    Require(!std::filesystem::exists(staging) && TestFiles::Bytes(path) == bytes,
            "closed request publication must preserve the complete UTF-8 payload and empty item line");
    std::puts("PASS: closed staging publishes exact request bytes and failed staging leaves no request");
}
void PublishedAcknowledgement() {
    const auto root = Directory();
    const auto staging = root / "acknowledgement.tmp";
    const auto done = root / "acknowledgement.ready";
    TestFiles::WriteBytes(staging, "ok\n");
    const auto raw = CreateFileW(staging.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Require(raw != INVALID_HANDLE_VALUE, "owned marker rename handle must open");
    const std::unique_ptr<void, decltype(&CloseHandle)> rename(raw, &CloseHandle);
    const auto destination = done.wstring();
    const auto nameBytes = static_cast<DWORD>(destination.size() * sizeof(wchar_t));
    std::vector<unsigned char> storage(sizeof(FILE_RENAME_INFO) + nameBytes);
    auto* information = reinterpret_cast<FILE_RENAME_INFO*>(storage.data());
    information->ReplaceIfExists = FALSE;
    information->RootDirectory = nullptr;
    information->FileNameLength = nameBytes;
    std::memcpy(information->FileName, destination.data(), nameBytes);
    Require(SetFileInformationByHandle(rename.get(), FileRenameInfo, information, static_cast<DWORD>(storage.size())),
            "owned marker must publish while its rename handle remains open");
    Require(std::filesystem::exists(done), "published marker name must already be visible");
    Require(NativePublishedFile::Read(done) == "ok\n",
            "published acknowledgement must be readable before the rename handle closes");
    Require(PublishedTargetBytes(done) == "ok\n",
            "published target payload must be readable before the publication rename handle closes");
    std::puts("PASS: exact acknowledgement bytes while its publication DELETE handle remains open");
}
void WaitExplorerRequests(const std::filesystem::path& root, std::initializer_list<int> requests) {
    const auto finished = [&] {
        for (const int request : requests)
            if (!std::filesystem::exists(root / ("folder-done-" + std::to_string(request)))) return false;
        return true;
    };
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (!finished() && std::chrono::steady_clock::now() < deadline) {
        wxYield();
        wxMilliSleep(10);
    }
    Require(finished(), "pending Explorer requests must complete within the original acknowledgement deadline");
    for (const int request : requests)
        Require(NativePublishedFile::Read(root / ("folder-done-" + std::to_string(request))) == "ok\n",
                "pending request acknowledgement must retain its exact bytes");
}
void PendingFolderTargets(EditorFrame* frame, int& request) {
    const auto root = Directory();
    const auto prepare = [&](const char* directory, bool cancelled) {
        const auto parent = root / directory;
        std::filesystem::create_directory(parent);
        std::ofstream(parent / "target.txt") << "owned pending target\n";
        const auto target = TestFiles::Filename(parent / "target.txt");
        const auto bytes = TestFiles::Filename(parent).utf8_string() + "\n" + target.utf8_string() + "\n" +
                           std::to_string(GetCurrentProcessId()) + "\n" + (cancelled ? "cancelled\n" : "");
        PublishExplorerRequest(root / ("folder-request-" + std::to_string(++request)), bytes);
        return target;
    };
    const auto first = prepare("pending-first", false);
    const int firstRequest = request;
    const auto second = prepare("pending-second", false);
    const int secondRequest = request;
    for (const auto& path : {first, second}) {
        const auto text = path.utf8_string();
        frame->Editor()->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(text.c_str()));
        frame->Editor()->Send(Message::SetSel, 0, static_cast<intptr_t>(text.size()));
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        // Keep both explicit menu requests pending before returning to the loop.
        NativeSearch::ActivateCommand(frame, frame->GetMenuBar()->FindMenuItem("Tools", "Open Containing Folder"));
    }
    const auto responsive = std::make_shared<bool>(false);
    frame->CallAfter([responsive] { *responsive = true; });
    WaitExplorerRequests(root, {firstRequest, secondRequest});
    Require(*responsive, "the GUI loop must continue servicing callbacks while folder requests are pending");
    std::puts("PASS: two explicit native menu requests coexist while the GUI remains responsive");

    const auto cancelledPath = prepare("cancelled-owner", true);
    auto* cancelled = new EditorFrame;
    wxWeakRef<EditorFrame> weak(cancelled);
    Require(cancelled->Open(cancelledPath).status == OpenStatus::Opened, "cancellation source must open normally");
    cancelled->Show();
    cancelled->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    NativeSearch::ActivateCommand(cancelled, cancelled->GetMenuBar()->FindMenuItem("File", "Open Containing Folder"));
    cancelled->Destroy();
    WaitExplorerRequests(root, {request});
    Require(!weak, "closed native owner must be destroyed while the surviving source loop continues");
    std::puts("PASS: destroying the owner cancels pending selection and leaves the other frame usable");
}
#endif
void FolderTarget(EditorFrame* frame) {
    const auto root = Directory();
#ifdef __WXMSW__
    int request = 0;
    const auto run = [&](const std::filesystem::path& item, const char* menu, bool openDirectory = false) {
        ++request;
        const auto target = TestFiles::Filename(item);
        APTTYPE apartment{};
        APTTYPEQUALIFIER qualifier{};
        const auto apartmentResult = CoGetApartmentType(&apartment, &qualifier);
        std::printf("BEGIN: native Explorer request %d directory=%d target=%s cwd=%s\n", request, openDirectory,
                    target.utf8_str().data(), wxGetCwd().utf8_str().data());
        std::printf(
            "Native Explorer caller pid=%lu thread=%lu com_result=%08lx apartment=%d qualifier=%d attributes=%08lx\n",
            GetCurrentProcessId(), GetCurrentThreadId(), static_cast<unsigned long>(apartmentResult),
            static_cast<int>(apartment), static_cast<int>(qualifier), GetFileAttributesW(target.wc_str()));
        PublishExplorerRequest(root / ("folder-request-" + std::to_string(request)),
                               (openDirectory ? target : wxFileName(target).GetPath()).utf8_string() + "\n" +
                                   (openDirectory ? wxString{} : target).utf8_string() + "\n" +
                                   std::to_string(GetCurrentProcessId()) + "\n");
        NativeSearch::Command(frame,
                              frame->GetMenuBar()->FindMenuItem(menu, openDirectory ? "Open File, Folder, Link, etc."
                                                                                    : "Open Containing Folder"));
        const auto done = root / ("folder-done-" + std::to_string(request));
        const auto started = std::chrono::steady_clock::now();
        const auto deadline = started + std::chrono::seconds(20);
        while (!std::filesystem::exists(done) && std::chrono::steady_clock::now() < deadline) {
            wxYield();
            wxMilliSleep(10);
        }
        const bool acknowledged = std::filesystem::exists(done);
        const auto response = acknowledged ? NativePublishedFile::Read(done) : std::string{};
        if (!acknowledged || response != "ok\n") {
            const auto elapsed =
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
            std::fprintf(stderr,
                         "Explorer acknowledgement request=%d exists=%d elapsed_ms=%lld bytes=%zu hex=", request,
                         acknowledged, static_cast<long long>(elapsed.count()), response.size());
            for (const unsigned char byte : response)
                std::fprintf(stderr, "%02x", byte);
            std::fputc('\n', stderr);
        }
        Require(acknowledged && response == "ok\n",
                "native Explorer must display the owned directory and select the exact owned item");
    };
    run(root / "documents" / "parent.txt", "File");
    const std::string file = "target.txt:2:4";
    frame->Editor()->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(file.c_str()));
    frame->Editor()->Send(Message::SetSel, 0, static_cast<intptr_t>(file.size()));
    run(root / "target.txt", "Tools");
    const std::string directory = "documents/";
    frame->Editor()->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(directory.c_str()));
    frame->Editor()->Send(Message::SetSel, 0, static_cast<intptr_t>(directory.size()));
    run(root / "documents", "Tools");
    run(root / "documents", "Tools", true);
    const auto unicodeName = wxString::FromUTF8("目标, selected file.txt");
    std::ofstream(root / NativePath(unicodeName)) << "owned Unicode selection target\n";
    const auto unicodeInput = (unicodeName + ":2:4").utf8_string();
    frame->Editor()->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(unicodeInput.c_str()));
    frame->Editor()->Send(Message::SetSel, 0, static_cast<intptr_t>(unicodeInput.size()));
    run(root / NativePath(unicodeName), "Tools");
    Require(TestEditor::Text(frame) == unicodeInput, "Unicode folder action retains exact source bytes");
    TestEditor::RequireSelection(frame->Editor(), 0, static_cast<intptr_t>(unicodeInput.size()),
                                 "Unicode folder action retains source selection");
    PendingFolderTargets(frame, request);
#elif defined(__WXGTK__)
    const auto marker = root / "filemanager-received";
    const auto wait = [&] {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!std::filesystem::exists(marker) && std::chrono::steady_clock::now() < deadline) {
            wxYield();
            wxMilliSleep(10);
        }
        Require(std::filesystem::exists(marker), "native file manager must receive the selection request");
    };
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("File", "Open Containing Folder"));
    wait();
    Require(TestFiles::Bytes(marker) == "file://" + frame->DocumentPath().utf8_string() + "\n",
            "File containing folder requests selection of the named current document");
    std::filesystem::remove(marker);
    const std::string target = "target.txt:2:4";
    frame->Editor()->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(target.c_str()));
    frame->Editor()->Send(Message::SetSel, 0, static_cast<intptr_t>(target.size()));
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Tools", "Open Containing Folder"));
    wait();
    Require(TestFiles::Bytes(marker) == "file://" + TestFiles::Filename(root / "target.txt").utf8_string() + "\n",
            "selection containing folder requests the resolved file without its location suffix");
    std::ofstream(root / "filemanager-reject") << "reject";
    const auto checkFallback = [&](const char* menu, const std::filesystem::path& expected) {
        const auto fallback = root / "desktop-received";
        std::filesystem::remove(fallback);
        NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem(menu, "Open Containing Folder"));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!std::filesystem::exists(fallback) && std::chrono::steady_clock::now() < deadline) {
            wxYield();
            wxMilliSleep(10);
        }
        Require(std::filesystem::exists(fallback) &&
                    TestFiles::Bytes(fallback) == TestFiles::Filename(expected).utf8_string() + "\n",
                "desktop association opens the parent folder when item selection is unsupported");
    };
    checkFallback("File", root / "documents");
    const std::string directory = "documents/";
    frame->Editor()->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(directory.c_str()));
    frame->Editor()->Send(Message::SetSel, 0, static_cast<intptr_t>(directory.size()));
    checkFallback("Tools", root);
#endif
}
void NoopAndFailure(EditorFrame* frame, TargetFeedback& feedback) {
    auto* editor = frame->Editor();
    for (const std::string input : {"", "   ", "missing-target-name.txt", "'目标 file.txt'"}) {
        editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(input.c_str()));
        editor->Send(Message::EmptyUndoBuffer);
        editor->Send(Message::SetSavePoint);
        editor->Send(Message::SetSel, 3, 3);
        const auto caret = editor->Send(Message::GetCurrentPos);
        Require(frame->OpenSelection(), "original unsupported caret shapes remain a no-op");
        Require(TestEditor::Text(frame) == input && editor->Send(Message::GetCurrentPos) == caret &&
                    !editor->Send(Message::GetModify) && !editor->Send(Message::CanUndo),
                "no-op preserves source, caret and history");
    }
    const std::string target = "target.txt\n!";
    const auto executable = wxStandardPaths::Get().GetExecutablePath();
#ifdef __WXMSW__
    const auto moved = executable + ".moved";
    Require(wxRenameFile(executable, moved), "temporarily move only the owned copied executable");
#else
    const auto binary = std::filesystem::path(executable.utf8_string());
    const auto permissions = std::filesystem::status(binary).permissions();
    std::filesystem::permissions(binary, std::filesystem::perms::none);
#endif
    // No editor can launch here. Dropping a prefix would turn either
    // missing path into an attempt to open the real sibling target.txt.
    const auto missing = [&](const char* name) {
        editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(name));
        editor->Send(Message::SelectAll);
        return frame->OpenSelection();
    };
    const bool keptDirectory = missing("absent/target.txt:2:4");
    const bool keptName = missing("absent target.txt:2");
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(target.c_str()));
    editor->Send(Message::SetSel, 0, 10);
    const bool launched = frame->OpenSelection();
    const int before = feedback.shown;
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Tools", "Open File, Folder, Link, etc."));
#ifdef __WXMSW__
    const bool restored = wxRenameFile(moved, executable);
#else
    std::filesystem::permissions(binary, permissions);
    const bool restored = true;
#endif
    Require(restored && !launched && feedback.shown == before + 1,
            "failed executable startup is observable through both result and command feedback");
    Require(TestEditor::Text(frame) == target && editor->Send(Message::GetModify),
            "failed launch preserves dirty source bytes");
    TestEditor::RequireSelection(editor, 0, 10, "failed launch preserves source selection");
    Require(keptDirectory && keptName, "missing location targets must not open a different sibling file");
    std::puts("PASS: original no-op shapes and observable launch failure retain a usable source document");
}
void OpenChildDocument(EditorFrame* frame, const wxString& path, const std::optional<wxString>& caret) {
    long long line = 0, column = 0;
    if (caret) {
        const auto location = wxSplit(*caret, ',');
        Require(location.size() == 2 && location[0].ToLongLong(&line) && location[1].ToLongLong(&column),
                "child location uses real startup line,column syntax");
    }
    Require(frame->OpenRestartDocument(path, {}, {}, false, line, column).status == OpenStatus::Opened,
            "child reuses ordinary startup document loading");
}
class OpenTargetApp final : public wxApp {
    int result_ = 1;

public:
    bool OnInit() override {
        const bool standard = argc == 3 && wxString(argv[1]) == "--desktop-standards";
        const bool mail = argc == 3 && wxString(argv[1]) == "--desktop-mail-standards";
        if (standard || mail) wxSetEnv("WXNOTEPAD_OPEN_TARGET_ROOT", wxString(argv[2]));
        if (argc == 4 && wxString(argv[1]) == "--desktop-target")
            wxSetEnv("WXNOTEPAD_OPEN_TARGET_ROOT", wxString(argv[3]));
#ifdef __WXMSW__
        const auto log = Directory() / ("native-" + std::to_string(wxGetProcessId()));
        _wfreopen((log.wstring() + L".stdout.log").c_str(), L"wb", stdout);
        _wfreopen((log.wstring() + L".stderr.log").c_str(), L"wb", stderr);
#endif
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        std::println("BEGIN process {:d} argc={:d}", wxGetProcessId(), argc);
#ifdef __WXGTK__
        if (argc == 2 && wxString(argv[1]) == "--file-manager") {
            RunOwnedFileManager(Directory());
            return false;
        }
#endif
        if (argc >= 3 && wxString(argv[1]) == "--desktop-target") {
            std::ofstream(Directory() / ("received-" + std::to_string(wxGetProcessId()) + ".txt"), std::ios::binary)
                << wxString(argv[2]).utf8_string() << '\n';
            std::ofstream(Directory() / "desktop-received.tmp", std::ios::binary)
                << wxString(argv[2]).utf8_string() << '\n';
            std::filesystem::rename(Directory() / "desktop-received.tmp", Directory() / "desktop-received");
            std::exit(0);
        }
#ifdef __WXMSW__
        if (argc == 1) {
            try {
                PublishedAcknowledgement();
                PublishedExplorerRequest();
            } catch (const std::exception& error) {
                std::fprintf(stderr, "FAIL: %s\n", error.what());
                return false;
            }
        }
#endif
        auto* frame = new EditorFrame;
        const bool child = argc > 1 && wxString(argv[1]) == "--startup-file";
        if (child) {
            Require((argc == 3 || argc == 5) && (argc == 3 || wxString(argv[3]) == "--startup-caret"),
                    "child receives ordinary startup file and one-based caret arguments");
            OpenChildDocument(frame, argv[2], argc == 5 ? std::optional(wxString(argv[4])) : std::nullopt);
        }
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame, child, standard, mail](bool ready) {
            try {
                Require(ready, "native frame must be presented");
                if (child) {
                    Require(TestEditor::Text(frame) == "first\nabcd中文\nlast\n",
                            "child independently loads exact disk bytes");
                    if (wxFileName(frame->DocumentPath()).GetFullName() == "target.cpp")
                        Require(frame->Editor()->Send(Message::GetLexer) == SCLEX_CPP,
                                "ordinary startup retains delivered filename syntax classification");
                    std::ofstream(Directory() / "child-received.tmp", std::ios::binary)
                        << wxFileName(frame->DocumentPath()).GetFullName().utf8_string() << '\n'
                        << frame->Editor()->Send(Message::GetCurrentPos) << '\n';
                    std::filesystem::rename(Directory() / "child-received.tmp", Directory() / "child-received");
#ifdef __WXMSW__
                } else if (mail) {
                    TargetFeedback feedback;
                    OwnedTargetAssociations::RequireMailHandler();
                    MailTargets(frame);
                    Require(feedback.shown == 0, "successful mail commands must not report launch failure");
                } else if (standard) {
                    TargetFeedback feedback;
                    OwnedTargetAssociations associations;
                    associations.RequireStandardHandlers();
                    DesktopTarget(frame, associations.Scheme(), associations.Extension(), true);
                    Require(feedback.shown == 0, "successful standard commands must not report launch failure");
                    Require(associations.Remove(), "fresh owned native associations must be removed");
#endif
                } else {
                    TargetFeedback feedback;
                    Anchor(frame);
                    FileTarget(frame);
                    FolderTarget(frame);
#ifdef __WXMSW__
                    {
                        OwnedTargetAssociations associations;
                        DesktopTarget(frame, associations.Scheme(), associations.Extension());
                        Require(associations.Remove(), "fresh owned native associations must be removed");
                    }
#else
                    DesktopTarget(frame, "wx242", ".wx242", true);
#endif
                    Require(feedback.shown == 0, "successful commands must not report launch failure");
                    NoopAndFailure(frame, feedback);
                }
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
};
} // namespace
wxIMPLEMENT_APP(OpenTargetApp);
