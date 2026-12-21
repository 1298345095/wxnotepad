#include "diagnostics/print.h"
#include "editor/editor_control.h"
#include "search/search_session.h"
#include "document/document_session.h"
#include "app/dialogs/find_replace_dialog.h"
#include "native_search_helpers.h"
#include "native_transform_helpers.h"
#include <wx/wx.h>
#include <wx/filename.h>
#include <wx/textctrl.h>
#include <array>
#include <cstdio>
#include <format>
#include <print>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
std::string Text(EditorControl& editor) {
    std::string text(static_cast<size_t>(editor.Send(Message::GetLength)) + 1, '\0');
    editor.Send(Message::GetText, text.size(), reinterpret_cast<intptr_t>(text.data()));
    text.pop_back();
    return text;
}
void Load(EditorControl& editor, std::string_view text) {
    using enum Message;
    editor.Send(ClearAll);
    editor.Send(AddText, text.size(), reinterpret_cast<intptr_t>(text.data()));
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSavePoint);
    editor.Send(SetSel, 0, 0);
}
void CheckJoinedDeletion(EditorControl& editor, std::string_view scalar, intptr_t split) {
    using enum Message;
    const auto end = static_cast<intptr_t>(scalar.size());
    std::string input(scalar);
    input.insert(split, "X");
    for (const auto command : {Clear, DeleteBack, DeleteBackNotLine, ReplaceSel, ReplaceRectangular, Cut}) {
        const bool replace = command == ReplaceSel || command == ReplaceRectangular;
        for (const bool selected : {true, false}) {
            if (!selected && (replace || command == Cut)) continue;
            Load(editor, input);
            const auto caret = command == Clear ? split : split + 1;
            const auto anchor = selected ? split + 1 : caret;
            const auto current = selected ? split : caret;
            editor.Send(SetSel, anchor, current);
            editor.Send(command, 0, replace ? reinterpret_cast<intptr_t>("") : 0);
            Require(Text(editor) == scalar, "deleting one character joins two UTF-8 fragments");
            TestEditor::RequireSelection(&editor, end, end,
                                         "deletion leaves the caret after the joined UTF-8 character");
            editor.Send(Undo);
            Require(Text(editor) == input && !editor.Send(CanUndo), "one Undo separates the UTF-8 fragments");
            TestEditor::RequireSelection(&editor, anchor, current, "Undo restores the original byte positions");
            editor.Send(Redo);
            TestEditor::RequireSelection(&editor, end, end, "Redo restores the caret after the joined UTF-8 character");
        }
    }
}
void CheckJoinedColumns(EditorControl& editor) {
    using enum Message;
    const std::string row = "\xe4X\xb8\xad";
    const auto input = row + "\n" + row;
    for (const auto command : {Clear, DeleteBack, DeleteBackNotLine, Cut}) {
        for (const bool reverse : {false, true}) {
            Load(editor, input);
            editor.Send(SetRectangularSelectionAnchor, reverse ? 7 : 1);
            editor.Send(SetRectangularSelectionCaret, reverse ? 1 : 7);
            Require(editor.Send(GetSelections) == 2 && editor.Send(GetSelectionNStart, 0) == (reverse ? 6 : 1) &&
                        editor.Send(GetSelectionNEnd, 0) == (reverse ? 7 : 2),
                    "the column selects only the separating character on each row");
            editor.Send(command);
            const auto check = [&] {
                Require(Text(editor) == "中\n中" && editor.Send(GetSelections) == 2,
                        "both rows become complete UTF-8 characters");
                Require(editor.Send(GetSelectionNCaret, 0) == (reverse ? 7 : 3) &&
                            editor.Send(GetSelectionNCaret, 1) == (reverse ? 3 : 7) && editor.Send(GetSelectionEmpty),
                        "both column carets follow the newly joined characters");
            };
            check();
            editor.Send(Undo);
            Require(Text(editor) == input && !editor.Send(CanUndo) && editor.Send(SelectionIsRectangle) &&
                        editor.Send(GetRectangularSelectionAnchor) == (reverse ? 7 : 1) &&
                        editor.Send(GetRectangularSelectionCaret) == (reverse ? 1 : 7),
                    "Undo restores the original column over the two separators");
            editor.Send(Redo);
            check();
        }
    }
    editor.Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Stream));
}
void CheckJoinedCharacters(EditorControl& editor, SearchSession& search) {
    using enum Message;
    CheckJoinedColumns(editor);
    for (const bool wrap : {false, true}) {
        Load(editor, "a\n\nb\nc");
        editor.Send(SetSel, 2, 1);
        search.Configure({R"(\n)", R"(\r)", {.transformBackslashes = true}, wrap});
        const auto first = search.ReplaceOne();
        Require(first.changed && Text(editor) == "a\r\nb\nc" && first.next && first.next->start == 2 &&
                    first.next->end == 3 && !first.next->wrapped,
                "Replace resumes at the original next LF before the caret moves past the joined CRLF");
        TestEditor::RequireSelection(&editor, 2, 3, "Replace selects the adjacent literal LF");
        const auto second = search.ReplaceOne();
        Require(second.changed && Text(editor) == "a\r\rb\nc" && second.next && second.next->start == 4,
                "the next Replace changes the adjacent LF before the later one");
        editor.Send(Undo);
        Require(Text(editor) == "a\r\nb\nc", "Undo restores the second LF");
        TestEditor::RequireSelection(&editor, 2, 3, "Undo restores the adjacent match");
        editor.Send(Undo);
        Require(Text(editor) == "a\n\nb\nc" && !editor.Send(CanUndo), "two replacements undo independently");
        TestEditor::RequireSelection(&editor, 2, 1, "Undo restores the reversed first match");
    }
    Load(editor, "a\nX\n\nX\nb");
    editor.Send(SetSel, 1, 4);
    search.Configure({R"(\nX\n)", R"(\r)", {.transformBackslashes = true}, true});
    const auto adjacent = search.ReplaceOne();
    Require(adjacent.changed && Text(editor) == "a\r\nX\nb" && adjacent.next &&
                adjacent.next->status == FindStatus::Found && !adjacent.next->wrapped,
            "a literal match beginning with LF is still ahead of the target end without wrapping");
    TestEditor::RequireSelection(&editor, 2, 5, "the next match can start inside the new CRLF");
    editor.Send(Undo);
    TestEditor::RequireSelection(&editor, 1, 4, "Undo restores the first multiline match");
    for (const std::string_view scalar : {"é", "中", "😀"})
        for (intptr_t split = 1; split < static_cast<intptr_t>(scalar.size()); ++split)
            CheckJoinedDeletion(editor, scalar, split);
    Load(editor, "a\rX\nb");
    editor.Send(SetSel, 3, 2);
    editor.Send(ReplaceRectangular, 0, reinterpret_cast<intptr_t>(""));
    Require(Text(editor) == "a\r\nb", "empty rectangular replacement joins the two line endings");
    TestEditor::RequireSelection(&editor, 3, 3, "the rectangle origin moves past the newly formed CRLF");
    editor.Send(Undo);
    TestEditor::RequireSelection(&editor, 3, 2, "Undo restores the text selected between CR and LF");
    editor.Send(Redo);
    TestEditor::RequireSelection(&editor, 3, 3, "Redo keeps the rectangle origin outside CRLF");
    for (const bool single : {true, false}) {
        for (const bool insert : {false, true}) {
            const std::string input = insert ? "\xe4X\xad" : "\xe4X\xb8\xad";
            Load(editor, input);
            editor.Send(SetSel, 2, 1);
            search.Configure({"X", insert ? R"(\xB8)" : "", {.transformBackslashes = true}, false});
            const bool changed = single ? search.ReplaceOne().changed : search.ReplaceAll().changed;
            Require(changed && Text(editor) == "中", "replacement joins UTF-8 bytes into a single character");
            TestEditor::RequireSelection(&editor, 3, 3, "the caret follows the newly formed Unicode character");
            editor.Send(Undo);
            Require(Text(editor) == input && !editor.Send(CanUndo), "Undo restores the separated UTF-8 bytes");
            TestEditor::RequireSelection(&editor, 2, 1, "Undo restores the original reversed selection");
            editor.Send(Redo);
            TestEditor::RequireSelection(&editor, 3, 3, "Redo cannot leave the caret inside UTF-8");
        }
    }
    Load(editor, "\xf0X\x80");
    editor.Send(SetSel, 2, 1);
    search.Configure({"X", R"(\x9F\x98)", {.transformBackslashes = true}, false});
    Require(search.ReplaceInSelection().changed && Text(editor) == "😀",
            "a replacement can complete both halves of an emoji");
    TestEditor::RequireSelection(&editor, 4, 4, "two endpoints inside one character collapse after it");
    editor.Send(Undo);
    TestEditor::RequireSelection(&editor, 2, 1, "Undo restores the reversed byte selection");
    editor.Send(Redo);
    TestEditor::RequireSelection(&editor, 4, 4, "Redo restores the collapsed selection after the emoji");
    for (const bool single : {true, false}) {
        Load(editor, "a\rX\nb");
        editor.Send(SetSel, 3, 2);
        search.Configure({"X", "", {}, false});
        const bool changed = single ? search.ReplaceOne().changed : search.ReplaceAll().changed;
        Require(changed && Text(editor) == "a\r\nb", "replacement joins the surrounding CR and LF");
        TestEditor::RequireSelection(&editor, 3, 3, "replacement leaves the caret after CRLF");
        editor.Send(Undo);
        TestEditor::RequireSelection(&editor, 3, 2, "Undo restores the selected match");
        editor.Send(Redo);
        TestEditor::RequireSelection(&editor, 3, 3, "Redo keeps the caret after CRLF");
    }
    Load(editor, "a\rX\nb");
    editor.Send(SetSel, 3, 2);
    search.Configure({"X", R"(\nZ\r)", {.transformBackslashes = true}, false});
    Require(search.ReplaceInSelection().changed && Text(editor) == "a\r\nZ\r\nb",
            "replacement joins both outer separators");
    TestEditor::RequireSelection(&editor, 4, 3, "reverse selection excludes both new CRLFs");
    editor.Send(Undo);
    editor.Send(Redo);
    TestEditor::RequireSelection(&editor, 4, 3, "Redo keeps both endpoints outside CRLF");
}
void CheckPartialUtf8(EditorControl& editor, SearchSession& search) {
    using enum Message;
    constexpr std::array<std::pair<const char*, const char*>, 7> forms{{
        {R"(\xE4)", "\xe4"},
        {R"(\xE4\xB8)", "\xe4\xb8"},
        {R"(\xF0\x9F\x98)", "\xf0\x9f\x98"},
        {R"(\xB8\xAD)", "\xb8\xad"},
        {R"(\xEF\xB7)", "\xef\xb7"},
        {R"(\xF0\x9F\xBF)", "\xf0\x9f\xbf"},
        {R"(\xBF\xBF)", "\xbf\xbf"},
    }};
    for (const auto& [query, bytes] : forms) {
        const std::string surrounding = "中😀\uFDD0\U0001FFFF";
        const auto prefix = surrounding + " ";
        const auto text = prefix + bytes + " " + surrounding;
        for (const bool matchCase : {true, false}) {
            Load(editor, text);
            search.Configure({query, "X", {.matchCase = matchCase, .transformBackslashes = true}, false});
            const auto replaced = search.ReplaceAll();
            const auto expected = prefix + "X " + surrounding;
            if (Text(editor) != expected)
                std::println(stderr, "query={} case={} replacements={} length={}", query, matchCase, replaced.count,
                             Text(editor).size());
            Require(replaced.count == 1 && Text(editor) == expected,
                    "hex replacement cannot leave dangling UTF-8 continuation bytes");
            editor.Send(Undo);
            Require(Text(editor) == text && !editor.Send(CanUndo), "Undo restores only the isolated bytes");
            Require(search.FindAll().count == 1, "a truncated UTF-8 query only matches isolated bytes");
            for (const auto direction : {SearchDirection::Forward, SearchDirection::Backward}) {
                editor.Send(GotoPos, direction == SearchDirection::Forward ? 0 : text.size());
                const auto found = search.Find(direction);
                Require(found.status == FindStatus::Found && found.start == prefix.size() &&
                            found.end == prefix.size() + std::string_view(bytes).size(),
                        "Find skips incomplete matches inside Unicode text in both directions");
            }
        }
    }
}
void CheckNativeCaptures(EditorControl& editor, SearchSession& search) {
    using enum Message;
    for (const bool boost : {true, false}) {
        for (const bool replaceAll : {false, true}) {
            // The two captures have identical editor bytes but only the first is raw C3 A9.
            const std::string before = "xéé";
            const NativeByteRanges original{{1, 3}};
            EditorCoreObservation::SetNativeText(editor, before, original);
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSavePoint);
            editor.Send(SelectAll);
            search.Configure({wxString::FromUTF8("x(é)(é)"),
                              R"($2:$1:\1:$&)",
                              {.regularExpression = true, .boostRegex = boost},
                              false});
            const bool changed = replaceAll ? search.ReplaceAll().changed : search.ReplaceOne().changed;
            const std::string expected = "é:é:é:xéé";
            const NativeByteRanges copied{{3, 5}, {6, 8}, {10, 12}};
            if (!changed || Text(editor) != expected)
                std::println(stderr, "boost={} replaceAll={} changed={} text=[{}]", boost, replaceAll, changed,
                             Text(editor));
            Require(changed && Text(editor) == expected, "regex expands reordered and repeated captures");
            Require(*editor.RawNativeBytes() == copied, "every capture copy keeps its own native byte provenance");
            editor.Send(Undo);
            Require(Text(editor) == before && *editor.RawNativeBytes() == original && !editor.Send(CanUndo),
                    "one Undo restores native captures");
            editor.Send(Redo);
            Require(Text(editor) == expected && *editor.RawNativeBytes() == copied,
                    "Redo keeps native capture copies distinct from equal Unicode text");
        }
    }
}

