#include "syntax_menu_helpers.h"
#include "diagnostics/print.h"
#include "status_helpers.h"
#include "app/editor_frame.h"
#include "steady_stopwatch.h"
#include "editor/editor_control.h"
#include "editor/go_to_location.h"
#include "editor/platform/clipboard.h"
#include "encoded_file_helpers.h"
#include "settings/settings_store.h"
#include "tab_settings_helpers.h"
#include "native_fold_helpers.h"
#include "native_selection_helpers.h"
#include <SciLexer.h>
#include <ScintillaStructures.h>
#include <wx/apptrait.h>
#include <wx/statusbr.h>
#include <wx/textctrl.h>
#include <wx/dialog.h>
#include <wx/ffile.h>
#include <wx/filename.h>
#include <wx/log.h>
#include <cstdio>
#include <initializer_list>
#include <print>
#include <stdexcept>
#include <memory>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void Pass(const char* message) {
    std::puts(message);
    std::fflush(stdout);
}
#ifdef __WXGTK__
class PendingNativeActivity final {
public:
    explicit PendingNativeActivity(EditorControl* editor) {
        if (!GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(GTK_WIDGET(editor->GetHandle())))) {
            source_ = g_idle_add(+[](gpointer) -> gboolean { return G_SOURCE_CONTINUE; }, nullptr);
            Require(source_ != 0, "keep native activity queued while observing real status paints");
        }
    }
    PendingNativeActivity(const PendingNativeActivity&) = delete;
    PendingNativeActivity& operator=(const PendingNativeActivity&) = delete;
    PendingNativeActivity(PendingNativeActivity&&) = delete;
    PendingNativeActivity& operator=(PendingNativeActivity&&) = delete;
    ~PendingNativeActivity() {
        if (source_) g_source_remove(source_);
    }

private:
    guint source_ = 0;
};
#endif
void Status(EditorFrame* frame, const wxString& expected) {
    auto* status = frame->GetStatusBar();
    Require(status->GetFieldsCount() >= 2, "status must expose a position field");
    // Native Wayland configure and paint acknowledgements arrive asynchronously.
    TestClock::StopWatch clock;
    do {
        NativeFold::Paint(frame->Editor());
        if (StatusPosition(frame) == expected) return;
        wxMilliSleep(10);
    } while (clock.Time() < 2000);
    const auto actual = StatusPosition(frame);
    if (actual != expected)
        std::println(stderr, "Status: {}; expected {}", actual.utf8_str().data(), expected.utf8_str().data());
    Require(actual == expected, "status must describe the active logical caret");
}
void PressRight(EditorControl* editor, bool shift = false);
void Mouse(EditorControl* editor, intptr_t position, bool shift = false);
void PartialSelectionCounts(EditorControl* editor, intptr_t start, intptr_t end) {
    using enum Scintilla::Message;
    for (intptr_t first = start; first < end; ++first) {
        for (intptr_t last = first + 1; last <= end; ++last) {
            for (const bool reverse : {false, true}) {
                const auto anchor = reverse ? last : first;
                const auto caret = reverse ? first : last;
                editor->Send(SetSel, anchor, caret);
                Require(editor->SelectionCharacterCount() == 1 &&
                            editor->SelectionByteCount() == static_cast<uint64_t>(last - first),
                        "selecting part of one character counts it once and reports the exact selected bytes");
                TestEditor::RequireSelection(editor, anchor, caret, "counting a fragment preserves its direction");
            }
        }
    }
}
void CheckCountBounds(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto length = editor->Send(GetLength);
    Scintilla::TextToFindFull count{{-1, length + 5}, nullptr, 0, {7, 1}};
    editor->Send(CountCharactersAndColumns, 0, reinterpret_cast<intptr_t>(&count));
    Require(count.chrgText.cpMin == 12 && count.chrgText.cpMax == 8 && count.chrg.cpMin == -1 &&
                count.chrg.cpMax == length + 5,
            "clipped counts preserve the query and accumulate only existing characters and columns");
    Require(editor->Send(CountCharacters, 0, length + 5) == 5 && editor->Send(CountCharacters, length, length + 5) == 0,
            "a stale character range stops at the current end of the document");
}

void CheckRelativeOffsets(EditorControl* editor, std::initializer_list<intptr_t> characters,
                          std::initializer_list<intptr_t> units) {
    using enum Scintilla::Message;
    const auto check = [&](auto positions, Scintilla::Message query, Scintilla::Message count) {
        for (intptr_t from = 0; from < std::ssize(positions); ++from) {
            const auto start = positions.begin()[from];
            for (intptr_t to = 0; to < std::ssize(positions); ++to) {
                const auto end = positions.begin()[to];
                const auto actual = editor->Send(query, start, to - from);
                if (actual != end)
                    std::println(stderr, "relative query {} start={} change={} actual={} expected={}",
                                 std::to_underlying(query), start, to - from, actual, end);
                Require(actual == end, "relative offsets respect native and UTF-8 boundaries in both directions");
                if (from <= to)
                    Require(editor->Send(count, start, end) == to - from,
                            "native counts agree with their relative positions");
            }
        }
    };
    check(characters, PositionRelative, CountCharacters);
    check(units, PositionRelativeCodeUnits, CountCodeUnits);
}

void RelativePositions(EditorControl* editor) {
    using enum Scintilla::Message;
    TestEditor::ResetStream(editor, "a😀中\r\n🌲z");
    CheckRelativeOffsets(editor, {0, 1, 5, 8, 9, 10, 14, 15}, {0, 1, 3, 5, 8, 9, 10, 12, 14, 15});
    const bool clipped =
        editor->Send(PositionRelativeCodeUnits, 5, -100) == 0 &&
        editor->Send(PositionRelativeCodeUnits, 8, 100) == 15 && editor->Send(PositionRelativeCodeUnits, 5, -4) == 0 &&
        editor->Send(PositionRelativeCodeUnits, 8, 8) == 15 && editor->Send(CountCodeUnits, 0, 100) == 9 &&
        editor->Send(PositionRelative, 5, -100) == 0 && editor->Send(PositionRelative, 8, 100) == 15;
    Require(clipped, "relative position queries clip requests at either document edge");
    TestEditor::ResetStream(editor, "\tab中x");
    const auto width = editor->Send(GetTabWidth);
    editor->Send(SetTabWidth, 4);
    CheckCountBounds(editor);
    editor->Send(SetTabWidth, width);
}

