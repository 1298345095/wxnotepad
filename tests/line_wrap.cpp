#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include <array>
#include "editor_test_helpers.h"
#include "protected_style.h"
#include "native_search_helpers.h"
#include "native_key_helpers.h"
#include "encoded_file_helpers.h"
#include "settings/settings_store.h"
#include <wx/app.h>
#include <wx/menu.h>
#include <wx/modalhook.h>
#include <wx/dialog.h>
#include <wx/textctrl.h>
#include <wx/timer.h>
#include <cstdio>
#include <print>
#include <stdexcept>
#include <chrono>
#include <functional>
#include <memory>
#include <tuple>
#include <utility>

namespace {
using Scintilla::Message;
constexpr auto BodyStyle = static_cast<uintptr_t>(Scintilla::StylesCommon::Default);
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void Split(EditorFrame* frame) {
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", "Split Lines");
    Require(id != wxNOT_FOUND, "native Edit menu exposes Split Lines");
    NativeSearch::Command(frame, id);
}
void SplitFixture(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestEditor::ResetStream(editor, "one two three", 0, 13, Scintilla::EndOfLine::Lf);
    // A very wide view leaves this target unchanged, preserving history/endpoints.
    Split(frame);
    Require(TestEditor::Text(editor) == "one two three" && !editor->Send(CanUndo), "wide split is a no-op");
    TestEditor::RequireSelection(editor, 0, 13, "split retains selection");
    editor->SetLineNumbersVisible(false);
    // New/Open reapply retained preferences, so keep this measured text-only
    // viewport through those transitions instead of clearing raw widths once.
    editor->SetBookmarkMarginVisible(false);
    editor->SetChangeHistoryOptions(0);
    editor->SetCodeFoldingVisible(false);
    editor->Send(SetMarginLeft, 0, 0);
    editor->Send(SetMarginRight, 0, 0);
    const auto width = editor->Send(TextWidth, BodyStyle, reinterpret_cast<intptr_t>("one two ")) + 1;
    editor->SetClientSize(static_cast<int>(width), 200);
    wxYield();
    Split(frame);
    const auto splitText = TestEditor::Text(editor);
    if (splitText != "one two \nthree")
        std::println(stderr,
                     "Split fixture: requested_width={:d} actual_width={:d} frame_width={:d} wrap_flags={:d} "
                     "wrap_location={:d} zoom={:d} text='{}'",
                     static_cast<long long>(width), editor->GetClientSize().x, frame->GetClientSize().x,
                     static_cast<long long>(editor->Send(GetWrapVisualFlags)),
                     static_cast<long long>(editor->Send(GetWrapVisualFlagsLocation)),
                     static_cast<long long>(editor->Send(GetZoom)), splitText.c_str());
    Require(splitText == "one two \nthree", "split inserts current EOL at rendered word boundary");
    TestEditor::RequireSelection(editor, 0, 14, "split adjusts original caret for inserted EOL");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "one two three" && !editor->Send(CanUndo), "split is one Undo action");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == "one two \nthree", "split Redo restores breaks");
    frame->SetClientSize(900, 600);
}
template <typename Condition> void WaitFor(const Condition& condition, const char* message) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!condition() && std::chrono::steady_clock::now() < deadline) {
        wxYield();
        wxMilliSleep(10);
    }
    Require(condition(), message);
}
void DialogKey(wxDialog* dialog, int key, const char* nativeName) {
#ifdef __WXMSW__
    static_cast<void>(nativeName);
    NativeKeys::DialogNavigation(dialog, key);
#else
    bool released = false;
    auto* previousFocus = wxWindow::FindFocus();
    NativeKeys::KeyReleaseObserver observer(key, released, nullptr);
    wxString focus;
    Require(wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &focus), "dialog keys use private display");
    if (!dialog->IsActive()) {
        {
            wxFFile request(focus, "wb");
            request.Write("front:Column Wrap");
        }
        WaitFor(
            [&focus] {
                wxString pending;
                wxFFile request(focus, "rb");
                request.ReadAll(&pending);
                return pending.empty();
            },
            "private compositor activates owned boundary dialog");
    }
    {
        wxFFile request(focus, "wb");
        request.Write(wxString("key:") + nativeName);
    }
    WaitFor(
        [&released, dialog, key, previousFocus] {
            return released || !dialog->IsShown() || (key == WXK_TAB && wxWindow::FindFocus() != previousFocus);
        },
        "native dialog key reaches its modal control");
