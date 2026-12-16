#include "diagnostics/print.h"
#include "native_renderer_helpers.h"
#include "native_completion_helpers.h"
#include "native_paint_helpers.h"
#include <wx/button.h>
#include <wx/popupwin.h>
#include <wx/vlbox.h>
#include <wx/display.h>
#include <cstdio>
#include <print>
#include <string_view>

namespace {
using Scintilla::Message;
void Require(bool value, const char* message) {
    if (!value) throw TestEditor::Failure(message);
}
wxVListBox* CompletionList(wxWindow* parent) {
    for (auto* child : parent->GetChildren()) {
        if (auto* list = wxDynamicCast(child, wxVListBox)) return list;
        if (auto* list = CompletionList(child)) return list;
    }
    return nullptr;
}
void CheckInitialPopup(EditorControl* editor) {
    using enum Scintilla::Message;
    TestEditor::ResetStream(editor, "al", 2, 2);
    editor->Send(AutoCSetSeparator, 32);
    editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha alpine"));
    wxYield();
    auto* list = CompletionList(editor);
    Require(list && list->GetParent()->IsTopLevel(), "completion uses a native top-level popup");
    Require(!list->AcceptsFocus() && !list->GetParent()->AcceptsFocus(),
            "completion list and popup preserve editor focus");
    const auto popup = list->GetParent()->GetScreenRect();
    const auto caret = editor->ClientToScreen(wxPoint(static_cast<int>(editor->Send(PointXFromPosition, 0, 2)),
                                                      static_cast<int>(editor->Send(PointYFromPosition, 0, 2))));
    Require(popup.y >= caret.y && popup.x <= caret.x, "popup aligns below the completion root");
    Require(popup.height > editor->Send(TextHeight, 0), "popup sizes native item rows");
    const auto focus = wxWindow::FindFocus();
    NativeCompletion::DoubleClick(list,
                                  list->GetItemRect(1).GetPosition() + wxPoint(8, list->GetItemRect(1).height / 2));
    Require(TestEditor::Text(editor) == "alpine" && !editor->Send(AutoCActive),
            "native mouse double-click confirms selected candidate");
    Require(wxWindow::FindFocus() == focus, "mouse confirmation preserves keyboard focus");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "al", "mouse completion is one Undo step");
    editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha alpine"));
#ifdef __WXMSW__
    NativeCompletion::Key(editor, VK_ESCAPE);
#else
    NativeCompletion::Key(editor, GDK_KEY_Escape);
#endif
    Require(!editor->Send(AutoCActive) && TestEditor::Text(editor) == "al",
            "native Escape cancels without changing document");
}
void CheckCompletionRange(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto hide = editor->Send(AutoCGetAutoHide);
    editor->Send(AutoCSetAutoHide, 0);
    bool rejected = true;
    for (const auto* input : {"al", "x\nal", "x\r\nal", "中al", "😀al"}) {
        const auto caret = std::string_view(input).size();
        TestEditor::ResetStream(editor, input, caret, caret);
        editor->Send(AutoCShow, 3, reinterpret_cast<intptr_t>("alpha alpine"));
        if (editor->Send(AutoCActive)) {
            std::println(stderr, "invalid popup prefix accepted for [{}]", input);
            rejected = false;
            editor->Send(AutoCCancel);
        }
        editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha alpine"));
        Require(editor->Send(AutoCActive), "a valid prefix can still show the list after a rejected range");
        editor->Send(AutoCComplete);
        Require(TestEditor::Text(editor) == std::string(input) + "pha", "the valid prefix completes normally");
    }
    for (const auto* input : {"a中", "a😀", "a\r\n"}) {
        TestEditor::ResetStream(editor, input, 2, 2);
        editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha alpine"));
        Require(!editor->Send(AutoCActive) && !editor->Send(CanUndo) && editor->Send(GetCurrentPos) == 2,
                "a prefix ending inside a character or CRLF leaves the popup closed");
    }
    editor->Send(AutoCSetAutoHide, hide);
    Require(rejected, "the popup cannot capture keys for a prefix outside the current line or split character");
    for (const bool partial : {false, true}) {
        TestEditor::ResetStream(editor, "xx al!", 5, 5);
        editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha alpine"));
        editor->Send(SetTargetRange, partial ? 4 : 3, 5);
        editor->Send(ReplaceTarget, partial ? 1 : 2, reinterpret_cast<intptr_t>(partial ? "x" : "ok"));
        editor->Send(SetSel, 5, 5);
        const auto expected = partial ? "xx ax!" : "xx ok!";
        Require(TestEditor::Text(editor) == expected && editor->Send(AutoCActive),
                "a same-length replacement can leave the popup open at the original caret");
        editor->Send(AutoCComplete);
        Require(!editor->Send(AutoCActive) && TestEditor::Text(editor) == expected,
                "completion must not replace a prefix edited outside the popup");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "xx al!" && !editor->Send(CanUndo),
                "only the external replacement is in the undo history");
    }
    TestEditor::ResetStream(editor, "xx al!a", 5, 5);
    editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha alpine"));
    editor->Send(SetTargetRange, 6, 7);
    editor->Send(ReplaceTarget, 1, reinterpret_cast<intptr_t>("b"));
    editor->Send(AutoCComplete);
    Require(TestEditor::Text(editor) == "xx alpha!b", "an edit after the prefix leaves its completion usable");
    for (const std::string unit : {"中", "😀", "\r\n"}) {
        const auto before = "a" + unit + "al";
        const auto end = static_cast<intptr_t>(before.size());
        const auto check = [&](intptr_t start, intptr_t caret) {
            TestEditor::ResetStream(editor, before.c_str(), start, start);
            editor->Send(AutoCShow, 0, reinterpret_cast<intptr_t>("alpha alpine"));
            editor->Send(SetSel, caret, caret);
            Require(editor->Send(AutoCActive) && editor->Send(GetCurrentPos) == caret,
                    "move the caret while a completion choice is pending");
            editor->Send(AutoCComplete);
            Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) && !editor->Send(AutoCActive) &&
                        editor->Send(GetCurrentPos) == caret && editor->Send(GetAnchor) == caret,
                    "dismiss a completion whose replacement range is reversed or splits a character");
        };
        check(end - 2, 0);
        check(2, end);
        check(1, 2);
        check(2, 2);
        TestEditor::ResetStream(editor, before.c_str(), end, end);
        editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha alpine"));
        editor->Send(AutoCComplete);
        Require(TestEditor::Text(editor) == "a" + unit + "alpha", "accept completion after a complete character");
    }
}
void CheckStalePrefixInput(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    editor.Send(AutoCSetSeparator, ' ');
    editor.Send(AutoCSetIgnoreCase, 1);
    editor.Send(AutoCSetCancelAtStart, 0);
    enum class Change { None, Move, Rewrite };
    bool intact = true;
    for (const bool backspace : {false, true}) {
        for (const auto change : {Change::None, Change::Move, Change::Rewrite}) {
            const char* input = backspace ? "alPh!" : "alP!";
            const int caret = backspace ? 4 : 3;
            const int initial = change == Change::Move ? 2 : caret;
            TestEditor::ResetStream(&editor, input, initial, initial);
            editor.Send(AutoCShow, initial, reinterpret_cast<intptr_t>("alpha alpine"));
            if (change == Change::Rewrite) {
                editor.Send(SetTargetRange, 0, 1);
                editor.Send(ReplaceTarget, 1, reinterpret_cast<intptr_t>("A"));
            }
            editor.Send(SetSel, caret, caret);
            Require(editor.Send(AutoCActive), "the old completion is still pending before the next keystroke");
            if (backspace) {
                editor.Send(DeleteBack);
            } else {
                wxKeyEvent event(wxEVT_CHAR);
                event.m_keyCode = event.m_uniChar = 'h';
                event.SetEventObject(&editor);
                editor.GetEventHandler()->ProcessEvent(event);
            }
            const auto expected =
                change == Change::Rewrite ? (backspace ? "AlP!" : "AlPh!") : (backspace ? "alP!" : "alPh!");
            Require(TestEditor::Text(&editor) == expected, "the pending list allows the next ordinary edit");
            if (editor.Send(AutoCActive)) editor.Send(AutoCComplete);
            if (TestEditor::Text(&editor) != (change == Change::None ? "alpha!" : expected) ||
                editor.Send(AutoCActive)) {
                std::println(stderr, "completion after backspace={} change={}: [{}]", backspace,
                             static_cast<int>(change), TestEditor::Text(&editor));
                intact = false;
            }
        }
    }
    Require(intact, "typing and Backspace cannot revive an invalid completion prefix");
}
void CheckExactPopupSelection(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto multiple = editor->Send(GetMultipleSelection);
    editor->Send(SetMultipleSelection, 1);
    for (const bool column : {false, true}) {
        TestEditor::ResetStream(editor, "al!\nal!", 2, 2);
        if (column) {
            editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Rectangle));
            editor->Send(SetRectangularSelectionAnchor, 2);
            editor->Send(SetRectangularSelectionCaret, 6);
        } else {
            editor->Send(SetSel, 3, 1);
            editor->Send(AddSelection, 6, 6);
        }
        const auto mode = editor->Send(GetSelectionMode);
        Require(editor->Send(GetSelections) == 2 && editor->Send(GetCurrentPos) == 6, "two completion ranges");
        editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("al alpha"));
        Require(editor->Send(AutoCActive) && editor->Send(AutoCGetCurrent) == 0, "an exact popup match");
        editor->Send(AutoCComplete);
        Require(!editor->Send(AutoCActive) && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                    TestEditor::Text(editor) == "al!\nal!",
                "an exact popup match leaves text unchanged");
        Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionMode) == mode &&
                    editor->Send(GetSelectionNAnchor, 0) == (column ? 2 : 3) &&
                    editor->Send(GetSelectionNCaret, 0) == (column ? 2 : 1) && editor->Send(GetCurrentPos) == 6,
                "accepting an exact popup match preserves secondary selections and columns");
    }
    editor->Send(SetMultipleSelection, multiple);
}
void CheckVirtualCompletion(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto options = editor->Send(GetVirtualSpaceOptions);
    const auto choose = editor->Send(AutoCGetChooseSingle);
    const auto tabs = editor->Send(GetUseTabs);
    const auto width = editor->Send(GetTabWidth);
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    editor->Send(SetUseTabs, 1);
    editor->Send(SetTabWidth, 4);
    bool correct = true;
    for (const bool single : {false, true}) {
        editor->Send(AutoCSetChooseSingle, single);
        for (const bool blank : {false, true}) {
            const auto input = blank ? "a\r  \nb" : "a\rab\nb";
            const auto expected = blank ? "a\r\t X\nb" : "a\rab   X\nb";
            const auto end = blank ? 5 : 8;
            TestEditor::ResetStream(editor, input, 4, 4);
            editor->Send(SetSelectionNAnchorVirtualSpace, 0, 3);
            editor->Send(SetSelectionNCaretVirtualSpace, 0, 3);
            const auto marker = editor->Send(MarkerAdd, 1, 0);
            editor->Send(AutoCShow, 0, reinterpret_cast<intptr_t>("X"));
            if (!single) {
                Require(editor->Send(AutoCActive) && TestEditor::Text(editor) == input && !editor->Send(CanUndo),
                        "opening the list leaves virtual space untouched");
                editor->Send(AutoCComplete);
            }
            const auto completed = [&] {
                return TestEditor::Text(editor) == expected && editor->Send(GetCurrentPos) == end &&
                       editor->Send(GetAnchor) == end && editor->Send(MarkerLineFromHandle, marker) == 1;
            };
            if (!completed()) {
                std::println(stderr, "virtual completion single={} blank={} got [{}]", single, blank,
                             TestEditor::Text(editor));
                correct = false;
            }
            editor->Send(Undo);
            if (TestEditor::Text(editor) != input || editor->Send(CanUndo) ||
                editor->Send(GetSelectionNCaretVirtualSpace, 0) != 3 || editor->Send(MarkerLineFromHandle, marker) != 1)
                correct = false;
            editor->Send(Redo);
            if (!completed()) correct = false;
            editor->Send(MarkerDeleteHandle, marker);
        }
    }
    editor->Send(SetTabWidth, width);
    editor->Send(SetUseTabs, tabs);
    editor->Send(AutoCSetChooseSingle, choose);
    editor->Send(SetVirtualSpaceOptions, options);
    Require(correct, "completion without a prefix retains the requested column through Undo and Redo");
}
void CheckLiteralCandidates(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto separator = editor->Send(AutoCGetSeparator);
    const auto typeSeparator = editor->Send(AutoCGetTypeSeparator);
    editor->Send(AutoCSetSeparator, '\n');
    editor->Send(AutoCSetTypeSeparator, '?');
    const auto choose = editor->Send(AutoCGetChooseSingle);
    const auto ignoreCase = editor->Send(AutoCGetIgnoreCase);
    editor->Send(AutoCSetChooseSingle, 1);
    editor->Send(AutoCSetIgnoreCase, 1);
    bool matched = true;
    for (const auto* item : {"", "?2", "ready??2"}) {
        TestEditor::ResetStream(editor, "re!", 2, 2);
        editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>(item));
        const bool insert = std::string_view(item).starts_with("ready");
        if (TestEditor::Text(editor) != (insert ? "ready?!" : "re!") || editor->Send(AutoCActive) ||
            bool(editor->Send(CanUndo)) != insert || editor->Send(GetCurrentPos) != (insert ? 6 : 2)) {
            std::println(stderr, "single candidate=[{}] inserted=[{}]", item, TestEditor::Text(editor));
            matched = false;
        }
        if (editor->Send(CanUndo)) editor->Send(Undo);
        Require(TestEditor::Text(editor) == "re!" && !editor->Send(CanUndo) &&
                    editor->Send(AutoCGetTypeSeparator) == '?',
                "direct completion keeps the type separator and the original prefix after Undo");
    }
    editor->Send(AutoCSetChooseSingle, choose);
    editor->Send(AutoCSetIgnoreCase, ignoreCase);
    const auto order = editor->Send(AutoCGetOrder);
    for (const auto sorting : {Scintilla::Ordering::PerformSort, Scintilla::Ordering::Custom}) {
        editor->Send(AutoCSetOrder, std::to_underlying(sorting));
        TestEditor::ResetStream(editor, "a?", 2, 2);
        editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("a?b?1\na!?2\nz?3"));
        const int index = sorting == Scintilla::Ordering::Custom ? 0 : 1;
        Require(editor->Send(AutoCActive) && editor->Send(AutoCGetCurrent) == index,
                "completion lookup sorts by the entire displayed label before the final type marker");
        editor->Send(AutoCComplete);
        Require(TestEditor::Text(editor) == "a?b", "sorted completion retains an embedded type marker");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "a?" && !editor->Send(CanUndo), "Undo restores the literal prefix");
    }
    editor->Send(AutoCSetOrder, order);
    for (const char* choices : {"\nready", "?2\nready"}) {
        TestEditor::ResetStream(editor, "re!", 2, 2);
        editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>(choices));
        Require(editor->Send(AutoCActive) && editor->Send(AutoCGetCurrent) == 1, "select the matching label");
        editor->Send(LineUp);
        Require(editor->Send(AutoCGetCurrent) == 0, "move to a choice with no label");
        editor->Send(AutoCComplete);
        Require(!editor->Send(AutoCActive) && TestEditor::Text(editor) == "re!" && !editor->Send(CanUndo) &&
                    editor->Send(GetCurrentPos) == 2,
                "selecting an empty popup item must not delete the typed prefix");
    }
    for (const auto* label : {R"(C:\tools\)", R"(\\server\share)", R"(\\server\共享\)", "ready?"}) {
        TestEditor::ResetStream(editor, "");
        const auto choices = std::string(label) + (std::string_view(label) == "ready?" ? "?2\nz" : "\nz");
        editor->Send(AutoCShow, 0, reinterpret_cast<intptr_t>(choices.c_str()));
        editor->Send(AutoCComplete);
        if (TestEditor::Text(editor) != label || editor->Send(AutoCActive)) {
            std::println(stderr, "candidate=[{}] inserted=[{}]", label, TestEditor::Text(editor));
            matched = false;
        }
        editor->Send(Undo);
        Require(TestEditor::Text(editor).empty() && !editor->Send(CanUndo), "single Undo removes the literal item");
    }
    editor->Send(AutoCSetSeparator, separator);
    editor->Send(AutoCSetTypeSeparator, typeSeparator);
    wxYield();
    Require(matched, "the popup preserves literal backslashes and strips only the last type suffix");
}
void CheckCustomOrder(EditorControl* editor) {
    using enum Scintilla::Message;
    using Behaviour = Scintilla::CaseInsensitiveBehaviour;
    const auto order = editor->Send(AutoCGetOrder);
    const auto separator = editor->Send(AutoCGetSeparator);
    const auto ignore = editor->Send(AutoCGetIgnoreCase);
    const auto preference = editor->Send(AutoCGetCaseInsensitiveBehaviour);
    editor->Send(AutoCSetOrder, std::to_underlying(Scintilla::Ordering::Custom));
    editor->Send(AutoCSetSeparator, '\n');
    editor->Send(AutoCSetIgnoreCase, 1);
    for (const auto behaviour : {Behaviour::IgnoreCase, Behaviour::RespectCase}) {
        editor->Send(AutoCSetCaseInsensitiveBehaviour, std::to_underlying(behaviour));
        for (const std::string_view prefix : {"al", "AL", "Al"}) {
            TestEditor::ResetStream(editor, prefix.data(), 2, 2);
            editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("Alps\naltar\nalpha"));
            const bool preferExact = behaviour == Behaviour::RespectCase && prefix == "al";
            Require(editor->Send(AutoCActive) && editor->Send(AutoCGetCurrent) == (preferExact ? 1 : 0),
                    "custom completion order breaks ties after applying the case preference");
            editor->Send(AutoCComplete);
            Require(TestEditor::Text(editor) == (preferExact ? "altar" : "Alps"),
                    "completion inserts the highest priority matching candidate");
        }
    }
    editor->Send(AutoCSetOrder, order);
    editor->Send(AutoCSetSeparator, separator);
    editor->Send(AutoCSetIgnoreCase, ignore);
    editor->Send(AutoCSetCaseInsensitiveBehaviour, preference);
}
void CheckPopupWorkArea(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto bounds = wxDisplay(frame).GetClientArea();
#ifdef __WXGTK__
    if (GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(GTK_WIDGET(frame->GetHandle())))) {
        // Wayland clients cannot position top-level windows. Fullscreen
        // places the owned editor's last visible line at the output edge.
        frame->ShowFullScreen(true);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (frame->GetClientSize().y < bounds.height && std::chrono::steady_clock::now() < deadline) {
            wxYield();
            wxMilliSleep(5);
        }
        Require(frame->GetClientSize().y >= bounds.height, "Wayland compositor applies native fullscreen geometry");
    } else
