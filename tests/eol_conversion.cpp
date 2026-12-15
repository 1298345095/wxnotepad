#include "syntax_menu_helpers.h"
#include "app/window_request.h"
#include "diagnostics/print.h"
#include "status_helpers.h"
#include <print>
#include "native_search_helpers.h"
#include "protected_style.h"
#include <array>
#include "native_fold_helpers.h"
#include "native_key_helpers.h"
#include "file_helpers.h"
#include <wx/statusbr.h>
#include <filesystem>
#include <fstream>
#include "settings/settings_store.h"
#include <memory>
#include <tuple>
#include <utility>

namespace {
using Scintilla::Message;
using TestFiles::Bytes;
using TestFiles::Filename;
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
wxString EolLabel(const char* mode) {
    return wxString(mode) == "CRLF" ? "Windows (CR+LF)"
           : wxString(mode) == "LF" ? "Unix/macOS (LF)"
                                    : "Classic Mac OS (CR)";
}
void Convert(EditorFrame* frame, const char* mode) {
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("File", EolLabel(mode)));
}
void Load(EditorControl* editor, const char* text) {
    using enum Scintilla::Message;
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(text));
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
}
void Enter(EditorControl* editor) {
#ifdef __WXMSW__
    SendMessageW(static_cast<HWND>(editor->GetHandle()), WM_KEYDOWN, VK_RETURN, 0);
#elif defined(__WXGTK__)
    auto* event = gdk_event_new(GDK_KEY_PRESS);
    event->key.window = static_cast<GdkWindow*>(g_object_ref(editor->GTKGetDrawingWindow()));
    event->key.send_event = TRUE;
    event->key.keyval = GDK_KEY_Return;
    event->key.hardware_keycode = 36;
    gtk_widget_event(editor->GetConnectWidget(), event);
    gdk_event_free(event);
#endif
    wxYield();
}
void ReadOnlyConversions(EditorFrame* frame) {
    using enum Scintilla::Message;
    using enum Scintilla::EndOfLine;
    auto* editor = frame->Editor();
    for (const auto mode : {Cr, Lf}) {
        const char* source = mode == Cr ? "one\ntwo" : "one\rtwo";
        Load(editor, source);
        editor->Send(SetEOLMode, std::to_underlying(CrLf));
        editor->Send(SetSel, 0, 2);
        editor->Send(AddSelection, 7, 5);
        editor->Send(SetReadOnly, 1);
        if (mode == Cr) {
            Convert(frame, "CR");
        } else {
            WindowRequest request;
            request.eol = mode;
            frame->ApplyStartupFormat(request);
        }
        Require(editor->Send(GetReadOnly) && editor->Send(GetSelections) == 2 && !editor->Send(CanUndo) &&
                    NativeSearch::Text(editor) == source && editor->Send(GetEOLMode) == std::to_underlying(mode),
                "protected CR/LF conversion changes only the preferred insertion mode");
        editor->Send(SetReadOnly, 0);
    }
}

void ProtectedEndings(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestEditor::ProtectedStyle style(editor);
    for (const auto& [source, locked, mode, expected] : std::array{
             std::tuple{"A\r\nB\r\nC\rD", 1, "LF", "A\r\nB\nC\nD"},
             std::tuple{"A\r\nB\r\nC\nD", 2, "CR", "A\r\nB\rC\rD"},
             std::tuple{"A\nB\rC\nD", 3, "CRLF", "A\r\nB\rC\r\nD"},
             std::tuple{"A\r\rB\rC", 1, "LF", "A\r\rB\nC"},
             std::tuple{"A\n\nB\nC", 2, "CR", "A\n\nB\rC"},
         }) {
        Load(editor, source);
        style.Protect(locked);
        const auto lines = editor->Send(GetLineCount);
        Convert(frame, mode);
        Require(NativeSearch::Text(editor) == expected && editor->Send(GetLineCount) == lines,
                "conversion skips protected separators without merging adjacent empty rows");
        editor->Send(Undo);
        Require(NativeSearch::Text(editor) == source && !editor->Send(CanUndo),
                "one Undo restores all converted editable separators");
        editor->Send(Redo);
        Require(NativeSearch::Text(editor) == expected, "Redo preserves protected separators");
    }
}