void CheckNativeMatchBoundaries(EditorControl& editor, SearchSession& search, DocumentSession& document,
                                const std::filesystem::path& path) {
    using enum Message;
    // E4 B8 90 looks like U+4E10, but 90 starts the second GBK pair.
    // Its trail 89 can in turn look like the lead of a pair with the suffix.
    const std::string prefix = "\xe4\xb8\x90\x89";
    for (const bool matchCase : {false, true}) {
        for (const auto& [suffix, remaining] :
             std::array{std::pair{"a", ""}, std::pair{"中", ""}, std::pair{"K", ""}, std::pair{"\xe4\xb8", "\x90\x89"},
                        std::pair{"\xf0\x9f", "\x90\x89"}}) {
            const std::string needle = prefix + suffix;
            const auto end = static_cast<intptr_t>(needle.size());
            const std::string tail = remaining;
            const std::string original = needle + tail;
            const NativeByteRanges ranges{{0, static_cast<intptr_t>(tail.empty() ? prefix.size() : original.size())}};
            EditorCoreObservation::SetNativeText(editor, original, ranges);
            editor.Send(EmptyUndoBuffer);
            std::string query;
            for (const unsigned char byte : needle)
                query += std::format("\\x{:02X}", byte);
            search.Configure(
                {wxString::FromUTF8(query), "X", {.matchCase = matchCase, .transformBackslashes = true}, false});
            for (const auto direction : {SearchDirection::Forward, SearchDirection::Backward}) {
                editor.Send(GotoPos, direction == SearchDirection::Forward ? 0 : end);
                const auto found = search.Find(direction);
                Require(found.status == FindStatus::Found && found.start == 0 && found.end == end,
                        "an apparent UTF-8 prefix cannot shift the final native pair or consume a Unicode suffix");
            }
            Require(search.FindAll().count == 1 && search.ReplaceAll().count == 1 && Text(editor) == "X" + tail,
                    "Find All and Replace All agree on the complete mixed literal");
            editor.Send(Undo);
            Require(Text(editor) == original && *editor.RawNativeBytes() == ranges && !editor.Send(CanUndo),
                    "Undo recovers both native pairs and the original suffix");
        }
    }
    for (const bool single : {true, false}) {
        const std::string separated = "\x81X\x81";
        const NativeByteRanges isolated{{0, 1}, {2, 3}};
        EditorCoreObservation::SetNativeText(editor, separated, isolated);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSel, 2, 1);
        search.Configure({"X", "", {}, false});
        const auto changed = single ? search.ReplaceOne().changed : search.ReplaceAll().changed;
        Require(changed && Text(editor) == "\x81\x81" && editor.IsNativeTrailByte(1),
                "removing the separator joins two raw bytes into a GBK pair");
        TestEditor::RequireSelection(&editor, 2, 2, "the caret follows the joined GBK pair");
        editor.Send(Undo);
        Require(Text(editor) == separated && *editor.RawNativeBytes() == isolated && !editor.Send(CanUndo),
                "Undo restores both isolated native bytes");
        TestEditor::RequireSelection(&editor, 2, 1, "Undo restores the reversed selection between native bytes");
        editor.Send(Redo);
        TestEditor::RequireSelection(&editor, 2, 2, "Redo keeps the caret outside the joined GBK pair");
    }
    for (const auto command : {Clear, DeleteBack, DeleteBackNotLine, ReplaceSel, ReplaceRectangular}) {
        const std::string separated = "\x81中\x81";
        EditorCoreObservation::SetNativeText(editor, separated, {{0, 1}, {4, 5}});
        editor.Send(EmptyUndoBuffer);
        const auto caret = command == Clear ? 1 : 4;
        const bool replace = command == ReplaceSel || command == ReplaceRectangular;
        editor.Send(SetSel, caret, replace ? 1 : caret);
        editor.Send(command, 0, replace ? reinterpret_cast<intptr_t>("") : 0);
        Require(Text(editor) == "\x81\x81" && editor.IsNativeTrailByte(1),
                "deleting one character joins the surrounding native bytes");
        TestEditor::RequireSelection(&editor, 2, 2, "deletion leaves the caret after a new native pair");
        editor.Send(Undo);
        Require(Text(editor) == separated && !editor.Send(CanUndo), "Undo restores the separating character");
        editor.Send(Redo);
        TestEditor::RequireSelection(&editor, 2, 2, "Redo restores the deletion caret after a new native pair");
    }
    const auto history = editor.Send(GetUndoSelectionHistory);
    editor.Send(SetUndoSelectionHistory, 0);
    for (const bool native : {true, false}) {
        const auto separated = native ? "\x81X\x81" : "\rX\n";
        const auto joined = native ? "\x81\x81" : "\r\n";
        EditorCoreObservation::SetNativeText(editor, separated,
                                             native ? NativeByteRanges{{0, 1}, {2, 3}} : NativeByteRanges{});
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSel, 1, 2);
        search.Configure({"X", "", {}, false});
        Require(search.ReplaceOne().changed && Text(editor) == joined, "join characters with selection history off");
        editor.Send(Undo);
        Require(Text(editor) == separated, "Undo restores the separator with selection history off");
        editor.Send(Redo);
        TestEditor::RequireSelection(&editor, 2, 2, "Redo places the fallback caret after the joined character");
        editor.Send(EmptyUndoBuffer);
        editor.Send(InsertText, 1, reinterpret_cast<intptr_t>("X"));
        Require(Text(editor) == separated, "insert the separator as a separate edit");
        editor.Send(Undo);
        Require(Text(editor) == joined, "Undo joins the bytes again");
        TestEditor::RequireSelection(&editor, 2, 2, "Undo places the fallback caret after the joined character");
    }
    editor.Send(SetUndoSelectionHistory, history);
    const std::string text = "\x81@ @ \x81@";
    const NativeByteRanges raw{{0, 2}, {5, 7}};
    EditorCoreObservation::SetNativeText(editor, text, raw);
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSavePoint);
    for (const auto options : {SearchOptions{}, SearchOptions{.matchCase = true},
                               SearchOptions{.regularExpression = true}, SearchOptions{.wildcardSearch = true}}) {
        search.Configure({"@", "XY", options, false});
        for (const auto direction : {SearchDirection::Forward, SearchDirection::Backward}) {
            const auto start = direction == SearchDirection::Forward ? 0 : editor.Send(GetLength);
            editor.Send(SetSel, start, start);
            const auto found = search.Find(direction);
            Require(found.status == FindStatus::Found && found.start == 3 && found.end == 4,
                    "Find skips ASCII-looking GBK trails in both directions");
        }
        Require(search.FindAll().count == 1, "Find All counts only the standalone character");
        const auto result = search.ReplaceAll();
        Require(result.changed && result.count == 1 && Text(editor) == "\x81@ XY \x81@" &&
                    *editor.RawNativeBytes() == NativeByteRanges{{0, 2}, {6, 8}},
                "Replace All retains both GBK characters and shifts their byte marks");
        editor.Send(Undo);
        Require(Text(editor) == text && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
                "Undo restores the only standalone match");
    }
    search.Configure({R"(\x81)", "X", {.matchCase = true, .transformBackslashes = true}, false});
    Require(!search.ReplaceAll().count && !editor.Send(CanUndo), "a partial lead-byte match cannot split a pair");
    search.Configure({R"(\x81@)", "X", {.matchCase = true, .transformBackslashes = true}, false});
    Require(search.ReplaceAll().count == 2 && Text(editor) == "X @ X", "full native pairs remain searchable");
    editor.Send(Undo);
    editor.Send(SetSel, text.size(), 0);
    search.Configure({"(?=@)", "X", {.regularExpression = true}, false});
    const auto inserted = search.ReplaceInSelection();
    Require(inserted.count == 1 && inserted.changed && Text(editor) == "\x81@ X@ \x81@",
            "zero-width assertions can insert only between complete characters");
    Require(document.Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == "\x81@ X@ \x81@",
            "Save keeps the native pair bytes after a reversed selection replacement");
    editor.Send(Undo);
    Require(document.Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == text,
            "Undo and Save restore native matches exactly");

    EditorCoreObservation::SetNativeText(editor, "\x81@@@", {{0, 2}});
    editor.Send(SetSel, 0, 0);
    search.Configure({"@@", "X", {}, false});
    Require(search.ReplaceAll().count == 1 && Text(editor) == "\x81@X",
            "skipping a partial match preserves the next overlapping candidate");

    const std::string words = "\x81Z\x81z \x81z \x81z\x81Z";
    const NativeByteRanges marks{{0, 4}, {5, 7}, {8, 12}};
    EditorCoreObservation::SetNativeText(editor, words, marks);
    editor.Send(EmptyUndoBuffer);
    for (const bool whole : {true, false}) {
        search.Configure({R"(\x81z)",
                          "X",
                          {.matchCase = true, .wholeWord = whole, .transformBackslashes = true, .wordStart = !whole},
                          false});
        editor.Send(SetSel, 0, 0);
        const auto first = search.Find(SearchDirection::Forward);
        Require(first.status == FindStatus::Found && first.start == 5 && first.end == 7,
                "word searches skip the suffix of a GBK word");
        editor.Send(SetSel, words.size(), words.size());
        const auto last = search.Find(SearchDirection::Backward);
        Require(last.status == FindStatus::Found && last.start == (whole ? 5 : 8),
                "only Word Start accepts a GBK prefix");
        const size_t count = whole ? 1 : 2;
        Require(search.FindAll().count == count, "Find All uses the same native word boundaries");
        Require(search.ReplaceAll().count == count &&
                    Text(editor) == (whole ? "\x81Z\x81z X \x81z\x81Z" : "\x81Z\x81z X X\x81Z"),
                "replacement checks native word edges before editing");
        editor.Send(Undo);
        Require(Text(editor) == words && *editor.RawNativeBytes() == marks && !editor.Send(CanUndo),
                "Undo restores the native words as one action");
    }

    const std::string folded = "\x81Zabc \x81zABC \x81Zabc";
    const NativeByteRanges foldedMarks{{0, 2}, {6, 8}, {12, 14}};
    EditorCoreObservation::SetNativeText(editor, folded, foldedMarks);
    editor.Send(EmptyUndoBuffer);
    search.Configure({R"(\x81zabc)", "OK", {.transformBackslashes = true}, false});
    for (const auto direction : {SearchDirection::Forward, SearchDirection::Backward}) {
        const auto start = direction == SearchDirection::Forward ? 0 : editor.Send(GetLength);
        editor.Send(SetSel, start, start);
        const auto match = search.Find(direction);
        Require(match.status == FindStatus::Found && match.start == 6 && match.end == 11,
                "case folding applies to letters after the GBK pair and excludes its trail");
    }
    Require(search.FindAll().count == 1, "Find All distinguishes GBK trails that differ by an ASCII case bit");
    Require(search.ReplaceAll().count == 1 && Text(editor) == "\x81Zabc OK \x81Zabc",
            "case-insensitive replacement preserves other GBK characters");
    editor.Send(Undo);
    Require(Text(editor) == folded && *editor.RawNativeBytes() == foldedMarks && !editor.Send(CanUndo),
            "Undo restores case-insensitive native replacement");

    EditorCoreObservation::SetNativeText(editor, "KÉ Ké KÉ", {{3, 5}, {9, 11}});
    search.Configure({R"(k\xc3\xa9)", "X", {.transformBackslashes = true}, false});
    Require(search.FindAll().count == 2 && search.ReplaceAll().count == 2 && Text(editor) == "KÉ X X",
            "fold a variable-width prefix and ordinary Unicode but compare marked UTF-8 lookalikes exactly");

    EditorCoreObservation::SetNativeText(editor, "\x81zAss\x81Z \x81zAss\x81z", {{0, 3}, {5, 7}, {8, 11}, {13, 15}});
    search.Configure({wxString::FromUTF8(R"(\x81zaß\x81z)"), "X", {.transformBackslashes = true}, false});
    Require(search.ReplaceAll().count == 1 && Text(editor) == "\x81zAss\x81Z X",
            "fold standalone ASCII and expanded Unicode between two native pairs");

    constexpr intptr_t wordLength = 16000;
    const std::string longWord = "\x81@ " + std::string(wordLength, 'a') + " ab!!";
    EditorCoreObservation::SetNativeText(editor, longWord, {{0, 2}});
    editor.Send(SetSel, 4, 4);
    search.Configure({"a", "", {.wordStart = true}, false});
    const auto result = search.Find(SearchDirection::Forward);
    Require(result.status == FindStatus::Found && result.start == wordLength + 4,
            "Word Start skips repeated letters inside a long word and accepts the next prefix");
    search.Configure({"!", "", {.wordStart = true}, false});
    Require(search.FindAll().count == 1, "Word Start accepts only the first punctuation character in a run");
    search.Configure({" ", "", {.wordStart = true}, false});
    Require(!search.FindAll().count, "a change to whitespace is not a word start");

    constexpr intptr_t byteCount = 8000;
    const std::string pairs(byteCount, '\x81');
    EditorCoreObservation::SetNativeText(editor, pairs, {{0, byteCount}});
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSel, 0, 0);
    search.Configure({R"(\x81\x81)", "", {.matchCase = true, .wholeWord = true, .transformBackslashes = true}, false});
    Require(search.Find(SearchDirection::Forward).status == FindStatus::NotFound,
            "one pair inside a continuous GBK word is not a whole word");
    for (intptr_t pos = byteCount; pos; pos -= 2)
        Require(editor.Send(PositionBefore, pos) == pos - 2, "walk over complete GBK pairs in reverse");

    // Change the pairing without changing the length or the marked range.
    editor.Send(SetTargetStart, 0);
    editor.Send(SetTargetEnd, 1);
    EditorCoreObservation::ReplaceNativeTarget(editor, "\xff", {{0, 1}});
    Require(!editor.IsNativeTrailByte(byteCount - 1) && editor.IsNativeTrailByte(byteCount - 2),
            "invalid first lead shifts the remaining native boundaries");
    editor.Send(Undo);
    Require(Text(editor) == pairs && editor.IsNativeTrailByte(byteCount - 1) && !editor.IsNativeTrailByte(2),
            "Undo restores native pairing across the entire word");
    editor.Send(Redo);
    Require(!editor.IsNativeTrailByte(byteCount - 1) && editor.IsNativeTrailByte(2),
            "Redo invalidates both forward and backward boundary checks");

    // The first three marked bytes also spell U+4E2D in UTF-8.
    const std::string joined = "\xe4\xb8\xadZ 中 \xe4\xb8\xadZ";
    const NativeByteRanges joinedMarks{{0, 4}, {9, 13}};
    for (const bool matchCase : {false, true}) {
        for (const bool firstPair : {true, false}) {
            EditorCoreObservation::SetNativeText(editor, joined, joinedMarks);
            editor.Send(EmptyUndoBuffer);
            search.Configure({firstPair ? R"(\xE4\xB8)" : R"(\xADZ)",
                              "X",
                              {.matchCase = matchCase, .transformBackslashes = true},
                              false});
            for (const auto direction : {SearchDirection::Forward, SearchDirection::Backward}) {
                const bool forward = direction == SearchDirection::Forward;
                const auto start = forward ? 0 : editor.Send(GetLength);
                editor.Send(SetSel, start, start);
                const auto result = search.Find(direction);
                const auto expected = (forward ? 0 : 9) + (firstPair ? 0 : 2);
                Require(result.status == FindStatus::Found && result.start == expected && result.end == expected + 2,
                        "find either complete GBK pair even when UTF-8 crosses their boundary");
                TestEditor::RequireSelection(&editor, expected, expected + 2, "select just the requested native pair");
            }
            Require(search.FindAll().count == 2, "Find All skips the unmarked Unicode character");
            const std::string replaced = firstPair ? "X\xadZ 中 X\xadZ" : "\xe4\xb8X 中 \xe4\xb8X";
            Require(search.ReplaceAll().count == 2 && Text(editor) == replaced,
                    "replace each native pair without splitting genuine UTF-8");
            editor.Send(Undo);
            Require(Text(editor) == joined && *editor.RawNativeBytes() == joinedMarks && !editor.Send(CanUndo),
                    "Undo restores both adjacent native pairs");
        }
    }
    EditorCoreObservation::SetNativeText(editor, "\xe4\xb8 中", {{0, 2}});
    search.Configure({R"(\xE4\xB8)", "X", {.matchCase = true, .transformBackslashes = true}, false});
    Require(search.ReplaceAll().count == 1 && Text(editor) == "X 中" && !search.FindAll().count,
            "removing the last native pair must not expose a partial Unicode match");

    for (const bool matchCase : {true, false}) {
        for (const auto* scalar : {"\uFDD0", "\uFFFE", "\U0001FFFF"}) {
            const std::string input = std::string(scalar) + " \x81@ " + scalar;
            const auto start = static_cast<intptr_t>(std::string_view(scalar).size() + 1);
            EditorCoreObservation::SetNativeText(editor, input, {{start, start + 2}});
            search.Configure({wxString::FromUTF8(scalar), "X", {.matchCase = matchCase}, false});
            Require(search.FindAll().count == 2 && search.ReplaceAll().count == 2 && Text(editor) == "X \x81@ X",
                    "Unicode noncharacters remain searchable beside marked GBK text");
            const auto prefix = std::string("a") + scalar;
            EditorCoreObservation::SetNativeText(editor, prefix + "\xe4\xb8\xadZ", {{start, start + 4}});
            search.Configure({wxString::FromUTF8(prefix + R"(\xE4\xB8)"),
                              "X",
                              {.matchCase = matchCase, .transformBackslashes = true},
                              false});
            Require(search.FindAll().count == 1 && search.ReplaceAll().count == 1 && Text(editor) == "X\xadZ",
                    "a Unicode noncharacter prefix ends at the first of two marked GBK pairs");
        }
    }

    const std::string mixed = "K\xe4\xb8\xadZABC k中Zabc K\xe4\xb8\xadZABC";
    const NativeByteRanges mixedMarks{{3, 7}, {23, 27}};
    for (const bool prefix : {true, false}) {
        EditorCoreObservation::SetNativeText(editor, mixed, mixedMarks);
        editor.Send(EmptyUndoBuffer);
        const auto query = prefix ? R"(k\xE4\xB8)" : R"(\xADZabc)";
        search.Configure({query, "X", {.matchCase = true, .transformBackslashes = true}, false});
        Require(!search.FindAll().count && !search.ReplaceAll().count && !editor.Send(CanUndo),
                "Match Case rejects different surrounding letters and partial Unicode matches");
        search.Configure({query, "X", {.transformBackslashes = true}, false});
        for (const auto direction : {SearchDirection::Forward, SearchDirection::Backward}) {
            const bool forward = direction == SearchDirection::Forward;
            const auto start = forward ? 0 : editor.Send(GetLength);
            editor.Send(SetSel, start, start);
            const auto found = search.Find(direction);
            const auto expected = (forward ? 0 : 20) + (prefix ? 0 : 5);
            Require(found.status == FindStatus::Found && found.start == expected && found.end == expected + 5,
                    "mixed literal matches across a native boundary and folds surrounding text");
            TestEditor::RequireSelection(&editor, expected, expected + 5, "select the complete mixed literal");
        }
        Require(search.FindAll().count == 2, "count mixed literals without splitting Unicode text");
        const auto part = prefix ? "X\xadZABC" : "K\xe4\xb8X";
        Require(search.ReplaceAll().count == 2 && Text(editor) == std::string(part) + " k中Zabc " + part,
                "replace mixed literals at both native boundaries");
        editor.Send(Undo);
        Require(Text(editor) == mixed && *editor.RawNativeBytes() == mixedMarks && !editor.Send(CanUndo),
                "Undo restores both mixed matches");
    }
    for (const bool matchCase : {false, true}) {
        const std::string sequence = "\xe4\xb8\xadZ\x81@\xe4\xb8\xadZ";
        const NativeByteRanges marks{{0, 10}};
        EditorCoreObservation::SetNativeText(editor, sequence, marks);
        editor.Send(EmptyUndoBuffer);
        search.Configure({R"(\xADZ\x81@\xE4\xB8)", "X", {.matchCase = matchCase, .transformBackslashes = true}, false});
        Require(search.FindAll().count == 1, "find three native pairs crossing apparent UTF-8 at both ends");
        editor.Send(GotoPos, sequence.size());
        const auto previous = search.Find(SearchDirection::Backward);
        Require(previous.status == FindStatus::Found && previous.start == 2 && previous.end == 8,
                "find the complete native sequence backwards");
        Require(search.ReplaceAll().count == 1 && Text(editor) == "\xe4\xb8X\xadZ",
                "keep the surrounding GBK characters during multi-pair replacement");
        editor.Send(Undo);
        Require(Text(editor) == sequence && *editor.RawNativeBytes() == marks && !editor.Send(CanUndo),
                "Undo restores the continuous native sequence");
        for (const auto* suffix : {"中", "🐉"}) {
            EditorCoreObservation::SetNativeText(editor, std::string("\xadZ\x81@") + suffix, {{0, 4}});
            search.Configure({wxString::FromUTF8(std::string(R"(\xADZ\x81@)") + suffix),
                              "X",
                              {.matchCase = matchCase, .transformBackslashes = true},
                              false});
            Require(search.FindAll().count == 1, "a Unicode suffix remains whole after multiple native pairs");
        }
    }
    for (const bool adjacent : {true, false}) {
        const std::string twoEnds = adjacent ? "\xe4\xb8\xadZ\xe4\xb8\xadZ" : "\xe4\xb8\xadZK\xe4\xb8\xadZ";
        const NativeByteRanges marks = adjacent ? NativeByteRanges{{0, 8}} : NativeByteRanges{{0, 4}, {7, 11}};
        EditorCoreObservation::SetNativeText(editor, twoEnds, marks);
        editor.Send(EmptyUndoBuffer);
        search.Configure(
            {adjacent ? R"(\xADZ\xE4\xB8)" : R"(\xADZk\xE4\xB8)", "X", {.transformBackslashes = true}, false});
        Require(search.FindAll().count == 1, "both ends of one match can cross apparent UTF-8 boundaries");
        editor.Send(SetSel, twoEnds.size() - 2, 2);
        Require(search.ReplaceInSelection().count == 1 && Text(editor) == "\xe4\xb8X\xadZ" &&
                    *editor.RawNativeBytes() == NativeByteRanges{{0, 2}, {3, 5}},
                "replacement keeps the outer native pairs intact");
        editor.Send(Undo);
        Require(Text(editor) == twoEnds && *editor.RawNativeBytes() == marks && !editor.Send(CanUndo),
                "Undo restores both ends of the native selection");
    }
}

