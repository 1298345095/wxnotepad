#include "app/editor_frame.h"
#include "editor_test_helpers.h"
#include "native_key_helpers.h"
#include "settings/settings_store.h"
#include <wx/app.h>
#include <wx/menu.h>
#include <array>
#include <algorithm>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
using enum Scintilla::Message;
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void Command(EditorFrame* frame, const char* menu, const char* caption) {
    const auto id = frame->GetMenuBar()->FindMenuItem(menu, caption);
    Require(id != wxNOT_FOUND, caption);
    NativeSearch::Command(frame, id);
}
void Key(EditorFrame* frame, bool increase, bool numlock, bool control = false) {
#ifdef __WXMSW__
    Require(NativeSearch::WindowsShortcut(frame->Editor(), increase ? VK_ADD : VK_SUBTRACT,
                                          {{VK_CONTROL, static_cast<BYTE>(control ? 0x80 : 0)},
                                           {VK_MENU, 0x80},
                                           {VK_SHIFT, 0},
                                           {VK_NUMLOCK, static_cast<BYTE>(numlock)}}),
            "native Alt keypad gesture reaches the owned editor");
#else
    if (wxGetKeyState(WXK_NUMLOCK) != numlock) NativeKeys::Shortcut(frame, WXK_NUMLOCK, false);
    Require(wxGetKeyState(WXK_NUMLOCK) == numlock, "private native Num Lock state is observed");
    NativeKeys::Shortcut(frame, increase ? WXK_NUMPAD_ADD : WXK_NUMPAD_SUBTRACT, control, true);
#endif
}
void ClearDocument(EditorFrame* frame) {
    auto* editor = frame->Editor();
    auto* edit = frame->GetMenuBar()->GetMenu(frame->GetMenuBar()->FindMenu("Edit"));
    const auto clear = frame->GetMenuBar()->FindMenuItem("Edit", "Clear Document");
    Require(clear != wxNOT_FOUND, "Edit exposes Clear Document");
    const auto& items = edit->GetMenuItems();
    const auto found =
        std::find_if(items.begin(), items.end(), [clear](const auto* item) { return item->GetId() == clear; });
    Require(found != items.begin() && found != items.end() && (*std::prev(found))->IsSeparator() &&
                std::next(found) != items.end() && (*std::next(found))->GetItemLabelText() == "Clear Clipboard",
            "Clear Document occupies the original position before the distinct Clear Clipboard command");
    constexpr const char* text = "first\r\n中文😀\nlast";
    for (const auto& selection : std::array<std::pair<int, int>, 3>{{{0, 0}, {2, 9}, {9, 2}}}) {
        TestEditor::ResetStream(editor, text, selection.first, selection.second);
        Command(frame, "Edit", "Clear Document");
        Require(TestEditor::Text(editor).empty() && editor->Send(GetModify) && editor->Send(CanUndo) &&
                    !editor->Send(CanRedo),
                "Clear Document removes all text independent of the selected range, as original SCI_CLEARALL");
        TestEditor::RequireSelection(editor, 0, 0, "Clear Document resets the selection to document start");
        Command(frame, "Edit", "Undo");
        Require(TestEditor::Text(editor) == text && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                    editor->Send(CanRedo),
                "one Undo restores the full document and clean save point");
        TestEditor::RequireSelection(editor, selection.first, selection.second,
                                     "Undo restores the original selection and its direction");
        Command(frame, "Edit", "Redo");
        Require(TestEditor::Text(editor).empty() && editor->Send(GetModify) && !editor->Send(CanRedo),
                "Redo repeats the original whole-document deletion");
    }
    for (const bool rectangle : {false, true}) {
        TestEditor::ResetStream(editor, "abc\ndef", 1, 2);
        if (rectangle) {
            editor->Send(SetRectangularSelectionAnchor, 1);
            editor->Send(SetRectangularSelectionCaret, 6);
        } else {
            editor->Send(AddSelection, 6, 5);
        }
        const auto original = [&] {
            Require(editor->Send(GetSelections) == 2 && bool(editor->Send(SelectionIsRectangle)) == rectangle &&
                        editor->Send(GetSelectionNAnchor, 0) == 1 && editor->Send(GetSelectionNCaret, 1) == 6,
                    "Undo restores both rows and the original selection mode");
        };
        const auto cleared = [&] {
            Require(TestEditor::Text(editor).empty() && editor->Send(GetSelections) == 1 &&
                        !editor->Send(SelectionIsRectangle) && editor->Send(GetCurrentPos) == 0,
                    "Clear Document and Redo leave a single stream caret");
        };
        original();
        Command(frame, "Edit", "Clear Document");
        cleared();
        Command(frame, "Edit", "Undo");
        original();
        Command(frame, "Edit", "Redo");
        cleared();
    }
    TestEditor::ResetStream(editor, text, 9, 2);
    editor->Send(SetReadOnly, 1);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame->GetMenuBar()->IsEnabled(clear),
            "original Clear Document remains enabled on a nonempty read-only document");
    Command(frame, "Edit", "Clear Document");
    Require(TestEditor::Text(editor) == text && !editor->Send(GetModify) && !editor->Send(CanUndo),
            "read-only SCI_CLEARALL retains text, save point and history");
    TestEditor::RequireSelection(editor, 0, 0, "original read-only Clear Document still resets the selection");
    editor->Send(SetReadOnly, 0);
    TestEditor::ResetStream(editor, "");
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(!frame->GetMenuBar()->IsEnabled(clear), "Clear Document is disabled for an empty document");
}
void Boundary(EditorFrame* frame, SettingsStore& settings) {
    auto* editor = frame->Editor();
#ifndef __WXMSW__
    const bool previousNumlock = wxGetKeyState(WXK_NUMLOCK);
#endif
    for (bool numlock : {false, true}) {
        for (bool increase : {false, true}) {
            settings.values.longLinesLimit = 80;
            editor->Send(SetEdgeColumn, 22); // Effective fill-column differs from the original global value.
            editor->Send(SetEdgeMode, 0);
            TestEditor::ResetStream(editor, "009", 3, 0);
            editor->Send(InsertText, 3, reinterpret_cast<intptr_t>("!"));
            editor->Send(Undo);
            editor->Send(SetSel, 3, 0);
            const auto zoom = editor->Send(GetZoom);
            Key(frame, increase, numlock);
            Require(editor->Send(GetEdgeMode) == 1 && editor->Send(GetEdgeColumn) == 22,
                    "first Alt keypad press enables a hidden marker without moving its effective boundary");
            Key(frame, increase, numlock);
            Require(editor->Send(GetEdgeColumn) == (increase ? 81 : 79),
                    "visible marker adjusts the original global boundary rather than the modeline override");
            Require(TestEditor::Text(editor) == "009" && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                        editor->Send(CanRedo) && editor->Send(GetZoom) == zoom,
                    "boundary shortcuts preserve text, save point, pending Redo and zoom");
            TestEditor::RequireSelection(editor, 3, 0, "boundary shortcuts retain reversed selection");
            Key(frame, true, numlock, true);
            Require(TestEditor::Text(editor) == "010" && editor->Send(GetEdgeColumn) == (increase ? 81 : 79),
                    "Ctrl+Alt keypad increases the selected number without changing the boundary");
            Key(frame, false, numlock, true);
            Require(TestEditor::Text(editor) == "009" && editor->Send(GetEdgeColumn) == (increase ? 81 : 79),
                    "Ctrl+Alt keypad decreases the selected number without changing the boundary");
        }
    }
    for (const auto& [column, increase] : std::array<std::pair<int, bool>, 2>{{{0, false}, {4096, true}}}) {
        settings.values.longLinesLimit = column;
        editor->Send(SetEdgeColumn, column);
        Key(frame, increase, false);
        Require(editor->Send(GetEdgeColumn) == column, "Alt keypad respects original inclusive bounds 0 and 4096");
    }
    editor->Send(SetReadOnly, 1);
    settings.values.longLinesLimit = 80;
    Key(frame, true, false);
    Require(editor->Send(GetEdgeColumn) == 81 && editor->Send(GetReadOnly),
            "long-line boundary remains adjustable in read-only documents");
    editor->Send(SetReadOnly, 0);
#ifndef __WXMSW__
    if (wxGetKeyState(WXK_NUMLOCK) != previousNumlock) NativeKeys::Shortcut(frame, WXK_NUMLOCK, false);
#endif
}
class DocumentControlsApp final : public wxApp {
public:
    bool OnInit() override {
        const bool probe = argc >= 6 && argv[1] == "--preferences";
        settings_ = std::make_unique<SettingsStore>();
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame, probe](bool ready) {
            try {
                Require(ready, "owned editor is presented before native shortcuts");
                if (probe) {
                    if (argc == 7)
                        Require(frame->Open(argv[6]).status == OpenStatus::Opened,
                                "open the file-variable boundary fixture");
                    auto* editor = frame->Editor();
                    Require(editor->Send(GetEdgeMode) == wxAtoi(argv[2]) &&
                                editor->Send(GetEdgeColumn) == wxAtoi(argv[3]),
                            "ordinary process startup imports saved marker and effective boundary");
                    const wxString action = argv[4];
                    if (action != "keep") Key(frame, action != "decrease", false);
                    Require(editor->Send(GetEdgeColumn) == wxAtoi(argv[5]),
                            "native keypad updates the original effective boundary");
                    if (action == "explicit") Command(frame, "Settings", "Save Settings Now");
                } else {
                    ClearDocument(frame);
                    Boundary(frame, *settings_);
                }
                std::puts("PASS: original Clear Document and Alt keypad boundary controls");
            } catch (const std::exception& error) {
                std::fprintf(stderr, "FAIL: %s\n", error.what());
                result_ = 1;
            }
            frame->Editor()->Send(SetSavePoint);
            if (probe)
                frame->Close();
            else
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
wxIMPLEMENT_APP(DocumentControlsApp);
