#include "diagnostics/print.h"
#include "native_key_helpers.h"
#include "protected_style.h"
#include <print>
#include <array>
#include "file_helpers.h"
#include "settings/settings_store.h"
#include <fstream>
#include <utility>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void Menu(EditorFrame* frame, bool merge) {
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", merge ? "Merge Blank Lines" : "Remove Blank Lines");
    Require(id != wxNOT_FOUND, "Edit menu exposes Merge/Remove Blank Lines");
    NativeSearch::Command(frame, id);
}
void Range(EditorControl* editor, intptr_t anchor, intptr_t caret) {
    Require(editor->Send(Message::GetAnchor) == anchor && editor->Send(Message::GetCurrentPos) == caret,
            "blank-line deletion uses original core anchor/caret movement");
}
void WholeLines(EditorFrame* frame) {
    using enum Scintilla::Message;
    constexpr auto lines = std::to_underlying(Scintilla::SelectionMode::Lines);
    auto* editor = frame->Editor();
    for (const bool reverse : {false, true}) {
        for (const char* before : {"A\r \n\nB", "A\r \r\n\nB", "A\r \r\n\n\nB"}) {
            TestEditor::ResetStream(editor, before);
            const auto end = editor->Send(PositionFromLine, 2);
            editor->Send(SetSel, reverse ? end : 2, reverse ? 2 : end);
            editor->SelectLines();
            const auto outside = editor->Send(MarkerAdd, 3, 0);
            const auto expected = std::string("A\r\n") + (before + end);
            editor->RemoveBlankLines(true);
            Require(TestEditor::Text(editor) == expected && editor->Send(MarkerLineFromHandle, outside) == 2,
                    "merge preserves the next row and its bookmark");
            Require(editor->Send(GetSelectionMode) == lines && editor->Send(GetAnchor) == 3 &&
                        editor->Send(GetCurrentPos) == 3,
                    "merge leaves the surviving empty row selected");
            editor->Send(Clear);
            Require(TestEditor::Text(editor) == std::string("A\r\n") + (before + end + 1),
                    "clearing the merged row cannot delete the next unselected row");
            editor->Send(Undo);
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before && editor->Send(MarkerLineFromHandle, outside) == 3,
                    "undo both operations without moving the outside bookmark");
            editor->Send(MarkerDeleteHandle, outside);
        }
    }
    for (const bool reverse : {false, true}) {
        constexpr auto before = "A\nB\n \nC\nD";
        TestEditor::ResetStream(editor, before, reverse ? 5 : 2, reverse ? 2 : 5);
        editor->SelectLines();
        Menu(frame, false);
        Require(TestEditor::Text(editor) == "A\nB\nC\nD", "remove the selected trailing blank row");
        editor->Send(Clear);
        Require(TestEditor::Text(editor) == "A\nC\nD", "Delete cannot consume the unselected row after the blanks");
        editor->Send(Undo);
        Range(editor, reverse ? 3 : 2, reverse ? 2 : 3);
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo), "undo both row edits separately");
        editor->Send(Redo);
        Range(editor, reverse ? 3 : 2, reverse ? 2 : 3);
    }
    TestEditor::ResetStream(editor, "A\r \n\nC", 2, 3);
    editor->SelectLines();
    Menu(frame, false);
    Require(TestEditor::Text(editor) == "A\r\n\nC" &&
                editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Stream) &&
                !editor->Send(GetMoveExtendsSelection),
            "removing every selected row leaves a normal caret before the unselected blank");
    Range(editor, 3, 3);
    editor->Send(Undo);
    Require(editor->Send(GetSelectionMode) == lines && !editor->Send(CanUndo), "Undo restores the selected blank row");
    editor->Send(Redo);
    Range(editor, 3, 3);
    // The pinned stream result "A\r\nB" loses the unselected LF row.
    for (const auto [anchor, caret] : {std::pair{2, 2}, std::pair{2, 4}, std::pair{4, 2}}) {
        TestEditor::ResetStream(editor, "A\r \n\nB", anchor, caret);
        if (anchor == caret) editor->SelectLines();
        const auto eol = editor->Send(GetEOLMode);
        const auto encoding = frame->DocumentEncoding();
        Menu(frame, false);
        Require(TestEditor::Text(editor) == "A\r\n\nB", "removal keeps the unselected empty line after a CR");
        Require(editor->Send(GetModify) && editor->Send(GetEOLMode) == eol && frame->DocumentEncoding() == encoding,
                "removing selected blanks preserves EOL mode and encoding");
        if (anchor != caret) Range(editor, 3, 3);
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "A\r \n\nB" && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "undo restores the selected blanks and save point");
        if (anchor != caret) Range(editor, anchor, caret);
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == "A\r\n\nB", "redo preserves the following empty line");
        if (anchor != caret) Range(editor, 3, 3);
    }
    for (const bool merge : {false, true}) {
        for (const auto [anchor, caret] : {std::pair{2, 2}, std::pair{2, 3}, std::pair{3, 2}}) {
            constexpr auto before = "A\n\n\nB\n\n\nC";
            TestEditor::ResetStream(editor, before, anchor, caret);
            editor->SelectLines();
            Require(editor->Send(GetSelectionMode) == lines, "whole-line selection on empty lines");
            Menu(frame, merge);
            if (merge && anchor == caret) {
                Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo),
                        "merging a single selected blank line leaves other runs alone");
                continue;
            }
            const auto after = merge || anchor == caret ? "A\n\nB\n\n\nC" : "A\nB\n\n\nC";
            Require(TestEditor::Text(editor) == after, "only selected whole blank lines are processed");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo), "undo whole blank lines once");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == after, "redo changes only selected blank lines");
        }
    }
}
void Fixtures(EditorFrame* frame) {
    auto* editor = frame->Editor();
    struct Fixture {
        const char* name;
        const char* before;
        bool merge;
        intptr_t anchor;
        intptr_t caret;
        const char* after;
        intptr_t resultAnchor;
        intptr_t resultCaret;
    };
    // Literal outcomes of pinned EditRemoveBlankLines, including its final-line exception.
    const std::array<Fixture, 16> fixtures = {{
        {"merge retains the last empty line after CR", "A\r \r\n\nB", true, 0, 0, "A\r\n\nB", 0, 0},
        {"merge retains one empty line and leaves the next run alone", "A\r \n\nB\n \n\nC", true, 0, 9,
         "A\r\n\nB\n \n\nC", 0, 8},
        {"merge keeps final blank whitespace and EOL", "A\n \r\n\t\rB", true, 4, 4, "A\n\t\rB", 2, 2},
        {"remove whole document from caret", "A\n \r\n\t\rB", false, 4, 4, "A\nB", 2, 2},
        {"merge leading, interior, trailing runs", " \n\t\nA\n\n \r\nB\n \n\t", true, 0, 0, "\t\nA\n \r\nB\n\t", 0, 0},
        {"remove leading, interior, trailing runs", " \n\t\nA\n\n \r\nB\n \n\t", false, 0, 0, "A\nB\n", 0, 0},
        {"partial first line is excluded, partial last included", " \t\n\nA\n \t\n\nZ", false, 1, 7, " \t\nA\n\nZ", 1,
         5},
        {"reverse stream selection tracks the same deletions", " \t\n\nA\n \t\n\nZ", false, 7, 1, " \t\nA\n\nZ", 5, 1},
        {"selection ending at nonfinal line start excludes it", "A\n \n\t\nZ", false, 2, 4, "A\n\t\nZ", 2, 2},
        {"selection ending at final line start includes it", "A\n \n\t", false, 2, 4, "A\n", 2, 2},
        {"merge final-line endpoint keeps unterminated whitespace", "A\n \n\t", true, 2, 4, "A\n\t", 2, 2},
        {"merge keeps final zero-length logical line", "A\n\n", true, 0, 0, "A\n", 0, 0},
        {"remove final zero-length logical line preserves preceding EOL", "A\n\n", false, 0, 0, "A\n", 0, 0},
        {"merge entire blank document", "\n\n", true, 0, 0, "", 0, 0},
        {"remove entire whitespace document", " \r\n\t", false, 0, 0, "", 0, 0},
        {"other whitespace bytes are ordinary text", "\v\n\f\n\x{c2}\x{a0}\n \t\n\nZ", false, 0, 0,
         "\v\n\f\n\x{c2}\x{a0}\nZ", 0, 0},
    }};
    for (const auto& fixture : fixtures) {
        using enum Scintilla::Message;
        TestEditor::ResetStream(editor, fixture.before, fixture.anchor, fixture.caret);
        const auto eol = editor->Send(GetEOLMode);
        const auto encoding = frame->DocumentEncoding();
        Menu(frame, fixture.merge);
        if (TestEditor::Text(editor) != fixture.after) std::println(stderr, "Fixture: {}", fixture.name);
        Require(TestEditor::Text(editor) == fixture.after, fixture.name);
        Range(editor, fixture.resultAnchor, fixture.resultCaret);
        Require(editor->Send(CanUndo) && editor->Send(GetModify),
                "blank-line changes have undo history and leave save point");
        Require(editor->Send(GetEOLMode) == eol && frame->DocumentEncoding() == encoding,
                "blank-line edits preserve current EOL mode and encoding");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == fixture.before && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "one Undo restores all blank runs and the original save point");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == fixture.after && editor->Send(GetModify),
                "one Redo restores the complete blank-line operation");
        Range(editor, fixture.resultAnchor, fixture.resultCaret);
        std::println("PASS: {}, selection, one-step Undo/Redo and save point", fixture.name);
    }
}
void NoChange(EditorFrame* frame) {
    auto* editor = frame->Editor();
    for (const bool merge : {false, true}) {
        constexpr auto mixed = "A\n\n\nword";
        TestEditor::ResetStream(editor, mixed, 4, 8);
        editor->Send(Message::AddSelection, 0, 0);
        Menu(frame, merge);
        Require(TestEditor::Text(editor) == mixed && !editor->Send(Message::CanUndo) &&
                    editor->Send(Message::GetSelections) == 2,
                "an empty main range cannot remove blank lines outside the selection");
    }
    struct Fixture {
        const char* before;
        bool merge;
        intptr_t anchor;
        intptr_t caret;
    };
    const std::array<Fixture, 8> fixtures = {{
        {"", true, 0, 0},
        {"", false, 0, 0},
        {"A\n", true, 0, 0},
        {"A\n", false, 0, 0},
        {"A\n \nB\n\t", true, 3, 3},
        {"A\nB", false, 2, 0},
        {"\t \nA", false, 1, 2},
        {"A\n \n\t\nZ", true, 2, 4},
    }};
    for (const auto& fixture : fixtures) {
        using enum Scintilla::Message;
        TestEditor::ResetStream(editor, fixture.before, fixture.anchor, fixture.caret);
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        editor->Send(SetSel, fixture.anchor, fixture.caret);
        Menu(frame, fixture.merge);
        Require(TestEditor::Text(editor) == fixture.before && !editor->Send(CanUndo) && editor->Send(CanRedo) &&
                    !editor->Send(GetModify),
                "unchanged blank-line operations retain clean history and pending redo");
        Range(editor, fixture.anchor, fixture.caret);
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == std::string(fixture.before) + "!", "no-change retains usable redo");
    }
    std::puts("PASS: empty document, singleton merge, final logical line and excluded selection preserve redo");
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
void ProtectedRuns(EditorControl* editor) {
    using enum Scintilla::Message;
    TestEditor::ProtectedStyle style(editor);
    for (const bool merge : {true, false}) {
        constexpr auto before = "A\n \r\n\nB\n \n\nC";
        const auto after = merge ? "A\n \r\n\nB\n\nC" : "A\n \r\n\nB\nC";
        TestEditor::ResetStream(editor, before);
        style.Protect(4);
        editor->RemoveBlankLines(merge);
        Require(TestEditor::Text(editor) == after, "a protected LF preserves its blank run but allows later cleanup");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo), "undo restores the editable blank run");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == after, "redo preserves the protected run");
    }
    TestEditor::ResetStream(editor, "A\n \n\nB", 5, 2);
    style.Protect(4);
    editor->RemoveBlankLines(true);
    Require(TestEditor::Text(editor) == "A\n\nB", "merge may keep a protected final blank line");
}
void Protection(EditorFrame* frame) {
    auto* editor = frame->Editor();
    for (const bool merge : {true, false}) {
        using enum Scintilla::Message;
        {
            RectangleFeedback feedback;
            TestEditor::RequireThinRectangleUnchanged(
                editor, [&] { Menu(frame, merge); }, "blank-line deletion cannot span a cleared column");
            Require(feedback.count == 1, "blank-line commands warn for a thin rectangle");
        }
        TestEditor::ResetStream(editor, "A\n\n\nB", 4, 1);
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        editor->Send(SetSel, 4, 1);
        editor->Send(SetReadOnly, 1);
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        const int id = frame->GetMenuBar()->FindMenuItem("Edit", merge ? "Merge Blank Lines" : "Remove Blank Lines");
        Require(frame->GetMenuBar()->IsEnabled(id), "original blank-line menu stays enabled for read-only text");
        Menu(frame, merge);
        Require(TestEditor::Text(editor) == "A\n\n\nB" && !editor->Send(CanUndo) && !editor->Send(CanRedo) &&
                    !editor->Send(GetModify),
                "core rejects read-only blank-line deletions without changing history");
        Range(editor, 4, 1);
        for (const bool empty : {false, true}) {
            editor->Send(SetSelectionMode,
                         static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
            editor->Send(SetRectangularSelectionAnchor, 0);
            editor->Send(SetRectangularSelectionCaret, empty ? 0 : 4);
            RectangleFeedback feedback;
            Menu(frame, merge);
            Require(feedback.count == 1, "rectangle feedback precedes empty-selection and read-only handling");
            Require(TestEditor::Text(editor) == "A\n\n\nB" && !editor->Send(CanUndo) && !editor->Send(CanRedo) &&
                        !editor->Send(GetModify) && editor->Send(GetRectangularSelectionAnchor) == 0 &&
                        editor->Send(GetRectangularSelectionCaret) == (empty ? 0 : 4),
                    "rectangle retains bytes, endpoints, history, redo and save point");
        }
        // Pinned CanRedo reports availability, which is false while read-only.
        editor->Send(SetReadOnly, 0);
        Require(editor->Send(CanRedo), "read-only command and rectangle feedback preserve pending redo");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == "A\n\n\nB!", "pending redo remains usable after read-only protection");
    }
    TestEditor::ResetStream(editor, "");
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    for (const char* label : {"Merge Blank Lines", "Remove Blank Lines"})
        Require(frame->GetMenuBar()->IsEnabled(frame->GetMenuBar()->FindMenuItem("Edit", label)),
                "original menu has no document-length or selection gate");
    std::puts("PASS: original menu gates, read-only core protection and both rectangular-selection warnings");
}
void NativeAlt(EditorFrame* frame, bool merge, bool control = false, bool shift = false) {
#ifdef __WXMSW__
    auto* editor = frame->Editor();
    editor->SetFocus();
    wxYield();
    const bool handled = NativeSearch::WindowsShortcut(editor, merge ? 'B' : 'R',
                                                       {{VK_MENU, 0x80},
                                                        {VK_CONTROL, static_cast<BYTE>(control ? 0x80 : 0)},
                                                        {VK_SHIFT, static_cast<BYTE>(shift ? 0x80 : 0)}});
    Require(handled || control || shift, "native Alt+B/Alt+R accelerator is handled");
#else
    auto* editor = frame->Editor();
    bool received = false;
    wxEvtHandler observer;
    observer.Bind(wxEVT_KEY_UP, [&received, merge](wxKeyEvent& event) {
        if (event.GetKeyCode() == (merge ? 'B' : 'R')) received = true;
        event.Skip();
    });
    editor->PushEventHandler(&observer);
    struct RemoveObserver {
        explicit RemoveObserver(EditorControl* control) : editor(control) {}
        RemoveObserver(const RemoveObserver&) = delete;
        RemoveObserver& operator=(const RemoveObserver&) = delete;
        EditorControl* editor;
        ~RemoveObserver() { editor->PopEventHandler(false); }
    };
    RemoveObserver removeObserver{editor};
    NativeKeys::Shortcut(frame, merge ? 'B' : 'R', control, true, shift);
    Require(received, "actual private-display blank-line shortcut release reaches editor");
#endif
    wxYield();
}
void Shortcuts(EditorFrame* frame) {
    auto* editor = frame->Editor();
    for (const bool merge : {true, false}) {
        TestEditor::ResetStream(editor, "A\n \r\n\t\rB");
        NativeAlt(frame, merge);
        Require(TestEditor::Text(editor) == (merge ? "A\n\t\rB" : "A\nB"),
                "actual Alt+B/Alt+R routes to the matching blank-line mode");
        for (const auto [control, shift] : {std::pair{true, false}, std::pair{false, true}, std::pair{true, true}}) {
            TestEditor::ResetStream(editor, "A\n \r\n\t\rB");
            NativeAlt(frame, merge, control, shift);
            Require(TestEditor::Text(editor) == "A\n \r\n\t\rB" && !editor->Send(Message::CanUndo) &&
                        !editor->Send(Message::GetModify),
                    "additional Ctrl/Shift modifiers do not run blank-line operations");
        }
    }
    std::puts("PASS: native Alt+B/Alt+R and all additional Ctrl/Shift modifier combinations");
}
void SavedBytes(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const auto directory = TestFiles::TemporaryDirectory("wxnotepad-blank-lines");
    std::filesystem::create_directory(directory);
    struct Fixture {
        const char* name;
        FileEncoding encoding;
        std::string before;
        std::string merged;
        std::string removed;
    };
    const std::array<Fixture, 3> fixtures = {{
        {"utf8", FileEncoding::Utf8, "\x{ef}\x{bb}\x{bf} \r\n\t\n中文\r\n \t\r\n\nZ\n \t",
         "\x{ef}\x{bb}\x{bf}\t\n中文\r\n\nZ\n \t", "\x{ef}\x{bb}\x{bf}中文\r\nZ\n"},
        {"gbk", FileEncoding::Gbk, " \r\n\t\n\x{d6}\x{d0}\x{ce}\x{c4}\r\n \t\r\n\nZ\n \t",
         "\t\n\x{d6}\x{d0}\x{ce}\x{c4}\r\n\nZ\n \t", "\x{d6}\x{d0}\x{ce}\x{c4}\r\nZ\n"},
        {"utf16", FileEncoding::Utf16Le, std::string("\x{ff}\x{fe} \0\n\0\t\0\r\0\n\0A\0\n\0 \0\t\0", 20),
         std::string("\x{ff}\x{fe}\t\0\r\0\n\0A\0\n\0 \0\t\0", 16), std::string("\x{ff}\x{fe}\x{41}\0\n\0", 6)},
    }};
    for (const auto& fixture : fixtures) {
        for (const bool merge : {true, false}) {
            using enum SaveStatus;
            using enum Scintilla::Message;
            const auto path = directory / (std::string(fixture.name) + (merge ? "-merge.txt" : "-remove.txt"));
            TestFiles::WriteBytes(path, fixture.before);
            editor->Send(SetSavePoint);
            Require(frame->Open(wxString::FromUTF8(path.string()), fixture.encoding).status == OpenStatus::Opened,
                    "open independent blank-line encoding fixture through application");
            Menu(frame, merge);
            const auto& expected = merge ? fixture.merged : fixture.removed;
            Require(frame->Save().status == Saved && TestFiles::Bytes(path) == expected,
                    "blank-line Save preserves independent literal encoding, BOM and surviving EOL bytes");
            editor->Send(Undo);
            Require(frame->Save().status == Saved && TestFiles::Bytes(path) == fixture.before,
                    "one Undo and Save restore all independent original bytes");
            editor->Send(Redo);
            Require(frame->Save().status == Saved && TestFiles::Bytes(path) == expected,
                    "one Redo and Save restore all independent transformed bytes");
        }
    }
    std::filesystem::remove_all(directory);
    std::puts("PASS: independent UTF-8 BOM, GBK, UTF-16LE BOM saved bytes and Undo/Redo in both modes");
}
class BlankLinesApp final : public wxApp {
public:
    bool OnInit() override {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        settings_ = std::make_unique<SettingsStore>();
        settings_->values.warnLineEndings = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "private compositor must present the owned editor before native scenarios");
                WholeLines(frame);
                Fixtures(frame);
                NoChange(frame);
                ProtectedRuns(frame->Editor());
                Protection(frame);
                Shortcuts(frame);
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
wxIMPLEMENT_APP(BlankLinesApp);