void PartialCaretStatus(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestEditor::ResetStream(editor, "a😀z\r\n", 2, 2);
    for (const auto offset : {2, 3, 4, 7, 6}) {
        editor->Send(SetSel, offset, offset);
        const bool emoji = offset < editor->Send(GetLineEndPosition, 0);
        Status(frame, emoji ? "Ln 1, Col 2" : "Ln 1, Col 4");
        auto* status = frame->GetStatusBar();
        Require(status->GetStatusText(StatusField::Character) == (emoji ? "Ch 2 / 3" : "Ch 4 / 3") &&
                    status->GetStatusText(StatusField::Column) == (emoji ? "Col 2 / 3" : "Col 4 / 3"),
                "split UTF-8 and CRLF offsets cannot inflate cached line totals");
        TestEditor::RequireSelection(editor, offset, offset, "position reporting preserves the requested byte offset");
    }
    PartialSelectionCounts(editor, 1, 5);
    PartialSelectionCounts(editor, 6, 7);
    PartialSelectionCounts(editor, 7, 8);
    editor->Send(SetSel, 6, 8);
    Require(editor->SelectionCharacterCount() == 2, "CR and LF remain separately counted");
}
void NativeRectangleSteps(EditorControl* editor, intptr_t start, intptr_t end) {
    using enum Scintilla::Message;
    const auto original = TestEditor::Text(editor);
    const auto raw = editor->RawNativeBytes();
    const auto erased = original.substr(0, start) + original.substr(end);
    for (const bool right : {true, false}) {
        const auto from = right ? start : end;
        const auto to = right ? end : start;
        const auto exactRectangle = [&] {
            return editor->Send(SelectionIsRectangle) && editor->Send(GetRectangularSelectionAnchor) == from &&
                   editor->Send(GetRectangularSelectionCaret) == to && editor->Send(GetSelectionNAnchor, 0) == from &&
                   editor->Send(GetSelectionNCaret, 0) == to;
        };
        editor->Send(SetSel, from, from);
        editor->Send(SetRectangularSelectionAnchor, from);
        editor->Send(SetRectangularSelectionCaret, to);
        Require(exactRectangle(), "restoring rectangle endpoints selects exactly the requested native bytes");
        editor->Send(SetRectangularSelectionAnchorVirtualSpace, 0);
        editor->Send(SetRectangularSelectionCaretVirtualSpace, 0);
        Require(exactRectangle(), "resetting virtual space preserves both native endpoints");
        editor->Send(SetRectangularSelectionCaret, from);
        editor->Send(SetRectangularSelectionAnchor, to);
        Require(editor->Send(GetSelectionNAnchor, 0) == to && editor->Send(GetSelectionNCaret, 0) == from,
                "moving the rectangle anchor also preserves native byte positions");
        editor->Send(SetSel, from, from);
        editor->Send(right ? CharRightRectExtend : CharLeftRectExtend);
        Require(exactRectangle(), "rectangle extension selects one complete native character");
        const auto zoom = editor->Send(GetZoom);
        editor->Send(ZoomIn);
        Require(editor->Send(GetZoom) != zoom, "zoom changes for the native rectangle");
        if (!exactRectangle())
            std::println(stderr, "Zoom {}..{} got corners {}..{} and range {}..{}", from, to,
                         editor->Send(GetRectangularSelectionAnchor), editor->Send(GetRectangularSelectionCaret),
                         editor->Send(GetSelectionNAnchor, 0), editor->Send(GetSelectionNCaret, 0));
        Require(exactRectangle(), "zooming preserves the native rectangle before repaint");
        NativeFold::Paint(editor);
        Require(exactRectangle(), "zooming preserves the native rectangle byte range after repaint");
        editor->Send(SetZoom, zoom);
        NativeFold::Paint(editor);
        Require(exactRectangle(), "resetting zoom preserves the selected native character");
        editor->Send(right ? CharLeftRectExtend : CharRightRectExtend);
        Require(editor->Send(GetSelectionEmpty) && editor->Send(GetRectangularSelectionCaret) == from &&
                    editor->Send(GetSelectionNCaret, 0) == from,
                "reversing a native rectangle step returns to its initial byte boundary");
        editor->Send(right ? CharRightRectExtend : CharLeftRectExtend);
        for (const auto command : {Clear, Redo, Clear}) {
            editor->Send(command);
            Require(TestEditor::Text(editor) == erased, "only the selected native character is removed");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == original && *editor->RawNativeBytes() == *raw && exactRectangle(),
                    "Undo restores the native bytes, markings and exact selection for another Delete");
        }
    }
    editor->Send(SetSel, start, start);
}
void SplitNativeCharacters(EditorFrame* frame, FileEncoding encoding, std::string_view character) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const TestFiles::TemporaryRoot directory;
    const auto path = directory.Path() / "split-native.txt";
    TestFiles::WriteBytes(path, "seed");
    const EncodingChoice choice(encoding, false, true);
    Require(frame->OpenRestartDocument(TestFiles::Filename(path), choice, {}, false, 0, 0).status == OpenStatus::Opened,
            "open a native file for measured splits");
    std::string source;
    for (int i = 0; i < 20; ++i)
        source += character;
    const NativeByteRanges raw{{0, static_cast<intptr_t>(source.size())}};
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes(source, raw);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    editor->Send(SelectAll);
    constexpr auto bodyStyle = std::to_underlying(Scintilla::StylesCommon::Default);
    const auto unit = editor->Send(TextWidth, bodyStyle, reinterpret_cast<intptr_t>("X"));
    using enum Scintilla::EndOfLine;
    for (const auto& [columns, mode] : {std::pair{2, Lf}, {3, CrLf}, {4, Cr}, {5, CrLf}, {6, Cr}, {7, Lf}}) {
        editor->Send(SetEOLMode, std::to_underlying(mode));
        editor->Send(TargetWholeDocument);
        editor->Send(LinesSplit, columns * unit);
        Require(editor->Send(GetLineCount) > 1, "a narrow view splits a line of native characters");
        const auto split = TestEditor::Text(editor);
        const std::string_view eol = mode == CrLf ? "\r\n" : mode == Cr ? "\r" : "\n";
        std::string joined;
        for (intptr_t line = 0; line < editor->Send(GetLineCount); ++line) {
            const auto start = editor->Send(PositionFromLine, line);
            const auto end = editor->Send(GetLineEndPosition, line);
            Require(end > start && (end - start) % character.size() == 0,
                    "each line contains complete native characters");
            joined.append(split, start, end - start);
            if (end < editor->Send(GetLength))
                Require(split.substr(end, eol.size()) == eol, "splitting uses the requested line ending");
        }
        Require(joined == source, "splitting neither drops nor duplicates a native character");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == source && *editor->RawNativeBytes() == raw && !editor->Send(CanUndo),
                "Undo restores one intact native line");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == split && frame->Save().status == SaveStatus::Saved &&
                    TestFiles::Bytes(path) == split,
                "Redo saves the same native characters and line endings");
        editor->Send(Undo);
    }
    const auto size = static_cast<intptr_t>(source.size());
    const auto before = source + "\n" + source;
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes(before, {{0, size}, {size + 1, 2 * size + 1}});
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSel, 0, 0);
    const auto anchor = size - static_cast<intptr_t>(character.size());
    editor->Send(SetRectangularSelectionAnchor, anchor);
    editor->Send(SetRectangularSelectionCaret, 2 * size + 1);
    editor->Send(TargetFromSelection);
    editor->Send(LinesSplit, 5 * unit);
    const auto after = TestEditor::Text(editor);
    const auto marked = editor->RawNativeBytes();
    const auto check = [&] {
        Require(after.starts_with(source + "\n") && editor->Send(GetLineCount) > 2 &&
                    TestEditor::Text(editor) == after && *editor->RawNativeBytes() == *marked &&
                    !editor->Send(SelectionIsRectangle) && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetSelectionNAnchor, 0) == anchor && editor->Send(GetSelectionNCaret, 0) == size &&
                    editor->Send(GetSelectionNCaret, 1) == editor->Send(GetLength),
                "native Split and Redo keep both selected suffixes without selecting the new rows between them");
    };
    check();
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == before && editor->Send(SelectionIsRectangle) && !editor->Send(CanUndo),
            "Undo restores the native rectangle in one step");
    editor->Send(Redo);
    check();
    editor->Send(SetSavePoint);
}
void NativeVirtualTarget(EditorControl* editor) {
    using enum Scintilla::Message;
    constexpr std::string_view pair = "\x81]";
    const auto tabs = editor->Send(GetUseTabs);
    const auto width = editor->Send(GetTabWidth);
    editor->Send(SetUseTabs, 1);
    editor->Send(SetTabWidth, 4);
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes("a\r   \n\x81]", {{6, 8}});
    editor->Send(EmptyUndoBuffer);
    const auto marker = editor->Send(MarkerAdd, 1, 0);
    editor->Send(SetTargetRange, 5, 5);
    editor->Send(SetTargetStartVirtualSpace, 1);
    editor->Send(SetTargetEndVirtualSpace, 1);
    const auto checkMixed = [&] {
        Require(TestEditor::Text(editor) == "a\r\t\x81]\n\x81]" &&
                    *editor->RawNativeBytes() == NativeByteRanges{{3, 5}, {6, 8}},
                "virtual target padding preserves both GBK pairs across the indentation rewrite");
        Require(editor->Send(MarkerLineFromHandle, marker) == 1, "virtual target keeps the blank row's marker");
    };
    Require(editor->ReplaceTargetWithNativeBytes(pair, {{0, 2}}) == 2 && editor->Send(GetTargetStart) == 3 &&
                editor->Send(GetTargetEnd) == 5,
            "the virtual target follows the shortened prefix");
    checkMixed();
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "a\r   \n\x81]" && !editor->Send(CanUndo) &&
                *editor->RawNativeBytes() == NativeByteRanges{{6, 8}} &&
                editor->Send(MarkerLineFromHandle, marker) == 1,
            "Undo restores the indentation, marker and original GBK suffix");
    editor->Send(Redo);
    checkMixed();
    editor->Send(MarkerDeleteHandle, marker);
    editor->Send(SetUseTabs, tabs);
    editor->Send(SetTabWidth, width);
    for (const int spaces : {2, 3}) {
        editor->Send(TargetWholeDocument);
        editor->ReplaceTargetWithNativeBytes("a\n\x81]", {{2, 4}});
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetTargetRange, 1, 1);
        editor->Send(SetTargetStartVirtualSpace, spaces);
        editor->Send(SetTargetEndVirtualSpace, spaces);
        const auto inserted = editor->ReplaceTargetWithNativeBytes(pair, {{0, 2}});
        const auto pos = 1 + spaces;
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "a" + std::string(spaces, ' ') + "\x81]\n\x81]" &&
                        *editor->RawNativeBytes() == NativeByteRanges{{pos, pos + 2}, {pos + 3, pos + 5}} &&
                        editor->Send(PositionAfter, pos) == pos + 2,
                    "only the inserted GBK pair and the original suffix have native byte marks");
        };
        Require(inserted == 2 && editor->Send(GetTargetStart) == pos && editor->Send(GetTargetEnd) == pos + 2,
                "virtual replacement reports the physical GBK target after padding");
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "a\n\x81]" && *editor->RawNativeBytes() == NativeByteRanges{{2, 4}} &&
                    !editor->Send(CanUndo),
                "one Undo removes the virtual padding and native insertion together");
        editor->Send(Redo);
        check();
    }
}
void NativeWordParts(EditorControl* editor) {
    using enum Scintilla::Message;
    // The two GBK trail bytes look like a separator and a lowercase letter.
    const std::string text = "id_\x81_\x81z中fooBar";
    const NativeByteRanges raw{{3, 7}};
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes(text, raw);
    editor->Send(EmptyUndoBuffer);
    for (const bool left : {false, true}) {
        const auto start = left ? 10 : 3;
        const auto end = left ? 3 : 10;
        editor->Send(SetSel, start, start);
        editor->Send(left ? WordPartLeftExtend : WordPartRightExtend);
        TestEditor::RequireSelection(editor, start, end, "word part includes both complete GBK pairs and Unicode");
        editor->Send(Clear);
        Require(TestEditor::Text(editor) == "id_fooBar", "deleting a selected word part leaves both neighbors");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == text && *editor->RawNativeBytes() == raw, "undo restores native word part");
    }
    editor->Send(SetSel, 2, 2);
    editor->Send(WordPartRight);
    TestEditor::RequireSelection(editor, 10, 10, "word part skips the ASCII underscore before native text");
    editor->Send(WordPartRight);
    TestEditor::RequireSelection(editor, 13, 13, "ASCII camel case still separates word parts");
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes("id\x81zfoo", {{2, 4}});
    editor->Send(SetSel, 7, 7);
    editor->Send(WordPartLeft);
    TestEditor::RequireSelection(editor, 4, 4, "ASCII word part excludes a lowercase GBK trail");
    editor->Send(WordPartLeft);
    TestEditor::RequireSelection(editor, 2, 2, "backward word part consumes the entire pair");
}
void NativeInsertionCarets(EditorControl* editor) {
    using enum Scintilla::Message;
    const std::string before = "a\x81]b";
    const NativeByteRanges raw{{1, 3}};
    const auto tabs = editor->Send(GetUseTabs);
    const auto eol = editor->Send(GetEOLMode);
    editor->Send(SetUseTabs, 1);
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    const auto insert = [&](const auto& edit, std::string_view after, int pos) {
        editor->Send(TargetWholeDocument);
        editor->ReplaceTargetWithNativeBytes(before, raw);
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        editor->Send(SetSel, 2, 2);
        edit();
        const auto check = [&] {
            Require(TestEditor::Text(editor) == after && *editor->RawNativeBytes() == raw,
                    "a stream insertion point inside GBK moves past the pair before editing");
            TestEditor::RequireSelection(editor, pos, pos, "insertion leaves a complete character boundary");
        };
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && *editor->RawNativeBytes() == raw && !editor->Send(CanUndo),
                "one Undo restores both bytes of the original GBK character");
        editor->Send(Redo);
        check();
    };
    constexpr auto withX = "a\x81]Xb";
    insert([&] { editor->Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("X")); }, withX, 4);
    insert([&] { editor->Send(ReplaceRectangular, 1, reinterpret_cast<intptr_t>("X")); }, withX, 3);
    editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
    insert([&] { editor->Send(Paste); }, withX, 4);
    insert([&] { editor->Send(Tab); }, "a\x81]\tb", 4);
    insert([&] { editor->Send(NewLine); }, "a\x81]\nb", 4);
    insert(
        [&] {
            wxKeyEvent character(wxEVT_CHAR);
            character.m_keyCode = character.m_uniChar = 'X';
            character.SetEventObject(editor);
            editor->GetEventHandler()->ProcessEvent(character);
        },
        withX, 4);
    editor->Send(SetEOLMode, eol);
    editor->Send(SetUseTabs, tabs);
}
void PartialNativeMovement(EditorControl* editor) {
    using enum Scintilla::Message;
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes("!\x81]!", {{1, 3}});
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    for (const bool left : {false, true}) {
        const int edge = left ? 3 : 1;
        const int target = left ? 1 : 3;
        for (const bool reverse : {false, true}) {
            editor->Send(SetSel, reverse ? 2 : edge, reverse ? edge : 2);
            editor->Send(left ? CharLeft : CharRight);
            TestEditor::RequireSelection(editor, target, target,
                                         "collapsing a partial native selection stops outside the pair");
        }
        for (const auto message : {left ? CharLeftExtend : CharRightExtend, left ? WordLeftExtend : WordRightExtend,
                                   left ? WordPartLeftExtend : WordPartRightExtend}) {
            editor->Send(SetSel, 2, 2);
            editor->Send(message);
            TestEditor::RequireSelection(editor, edge, target,
                                         "extending from a native trail anchors at the opposite character edge");
        }
    }
    const auto extend = [&](Message message, int anchor, int caret) {
        editor->Send(SetSel, 2, 2);
        editor->Send(message);
        TestEditor::RequireSelection(editor, anchor, caret,
                                     "extending to a line, paragraph or document edge includes the native pair");
    };
    for (const auto message : {HomeExtend, VCHomeExtend, HomeDisplayExtend, VCHomeDisplayExtend, HomeWrapExtend,
                               VCHomeWrapExtend, DocumentStartExtend, ParaUpExtend})
        extend(message, 3, 0);
    for (const auto message :
         {LineEndExtend, LineEndDisplayExtend, LineEndWrapExtend, DocumentEndExtend, ParaDownExtend})
        extend(message, 1, 4);
    Require(!editor->Send(GetModify) && !editor->Send(CanUndo), "native boundary movement is observational");
}
void PartialNativeSelections(EditorControl* editor) {
    using enum Scintilla::Message;
    const std::string before = "a\x81]b";
    const NativeByteRanges raw{{1, 3}};
    const auto tabs = editor->Send(GetUseTabs);
    const auto eol = editor->Send(GetEOLMode);
    editor->Send(SetUseTabs, 1);
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    for (const auto command : {Clear, DeleteBack, ReplaceSel, Paste, Tab, NewLine}) {
        for (const int edge : {1, 3}) {
            for (const bool reverse : {false, true}) {
                editor->Send(TargetWholeDocument);
                editor->ReplaceTargetWithNativeBytes(before, raw);
                editor->Send(EmptyUndoBuffer);
                editor->Send(SetSavePoint);
                editor->Send(SetSel, reverse ? edge : 2, reverse ? 2 : edge);
                if (command == Paste) editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
                if (command == ReplaceSel)
                    editor->Send(command, 0, reinterpret_cast<intptr_t>("X"));
                else
                    editor->Send(command);
                const auto after = command == Clear || command == DeleteBack ? "ab"
                                   : command == Tab                          ? "a\tb"
                                   : command == NewLine                      ? "a\nb"
                                                                             : "aXb";
                Require(TestEditor::Text(editor) == after && editor->RawNativeBytes()->empty(),
                        "editing a partial selection cannot leave an isolated GBK byte");
                editor->Send(Undo);
                Require(TestEditor::Text(editor) == before && *editor->RawNativeBytes() == raw &&
                            !editor->Send(CanUndo) && editor->Send(GetAnchor) == (reverse ? edge : 2) &&
                            editor->Send(GetCurrentPos) == (reverse ? 2 : edge),
                        "Undo restores the GBK character and the original directed byte selection");
                editor->Send(Redo);
                Require(TestEditor::Text(editor) == after && editor->RawNativeBytes()->empty(),
                        "Redo replaces the same complete native character");
            }
        }
    }
    editor->Send(SetUseTabs, tabs);
    editor->Send(SetEOLMode, eol);
    constexpr int protectedStyle = 60;
    const auto lexer = editor->Send(GetLexer);
    editor->Send(SetLexer, SCLEX_CONTAINER);
    editor->Send(StyleSetChangeable, protectedStyle, 0);
    editor->Send(TextHeight);
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes(before, raw);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSel, 2, 3);
    editor->Send(StartStyling, 1);
    editor->Send(SetStyling, 1, protectedStyle);
    editor->Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("X"));
    editor->Send(Clear);
    Require(TestEditor::Text(editor) == before && *editor->RawNativeBytes() == raw && !editor->Send(CanUndo) &&
                editor->Send(GetAnchor) == 2 && editor->Send(GetCurrentPos) == 3,
            "an unselected protected lead byte blocks replacement and deletion without moving the selection");
    editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
    editor->Send(Cut);
    Require(EditorClipboard::ReadPlainText(*editor) == "X" && TestEditor::Text(editor) == before &&
                !editor->Send(CanUndo) && editor->Send(GetAnchor) == 2 && editor->Send(GetCurrentPos) == 3,
            "a protected lead byte blocks Cut before the previous clipboard offer is lost");
    editor->Send(StyleSetChangeable, protectedStyle, 1);
    editor->Send(SetLexer, lexer);
}
void PartialNativeCopy(EditorControl* editor) {
    using enum Scintilla::Message;
    const std::string before = "a\x81]b";
    const NativeByteRanges raw{{1, 3}};
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes(before, raw);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSel, 1, 3);
    editor->Send(Copy);
    const auto pair = EditorClipboard::ReadPlainText(*editor);
    Require(pair && !pair->empty(), "copy the entire native character for comparison");
    for (const int edge : {1, 3}) {
        editor->Send(SetSel, 2, edge);
        editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
        editor->Send(edge == 1 ? Copy : CopyAllowLine);
        Require(EditorClipboard::ReadPlainText(*editor) == pair, "Copy includes the complete native character");
        editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
        Require(editor->CopyAdd() && EditorClipboard::ReadPlainText(*editor) == "X\r\n\r\n" + *pair,
                "Copy Add appends the same native character");
        Require(editor->Send(GetAnchor) == 2 && editor->Send(GetCurrentPos) == edge &&
                    editor->SelectionUtf8() == editor->RangeUtf8(std::min(2, edge), std::max(2, edge)),
                "copying keeps the actual byte selection unchanged");
    }
    editor->Send(SetSel, 1, 2);
    editor->Send(AddSelection, 3, 2);
    editor->Send(Copy);
    Require(EditorClipboard::ReadPlainText(*editor) == pair && editor->Send(GetSelections) == 2 &&
                TestEditor::Text(editor) == before && *editor->RawNativeBytes() == raw && !editor->Send(CanUndo),
            "two selected halves copy a single native character without changing the document");
    editor->Send(SetCopySeparator, 0, reinterpret_cast<intptr_t>("|"));
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    editor->Send(SetAdditionalSelectionTyping, 1);
    for (const auto* unit : {"中", "😀"}) {
        const std::string original = std::string("a") + unit + "bc";
        const auto end = static_cast<intptr_t>(original.size()) - 1;
        TestEditor::ResetStream(editor, original.c_str(), 1, 2);
        editor->Send(AddSelection, 2, 2);
        editor->Send(AddSelection, 3, end);
        Require(editor->Send(GetSelections) == 3, "an empty caret separates two selected character fragments");
        const std::string expected = std::string(unit) + "b|";
        editor->Send(Copy);
        Require(EditorClipboard::ReadPlainText(*editor) == expected,
                "an intervening caret keeps its separator without duplicating the expanded character");
        Require(editor->Send(GetSelections) == 3 && editor->Send(GetSelectionNCaret, 1) == 2 &&
                    TestEditor::Text(editor) == original && !editor->Send(CanUndo),
                "copying leaves all three original ranges in place");
        editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
        Require(editor->CopyAdd() && EditorClipboard::ReadPlainText(*editor) == "X\r\n\r\n" + expected,
                "Copy Add uses the merged range and the empty caret's separator");
        editor->Send(Cut);
        Require(EditorClipboard::ReadPlainText(*editor) == expected && TestEditor::Text(editor) == "ac",
                "Cut publishes the selected character once and removes it once");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == original && !editor->Send(CanUndo), "one Undo restores the copied text");
    }
    editor->Send(SetAdditionalSelectionTyping, typing);
    editor->Send(SetCopySeparator, 0, reinterpret_cast<intptr_t>(""));
}
void PartialNativeCut(EditorControl* editor) {
    using enum Scintilla::Message;
    const std::string before = "a\x81]b";
    const NativeByteRanges raw{{1, 3}};
    for (const bool swap : {false, true}) {
        for (const int edge : {1, 3}) {
            editor->Send(TargetWholeDocument);
            editor->ReplaceTargetWithNativeBytes(before, raw);
            editor->Send(EmptyUndoBuffer);
            editor->Send(SetSavePoint);
            // Use the platform's own Unicode conversion for a full selection.
            editor->Send(SetSel, 1, 3);
            editor->Send(Copy);
            const auto pair = EditorClipboard::ReadPlainText(*editor);
            Require(pair && !pair->empty() && *pair != "X", "copy a full native pair as the clipboard reference");
            editor->Send(SetSel, 2, edge);
            editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
            if (swap)
                editor->SwapClipboard();
            else
                editor->Send(edge == 1 ? Cut : CutAllowLine);
            const auto after = swap ? "aXb" : "ab";
            Require(TestEditor::Text(editor) == after && editor->RawNativeBytes()->empty(),
                    "Cut and Swap remove the complete GBK character");
            Require(EditorClipboard::ReadPlainText(*editor) == pair, "Cut and Swap publish the complete GBK character");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before && *editor->RawNativeBytes() == raw && !editor->Send(CanUndo),
                    "one Undo restores both native bytes after Cut or Swap");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == after, "Redo restores the byte-aligned cut or swap");
        }
    }
}
void MultiplePartialNativeSelections(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    const auto paste = editor->Send(GetMultiPaste);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Each));
    const std::string before = "a\x81]b\x81[c";
    const NativeByteRanges raw{{1, 3}, {4, 6}};
    const auto reset = [&] {
        editor->Send(TargetWholeDocument);
        editor->ReplaceTargetWithNativeBytes(before, raw);
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        editor->Send(SetSel, 6, 5);
        editor->Send(AddSelection, 2, 1);
        editor->Send(SetMainSelection, 0);
    };
    for (const auto command : {Clear, DeleteBack, Cut, Paste}) {
        reset();
        if (command == Paste) editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
        editor->Send(command);
        const auto after = command == Paste ? "aXbXc" : "abc";
        Require(TestEditor::Text(editor) == after && editor->RawNativeBytes()->empty(),
                "multi-selection editing consumes both complete native characters");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && *editor->RawNativeBytes() == raw && !editor->Send(CanUndo) &&
                    editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 0 &&
                    editor->Send(GetSelectionNAnchor, 0) == 6 && editor->Send(GetSelectionNCaret, 0) == 5 &&
                    editor->Send(GetSelectionNAnchor, 1) == 1 && editor->Send(GetSelectionNCaret, 1) == 2,
                "Undo preserves original byte ranges, order, direction and primary selection");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == after, "Redo repeats the aligned multi-selection edit");
    }
    reset();
    editor->Send(AddSelection, 2, 3);
    editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
    editor->Send(Paste);
    Require(TestEditor::Text(editor) == "aXbXc" && editor->Send(GetSelections) == 2 && editor->Send(GetCurrentPos) == 2,
            "two halves of one native pair receive only one replacement and retain the main caret");
    reset();
    editor->Send(SetAdditionalSelectionTyping, 0);
    editor->Send(SetSel, 0, 2);
    editor->Send(AddSelection, 3, 2);
    editor->Send(Clear);
    Require(TestEditor::Text(editor) == "ab\x81[c" && *editor->RawNativeBytes() == NativeByteRanges{{2, 4}},
            "expanding the main range must not delete text from a filtered secondary selection");
    editor->Send(SetMultiPaste, paste);
    editor->Send(SetAdditionalSelectionTyping, typing);
    editor->Send(SetMultipleSelection, multiple);
}
void MixedNativeInsertionCarets(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    const auto paste = editor->Send(GetMultiPaste);
    const auto tabs = editor->Send(GetUseTabs);
    const auto eol = editor->Send(GetEOLMode);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Each));
    editor->Send(SetUseTabs, 1);
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    const std::string before = "a\x81]bcd";
    const NativeByteRanges raw{{1, 3}};
    const auto insert = [&](const auto& edit, std::string_view after) {
        editor->Send(TargetWholeDocument);
        editor->ReplaceTargetWithNativeBytes(before, raw);
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSel, 4, 5);
        editor->Send(AddSelection, 2, 2);
        edit();
        Require(TestEditor::Text(editor) == after && *editor->RawNativeBytes() == raw,
                "an empty caret next to a non-empty selection cannot split a native pair");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && *editor->RawNativeBytes() == raw && !editor->Send(CanUndo),
                "Undo restores a mixed stream edit in one step");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == after && *editor->RawNativeBytes() == raw,
                "Redo preserves the mixed selection's native pair");
    };
    editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
    insert([&] { editor->Send(Paste); }, "a\x81]XbXd");
    insert([&] { editor->Send(Tab); }, "a\x81]\tb\td");
    insert([&] { editor->Send(NewLine); }, "a\x81]\nb\nd");
    insert(
        [&] {
            wxKeyEvent character(wxEVT_CHAR);
            character.m_keyCode = character.m_uniChar = 'X';
            character.SetEventObject(editor);
            editor->GetEventHandler()->ProcessEvent(character);
        },
        "a\x81]XbXd");
    editor->Send(SetEOLMode, eol);
    editor->Send(SetUseTabs, tabs);
    editor->Send(SetMultiPaste, paste);
    editor->Send(SetAdditionalSelectionTyping, typing);
    editor->Send(SetMultipleSelection, multiple);
}
void NativeRectanglePaste(EditorControl* editor, const std::string& character) {
    using enum Scintilla::Message;
    // The projected column after an isolated lead on the first row
    // lands inside the multibyte character on the second row.
    const auto lead = character.substr(0, 1);
    const auto width = static_cast<intptr_t>(character.size());
    const auto before = lead + "!\n" + character + "!";
    const NativeByteRanges raw{{0, 1}, {3, 3 + width}};
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes(before, raw);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    editor->Send(SetSel, 1, 1);
    NativeFold::Paint(editor);
    editor->Send(ReplaceRectangular, 3, reinterpret_cast<intptr_t>("X\nY"));
    const auto check = [&] {
        Require(TestEditor::Text(editor) == lead + "X!\n" + character + "Y!" &&
                    *editor->RawNativeBytes() == NativeByteRanges{{0, 1}, {4, 4 + width}},
                "projected rectangle paste inserts after the complete native character");
    };
    check();
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == before && *editor->RawNativeBytes() == raw && !editor->Send(CanUndo),
            "Undo restores native bytes before a rectangle paste");
    editor->Send(Redo);
    check();
}
void NativeMouseBoundaries(EditorControl* editor) {
    using enum Scintilla::Message;
    const std::string text = "x\x81]y\nx\x81]y\nx\x81]y";
    const NativeByteRanges raw{{1, 3}, {6, 8}, {11, 13}};
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes(text, raw);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSel, 0, 0);
    NativeFold::Paint(editor);
    const auto x = editor->Send(PointXFromPosition, 0, 2) + 2;
    const auto y = editor->Send(PointYFromPosition, 0, 2) + editor->Send(TextHeight, 0) / 2;
    Require(editor->Send(PositionFromPoint, x, y) == 3 && editor->Send(PositionFromPointClose, x, y) == 3,
            "context-menu insertion hit tests advance past the GBK pair");
    Require(editor->Send(CharPositionFromPoint, x, y) == 1 && editor->Send(CharPositionFromPointClose, x, y) == 1,
            "character hit tests identify the lead byte under the pointer");
    Require(editor->Send(PositionFromPointClose, x, -1) == -1 && editor->Send(CharPositionFromPointClose, x, -1) == -1,
            "strict hit tests retain the invalid result outside the view");
    Mouse(editor, 2);
    TestEditor::RequireSelection(editor, 3, 3, "click inside a GBK character places the caret after it");
    editor->Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("!"));
    Require(TestEditor::Text(editor) == "x\x81]!y\nx\x81]y\nx\x81]y", "insertion after a click preserves the pair");
    editor->Send(Undo);
    for (const bool backwards : {false, true}) {
        const auto start = backwards ? 13 : 6;
        const auto end = backwards ? 11 : 8;
        editor->Send(SetSel, start, start);
        Mouse(editor, backwards ? 12 : 7, true);
        TestEditor::RequireSelection(editor, start, end, "Shift+click selects the entire GBK character");
        editor->Send(Clear);
        Require(TestEditor::Text(editor) == (backwards ? "x\x81]y\nx\x81]y\nxy" : "x\x81]y\nxy\nx\x81]y"),
                "deleting a mouse selection removes the complete pair");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == text && *editor->RawNativeBytes() == raw, "undo restores clicked text");
    }
}
void NativeMouseWords(EditorControl* editor, const std::string& word) {
    using enum Scintilla::Message;
    const auto row = "!" + word + "!";
    const auto firstEnd = std::ssize(row) - 1;
    const auto secondStart = std::ssize(row) + 2;
    const auto secondEnd = secondStart + std::ssize(word);
    const NativeByteRanges raw{{1, firstEnd}, {secondStart, secondEnd}};
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes(row + "\n" + row, raw);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSel, 0, 0);
    NativeFold::Paint(editor);
    const auto point = [&](intptr_t position) {
        return wxPoint(
            static_cast<int>(editor->Send(PointXFromPosition, 0, position)) + 2,
            static_cast<int>(editor->Send(PointYFromPosition, 0, position) + editor->Send(TextHeight, 0) / 2));
    };
    const auto drag = [&](intptr_t start, intptr_t finish) {
        editor->Send(SetSel, 0, 0);
        NativeSelection::Mouse(editor, wxEVT_LEFT_DOWN, point(start));
        NativeSelection::Mouse(editor, wxEVT_LEFT_UP, point(start));
        NativeSelection::Mouse(editor, wxEVT_LEFT_DCLICK, point(start));
        NativeSelection::Mouse(editor, wxEVT_LEFT_UP, point(finish));
    };
    drag(2, 2);
    TestEditor::RequireSelection(editor, 1, firstEnd, "double clicking an interior byte selects both ideographs");
    editor->Send(Clear);
    Require(TestEditor::Text(editor) == "!!\n" + row, "deleting the word keeps the surrounding punctuation");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == row + "\n" + row && *editor->RawNativeBytes() == raw,
            "Undo restores both native words and their byte ranges");
    drag(secondEnd - 1, firstEnd - 1);
    TestEditor::RequireSelection(editor, secondEnd, 1, "backward word drag includes the complete native word");
    drag(2, secondStart + 1);
    TestEditor::RequireSelection(editor, 1, secondEnd, "forward word drag includes the complete native word");
}
void Gb18030Mouse(EditorControl* editor) {
    using enum Scintilla::Message;
    const std::string row = "x\x94\x39\xfc\x36y";
    const auto text = row + "\n" + row + "\n" + row;
    const NativeByteRanges raw{{1, 5}, {8, 12}, {15, 19}};
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes(text, raw);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSel, 0, 0);
    NativeFold::Paint(editor);
    for (int pos = 2; pos < 5; ++pos) {
        const auto x = editor->Send(PointXFromPosition, 0, pos) + 2;
        const auto y = editor->Send(PointYFromPosition, 0, pos) + editor->Send(TextHeight, 0) / 2;
        Require(editor->Send(PositionFromPoint, x, y) == 5 && editor->Send(PositionFromPointClose, x, y) == 5 &&
                    editor->Send(CharPositionFromPoint, x, y) == 1 &&
                    editor->Send(CharPositionFromPointClose, x, y) == 1,
                "hit tests resolve all three interior GB18030 byte positions to the correct edge");
    }
    Mouse(editor, 2);
    TestEditor::RequireSelection(editor, 5, 5, "click places an empty caret after the four-byte character");
    editor->Send(SetSel, 8, 8);
    Mouse(editor, 10, true);
    TestEditor::RequireSelection(editor, 8, 12, "forward Shift+click selects the entire four-byte character");
    editor->Send(SetSel, 19, 19);
    Mouse(editor, 18, true);
    TestEditor::RequireSelection(editor, 19, 15, "backward Shift+click selects the entire four-byte character");
    editor->Send(Clear);
    Require(TestEditor::Text(editor) == row + "\n" + row + "\nxy", "deleting the clicked character leaves no fragment");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == text && *editor->RawNativeBytes() == raw, "Undo restores the clicked text");
}