#endif
    wxYield();
}
enum class DialogAction : uint8_t { Accept, Cancel, Return, Escape, Invalid, Tab };
class WrapDriver final : public wxEvtHandler, public wxModalDialogHook {
public:
    explicit WrapDriver(wxString expected = "80", wxString chosen = "6", DialogAction action = DialogAction::Accept)
        : expected_(std::move(expected)), chosen_(std::move(chosen)), action_(action), deadline_(this) {
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
            failure = "Column Wrap native modal deadline expired";
            DiagnosticPrint::Print(stderr, "FAIL: {} action={:d}\n", failure.c_str(),
                                   static_cast<int>(std::to_underlying(action_)));
            if (active_) NativeSearch::Click(active_, wxID_CANCEL);
        });
        Register();
    }
    int Enter(wxDialog* dialog) override {
        if (dialog->GetTitle() != "Column Wrap") return wxID_NONE;
        active_ = dialog;
        deadline_.StartOnce(5000);
        wxTheApp->CallAfter([this, dialog] {
            try {
                auto* input = wxDynamicCast(wxWindow::FindWindowByName("Boundary", dialog), wxTextCtrl);
                observed = input && input->GetValue() == expected_;
                if (input) input->SetValue(chosen_);
                if (beforeAction) beforeAction();
                ApplyAction(dialog, input);
            } catch (const std::exception& error) {
                failure = error.what();
                if (dialog->IsShown()) NativeSearch::Click(dialog, wxID_CANCEL);
            }
        });
        return wxID_NONE;
    }
    void Exit(wxDialog* dialog) override {
        if (dialog == active_) {
            deadline_.Stop();
            active_ = nullptr;
        }
    }
    bool observed = false;
    std::string failure;
    std::function<void()> beforeAction;

