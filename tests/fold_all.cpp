#include "syntax_menu_helpers.h"
#include "diagnostics/print.h"
#include "native_search_helpers.h"
#include <print>
#include <array>
#include <wx/menu.h>
#include <utility>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void Paint(EditorControl* editor) {
    editor->Refresh(false);
    editor->Update();
    wxYield();
}
void AllVisible(EditorControl* editor) {
    for (intptr_t line = 0; line < editor->Send(Message::GetLineCount); ++line)
        Require(editor->Send(Message::GetLineVisible, line), "Expand All must reveal every document line");
}
void ExplicitContractAll(EditorControl* editor) {
    editor->Send(Message::FoldAll, static_cast<uintptr_t>(Scintilla::FoldAction::ContractEveryLevel));
}
void HiddenCaret(EditorFrame* frame, int allLevels) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto hidden = editor->Send(PositionFromLine, 2) + 4;
    editor->Send(SetSel, hidden + 2, hidden);
    ExplicitContractAll(editor);
    Require(editor->Send(GetCurrentPos) == 0 && editor->Send(GetAnchor) == 0 && !editor->Send(GetFoldExpanded, 0),
            "explicit FoldAll must move hidden caret and anchor to a visible header without reopening folds");
    const auto caretY = editor->Send(PointYFromPosition, 0, editor->Send(GetCurrentPos));
    Require(caretY >= 0 && caretY < editor->GetClientSize().y,
            "repaired caret must remain inside the visible viewport");
    NativeSearch::Command(frame, allLevels);
    std::puts("PASS: explicit FoldAll repairs hidden selection endpoints and keeps the caret on screen");
}
void HiddenLineSelection(EditorControl* editor, const std::string& source) {
    using enum Scintilla::Message;
    constexpr auto lines = std::to_underlying(Scintilla::SelectionMode::Lines);
    const auto hidden = editor->Send(PositionFromLine, 2) + 4;
    const auto outside = editor->Send(PositionFromLine, 6);
    const auto end = editor->Send(GetLineEndPosition, 6);
    for (const bool reverse : {false, true}) {
        editor->Send(SetSel, reverse ? hidden + 2 : hidden, reverse ? hidden : hidden + 2);
        editor->Send(ChangeSelectionMode, lines);
        Require(editor->Send(GetSelectionStart) == editor->Send(PositionFromLine, 2) &&
                    editor->Send(GetSelectionEnd) == editor->Send(GetLineEndPosition, 2),
                "only the body line is selected before folding");
        ExplicitContractAll(editor);
        Require(!editor->Send(GetLineVisible, 2) && editor->Send(GetSelectionEmpty) && !editor->Send(GetCurrentPos) &&
                    editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Stream),
                "folding a whole body line must not select its previously unselected header");
        editor->Send(FoldAll, std::to_underlying(Scintilla::FoldAction::Expand));
        editor->Send(SetSel, reverse ? end : hidden, reverse ? hidden : end);
        editor->Send(ChangeSelectionMode, lines);
        ExplicitContractAll(editor);
        Require(editor->Send(GetSelectionMode) == lines && editor->Send(GetAnchor) == (reverse ? end : outside) &&
                    editor->Send(GetCurrentPos) == (reverse ? outside : end),
                "partially folded line selections keep only the selected visible line in the original direction");
        editor->Send(FoldAll, std::to_underlying(Scintilla::FoldAction::Expand));
    }
    editor->Send(SetSel, 0, 0);
    Require(NativeSearch::Text(editor) == source && !editor->Send(GetModify) && !editor->Send(CanUndo),
            "repairing line selections preserves text and history");
}
void FoldHistory(EditorFrame* frame, int allLevels, const std::string& source) {
    auto* editor = frame->Editor();
    const auto append = [editor](const char* text) {
        using enum Scintilla::Message;
        editor->Send(BeginUndoAction);
        editor->Send(AppendText, std::char_traits<char>::length(text), reinterpret_cast<intptr_t>(text));
        editor->Send(EndUndoAction);
    };
    append("first");
    append("second");
    NativeSearch::Command(frame, wxID_UNDO);
    Require(editor->Send(Message::CanUndo) && editor->Send(Message::CanRedo) && editor->Send(Message::GetModify),
            "history fixture must have Undo, Redo and modified text");
    const auto revision = editor->DocumentRevision();
    NativeSearch::Command(frame, allLevels);
    NativeSearch::Command(frame, allLevels);
    Require(NativeSearch::Text(editor) == source + "first" && editor->DocumentRevision() == revision &&
                editor->Send(Message::GetModify) && editor->Send(Message::CanUndo) && editor->Send(Message::CanRedo),
            "fold commands must preserve dirty bytes, document revision and existing Undo/Redo");
    NativeSearch::Command(frame, wxID_UNDO);
    Require(NativeSearch::Text(editor) == source && !editor->Send(Message::GetModify),
            "Undo after folding must still reach the original save point");
    NativeSearch::Command(frame, wxID_REDO);
    NativeSearch::Command(frame, wxID_REDO);
    Require(NativeSearch::Text(editor) == source + "firstsecond",
            "Redo after folding must retain both original edits in order");
    std::puts("PASS: dirty bytes, document revision, save point and existing Undo/Redo survive folding");
}
void ScrolledFolds(EditorFrame* frame, int allLevels, const std::string& source) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    std::string scrolled;
    for (int block = 0; block < 30; ++block)
        scrolled += source;
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(scrolled.c_str()));
    Paint(editor);
    frame->SetClientSize(frame->FromDIP(wxSize(540, 300)));
    editor->Send(GotoPos, editor->Send(PositionFromLine, 198));
    editor->Send(SetFirstVisibleLine, 190);
    Paint(editor);
    ExplicitContractAll(editor);
    const auto current = editor->Send(GetCurrentPos);
    const auto currentLine = editor->Send(LineFromPosition, current);
    const auto y = editor->Send(PointYFromPosition, 0, current);
    Require(editor->Send(GetLineVisible, currentLine) && y >= 0 && y < editor->GetClientSize().y &&
                editor->Send(VisibleFromDocLine, 6) == 1 && editor->Send(DocLineFromVisible, 1) == 6 &&
                editor->Send(GetFirstVisibleLine) < editor->Send(GetLineCount),
            "scrolled explicit FoldAll must map display lines and keep the repaired caret on screen");
    NativeSearch::Command(frame, allLevels);
    AllVisible(editor);
    Require(editor->Send(VisibleFromDocLine, 198) == 198, "Expand All must restore the full document display mapping");
    std::puts("PASS: resized and scrolled commands retain visible caret and coherent display-line mapping");
}
void FoldToBlankLine(EditorControl* editor) {
    using enum Scintilla::Message;
    constexpr auto lines = std::to_underlying(Scintilla::SelectionMode::Lines);
    const std::string input = "void run() {\n  work();\n}\n\nnext();\n\nlast();\n";
    for (const bool reverse : {false, true}) {
        editor->Send(SetText, 0, reinterpret_cast<intptr_t>(input.c_str()));
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        const auto hidden = editor->Send(PositionFromLine, 1);
        const auto blank = editor->Send(PositionFromLine, 3);
        editor->Send(SetSel, reverse ? blank : hidden, reverse ? hidden : blank);
        editor->Send(ChangeSelectionMode, lines);
        ExplicitContractAll(editor);
        Require(editor->Send(GetSelectionMode) == lines && !editor->Send(GetLineVisible, 1) &&
                    editor->Send(GetLineVisible, 3) && editor->Send(GetAnchor) == blank &&
                    editor->Send(GetCurrentPos) == blank,
                "the selected blank row remains visible after folding");
        Require(editor->RemoveBlankLines(false) &&
                    NativeSearch::Text(editor) == "void run() {\n  work();\n}\nnext();\n\nlast();\n",
                "removing the remaining selected blank row must not remove unrelated empty lines");
        editor->Send(Undo);
        Require(NativeSearch::Text(editor) == input && !editor->Send(GetModify) && !editor->Send(CanUndo),
                "one Undo restores the selected blank row and save point");
        editor->Send(FoldAll, std::to_underlying(Scintilla::FoldAction::Expand));
    }
}
void FoldBeforePaint(EditorFrame* frame, const std::string& source) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    for (const bool level : {true, false}) {
        const int command = frame->GetMenuBar()->FindMenuItem("View", level ? "Current Level" : "Current Block");
        Require(command != wxNOT_FOUND, "current fold action exists");
        editor->Send(ClearAll);
        Paint(editor);
        editor->Send(AddText, source.size(), reinterpret_cast<intptr_t>(source.data()));
        editor->Send(SetSel, 0, 0);
        const auto revision = editor->DocumentRevision();
        NativeSearch::Command(frame, command);
        Require(!editor->Send(GetFoldExpanded, 0) && !editor->Send(GetLineVisible, 1) &&
                    (editor->Send(GetLineVisible, 4) != 0) == !level,
                level ? "Current Level finds peer headers before the first paint"
                      : "Current Block finds the new header before the first paint");
        Require(editor->DocumentRevision() == revision && NativeSearch::Text(editor) == source && editor->Send(CanUndo),
                "folding a pending edit keeps its text and history");
        NativeSearch::Command(frame, command);
        AllVisible(editor);
    }
}
void LanguageFoldCommands(EditorFrame* frame, int allLevels) {
    auto* editor = frame->Editor();
    struct LanguageFixture {
        const char* name;
        const char* source;
    };
    const std::array<LanguageFixture, 3> languages = {{
        {"C/C++", "void outer() {\n  if (true) {\n    call();\n  }\n}\n"},
        {"Python", "class Outer:\n    def inner(self):\n        call()\n    tail()\nafter()\n"},
        {"JSON", "{\n  \"items\": [\n    1,\n    2\n  ]\n}\n"},
    }};
    for (const auto& language : languages) {
        using enum Scintilla::Message;
        editor->Send(SetText, 0, reinterpret_cast<intptr_t>(language.source));
        TestSyntax::SelectScheme(frame, language.name, NativeSearch::Command);
        Paint(editor);
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        const bool capable = editor->Send(GetMarginWidthN, 2) > 0;
        Require(frame->GetMenuBar()->IsEnabled(allLevels) == capable,
                "fold command enablement must follow the selected language's folding capability");
        if (!capable) {
            std::println("SKIP: {} folding is not enabled in this integration revision", language.name);
            continue;
        }
        editor->Send(GotoPos, 0);
        NativeSearch::Command(frame, allLevels);
        Require(!editor->Send(GetFoldExpanded, 0) && !editor->Send(GetFoldExpanded, 1) &&
                    !editor->Send(GetLineVisible, 2),
                "every enabled language must support nested Collapse All");
        NativeSearch::Command(frame, allLevels);
        AllVisible(editor);
        Require(editor->Send(GetFoldExpanded, 0) && editor->Send(GetFoldExpanded, 1),
                "every enabled language must reset nested flags with Expand All");
        for (const char* noHeaders : {"plain_value\n", ""}) {
            editor->Send(SetText, 0, reinterpret_cast<intptr_t>(noHeaders));
            editor->Send(EmptyUndoBuffer);
            editor->Send(SetSavePoint);
            editor->Send(GotoPos, 0);
            Paint(editor);
            NativeSearch::Command(frame, allLevels);
            NativeSearch::Command(frame, allLevels);
            NativeSearch::Command(frame, allLevels);
            AllVisible(editor);
            Require(NativeSearch::Text(editor) == noHeaders && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                        editor->Send(GetCurrentPos) == 0,
                    "empty and header-free fold commands must be safe view-only no-ops");
        }
        std::println("PASS: {} nested, empty and header-free documents use native fold commands", language.name);
    }
    TestSyntax::SelectScheme(frame, "Plain Text", NativeSearch::Command);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame->GetMenuBar()->IsEnabled(allLevels),
            "Plain Text must retain the original preference-based native fold command gate");
    std::puts("PASS: native command enablement follows the folding preference in Plain Text");
}
class FoldAllApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        frame->ShowWithoutActivating();
        CallAfter([this, frame] {
            try {
                using enum Scintilla::Message;
                auto* editor = frame->Editor();
                const std::string source = "void outer() {\n  if (true) {\n    call();\n  }\n  tail();\n}\nafter();\n";
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>(source.c_str()));
                TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
                Paint(editor);
                editor->Send(EmptyUndoBuffer);
                editor->Send(SetSavePoint);
                editor->Send(GotoPos, 0);
                const int allLevels = frame->GetMenuBar()->FindMenuItem("View", "All Levels");
                Require(allLevels != wxNOT_FOUND, "native All Levels command must exist");
                NativeSearch::Command(frame, allLevels);
                Require(!editor->Send(GetFoldExpanded, 0) && !editor->Send(GetFoldExpanded, 1) &&
                            !editor->Send(GetLineVisible, 1) && !editor->Send(GetLineVisible, 2) &&
                            editor->Send(GetLineVisible, 6),
                        "Collapse All must contract both outer and nested lexer headers");
                NativeSearch::Command(frame, allLevels);
                AllVisible(editor);
                Require(editor->Send(GetFoldExpanded, 0) && editor->Send(GetFoldExpanded, 1),
                        "Expand All must reset every nested expansion flag");
                editor->Send(FoldLine, 1, static_cast<intptr_t>(std::to_underlying(Scintilla::FoldAction::Contract)));
                NativeSearch::RevealAllFolds(frame);
                AllVisible(editor);
                Require(editor->Send(GetFoldExpanded, 1), "Expand All must open individually collapsed folds");
                Require(NativeSearch::Text(editor) == source && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                            !editor->Send(CanRedo),
                        "repeated fold commands must preserve bytes, save point and empty history");
                std::puts("PASS: actual menu commands contract nested headers and expand every line repeatedly");
                HiddenCaret(frame, allLevels);
                HiddenLineSelection(editor, source);
                FoldHistory(frame, allLevels, source);
                ScrolledFolds(frame, allLevels, source);
                FoldToBlankLine(editor);
                FoldBeforePaint(frame, "void a() {\n  first();\n}\nvoid b() {\n  second();\n}\n");
                TestSyntax::SelectScheme(frame, "Python", NativeSearch::Command);
                FoldBeforePaint(frame, "def a():\n\n    first()\ndef b():\n    second()\n");
                LanguageFoldCommands(frame, allLevels);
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
wxIMPLEMENT_APP(FoldAllApp);