void Gb18030Words(EditorControl* editor) {
    using enum Scintilla::Message;
    // U+20000 and U+20001 each contain two ASCII-looking digits.
    const std::string text = "!\x95\x32\x82\x36\x95\x32\x82\x37!";
    const NativeByteRanges raw{{1, 9}};
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes(text, raw);
    editor->Send(EmptyUndoBuffer);
    for (const auto command : {DelWordLeft, DelWordRight, DelWordRightEnd}) {
        editor->Send(GotoPos, command == DelWordLeft ? 9 : 1);
        editor->Send(command);
        Require(TestEditor::Text(editor) == "!!" && editor->RawNativeBytes()->empty() &&
                    editor->Send(GetCurrentPos) == 1,
                "word deletion removes both GB18030 ideographs without touching punctuation");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == text && *editor->RawNativeBytes() == raw, "Undo restores the native word");
    }
    for (const auto command : {WordRight, WordRightEnd, WordPartRight, WordLeft, WordPartLeft}) {
        const bool left = command == WordLeft || command == WordPartLeft;
        editor->Send(GotoPos, left ? 9 : 1);
        editor->Send(command);
        const auto target = left ? 1 : 9;
        TestEditor::RequireSelection(editor, target, target, "word navigation steps over both GB18030 ideographs");
    }
    Require(editor->Send(IsRangeWord, 1, 9) && !editor->Send(IsRangeWord, 1, 5) && !editor->Send(IsRangeWord, 2, 3) &&
                editor->Send(WordStartPosition, 7, true) == 1 && editor->Send(WordEndPosition, 3, true) == 9,
            "word queries distinguish a complete GB18030 word from embedded digits and partial words");
    for (int pos = 1; pos <= 9; ++pos) {
        editor->Send(GotoPos, pos);
        editor->SelectWord();
        TestEditor::RequireSelection(editor, 1, 9, "Select Word includes the entire native word at any byte offset");
    }
    for (const auto command : {DelLineLeft, DelLineRight}) {
        editor->Send(GotoPos, 3);
        editor->Send(command);
        Require(TestEditor::Text(editor) == (command == DelLineLeft ? text.substr(5) : "!"),
                "deleting to a line edge includes all four bytes under the caret");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == text && *editor->RawNativeBytes() == raw,
                "Undo restores the line and native word");
    }
}

