#include "syntax_menu_helpers.h"
#include "syntax/syntax_scheme.h"
#include "diagnostics/print.h"
#include "native_search_helpers.h"
#include "file_helpers.h"
#include <wx/wx.h>
#include <cstdio>
#include <print>
#include <stdexcept>
#include <utility>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void Case(EditorControl* editor, const char* before, intptr_t anchor, intptr_t caret, const char* after,
          intptr_t expectedCaret) {
    using enum Scintilla::Message;
    // Match EditNewText's history reset when replacing the fixture document.
    editor->Send(SetUndoSelectionHistory, 0);
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(before));
    editor->Send(SetSel, anchor, caret);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    editor->Send(SetUndoSelectionHistory, 3);
    editor->Send(NewLine);
    if (NativeSearch::Text(editor) != after)
        std::println(stderr, "Before='{}' actual='{}' expected='{}'", before, NativeSearch::Text(editor).c_str(),
                     after);
    Require(NativeSearch::Text(editor) == after, "Enter must produce exact original bytes");
    NativeSearch::Selection(editor, expectedCaret, expectedCaret, "Enter caret placement");
    editor->Send(Undo);
    Require(NativeSearch::Text(editor) == before && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "one Undo restores bytes and save point");
    Require(editor->Send(GetAnchor) == anchor && editor->Send(GetCurrentPos) == caret,
            "Undo restores original selection direction");
    editor->Send(Redo);
    Require(NativeSearch::Text(editor) == after && !editor->Send(CanRedo), "one Redo restores edit");
    NativeSearch::Selection(editor, expectedCaret, expectedCaret, "Redo restores Enter caret");
}
void MultipleCarets(EditorControl* editor) {
    using enum Scintilla::Message;
    for (const bool reverse : {false, true}) {
        for (const bool windows : {false, true}) {
            const auto mode = windows ? Scintilla::EndOfLine::CrLf : Scintilla::EndOfLine::Lf;
            editor->Send(SetEOLMode, std::to_underlying(mode));
            editor->Send(SetText, 0, reinterpret_cast<intptr_t>("  aa\n\tbb"));
            editor->Send(SetSel, reverse ? 7 : 3, reverse ? 7 : 3);
            editor->Send(AddSelection, reverse ? 3 : 7, reverse ? 3 : 7);
            editor->Send(EmptyUndoBuffer);
            editor->Send(SetSavePoint);
            const auto check = [&] {
                const int top = windows ? 7 : 6;
                const int bottom = windows ? 14 : 12;
                Require(NativeSearch::Text(editor) == (windows ? "  a\r\n  a\n\tb\r\n\tb" : "  a\n  a\n\tb\n\tb"),
                        "each caret inserts its own leading whitespace exactly once");
                Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionEmpty) &&
                            editor->Send(GetSelectionNCaret, 0) == (reverse ? bottom : top) &&
                            editor->Send(GetSelectionNCaret, 1) == (reverse ? top : bottom),
                        "both Enter carets follow their own indentation");
            };
            editor->Send(NewLine);
            check();
            editor->Send(Undo);
            Require(NativeSearch::Text(editor) == "  aa\n\tbb" && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                        editor->Send(GetSelections) == 2,
                    "Undo restores both original carets and unindented lines");
            editor->Send(Redo);
            check();
            editor->Send(SetText, 0, reinterpret_cast<intptr_t>("  abc"));
            editor->Send(SetSel, reverse ? 4 : 3, reverse ? 4 : 3);
            editor->Send(AddSelection, reverse ? 3 : 4, reverse ? 3 : 4);
            editor->Send(EmptyUndoBuffer);
            const auto checkSplit = [&] {
                Require(NativeSearch::Text(editor) == (windows ? "  a\r\n  b\r\n  c" : "  a\n  b\n  c"),
                        "each fragment inherits the same indentation regardless of caret creation order");
                Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                            editor->Send(GetSelectionNCaret, reverse) == (windows ? 7 : 6) &&
                            editor->Send(GetSelectionNCaret, !reverse) == (windows ? 12 : 10),
                        "indentation keeps both same-line carets in creation order");
            };
            editor->Send(NewLine);
            checkSplit();
            editor->Send(Undo);
            Require(NativeSearch::Text(editor) == "  abc" && !editor->Send(CanUndo) &&
                        editor->Send(GetSelectionNCaret, reverse) == 3 &&
                        editor->Send(GetSelectionNCaret, !reverse) == 4,
                    "one Undo restores both carets on the original line");
            editor->Send(Redo);
            checkSplit();
            editor->Send(SetText, 0, reinterpret_cast<intptr_t>("  aXYb"));
            editor->Send(SetSel, reverse ? 5 : 3, 4);
            editor->Send(AddSelection, 4, reverse ? 3 : 5);
            editor->Send(EmptyUndoBuffer);
            const auto checkAdjacentIndent = [&] {
                Require(NativeSearch::Text(editor) == (windows ? "  a\r\n  \r\n  b" : "  a\n  \n  b") &&
                            editor->Send(GetSelectionNCaret, reverse) == (windows ? 7 : 6) &&
                            editor->Send(GetSelectionNCaret, !reverse) == (windows ? 11 : 9),
                        "adjacent replacements inherit indentation through the newly created blank line");
            };
            editor->Send(NewLine);
            checkAdjacentIndent();
            editor->Send(Undo);
            Require(NativeSearch::Text(editor) == "  aXYb" && !editor->Send(CanUndo),
                    "Undo removes indentation and both adjacent line breaks");
            editor->Send(Redo);
            checkAdjacentIndent();
            for (const bool trailingCaret : {false, true}) {
                if (reverse && trailingCaret) continue;
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("aabb"));
                const int firstAnchor = reverse ? 4 : 0;
                const int secondAnchor = trailingCaret ? 2 : 4 - firstAnchor;
                editor->Send(SetSel, firstAnchor, 2);
                editor->Send(AddSelection, 2, secondAnchor);
                editor->Send(EmptyUndoBuffer);
                Require(editor->Send(GetSelections) == 2, "prepare adjacent destinations for Enter");
                const auto checkAdjacent = [&] {
                    const int separator = windows ? 2 : 1;
                    const std::string expected = windows ? "\r\n\r\n" : "\n\n";
                    Require(NativeSearch::Text(editor) == expected + (trailingCaret ? "bb" : ""),
                            "Enter inserts a line break for each adjacent destination");
                    Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                                editor->Send(GetSelectionNCaret, 0) == (reverse ? 2 : 1) * separator &&
                                editor->Send(GetSelectionNCaret, 1) == (reverse ? 1 : 2) * separator,
                            "Enter preserves the original order of adjacent ranges");
                };
                editor->Send(NewLine);
                checkAdjacent();
                editor->Send(Undo);
                Require(NativeSearch::Text(editor) == "aabb" && !editor->Send(CanUndo) &&
                            editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNAnchor, 0) == firstAnchor &&
                            editor->Send(GetSelectionNAnchor, 1) == secondAnchor,
                        "Undo restores the two adjacent destinations");
                editor->Send(Redo);
                checkAdjacent();
            }
        }
    }
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>("<aabb>\n<ccdd>"));
    editor->Send(SetSel, 3, 5);
    editor->Send(AddSelection, 10, 8);
    editor->Send(AddSelection, 1, 3);
    editor->Send(AddSelection, 12, 10);
    editor->Send(EmptyUndoBuffer);
    editor->Send(NewLine);
    const auto checkPairs = [&] {
        Require(NativeSearch::Text(editor) == "<\n\n>\n<\n\n>" && editor->Send(GetSelections) == 4 &&
                    editor->Send(GetSelectionNCaret, 0) == 3 && editor->Send(GetSelectionNCaret, 1) == 7 &&
                    editor->Send(GetSelectionNCaret, 2) == 2 && editor->Send(GetSelectionNCaret, 3) == 8 &&
                    editor->Send(GetMainSelection) == 3,
                "Enter maps two independent pairs of adjacent selections back to creation order");
    };
    checkPairs();
    editor->Send(Undo);
    Require(NativeSearch::Text(editor) == "<aabb>\n<ccdd>" && !editor->Send(CanUndo) &&
                editor->Send(GetSelections) == 4,
            "one Undo restores both adjacent pairs");
    editor->Send(Redo);
    checkPairs();
    editor->Send(SetUseTabs, 1);
    editor->Send(SetTabIndents, 1);
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>("a0\n  {}"));
    editor->Send(SetSel, 1, 1);
    editor->Send(AddSelection, 6, 6);
    editor->Send(SetTargetRange, 1, 0);
    editor->Send(NewLine);
    Require(NativeSearch::Text(editor) == "a\n0\n  {\n  \t\n  }" && editor->Send(GetSelections) == 2 &&
                editor->Send(GetSelectionNCaret, 0) == 2 && editor->Send(GetSelectionNCaret, 1) == 11,
            "an unindented first caret leaves the closing brace and indentation for the second");
    Require(editor->Send(GetTargetStart) == 1 && editor->Send(GetTargetEnd) == 0,
            "multi-caret indentation retains the original search target");
}
void NativeDelimiters(EditorFrame* frame) {
    using enum Scintilla::Message;
    const TestFiles::TemporaryRoot directory;
    const auto path = directory.Path() / "indent.txt";
    TestFiles::WriteBytes(path, "seed");
    const EncodingChoice gbk(FileEncoding::Gbk, false, true);
    Require(frame->OpenRestartDocument(TestFiles::Filename(path), gbk, {}, false, 0, 0).status == OpenStatus::Opened,
            "open a GBK document for Enter");
    auto* editor = frame->Editor();
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    editor->Send(SetUseTabs, 1);
    editor->Send(SetTabIndents, 1);
    for (const auto* pair : {"{}", "[]"}) {
        const std::string prefix = std::string("  \x81") + pair[0];
        for (const bool extra : {false, true}) {
            const auto before = prefix + (extra ? pair : pair + 1);
            const auto after = prefix + (extra ? std::string(1, pair[0]) + "\n  \t\n  " : "\n  ") + pair[1];
            const auto pos = before.size() - 1;
            editor->Send(TargetWholeDocument);
            editor->ReplaceTargetWithNativeBytes(before, {{2, 4}});
            editor->Send(SetSel, pos, pos);
            editor->Send(EmptyUndoBuffer);
            editor->Send(NewLine);
            Require(NativeSearch::Text(editor) == after && *editor->RawNativeBytes() == NativeByteRanges{{2, 4}},
                    "only a standalone opening delimiter triggers extra indentation and a closing line");
            const auto caret = extra ? 9 : 7;
            NativeSearch::Selection(editor, caret, caret, "Enter stops after the actual indentation");
            editor->Send(Undo);
            Require(NativeSearch::Text(editor) == before && !editor->Send(CanUndo),
                    "one Undo restores native delimiters");
            editor->Send(Redo);
            Require(NativeSearch::Text(editor) == after, "Redo preserves native indentation");
        }
    }
}
void KeywordIndentBeforePaint(EditorControl* editor) {
    using enum Scintilla::Message;
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    editor->Send(SetUseTabs, 1);
    editor->Send(SetTabIndents, 1);
    ApplySyntaxLanguage(*editor, SyntaxLanguage::Makefile);
    // Pinned build_patch_operations_reference.tsv, without a paint after SetText.
    Case(editor, "define run\n\tbody\nendef\n", 10, 10, "define run\n\t\n\tbody\nendef\n", 12);
    Case(editor, "define run", 10, 10, "define run\n", 11);
    for (const auto language : {SyntaxLanguage::Matlab, SyntaxLanguage::Octave}) {
        ApplySyntaxLanguage(*editor, language);
        Case(editor, "function test()", 15, 15, "function test()\n\t", 17);
        Case(editor, "% function test()", 17, 17, "% function test()\n", 18);
        for (const bool reverse : {false, true}) {
            editor->Send(SetText, 0, reinterpret_cast<intptr_t>("% function test()\nfunction test()"));
            editor->Send(SetSel, reverse ? 33 : 17, reverse ? 33 : 17);
            editor->Send(AddSelection, reverse ? 17 : 33, reverse ? 17 : 33);
            editor->Send(EmptyUndoBuffer);
            editor->Send(NewLine);
            Require(NativeSearch::Text(editor) == "% function test()\n\nfunction test()\n\t" &&
                        editor->Send(GetSelectionNCaret, 0) == (reverse ? 36 : 18) &&
                        editor->Send(GetSelectionNCaret, 1) == (reverse ? 18 : 36),
                    "before painting, only the real function keyword indents when multiple carets press Enter");
        }
    }
}

class AutoindentApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        frame->ShowWithoutActivating();
        CallAfter([this, frame] {
            try {
                using enum Scintilla::Message;
                auto* editor = frame->Editor();
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>(" \tword"));
                editor->Send(SetSel, 6, 6);
                editor->Send(EmptyUndoBuffer);
                editor->Send(SetSavePoint);
                editor->Send(NewLine);
                Require(NativeSearch::Text(editor) == " \tword\r\n \t",
                        "Enter copies literal leading whitespace by default");
                NativeSearch::Selection(editor, 10, 10, "caret follows copied indentation");
                editor->Send(Undo);
                Require(NativeSearch::Text(editor) == " \tword" && !editor->Send(CanUndo),
                        "Enter and indentation form one undo step");
                std::puts("PASS: default leading whitespace and newline history");
                for (const auto* language : {"Plain Text", "C/C++", "Python"}) {
                    TestSyntax::SelectScheme(frame, language, NativeSearch::Command);
                    editor->Send(SetEOLMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::EndOfLine::Lf)));
                    Case(editor, " \tword", 6, 6, " \tword\n \t", 9);
                    Case(editor, "  {}", 3, 3, "  {\n  \t\n  }", 7);
                    Case(editor, "[]", 1, 1, "[\n\t\n]", 3);
                    Case(editor, "()", 1, 1, "(\n\t\n)", 3);
                    Case(editor, "{]", 1, 1, "{\n\t\n]", 3);
                    Case(editor, "  {", 3, 3, "  {\n  \t", 7);
                    Case(editor, "  if x:", 7, 7, "  if x:\n  \t", 11);
                    Case(editor, "  /**", 5, 5, "  /**\n   *", 10);
                    Case(editor, "  /*!", 5, 5, "  /*!\n   *", 10);
                    Case(editor, "  /*", 4, 4, "  /*\n  ", 7);
                    Case(editor, "  *", 3, 3, "  *\n  ", 6);
                    Case(editor, "  // comment", 12, 12, "  // comment\n  ", 15);
                    Case(editor, "  { ", 4, 4, "  { \n  ", 7);
                    Case(editor, "{ }", 1, 1, "{\n\t }", 3);
                    Case(editor, "  {DELETE}", 9, 3, "  {\n  \t\n  }", 7);
                    Case(editor, " \t", 2, 2, " \t\n \t", 5);
                    Case(editor, "word", 0, 0, "\nword", 1);
                    Case(editor, "", 0, 0, "\n", 1);
                }
                std::puts("PASS: delivered schemes preserve delimiter, colon, comment, whitespace and selection rules");
                TestSyntax::SelectScheme(frame, "JSON", NativeSearch::Command);
                Case(editor, "a\rb", 2, 2, "a\r\r\nb", 4);
                Case(editor, "a\rX\nb", 3, 2, "a\r\r\n\nb", 4);
                Case(editor, "{}", 1, 1, "{\n  \n}", 4);
                editor->Send(SetEOLMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::EndOfLine::CrLf)));
                Case(editor, "[]", 1, 1, "[\r\n  \r\n]", 5);
                editor->Send(SetEOLMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::EndOfLine::Cr)));
                Case(editor, "()", 1, 1, "(\r  \r)", 4);
                Case(editor, "a\nb", 1, 1, "a\r\n\nb", 3);
                Case(editor, "  a\nb", 3, 3, "  a\r\n  \nb", 7);
                editor->Send(SetTabWidth, 7);
                editor->Send(SetIndent, 3);
                Case(editor, "{", 1, 1, "{\r       ", 9);
                editor->Send(SetTabIndents, 0);
                Case(editor, "{", 1, 1, "{\r   ", 5);
                editor->Send(SetUseTabs, 1);
                Case(editor, "{", 1, 1, "{\r   ", 5);
                editor->Send(SetIndent, 0);
                Case(editor, "{", 1, 1, "{\r", 2);
                NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Settings", "Auto Indent"));
                Require(!editor->AutoIndentEnabled(), "Auto Indent menu disables the original option");
                Case(editor, " \t{}", 3, 3, " \t{\r}", 4);
                NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Settings", "Auto Indent"));
                Require(editor->AutoIndentEnabled(), "Auto Indent menu enables the original option");
                std::puts("PASS: JSON defaults, CRLF/LF/CR, independent widths and enabled/disabled options");
                MultipleCarets(editor);
                KeywordIndentBeforePaint(editor);
                NativeDelimiters(frame);
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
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
    int OnExit() override { return result_; }

private:
    int result_ = 0;
};
} // namespace
wxIMPLEMENT_APP(AutoindentApp);
