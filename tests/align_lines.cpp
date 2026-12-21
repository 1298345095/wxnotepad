#include "diagnostics/print.h"
#include "native_search_helpers.h"
#include <print>
#include "settings/settings_store.h"
#include "encoded_file_helpers.h"
#include <SciLexer.h>
#include <wx/radiobut.h>
#include <wx/eventfilter.h>
#include <wx/ffile.h>
#include <wx/msgdlg.h>
#include <array>
#include <chrono>
#include <functional>
#include <vector>
#include <utility>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void Left(EditorControl* editor) {
    using enum Scintilla::Message;
    TestEditor::ResetStream(editor, "b  c\n\nq", 5, 0);
    editor->SelectLines();
    editor->AlignLines(AlignmentMode::Left);
    Require(TestEditor::Text(editor) == "b c\n\nq", "align the selected lines");
    TestEditor::RequireSelection(editor, 5, 0, "alignment keeps the selected empty line in the reverse selection");
    const std::string binary("x  y\0z  w", 9);
    TestEditor::ResetStream(editor, "");
    editor->Send(AddText, binary.size(), reinterpret_cast<intptr_t>(binary.data()));
    editor->Send(SetSel, binary.size(), 0);
    editor->Send(SetSavePoint);
    editor->AlignLines(AlignmentMode::Left);
    Require(TestEditor::Text(editor) == std::string("x y\0z w", 7),
            "alignment preserves the embedded NUL and the words after it");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == binary && !editor->Send(GetModify),
            "one Undo restores the original binary line");
    TestEditor::ResetStream(editor, "  one   two  \r\n    three\nTAIL", 1, 18);
    Require(editor->AlignLines(AlignmentMode::Left) == AlignmentResult::Complete, "left alignment succeeds");
    Require(TestEditor::Text(editor) == "  one two\r\n  three\nTAIL",
            "left uses minimum indentation and whole selected lines");
    TestEditor::RequireSelection(editor, 0, 19, "left expands the forward selection to complete lines");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "  one   two  \r\n    three\nTAIL" && !editor->Send(CanUndo) &&
                !editor->Send(GetModify),
            "one Undo restores original bytes and save point");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == "  one two\r\n  three\nTAIL", "Redo restores left alignment");
    const char* joined = "a\r \t\nb   c\nout   side";
    TestEditor::ResetStream(editor, joined);
    editor->Send(SetSel, 0, editor->Send(PositionFromLine, 3));
    Require(editor->AlignLines(AlignmentMode::Left) == AlignmentResult::Complete &&
                TestEditor::Text(editor) == "a\r\nb c\nout   side",
            "joining CR and LF never applies alignment outside the selected lines");
    TestEditor::RequireSelection(editor, 0, 7, "alignment ends before the unselected line after a join");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == joined && !editor->Send(CanUndo), "one Undo restores the separate endings");
    editor->Send(Redo);
    TestEditor::RequireSelection(editor, 0, 7, "Redo selects only the aligned lines after a join");
}
void Right(EditorControl* editor) {
    TestEditor::ResetStream(editor, "  a   b \n    c d\n  12345678", 26, 1);
    Require(editor->AlignLines(AlignmentMode::Right) == AlignmentResult::Complete, "right alignment succeeds");
    Require(TestEditor::Text(editor) == "       a b\n       c d\n  12345678",
            "right uses original extra-space and indentation calculation");
    TestEditor::RequireSelection(editor, 32, 0,
                                 "right preserves reversed selection direction through unterminated last line");
}
void Center(EditorControl* editor) {
    TestEditor::ResetStream(editor, " a b c\n a\n 12345678", 0, 19);
    Require(editor->AlignLines(AlignmentMode::Center) == AlignmentResult::Complete, "center alignment succeeds");
    Require(TestEditor::Text(editor) == "  a  b c\n    a\n 12345678",
            "center inserts odd space at the original word midpoint and drops it for one word");
    TestEditor::RequireSelection(editor, 0, 24, "center selects through unterminated EOF");
}
void Justify(EditorControl* editor) {
    TestEditor::ResetStream(editor, " a b c\n 12345678", 0, 17);
    Require(editor->AlignLines(AlignmentMode::Justify) == AlignmentResult::Complete, "justification succeeds");
    Require(TestEditor::Text(editor) == " a  b   c\n 12345678",
            "justification puts remainder spaces into rightmost gaps");
    TestEditor::RequireSelection(editor, 0, 19, "justification selects whole lines");
}
void Paragraph(EditorControl* editor) {
    using enum AlignmentMode;
    TestEditor::ResetStream(editor, "a b\nc d\n\n12345678\none two", 0, 25);
    Require(editor->AlignLines(JustifyParagraph) == AlignmentResult::Complete, "paragraph justification succeeds");
    Require(TestEditor::Text(editor) == "a      b\nc d\n\n12345678\none two",
            "paragraph mode justifies continued lines and left-aligns short or exactly three-quarter final lines");
    TestEditor::ResetStream(editor, "123456789012\naaaa bbbbbb", 0, 24);
    editor->AlignLines(JustifyParagraph);
    Require(TestEditor::Text(editor) == "123456789012\naaaa  bbbbbb",
            "paragraph final line longer than three quarters is justified");
    TestEditor::ResetStream(editor, "a    b\n\ntail", 1, 5);
    editor->AlignLines(JustifyParagraph);
    Require(TestEditor::Text(editor) == "a    b\n\ntail",
            "single-line selection forces justification even at paragraph end");
    TestEditor::ResetStream(editor, "12345678\na b\nx y", 0, 13);
    editor->AlignLines(JustifyParagraph);
    Require(TestEditor::Text(editor) == "12345678\na      b\nx y",
            "paragraph continuation uses the actual next line outside selection");
}
template <typename Condition> void WaitFor(const Condition& condition, const char* message) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!condition() && std::chrono::steady_clock::now() < deadline) {
        wxYield();
        wxMilliSleep(10);
    }
    Require(condition(), message);
}
#ifndef __WXMSW__
class AlignmentKeyRelease final : public wxEventFilter {
public:
    explicit AlignmentKeyRelease(bool& released) : released_(released) { wxEvtHandler::AddFilter(this); }
    ~AlignmentKeyRelease() override { wxEvtHandler::RemoveFilter(this); }
    int FilterEvent(wxEvent& event) override {
        if (event.GetEventType() == wxEVT_KEY_UP && static_cast<wxKeyEvent&>(event).GetKeyCode() == 'J')
            released_ = true;
        return Event_Skip;
    }

private:
    bool& released_;
};
#endif
void NativeAltJ(EditorFrame* frame, bool& released) {
    auto* editor = frame->Editor();
    editor->SetFocus();
    wxYield();
#ifdef __WXMSW__
    released = true;
    Require(NativeSearch::WindowsShortcut(editor, 'J', {{VK_MENU, 0x80}, {VK_CONTROL, 0}, {VK_SHIFT, 0}}),
            "native Alt+J accelerator is handled");
#else
    wxString focusFile;
    Require(wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &focusFile), "Alt+J uses an isolated native display");
    {
        wxFFile file(focusFile, "wb");
        file.Write(frame->IsActive() ? "focus:wxnotepad" : "front:wxnotepad");
    }
    WaitFor(
        [&focusFile, frame, editor] {
            wxString pending;
            wxFFile file(focusFile, "rb");
            file.ReadAll(&pending);
            return pending.empty() && frame->IsActive() && editor->HasFocus();
        },
        "private display activates and focuses the owned editor");
    AlignmentKeyRelease observer(released);
    {
        wxFFile file(focusFile, "wb");
        file.Write("key:alt+j");
    }
    WaitFor([&released] { return released; }, "actual Alt+J key release reaches owned editor or dialog");