void Gb18030Columns(EditorControl* editor) {
    using enum Scintilla::Message;
    const std::string four = "\x94\x39\xfc\x36";
    const std::string pair = "\x81@";
    const auto load = [&](const std::string& text) {
        editor->Send(TargetWholeDocument);
        editor->ReplaceTargetWithNativeBytes(text, {{0, static_cast<intptr_t>(text.size())}});
        editor->Send(EmptyUndoBuffer);
    };
    load(four + pair + "\x81\x30\x81\x30");
    CheckRelativeOffsets(editor, {0, 4, 6, 10}, {0, 2, 4, 6, 10});
    load(four + pair);
    PartialSelectionCounts(editor, 0, 4);
    PartialSelectionCounts(editor, 4, 6);
    editor->Send(SetSel, 5, 3);
    Require(editor->SelectionCharacterCount() == 2 && editor->SelectionByteCount() == 2,
            "fragments of two adjacent native characters count once each");
    Require(editor->Send(PositionAfter, 0) == 4 && editor->Send(PositionBefore, 4) == 0 &&
                editor->Send(FindColumn, 0, 1) == 4 && editor->Send(GetColumn, 6) == 2 &&
                editor->Send(CountCharacters, 0, 6) == 2,
            "GB18030 four-byte and two-byte characters each occupy one column");
    editor->Send(GotoPos, 0);
    editor->Send(CharRightExtend);
    TestEditor::RequireSelection(editor, 0, 4, "Right selects the full four-byte character");
    editor->Send(GotoPos, 4);
    editor->Send(CharLeft);
    TestEditor::RequireSelection(editor, 0, 0, "Left skips both lead/digit pairs");
    for (const auto command : {Clear, DeleteBack}) {
        for (int offset = 0; offset < 4; ++offset) {
            editor->Send(GotoPos, command == Clear ? offset : 4 - offset);
            editor->Send(command);
            Require(TestEditor::Text(editor) == pair && *editor->RawNativeBytes() == NativeByteRanges{{0, 2}},
                    "Delete and Backspace remove exactly one complete GB18030 character");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == four + pair && *editor->RawNativeBytes() == NativeByteRanges{{0, 6}},
                    "Undo restores both GB18030 characters");
        }
    }
    std::string run;
    for (int i = 0; i < 40; ++i)
        run += four;
    for (const bool prefix : {true, false}) {
        load(prefix ? pair + run : run + pair);
        const auto first = prefix ? 2 : 0;
        for (auto pos = first + static_cast<intptr_t>(run.size()); pos > first; pos -= 4)
            Require(editor->Send(PositionBefore, pos) == pos - 4,
                    "reverse traversal respects changed boundaries in a same-length native run");
    }
}