private:
    void TraverseControls(wxDialog* dialog, wxTextCtrl* input) {
        input->SetFocus();
        bool ok = false, cancel = false;
        for (int i = 0; i < 5; ++i) {
            DialogKey(dialog, WXK_TAB, "Tab");
            auto* focused = wxWindow::FindFocus();
            ok |= focused && focused->GetId() == wxID_OK;
            cancel |= focused && focused->GetId() == wxID_CANCEL;
            if (ok && cancel && input->HasFocus()) break;
        }
        Require(ok && cancel && input->HasFocus(), "native Tab traverses Boundary, OK and Cancel");
        NativeSearch::Click(dialog, wxID_CANCEL);
    }
    void ApplyAction(wxDialog* dialog, wxTextCtrl* input) {
        using enum DialogAction;
        if (action_ == Invalid) {
            NativeSearch::Click(dialog, wxID_OK);
            Require(dialog->IsShown() && input->HasFocus(), "invalid input stays open and refocuses Boundary");
            NativeSearch::Click(dialog, wxID_CANCEL);
        } else if (action_ == Return) {
            input->SetFocus();
            DialogKey(dialog, WXK_RETURN, "Return");
        } else if (action_ == Escape) {
            DialogKey(dialog, WXK_ESCAPE, "Escape");
        } else if (action_ == Tab) {
            TraverseControls(dialog, input);
        } else {
            NativeSearch::Click(dialog, action_ == Cancel ? wxID_CANCEL : wxID_OK);
            if (action_ == Accept && dialog->IsShown()) {
                NativeSearch::Click(dialog, wxID_CANCEL);
                throw std::runtime_error(
                    ("original accepted boundary must close the native dialog: " + chosen_).ToStdString(wxConvUTF8));
            }
        }
    }
    wxString expected_;
    wxString chosen_;
    DialogAction action_;
    wxTimer deadline_;
    wxDialog* active_ = nullptr;
};
void Dialog(EditorFrame* frame, const wxString& expected, const wxString& chosen, DialogAction action) {
    using enum DialogAction;
    if (action == Return || action == Escape || action == Tab) NativeKeys::Shortcut(frame, 'I', true, true, true);
    WrapDriver driver(expected, chosen, action);
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", "Column Wrap..."));
    if (!driver.failure.empty()) throw std::runtime_error(driver.failure);
    Require(driver.observed, "native Boundary shows original effective default/accepted recall");
}
void ColumnFixture(EditorFrame* frame) {
    auto* editor = frame->Editor();
    TestEditor::ResetStream(editor, "one two", 0, 7, Scintilla::EndOfLine::Lf);
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", "Column Wrap...");
    Require(id != wxNOT_FOUND, "native Edit menu exposes Column Wrap");
    WrapDriver driver;
    NativeSearch::Command(frame, id);
    if (!driver.failure.empty()) throw std::runtime_error(driver.failure);
    Require(driver.observed && TestEditor::Text(editor) == "one\ntwo", "native boundary wraps original words");
    TestEditor::RequireSelection(editor, 0, 7, "column wrap replacement endpoints");
}
void WrapBookmarks(EditorControl* editor) {
    using enum Scintilla::Message;
    struct Fixture {
        const char* before;
        const char* after;
        int firstWordLine;
    };
    const Fixture cases[] = {
        {"one two three", "one\ntwo\nthree", 0},
        {"  one two three ", "one\ntwo\nthree", 0},
        {" longword end", "\nlongword\nend", 1},
        {" longword ", "\nlongword", 1},
        {"p\n  one two three \nq", "p\none\ntwo\nthree\nq", 1},
    };
    for (const auto& [before, after, row] : cases) {
        const auto length = static_cast<intptr_t>(std::string_view(before).size());
        TestEditor::ResetStream(editor, before, length, 0, Scintilla::EndOfLine::Lf);
        const auto original = editor->Send(GetLineCount) == 1 ? 0 : 1;
        const auto marker = editor->Send(MarkerAdd, original, 0);
        const auto check = [&] {
            Require(TestEditor::Text(editor) == after, "column wrap splits the expected words");
            Require(editor->Send(MarkerLineFromHandle, marker) == row, "the bookmark follows the first wrapped word");
        };
        Require(editor->WrapToColumn(5), "wrap the bookmarked row");
        check();
        TestEditor::RequireSelection(editor, std::string_view(after).size(), 0, "wrap retains the reversed selection");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) &&
                    editor->Send(MarkerLineFromHandle, marker) == original,
                "one Undo restores the original row and bookmark");
        TestEditor::RequireSelection(editor, length, 0, "Undo restores the exact wrap selection");
        editor->Send(Redo);
        check();
        editor->Send(MarkerDeleteHandle, marker);
    }
}
void ColumnCases(EditorControl* editor) {
    WrapBookmarks(editor);
    using enum Scintilla::Message;
    struct Fixture {
        const char* before;
        intptr_t anchor;
        intptr_t caret;
        int column;
        const char* after;
        intptr_t newAnchor;
        intptr_t newCaret;
        bool modified = true;
        Scintilla::EndOfLine mode = Scintilla::EndOfLine::Lf;
    };
    // Literal results from Edit.cpp::EditWrapToColumn (89b8b36), including
    // its bModified condition rather than a comparison of output bytes.
    const std::array<Fixture, 28> fixtures = {{
        // A generated LF must not disappear into the preceding row's CR.
        {"a\r word", 2, 7, 3, "a\r\r\nword", 2, 8},
        {"a\r word", 7, 0, 3, "a\r\r\nword", 8, 0},
        {"A 😀Z", 5, 0, 3, "A\n😀Z", 6, 0},
        {"A\xe2\x82 B", 0, 5, 4, "A\xe2\x82 B", 0, 5, false},
        {"A \xf0\x9f\x98", 5, 0, 3, "A \xf0\x9f\x98", 5, 0, false},
        {"A  \xe2\x82 B", 7, 0, 3, "A \xe2\x82\nB", 6, 0},
        {"A\xff  B", 0, 5, 80, "A\xff B", 0, 4},
        {"one two three", 2, 13, 6, "one\ntwo\nthree", 0, 13},
        {"one two three", 13, 2, 6, "one\ntwo\nthree", 13, 0},
        {"one two three", 1, 5, 4, "one\ntwo three", 0, 5},
        {"a  b\nTAIL", 1, 5, 80, "a b\nTAIL", 0, 4},
        {"a\tb", 0, 3, 80, "a\tb", 0, 3, false},
        {" a", 0, 2, 80, " a", 0, 2, false},
        {"a ", 0, 2, 80, "a ", 0, 2, false},
        {" a  b ", 0, 6, 80, "a b", 0, 3},
        {"a\t\tb", 0, 4, 80, "a b", 0, 3},
        {"abcdefgh", 0, 8, 1, "abcdefgh", 0, 8, false},
        {"a abcdefgh", 0, 10, 3, "a\nabcdefgh", 0, 10},
        {" abcdefgh", 0, 9, 3, "\nabcdefgh", 0, 9},
        {"a\r\nb c\rd e\nf g", 0, 14, 2, "a\r\nb\r\nc\rd\r\ne\nf\r\ng", 0, 17, true, Scintilla::EndOfLine::CrLf},
        {"a b\r\n\r\nc d", 0, 10, 2, "a\rb\r\n\r\nc\rd", 0, 10, true, Scintilla::EndOfLine::Cr},
        {"a  \r\n\t\tb\n\n", 0, 10, 80, "a\r\nb\n\n", 0, 6},
        {"中 😀 尾", 0, 12, 3, "中\n😀\n尾", 0, 12},
        {"😀 x", 0, 6, 3, "😀\nx", 0, 6},
        {"中 x", 0, 5, 3, "中 x", 0, 5, false},
        {"a\u{00a0}b  c", 0, 7, 4, "a\u{00a0}b\nc", 0, 6},
        {"a\vlong  b", 0, 9, 80, "a\vlong b", 0, 8},
        {"a  b", 2, 2, 1, "a  b", 2, 2, false},
    }};
    for (const auto& fixture : fixtures) {
        TestEditor::ResetStream(editor, fixture.before, fixture.anchor, fixture.caret, fixture.mode);
        Require(editor->WrapToColumn(fixture.column), "stream column wrap succeeds");
        if (TestEditor::Text(editor) != fixture.after)
            std::println(stderr, "column={:d} before=<{}> expected=<{}> actual=<{}>", fixture.column, fixture.before,
                         fixture.after, TestEditor::Text(editor).c_str());
        Require(TestEditor::Text(editor) == fixture.after, "original literal column-wrap bytes");
        TestEditor::RequireSelection(editor, fixture.newAnchor, fixture.newCaret, "original wrap endpoints");
        Require(!!editor->Send(CanUndo) == fixture.modified && !!editor->Send(GetModify) == fixture.modified,
                "original replacement condition and save point");
        Require(editor->Send(GetEOLMode) == static_cast<intptr_t>(std::to_underlying(fixture.mode)),
                "wrap retains insertion EOL mode");
        if (fixture.modified) {
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == fixture.before && !editor->Send(CanUndo) && !editor->Send(GetModify),
                    "one Undo restores original text and save point");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == fixture.after && !editor->Send(CanRedo), "one Redo restores wrap");
        }
    }
    std::puts(
        "PASS: literal Column Wrap Unicode/UTF-16, whitespace, long-word, EOL, partial/reversed and no-op fixtures");
    const std::string nulText("a  \0b c", 7);
    const std::string wrappedNulText("a\0b c", 5);
    for (bool reversed : {false, true}) {
        TestEditor::ResetStream(editor, "");
        editor->Send(AddText, nulText.size(), reinterpret_cast<intptr_t>(nulText.data()));
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        editor->Send(SetSel, reversed ? 7 : 0, reversed ? 0 : 7);
        Require(editor->WrapToColumn(80), "stream wrapping accepts embedded NUL");
        Require(TestEditor::Text(editor) == wrappedNulText,
                "explicit-length wrapping preserves embedded NUL and following text");
        TestEditor::RequireSelection(editor, reversed ? 5 : 0, reversed ? 0 : 5,
                                     "binary replacement preserves selection direction");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == nulText && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "one Undo restores all binary bytes and the save point");
        TestEditor::RequireSelection(editor, reversed ? 7 : 0, reversed ? 0 : 7,
                                     "Undo restores the binary selection endpoints");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == wrappedNulText && !editor->Send(CanRedo),
                "one Redo restores the complete binary replacement");
    }
}
void DialogCases(EditorFrame* frame) {
    using enum DialogAction;
    auto* editor = frame->Editor();
    TestEditor::ResetStream(editor, "a  b", 1, 4, Scintilla::EndOfLine::Lf);
    editor->Send(Message::AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Message::Undo);
    editor->Send(Message::SetSel, 1, 4);
    for (const auto action : {Cancel, Escape, Tab}) {
        Dialog(frame, "6", "2", action);
        Require(TestEditor::Text(editor) == "a  b" && editor->Send(Message::CanRedo) &&
                    !editor->Send(Message::CanUndo) && !editor->Send(Message::GetModify),
                "Cancel/Esc/Tab keep text, history, accepted recall and save point");
        TestEditor::RequireSelection(editor, 1, 4, "cancel keeps partial endpoints");
    }
    for (const auto* invalid : {"", "abc", "-1", "+1", "12abc", "12 ", "4294967296", "\t12", "Ⅻ", "⑫", "½", "零"})
        Dialog(frame, "6", wxString::FromUTF8(invalid), Invalid);
    Dialog(frame, "6", "0", Return);
    Require(TestEditor::Text(editor) == "a\nb", "Return accepts and zero clamps to one");
    Dialog(frame, "1", "513", Accept);
    Dialog(frame, "512", "4294967295", Accept);
    Dialog(frame, "1", " 12", Accept);
    Dialog(frame, "12", "000000000000006", Accept);
    Dialog(frame, "6", "42", Cancel);
    Dialog(frame, "6", wxString::FromUTF8("１２"), Accept);
    Dialog(frame, "12", wxString::FromUTF8("٢"), Accept);
    Dialog(frame, "2", wxString::FromUTF8("²"), Accept);
    Dialog(frame, "2", wxString::FromUTF8("𝟞"), Accept);
    TestEditor::ResetStream(editor, "a  b\nc  d", 1, 4);
    editor->Send(Message::AddSelection, 9, 6);
    editor->Send(Message::SetMainSelection, 0);
    WrapDriver driver("6", "6");
    driver.beforeAction = [editor] { editor->Send(Message::SetSelectionNAnchor, 1, 5); };
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", "Column Wrap..."));
    Require(driver.observed && driver.failure.empty() && TestEditor::Text(editor) == "a  b\nc  d" &&
                !editor->Send(Message::CanUndo) && !editor->Send(Message::GetModify) &&
                editor->Send(Message::GetSelections) == 2 && editor->Send(Message::GetSelectionNAnchor, 1) == 5,
            "Column Wrap preserves a changed secondary selection and does not reflow the main selection");
    std::puts("PASS: native OK/Return/Cancel/Esc/Tab, invalid refocus, unsigned conversion, bounds and recall");
}
void ProtectedSelections(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    for (bool reverse : {false, true}) {
        TestEditor::ResetStream(editor, "a  b", reverse ? 4 : 1, reverse ? 1 : 4);
        editor->Send(SetReadOnly, 1);
        Dialog(frame, reverse ? "2" : "6", "2", DialogAction::Accept);
        Require(TestEditor::Text(editor) == "a  b" && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "read-only accepts boundary while core protects text and history");
        TestEditor::RequireSelection(editor, reverse ? 3 : 0, reverse ? 0 : 3,
                                     "read-only retains original replacement endpoint repair");
    }
    TestEditor::ResetStream(editor, "a\tb", 1, 3);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
    editor->Send(SetSel, 1, 3);
    editor->WrapToColumn(80);
    Require(!editor->Send(CanUndo) && editor->Send(CanRedo) && !editor->Send(GetModify),
            "unmodified wrap preserves pending Redo");
    TestEditor::RequireSelection(editor, 1, 3, "unmodified wrap preserves partial selection");
    TestEditor::ResetStream(editor, "a  b\nc  d", 1, 4);
    editor->Send(AddSelection, 9, 6);
    editor->Send(SetMainSelection, 0);
    editor->WrapToColumn(80);
    Require(TestEditor::Text(editor) == "a b\nc  d" && editor->Send(GetSelections) == 1,
            "wrap uses main selection and repairs to one selection");
    TestEditor::RequireSelection(editor, 0, 3, "main wrap expands first line only");
}
void RectangleSelectionAndRecall(EditorFrame* frame) {
    auto* editor = frame->Editor();
    struct Feedback final : wxModalDialogHook {
        Feedback() { Register(); }
        int Enter(wxDialog* dialog) override {
            if (dialog->GetTitle() == "Column Wrap") return wxID_NONE;
            ++warnings;
            for (auto* window : wxTopLevelWindows) {
                auto* wrap = wxDynamicCast(window, wxDialog);
                if (wrap && wrap->GetTitle() == "Column Wrap" && wrap->IsShown()) wrapVisible = true;
            }
            return wxID_OK;
        }
        int warnings = 0;
        bool wrapVisible = false;
    };
    Feedback feedback;
    for (bool reverse : {false, true}) {
        TestEditor::ResetStream(editor, "a  b\nc  d");
        editor->Send(Message::SetRectangularSelectionAnchor, reverse ? 9 : 1);
        editor->Send(Message::SetRectangularSelectionCaret, reverse ? 1 : 9);
        Dialog(frame, "2", "2", DialogAction::Accept);
        Require(TestEditor::Text(editor) == "a  b\nc  d" && editor->Send(Message::SelectionIsRectangle) &&
                    !editor->Send(Message::CanUndo),
                "rectangle wrap warns without editing");
        Require(editor->Send(Message::GetRectangularSelectionAnchor) == (reverse ? 9 : 1) &&
                    editor->Send(Message::GetRectangularSelectionCaret) == (reverse ? 1 : 9),
                "rectangle wrap keeps original endpoints");
    }
    Require(feedback.warnings == 2 && !feedback.wrapVisible, "rectangle warning follows closure of boundary dialog");
    TestEditor::ResetStream(editor, "a b", 1, 1);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    for (const auto* name : {"Split Lines", "Column Wrap..."})
        Require(!frame->GetMenuBar()->IsEnabled(frame->GetMenuBar()->FindMenuItem("Edit", name)),
                "original wrap menus require a selection");
    editor->Send(Message::SetSavePoint);
    Require(frame->NewDocument(), "new document resets wrap recall");
    TestEditor::ResetStream(editor, "a b", 0, 3);
    Dialog(frame, "80", "2", DialogAction::Cancel);
}
void SelectionAndProtection(EditorFrame* frame) {
    ProtectedSelections(frame);
    RectangleSelectionAndRecall(frame);
    std::puts(
        "PASS: read-only, rectangle warnings/order, multiple selections, empty selection, pending Redo and New recall");
}
void SplitCases(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto width = editor->Send(TextWidth, BodyStyle, reinterpret_cast<intptr_t>("one two ")) + 1;
    for (const bool reverse : {false, true}) {
        TestEditor::ResetStream(editor, "one two three\r\nTAIL", reverse ? 14 : 0, reverse ? 0 : 14,
                                Scintilla::EndOfLine::Lf);
        editor->Send(TargetFromSelection);
        editor->Send(LinesSplit, width);
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "one two \nthree\r\nTAIL", "split only the selected row");
            TestEditor::RequireSelection(editor, reverse ? 14 : 0, reverse ? 0 : 14,
                                         "Split excludes the partially selected CRLF");
        };
        check();
        editor->Send(Undo);
        TestEditor::RequireSelection(editor, reverse ? 14 : 0, reverse ? 0 : 14,
                                     "Undo restores the original offset inside CRLF");
        editor->Send(Redo);
        check();
        editor->Send(Clear);
        Require(TestEditor::Text(editor) == "\r\nTAIL", "Delete after Split preserves the original line break");
    }
    TestEditor::ResetStream(editor, "one two three\nTAIL", 0, 0, Scintilla::EndOfLine::Lf);
    editor->Send(SetTargetRange, 14, 18);
    editor->Send(DeleteRange, 13, 5);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    editor->Send(LinesSplit, width);
    Require(TestEditor::Text(editor) == "one two three" && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "a target entirely beyond the shortened document cannot split the last surviving row");
    editor->SetClientSize(static_cast<int>(width), 200);
    wxYield();
    TestEditor::ResetStream(editor, "one two three", 5, 1, Scintilla::EndOfLine::CrLf);
    Split(frame);
    Require(TestEditor::Text(editor) == "one two \r\nthree",
            "split expands partial target to measured logical line using CRLF");
    TestEditor::RequireSelection(editor, 5, 1, "break beyond partial selection leaves reversed endpoints");
    {
        TestEditor::ProtectedStyle style(editor);
        for (const auto& [anchor, caret] : {std::pair{5, 1}, std::pair{10, 13}}) {
            TestEditor::ResetStream(editor, "one two three", anchor, caret);
            style.Protect(7);
            style.Protect(8);
            Split(frame);
            Require(TestEditor::Text(editor) == "one two three" && !editor->Send(CanUndo),
                    "Split Lines cannot insert inside protected text beyond the selected portion of a row");
            TestEditor::RequireSelection(editor, anchor, caret, "a blocked split keeps the partial selection");
        }
    }
    TestEditor::ResetStream(editor, "one two three\none two three", 0, 14, Scintilla::EndOfLine::Cr);
    Split(frame);
    Require(TestEditor::Text(editor) == "one two \rthree\none two \rthree",
            "split includes logical line at selected end-at-line-start");
    TestEditor::RequireSelection(editor, 0, 15, "only breaks preceding caret shift selection end");
    TestEditor::ResetStream(editor, "one two three\none two three", 1, 5, Scintilla::EndOfLine::Lf);
    editor->Send(AddSelection, 27, 14);
    editor->Send(SetMainSelection, 0);
    Split(frame);
    Require(TestEditor::Text(editor) == "one two \nthree\none two three" && editor->Send(GetSelections) == 2,
            "split uses only main target and keeps multiple selections");
    TestEditor::RequireSelection(editor, 1, 5, "split retains main partial endpoints");
    Require(editor->Send(GetSelectionNAnchor, 1) == 15 && editor->Send(GetSelectionNCaret, 1) == 28,
            "split adjusts secondary selection for preceding insertion");
    TestEditor::ResetStream(editor, "one two three", 0, 13);
    editor->Send(SetReadOnly, 1);
    Split(frame);
    Require(TestEditor::Text(editor) == "one two three" && !editor->Send(CanUndo),
            "read-only core split protects text");
    TestEditor::RequireSelection(editor, 0, 13, "read-only split retains endpoints");
    TestEditor::ResetStream(editor, "one two three", 1, 1);
    editor->SplitLines();
    Require(TestEditor::Text(editor) == "one two \nthree", "direct empty-target core split processes caret line");
    TestEditor::ResetStream(editor, "one two three\nsecond", 1, 1);
    editor->Send(AddSelection, 20, 14);
    editor->Send(SetMainSelection, 0);
    NativeKeys::Shortcut(frame, 'I', true);
    Require(TestEditor::Text(editor) == "one two three\nsecond" && !editor->Send(CanUndo) &&
                editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNCaret, 1) == 20,
            "Ctrl+I cannot split the unselected caret line when only a secondary range contains text");
    wxCommandEvent split(wxEVT_MENU, frame->GetMenuBar()->FindMenuItem("Edit", "Split Lines"));
    frame->GetEventHandler()->ProcessEvent(split);
    Require(TestEditor::Text(editor) == "one two three\nsecond" && !editor->Send(CanUndo),
            "direct Split Lines command checks the current main range");
    for (int main : {0, 1}) {
        editor->Send(SetMainSelection, main);
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        for (const auto* name : {"Split Lines", "Column Wrap...", "Join Lines", "Join Paragraphs"})
            Require(frame->GetMenuBar()->IsEnabled(frame->GetMenuBar()->FindMenuItem("Edit", name)) == (main == 1),
                    "reflow menus follow the nonempty main range");
    }
    TestEditor::ResetStream(editor, "one two three", 0, 13);
    NativeKeys::Shortcut(frame, 'I', true);
    Require(TestEditor::Text(editor) == "one two \nthree", "native Ctrl+I reaches Split Lines");
    for (const auto modifiers : {std::pair{false, true}, std::pair{true, true}}) {
        TestEditor::ResetStream(editor, "one two three", 0, 13);
        NativeKeys::Shortcut(frame, 'I', true, modifiers.first, modifiers.second);
        Require(TestEditor::Text(editor) == "one two three" && !editor->Send(CanUndo),
                "extra shortcut modifiers do not invoke Split Lines");
    }
    TestEditor::ResetStream(editor, "one two three", 0, 13);
    NativeKeys::Shortcut(frame, 'I', true, true);
    Require(TestEditor::Text(editor) == "One Two Three", "Ctrl+Alt+I retains original Title Case routing");
    TestEditor::ResetStream(editor, "one two three", 0, 13);
    editor->SetClientSize(static_cast<int>(width * 2), 200);
    Split(frame);
    Require(TestEditor::Text(editor) == "one two three", "resizing changes rendered split width");
    editor->Send(SetZoom, 200);
    editor->Refresh();
    editor->Update();
    wxYield();
    Require(editor->Send(TextWidth, BodyStyle, reinterpret_cast<intptr_t>("one two ")) > width,
            "zoom updates original core text measurement");
    Split(frame);
    Require(TestEditor::Text(editor) == "one two \nthree", "zoom changes core measurement for split");
    editor->Send(SetZoom, 100);
    editor->Refresh();
    editor->Update();
    for (const auto& [before, prefix, after] : {
             std::tuple{"中 中 中 中", "中 中 ", "中 中 \n中 中"},
             std::tuple{"😀 😀 😀 😀", "😀 😀 ", "😀 😀 \n😀 😀"},
         }) {
        TestEditor::ResetStream(editor, before, 0, static_cast<intptr_t>(std::string_view(before).size()),
                                Scintilla::EndOfLine::Lf);
        const auto measured = editor->Send(TextWidth, BodyStyle, reinterpret_cast<intptr_t>(prefix));
        editor->SetClientSize(static_cast<int>(measured + 1), 200);
        wxYield();
        Split(frame);
        Require(TestEditor::Text(editor) == after,
                "rendered Unicode/emoji split preserves complete characters and literal word breaks");
        TestEditor::RequireSelection(editor, 0, static_cast<intptr_t>(std::string_view(after).size()),
                                     "Unicode split retains selected result endpoints");
    }
    TestEditor::ResetStream(editor, "one two three\none two three", 0, 0);
    editor->SetClientSize(static_cast<int>(width), 200);
    editor->Send(SetRectangularSelectionAnchor, 1);
    editor->Send(SetRectangularSelectionCaret, 19);
    Split(frame);
    Require(TestEditor::Text(editor) == "one two three\none two \nthree" && editor->Send(SelectionIsRectangle),
            "rectangle split forwards main line target without warning");
    Require(editor->Send(GetRectangularSelectionAnchor) == 1 && editor->Send(GetRectangularSelectionCaret) == 19,
            "rectangle split retains endpoints before inserted break");
    TestEditor::ResetStream(editor, "one two three\none two three", 0, 0, Scintilla::EndOfLine::Lf);
    editor->Send(SetRectangularSelectionAnchor, 9);
    editor->Send(SetRectangularSelectionCaret, 27);
    Split(frame);
    const auto checkSplit = [&] {
        Require(TestEditor::Text(editor) == "one two three\none two \nthree" && !editor->Send(SelectionIsRectangle) &&
                    editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNAnchor, 0) == 9 &&
                    editor->Send(GetSelectionNCaret, 0) == 13 && editor->Send(GetSelectionNAnchor, 1) == 24 &&
                    editor->Send(GetSelectionNCaret, 1) == 28,
                "Split and Redo retain the two selected fragments after a new line separates them");
    };
    checkSplit();
    editor->Send(Undo);
    Require(editor->Send(SelectionIsRectangle) && editor->Send(GetRectangularSelectionAnchor) == 9 &&
                editor->Send(GetRectangularSelectionCaret) == 27 && !editor->Send(CanUndo),
            "Undo restores both original rectangle corners before Split");
    editor->Send(Redo);
    checkSplit();
    editor->Send(Clear);
    Require(TestEditor::Text(editor) == "one two t\none two \nt",
            "Delete after Redo leaves the intervening row intact");
    frame->SetClientSize(900, 600);
    std::puts("PASS: native Ctrl+I exact modifiers, rendered resizing/zoom, CRLF/CR, partial/end-at-line-start, "
              "multiple and read-only targets");
}
void SavedBytes(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const auto directory = TestFiles::TemporaryDirectory("line-wrap");
    std::filesystem::create_directory(directory);
    struct Fixture {
        const char* name;
        FileEncoding encoding;
        std::string before;
        std::string split;
        std::string wrap;
    };
    const std::array<Fixture, 3> fixtures = {{
        {"utf8", FileEncoding::Utf8, "\x{ef}\x{bb}\x{bf}one two three\n中  文",
         "\x{ef}\x{bb}\x{bf}one two \nthree\n中  文", "\x{ef}\x{bb}\x{bf}one\ntwo\nthree\n中 文"},
        {"gbk", FileEncoding::Gbk, "one two three\n\x{d6}\x{d0}  \x{ce}\x{c4}",
         "one two \nthree\n\x{d6}\x{d0}  \x{ce}\x{c4}", "one\ntwo\nthree\n\x{d6}\x{d0} \x{ce}\x{c4}"},
        {"utf16", FileEncoding::Utf16Le,
         std::string("\x{ff}\x{fe}"
                     "o\0n\0e\0 \0t\0w\0o\0 \0t\0h\0r\0e\0e\0",
                     28),
         std::string("\x{ff}\x{fe}"
                     "o\0n\0e\0 \0t\0w\0o\0 \0\n\0t\0h\0r\0e\0e\0",
                     30),
         std::string("\x{ff}\x{fe}"
                     "o\0n\0e\0\n\0t\0w\0o\0\n\0t\0h\0r\0e\0e\0",
                     28)},
    }};
    for (const auto& fixture : fixtures) {
        for (bool split : {false, true}) {
            using enum Scintilla::Message;
            const auto path = directory / (std::string(fixture.name) + (split ? "-split.txt" : "-wrap.txt"));
            TestFiles::WriteBytes(path, fixture.before);
            editor->Send(SetSavePoint);
            Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened,
                    "open encoded fixture via application");
            editor->Send(SetEOLMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::EndOfLine::Lf)));
            editor->Send(SelectAll);
            if (split) {
                const auto width = editor->Send(TextWidth, BodyStyle, reinterpret_cast<intptr_t>("one two ")) + 1;
                editor->SetClientSize(static_cast<int>(width), 200);
                wxYield();
                Split(frame);
            } else
                Dialog(frame, "80", "4", DialogAction::Accept);
            const auto& after = split ? fixture.split : fixture.wrap;
            Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == after,
                    "independent saved bytes retain original encoding/BOM and generated EOLs");
            editor->Send(Undo);
            Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == fixture.before,
                    "saved Undo restores independent input bytes");
            editor->Send(Redo);
            Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == after,
                    "saved Redo restores independent result bytes");
            Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened,
                    "independently reopen saved encoded file");
        }
    }
    std::puts("PASS: saved/reopened UTF-8 BOM, GBK, UTF-16LE BOM literal bytes, saved Undo/Redo for both commands");
}
void EffectiveBoundary(EditorFrame* frame) {
    const auto path = TestFiles::TemporaryDirectory() / "wrap-file-variables.txt";
    for (const auto& [text, expected] :
         {std::pair{"fill-column: 7\na  b", "7"}, std::pair{"fill-column: -1\na  b", "0"},
          std::pair{"fill-column: 9999\na  b", "4096"}}) {
        TestFiles::WriteBytes(path, text);
        frame->Editor()->Send(Message::SetSavePoint);
        Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened,
                "open effective file boundary fixture");
        frame->Editor()->Send(Message::SelectAll);
        Dialog(frame, expected, "8", DialogAction::Accept);
        Dialog(frame, "8", "9", DialogAction::Cancel);
    }
    SettingsStore settings;
    settings.values.longLinesLimit = 91;
    auto* other = new EditorFrame(&settings);
    other->Show();
    TestEditor::ResetStream(other->Editor(), "a  b", 0, 4);
    Dialog(other, "91", "2", DialogAction::Cancel);
    other->Destroy();
    std::puts("PASS: default/effective LongLinesLimit, bounded fill-column, accepted recall and Open reset");
}
class WrapApp final : public wxApp {
public:
    bool OnInit() override {
        const bool probe = argc == 3 && argv[1] == "--boundary-probe";
        const int expected = probe ? wxAtoi(argv[2]) : 80;
        if (probe) settings_ = std::make_unique<SettingsStore>();
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame, probe, expected](bool presented) {
            try {
                Require(presented, "private compositor must present the owned editor before native scenarios");
                if (probe) {
                    TestEditor::ResetStream(frame->Editor(), "a b", 0, 3);
                    Dialog(frame, wxString::Format("%d", expected), "2", DialogAction::Cancel);
                    Require(settings_->Save(true), "save imported long-line boundary through original settings store");
                } else {
                    SplitFixture(frame);
                    ColumnFixture(frame);
                    ColumnCases(frame->Editor());
                    DialogCases(frame);
                    SelectionAndProtection(frame);
                    SplitCases(frame);
                    SavedBytes(frame);
                    EffectiveBoundary(frame);
                }
                std::puts("PASS: original Split Lines");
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
wxIMPLEMENT_APP(WrapApp);