void ColumnConversions(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    for (const bool reverse : {false, true}) {
        for (const bool expand : {false, true}) {
            Load(editor, expand ? "aX1\nbX2\ncX3" : "aX1\r\nbX2\r\ncX3");
            const int bottom = expand ? 10 : 12;
            editor->Send(SetRectangularSelectionAnchor, reverse ? bottom : 1);
            editor->Send(SetRectangularSelectionCaret, reverse ? 1 : bottom);
            editor->Send(Clear);
            const auto check = [&](bool wide) {
                const int last = wide ? 9 : 7;
                Require(NativeSearch::Text(editor) == (wide ? "a1\r\nb2\r\nc3" : "a1\nb2\nc3") &&
                            editor->Send(GetSelections) == 3 && editor->Send(GetSelectionEmpty) &&
                            editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Thin),
                        "line ending conversion retains three column carets");
                Require(editor->Send(GetRectangularSelectionAnchor) == (reverse ? last : 1) &&
                            editor->Send(GetRectangularSelectionCaret) == (reverse ? 1 : last) &&
                            editor->Send(GetSelectionNCaret, 1) == (wide ? 5 : 4),
                        "column endpoints follow their original rows across EOL conversion");
            };
            check(!expand);
            Convert(frame, expand ? "CRLF" : "LF");
            check(expand);
            editor->Send(Undo);
            check(!expand);
            editor->Send(Redo);
            check(expand);
        }
    }
}
void ShortRows(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    for (const int width : {0, 1}) {
        for (const auto* mode : {"CR", "CRLF"}) {
            Load(editor, "    \n \n    ");
            editor->Send(SetRectangularSelectionAnchor, 2);
            editor->Send(SetRectangularSelectionCaret, 9 + width);
            const auto check = [&](int middleEnd) {
                Require(editor->Send(GetSelections) == 3 && editor->Send(GetSelectionNAnchor, 1) == middleEnd &&
                            editor->Send(GetSelectionNCaret, 1) == middleEnd &&
                            editor->Send(GetSelectionNAnchorVirtualSpace, 1) == 1 &&
                            editor->Send(GetSelectionNCaretVirtualSpace, 1) == 1 + width,
                        "a short middle row keeps its virtual columns when converting line endings");
            };
            check(6);
            Convert(frame, mode);
            const int end = wxString(mode) == "CR" ? 6 : 7;
            check(end);
            editor->Send(Undo);
            check(6);
            editor->Send(Redo);
            check(end);
        }
    }
}
void EmptyLineConversions(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    for (const char* source : {"a\r\rb", "a\r"}) {
        Load(editor, source);
        editor->Send(SetSel, 2, 2);
        editor->SelectLines();
        const auto check = [&](int position) {
            Require(editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Lines) &&
                        editor->Send(GetAnchor) == position && editor->Send(GetCurrentPos) == position,
                    "the selected empty line must not move onto the preceding text");
        };
        check(2);
        Convert(frame, "CRLF");
        check(3);
        editor->Send(Undo);
        check(2);
        editor->Send(Redo);
        check(3);
        editor->Send(Clear);
        Require(NativeSearch::Text(editor) == (source[2] ? "a\r\nb" : "a\r\n"),
                "deleting the converted empty line preserves adjacent text");
    }
    for (const bool backwards : {false, true}) {
        Load(editor, "a\rb\r");
        editor->Send(SetSel, backwards ? 4 : 2, backwards ? 2 : 4);
        editor->SelectLines();
        Convert(frame, "CRLF");
        Require(editor->Send(GetAnchor) == (backwards ? 6 : 3) && editor->Send(GetCurrentPos) == (backwards ? 3 : 6),
                "a whole-line selection still includes the empty last row in both directions");
    }
}
void ConversionAfterSearchError(EditorControl* editor) {
    using enum Scintilla::Message;
    using enum Scintilla::EndOfLine;
    constexpr auto warning = std::to_underlying(Scintilla::Status::RegEx);
    for (const auto& [mode, after] : {std::pair{Cr, "a\r\rb"}, std::pair{CrLf, "a\r\n\r\nb"}}) {
        Load(editor, "a\n\nb");
        editor->Send(SetSel, 1, 2);
        editor->Send(SetStatus, warning);
        editor->Send(ConvertEOLs, std::to_underlying(mode));
        Require(editor->Send(GetStatus) == warning, "successful conversion leaves the prior regex warning available");
        editor->Send(SetStatus, std::to_underlying(Scintilla::Status::Ok));
        const auto check = [&] {
            Require(NativeSearch::Text(editor) == after && editor->Send(GetAnchor) == 1 &&
                        editor->Send(GetCurrentPos) == editor->Send(PositionFromLine, 1),
                    "a previous search warning cannot collapse the selected line ending");
        };
        check();
        editor->Send(Undo);
        Require(NativeSearch::Text(editor) == "a\n\nb" && editor->Send(GetAnchor) == 1 &&
                    editor->Send(GetCurrentPos) == 2 && !editor->Send(CanUndo),
                "one Undo restores the original selected LF");
        editor->Send(Redo);
        check();
    }
}
void BookmarkRows(EditorControl* editor) {
    using enum Scintilla::Message;
    using enum Scintilla::EndOfLine;
    for (const auto& [mode, separator] : {std::pair{Cr, "\r"}, std::pair{Lf, "\n"}, std::pair{CrLf, "\r\n"}}) {
        for (const std::string source :
             {"a\n\nb", "a\n\rb", "a\n\r\nb", "a\r\rb", "a\r\r\nb", "a\r\n\nb", "a\r\n\rb", "a\r\n\r\nb"}) {
            const auto converted = std::string("a") + separator + separator + "b";
            if (source == converted) continue;
            Load(editor, source.c_str());
            editor->Send(MarkerDeleteAll, 0);
            const auto blank = editor->Send(MarkerAdd, 1, 0);
            const auto last = editor->Send(MarkerAdd, 2, 0);
            const auto caret = editor->Send(PositionFromLine, 2);
            editor->Send(SetSel, caret, caret);
            const auto check = [&](const std::string& expected, const char* phase) {
                const auto middle = editor->Send(MarkerLineFromHandle, blank);
                const auto bottom = editor->Send(MarkerLineFromHandle, last);
                if (middle != 1 || bottom != 2)
                    std::println(stderr, "{} mode={} source={:?} rows={}/{}", phase, std::to_underlying(mode), source,
                                 middle, bottom);
                Require(NativeSearch::Text(editor) == expected && middle == 1 && bottom == 2,
                        "line ending conversion keeps bookmarks on their original rows");
                Require(editor->Send(GetCurrentPos) == editor->Send(PositionFromLine, 2),
                        "the caret remains at the start of the bookmarked last line");
            };
            editor->Send(ConvertEOLs, std::to_underlying(mode));
            check(converted, "conversion");
            editor->Send(Undo);
            check(source, "undo");
            editor->Send(Redo);
            check(converted, "redo");
        }
    }
    editor->Send(MarkerDeleteAll, 0);
}
void PartialSelections(EditorControl* editor) {
    using enum Scintilla::Message;
    using enum Scintilla::EndOfLine;
    struct Fixture {
        const char* before;
        const char* after;
        Scintilla::EndOfLine mode;
        int start;
        int end;
        int newStart;
        int newEnd;
    };
    const Fixture cases[] = {
        {"a\r\nb", "a\rb", Cr, 0, 2, 0, 1},
        {"a\r\nb", "a\nb", Lf, 0, 2, 0, 1},
        {"a\r\nb", "a\rb", Cr, 2, 4, 2, 3},
        {"a\r\nb", "a\nb", Lf, 2, 4, 2, 3},
        {"a\r\nb\nc", "a\r\nb\r\nc", CrLf, 0, 2, 0, 1},
        {"a\rb", "a\r\nb", CrLf, 0, 2, 0, 3},
        // Save cleanup also calls ConvertEOLs. Keep its forward snap for
        // text characters, even when every line ending is already correct.
        {"中x文\n", "中x文\r\n", CrLf, 1, 5, 3, 7},
        {"中x文\n", "中x文\n", Lf, 1, 5, 3, 7},
    };
    for (const auto& item : cases) {
        for (const bool reverse : {false, true}) {
            Load(editor, item.before);
            editor->Send(SetSel, reverse ? item.end : item.start, reverse ? item.start : item.end);
            editor->Send(ConvertEOLs, std::to_underlying(item.mode));
            const auto check = [&] {
                Require(NativeSearch::Text(editor) == item.after, "convert only line endings");
                TestEditor::RequireSelection(editor, reverse ? item.newEnd : item.newStart,
                                             reverse ? item.newStart : item.newEnd,
                                             "conversion keeps complete separators and restores text boundaries");
            };
            check();
            if (std::string_view(item.before) == item.after) {
                Require(!editor->Send(CanUndo), "boundary repair alone creates no history");
                continue;
            }
            editor->Send(Undo);
            TestEditor::RequireSelection(editor, reverse ? item.end : item.start, reverse ? item.start : item.end,
                                         "Undo restores the original partial byte range");
            editor->Send(Redo);
            check();
        }
    }
}
void MergedCarets(EditorControl* editor) {
    using enum Scintilla::Message;
    using enum Scintilla::EndOfLine;
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    for (const auto mode : {Cr, Lf}) {
        Load(editor, "a\r\nb");
        const auto edge = mode == Cr ? 3 : 1;
        editor->Send(SetSel, edge, edge);
        editor->Send(AddSelection, 2, 2);
        Require(editor->Send(GetSelections) == 2 && editor->Send(GetCurrentPos) == 2,
                "two carets straddle one byte of CRLF");
        editor->Send(ConvertEOLs, std::to_underlying(mode));
        wxKeyEvent event(wxEVT_CHAR);
        event.m_keyCode = event.m_uniChar = 'X';
        event.SetEventObject(editor);
        editor->GetEventHandler()->ProcessEvent(event);
        Require(NativeSearch::Text(editor) == (mode == Cr ? "a\rXb" : "aX\nb"),
                "typing inserts once when two carets meet during line ending conversion");
        editor->Send(Undo);
        Require(editor->Send(GetSelections) == 1 && editor->Send(GetCurrentPos) == (mode == Cr ? 2 : 1),
                "undoing typing restores one caret");
        editor->Send(Undo);
        Require(NativeSearch::Text(editor) == "a\r\nb" && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetSelectionNCaret, 0) == edge && editor->Send(GetCurrentPos) == 2 &&
                    !editor->Send(CanUndo),
                "undoing conversion restores the two distinct byte positions");
        editor->Send(Redo);
        Require(editor->Send(GetSelections) == 1 && editor->Send(GetCurrentPos) == (mode == Cr ? 2 : 1),
                "redoing conversion restores the merged caret");
    }
    editor->Send(SetAdditionalSelectionTyping, typing);
    editor->Send(SetMultipleSelection, multiple);
}
void History(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Load(editor, "a\rb\rc");
    editor->Send(SetSel, 2, 2);
    editor->Send(AddSelection, 4, 4);
    Convert(frame, "CRLF");
    const auto checkStarts = [&] {
        Require(NativeSearch::Text(editor) == "a\r\nb\r\nc" && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetSelectionNAnchor, 0) == 3 && editor->Send(GetSelectionNCaret, 0) == 3 &&
                    editor->Send(GetSelectionNAnchor, 1) == 6 && editor->Send(GetSelectionNCaret, 1) == 6,
                "CRLF conversion keeps both carets at the starts of their lines");
    };
    checkStarts();
    editor->Send(Undo);
    Require(NativeSearch::Text(editor) == "a\rb\rc" && editor->Send(GetSelectionNCaret, 0) == 2 &&
                editor->Send(GetSelectionNCaret, 1) == 4,
            "undoing conversion restores both original carets");
    editor->Send(Redo);
    checkStarts();
    for (const auto& [before, after, mode] : {std::tuple{"\n", "\r\n", "CRLF"},
                                              {"\r", "\r\n", "CRLF"},
                                              {"\n", "\r", "CR"},
                                              {"\r", "\n", "LF"},
                                              {"\r\n", "\n", "LF"},
                                              {"\r\n", "\r", "CR"}}) {
        for (const bool backwards : {false, true}) {
            const auto original = std::string("a") + before + "b";
            const auto converted = std::string("a") + after + "b";
            Load(editor, original.c_str());
            const auto end = static_cast<intptr_t>(original.size() - 1);
            editor->Send(SetSel, backwards ? end : 1, backwards ? 1 : end);
            Convert(frame, mode);
            const auto newEnd = static_cast<intptr_t>(converted.size() - 1);
            Require(NativeSearch::Text(editor) == converted && editor->Send(GetAnchor) == (backwards ? newEnd : 1) &&
                        editor->Send(GetCurrentPos) == (backwards ? 1 : newEnd),
                    "conversion preserves selection of the complete line ending in either direction");
        }
    }
    Load(editor, "a\nb");
    editor->Send(SetSel, 1, 1);
    editor->Send(SetSelectionNAnchorVirtualSpace, 0, 3);
    editor->Send(SetSelectionNCaretVirtualSpace, 0, 3);
    Convert(frame, "CRLF");
    Require(editor->Send(GetAnchor) == 1 && editor->Send(GetCurrentPos) == 1 &&
                editor->Send(GetSelectionNAnchorVirtualSpace, 0) == 3 &&
                editor->Send(GetSelectionNCaretVirtualSpace, 0) == 3,
            "conversion keeps a virtual caret relative to its original line end");
    Load(editor, "a\r");
    editor->Send(SetSel, 2, 2);
    editor->Send(SetSelectionNAnchorVirtualSpace, 0, 3);
    editor->Send(SetSelectionNCaretVirtualSpace, 0, 3);
    Convert(frame, "CRLF");
    const auto checkFinal = [&] {
        Require(NativeSearch::Text(editor) == "a\r\n" && editor->Send(GetCurrentPos) == 3 &&
                    editor->Send(GetSelectionNAnchorVirtualSpace, 0) == 3 &&
                    editor->Send(GetSelectionNCaretVirtualSpace, 0) == 3,
                "appending LF to the final CR must not consume a virtual column on the empty last row");
    };
    checkFinal();
    editor->Send(Undo);
    Require(editor->Send(GetCurrentPos) == 2 && editor->Send(GetSelectionNCaretVirtualSpace, 0) == 3,
            "Undo restores the final virtual column");
    editor->Send(Redo);
    checkFinal();
    const std::string source = "中文\r\nsecond\nthird\rlast";
    Load(editor, source.c_str());
    Convert(frame, "LF");
    Require(editor->Send(GetModify), "a text-changing conversion must dirty the document");
    NativeSearch::Command(frame, wxID_UNDO);
    Require(NativeSearch::Text(editor) == source && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                editor->Send(CanRedo),
            "one Undo must restore exact mixed bytes and the original save point");
    Require(editor->Send(GetEOLMode) == static_cast<intptr_t>(std::to_underlying(Scintilla::EndOfLine::Lf)) &&
                StatusMetadata(frame).Contains("EOL: LF"),
            "Undo must retain the chosen insertion preference and truthful status");
    Convert(frame, "LF");
    Require(NativeSearch::Text(editor) == "中文\nsecond\nthird\nlast",
            "selecting the already selected mode must normalize mixed bytes restored by Undo");
    NativeSearch::Command(frame, wxID_UNDO);
    NativeSearch::Command(frame, wxID_REDO);
    Require(NativeSearch::Text(editor) == "中文\nsecond\nthird\nlast" && editor->Send(GetModify),
            "Redo must restore the converted bytes");
    editor->Send(GotoPos, editor->Send(GetLength));
    Enter(editor);
    Require(NativeSearch::Text(editor) == "中文\nsecond\nthird\nlast\n",
            "native Enter must use the explicitly selected insertion mode");
    for (const auto* text : {"", "中文", "one\ntwo"}) {
        Load(editor, text);
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        Convert(frame, "LF");
        Require(NativeSearch::Text(editor) == text && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                    editor->Send(CanRedo),
                "no-op conversion must preserve save point and pending redo for empty, single and normalized text");
        editor->Send(Redo);
        Require(NativeSearch::Text(editor) == std::string(text) + "!", "no-op conversion must retain redo bytes");
    }
    std::puts("PASS: single-action history, unchanged insertion preference, native Enter and no-op Redo");
}
void FoldedSelection(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
    std::string source = "void outer() {\r\n  中文(); //";
    for (int word = 0; word < 100; ++word)
        source += " wrapped";
    source += "\r\n}\r\nafter();";
    Load(editor, source.c_str());
    editor->ToggleWordWrap();
    NativeFold::Paint(editor);
    Require(editor->Send(WrapCount, 1) > 1, "fixture must wrap the selected logical line");
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("View", "All Levels"));
    Require(!editor->Send(GetLineVisible, 1), "fixture must hide the inner logical line");
    editor->Send(SetSel, 24, 18);
    Convert(frame, "LF");
    Require(editor->Send(GetAnchor) == 23 && editor->Send(GetCurrentPos) == 17,
            "conversion must preserve reversed selection at logical Unicode character boundaries");
    const auto current = editor->Send(GetCurrentPos);
    const auto currentLine = editor->Send(LineFromPosition, current);
    const auto y = editor->Send(PointYFromPosition, 0, current);
    Require(editor->Send(GetLineVisible, currentLine) && y >= 0 && y < editor->GetClientSize().y,
            "conversion must reveal its logical caret inside a wrapped folded block");
    Require(TestSyntax::SchemeSelected(frame, "C/C++"), "conversion must retain manual syntax choice");
    editor->ToggleWordWrap();
    std::puts("PASS: reversed Unicode selection and caret visibility through wrapped folded conversion");
}
void RecordBytes(const char* sample, const char* action, const std::filesystem::path& path) {
    std::print("BYTES {} {}:", sample, action);
    for (unsigned char byte : Bytes(path))
        std::print(" {:02x}", byte);
    std::puts("");
}
void Files(EditorFrame* frame, const std::filesystem::path& directory) {
    using namespace std::string_literals;
    auto* editor = frame->Editor();
    struct Sample {
        const char* name;
        std::string source;
        std::string expected;
        std::optional<FileEncoding> encoding = std::nullopt;
    };
    const std::array<Sample, 5> samples = {{
        {"utf8", "中文\r\nnext\rlast", "中文\nnext\nlast"},
        {"utf8-bom", "\x{ef}\x{bb}\x{bf}中文\r\nnext\rlast", "\x{ef}\x{bb}\x{bf}中文\nnext\nlast"},
        {"utf16-bom", "\x{ff}\x{fe}\x{2d}\x{4e}\r\0\n\0n\0\r\0z\0"s, "\x{ff}\x{fe}\x{2d}\x{4e}\n\0n\0\n\0z\0"s},
        {"utf16-no-bom", "\x{2d}\x{4e}\r\0\n\0n\0\r\0z\0"s, "\x{2d}\x{4e}\n\0n\0\n\0z\0"s, FileEncoding::Utf16Le},
        {"gbk", "\x{d6}\x{d0}\r\nnext\rlast", "\x{d6}\x{d0}\nnext\nlast", FileEncoding::Gbk},
    }};
    std::filesystem::create_directory(directory);
    for (const auto& sample : samples) {
        using enum Scintilla::Message;
        const auto input = directory / (std::string(sample.name) + ".txt");
        const auto output = directory / (std::string(sample.name) + "-as.txt");
        {
            std::ofstream file(input, std::ios::binary);
            file << sample.source;
        }
        editor->Send(SetSavePoint);
        Require(frame->Open(Filename(input), sample.encoding).status == OpenStatus::Opened,
                "encoding fixture must open through the application");
        const auto encoding = frame->DocumentEncoding();
        const auto bom = frame->DocumentHasBom();
        Convert(frame, "LF");
        Require(Bytes(input) == sample.source && frame->DocumentPath() == Filename(input) &&
                    frame->DocumentEncoding() == encoding && frame->DocumentHasBom() == bom,
                "conversion must retain identity and encoding and must not write before Save");
        Require(frame->SaveAs(std::nullopt).status == SaveStatus::Cancelled &&
                    frame->SaveAs(Filename(directory / "missing" / "file.txt")).status == SaveStatus::Failed,
                "cancelled and failed Save As must retain the converted document");
        Require(editor->Send(GetEOLMode) == static_cast<intptr_t>(std::to_underlying(Scintilla::EndOfLine::Lf)) &&
                    frame->DocumentPath() == Filename(input) && editor->Send(GetModify),
                "failed and cancelled save must retain insertion preference, identity and dirty state");
        Require(frame->Save().status == SaveStatus::Saved && Bytes(input) == sample.expected,
                "Save must write independently verified converted encoding bytes without a final newline");
        RecordBytes(sample.name, "converted-save", input);
        NativeSearch::Command(frame, wxID_UNDO);
        Require(editor->Send(GetModify) && frame->SaveAs(Filename(output)).status == SaveStatus::Saved &&
                    Bytes(output) == sample.source,
                "Undo across a saved conversion must write the exact original bytes through Save As");
        RecordBytes(sample.name, "undo-save-as", output);
        NativeSearch::Command(frame, wxID_REDO);
        Require(editor->Send(GetModify) && frame->Save().status == SaveStatus::Saved &&
                    Bytes(output) == sample.expected,
                "Redo across the Undo save point must save converted bytes again");
        NativeSearch::Command(frame, wxID_UNDO);
        Require(editor->Send(GetModify), "Undo away from converted save point must dirty text");
        NativeSearch::Command(frame, wxID_REDO);
        Require(!editor->Send(GetModify), "Redo to converted save point must restore clean state");
        std::println("PASS: {} Save/Save As independent bytes, conversion/Undo/Redo save points", sample.name);
    }
    Require(frame->Open(std::nullopt).status == OpenStatus::Cancelled &&
                frame->Open(Filename(directory / "absent.txt")).status == OpenStatus::Failed &&
                editor->Send(Message::GetEOLMode) ==
                    static_cast<intptr_t>(std::to_underlying(Scintilla::EndOfLine::Lf)) &&
                NativeSearch::Text(editor) == "中\nnext\nlast",
            "cancelled and failed Open must retain converted text and insertion preference");
    Require(frame->NewDocument() &&
                editor->Send(Message::GetEOLMode) ==
                    static_cast<intptr_t>(std::to_underlying(Scintilla::EndOfLine::CrLf)) &&
                NativeSearch::Text(editor).empty() && StatusMetadata(frame).Contains("EOL: CRLF"),
            "successful New must restore the existing CRLF default and status");
    std::puts("PASS: cancelled/failed file operations retain mode; New restores the original default");
}
void SearchRevalidation(EditorFrame* frame) {
    auto* editor = frame->Editor();
    Load(editor, "a\r\nb\r\nc");
    editor->Send(Message::GotoPos, 0);
    SearchSession search(*editor);
    SearchRequest request;
    request.query = "(b)";
    request.replacement = "<$1>";
    request.options.regularExpression = true;
    search.Configure(request);
    Require(search.Find(SearchDirection::Forward).status == FindStatus::Found,
            "the real matcher must select an initial regex capture");
    Convert(frame, "LF");
    Require(NativeSearch::Text(editor) == "a\nb\nc", "conversion must normalize bytes before regex revalidation");
    // Pinned EditReplace re-runs the matcher at the current selection. The
    // selection still matches after EOL conversion, so Replace acts immediately.
    Require(search.ReplaceOne().changed && NativeSearch::Text(editor) == "a\n<b>\nc",
            "Replace after conversion must revalidate the current selection and refresh captures");
    NativeSearch::Command(frame, wxID_UNDO);
    Require(NativeSearch::Text(editor) == "a\nb\nc", "Undo must retain the separate converted EOL edit");
    std::puts("PASS: conversion preserves exact EOL bytes and Replace revalidates selected captures");
}
class EolConversionApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        settings_->values.warnLineEndings = false;
        settings_->values.wordWrap = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->ShowWithoutActivating();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            const auto directory = TestFiles::TemporaryDirectory("wxnotepad-eol-conversion");
            try {
                Require(presented, "private compositor presents the editor before native conversion scenarios");
                auto* editor = frame->Editor();
                struct Mode {
                    const char* label;
                    const char* expected;
                    Scintilla::EndOfLine mode;
                };
                const std::array<Mode, 3> modes = {
                    {{"CRLF", "中文\r\nsecond\r\nthird\r\nlast", Scintilla::EndOfLine::CrLf},
                     {"LF", "中文\nsecond\nthird\nlast", Scintilla::EndOfLine::Lf},
                     {"CR", "中文\rsecond\rthird\rlast", Scintilla::EndOfLine::Cr}}};
                for (const auto& mode : modes) {
                    using enum Scintilla::Message;
                    editor->Send(SetText, 0, reinterpret_cast<intptr_t>("中文\r\nsecond\nthird\rlast"));
                    editor->Send(EmptyUndoBuffer);
                    editor->Send(SetSavePoint);
                    const int id = frame->GetMenuBar()->FindMenuItem("File", EolLabel(mode.label));
                    Require(id != wxNOT_FOUND, "Edit must offer CRLF, LF and CR conversion commands");
                    NativeSearch::Command(frame, id);
                    if (NativeSearch::Text(editor) != mode.expected)
                        std::println(stderr, "Mode {} actual text: {}", mode.label, NativeSearch::Text(editor).c_str());
                    Require(NativeSearch::Text(editor) == mode.expected,
                            "native conversion must normalize mixed endings without adding a final newline");
                    Require(editor->Send(GetEOLMode) == static_cast<intptr_t>(std::to_underlying(mode.mode)),
                            "conversion must choose the original core insertion mode");
                    Require(StatusMetadata(frame).Contains(wxString("EOL: ") + mode.label),
                            "status must explicitly identify the insertion mode");
                    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
                    Require(frame->GetMenuBar()->FindItem(id)->IsChecked(), "chosen conversion must be checked");
                    for (const auto& other : modes) {
                        const int otherId = frame->GetMenuBar()->FindMenuItem("File", EolLabel(other.label));
                        Require(otherId != wxNOT_FOUND && frame->GetMenuBar()->FindItem(otherId)->IsCheckable() &&
                                    frame->GetMenuBar()->FindItem(otherId)->IsChecked() == (other.mode == mode.mode),
                                "conversion commands must be mutually exclusive checked items");
                    }
                    editor->Send(GotoPos, editor->Send(GetLength));
                    Enter(editor);
                    const char* ending = mode.mode == Scintilla::EndOfLine::CrLf ? "\r\n"
                                         : mode.mode == Scintilla::EndOfLine::Cr ? "\r"
                                                                                 : "\n";
                    Require(NativeSearch::Text(editor) == std::string(mode.expected) + ending,
                            "native Enter must insert each chosen line ending");
                    std::println("PASS: native {} conversion, insertion mode and status", mode.label);
                }
                ReadOnlyConversions(frame);
                ProtectedEndings(frame);
                BookmarkRows(editor);
                ConversionAfterSearchError(editor);
                PartialSelections(editor);
                MergedCarets(editor);
                History(frame);
                ColumnConversions(frame);
                ShortRows(frame);
                EmptyLineConversions(frame);
                FoldedSelection(frame);
                Files(frame, directory);
                SearchRevalidation(frame);
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
            }
            std::filesystem::remove_all(directory);
            frame->Destroy();
            ExitMainLoop();
        });
        return true;
    }
    int OnExit() override { return result_; }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }

private:
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 0;
};
} // namespace
wxIMPLEMENT_APP(EolConversionApp);