void MixedByteEdges(EditorControl* editor) {
    using enum Scintilla::Message;
    // A binary decode can put an incomplete UTF-8 sequence beside retained
    // ANSI text. The bytes together look like UTF-8 for é.
    bool valid = true;
    for (const bool rawFirst : {false, true}) {
        const NativeByteRanges ranges = rawFirst ? NativeByteRanges{{0, 1}} : NativeByteRanges{{1, 2}};
        for (const auto command : {CharRight, CharLeft, Clear, DeleteBack}) {
            editor->Send(TargetWholeDocument);
            editor->ReplaceTargetWithNativeBytes("é", ranges);
            const bool forward = command == CharRight || command == Clear;
            editor->Send(SetSel, forward ? 0 : 2, forward ? 0 : 2);
            editor->Send(EmptyUndoBuffer);
            const auto after = editor->Send(PositionAfter, 0);
            const auto before = editor->Send(PositionBefore, 2);
            editor->Send(command);
            const auto caret = editor->Send(GetCurrentPos);
            const bool moved = command == CharRight || command == CharLeft;
            const bool correct = moved ? caret == 1 && !editor->Send(CanUndo)
                                       : TestEditor::Text(editor) == (forward ? "\xa9" : "\xc3") &&
                                             *editor->RawNativeBytes() ==
                                                 (forward == rawFirst ? NativeByteRanges{} : NativeByteRanges{{0, 1}});
            if (!correct || after != 1 || before != 1) {
                std::println(stderr, "mixed edge rawFirst={} command={} after={} before={} caret={} length={}",
                             rawFirst, std::to_underlying(command), after, before, caret, editor->Send(GetLength));
                valid = false;
            }
            if (!moved) {
                editor->Send(Undo);
                Require(TestEditor::Text(editor) == "é" && *editor->RawNativeBytes() == ranges,
                        "Undo restores both byte sources");
            }
        }
    }
    Require(valid, "movement and deletion stop between retained ANSI bytes and incomplete UTF-8");
    for (intptr_t marked = 0; marked < 4; ++marked) {
        editor->Send(TargetWholeDocument);
        editor->ReplaceTargetWithNativeBytes("😀", {{marked, marked + 1}});
        CheckRelativeOffsets(editor, {0, 1, 2, 3, 4}, {0, 1, 2, 3, 4});
        for (intptr_t pos = 0; pos <= 4; ++pos) {
            Scintilla::CharacterRangeFull byteColumn{0, pos};
            Require(editor->Send(FindColumnEx, std::to_underlying(Scintilla::ColumnType::Byte),
                                 reinterpret_cast<intptr_t>(&byteColumn)) == pos,
                    "byte columns retain boundaries where the source encoding changes");
            Scintilla::TextToFindFull count{{0, pos}, nullptr, 0, {0, 0}};
            editor->Send(CountCharactersAndColumns, 0, reinterpret_cast<intptr_t>(&count));
            Require(count.chrgText.cpMin == pos && count.chrgText.cpMax == pos && editor->Send(GetColumn, pos) == pos &&
                        editor->Send(FindColumn, 0, pos) == pos,
                    "partial queries keep all bytes of a mixed-encoding sequence separate");
        }
    }
}