void CheckNativeCaptureSave(EditorControl& editor, SearchSession& search) {
    using enum Message;
    const auto path = TestFiles::TemporaryDirectory("native-captures.txt");
    TestFiles::WriteBytes(path, "seed");
    DocumentSession document(editor);
    const EncodingChoice gbk(FileEncoding::Gbk, false, true);
    Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path), gbk}).status == OpenStatus::Opened,
            "open a native GBK session for capture replacement");
    CheckNativeMatchBoundaries(editor, search, document, path);
#ifdef __WXMSW__
    const auto checkFind = [&](const std::string& raw, const std::string& unicode) {
        const auto width = static_cast<intptr_t>(raw.size());
        EditorCoreObservation::SetNativeText(editor, raw + " " + unicode, {{0, width}});
        editor.Send(SetSel, width, 0);
        search.Configure({"", "", {}, false});
        const auto expected = wxString::FromUTF8(unicode);
        const auto selected = search.SelectionAsFindText(raw.size());
        const auto match = search.FindSelection(SearchDirection::Forward);
        const bool found = match && match->status == FindStatus::Found && match->start == width + 1 &&
                           match->end == editor.Send(GetLength);
        editor.Send(SetSel, width + 1, editor.Send(GetLength));
        const bool bounded =
            !search.SelectionAsFindText(raw.size() - 1) && search.SelectionAsFindText(raw.size()) == expected;
        if (selected != expected || !found || !bounded)
            std::println(stderr, "Native selection {}: decoded={} found={} bounded={}", raw.size(),
                         selected == expected, found, bounded);
        return selected == expected && found && bounded;
    };
    const bool gbkFind = checkFind("\x81@", "丂");