#endif
        frame->SetSize(bounds.GetRight() - 460, bounds.GetBottom() - 260, 460, 260);
    wxYield();
    std::string scrolled;
    for (int line = 0; line < 80; ++line)
        scrolled += std::string(80, 'x') + char(10);
    scrolled += std::string(180, 'x') + "al";
    TestEditor::ResetStream(editor, scrolled.c_str(), scrolled.size(), scrolled.size());
    editor->Send(GotoPos, scrolled.size());
    wxYield();
    editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha alpine alphabetically_long_candidate"));
    wxYield();
    auto* list = CompletionList(editor);
    const auto scrolledPopup = list ? list->GetParent()->GetScreenRect() : wxRect();
    if (!list || !bounds.Contains(scrolledPopup)) {
        const auto frameRect = frame->GetScreenRect();
        const auto editorRect = editor->GetScreenRect();
        const auto position = editor->Send(GetCurrentPos);
        const auto caret =
            editor->ClientToScreen(wxPoint(static_cast<int>(editor->Send(PointXFromPosition, 0, position)),
                                           static_cast<int>(editor->Send(PointYFromPosition, 0, position))));
        std::println(stderr,
                     "completion boundary: bounds={:d},{:d},{:d},{:d} popup={:d},{:d},{:d},{:d} list={:p} active={:d} "
                     "frame={:d},{:d},{:d},{:d} editor={:d},{:d},{:d},{:d} caret={:d},{:d} DPI={:d},{:d} scale={:.6g} "
                     "first={:d} xOffset={:d}",
                     bounds.x, bounds.y, bounds.width, bounds.height, scrolledPopup.x, scrolledPopup.y,
                     scrolledPopup.width, scrolledPopup.height, static_cast<void*>(list), editor->Send(AutoCActive),
                     frameRect.x, frameRect.y, frameRect.width, frameRect.height, editorRect.x, editorRect.y,
                     editorRect.width, editorRect.height, caret.x, caret.y, editor->GetDPI().x, editor->GetDPI().y,
                     editor->GetContentScaleFactor(), editor->Send(GetFirstVisibleLine), editor->Send(GetXOffset));
    }
    Require(list && bounds.Contains(scrolledPopup), "scrolled popup fits monitor work area at bottom-right edge");
    const auto current = editor->Send(GetCurrentPos);
    const auto caretY =
        editor->ClientToScreen(wxPoint(0, static_cast<int>(editor->Send(PointYFromPosition, 0, current)))).y;
    Require(list->GetParent()->GetScreenRect().GetBottom() <= caretY, "popup opens above caret near monitor bottom");
    editor->Send(AutoCCancel);
    Require(!editor->Send(AutoCActive), "cancel ends completion lifetime");
}
void CheckPopupWheelAndFocus(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
#ifdef __WXGTK__
    // Finish native allocation and clamp before saving the wheel baseline;
    // the core's deferred widening timer also performs this clamp.
    editor->SendSizeEvent();
    NativePaint::Complete(editor);
    editor->Send(LineScroll, 0, 0);
#endif
    const auto firstLine = editor->Send(GetFirstVisibleLine);
    editor->Send(AutoCSetMaxHeight, 4);
    editor->Send(AutoCShow, 2,
                 reinterpret_cast<intptr_t>("alpha alpine amber amble ample anchor ancient angel anger "
                                            "angle animal annual answer antenna antique"));
    auto* list = CompletionList(editor);
#ifdef __WXMSW__
    NativeCompletion::Key(editor, VK_DOWN);
#else
    NativeCompletion::Key(editor, GDK_KEY_Down);
#endif
    Require(list && list->IsRowVisible(0), "native Down keeps earlier visible rows while the new selection fits");
    editor->Send(AutoCSelect, 0, reinterpret_cast<intptr_t>("antique"));
    const auto lineBeforeWheel = editor->Send(GetFirstVisibleLine);
    const auto activeBeforeWheel = editor->Send(AutoCActive);
    auto* focusBeforeWheel = wxWindow::FindFocus();
    NativeCompletion::Wheel(editor);
    const auto lineAfterWheel = editor->Send(GetFirstVisibleLine);
    const auto activeAfterWheel = editor->Send(AutoCActive);
    if (lineAfterWheel != firstLine || !activeAfterWheel)
        std::println(stderr,
                     "completion wheel: first={:d} before={:d} after={:d} active={:d},{:d} "
                     "focus={:p},{:p} editor={:p} list={:p}",
                     firstLine, lineBeforeWheel, lineAfterWheel, activeBeforeWheel, activeAfterWheel,
                     static_cast<void*>(focusBeforeWheel), static_cast<void*>(wxWindow::FindFocus()),
                     static_cast<void*>(editor), static_cast<void*>(list));
    Require(editor->Send(GetFirstVisibleLine) == firstLine && editor->Send(AutoCActive),
            "native wheel scrolls the active completion list while document stays fixed");
    editor->Send(AutoCCancel);
    auto* focusTarget = new wxButton(frame, wxID_ANY, "Focus target");
    editor->SetFocus();
    wxYield();
    editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha alpine"));
    focusTarget->SetFocus();
    wxYield();
    Require(!editor->Send(AutoCActive), "native focus loss ends popup lifetime");
}
void CheckPopup(EditorFrame* frame) {
    auto* editor = frame->Editor();
#ifdef __WXGTK__
    // Start popup assertions with the editor's acknowledged native focus.
    wxString focusFile;
    NativeKeys::FocusEditor(frame, "wxnotepad", focusFile);
    NativePaint::Complete(editor);
    const bool focusReady = editor->HasFocus() && editor->Send(Message::GetFocus);
    if (!focusReady) {
        // The helper already acknowledged; retain the later postcondition's
        // native history without treating it as a new activation timeout.
        NativeKeys::ObserveFocusFailure(frame, GTK_WIDGET(frame->GetHandle()), focusFile, "completion-after-paint", {},
                                        true, 0, 0);
    }
    Require(focusReady, "editor owns native focus after presentation settles");
#endif
    CheckInitialPopup(editor);
    CheckCompletionRange(editor);
    CheckStalePrefixInput(frame);
    CheckExactPopupSelection(editor);
    CheckVirtualCompletion(editor);
    CheckLiteralCandidates(editor);
    CheckCustomOrder(editor);
    CheckPopupWorkArea(frame);
    CheckPopupWheelAndFocus(frame);
    std::print("PASS: native completion popup placement, nonfocusable list, cancellation; DPI={:d}x{:d}",
               editor->GetDPI().x, editor->GetDPI().y);
}
class CompletionPopupApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        TestRenderer::Select(frame->Editor());
#ifdef __WXMSW__
        frame->ShowWithoutActivating();
#else
        frame->Show();
#endif
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "native compositor presents completion test editor");
                CheckPopup(frame);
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

private:
    int result_ = 0;
};
} // namespace
wxIMPLEMENT_APP(CompletionPopupApp);