#endif
}
class AlignmentDialogDriver final : public wxModalDialogHook {
public:
    AlignmentDialogDriver(AlignmentMode expected, AlignmentMode chosen, int button, bool* released = nullptr)
        : expected_(expected), chosen_(chosen), button_(button), released_(released) {
        Register();
    }
    int Enter(wxDialog* dialog) override {
        if (dialog->GetTitle() != "Align Lines") return wxID_NONE;
        ++count;
        wxTheApp->CallAfter([this, dialog] {
            if (released_)
                WaitFor([this] { return *released_; }, "opening shortcut releases before the native dialog responds");
            const std::array<const char*, 5> names{"Left", "Right", "Center", "Justify", "Justify (Paragraph mode)"};
            bool valid = true;
            wxRadioButton* chosen = nullptr;
            for (size_t i = 0; i < names.size(); ++i) {
                auto* radio = wxDynamicCast(wxWindow::FindWindowByName(names[i], dialog), wxRadioButton);
                valid =
                    valid && radio && radio->GetValue() == (i == static_cast<size_t>(std::to_underlying(expected_)));
                if (i == static_cast<size_t>(std::to_underlying(chosen_))) chosen = radio;
            }
            observed = valid;
            if (chosen) {
#ifdef __WXMSW__
                SendMessageW(static_cast<HWND>(chosen->GetHandle()), BM_CLICK, 0, 0);
#elif defined(__WXGTK__)
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chosen->GetHandle()), TRUE);
#endif
            }
            if (beforeClick) beforeClick();
            NativeSearch::Click(dialog, button_);
        });
        return wxID_NONE;
    }
    bool observed = false;
    int count = 0;
    std::function<void()> beforeClick;