void NativeColumns(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const TestFiles::TemporaryRoot directory;
    const auto path = directory.Path() / "columns.txt";
    TestFiles::WriteBytes(path, "seed");
    const EncodingChoice gbk(FileEncoding::Gbk, false, true);
    Require(frame->OpenRestartDocument(TestFiles::Filename(path), gbk, {}, false, 0, 0).status == OpenStatus::Opened,
            "open GBK column fixture");
    editor->Send(SetTabWidth, 4);
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes("\tab\x81]x", {{3, 5}});
    CheckCountBounds(editor);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    const auto check = [&](const char* line, const char* column, intptr_t expected) {
        Require(GoToLocation(*editor, line, column) == GoToResult::Moved, "accept native Go To fields");
        const auto actual = editor->Send(GetCurrentPos);
        if (actual != expected)
            std::println(stderr, "GBK line={} column={} actual={} expected={}", line, column, actual, expected);
        return actual == expected;
    };
    bool passed = check("1", "8", 5);
    Require(editor->Send(PositionAfter, 3) == 5 && editor->Send(PositionBefore, 5) == 3,
            "position queries step over a GBK character with an ASCII trail");
    passed &= check("1", "-5", 5);
    passed &= check("", "5", 3);
    GoToInitialLocation(*editor, {1, 5, std::to_underlying(Scintilla::ColumnType::Byte)});
    passed &= editor->Send(GetCurrentPos) == 3;
    GoToInitialLocation(*editor, {1, 12, 8U << InitialLocation::TabWidthShift});
    passed &= editor->Send(GetCurrentPos) == 5;
    passed &= editor->Send(FindColumn, 0, 7) == 5 && editor->Send(GetColumn, 5, 0) == 7;
    editor->Send(SetSel, 3, 5);
    Status(frame, "Ln 1, Col 8 | Sel 1");
    Require(frame->GetStatusBar()->GetStatusText(StatusField::Character) == "Ch 5 / 5" &&
                frame->GetStatusBar()->GetStatusText(StatusField::Column) == "Col 8 / 8" &&
                frame->GetStatusBar()->GetStatusText(StatusField::Selection) == "Sel 1 / 2",
            "one native pair contributes one character, one column and two selected bytes");
    Require(passed && !editor->Send(GetModify) && !editor->Send(CanUndo),
            "native navigation must respect display, character and byte boundaries without editing");
    editor->Send(DeleteRange, 3, 1);
    Require(check("1", "8", 4), "standalone bracket counts as a column after deleting its lead byte");
    editor->Send(Undo);
    Require(check("1", "8", 5), "Undo restores the original column mapping");
    editor->Send(SetSel, 3, 3);
    editor->SetFocus();
    PressRight(editor, true);
    TestEditor::RequireSelection(editor, 3, 5, "Shift+Right selects the entire GBK character");
    editor->Send(Clear);
    Require(TestEditor::Text(editor) == "\tabx", "deleting a keyboard selection leaves no dangling GBK trail");
    editor->Send(Undo);
    editor->Send(SetSel, 5, 5);
    editor->Send(CharLeftExtend);
    TestEditor::RequireSelection(editor, 5, 3, "Shift+Left selects the entire GBK character in reverse");
    NativeRectangleSteps(editor, 3, 5);
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes("\xe4\xb8\xadZ\r\n中", {{0, 6}});
    CheckRelativeOffsets(editor, {0, 2, 4, 5, 6, 9}, {0, 2, 4, 5, 6, 9});
    Require(editor->Send(PositionAfter, 0) == 2 && editor->Send(PositionBefore, 4) == 2 &&
                editor->Send(PositionAfter, 2) == 4 && editor->Send(PositionBefore, 2) == 0,
            "adjacent GBK pairs stay distinct when their first three bytes form valid UTF-8");
    Require(editor->Send(PositionAfter, 4) == 6 && editor->Send(PositionBefore, 6) == 4 &&
                editor->Send(PositionAfter, 6) == 9 && editor->Send(PositionBefore, 9) == 6,
            "position queries preserve CRLF and unmarked Unicode alongside native pairs");
    editor->Send(SetSel, 0, 0);
    editor->Send(CharRight);
    TestEditor::RequireSelection(editor, 2, 2, "Right steps to the boundary between adjacent native pairs");
    editor->Send(CharLeft);
    TestEditor::RequireSelection(editor, 0, 0, "Left returns to the first pair");
    NativeRectangleSteps(editor, 0, 2);
    NativeRectangleSteps(editor, 2, 4);
    editor->Send(SetSel, 0, 0);
    const auto multiple = editor->Send(GetMultipleSelection);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(AddSelection, 6, 6);
    editor->Send(CharRightExtend);
    Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNCaret, 0) == 2 &&
                editor->Send(GetSelectionNCaret, 1) == 9,
            "each caret extends by one character in mixed native and Unicode text");
    editor->Send(CharLeft);
    Require(editor->Send(GetSelectionNCaret, 0) == 0 && editor->Send(GetSelectionNCaret, 1) == 6,
            "unshifted Left collapses the two ranges to their starts");
    editor->Send(SetMultipleSelection, multiple);
    NativeVirtualTarget(editor);
    NativeWordParts(editor);
    NativeInsertionCarets(editor);
    PartialNativeMovement(editor);
    PartialNativeSelections(editor);
    PartialNativeCopy(editor);
    PartialNativeCut(editor);
    MultiplePartialNativeSelections(editor);
    MixedNativeInsertionCarets(editor);
    NativeRectanglePaste(editor, "\x81]");
    NativeMouseBoundaries(editor);
    NativeMouseWords(editor, "\x81]\x81[");
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes("!  \x81]\x81[  !", {{3, 7}});
    editor->Send(SetSel, 3, 3);
    editor->Send(WordRightExtend);
    TestEditor::RequireSelection(editor, 3, 9, "word right extends over both native characters and trailing spaces");
    editor->Send(WordLeft);
    TestEditor::RequireSelection(editor, 3, 3, "word left skips spaces before the complete GBK word");
    editor->Send(SetSel, 1, 1);
    editor->Send(WordRightEnd);
    TestEditor::RequireSelection(editor, 7, 7, "word end skips leading spaces and stops before trailing spaces");
    editor->Send(WordLeftEndExtend);
    TestEditor::RequireSelection(editor, 7, 1, "previous word end preserves a reversed native selection");
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes("!\x81]!", {{1, 3}});
    editor->Send(SetSel, 1, 1);
    editor->Send(WordRightExtend);
    TestEditor::RequireSelection(editor, 1, 3, "a native word does not absorb neighboring punctuation");
    editor->Send(SetSel, 3, 3);
    editor->Send(WordLeftExtend);
    TestEditor::RequireSelection(editor, 3, 1, "backward word selection excludes punctuation before the native pair");
    for (const auto position : {1, 2, 3}) {
        editor->Send(SetSel, position, position);
        editor->SelectWord();
        TestEditor::RequireSelection(editor, 1, 3, "Select Word isolates a native pair between punctuation marks");
    }
    Require(editor->Send(WordStartPosition, 3, true) == 1 && editor->Send(WordEndPosition, 1, true) == 3 &&
                editor->Send(WordEndPosition, 0, false) == 1 && editor->Send(WordStartPosition, 4, false) == 3,
            "word and punctuation queries respect native character classes in both directions");
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes("!\x81]!\n\x81]\x81[\n!\x81]!", {{1, 3}, {5, 9}, {11, 13}});
    editor->Send(SetSel, 1, 3);
    auto& marks = editor->Occurrences();
    const auto options = marks.Options();
    marks.SetOptions(MarkOccurrenceOption_Enabled | MarkOccurrenceOption_WholeWord);
    const auto matches = marks.MatchCount();
    marks.SetOptions(options);
    Require(editor->Send(IsRangeWord, 1, 3) && !editor->Send(IsRangeWord, 5, 7) && !editor->Send(IsRangeWord, 1, 2) &&
                editor->Send(IsRangeWord, 5, 9),
            "whole-word checks reject partial pairs and prefixes of native words");
    Require(matches == 2, "whole-word marking finds both standalone native pairs and excludes the longer word");
    editor->Send(SetSavePoint);

    const EncodingChoice western(FileEncoding::Windows1252, false, true);
    Require(frame->OpenRestartDocument(TestFiles::Filename(path), western, {}, false, 0, 0).status ==
                OpenStatus::Opened,
            "open single-byte column fixture");
    MixedByteEdges(editor);
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes("é", {{0, 2}});
    CheckRelativeOffsets(editor, {0, 1, 2}, {0, 1, 2});
    Require(editor->Send(PositionAfter, 0) == 1 && editor->Send(PositionBefore, 2) == 1,
            "CP1252 position queries count individual marked bytes");
    editor->Send(SetSel, 0, 0);
    PressRight(editor);
    TestEditor::RequireSelection(editor, 1, 1, "Right advances one marked CP1252 byte");
    editor->Send(SetSel, 2, 2);
    editor->Send(CharLeft);
    TestEditor::RequireSelection(editor, 1, 1, "Left advances one marked CP1252 byte");
    NativeRectangleSteps(editor, 0, 1);
    NativeRectangleSteps(editor, 1, 2);
    Require(check("1", "2", 1) && check("", "2", 1), "marked CP1252 bytes remain separate even when valid UTF-8");
    editor->Send(SetSel, 0, 2);
    Status(frame, "Ln 1, Col 3 | Sel 2");
    editor->Send(SetSavePoint);
    const EncodingChoice gb18030(FileEncoding::Gb18030, false, true);
    Require(frame->OpenRestartDocument(TestFiles::Filename(path), gb18030, {}, false, 0, 0).status ==
                OpenStatus::Opened,
            "open GB18030 column fixture");
    Gb18030Columns(editor);
    Gb18030Words(editor);
    Gb18030Mouse(editor);
    NativeMouseWords(editor, "\x95\x32\x82\x36\x95\x32\x82\x37");
    NativeRectanglePaste(editor, "\x94\x39\xfc\x36");
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes("[\x94\x39\xfc\x36\x81]x]", {{1, 7}});
    Require(editor->Send(BraceMatch, 0, -1) == 8 && editor->Send(BraceMatch, 8, -1) == 0 &&
                editor->Send(BraceMatch, 6, -1) == -1,
            "brace matching skips an ASCII-looking trail after a four-byte GB18030 character");
}
void PressRight(EditorControl* editor, bool shift) {
#ifdef __WXMSW__
    BYTE previous[256];
    Require(GetKeyboardState(previous), "read owned thread keyboard state");
    BYTE state[256];
    std::copy(std::begin(previous), std::end(previous), std::begin(state));
    state[VK_SHIFT] = shift ? 0x80 : 0;
    state[VK_CONTROL] = 0;
    Require(SetKeyboardState(state), "set owned thread navigation modifiers");
    SendMessageW(static_cast<HWND>(editor->GetHandle()), WM_KEYDOWN, VK_RIGHT, 0);
    SetKeyboardState(previous);
#elif defined(__WXGTK__)
    auto* widget = editor->GetConnectWidget();
    auto* event = gdk_event_new(GDK_KEY_PRESS);
    event->key.window = static_cast<GdkWindow*>(g_object_ref(editor->GTKGetDrawingWindow()));
    event->key.send_event = TRUE;
    event->key.keyval = GDK_KEY_Right;
    event->key.state = shift ? GDK_SHIFT_MASK : 0U;
    gtk_widget_event(widget, event);
    gdk_event_free(event);
#endif
    wxYield();
}
void Mouse(EditorControl* editor, intptr_t position, bool shift) {
    const int x = static_cast<int>(editor->Send(Message::PointXFromPosition, 0, position)) + 2;
    const int y = static_cast<int>(editor->Send(Message::PointYFromPosition, 0, position) +
                                   editor->Send(Message::TextHeight, 0) / 2);
#ifdef __WXMSW__
    const auto handle = static_cast<HWND>(editor->GetHandle());
    const auto modifiers = shift ? MK_SHIFT : 0;
    SendMessageW(handle, WM_LBUTTONDOWN, MK_LBUTTON | modifiers, MAKELPARAM(x, y));
    SendMessageW(handle, WM_LBUTTONUP, modifiers, MAKELPARAM(x, y));
#elif defined(__WXGTK__)
    auto* widget = editor->GetConnectWidget();
    for (const auto type : {GDK_BUTTON_PRESS, GDK_BUTTON_RELEASE}) {
        auto* event = gdk_event_new(type);
        event->button.window = static_cast<GdkWindow*>(g_object_ref(editor->GTKGetDrawingWindow()));
        event->button.send_event = TRUE;
        event->button.time = GDK_CURRENT_TIME;
        event->button.x = x;
        event->button.y = y;
        event->button.button = 1;
        // GDK accepts combined modifier and button flags.
        // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
        event->button.state = static_cast<GdkModifierType>((shift ? GDK_SHIFT_MASK : 0) |
                                                           (type == GDK_BUTTON_RELEASE ? GDK_BUTTON1_MASK : 0));
        gdk_event_set_device(event, gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(widget))));
        gtk_widget_event(widget, event);
        gdk_event_free(event);
    }