#endif
    EditorCoreObservation::SetNativeText(editor, "éé éé", {{0, 2}, {5, 7}});
    editor.Send(EmptyUndoBuffer);
    editor.Send(SelectAll);
    const auto pattern = wxString::FromUTF8("(é)(é)");
    search.Configure({pattern, "$1$2", {.regularExpression = true}, false});
    Require(!search.ReplaceAll().changed && !editor.Send(CanUndo), "identity captures keep their native ranges");
    search.Configure({pattern, "$2$1", {.regularExpression = true}, false});
    const auto result = search.ReplaceInSelection();
    Require(result.count == 2 && result.changed, "swapping equal-looking captures moves native bytes");
    const auto saved = [&](const std::string& expected) {
        Require(document.Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == expected,
                "saving preserves captured native bytes and encodes Unicode in the document page");
    };
    const std::string swapped = "\xa8\xa6\xc3\xa9 \xa8\xa6\xc3\xa9";
    saved(swapped);
    editor.Send(Undo);
    saved("\xc3\xa9\xa8\xa6 \xc3\xa9\xa8\xa6");
    editor.Send(Redo);
    saved(swapped);

    EditorCoreObservation::SetNativeText(editor, "éé", {{0, 4}});
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSavePoint);
    search.Configure({pattern, "$1$2", {.regularExpression = true}, false});
    Require(!search.ReplaceAll().changed && !editor.Send(CanUndo) && !editor.Send(GetModify),
            "splitting an unchanged native range across captures preserves the save point");
    EditorCoreObservation::SetNativeText(editor, "éé", {{0, 2}});
    editor.Send(EmptyUndoBuffer);
    search.Configure({pattern, "$2$2", {.regularExpression = true}, false});
    Require(search.ReplaceAll().changed && editor.RawNativeBytes()->empty(),
            "repeating the Unicode capture replaces an identical-looking native sequence");
    saved("\xa8\xa6\xa8\xa6");

    for (const bool regex : {false, true}) {
        EditorCoreObservation::SetNativeText(editor, "é é", {{0, 2}});
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(SetSel, 2, 0);
        if (regex)
            search.Configure({wxString::FromUTF8("(é)"), wxString::FromUTF8("é"), {.regularExpression = true}, false});
        else
            search.Configure({R"(\xC3\xA9)", R"(\u00E9)", {.transformBackslashes = true}, false});
        const bool changed = regex ? search.ReplaceAll().changed : search.ReplaceOne().changed;
        Require(changed && editor.RawNativeBytes()->empty() && editor.Send(GetModify),
                "literal Unicode replacement must clear matching native bytes even without a backreference");
        saved("\xa8\xa6 \xa8\xa6");
        editor.Send(Undo);
        Require(!editor.Send(CanUndo), "the already-Unicode match needs no extra edit");
        saved("\xc3\xa9 \xa8\xa6");
        editor.Send(Redo);
        saved("\xa8\xa6 \xa8\xa6");
    }
    for (const bool wildcard : {false, true}) {
        EditorCoreObservation::SetNativeText(editor, "éX éX", {{0, 2}, {4, 6}});
        editor.Send(EmptyUndoBuffer);
        editor.Send(SelectAll);
        const auto replacement = wildcard ? R"($0\xC3\xA9\u00E9$0)" : R"(\xC3\xA9\u00E9)";
        search.Configure(
            {wxString::FromUTF8("éX"), replacement, {.transformBackslashes = true, .wildcardSearch = wildcard}, false});
        const auto replaced = search.ReplaceInSelection();
        Require(replaced.changed && replaced.count == 2, "both transformed replacement targets changed");
        const std::string literal = "\xc3\xa9\xa8\xa6";
        const std::string capture = "\xc3\xa9X";
        const auto word = wildcard ? capture + literal + capture : literal;
        saved(word + " " + word);
        editor.Send(Undo);
        saved(capture + " " + capture);
        editor.Send(Redo);
        saved(word + " " + word);
    }
    EditorCoreObservation::SetNativeText(editor, "é", {{0, 2}});
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSavePoint);
    search.Configure({R"(\xC3\xA9)", R"(\xC3\xA9)", {.transformBackslashes = true}, false});
    const auto identical = search.ReplaceAll();
    Require(identical.count == 1 && !identical.changed && !editor.Send(CanUndo) && !editor.Send(GetModify),
            "replacing raw hex escapes with themselves preserves native bytes and history");
    for (const bool wildcard : {false, true}) {
        Load(editor, "X");
        search.Configure(
            {"X", R"(\x81\x40\x81\x5Cn)", {.transformBackslashes = true, .wildcardSearch = wildcard}, false});
        Require(search.ReplaceAll().changed, "insert GBK byte pairs with ASCII-range trail bytes");
        const std::string pairs = "\x81@\x81\x5cn";
        Require(Text(editor) == pairs && *editor.RawNativeBytes() == NativeByteRanges{{0, 4}},
                "a byte pair stays together and a trail backslash cannot escape the following n");
        saved(pairs);
#ifdef __WXMSW__
        editor.Send(SelectAll);
        Require(editor.SelectionUtf8() == "丂乗n", "copy decodes both complete GBK pairs");
#endif
        editor.Send(Undo);
        saved("X");
        editor.Send(Redo);
        saved(pairs);
    }
    Load(editor, "X");
    search.Configure({"X", R"(\x81@\x81\\n)", {.transformBackslashes = true, .wildcardSearch = true}, false});
    Require(search.ReplaceAll().changed && *editor.RawNativeBytes() == NativeByteRanges{{0, 4}},
            "literal ASCII and escaped backslashes can complete GBK pairs");
    saved("\x81@\x81\x5cn");
    const EncodingChoice western(FileEncoding::Windows1252, false, true);
    Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path), western}).status == OpenStatus::Opened,
            "open a single-byte ANSI session");
    for (const bool matchCase : {false, true}) {
        // The marked prefix and unmarked suffix have identical bytes.
        const std::string half = "é中Z";
        const std::string text = half + " " + half;
        const NativeByteRanges marked{{0, static_cast<intptr_t>(half.size())}};
        for (const auto& [query, start, end] : std::array{
                 std::tuple{R"(\xE4\xB8)", 2, 4}, std::tuple{R"(\xB8\xAD)", 3, 5}, std::tuple{R"(\xA9\xE4\xB8)", 1, 4},
                 std::tuple{R"(\xADZ)", 4, 6}, std::tuple{R"(\xC3\xA9\xE4)", 0, 3}}) {
            EditorCoreObservation::SetNativeText(editor, text, marked);
            editor.Send(EmptyUndoBuffer);
            search.Configure({query, "X", {.matchCase = matchCase, .transformBackslashes = true}, false});
            for (const auto direction : {SearchDirection::Forward, SearchDirection::Backward}) {
                editor.Send(GotoPos, direction == SearchDirection::Forward ? 0 : text.size());
                const auto found = search.Find(direction);
                Require(found.status == FindStatus::Found && found.start == start && found.end == end,
                        "a run of single-byte characters can start or end inside apparent UTF-8");
            }
            Require(search.FindAll().count == 1 && search.ReplaceAll().count == 1 &&
                        Text(editor) == text.substr(0, start) + "X" + text.substr(end),
                    "a byte sequence never splits the corresponding unmarked Unicode scalar");
            editor.Send(Undo);
            Require(Text(editor) == text && *editor.RawNativeBytes() == marked, "Undo restores single-byte runs");
        }
        EditorCoreObservation::SetNativeText(editor, "É é É é", {{0, 5}});
        search.Configure({R"(\xC3\xA9)", "X", {.matchCase = matchCase, .transformBackslashes = true}, false});
        const size_t expected = matchCase ? 2 : 3;
        Require(search.FindAll().count == expected && search.ReplaceAll().count == expected &&
                    Text(editor) == (matchCase ? "É X É X" : "É X X X"),
                "case folding applies to Unicode but cannot equate Windows-1252 bytes 89 and A9");
    }
    for (const bool matchCase : {false, true}) {
        for (const bool first : {true, false}) {
            // Only the first C3 A9 is two independent Windows-1252 bytes.
            EditorCoreObservation::SetNativeText(editor, "é é", {{0, 2}});
            editor.Send(EmptyUndoBuffer);
            search.Configure(
                {first ? R"(\xC3)" : R"(\xA9)", "X", {.matchCase = matchCase, .transformBackslashes = true}, false});
            const int pos = first ? 0 : 1;
            for (const auto direction : {SearchDirection::Forward, SearchDirection::Backward}) {
                editor.Send(GotoPos, direction == SearchDirection::Forward ? 0 : editor.Send(GetLength));
                const auto found = search.Find(direction);
                Require(found.status == FindStatus::Found && found.start == pos && found.end == pos + 1,
                        "search both ways for each independent single-byte character");
                TestEditor::RequireSelection(&editor, pos, pos + 1, "select only the requested Windows-1252 byte");
            }
            Require(search.FindAll().count == 1 && search.ReplaceAll().count == 1 &&
                        Text(editor) == (first ? "X\xa9 é" : "\xc3X é"),
                    "single-byte replacement leaves the adjacent byte and unmarked Unicode intact");
            saved(first ? "X\xa9 \xe9" : "\xc3X \xe9");
            editor.Send(Undo);
            Require(Text(editor) == "é é" && *editor.RawNativeBytes() == NativeByteRanges{{0, 2}} &&
                        !editor.Send(CanUndo),
                    "Undo restores the two marked single-byte characters");
        }
    }
    Load(editor, "X");
    search.Configure({"X", R"(\xE9\x5Cn)", {.transformBackslashes = true, .wildcardSearch = true}, false});
    Require(search.ReplaceAll().changed && *editor.RawNativeBytes() == NativeByteRanges{{0, 1}},
            "a single-byte page leaves the following backslash available to the formatter");
    saved("\xe9\n");
