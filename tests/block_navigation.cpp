#include "syntax_menu_helpers.h"
#include "syntax/syntax_catalog.h"
#include "diagnostics/print.h"
#include "native_key_helpers.h"
#include <array>
#include "native_fold_helpers.h"
#include "block_navigation_fixtures.h"
#include "file_helpers.h"
#include <cstdio>
#include <print>
#include <stdexcept>
#include <span>
#include <memory>
#include <utility>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
constexpr std::array<const char*, 7> names = {{"Goto Block Start", "Goto Block End", "Goto Previous Block",
                                               "Goto Next Block", "Goto Previous Sibling Block",
                                               "Goto Next Sibling Block", "Select Lines in Current Block"}};
void Position(EditorControl* editor, const BlockReference::Fixture& row) {
    using enum Scintilla::Message;
    if (editor->Send(GetAnchor) != row.expectedAnchor || editor->Send(GetCurrentPos) != row.expectedCaret ||
        editor->Send(GetSelectionMode) != row.selectionMode || editor->Send(GetSelections) != row.selections ||
        editor->Send(GetRectangularSelectionAnchorVirtualSpace) != row.anchorVirtual ||
        editor->Send(GetRectangularSelectionCaretVirtualSpace) != row.caretVirtual) {
        std::println(
            stderr,
            "case doc={:d} command={:d} mode={:d} setup={:d} input={:d}/{:d} actual={:d}/{:d} mode={:d} "
            "selections={:d} expected={:d}/{:d} mode={:d} selections={:d}",
            row.document, row.command, row.mode, row.setup, row.anchor, row.caret,
            static_cast<long long>(editor->Send(GetAnchor)), static_cast<long long>(editor->Send(GetCurrentPos)),
            static_cast<long long>(editor->Send(GetSelectionMode)), static_cast<long long>(editor->Send(GetSelections)),
            row.expectedAnchor, row.expectedCaret, row.selectionMode, row.selections);
        throw std::runtime_error("block command must reproduce independently captured original selection");
    }
}
void Visible(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto position = editor->Send(GetCurrentPos);
    const auto x = editor->Send(PointXFromPosition, 0, position);
    const auto y = editor->Send(PointYFromPosition, 0, position);
    Require(x >= 0 && x < editor->GetClientSize().x && y >= 0 && y < editor->GetClientSize().y,
            "block navigation reveals its actual target on both axes");
}
void ReferenceCase(EditorFrame* frame, const int* commands, const int* modeIds, const BlockReference::Document& source,
                   const BlockReference::Fixture& row, FileEncoding encoding, bool bom) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    editor->Send(SetReadOnly, 0);
    editor->Send(FoldAll, static_cast<uintptr_t>(std::to_underlying(Scintilla::FoldAction::Expand)));
    editor->Send(SetSelectionMode, 0);
    NativeSearch::Command(frame, modeIds[row.mode]);
    editor->Send(SetSel, row.anchor, row.caret);
    if (row.setup == 1) {
        editor->Send(FoldAll, static_cast<uintptr_t>(std::to_underlying(Scintilla::FoldAction::Contract)));
        editor->Send(SetSel, row.anchor, row.caret);
    } else if (row.setup == 2)
        editor->Send(SetReadOnly, 1);
    else if (row.setup == 3) {
        editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
        editor->Send(SetRectangularSelectionAnchor, row.anchor);
        editor->Send(SetRectangularSelectionCaret, row.caret);
        editor->Send(SetRectangularSelectionAnchorVirtualSpace, 3);
        editor->Send(SetRectangularSelectionCaretVirtualSpace, 2);
    } else if (row.setup == 4)
        editor->Send(AddSelection, 0, 0);
    const auto beforeCaret = editor->Send(GetCurrentPos);
    const auto undo = editor->Send(CanUndo);
    const auto redo = editor->Send(CanRedo);
    NativeSearch::Command(frame, commands[row.command]);
    Position(editor, row);
    Require(NativeSearch::Text(editor) == source.text && !editor->Send(GetModify) && editor->Send(CanUndo) == undo &&
                editor->Send(CanRedo) == redo && frame->DocumentEncoding() == encoding &&
                frame->DocumentHasBom() == bom,
            "block commands preserve bytes, encoding, save point and undo/redo availability");
    for (intptr_t line = 0; line < editor->Send(GetLineCount); ++line) {
        if (editor->Send(GetLineVisible, line) != row.visible[line] - '0') {
            std::println(stderr, "visibility doc={:d} command={:d} setup={:d} line={:d}", row.document, row.command,
                         row.setup, static_cast<long long>(line));
            throw std::runtime_error("block command must reproduce original folded-line visibility");
        }
        Require(editor->Send(GetFoldExpanded, line) == row.expanded[line] - '0',
                "block commands reproduce original expanded headers and retain unrelated folds");
    }
    if (row.command < 6 && beforeCaret != row.expectedCaret) Visible(editor);
}
void ReferenceCases(EditorFrame* frame, const int* commands) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const std::array<int, 4> modeIds = {{frame->GetMenuBar()->FindMenuItem("Settings", "None"),
                                         frame->GetMenuBar()->FindMenuItem("Settings", "Visual Studio"),
                                         frame->GetMenuBar()->FindMenuItem("Settings", "Normal"),
                                         frame->GetMenuBar()->FindMenuItem("Settings", "Old Visual Studio")}};
    const auto encoding = frame->DocumentEncoding();
    const bool bom = frame->DocumentHasBom();
    for (size_t document = 0; document < std::size(BlockReference::documents); ++document) {
        const auto& source = BlockReference::documents[document];
        editor->Send(SetReadOnly, 0);
        TestSyntax::SelectScheme(frame, source.language, NativeSearch::Command);
        editor->Send(SetSelectionMode, 0);
        editor->Send(SetText, 0, reinterpret_cast<intptr_t>(source.text));
        editor->Send(SetTabWidth, 4);
        editor->Send(EmptyUndoBuffer);
        editor->Send(ClearAll);
        editor->Send(Undo);
        editor->Send(SetSavePoint);
        // Undo invalidates styling from the start of the restored text. Prepare
        // the captured fold tree after the destructive history setup.
        editor->Send(Colourise, 0, -1);
        NativeFold::Paint(editor);
        // All five original documents have a captured fold header at line zero.
        // Release lexers may also style the EOF sentinel (Length()+1).
        Require(editor->Send(GetEndStyled) >= editor->Send(GetLength) && (editor->Send(GetFoldLevel, 0) & 0x2000) != 0,
                "original fixture's styling and first-line fold header are ready after history setup");
        for (const auto& row : BlockReference::fixtures) {
            if (row.document != static_cast<int>(document)) continue;
            ReferenceCase(frame, commands, modeIds.data(), source, row, encoding, bom);
        }
        editor->Send(SetReadOnly, 0);
        editor->Send(Redo);
        Require(NativeSearch::Text(editor).empty(), "pending original edit still redoes after block commands");
        editor->Send(Undo);
        Require(NativeSearch::Text(editor) == source.text && !editor->Send(GetModify),
                "undo still restores the source document and its save point");
    }
    editor->Send(ClearAll);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    for (const int command : std::span(commands, std::size(names)))
        Require(!frame->GetMenuBar()->IsEnabled(command), "original block menus disable on an empty document");
    std::puts("PASS: original block navigation/selection runtime fixtures, folding, visibility and preserved document "
              "history");
}
void CommentLookahead(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    editor->SetLineSelectionMode(LineSelectionMode::Normal);
    bool correct = true;
    for (const bool yaml : {false, true}) {
        TestSyntax::SelectScheme(frame, yaml ? "YAML" : "Python", NativeSearch::Command);
        const std::string prefix = yaml ? "root:\n  child:\n" : "def outer():\n    if ready:\n";
        const std::string suffix = yaml ? "    value: 1\n  other: 2\n" : "        run()\n    other()\n";
        for (const std::string comments : {"    # note\n", "\n# note\n\n    # next\n"}) {
            const auto input = prefix + comments + suffix;
            for (const bool select : {false, true}) {
                const auto run = [&](bool painted) {
                    editor->Send(ClearAll);
                    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(input.c_str()));
                    editor->Send(GotoPos, editor->Send(PositionFromLine, 1));
                    editor->Send(ClearDocumentStyle);
                    editor->Send(StartStyling, 0);
                    if (painted) editor->Send(Colourise, 0, -1);
                    if (select)
                        editor->SelectLines(true);
                    else
                        editor->GoToBlock(BlockNavigation::Start);
                    return std::pair{editor->Send(GetSelectionStart), editor->Send(GetSelectionEnd)};
                };
                const auto actual = run(false);
                const auto expected = run(true);
                Require(expected.first == editor->Send(PositionFromLine, 1),
                        "fully styled fixture selects the nested header");
                if (actual != expected) {
                    std::println(stderr, "yaml={} select={} actual={}..{} expected={}..{}", yaml, select, actual.first,
                                 actual.second, expected.first, expected.second);
                    correct = false;
                }
            }
        }
    }
    Require(correct, "comments between a header and its body preserve the pending fold");
}
void PendingBlockEnd(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    editor->SetLineSelectionMode(LineSelectionMode::Normal);
    for (const bool yaml : {false, true}) {
        TestSyntax::SelectScheme(frame, yaml ? "YAML" : "Python", NativeSearch::Command);
        const std::string prefix = yaml ? "root:\n  first: 1\n" : "def outer():\n    work()\n";
        const std::string suffix = yaml ? "  last: 2\nother: 3\n" : "    run()\nother()\n";
        for (const std::string gap : {"\n\n\n\n", "  # first\n  # second\n\n", "\n  # note\n\n\n"}) {
            const auto input = prefix + gap + suffix;
            const auto language = yaml ? SyntaxLanguage::Yaml : SyntaxLanguage::Python;
            const auto load = [&] {
                editor->Send(ClearAll);
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>(input.c_str()));
                editor->Send(GotoPos, 0);
                editor->Send(ClearDocumentStyle);
                editor->Send(StartStyling, 0);
            };
            const auto lastStart = static_cast<intptr_t>(prefix.size() + gap.size());
            load();
            editor->GoToBlock(BlockNavigation::End);
            Require(editor->Send(GetCurrentPos) == lastStart, "block end includes code after blank and comment lines");
            load();
            editor->SelectLines(true);
            Require(editor->Send(GetSelectionStart) == 0 &&
                        editor->Send(GetSelectionEnd) == static_cast<intptr_t>(input.find("other")),
                    "block selection includes the last child but stops before the next statement");
            load();
            editor->ToggleFolds(FoldCommand::CurrentBlock, SyntaxFor(language).original);
            const auto last = editor->Send(LineFromPosition, lastStart);
            Require(!editor->Send(GetLineVisible, last) && editor->Send(GetLineVisible, last + 1),
                    "folding hides the last child but leaves the next statement visible");
            editor->Send(FoldAll, std::to_underlying(Scintilla::FoldAction::Expand));
        }
    }
}
void BlockEndLookahead(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestSyntax::SelectScheme(frame, "Python", NativeSearch::Command);
    constexpr int bodyLines = 4096;
    std::string body = "def run():\n";
    for (int i = 0; i < bodyLines; ++i)
        body += "    work()\n";
    for (const std::string gap : {"\n", "# outside\n\n"}) {
        auto input = body + gap;
        for (int i = 0; i < bodyLines; ++i)
            input += "other()\n";
        editor->Send(ClearAll);
        editor->Send(SetText, 0, reinterpret_cast<intptr_t>(input.c_str()));
        editor->Send(GotoPos, 0);
        editor->Send(ClearDocumentStyle);
        editor->Send(StartStyling, 0);
        editor->Send(Colourise, 0, body.size());
        editor->GoToBlock(BlockNavigation::End);
        const auto styledLine = editor->Send(LineFromPosition, editor->Send(GetEndStyled));
        std::println(stderr, "block end at {}, styled through line {}", bodyLines, styledLine);
        Require(editor->Send(GetCurrentPos) == editor->Send(PositionFromLine, bodyLines),
                "block end stops before the separator");
        Require(styledLine < bodyLines + bodyLines / 2,
                "a separator after a long block does not force styling the unrelated suffix");
    }
}
void BlankLineLookahead(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const std::string blanks(8192, '\n');
    const auto check = [&](const std::string& input, intptr_t line, intptr_t target) {
        editor->Send(SetText, 0, reinterpret_cast<intptr_t>(input.c_str()));
        editor->Send(GotoPos, editor->Send(PositionFromLine, line));
        editor->Send(ClearDocumentStyle);
        editor->Send(StartStyling, 0);
        editor->GoToBlock(BlockNavigation::Start);
        Require(editor->Send(GetCurrentPos) == editor->Send(PositionFromLine, target),
                "block start respects nested headers across blank lines");
    };
    TestSyntax::SelectScheme(frame, "Python", NativeSearch::Command);
    check("def outer():\n    if ready:\n" + blanks + "        run()\n", 1, 1);
    Require(Scintilla::LevelIsHeader(static_cast<Scintilla::FoldLevel>(editor->Send(GetFoldLevel, 1))),
            "the first indented statement after blank lines establishes the Python header");
    for (const auto command : {BlockNavigation::Next, BlockNavigation::NextSibling}) {
        const std::string input = "start()\ndef nearby():\n    work()\n" + blanks + "other()\n";
        editor->Send(SetText, 0, reinterpret_cast<intptr_t>(input.c_str()));
        editor->Send(GotoPos, 0);
        editor->Send(ClearDocumentStyle);
        editor->Send(StartStyling, 0);
        editor->GoToBlock(command);
        Require(editor->Send(GetCurrentPos) == editor->Send(PositionFromLine, 1),
                "the next Python header is established before the long blank separator");
        Require(editor->Send(GetEndStyled) < editor->Send(PositionFromLine, 4096),
                "finding the nearby header does not scan through an unrelated blank separator");
        std::string boundary;
        for (int i = 0; i < 256; ++i)
            boundary += "work()\n";
        const auto header = static_cast<intptr_t>(boundary.size());
        boundary += "def farther():\n    # note\n" + blanks + "    run()\n";
        editor->Send(SetText, 0, reinterpret_cast<intptr_t>(boundary.c_str()));
        editor->Send(GotoPos, 0);
        editor->Send(ClearDocumentStyle);
        editor->Send(StartStyling, 0);
        editor->GoToBlock(command);
        Require(editor->Send(GetCurrentPos) == header, "a pending header at the batch boundary is still visited");
    }
    TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
    check("void outer() {\n  work();\n" + blanks + "  more();\n}\n", 1, 0);
    Require(editor->Send(GetEndStyled) < editor->Send(PositionFromLine, 4096),
            "a brace-based fold does not need to read through blank lines");
}
void PendingFoldLevels(EditorFrame* frame, const int* commands) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
    editor->SetLineSelectionMode(LineSelectionMode::Normal);
    std::string nested = "void outer() {\n  work();\n  if (ready) {\n    run();\n  }\n";
    for (int i = 0; i < 8192; ++i)
        nested += "  more();\n";
    nested += "}\n";
    for (const auto command : {BlockNavigation::Next, BlockNavigation::NextSibling}) {
        for (const auto line : {0, 1, 5}) {
            editor->Send(SetText, 0, reinterpret_cast<intptr_t>(nested.c_str()));
            editor->Send(GotoPos, editor->Send(PositionFromLine, line));
            editor->Send(ClearDocumentStyle);
            editor->Send(StartStyling, 0);
            editor->GoToBlock(command);
            if (line == 5 || (line == 0 && command == BlockNavigation::NextSibling)) {
                Require(editor->Send(GetCurrentPos) == static_cast<intptr_t>(nested.rfind('}')),
                        "with no later header, navigation falls back to the last child");
            } else {
                Require(editor->Send(GetCurrentPos) == editor->Send(PositionFromLine, 2),
                        "the nearby nested header is the next block");
                Require(editor->Send(GetEndStyled) < editor->Send(GetLength),
                        "finding a nearby header avoids styling the entire outer block");
            }
        }
    }
    const std::string first = "void a() {\n  work();\n}\n";
    std::string source = first;
    for (int i = 0; i < 800; ++i)
        source += "int value;\n";
    const auto next = static_cast<intptr_t>(source.size());
    source += "void b() {\n  work();\n}\n";
    for (const int index : {3, 5, 0, 1, 6}) {
        editor->Send(ClearAll);
        NativeFold::Paint(editor);
        editor->Send(AddText, source.size(), reinterpret_cast<intptr_t>(source.data()));
        const auto caret = index == 3 || index == 5 ? 0 : editor->Send(PositionFromLine, 1);
        editor->Send(SetSel, caret, caret);
        NativeSearch::Command(frame, commands[index]);
        if (index == 6)
            Require(editor->Send(GetSelectionStart) == 0 &&
                        editor->Send(GetSelectionEnd) == static_cast<intptr_t>(first.size()),
                    "selecting a newly inserted block does not select the entire document");
        else {
            const auto expected = index == 0 ? 0 : index == 1 ? editor->Send(PositionFromLine, 2) : next;
            Require(editor->Send(GetCurrentPos) == expected, "block navigation sees headers outside the styled range");
        }
        Require(NativeSearch::Text(editor) == source && editor->Send(CanUndo), "block lookup keeps pending edits");
    }
}
void LoadKeyboardFixture(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    editor->Send(SetReadOnly, 0);
    TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
    editor->Send(SetSelectionMode, 0);
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(BlockReference::documents[0].text));
    editor->Send(SetTabWidth, 4);
    editor->Send(Colourise, 0, -1);
    editor->SetLineSelectionMode(LineSelectionMode::VisualStudio);
    editor->Send(SetSel, 27, 27);
}
void ExcludedShortcut(EditorFrame* frame, int key, bool control, bool shift) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const bool valid = key == '[' ? !control && !shift : key == ']' ? !control : !shift;
    if (valid) return;
    LoadKeyboardFixture(frame);
    NativeKeys::Shortcut(frame, key, control, true, shift);
    Require(editor->Send(GetAnchor) == 27 && editor->Send(GetCurrentPos) == 27 && editor->Send(GetSelectionMode) == 0 &&
                NativeSearch::Text(editor) == BlockReference::documents[0].text,
            "additional native Ctrl/Shift modifiers must follow original no-command routing");
}
void KeyboardCases(EditorFrame* frame, const int* commands) {
    auto* editor = frame->Editor();
    const std::array<int, 7> keys = {{'[', ']', ',', '.', ',', '.', ']'}};
    for (size_t index = 0; index < std::size(keys); ++index) {
        const bool control = index == 4 || index == 5;
        const bool shift = index == 6;
        const auto accelerator =
            std::unique_ptr<wxAcceleratorEntry>(frame->GetMenuBar()->FindItem(commands[index])->GetAccel());
        Require(accelerator && accelerator->GetKeyCode() == keys[index] &&
                    accelerator->GetFlags() ==
                        (wxACCEL_ALT | (control ? wxACCEL_CTRL : 0) | (shift ? wxACCEL_SHIFT : 0)),
                "block menu accelerators reproduce original punctuation and exact modifiers");
        LoadKeyboardFixture(frame);
        NativeKeys::Shortcut(frame, keys[index], control, true, shift);
        const auto row = std::find_if(std::begin(BlockReference::fixtures), std::end(BlockReference::fixtures),
                                      [index](const auto& row) {
                                          return row.document == 0 && row.command == static_cast<int>(index) &&
                                                 row.mode == 1 && row.setup == 0 && row.anchor == 27 && row.caret == 27;
                                      });
        Require(row != std::end(BlockReference::fixtures), "native shortcut has an independent original runtime case");
        Position(editor, *row);
        Require(NativeSearch::Text(editor) == BlockReference::documents[0].text,
                "native punctuation navigation preserves document bytes");
    }
    for (const int key : {'[', ']', ',', '.'}) {
        for (const bool control : {false, true}) {
            for (const bool shift : {false, true}) {
                ExcludedShortcut(frame, key, control, shift);
            }
        }
    }
    LoadKeyboardFixture(frame);
    editor->Send(Message::SetSel, 2, 27);
    NativeKeys::Shortcut(frame, ',', true, false, true);
    Require(editor->Send(Message::GetAnchor) == 27 && editor->Send(Message::GetCurrentPos) == 2,
            "Ctrl+Shift+Comma retains the original selection-boundary shortcut");
    NativeKeys::Shortcut(frame, '.', true, false, true);
    Require(editor->Send(Message::GetAnchor) == 2 && editor->Send(Message::GetCurrentPos) == 27,
            "Ctrl+Shift+Period changes the caret endpoint while retaining selected text");
    std::puts("PASS: owned native OEM/punctuation shortcuts, exact added modifiers and selection-boundary routing");
}
void SelectionBoundaryCases(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto start = frame->GetMenuBar()->FindMenuItem("Search", "Goto Selection Start");
    const auto end = frame->GetMenuBar()->FindMenuItem("Search", "Goto Selection End");
    Require(start != wxNOT_FOUND && end != wxNOT_FOUND, "selection boundary commands are available");
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>("abc\nxyz\nlast"));
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    editor->Send(SetSel, 0, 2);
    editor->Send(AddSelection, 7, 4);
    editor->Send(SetSelectionNCaretVirtualSpace, 1, 3);
    editor->Send(HideLines, 1, 2);
    NativeSearch::Command(frame, start);
    Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                editor->Send(GetSelectionNAnchor, 0) == 0 && editor->Send(GetSelectionNCaret, 0) == 2 &&
                editor->Send(GetAnchor) == 7 && editor->Send(GetCurrentPos) == 4 &&
                editor->Send(GetSelectionNAnchorVirtualSpace, 1) == 3,
            "Goto Selection Start preserves secondary ranges and the primary virtual endpoint");
    Require(editor->Send(GetLineVisible, 1) && !editor->Send(GetLineVisible, 2),
            "the activated selection boundary is visible");
    NativeSearch::Command(frame, end);
    Require(editor->Send(GetSelections) == 2 && editor->Send(GetAnchor) == 4 && editor->Send(GetCurrentPos) == 7 &&
                editor->Send(GetSelectionNCaretVirtualSpace, 1) == 3,
            "Goto Selection End restores the primary caret and virtual column");
    editor->Send(SetSel, 3, 3);
    editor->Send(SetSelectionNAnchorVirtualSpace, 0, 2);
    editor->Send(SetSelectionNCaretVirtualSpace, 0, 5);
    NativeSearch::Command(frame, start);
    Require(editor->Send(GetSelectionNCaretVirtualSpace, 0) == 2 &&
                editor->Send(GetSelectionNAnchorVirtualSpace, 0) == 5,
            "selection boundary navigation distinguishes two virtual columns at the same byte");
    NativeSearch::Command(frame, end);
    Require(editor->Send(GetSelectionNCaretVirtualSpace, 0) == 5 &&
                editor->Send(GetSelectionNAnchorVirtualSpace, 0) == 2,
            "virtual boundary navigation works in both directions");
    editor->Send(ShowLines, 1, 2);
    editor->Send(SetSel, 0, 0);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(!frame->GetMenuBar()->IsEnabled(start) && !frame->GetMenuBar()->IsEnabled(end),
            "empty selections disable both navigation commands");
    Require(!editor->Send(GetModify) && !editor->Send(CanUndo), "boundary navigation never edits text");
}
void FilePolicyCases(EditorFrame* frame, const int* commands) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto directory = TestFiles::TemporaryDirectory("block-policy");
    std::filesystem::create_directory(directory);
    const auto path = directory / "source.cpp";
    const std::string text = BlockReference::documents[3].text;
    std::string bytes("\x{ff}\x{fe}", 2);
    for (const char character : text) {
        bytes.push_back(character);
        bytes.push_back('\0');
    }
    TestFiles::WriteBytes(path, bytes);
    editor->Send(SetSavePoint);
    TestSyntax::SelectScheme(frame, "Automatic", NativeSearch::Command);
    Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                frame->DocumentEncoding() == FileEncoding::Utf16Le && frame->DocumentHasBom(),
            "block policy fixture opens an independently encoded UTF-16LE document");
    editor->SetLineSelectionMode(LineSelectionMode::VisualStudio);
    editor->Send(Colourise, 0, -1);
    NativeFold::Paint(editor);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
    editor->Send(SetSelectionMode, 0);
    editor->Send(SetSel, 6, 6);
    NativeSearch::Command(frame, commands[6]);
    // Original no-parent captures select the whole document with the caret at zero.
    Require(editor->Send(GetAnchor) == 16 && editor->Send(GetCurrentPos) == 0 && editor->Send(GetSelectionMode) == 0,
            "automatic C++ syntax uses original Select All fallback when the document has no fold parent");
    TestSyntax::SelectScheme(frame, "Plain Text", NativeSearch::Command);
    editor->Send(Colourise, 0, -1);
    NativeFold::Paint(editor);
    editor->Send(SetSelectionMode, 0);
    editor->Send(SetSel, 6, 6);
    NativeSearch::Command(frame, commands[6]);
    const auto row =
        std::find_if(std::begin(BlockReference::fixtures), std::end(BlockReference::fixtures), [](const auto& row) {
            return row.document == 3 && row.command == 6 && row.mode == 1 && row.setup == 0 && row.anchor == 6 &&
                   row.caret == 6;
        });
    Require(row != std::end(BlockReference::fixtures),
            "Plain Text policy has an independently captured original block");
    Position(editor, *row);
    TestSyntax::SelectScheme(frame, "Automatic", NativeSearch::Command);
    editor->Send(Colourise, 0, -1);
    NativeFold::Paint(editor);
    editor->Send(SetSelectionMode, 0);
    editor->Send(SetSel, 6, 6);
    NativeSearch::Command(frame, commands[0]);
    Require(editor->Send(GetAnchor) == 6 && editor->Send(GetCurrentPos) == 6,
            "returning to Automatic uses the current C++ fold tree without stale Plain Text parents");
    Require(NativeSearch::Text(editor) == text && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                editor->Send(CanRedo) && frame->DocumentEncoding() == FileEncoding::Utf16Le &&
                frame->DocumentHasBom() && frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == bytes,
            "block commands and syntax policy changes preserve UTF-16 BOM, disk bytes, save point and pending history");
    editor->Send(Redo);
    Require(NativeSearch::Text(editor) == text + "!", "pending edit still redoes after navigation and saving");
    editor->Send(Undo);
    Require(NativeSearch::Text(editor) == text && !editor->Send(GetModify),
            "undo returns to the original UTF-16 document save point");
    std::puts("PASS: Automatic/Plain Text policy transitions and independent UTF-16 disk bytes/history");
}
class BlockApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool ready) {
            try {
                Require(ready, "owned native window must be presented");
                std::array<int, std::size(names)> commands;
                for (size_t index = 0; index < std::size(names); ++index) {
                    commands[index] = frame->GetMenuBar()->FindMenuItem("Search", names[index]);
                    Require(commands[index] != wxNOT_FOUND, "Search exposes the original navigation commands");
                }
                ReferenceCases(frame, commands.data());
                BlankLineLookahead(frame);
                CommentLookahead(frame);
                PendingBlockEnd(frame);
                BlockEndLookahead(frame);
                PendingFoldLevels(frame, commands.data());
                KeyboardCases(frame, commands.data());
                SelectionBoundaryCases(frame);
                FilePolicyCases(frame, commands.data());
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
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(BlockApp);