#endif
    wxYield();
}
// Let wxWidgets create and own the stderr target so native errors never hang in a modal wxLogGui dialog.
class PositionStatusAppTraits final : public wxGUIAppTraits {
public:
    wxLog* CreateLogTarget() override { return std::make_unique<wxLogStderr>().release(); }
};
class PositionStatusApp final : public wxApp {
public:
    wxAppTraits* CreateTraits() override { return std::make_unique<PositionStatusAppTraits>().release(); }
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        settings_->values = OriginalSettings{};
        settings_->values.fileWatching.mode = FileWatchingMode::None;
        settings_->values.selectOption = 11; // Status actions submit their own query rather than reading the clipboard.
        settings_->values.wordWrap = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        CallAfter([this, frame] {
            try {
                auto* editor = frame->Editor();
                {
#ifdef __WXGTK__
                    const PendingNativeActivity activity(editor);
#endif
                    Status(frame, "Ln 1, Col 1");
                }
                RelativePositions(editor);
                PartialCaretStatus(frame);
                editor->Send(Message::SetText, 0,
                             reinterpret_cast<intptr_t>("one\r\n\t\x{E4}\x{B8}\x{AD}\x{F0}\x{9F}\x{98}\x{80}"));
                editor->Send(Message::SetTabWidth, 4);
                editor->Send(Message::GotoPos, 13);
                Status(frame, "Ln 2, Col 7");
                editor->Send(Message::GotoPos, 6);
                Status(frame, "Ln 2, Col 5");
                TabDialog::File(frame, 8, 4, false);
                Status(frame, "Ln 2, Col 9");
                TabDialog::File(frame, 4, 4, false);
                Status(frame, "Ln 2, Col 5");
                Require(StatusMetadata(frame).Contains("UTF-8"), "metadata must remain visible");
                Pass("PASS: live logical line and core column use tab stops and Unicode characters");
                const std::string selected = "\x{E4}\x{B8}\x{AD}\x{E6}\x{96}\x{87}\x{F0}\x{9F}\x{98}\x{80}"
                                             "e\x{CC}\x{81}\t\r\n";
                editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(selected.c_str()));
                editor->Send(Message::SetSel, 0, static_cast<intptr_t>(selected.size()));
                Status(frame, "Ln 2, Col 1 | Sel 8");
                editor->Send(Message::SetSel, selected.size(), 0);
                Status(frame, "Ln 1, Col 1 | Sel 8");
                editor->Send(Message::SetTargetStart, 0);
                editor->Send(Message::SetTargetEnd, 3);
                editor->Send(Message::ReplaceTarget, 3, reinterpret_cast<intptr_t>("abc"));
                editor->Send(Message::SetSel, 0, static_cast<intptr_t>(selected.size()));
                Status(frame, "Ln 2, Col 1 | Sel 10");
                editor->Send(Message::GotoPos, 0);
                Status(frame, "Ln 1, Col 1");
                Pass("PASS: selection counts Unicode scalars, CR and LF separately and refreshes changed contents");
                editor->Send(Message::SetText, 0,
                             reinterpret_cast<intptr_t>("one\n\x{E4}\x{B8}\x{AD}\x{E6}\x{96}\x{87}"));
                editor->Send(Message::GotoPos, 0);
                NativeSearch::Command(frame, wxID_FIND);
                auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame), wxTextCtrl);
                Require(query, "Find must expose its native query input");
                query->SetValue(wxString::FromUTF8("\x{E4}\x{B8}\x{AD}\x{E6}\x{96}\x{87}"));
                NativeSearch::Click(query->GetParent(), wxID_FORWARD);
                NativeSearch::Selection(editor, 4, 10, "native Find must select the expected UTF-8 byte range");
                Status(frame, "Ln 2, Col 3 | Sel 2");
                Require(StatusMetadata(frame).Contains("UTF-8") &&
                            frame->GetStatusBar()->GetFieldsCount() == StatusField::Count &&
                            frame->GetStatusBar()->GetStatusText(StatusField::Feedback) == "Match found",
                        "Find must preserve document metadata alongside position and its result");
                query->GetParent()->Hide();
                Pass("PASS: Find updates selection status while retaining encoding, language and search result");
                frame->SetSize(frame->FromDIP(wxSize(500, 400)));
                const std::string longLine(500, 'x');
                editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(longLine.c_str()));
                editor->Send(Message::SetSel, 0, 500);
                TestSyntax::SelectScheme(frame, "Python", NativeSearch::Command);
                Status(frame, "Ln 1, Col 501 | Sel 500");
#ifdef __WXGTK__
                for (int field = 0; field < StatusField::Count; ++field) {
                    auto* bar = frame->GetStatusBar();
                    wxRect bounds;
                    Require(bar->GetFieldRect(field, bounds) && bounds.width >= 0 && bounds.height >= 0,
                            "narrow status fields must supply valid GTK repaint rectangles");
                    if (bar->GetStatusWidth(field) == 0)
                        Require(bounds.width == 0, "hidden status fields have no clickable or painted width");
                }
                Require(frame->GetStatusBar()->GetStatusText(StatusField::Scheme).Contains("Python"),
                        "narrow layouts retain the current scheme caption");