#ifdef __WXMSW__
    Require(checkFind("\xe9", "é") && gbkFind,
            "selection search decodes raw bytes and measures the selection limit in the document page");
#endif
    TestFiles::WriteBytes(path, "X");
    const EncodingChoice gb18030(FileEncoding::Gb18030, false, true);
    Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path), gb18030}).status == OpenStatus::Opened,
            "open a native GB18030 session");
    const std::string gbText = "\x94\x39\xfc\x36\x81@ 96@";
    EditorCoreObservation::SetNativeText(editor, gbText, {{0, 6}});
    editor.Send(EmptyUndoBuffer);
    for (const auto options :
         {SearchOptions{}, SearchOptions{.regularExpression = true}, SearchOptions{.wildcardSearch = true}}) {
        for (const auto* part : {"9", "6", "@"}) {
            search.Configure({part, "X", options, false});
            auto expected = gbText;
            expected[expected.rfind(part)] = 'X';
            Require(search.FindAll().count == 1 && search.ReplaceAll().count == 1 && Text(editor) == expected,
                    "search and replace skip ASCII-looking bytes inside GB18030 characters");
            editor.Send(Undo);
            Require(Text(editor) == gbText && *editor.RawNativeBytes() == NativeByteRanges{{0, 6}},
                    "Undo restores GB18030 characters and standalone ASCII");
        }
    }
    search.Configure({"(?=9)", "X", {.regularExpression = true}, false});
    Require(search.ReplaceAll().count == 1 && Text(editor) == gbText.substr(0, 7) + "X96@",
            "zero-width matches cannot insert text inside a four-byte GB18030 character");
    editor.Send(Undo);
    for (const auto& [query, start, end] :
         std::array{std::tuple{R"(\x94\x39\xFC\x36)", 0, 4}, std::tuple{R"(\x81\x40)", 4, 6}}) {
        search.Configure({query, "X", {.transformBackslashes = true}, false});
        editor.Send(GotoPos, gbText.size());
        const auto found = search.Find(SearchDirection::Backward);
        Require(found.status == FindStatus::Found && found.start == start && found.end == end,
                "backward hex search finds complete GB18030 characters");
        Require(search.ReplaceAll().count == 1 && Text(editor) == gbText.substr(0, start) + "X" + gbText.substr(end),
                "hex replacement consumes exactly one GB18030 character");
        saved(Text(editor));
        editor.Send(Undo);
        saved(gbText);
    }
    const std::string ideograph = "\x95\x32\x82\x36";
    // Keep the same word class so replacing the prefix cannot create a new word start.
    const std::string other = "\x95\x32\x82\x37";
    const auto words = ideograph + " " + ideograph + ideograph;
    EditorCoreObservation::SetNativeText(editor, words, {{0, 4}, {5, 13}});
    editor.Send(EmptyUndoBuffer);
    for (const bool whole : {true, false}) {
        search.Configure({R"(\x95\x32\x82\x36)",
                          R"(\x95\x32\x82\x37)",
                          {.wholeWord = whole, .transformBackslashes = true, .wordStart = !whole},
                          false});
        const auto count = whole ? 1U : 2U;
        Require(search.FindAll().count == count && search.ReplaceAll().count == count &&
                    Text(editor) == other + " " + (whole ? ideograph : other) + ideograph,
                "GB18030 hex matches distinguish complete words from prefixes");
        editor.Send(Undo);
        Require(Text(editor) == words && *editor.RawNativeBytes() == NativeByteRanges{{0, 4}, {5, 13}},
                "Undo restores the standalone GB18030 word and its longer neighbor");
    }
    for (const auto* replacement : {R"(\x94\x39\xFC\x36\x81\x5Cn)", R"(\x949\xFC6\x81\\n)"}) {
        Load(editor, "X");
        search.Configure({"X", replacement, {.transformBackslashes = true, .wildcardSearch = true}, false});
        const std::string bytes = "\x94\x39\xfc\x36\x81\x5cn";
        Require(search.ReplaceAll().changed && Text(editor) == bytes &&
                    *editor.RawNativeBytes() == NativeByteRanges{{0, 6}},
                "GB18030 replacement keeps digit trails and a literal backslash trail together");
        Require(document.Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == bytes,
                "save the exact four-byte and two-byte GB18030 sequences");
#ifdef __WXMSW__
        editor.Send(SelectAll);
        Require(editor.SelectionUtf8() == "😀乗n", "copy decodes GB18030 after wildcard replacement");
#endif
        editor.Send(Undo);
        Require(Text(editor) == "X" && editor.RawNativeBytes()->empty(), "Undo removes the complete GB18030 ranges");
    }
    std::filesystem::remove(path);
}