private:
    AlignmentMode expected_;
    AlignmentMode chosen_;
    int button_;
    bool* released_;
};
void Dialog(EditorFrame* frame, AlignmentMode expected, AlignmentMode chosen, int button, bool native = false) {
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", "Align Lines...");
    Require(id != wxNOT_FOUND, "Edit menu exposes original Align Lines dialog");
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame->GetMenuBar()->IsEnabled(id),
            "original alignment menu remains available for the current selection and protection state");
    bool released = false;
    AlignmentDialogDriver driver(expected, chosen, button, native ? &released : nullptr);
    if (native)
        NativeAltJ(frame, released);
    else
        NativeSearch::Command(frame, id);
    Require(driver.count == 1 && driver.observed,
            "native dialog exposes five exclusive choices and accepted-choice recall");
}
void NativeDialog(EditorFrame* frame) {
    using enum Scintilla::Message;
    using enum AlignmentMode;
    auto* editor = frame->Editor();
    TestEditor::ResetStream(editor, "a b\n12345678", 0, 12);
    Dialog(frame, Left, Right, wxID_CANCEL, true);
    Require(TestEditor::Text(editor) == "a b\n12345678" && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "Cancel preserves document state");
    Dialog(frame, Left, Right, wxID_OK);
    Require(TestEditor::Text(editor) == "     a b\n12345678", "native Right choice applies on OK");
    editor->Send(Undo);
    Dialog(frame, Right, Center, wxID_CANCEL);
    Require(TestEditor::Text(editor) == "a b\n12345678" && editor->Send(CanRedo) && !editor->Send(GetModify),
            "Cancel preserves previous accepted mode and pending Redo");
    Dialog(frame, Right, Left, wxID_OK);
    TestEditor::ResetStream(editor, "a  b\nc  d", 0, 4);
    AlignmentDialogDriver driver(Left, Left, wxID_OK);
    driver.beforeClick = [editor] { editor->Send(SetSel, 9, 5); };
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", "Align Lines..."));
    Require(driver.observed && TestEditor::Text(editor) == "a  b\nc  d" && !editor->Send(CanUndo) &&
                !editor->Send(GetModify),
            "Align Lines cannot edit a different selection after the dialog opens");
    TestEditor::RequireSelection(editor, 9, 5, "Align Lines preserves the new reverse selection");
}
class AlignmentFeedback final : public wxModalDialogHook {
public:
    AlignmentFeedback() { Register(); }
    int Enter(wxDialog* dialog) override {
        if (dialog->GetTitle() == "Align Lines") return wxID_NONE;
        if (auto* message = wxDynamicCast(dialog, wxMessageDialog)) messages.push_back(message->GetMessage());
        for (auto* window : wxTopLevelWindows) {
            if (auto* alignment = wxDynamicCast(window, wxDialog);
                alignment && alignment->GetTitle() == "Align Lines" && alignment->IsShown())
                alignmentVisible = true;
        }
        return wxID_OK;
    }
    std::vector<wxString> messages;
    bool alignmentVisible = false;
};
void NativeProtectionAndRecall(EditorFrame* frame) {
    using enum Scintilla::Message;
    using enum AlignmentMode;
    auto* editor = frame->Editor();
    AlignmentFeedback feedback;
    const auto rejected = "x  y\n" + std::string(1024, 'z');
    TestEditor::ResetStream(editor, rejected.c_str(), 1028, 1);
    Dialog(frame, Left, Right, wxID_OK);
    Require(feedback.messages.size() == 1 &&
                feedback.messages[0] == "This operation can't be performed (lines too long)." &&
                !feedback.alignmentVisible && TestEditor::Text(editor) == rejected && !editor->Send(CanUndo),
            "oversized input gives original feedback after the native choice dialog closes");
    TestEditor::RequireSelection(editor, 1029, 0,
                                 "native oversized path repairs selection despite rejected transformation");
    TestEditor::ResetStream(editor, "a b\nc d");
    editor->Send(SetRectangularSelectionAnchor, 0);
    editor->Send(SetRectangularSelectionCaret, 6);
    Dialog(frame, Right, Center, wxID_OK);
    Require(feedback.messages.size() == 2 &&
                feedback.messages[1] == "This operation can't be performed within a rectangular selection." &&
                !feedback.alignmentVisible && TestEditor::Text(editor) == "a b\nc d" &&
                editor->Send(SelectionIsRectangle) && editor->Send(GetRectangularSelectionAnchor) == 0 &&
                editor->Send(GetRectangularSelectionCaret) == 6,
            "rectangle keeps endpoints and gives original warning after dialog closes");
    TestEditor::ResetStream(editor, "a   b\nlongword", 1, 12);
    editor->Send(SetReadOnly, 1);
    Dialog(frame, Center, Justify, wxID_OK);
    Require(TestEditor::Text(editor) == "a   b\nlongword" && !editor->Send(CanUndo) && !editor->Send(GetModify) &&
                feedback.messages.size() == 2,
            "read-only native OK retains text, history and save point");
    TestEditor::RequireSelection(editor, 0, 14, "read-only native alignment repairs selection");
    const std::array<const char*, 5> results{"a b c\n12345678", "   a b c\n12345678", " a  b c\n12345678",
                                             "a  b   c\n12345678", "a  b   c\n12345678"};
    auto recalled = Justify;
    for (size_t i = 0; i < results.size(); ++i) {
        TestEditor::ResetStream(editor, "a b c\n12345678", 0, 14);
        const auto choice = static_cast<AlignmentMode>(i);
        Dialog(frame, recalled, choice, wxID_OK);
        Require(TestEditor::Text(editor) == results[i] && editor->Send(CanUndo),
                "every native radio choice invokes its original alignment mode");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "a b c\n12345678" && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "every native choice is one Undo group");
        recalled = choice;
    }
    editor->Send(SetSavePoint);
    Require(frame->NewDocument(), "new document opens in the current frame");
    Dialog(frame, JustifyParagraph, Right, wxID_CANCEL);
    Require(TestEditor::Text(editor).empty() && !editor->Send(CanUndo),
            "empty document keeps alignment menu available and accepted recall survives New");
    auto* other = new EditorFrame;
    other->Show();
    Dialog(other, Left, Center, wxID_CANCEL);
    other->Destroy();
}
void OriginalEdges(EditorControl* editor) {
    using enum Scintilla::Message;
    editor->SetIndentationWidths(4, 4);
    editor->Send(SetUseTabs, 0);
    TestEditor::ResetStream(editor, "\t😀\t中  \r\n  a b\nLONGEST\rx", 28, 1);
    const auto eol = editor->Send(GetEOLMode);
    editor->AlignLines(AlignmentMode::Right);
    Require(TestEditor::Text(editor) == "      😀 中\r\n      a b\n  LONGEST\r        x",
            "right alignment measures supplementary characters in editor columns and retains mixed EOLs");
    TestEditor::RequireSelection(editor, 45, 0, "Unicode reversed partial selection expands through unterminated EOF");
    Require(editor->Send(GetEOLMode) == eol, "alignment preserves insertion EOL mode");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "\t😀\t中  \r\n  a b\nLONGEST\rx" && !editor->Send(CanUndo) &&
                !editor->Send(GetModify),
            "mixed-EOL right alignment has one Undo");
    TestEditor::RequireSelection(editor, 28, 1, "Undo restores original partial reversed endpoints");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == "      😀 中\r\n      a b\n  LONGEST\r        x",
            "mixed-EOL Redo restores literal bytes");
    TestEditor::RequireSelection(editor, 45, 0, "Redo restores the expanded reverse selection");
    TestEditor::ResetStream(editor, "😀 😀\n123", 0, 13);
    editor->AlignLines(AlignmentMode::Justify);
    Require(TestEditor::Text(editor) == "😀 😀\n123", "justification keeps the separator between supplementary words");
    TestEditor::ResetStream(editor, "x  y\nz   w", 1, 1);
    editor->AlignLines(AlignmentMode::Left);
    Require(TestEditor::Text(editor) == "x y\nz   w", "an empty stream selection aligns only its current logical line");
    TestEditor::RequireSelection(editor, 0, 4, "caret alignment selects its current complete line");
    editor->SetIndentationWidths(8, 8);
    editor->Send(SetUseTabs, 1);
    TestEditor::ResetStream(editor, "\t a   b\n        x\n", 0, 18);
    editor->AlignLines(AlignmentMode::Left);
    Require(TestEditor::Text(editor) == "\ta b\n\tx\n",
            "effective tab width and core indentation policy produce original Tab indentation");
    editor->SetIndentationWidths(4, 4);
    editor->Send(SetUseTabs, 0);

    TestEditor::ResetStream(editor,
                            "  a\x{c2}\x{a0}"
                            "b   c\n    中\nOUTSIDE",
                            1, 19);
    editor->AlignLines(AlignmentMode::Left);
    Require(TestEditor::Text(editor) == "  a\x{c2}\x{a0}"
                                        "b c\n  中\nOUTSIDE",
            "only ASCII spaces and Tabs split words; a next-line-start endpoint excludes its line");
    TestEditor::RequireSelection(editor, 0, 15, "excluded next line starts immediately after repaired selection");
    TestEditor::ResetStream(editor, "  \n\t\n", 0, 5);
    editor->AlignLines(AlignmentMode::Left);
    Require(TestEditor::Text(editor) == "\n\n", "space-only and Tab-only lines are emptied");
    TestEditor::RequireSelection(editor, 0, 2, "blank-line transformation retains whole-line selection");
    TestEditor::ResetStream(editor, "a   b\nlongword\nc  d", 1, 4);
    editor->Send(AddSelection, 18, 15);
    editor->Send(SetMainSelection, 0);
    editor->AlignLines(AlignmentMode::Left);
    Require(TestEditor::Text(editor) == "a b\nlongword\nc  d" && editor->Send(GetSelections) == 1,
            "alignment uses the main stream selection and performs original single-selection repair");
    TestEditor::RequireSelection(editor, 0, 4, "main selection expands only its own logical line");
}
void HistoryAndProtection(EditorControl* editor) {
    using enum Scintilla::Message;
    using enum AlignmentMode;
    constexpr int locked = 60;
    const auto lexer = editor->Send(GetLexer);
    editor->Send(SetLexer, SCLEX_CONTAINER);
    editor->Send(StyleSetChangeable, locked, 0);
    editor->Send(TextHeight);
    for (const auto mode : {Left, Right, Center, Justify, JustifyParagraph}) {
        TestEditor::ResetStream(editor, "  a   b\nlast  word", 10, 2);
        editor->Send(StartStyling, 13);
        editor->Send(SetStyling, 1, locked);
        editor->AlignLines(mode);
        Require(TestEditor::Text(editor) == "  a   b\nlast  word" && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "a protected space beyond the endpoint blocks alignment before the first row changes");
        TestEditor::RequireSelection(editor, 10, 2, "rejected alignment preserves the reversed selection");
    }
    editor->Send(StyleSetChangeable, locked, 1);
    editor->Send(SetLexer, lexer);
    TestEditor::RequireThinRectangleUnchanged(
        editor,
        [&] {
            Require(editor->AlignLines(Left) == AlignmentResult::RectangularSelection,
                    "alignment rejects a thin rectangle");
        },
        "alignment preserves thin rectangular carets");
    TestEditor::ResetStream(editor, "a b\nc d", 1, 6);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
    editor->Send(SetSel, 1, 6);
    const auto beforeRevision = editor->DocumentRevision();
    editor->AlignLines(Left);
    Require(TestEditor::Text(editor) == "a b\nc d" && editor->Send(CanUndo) && !editor->Send(CanRedo) &&
                editor->Send(GetModify) && editor->DocumentRevision() > beforeRevision,
            "equal-byte target replacement retains original history, revision and save-point behavior");
    TestEditor::RequireSelection(editor, 0, 7, "unchanged bytes still receive whole-line selection repair");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "a b\nc d" && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "equal-byte replacement is one Undo group returning to save point");
    for (const auto mode : {Left, Right, Center, Justify, JustifyParagraph}) {
        TestEditor::ResetStream(editor, "  a   b\nlongword", 1, 14);
        editor->Send(SetReadOnly, 1);
        const auto revision = editor->DocumentRevision();
        Require(editor->AlignLines(mode) == AlignmentResult::Complete &&
                    TestEditor::Text(editor) == "  a   b\nlongword" && !editor->Send(CanUndo) &&
                    !editor->Send(GetModify) && editor->DocumentRevision() == revision,
                "original core protects read-only text for every alignment mode");
        TestEditor::RequireSelection(editor, 0, 16, "read-only command retains original selection repair");
    }
    TestEditor::ResetStream(editor, "a b\nc d", 0, 2);
    editor->Send(SetRectangularSelectionAnchor, 0);
    editor->Send(SetRectangularSelectionCaret, 6);
    const auto revision = editor->DocumentRevision();
    Require(editor->AlignLines(Left) == AlignmentResult::RectangularSelection &&
                TestEditor::Text(editor) == "a b\nc d" && editor->Send(SelectionIsRectangle) &&
                editor->Send(GetRectangularSelectionAnchor) == 0 && editor->Send(GetRectangularSelectionCaret) == 6 &&
                !editor->Send(CanUndo) && editor->DocumentRevision() == revision,
            "rectangle rejects before text, selection or history changes");
    TestEditor::ResetStream(editor, "");
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
    const auto emptyRevision = editor->DocumentRevision();
    editor->AlignLines(Left);
    Require(TestEditor::Text(editor).empty() && !editor->Send(CanUndo) && editor->Send(CanRedo) &&
                !editor->Send(GetModify) && editor->DocumentRevision() == emptyRevision,
            "empty alignment preserves pending Redo, revision and save point");
}
void BufferBoundary(EditorControl* editor) {
    using enum Scintilla::Message;
    const std::string accepted = "x  y\n" + std::string(1023, 'z');
    TestEditor::ResetStream(editor, accepted.c_str(), 1, 1027);
    Require(editor->AlignLines(AlignmentMode::Left) == AlignmentResult::Complete &&
                TestEditor::Text(editor) == "x y\n" + std::string(1023, 'z'),
            "original boundary accepts trimmed column 1023 without wrapping");
    TestEditor::RequireSelection(editor, 0, 1027, "accepted boundary repairs selection");
    const auto crlf = std::string(1023, 'a') + "\r\nx  y";
    TestEditor::ResetStream(editor, crlf.c_str(), 0, 1029);
    Require(editor->AlignLines(AlignmentMode::Left) == AlignmentResult::Complete &&
                TestEditor::Text(editor) == std::string(1023, 'a') + "\r\nx y",
            "fixed UTF-16 input boundary includes CRLF while trimmed column 1023 remains accepted");
    const std::string rejected = "x  y\n" + std::string(1024, 'z');
    TestEditor::ResetStream(editor, rejected.c_str(), 1028, 1);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
    editor->Send(SetSel, 1028, 1);
    const auto revision = editor->DocumentRevision();
    Require(editor->AlignLines(AlignmentMode::Left) == AlignmentResult::LinesTooLong &&
                TestEditor::Text(editor) == rejected && !editor->Send(CanUndo) && editor->Send(CanRedo) &&
                !editor->Send(GetModify) && editor->DocumentRevision() == revision,
            "column 1024 rejects the complete transformation and preserves pending Redo");
    TestEditor::RequireSelection(editor, 1029, 0,
                                 "original rejected boundary still repairs reversed partial selection");
    std::string wide;
    for (int i = 0; i < 600; ++i)
        wide += "😀";
    wide += "  x";
    TestEditor::ResetStream(editor, wide.c_str());
    Require(editor->AlignLines(AlignmentMode::Left) == AlignmentResult::Complete && TestEditor::Text(editor) == wide &&
                !editor->Send(CanUndo),
            "original failed UTF-16 conversion skips a line above 1024 units despite lower core columns");
    // The incomplete prefix contributes one UTF-16 unit. Its following
    // emoji, spaces and line break must still count toward the buffer limit.
    const std::string fits = "\xe2\x82😀";
    const auto oversized = std::string("\xe2") + std::string(1024, ' ');
    const auto mixed = fits + std::string(1020, ' ') + "\n" + oversized;
    TestEditor::ResetStream(editor, mixed.c_str(), static_cast<intptr_t>(mixed.size()), 0);
    Require(editor->AlignLines(AlignmentMode::Left) == AlignmentResult::Complete, "align short visible lines");
    const auto actual = TestEditor::Text(editor);
    if (actual != fits + "\n" + oversized)
        std::println(stderr, "alignment first line bytes {}, second line bytes {}", actual.find('\n'),
                     actual.size() - actual.find('\n') - 1);
    Require(actual == fits + "\n" + oversized,
            "align the 1024-unit line and skip the 1025-unit line without changing malformed bytes");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == mixed && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "Undo restores all bytes at both UTF-16 boundaries");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == actual, "Redo retains both UTF-16 boundary decisions");
    const auto trailing = "a  b" + std::string(8192, ' ');
    TestEditor::ResetStream(editor, trailing.c_str());
    Require(editor->AlignLines(AlignmentMode::Left) == AlignmentResult::Complete &&
                TestEditor::Text(editor) == trailing && !editor->Send(CanUndo),
            "a short visible line with oversized trailing blanks is skipped intact");
    const auto spaces = std::string(1100, ' ');
    TestEditor::ResetStream(editor, spaces.c_str());
    Require(editor->AlignLines(AlignmentMode::Left) == AlignmentResult::Complete && TestEditor::Text(editor).empty(),
            "space-only line does not enter the nonblank column limit");
}
#ifdef __WXMSW__
void NativeBufferBoundary(EditorFrame* frame, const std::filesystem::path& path) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    DocumentSession document(editor);
    TestFiles::WriteBytes(path, "seed");
    const EncodingChoice nativeGbk(FileEncoding::Gbk, false, true);
    Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path), nativeGbk}).status == OpenStatus::Opened,
            "open a native GBK document");
    const std::string firstPadding(1022, ' ');
    const std::string lastPadding(1023, ' ');
    TestFiles::WriteBytes(path, "\xe2\n\x82\n\x81" + firstPadding + "\n\x81\n\x81" + lastPadding);
    Require(document.Load(DocumentLoad::ReloadLargeFileMode{}).status == OpenStatus::Opened,
            "reload isolated native bytes");
    editor.Send(DeleteRange, 7 + firstPadding.size(), 1);
    editor.Send(DeleteRange, 3, 1);
    editor.Send(DeleteRange, 1, 1);
    // The first run looks like a single UTF-8 scalar but takes two GBK units.
    // The second looks like two malformed UTF-8 bytes but takes one GBK unit.
    const auto first = "\xe2\x82\x81" + firstPadding + "\n";
    const auto before = first + "\x81\x81" + lastPadding;
    const auto after = first + "\x81\x81";
    const auto second = static_cast<intptr_t>(first.size());
    const NativeByteRanges raw{{0, 3}, {second, second + 2}};
    Require(TestEditor::Text(&editor) == before && *editor.RawNativeBytes() == raw, "join two native byte runs");
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSavePoint);
    editor.Send(SelectAll);
    Require(editor.AlignLines(AlignmentMode::Left) == AlignmentResult::Complete, "align short visible native lines");
    const auto actual = TestEditor::Text(&editor);
    if (actual != after)
        std::println(stderr, "native alignment first line bytes {}, second line bytes {}", actual.find('\n'),
                     actual.size() - actual.find('\n') - 1);
    Require(actual == after && *editor.RawNativeBytes() == raw, "skip 1025 native units and align 1024 native units");
    editor.Send(Undo);
    Require(TestEditor::Text(&editor) == before && *editor.RawNativeBytes() == raw && !editor.Send(GetModify),
            "Undo restores both native runs and original whitespace");
    editor.Send(Redo);
    Require(document.Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == after,
            "Redo and Save preserve both runs of native bytes");

    const auto check = [&](AlignmentMode mode, std::string_view reference, const std::string& expected,
                           intptr_t padding) {
        TestFiles::WriteBytes(path, "\x81\n\x81 x\n" + std::string(reference));
        Require(document.Load(DocumentLoad::ReloadLargeFileMode{}).status == OpenStatus::Opened,
                "load isolated GBK leads for alignment");
        editor.Send(DeleteRange, 1, 1);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SelectAll);
        Require(editor.AlignLines(mode) == AlignmentResult::Complete && TestEditor::Text(&editor) == expected &&
                    *editor.RawNativeBytes() == NativeByteRanges{{padding, padding + 2}},
                "alignment counts a joined GBK pair as one column and keeps the word separator");
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == "\x81\x81 x\n" + std::string(reference) &&
                    *editor.RawNativeBytes() == NativeByteRanges{{0, 2}},
                "Undo restores spacing and native character boundaries");
        editor.Send(Redo);
        Require(document.Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == expected,
                "Redo and Save keep native alignment bytes");
    };
    check(AlignmentMode::Justify, "123", "\x81\x81 x\n123", 0);
    check(AlignmentMode::Right, "12345", "  \x81\x81 x\n12345", 2);
    check(AlignmentMode::Center, "12345", " \x81\x81 x\n12345", 1);
}
#endif
void SavedBytes(EditorFrame* frame) {
    using namespace std::string_literals;
    const auto directory = TestFiles::TemporaryDirectory("align-lines");
    std::filesystem::create_directory(directory);
    const std::array<TestFiles::EncodedFixture, 3> fixtures = {{
        {"utf8", FileEncoding::Utf8, "\x{ef}\x{bb}\x{bf}  中   文\r\n    x\n", "\x{ef}\x{bb}\x{bf}  中 文\r\n  x\n"},
        {"gbk", FileEncoding::Gbk, "  \x{d6}\x{d0}   \x{ce}\x{c4}\r\n    x\n", "  \x{d6}\x{d0} \x{ce}\x{c4}\r\n  x\n"},
        {"utf16", FileEncoding::Utf16Le,
         "\x{ff}\x{fe} \0 \0\x{2d}\x{4e} \0 \0 \0\x{87}\x{65}\r\0\n\0 \0 \0 \0 \0x\0\n\0"s,
         "\x{ff}\x{fe} \0 \0\x{2d}\x{4e} \0\x{87}\x{65}\r\0\n\0 \0 \0x\0\n\0"s},
    }};
    for (const auto& fixture : fixtures) {
        const auto path = directory / (std::string(fixture.name) + ".txt");
        TestFiles::WriteBytes(path, fixture.before);
        frame->Editor()->Send(Message::SetSavePoint);
        Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened,
                "opens original encoded alignment fixture");
        frame->Editor()->Send(Message::SelectAll);
        frame->Editor()->AlignLines(AlignmentMode::Left);
        TestFiles::RequireSavedUndoRedo(frame, path, fixture,
                                        {"aligned document saves exact independent encoded bytes",
                                         "Undo saves original encoded bytes", "Redo saves aligned encoded bytes"});
    }
#ifdef __WXMSW__
    NativeBufferBoundary(frame, directory / "native-gbk.txt");
#endif
    std::filesystem::remove_all(directory);
}
class AlignmentApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        settings_->values.warnLineEndings = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        CallAfter([this, frame] {
            try {
                Left(frame->Editor());
                Right(frame->Editor());
                Center(frame->Editor());
                Justify(frame->Editor());
                Paragraph(frame->Editor());
                NativeDialog(frame);
                NativeProtectionAndRecall(frame);
                OriginalEdges(frame->Editor());
                HistoryAndProtection(frame->Editor());
                BufferBoundary(frame->Editor());
                SavedBytes(frame);
                std::puts("PASS: original Align Lines");
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
            }
            frame->Editor()->Send(Message::SetSavePoint);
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
    int result_ = 0;
};
} // namespace
wxIMPLEMENT_APP(AlignmentApp);