#endif
                for (int field : {StatusField::Line, StatusField::Column}) {
                    auto* status = frame->GetStatusBar();
                    wxRect rectangle;
                    Require(status->GetFieldRect(field, rectangle), "status field must have a native rectangle");
                    Require(rectangle.width >= status->GetTextExtent(status->GetStatusText(field)).x,
                            "metadata and position fields must fit their native font after window resizing");
                }
                Pass("PASS: resized status fields fit metadata and position at native font metrics");
                auto* status = frame->GetStatusBar();
                const auto originalFont = status->GetFont();
                const int originalWidth = status->GetStatusWidth(StatusField::Line);
                status->SetFont(originalFont.Scaled(1.5));
                editor->Send(Message::GotoPos, 0);
                Status(frame, "Ln 1, Col 1");
                Require(status->GetStatusWidth(StatusField::Line) > originalWidth &&
                            status->GetStatusWidth(StatusField::Line) >=
                                status->GetTextExtent(status->GetStatusText(StatusField::Line)).x,
                        "an unchanged line caption is remeasured when the native status font changes");
                status->SetFont(originalFont);
                editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("abc\nsecond\nlast"));
                editor->Send(Message::GotoPos, 0);
                editor->SetFocus();
                NativeFold::Paint(editor);
                PressRight(editor);
                Status(frame, "Ln 1, Col 2");
                PressRight(editor, true);
                Status(frame, "Ln 1, Col 3 | Sel 1");
                Mouse(editor, 5);
                Status(frame, "Ln 2, Col 2");
                Mouse(editor, 9, true);
                Status(frame, "Ln 2, Col 6 | Sel 4");
                Pass("PASS: native Right, Shift+Right, mouse and Shift+click update live status");
                std::exception_ptr dialogFailure;
                wxTimer modalResponse;
                modalResponse.Bind(wxEVT_TIMER, [frame, &dialogFailure, &modalResponse](wxTimerEvent&) {
                    auto* dialog = wxDynamicCast(wxWindow::FindWindowByName("Go to line", frame), wxDialog);
                    if (!dialog || !dialog->IsShown() || !dialog->IsModal()) return;
                    modalResponse.Stop();
                    try {
                        Require(dialog && dialog->IsModal(), "Go To Line must open its native dialog");
                        auto* input =
                            wxDynamicCast(wxWindow::FindWindowByName("Go to line number", dialog), wxTextCtrl);
                        Require(input, "Go To Line input must exist");
                        input->SetValue("3");
                        NativeSearch::Click(dialog, wxID_OK);
                    } catch (...) {
                        dialogFailure = std::current_exception();
                        if (dialog && dialog->IsModal()) dialog->EndModal(wxID_CANCEL);
                    }
                });
                modalResponse.Start(10);
                NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Search", "Goto Line..."));
                if (dialogFailure) std::rethrow_exception(dialogFailure);
                Status(frame, "Ln 3, Col 1");
                editor->Send(Message::EmptyUndoBuffer);
                editor->Send(Message::SetSavePoint);
                // User typing records selection history; programmatic AddText does not.
                wxKeyEvent character(wxEVT_CHAR);
                character.m_keyCode = '!';
                character.m_uniChar = '!';
                character.SetEventObject(editor);
                editor->GetEventHandler()->ProcessEvent(character);
                Status(frame, "Ln 3, Col 2");
                NativeSearch::Command(frame, wxID_UNDO);
                Status(frame, "Ln 3, Col 1");
                NativeSearch::Command(frame, wxID_REDO);
                Status(frame, "Ln 3, Col 2");
                NativeSearch::Command(frame, wxID_UNDO);
                Pass("PASS: Go To Line, edits and native Undo/Redo retain current position status");
                editor->Send(Message::SetSel, 9, 5);
                Status(frame, "Ln 2, Col 2 | Sel 4");
                Require(frame->Open(std::nullopt).status == OpenStatus::Cancelled, "cancelled Open remains cancelled");
                Status(frame, "Ln 2, Col 2 | Sel 4");
                Require(frame->Open("/wxnotepad-missing-directory/absent.txt").status == OpenStatus::Failed,
                        "missing source must fail before replacing the editor");
                Status(frame, "Ln 2, Col 2 | Sel 4");
                Require(frame->SaveAs(std::nullopt).status == SaveStatus::Cancelled,
                        "cancelled Save As remains cancelled");
                Status(frame, "Ln 2, Col 2 | Sel 4");
                const auto source = wxFileName::CreateTempFileName("wxnotepad-position-");
                {
                    wxFFile file(source, "wb");
                    Require(file.IsOpened() && file.Write("\x{EF}\x{BB}\x{BF}"
                                                          "new\r\ntext",
                                                          12) == 12,
                            "write UTF-8 BOM fixture");
                }
                const auto opened = frame->Open(source);
                wxRemoveFile(source);
                Require(opened.status == OpenStatus::Opened, "valid Open must replace the document");
                Status(frame, "Ln 1, Col 1");
                Require(StatusMetadata(frame).Contains("UTF-8 (BOM)"), "Open retains encoding/BOM metadata");
                Require(frame->NewDocument(), "clean New must succeed");
                Status(frame, "Ln 1, Col 1");
                Pass("PASS: cancelled/failed operations preserve real status; successful Open/New reset it");
                const std::string wrapped = std::string(500, 'x') + "\nlast";
                editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(wrapped.c_str()));
                NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("View", "Word Wrap"));
                editor->Send(Message::GotoPos, 400);
                Status(frame, "Ln 1, Col 401");
                Require(editor->Send(Message::WrapCount, 0) > 1, "fixture must span soft-wrapped display rows");
                NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("View", "Word Wrap"));
                const std::string folded = "void outer() {\n  call();\n}\nvoid other() {\n  untouched();\n}\n";
                editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(folded.c_str()));
                TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
                NativeFold::Paint(editor);
                editor->Send(Message::GotoPos, 0);
                NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("View", "All Levels"));
                editor->Send(Message::EmptyUndoBuffer);
                editor->Send(Message::SetSavePoint);
                editor->Send(Message::AppendText, 1, reinterpret_cast<intptr_t>("!"));
                editor->Send(Message::Undo);
                editor->Send(Message::SetSel, 3, 1);
                const auto revision = editor->DocumentRevision();
                const auto top = editor->Send(Message::GetFirstVisibleLine);
                const auto horizontal = editor->Send(Message::GetXOffset);
                for (int attempt = 0; attempt < 4; ++attempt)
                    Status(frame, "Ln 1, Col 2 | Sel 2");
                Require(NativeSearch::Text(editor) == folded && editor->DocumentRevision() == revision &&
                            editor->Send(Message::GetAnchor) == 3 && editor->Send(Message::GetCurrentPos) == 1 &&
                            editor->Send(Message::GetFirstVisibleLine) == top &&
                            editor->Send(Message::GetXOffset) == horizontal &&
                            !editor->Send(Message::GetFoldExpanded, 0) && !editor->Send(Message::GetFoldExpanded, 3) &&
                            !editor->Send(Message::GetLineVisible, 1) && !editor->Send(Message::GetLineVisible, 4) &&
                            !editor->Send(Message::GetModify) && !editor->Send(Message::CanUndo) &&
                            editor->Send(Message::CanRedo),
                        "status refresh must preserve bytes, selection, viewport, folds and history/save point");
                editor->Send(Message::Redo);
                Require(NativeSearch::Text(editor) == folded + "!",
                        "observing status leaves the real redo action intact");
                editor->Send(Message::Undo);
                Require(!editor->Send(Message::GetModify), "observing status leaves the original save point intact");
                Pass("PASS: wrapped lines remain logical; collapsed-text status refresh is observational");
                const std::string batch = std::string(100, 'p') + "\x{E4}\x{B8}\x{AD}\x{E4}\x{B8}\x{AD}";
                editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(batch.c_str()));
                editor->Send(Message::SetSel, 100, 106);
                Status(frame, "Ln 1, Col 103 | Sel 2");
                editor->Send(Message::InsertText, 0, reinterpret_cast<intptr_t>("xxxxxxxxxxxxxxxxxxxx"));
                editor->Send(Message::SetTargetStart, 123);
                editor->Send(Message::SetTargetEnd, 126);
                editor->Send(Message::ReplaceTarget, 3, reinterpret_cast<intptr_t>("abc"));
                editor->Send(Message::SetTargetStart, 0);
                editor->Send(Message::SetTargetEnd, 20);
                editor->Send(Message::ReplaceTarget, 0, reinterpret_cast<intptr_t>(""));
                editor->Send(Message::SetSel, 100, 106);
                Status(frame, "Ln 1, Col 105 | Sel 4");
                Pass("PASS: batched edits moving a selection and returning its endpoints refresh selected contents");
                NativeColumns(frame);
                Pass("PASS: native column, movement, mouse and multi-selection checks");
                editor->Send(Message::SetSavePoint);
                SplitNativeCharacters(frame, FileEncoding::Gbk, "\x81]");
                SplitNativeCharacters(frame, FileEncoding::Gb18030, "\x94\x39\xfc\x36");
                Pass("PASS: measured native character splitting checks");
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
    int OnExit() override {
        // Drain any background-thread logs into wxLogStderr before wxAppBase::CleanUp
        // destroys the active target and clears wxTheApp (which otherwise falls back to
        // wxMessageOutputBest and a blocking Win32 MessageBox during DoCommonPostCleanup).
        wxLog::FlushActive();
        wxApp::OnExit();
        return result_;
    }

private:
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(PositionStatusApp);