void CheckEscapeForms(EditorControl& editor, SearchSession& search) {
    const std::array<std::pair<const char*, std::string>, 7> forms{{
        {R"(\a\b\e\f\n\r\t\v\\)", "\a\b\x{1b}\f\n\r\t\v\\"},
        {R"(\x41\xFF\x00Z)", std::string("A\x{ff}\0Z", 4)},
        {R"(\u4E2D\uD83D\uDE00)", "中😀"},
        // Sonar treats literal replacement scalars as source-decoding errors.
        {R"(\uD800\u0041\uDC00)", "\u{FFFD}A\u{FFFD}"},
        {R"(\uD800\uD800\uDC00)", "\u{FFFD}𐀀"},
        {R"(\u0000\uD800\u0041\uDBFF\uDFFF)", std::string("\0\u{FFFD}A\u{10FFFF}", 9)},
        {R"(\x1 \xGG \u123 \uGGGG \q \0 \U00000041 \)", R"(\x1 \xGG \u123 \uGGGG \q \0 \U00000041 \)"},
    }};
    for (const auto& [escaped, expected] : forms) {
        Load(editor, "[" + expected + "]");
        search.Configure({escaped, "", {false, false, false, true}, false});
        const auto found = search.Find(SearchDirection::Forward);
        Require(found.status == FindStatus::Found && found.start == 1 && found.end == 1 + expected.size(),
                "original escape grammar selects exact document bytes");
        search.Configure({"[", escaped, {false, false, false, true}, false});
        editor.Send(Message::SetSel, 0, 1);
        Require(search.ReplaceOne().changed && Text(editor) == expected + expected + "]",
                "Replace One uses the same original transform grammar");
        editor.Send(Message::Undo);
        Require(Text(editor) == "[" + expected + "]", "transformed Replace One undoes exactly");
    }
    std::puts("PASS: controls, raw hex/NUL, Unicode/surrogates and invalid/incomplete escapes");
}

void CheckHistoryEscapes(EditorControl& editor) {
    SearchSession search(editor);
    for (const bool wildcard : {false, true}) {
        const SearchOptions options{.wildcardSearch = wildcard};
        search.Configure({"a\\tb", "old", options, false});
        search.Remember(true);
        search.Configure({"a\tb", "c\td", options, false});
        search.Remember(true);
        Load(editor, "a\\tb a\tb");
        search.Configure({search.RecentFind().front(), search.RecentReplace().front(), options, false});
        Require(search.ReplaceAll().count == 1 && Text(editor) == "a\\tb c\td",
                "literal tab history must not replace the two characters backslash and t");
        Require(search.RecentFind().size() >= 2 && search.RecentFind()[1] == "a\\tb",
                "literal and escaped tabs occupy distinct history entries");
    }
    const SearchOptions transform{.transformBackslashes = true};
    for (const auto& [input, expected] : std::array{
             std::pair{"a\\tb\nc", "a\tb\nc"},
             std::pair{"d\\x21\te", "d!\te"},
             std::pair{"odd\\\n", "odd\\\n"},
             std::pair{"even\\\\\n", "even\\\n"},
         }) {
        search.Configure({input, input, transform, false});
        search.Remember(true);
        Load(editor, expected);
        search.Configure({search.RecentFind().front(), "X", transform, false});
        Require(search.ReplaceAll().count == 1 && Text(editor) == "X",
                "find history retains escape semantics alongside literal control characters");
        search.Configure({"X", search.RecentReplace().front(), transform, false});
        Require(search.ReplaceAll().count == 1 && Text(editor) == expected,
                "replacement history restores the exact bytes including slash runs before controls");
    }

    const SearchOptions regex{.regularExpression = true};
    bool sameMatch = true;
    for (const auto& [pattern, expected] : std::array{
             std::pair{"\\Qa\tb\\E", "a\tb"},
             std::pair{"(?x)a\tb", "ab"},
             std::pair{"\\Qa\bb\\E", "a\bb"},
             std::pair{"(?x:a\fb)", "ab"},
             std::pair{"\\Qa\nb\\E", "a\nb"},
             std::pair{"\\Qa\r\nb", "a\r\nb"},
             std::pair{"\\Qa\\\nb\\E", "a\\\nb"},
             std::pair{"\\Q雪\t\n\\E+", "雪\t\n\n"},
             std::pair{"(?x:a\nb)c\nd", "abc\nd"},
             std::pair{"(?x)a # skip\nb", "ab"},
             std::pair{"(?x)a # skip\r\nb", "ab"},
             std::pair{"(?x)a\\\nb", "a\nb"},
             std::pair{"(?x)a(?-x:\r\n)b", "a\r\nb"},
             std::pair{"(?x)a[\\t\n]b", "a\nb"},
             std::pair{"a\\c\tb", "a\tb"},
             std::pair{"a\\c\nb", "a\nb"},
             std::pair{"a\\c\r\nb", "a\r\nb"},
             std::pair{"(?x)a\\c\nb", "a\nb"},
             std::pair{"a[\\c\n]b", "a\nb"},
             std::pair{"a[\\c]\n]b", "a\nb"},
             std::pair{"a[\\c\\\n]b", "a\nb"},
             std::pair{"a[\\\\c\n]b", "a\nb"},
             std::pair{"a\\\\c\nb", "a\\c\nb"},
             std::pair{"\\Qa\\c\nb\\E", "a\\c\nb"},
         }) {
        Load(editor, expected);
        search.Configure({wxString::FromUTF8(pattern), "X", regex, false});
        if (search.FindAll().count != 1) {
            std::println(stderr, "Submitted pattern did not match [{}]", pattern);
            sameMatch = false;
            continue;
        }
        search.Remember(false);
        Require(search.RecentFind().front().find_first_of("\r\n") == wxString::npos,
                "a saved pattern occupies a single INI line");
        if (std::string_view(pattern).contains("# skip"))
            Require(search.RecentFind().front().Contains("# skip"), "a recalled pattern retains its comment");
        search.Configure({search.RecentFind().front(), "X", regex, false});
        if (search.ReplaceAll().count != 1 || Text(editor) != "X") {
            std::println(stderr, "Regex history changed the match for [{}]", search.Request().query.utf8_str().data());
            sameMatch = false;
        }
    }
    Require(sameMatch, "regex history preserves controls in quoted spans, extended mode and control escapes");
    search.Configure({"(\\d+)\n", "\\1\t", regex, false});
    search.Remember(true);
    Load(editor, "42\n");
    search.Configure({search.RecentFind().front(), search.RecentReplace().front(), regex, false});
    Require(search.ReplaceAll().count == 1 && Text(editor) == "42\t",
            "history preserves regex classes and capture references next to literal controls");

    const SearchOptions wildcard{.wildcardSearch = true};
    for (const auto options : {regex, SearchOptions{.regularExpression = true, .boostRegex = false}, wildcard}) {
        for (const char control : {'\x01', '\x1f', '\x7f'}) {
            const auto replacement = std::string("$0") + control + "!\n";
            const auto expected = std::string("X") + control + "!\n";
            search.Configure({"X", wxString::FromUTF8(replacement), options, false});
            search.Remember(true);
            Load(editor, "X");
            Require(search.ReplaceAll().count == 1 && Text(editor) == expected,
                    "a literal control follows a capture in the submitted replacement");
            editor.Send(Message::Undo);
            search.Configure({"X", search.RecentReplace().front(), options, false});
            Require(search.ReplaceAll().count == 1 && Text(editor) == expected,
                    "recalling a capture replacement preserves literal controls without named escapes");
        }
    }
    search.Configure({"a?", "\\0\t", wildcard, false});
    search.Remember(true);
    Load(editor, "ab");
    search.Configure({search.RecentFind().front(), search.RecentReplace().front(), wildcard, false});
    Require(search.ReplaceAll().count == 1 && Text(editor) == "ab\t",
            "wildcard history retains the replacement formatter's full match reference");

    for (bool boost : {true, false}) {
        const SearchOptions options{.regularExpression = true, .boostRegex = boost};
        for (size_t slashes = 1; slashes <= 4; ++slashes) {
            const auto pattern = "a" + std::string(slashes, '\\') + "\tb";
            const auto value = "a" + std::string(slashes / 2, '\\') + "\tb";
            Load(editor, value);
            search.Configure({wxString::FromUTF8(pattern), "", options, false});
            Require(search.Find(SearchDirection::Forward).status == FindStatus::Found,
                    "a backslash can quote a literal tab in a regex");
            search.Remember(false);
            editor.Send(Message::SetSel, 0, 0);
            search.Configure({search.RecentFind().front(), "", options, false});
            Require(search.Find(SearchDirection::Forward).status == FindStatus::Found,
                    "recalling a regex with a quoted tab keeps the same number of literal backslashes");
        }
        for (const char control : {'\b', '\v'}) {
            const std::string value(1, control);
            Load(editor, "a\n" + value + "b" + value);
            search.Configure({wxString::FromUTF8(value), "", options, false});
            const auto direct = search.Find(SearchDirection::Forward);
            Require(direct.status == FindStatus::Found && direct.start == 2 && direct.end == 3,
                    "literal backspace and vertical tab each match one byte");
            search.Remember(false);
            const auto saved = search.RecentFind().front();
            editor.Send(Message::SetSel, 0, 0);
            search.Configure({saved, "", options, false});
            const auto found = search.Find(SearchDirection::Forward);
            Require(found.status == FindStatus::Found && found.start == direct.start && found.end == direct.end,
                    "regex history recalls the control byte instead of a word boundary or line ending");
        }
    }
}
class BackslashApp final : public wxApp {
public:
    bool OnInit() override {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        // wxWidgets owns top-level windows and deletes them after Destroy().
        auto* frame = new wxFrame(nullptr, wxID_ANY, "wxnotepad backslash transforms");
        auto* editor = new EditorControl(frame);
        frame->Show();
        CallAfter([this, frame, editor] {
            try {
                SearchSession search(*editor);
                Require(!search.Request().options.transformBackslashes, "transform default is off");
                Load(*editor, "中\r\n\t文 中\r\n\t文");
                search.Configure({"\\u4E2D\\r\\n\\t\\u6587", "", {false, false, false, true}, false});
                const auto first = search.Find(SearchDirection::Forward);
                Require(first.status == FindStatus::Found && first.start == 0 && first.end == 9,
                        "transformed multiline query selects UTF-8 bytes");
                const auto second = search.Find(SearchDirection::Forward);
                Require(second.status == FindStatus::Found && second.start == 10 && second.end == 19,
                        "Find Next shares transformed query");
                editor->Send(Message::SetSel, 19, 19);
                const auto previous = search.Find(SearchDirection::Backward);
                Require(previous.status == FindStatus::Found && previous.start == 10 && previous.end == 19,
                        "literal Previous supports transformed multiline ranges");
                auto markedRequest = search.Request();
                markedRequest.bookmarkMatchedLines = true;
                search.Configure(markedRequest);
                Require(search.FindAll().count == 2 && editor->Send(Message::IndicatorValueAt, 8, 0) &&
                            editor->Send(Message::IndicatorValueAt, 8, 18) &&
                            (editor->Send(Message::MarkerGet, 0) & 1) && (editor->Send(Message::MarkerGet, 1) & 1) &&
                            (editor->Send(Message::MarkerGet, 2) & 1),
                        "Find All shares transformed bytes and bookmarks multiline matches");
                std::puts("PASS: transformed multiline Find Next/Previous and UTF-8 positions");
                Load(*editor, "中\r\n\t文 中\r\n\t文");
                search.Configure({R"(\u4E2D\r\n\t\u6587)", R"(\u6587\n$1\1\\)", {false, false, false, true}, false});
                const auto all = search.ReplaceAll();
                Require(all.count == 2 && all.changed && Text(*editor) == "文\n$1\\1\\ 文\n$1\\1\\",
                        "literal transforms preserve capture spellings as literal bytes");
                editor->Send(Message::Undo);
                Require(Text(*editor) == "中\r\n\t文 中\r\n\t文" && !editor->Send(Message::GetModify),
                        "transformed Replace All is one undo action");
                search.Configure(
                    {"\\u4E2D\\r\\n\\t\\u6587", "\\u4E2D\\r\\n\\t\\u6587", {false, false, false, true}, false});
                Require(search.ReplaceAll().count == 2 && editor->Send(Message::CanRedo) &&
                            !editor->Send(Message::GetModify),
                        "unchanged transformed replacement retains redo and save point");
                search.Configure({"missing\\n", "changed", {false, false, false, true}, false});
                Require(search.ReplaceAll().count == 0 && editor->Send(Message::CanRedo),
                        "transformed no-match replacement preserves history");
                std::puts("PASS: transformed replacement bytes, capture distinction, Undo and no-op history");
                CheckJoinedCharacters(*editor, search);
                CheckPartialUtf8(*editor, search);
                CheckNativeCaptures(*editor, search);
                CheckNativeCaptureSave(*editor, search);
                CheckEscapeForms(*editor, search);
                Load(*editor, std::string("\0a \0A", 5));
                search.Configure({"\\x00a", "", {.transformBackslashes = true}, false});
                Require(search.FindAll().count == 2, "case-insensitive Find All also folds characters after NUL");
                Load(*editor, "\x{ff}a \x{ff}A");
                search.Configure({"\\xFFa", "", {.transformBackslashes = true}, false});
                Require(search.FindAll().count == 2, "case-insensitive Find All folds text next to a raw byte");
                Load(*editor, "first\nsecond\n");
                search.Configure({"first\\n", "", {.transformBackslashes = true}, false, true});
                Require(search.FindAll().count == 1 && (editor->Send(Message::MarkerGet, 0) & 1) &&
                            !(editor->Send(Message::MarkerGet, 1) & 1),
                        "a match ending at a line boundary bookmarks only the line containing its bytes");
                Load(*editor, "a\nb a\nb a\nb");
                editor->Send(Message::SetSel, 4, 7);
                search.Configure({"a\\nb", "X\\tY", {false, false, false, true}, false});
                Require(search.ReplaceInSelection().count == 1 && Text(*editor) == "a\nb X\tY a\nb",
                        "selection replacement shares transformed multiline bytes");
                editor->Send(Message::Undo);
                Require(Text(*editor) == "a\nb a\nb a\nb", "selection replacement undoes in one action");
                Load(*editor, "\\n\n");
                search.Configure({"\\n", "", {}, false});
                Require(search.Find(SearchDirection::Forward).end == 2, "default literal input is unchanged");
                std::puts("PASS: transformed selection replacement and unchanged default literal mode");
                const wxString path = wxFileName::CreateTempFileName("wxnotepad-backslashes-");
#ifdef __WXMSW__
                const std::filesystem::path nativePath(path.ToStdWstring());
#else
                const std::filesystem::path nativePath(path.ToStdString(wxConvUTF8));
#endif
                const std::string original("\x{ff}\x{fe}\x{2d}\x{4e}\x{0d}\0\x{0a}\0\x{87}\x{65}", 10);
                {
                    std::ofstream file(nativePath, std::ios::binary);
                    file.write(original.data(), static_cast<std::streamsize>(original.size()));
                }
                DocumentSession document(*editor);
                Require(document.Load(DocumentLoad::Open{path}).status == OpenStatus::Opened,
                        "open independent UTF-16LE fixture");
                search.Configure({"\\u4E2D\\r\\n\\u6587", "\\u6587\\t\\u4E2D", {false, false, false, true}, false});
                const auto encodedMatch = search.Find(SearchDirection::Forward);
                Require(encodedMatch.start == 0 && encodedMatch.end == 8 && search.ReplaceOne().changed,
                        "encoded file search still uses UTF-8 editor positions");
                Require(document.Save().status == SaveStatus::Saved, "save transformed UTF-16LE replacement");
                std::ifstream saved(nativePath, std::ios::binary);
                const std::string bytes{std::istreambuf_iterator<char>(saved), std::istreambuf_iterator<char>()};
                saved.close();
                wxRemoveFile(path);
                Require(bytes == std::string("\x{ff}\x{fe}\x{87}\x{65}\x{09}\0\x{2d}\x{4e}", 8),
                        "independent disk bytes preserve file encoding after transformed replacement");
                std::puts("PASS: independent UTF-16LE disk bytes and UTF-8 search positions");
                SearchSession nativeSearch(*editor);
                FindResult nativeResult{FindStatus::NotFound};
                auto ownedDialog = std::make_unique<FindReplaceDialog>(
                    frame, *editor, nativeSearch, [&nativeResult](const FindResult& result) { nativeResult = result; },
                    [](wxKeyEvent& event) { event.Skip(); }, 0);
                auto* dialog = ownedDialog.get();
                dialog->Present(false, 0);
                auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", dialog), wxTextCtrl);
                auto* replacement = wxDynamicCast(wxWindow::FindWindowByName("Replacement text", dialog), wxTextCtrl);
                auto* transform =
                    wxDynamicCast(wxWindow::FindWindowByName("Transform backslashes", dialog), wxCheckBox);
                auto* regex = wxDynamicCast(wxWindow::FindWindowByName("Regular expression", dialog), wxCheckBox);
                Require(query && replacement && transform && regex && transform->IsEnabled() && !transform->GetValue(),
                        "native Find exposes enabled unchecked transform option");
                NativeSearch::Toggle(regex, true);
                NativeSearch::Toggle(transform, true);
                Require(!regex->GetValue() && transform->GetValue(), "checking transform unchecks regular expression");
                Load(*editor, "\\n\n");
                query->SetValue("\\n");
                NativeSearch::Click(dialog, wxID_FORWARD);
                Require(nativeResult.status == FindStatus::Found && nativeResult.start == 2 && nativeResult.end == 3,
                        "native Find applies transformed newline");
                NativeSearch::Toggle(regex, true);
                Require(regex->GetValue() && !transform->GetValue() && transform->IsEnabled(),
                        "checking regex unchecks transform while keeping it enabled");
                dialog->Present(true, 0);
                wxYield();
                NativeSearch::Toggle(transform, true);
                Require(transform->GetValue() && !regex->GetValue(), "replacement view enables transform exclusively");
                query->SetValue("\\n");
                replacement->SetValue("\\t$1");
                NativeSearch::Click(dialog, wxID_REPLACE_ALL);
                if (Text(*editor) != "\\n\t$1")
                    std::println(stderr, "Native bytes [{}]; transform={:d} regex={:d} replacement=[{}]",
                                 Text(*editor).c_str(), nativeSearch.Request().options.transformBackslashes,
                                 nativeSearch.Request().options.regularExpression,
                                 nativeSearch.Request().replacement.utf8_str().data());
                Require(Text(*editor) == "\\n\t$1",
                        "native Replace shares literal transform without capture formatting");
                editor->Send(Message::Undo);
                Require(Text(*editor) == "\\n\n", "native transformed Replace All undoes once");
                NativeSearch::Toggle(transform, false);
                editor->Send(Message::SetSel, 0, 0);
                NativeSearch::Click(dialog, wxID_FORWARD);
                Require(nativeResult.start == 0 && nativeResult.end == 2,
                        "unchecking transform searches input backslashes literally");
                std::puts("PASS: native Find/Replace transform control, regex exclusion and enabled/off behavior");
                editor->Send(Message::SetSel, 2, 3);
                dialog->Present(true, SelectOption_CopySelectionAsFindText);
                Require(!transform->GetValue(), "returning to the existing literal draft keeps transform disabled");
                NativeSearch::Click(dialog, wxID_CANCEL);
                dialog->Present(false, SelectOption_CopySelectionAsFindText);
                Require(transform->GetValue(), "a newly seeded newline enables the draft transform");
                NativeSearch::Click(dialog, wxID_CANCEL);
                Require(!dialog->IsShown(), "cancel closes the seeded newline draft");
                editor->Send(Message::SetSel, 0, 2);
                nativeSearch.ReplaceNext();
                Require(Text(*editor) == "\\t$1\n",
                        "unsubmitted selection seeds cannot reinterpret a literal replacement");
                Load(*editor, "\b\v a\n\b\v");
                editor->Send(Message::SetSel, 0, 2);
                nativeSearch.Configure({"", "", {.regularExpression = true}, false});
                dialog->Present(false, SelectOption_CopySelectionAsFindText);
                NativeSearch::Click(dialog, wxID_FORWARD);
                Require(nativeResult.status == FindStatus::Found && nativeResult.start == 5 && nativeResult.end == 7,
                        "regex prefill finds literal backspace and vertical tab instead of the preceding newline");
                NativeSearch::Click(dialog, wxID_CANCEL);
                Load(*editor, "中\n文 中\n文");
                editor->Send(Message::SetSel, 0, 7);
                SearchSession seededSearch(*editor);
                FindResult seededResult{FindStatus::NotFound};
                auto ownedSeededDialog = std::make_unique<FindReplaceDialog>(
                    frame, *editor, seededSearch, [&seededResult](const FindResult& result) { seededResult = result; },
                    [](wxKeyEvent& event) { event.Skip(); }, 2);
                auto* seededDialog = ownedSeededDialog.get();
                seededDialog->Present(false, 2);
                const auto* seededQuery =
                    wxDynamicCast(wxWindow::FindWindowByName("Find query", seededDialog), wxTextCtrl);
                const auto* seededTransform =
                    wxDynamicCast(wxWindow::FindWindowByName("Transform backslashes", seededDialog), wxCheckBox);
                Require(seededQuery && seededTransform && seededQuery->GetValue() == wxString::FromUTF8("中\\n文") &&
                            seededTransform->GetValue(),
                        "selected multiline query seeds original escaping and enables transform");
                seededDialog->Present(true, SelectOption_CopySelectionAsFindText, true);
                Require(seededTransform->GetValue(), "mode switches retain the seeded draft's transform");
                seededDialog->Present(false, SelectOption_CopySelectionAsFindText, true);
                NativeSearch::Click(seededDialog, wxID_FORWARD);
                Require(seededResult.status == FindStatus::Found && seededResult.start == 8 && seededResult.end == 15,
                        "seeded escaped query finds the next actual multiline UTF-8 range");
                seededDialog->Present(true, 2);
                wxYield();
                auto* seededReplacement =
                    wxDynamicCast(wxWindow::FindWindowByName("Replacement text", seededDialog), wxTextCtrl);
                Require(seededReplacement, "seeded replacement view exposes replacement input");
                seededReplacement->SetValue("\\u4E2D\\t\\u6587");
                NativeSearch::Click(seededDialog, wxID_REPLACE);
                Require(Text(*editor) == "中\n文 中\t文", "seeded Find and Replace share transformed query bytes");
                editor->Send(Message::Undo);
                Require(Text(*editor) == "中\n文 中\n文", "seeded transformed replacement undoes exactly");
                std::puts("PASS: selected multiline query seeding, automatic transform and actual Find/Replace");
                CheckHistoryEscapes(*editor);
                frame->Destroy();
                ExitMainLoop();
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
                frame->Destroy();
                ExitMainLoop();
            }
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
wxIMPLEMENT_APP(BackslashApp);
