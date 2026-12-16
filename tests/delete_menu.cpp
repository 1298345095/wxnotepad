#include "native_fixture.h"
#include "app/editor_frame.h"
#include "app/localization.h"
#include "diagnostics/print.h"
#include "delete_menu_reference.h"
#include "document/document_session.h"
#include "editor_test_helpers.h"
#include "file_helpers.h"
#include "native_key_helpers.h"
#include "protected_style.h"
#include "settings/settings_store.h"
#include <SciLexer.h>
#include <array>
#include <memory>
#include <wx/menu.h>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}
constexpr std::array<const char*, 4> labels = {"Delete &Line Left\tCtrl+Shift+Back",
                                               "Delete Li&ne Right\tCtrl+Shift+Del", "Delete Word Le&ft\tCtrl+Back",
                                               "Delete Word Ri&ght\tCtrl+Del"};
constexpr size_t DeleteGroupStart = 8;
constexpr size_t TimestampGroupSize = 2;
std::array<int, 4> MenuCommands(const EditorFrame* frame, int language) {
    // Literal captions from the pinned original's three release resource files.
    constexpr std::array<const char*, 4> simplified = {"删除到行左端(&L)\tCtrl+Shift+Back",
                                                       "删除到行右端(&N)\tCtrl+Shift+Del",
                                                       "删除左侧单词(&F)\tCtrl+Back", "删除右侧单词(&G)\tCtrl+Del"};
    constexpr std::array<const char*, 4> traditional = {"刪除到行左端(&L)\tCtrl+Shift+Back",
                                                        "刪除到行右端(&N)\tCtrl+Shift+Del",
                                                        "刪除左側單詞(&F)\tCtrl+Back", "刪除右側單詞(&G)\tCtrl+Del"};
    const auto* expectedLabels = &labels;
    if (language == 2052) expectedLabels = &simplified;
    if (language == 1028) expectedLabels = &traditional;
    const auto* bar = frame->GetMenuBar();
    const auto special = bar->FindMenuItem(wxGetTranslation("&Edit"), wxGetTranslation("Spec&ial"));
    Require(special != wxNOT_FOUND, "Edit exposes the original Special submenu");
    auto* menu = bar->FindItem(special)->GetSubMenu();
    if (menu && menu->GetMenuItemCount() != DeleteGroupStart + labels.size() + TimestampGroupSize) {
        std::println(stderr, "Special item count: {}", menu->GetMenuItemCount());
        for (const auto* item : menu->GetMenuItems())
            std::println(stderr, "  '{}' separator={}", item->GetItemLabel().utf8_str().data(), item->IsSeparator());
    }
    Require(menu && menu->GetMenuItemCount() == DeleteGroupStart + labels.size() + TimestampGroupSize,
            "Special exposes the four missing deletion commands");
    Require(menu->FindItemByPosition(DeleteGroupStart - 1)->IsSeparator(),
            "deletion commands start a separate original group");
    const size_t timestampGroupStart = DeleteGroupStart + labels.size();
    Require(menu->FindItemByPosition(timestampGroupStart)->IsSeparator(),
            "timestamp command retains its separate original group after deletion commands");
    const char* timestampLabel = language == 2052   ? "更新时间戳(&T)\tShift+F5"
                                 : language == 1028 ? "更新時間戳(&T)\tShift+F5"
                                                    : "Update &Timestamps\tShift+F5";
    const auto* timestamp = menu->FindItemByPosition(timestampGroupStart + 1);
    Require(timestamp->GetItemLabel() == wxString::FromUTF8(timestampLabel),
            "timestamp label, mnemonic, hint and trailing position match the approved menu addition");
    const auto timestampAccelerator = std::unique_ptr<wxAcceleratorEntry>(timestamp->GetAccel());
    Require(timestampAccelerator && timestampAccelerator->GetKeyCode() == WXK_F5 &&
                timestampAccelerator->GetFlags() == wxACCEL_SHIFT,
            "timestamp hint creates the exact original Shift+F5 native accelerator");
    std::array<int, 4> commands{};
    for (size_t index = 0; index < labels.size(); ++index) {
        const auto* item = menu->FindItemByPosition(DeleteGroupStart + index);
        Require(item->GetItemLabel() == wxString::FromUTF8((*expectedLabels)[index]),
                "deletion labels, mnemonics, hints and order match the pinned original");
        const auto accelerator = std::unique_ptr<wxAcceleratorEntry>(item->GetAccel());
        Require(accelerator && accelerator->GetKeyCode() == (index % 2 == 0 ? WXK_BACK : WXK_DELETE) &&
                    accelerator->GetFlags() == (wxACCEL_CTRL | (index < 2 ? wxACCEL_SHIFT : 0)),
                "displayed deletion hints create the exact original native accelerators");
        commands[index] = item->GetId();
    }
    return commands;
}
void DeleteKey(EditorFrame* frame, int command) {
    const bool left = command % 2 == 0;
    const bool shift = command < 2;
#ifdef __WXMSW__
    const bool handled = NativeSearch::WindowsShortcut(
        frame->Editor(), left ? VK_BACK : VK_DELETE,
        {{VK_CONTROL, 0x80}, {VK_MENU, 0}, {VK_SHIFT, static_cast<BYTE>(shift ? 0x80 : 0)}});
    Require(handled || frame->Editor()->Send(Scintilla::Message::GetLength) == 0,
            "native deletion shortcut reaches the delivered menu accelerator");
#else
    class InputModifiers final : public wxEventFilter {
    public:
        explicit InputModifiers(int key) : key_(key) { wxEvtHandler::AddFilter(this); }
        ~InputModifiers() override { wxEvtHandler::RemoveFilter(this); }
        int FilterEvent(wxEvent& event) override {
            if (event.GetEventType() == wxEVT_CHAR_HOOK && static_cast<wxKeyEvent&>(event).GetKeyCode() == key_)
                modifiers_ = static_cast<wxKeyEvent&>(event).GetModifiers();
            return Event_Skip;
        }
        int Modifiers() const { return modifiers_; }

    private:
        int modifiers_ = -1;
        int key_;
    };
    InputModifiers input(left ? WXK_BACK : WXK_DELETE);
    wxString focusFile;
    NativeKeys::FocusEditor(frame, "wxnotepad", focusFile);
    bool released = false;
    NativeKeys::KeyReleaseObserver observer(left ? WXK_BACK : WXK_DELETE, released, nullptr);
    const auto request = wxString("key:ctrl+") + (shift ? "shift+" : "") + (left ? "BackSpace" : "Delete");
    {
        wxFFile file(focusFile, "wb");
        file.Write(NativeTrace::Request(request));
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!released && std::chrono::steady_clock::now() < deadline) {
        NativeSearch::DispatchEvents(frame);
        wxMilliSleep(10);
    }
    Require(released, "actual private-display deletion key reaches the owned native editor");
    std::println("Native deletion modifiers: observed={} expected={}", input.Modifiers(),
                 wxMOD_CONTROL | (shift ? wxMOD_SHIFT : 0));
    Require(input.Modifiers() == (wxMOD_CONTROL | (shift ? wxMOD_SHIFT : 0)),
            "native deletion hook receives the requested Control and Shift modifiers");
#endif
    NativeSearch::DispatchEvents(frame);
}
void Prepare(EditorControl* editor, const DeleteReference::Fixture& row) {
    using enum Scintilla::Message;
    TestEditor::ResetStream(editor, row.text, row.anchor, row.caret);
    editor->Send(ShowLines, 0, editor->Send(GetLineCount));
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    constexpr int Rectangle = 1;
    constexpr int MultipleCarets = 2;
    constexpr int MultipleRanges = 3;
    constexpr int Folded = 4;
    if (row.setup == Rectangle) {
        editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Rectangle));
        editor->Send(SetRectangularSelectionAnchor, row.anchor);
        editor->Send(SetRectangularSelectionCaret, row.caret);
    } else if (row.setup == MultipleCarets || row.setup == MultipleRanges) {
        editor->Send(SetSelection, row.caret, row.anchor);
        editor->Send(AddSelection, row.setup == MultipleCarets ? 11 : 12, row.setup == MultipleCarets ? 11 : 10);
    } else if (row.setup == Folded) {
        constexpr auto base = std::to_underlying(Scintilla::FoldLevel::Base);
        editor->Send(SetFoldLevel, 0, base | std::to_underlying(Scintilla::FoldLevel::HeaderFlag));
        editor->Send(SetFoldLevel, 1, base + 1);
        editor->Send(SetFoldLevel, 2, base);
        editor->Send(FoldLine, 0, std::to_underlying(Scintilla::FoldAction::Contract));
    }
    editor->Send(SetReadOnly, row.readonly);
}
void Compare(EditorControl* editor, const DeleteReference::State& expected, const char* name, const char* phase) {
    using enum Scintilla::Message;
    std::string visible;
    for (intptr_t line = 0; line < editor->Send(GetLineCount); ++line)
        visible += editor->Send(GetLineVisible, line) ? '1' : '0';
    bool matches = TestEditor::Text(editor) == expected.text && editor->Send(GetSelectionMode) == expected.mode &&
                   editor->Send(GetMainSelection) == expected.main &&
                   editor->Send(GetSelections) == expected.selections &&
                   bool(editor->Send(GetModify)) == expected.modified && bool(editor->Send(CanUndo)) == expected.undo &&
                   bool(editor->Send(CanRedo)) == expected.redo && visible == expected.visible;
    for (int index = 0; index < expected.selections; ++index) {
        const auto& range = expected.ranges[index];
        matches = matches && editor->Send(GetSelectionNAnchor, index) == range.anchor &&
                  editor->Send(GetSelectionNCaret, index) == range.caret &&
                  editor->Send(GetSelectionNAnchorVirtualSpace, index) == range.anchorVirtual &&
                  editor->Send(GetSelectionNCaretVirtualSpace, index) == range.caretVirtual;
    }
    if (!matches) {
        std::println(stderr,
                     "Deletion mismatch: {} / {}; text='{}' expected='{}'; mode={} main={} selections={} "
                     "anchor={} caret={} modified={} undo={} redo={} visible={}",
                     name, phase, TestEditor::Text(editor), expected.text, editor->Send(GetSelectionMode),
                     editor->Send(GetMainSelection), editor->Send(GetSelections), editor->Send(GetAnchor),
                     editor->Send(GetCurrentPos), editor->Send(GetModify), editor->Send(CanUndo), editor->Send(CanRedo),
                     visible);
        throw TestEditor::Failure(
            "native deletion text, all selections, folding and history match original observations");
    }
}
void DeleteColumnLineFragments(EditorControl* editor) {
    using enum Scintilla::Message;
    for (const bool reverse : {false, true}) {
        for (const auto command : {DelLineLeft, DelLineRight}) {
            const bool left = command == DelLineLeft;
            TestEditor::ResetStream(editor, "abc\rdef\nghi\nTAIL");
            const int top = left ? 3 : 0;
            const int bottom = top + 8;
            editor->Send(SetRectangularSelectionAnchor, reverse ? bottom : top);
            editor->Send(SetRectangularSelectionCaret, reverse ? top : bottom);
            editor->Send(command);
            const auto check = [&] {
                Require(TestEditor::Text(editor) == "\r\n\n\nTAIL" && editor->Send(GetSelections) == 3 &&
                            editor->Send(GetSelectionEmpty) && editor->Send(GetSelectionNCaret, 1) == 2,
                        "deleting to either line boundary keeps the row between CR and LF");
            };
            check();
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "abc\rdef\nghi\nTAIL" && !editor->Send(CanUndo) &&
                        editor->Send(GetRectangularSelectionAnchor) == (reverse ? bottom : top),
                    "Undo restores the column and its mixed endings");
            editor->Send(Redo);
            check();
            // With a nonempty rectangle each row still edits from its caret.
            // For left deletion this is the right edge, and vice versa.
            TestEditor::ResetStream(editor, "abc\rdef\nghi\nTAIL");
            const auto anchor = (reverse ? 8 : 0) + (left ? 0 : 3);
            editor->Send(SetRectangularSelectionAnchor, anchor);
            editor->Send(SetRectangularSelectionCaret, reverse ? top : bottom);
            Require(!editor->Send(GetSelectionEmpty), "each row has a nonempty selection");
            editor->Send(command);
            check();
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "abc\rdef\nghi\nTAIL" && !editor->Send(CanUndo) &&
                        editor->Send(GetRectangularSelectionAnchor) == anchor &&
                        editor->Send(GetRectangularSelectionCaret) == (reverse ? top : bottom),
                    "Undo restores both corners of a nonempty column");
            editor->Send(Redo);
            check();
        }
        TestEditor::ResetStream(editor, "abcX\nx\nabcY");
        editor->Send(SetRectangularSelectionAnchor, reverse ? 10 : 3);
        editor->Send(SetRectangularSelectionCaret, reverse ? 3 : 10);
        const auto space = editor->Send(GetSelectionNCaretVirtualSpace, 1);
        Require(space > 0, "column crosses a shorter row");
        editor->Send(DelLineRight);
        editor->Send(DelLineRight);
        Require(TestEditor::Text(editor) == "abc\nx\nabc" && editor->Send(GetSelectionNCaretVirtualSpace, 1) == space,
                "Delete Line Right leaves virtual space untouched");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "abcX\nx\nabcY" && !editor->Send(CanUndo),
                "repeated Delete Line Right at the line ends creates no history");
        editor->Send(Clear);
        editor->Send(DelLineLeft);
        Require(TestEditor::Text(editor) == "\n\n" && editor->Send(GetSelections) == 3 &&
                    editor->Send(GetSelectionNCaretVirtualSpace, 1) == 0,
                "Delete Line Left from thin carets removes the real text on each row");
        for (const bool fromLeft : {false, true}) {
            TestEditor::ResetStream(editor, "abcXY\nx\nabcUV");
            const int column = fromLeft ? 3 : 4;
            const auto anchor = (reverse ? 8 : 0) + (fromLeft ? 4 : 3);
            const auto caret = (reverse ? 0 : 8) + column;
            editor->Send(SetRectangularSelectionAnchor, anchor);
            editor->Send(SetRectangularSelectionCaret, caret);
            const auto gap = editor->Send(GetSelectionNCaretVirtualSpace, 1);
            Require(gap > 0 && !editor->Send(GetSelectionEmpty), "a nonempty rectangle spans a short row");
            editor->Send(DelLineRight);
            const auto check = [&] {
                Require(TestEditor::Text(editor) == (fromLeft ? "abc\nx\nabc" : "abcX\nx\nabcU") &&
                            editor->Send(GetSelections) == 3 && editor->Send(GetSelectionEmpty) &&
                            editor->Send(GetSelectionNCaretVirtualSpace, 1) == gap,
                        "Delete Line Right does not pad a short row inside a nonempty rectangle");
            };
            check();
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "abcXY\nx\nabcUV" && !editor->Send(CanUndo) &&
                        editor->Send(GetRectangularSelectionAnchor) == anchor &&
                        editor->Send(GetRectangularSelectionCaret) == caret,
                    "Undo restores the original rectangle across a short row");
            editor->Send(Redo);
            check();
        }
    }
}
void RepeatedColumnDeletion(EditorControl* editor) {
    using enum Scintilla::Message;
    TestEditor::UseFixedWidthFont(editor);
    DeleteColumnLineFragments(editor);
    const auto backspace = editor->Send(GetBackSpaceUnIndents);
    editor->SetIndentationWidths(8, 4);
    for (const bool reverse : {false, true}) {
        for (const auto command : {Clear, DeleteBack, DeleteBackNotLine, Cut}) {
            TestEditor::ResetStream(editor, "012345A\n\tXYZ\n012345B");
            const auto bottom = editor->Send(PositionFromLine, 2) + 6;
            editor->Send(SetRectangularSelectionAnchor, reverse ? bottom : 2);
            editor->Send(SetRectangularSelectionCaret, reverse ? 2 : bottom);
            Require(editor->Send(GetSelectionNStart, 1) == 8 && editor->Send(GetSelectionNEnd, 1) == 9,
                    "the selected column spans only the tab in the middle row");
            editor->Send(command);
            const auto check = [&] {
                Require(TestEditor::Text(editor) == "01A\nXYZ\n01B" && editor->Send(GetSelections) == 3 &&
                            editor->Send(GetSelectionEmpty) && editor->Send(GetSelectionNCaret, 1) == 4,
                        "the middle caret stays at the start of the deleted tab");
            };
            check();
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "012345A\n\tXYZ\n012345B" && editor->Send(SelectionIsRectangle) &&
                        editor->Send(GetRectangularSelectionAnchor) == (reverse ? bottom : 2),
                    "Undo restores the selected column across the tab");
            editor->Send(Redo);
            check();
            editor->Send(Clear);
            Require(TestEditor::Text(editor) == "01\nYZ\n01",
                    "the next Delete removes the character adjacent to each cleared range");
        }
    }
    for (const int policy : {2, 1}) {
        editor->Send(SetBackSpaceUnIndents, policy);
        TestEditor::ResetStream(editor, "abcd\r    \n1234\nTAIL");
        editor->Send(SetRectangularSelectionAnchor, 4);
        editor->Send(SetRectangularSelectionCaret, 14);
        editor->Send(DeleteBack);
        Require(TestEditor::Text(editor) == "abc\r\n\n123\nTAIL" && editor->Send(GetSelections) == 3,
                "smart column Backspace preserves a row when removing its entire indentation");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "abcd\r    \n1234\nTAIL" && !editor->Send(CanUndo),
                "one Undo restores the indent and mixed endings");
    }
    TestEditor::ResetStream(editor, "abcdefgh\r\t\n12345678\nTAIL");
    editor->Send(SetRectangularSelectionAnchor, 8);
    editor->Send(SetRectangularSelectionCaret, 19);
    editor->Send(DeleteBack);
    Require(TestEditor::Text(editor) == "abcdefg\r    \n1234567\nTAIL",
            "a partial unindent keeps the original separators around the remaining spaces");
    editor->SetIndentationWidths(4, 4);
    editor->Send(SetBackSpaceUnIndents, backspace);
    for (const bool reverse : {false, true}) {
        for (const auto command : {DeleteBack, DeleteBackNotLine}) {
            TestEditor::ResetStream(editor, "a\rb\nc\nTAIL");
            editor->Send(SetRectangularSelectionAnchor, reverse ? 5 : 1);
            editor->Send(SetRectangularSelectionCaret, reverse ? 1 : 5);
            Require(editor->Send(GetSelectionEmpty), "column carets at the ends of three rows");
            editor->Send(command);
            Require(TestEditor::Text(editor) == "\r\n\n\nTAIL" && editor->Send(GetSelections) == 3,
                    "rectangular Backspace keeps the empty row between CR and LF");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "a\rb\nc\nTAIL" && editor->Send(SelectionIsRectangle) &&
                        !editor->Send(CanUndo),
                    "Undo restores all three zero-width carets");
        }
        TestEditor::ResetStream(editor, "abc1\n\nx\nabc2\nTAIL");
        editor->Send(SetRectangularSelectionAnchor, reverse ? 11 : 3);
        editor->Send(SetRectangularSelectionCaret, reverse ? 3 : 11);
        editor->Send(Clear);
        Require(TestEditor::Text(editor) == "abc\n\nx\nabc\nTAIL" && editor->Send(GetSelections) == 4 &&
                    editor->Send(SelectionIsRectangle) && editor->Send(GetSelectionEmpty),
                "zero-width Delete skips short rows without changing rectangle mode");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "abc1\n\nx\nabc2\nTAIL" && !editor->Send(CanUndo),
                "one Undo restores a zero-width column deletion");
        for (const auto command : {Clear, DeleteBack, DeleteBackNotLine}) {
            TestEditor::ResetStream(editor, "a\rb\nc\nTAIL");
            editor->Send(SetRectangularSelectionAnchor, reverse ? 5 : 0);
            editor->Send(SetRectangularSelectionCaret, reverse ? 0 : 5);
            editor->Send(command);
            Require(TestEditor::Text(editor) == "\r\n\n\nTAIL" && editor->Send(GetSelections) == 3,
                    "deleting a whole column keeps the row between CR and LF");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "a\rb\nc\nTAIL" && editor->Send(SelectionIsRectangle) &&
                        !editor->Send(CanUndo),
                    "Undo restores the mixed endings and rectangle together");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == "\r\n\n\nTAIL" && editor->Send(GetSelections) == 3,
                    "Redo retains each mixed-ending row");
        }
        TestEditor::ResetStream(editor, "Xa\rXb\nXc\nTAIL");
        editor->Send(SetRectangularSelectionAnchor, reverse ? 7 : 0);
        editor->Send(SetRectangularSelectionCaret, reverse ? 0 : 7);
        editor->Send(Clear);
        Require(TestEditor::Text(editor) == "a\rb\nc\nTAIL", "first column deletion keeps the second column");
        editor->Send(Clear);
        Require(TestEditor::Text(editor) == "\r\n\n\nTAIL" && editor->Send(GetSelections) == 3,
                "repeated column deletion also keeps the row between CR and LF");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "a\rb\nc\nTAIL" && editor->Send(GetSelections) == 3,
                "Undo restores the second column");
        TestEditor::ResetStream(editor, "abcX1\n\nx\nabcX2\nTAIL");
        editor->Send(SetRectangularSelectionAnchor, reverse ? 13 : 3);
        editor->Send(SetRectangularSelectionCaret, reverse ? 3 : 13);
        editor->Send(Clear);
        Require(TestEditor::Text(editor) == "abc1\n\nx\nabc2\nTAIL" &&
                    editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Thin),
                "clearing a column leaves thin carets spanning two shorter rows");
        editor->Send(Clear);
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "abc\n\nx\nabc\nTAIL",
                    "Delete at virtual column carets must not insert spaces");
            Require(editor->Send(GetSelectionEmpty) && editor->Send(GetSelections) == 4 &&
                        editor->Send(GetRectangularSelectionAnchor) == (reverse ? 10 : 3) &&
                        editor->Send(GetRectangularSelectionCaret) == (reverse ? 3 : 10),
                    "each repeated Delete moves the bottom corner with earlier changes");
        };
        check();
        editor->Send(Clear);
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "abc1\n\nx\nabc2\nTAIL" && editor->Send(GetSelections) == 4,
                "Delete beyond the ends of all four rows creates no history");
        editor->Send(Redo);
        check();
    }
}
void WordDeletionAtCarets(EditorFrame* frame, const std::array<int, 4>& commands) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    for (const auto command : {DelWordLeft, DelWordRight, DelWordRightEnd}) {
        const bool left = command == DelWordLeft;
        const auto before = left ? "keep words" : "words keep";
        const auto after = left ? "keep " : command == DelWordRightEnd ? " keep" : "keep";
        for (const bool reverse : {false, true}) {
            const auto first = left ? 7 : 0;
            const auto second = left ? 10 : 2;
            const auto a = reverse ? second : first;
            const auto b = reverse ? first : second;
            TestEditor::ResetStream(editor, before, a, a);
            editor->Send(SetMultipleSelection, 1);
            editor->Send(SetAdditionalSelectionTyping, 1);
            editor->Send(AddSelection, b, b);
            editor->Send(command);
            Require(TestEditor::Text(editor) == after, "overlapping word messages cannot delete the neighboring word");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetSelectionNCaret, 0) == a && editor->Send(GetSelectionNCaret, 1) == b,
                    "Undo restores both overlapping word carets in their original order");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == after, "Redo preserves the neighboring word");
        }
        const auto second = left ? 7 : 2;
        TestEditor::ResetStream(editor, before, left ? 9 : 1, left ? 10 : 0);
        editor->Send(AddSelection, second, second);
        editor->Send(SetMainSelection, 0);
        editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
        editor->Send(command);
        Require(TestEditor::Text(editor) == after,
                "overlapping line-mode word deletions must not reach the neighboring word");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetSelectionNCaret, 1) == second && editor->Send(GetMainSelection) == 0,
                "Undo restores the main line and secondary word caret");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == after, "Redo removes only the original word in line mode");
    }
    struct Fixture {
        const char* before;
        intptr_t first;
        intptr_t second;
        bool left;
        const char* after;
        intptr_t remainingSpace = 0;
    };
    for (const auto& [before, first, second, left, after, unusedSpace] :
         {Fixture{"keep word\n  text", 9, 12, true, "keep \ntext"},
          Fixture{"keep word\r\ntext", 9, 11, true, "keep text"}, Fixture{"one two\n\ntext", 0, 8, false, "two\ntext"},
          Fixture{"keep words", 7, 10, true, "keep "}, Fixture{"words keep", 0, 2, false, "keep"}}) {
        for (const bool reverse : {false, true}) {
            const auto a = reverse ? second : first;
            const auto b = reverse ? first : second;
            TestEditor::ResetStream(editor, before, a, a);
            editor->Send(SetMultipleSelection, 1);
            editor->Send(SetAdditionalSelectionTyping, 1);
            editor->Send(AddSelection, b, b);
            NativeSearch::Command(frame, commands[left ? 2 : 3]);
            Require(TestEditor::Text(editor) == after,
                    "word deletion respects each caret's original word or line boundary");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetSelectionNCaret, 0) == a && editor->Send(GetSelectionNCaret, 1) == b,
                    "one Undo restores both word deletion carets");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == after, "Redo restores only the requested word deletions");
        }
    }
    const auto spaces = editor->Send(GetVirtualSpaceOptions);
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    for (const auto& [before, caret, other, left, after, remainingSpace] :
         {Fixture{"keep word\n  text", 9, 12, true, "keep \ntext"},
          Fixture{"one two\n\ntext", 8, 0, false, "two\ntext"}, Fixture{"aa\nBBB\n\ncc", 2, 7, false, "aa  BBB\ncc"},
          Fixture{"keep word\n\ncc", 10, 9, true, "keep \n\ncc", 1}}) {
        TestEditor::ResetStream(editor, before, caret, caret);
        editor->Send(SetSelectionNAnchorVirtualSpace, 0, 2);
        editor->Send(SetSelectionNCaretVirtualSpace, 0, 2);
        editor->Send(AddSelection, other, other);
        NativeSearch::Command(frame, commands[left ? 2 : 3]);
        Require(TestEditor::Text(editor) == after, "a virtual caret cannot borrow the other row's deletion command");
        Require(editor->Send(GetSelectionNCaretVirtualSpace, 0) == remainingSpace &&
                    editor->Send(GetSelectionNAnchorVirtualSpace, 0) == remainingSpace,
                "word deletion keeps the caret and anchor together in virtual space");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) &&
                    editor->Send(GetSelectionNCaretVirtualSpace, 0) == 2,
                "Undo restores virtual columns before word deletion");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == after, "Redo keeps text outside both deletion ranges");
    }
    editor->Send(SetVirtualSpaceOptions, spaces);
}
void SharedVirtualDeletion(EditorFrame* frame, int backWord) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto saved = editor->Send(GetVirtualSpaceOptions);
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    for (const auto command : {Clear, DelLineRight, DelWordRight, DelWordRightEnd, DelWordLeft}) {
        const bool left = command == DelWordLeft;
        const char* before = left ? "ab\r\n" : "abX";
        const int end = left ? 4 : 3;
        const int physical = left ? 4 : 2;
        const int space = left ? 1 : 2;
        for (const int index : {0, 1}) {
            const int first = index ? physical : end;
            const int second = index ? end : physical;
            TestEditor::ResetStream(editor, before, first, first);
            editor->Send(SetMultipleSelection, 1);
            editor->Send(SetAdditionalSelectionTyping, 1);
            editor->Send(AddSelection, second, second);
            editor->Send(SetSelectionNAnchorVirtualSpace, index, 2);
            editor->Send(SetSelectionNCaretVirtualSpace, index, 2);
            const auto matches = [&](const char* text, int pos, int other, int gap) {
                return TestEditor::Text(editor) == text && editor->Send(GetSelections) == 2 &&
                       editor->Send(GetSelectionEmpty) && editor->Send(GetMainSelection) == 1 &&
                       editor->Send(GetSelectionNCaret, index) == pos &&
                       editor->Send(GetSelectionNCaretVirtualSpace, index) == gap &&
                       editor->Send(GetSelectionNAnchorVirtualSpace, index) == gap &&
                       editor->Send(GetSelectionNCaret, 1 - index) == other &&
                       !editor->Send(GetSelectionNCaretVirtualSpace, 1 - index);
            };
            Require(matches(before, end, physical, 2), "the two deletion carets are independent");
            if (left)
                NativeSearch::Command(frame, backWord);
            else
                editor->Send(command);
            Require(matches("ab", 2, 2, space), "a physical deletion preserves the other caret's virtual columns");
            editor->Send(Undo);
            Require(matches(before, end, physical, 2) && !editor->Send(CanUndo) && !editor->Send(GetModify),
                    "Undo restores both original columns and the save point");
            editor->Send(Redo);
            Require(matches("ab", 2, 2, space), "Redo restores both carets at the new line end");
        }
    }
    editor->Send(SetVirtualSpaceOptions, saved);
}
void SharedWordDeletionColumns(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto tabs = editor->Send(GetUseTabs);
    const auto width = editor->Send(GetTabWidth);
    editor->Send(SetTabWidth, 4);
    editor->Send(SetUseTabs, 1);
    for (const auto command : {DelWordRight, DelWordRightEnd}) {
        for (const bool reverse : {false, true}) {
            for (const bool physical : {false, true}) {
                constexpr auto original = "a\r  \nword";
                const int pos[] = {physical ? 3 : 4, 4};
                const int space[] = {physical ? 0 : 1, 3};
                TestEditor::ResetStream(editor, original, pos[reverse], pos[reverse]);
                editor->Send(SetMultipleSelection, 1);
                editor->Send(SetAdditionalSelectionTyping, 1);
                for (int i = 0; i < 2; ++i) {
                    const auto index = reverse ? 1 - i : i;
                    if (i) editor->Send(AddSelection, pos[index], pos[index]);
                    editor->Send(SetSelectionNAnchorVirtualSpace, i, space[index]);
                    editor->Send(SetSelectionNCaretVirtualSpace, i, space[index]);
                }
                const auto checkOriginal = [&] {
                    Require(TestEditor::Text(editor) == original && !editor->Send(CanUndo) &&
                                editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                                editor->Send(GetSelectionNCaret, 0) == pos[reverse] &&
                                editor->Send(GetSelectionNCaret, 1) == pos[!reverse] &&
                                editor->Send(GetSelectionNCaretVirtualSpace, 0) == space[reverse] &&
                                editor->Send(GetSelectionNCaretVirtualSpace, 1) == space[!reverse],
                            "word deletion starts and undoes at both original indentation columns");
                };
                const auto check = [&] {
                    Require(TestEditor::Text(editor) == (physical ? "a\r word" : "a\r   word") &&
                                editor->Send(GetSelections) == 1 && editor->Send(GetCurrentPos) == (physical ? 3 : 5),
                            "word deletion joins at the leftmost column regardless of caret order");
                };
                checkOriginal();
                if (!physical) {
                    TestEditor::ProtectedStyle locked(editor);
                    locked.Protect(4);
                    editor->Send(command);
                    checkOriginal();
                }
                editor->Send(command);
                check();
                editor->Send(Undo);
                checkOriginal();
                editor->Send(Redo);
                check();
            }
        }
    }
    editor->Send(SetUseTabs, tabs);
    editor->Send(SetTabWidth, width);
}
void ProtectedDeletionRanges(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto spaces = editor->Send(GetVirtualSpaceOptions);
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    bool correct = true;
    for (const auto command : {DelLineLeft, DelWordLeft, DelLineRight, DelWordRight, DelWordRightEnd}) {
        const bool left = command == DelLineLeft || command == DelWordLeft;
        for (const bool multiple : {false, true}) {
            constexpr auto original = "abcd\nxy";
            const int anchor = left ? 4 : 0;
            const int caret = left ? 4 : 1;
            const int gap = left ? 2 : 0;
            TestEditor::ResetStream(editor, original, anchor, caret);
            editor->Send(SetMultipleSelection, 1);
            editor->Send(SetAdditionalSelectionTyping, 1);
            editor->Send(SetSelectionNAnchorVirtualSpace, 0, gap);
            editor->Send(SetSelectionNCaretVirtualSpace, 0, gap);
            if (multiple) editor->Send(AddSelection, left ? 7 : 5, left ? 7 : 5);
            TestEditor::ProtectedStyle locked(editor);
            locked.Protect(2);
            const auto retained = [&] {
                return editor->Send(GetSelections) == (multiple ? 2 : 1) &&
                       editor->Send(GetSelectionNAnchor, 0) == anchor && editor->Send(GetSelectionNCaret, 0) == caret &&
                       editor->Send(GetSelectionNAnchorVirtualSpace, 0) == gap &&
                       editor->Send(GetSelectionNCaretVirtualSpace, 0) == gap;
            };
            Require(retained(), "protected range starts with a directed selection or a virtual caret");
            editor->Send(command);
            Require(TestEditor::Text(editor) == (multiple ? "abcd\n" : original) && !!editor->Send(CanUndo) == multiple,
                    "only the writable row can change");
            if (!retained()) {
                std::println(stderr, "blocked deletion {} multiple={} lost the protected range",
                             std::to_underlying(command), multiple);
                correct = false;
            }
            if (multiple) {
                editor->Send(Undo);
                Require(TestEditor::Text(editor) == original && retained(), "Undo restores both original ranges");
                editor->Send(Redo);
                correct &= retained();
            }
        }
    }
    editor->Send(SetVirtualSpaceOptions, spaces);
    Require(correct, "a blocked word or line deletion preserves its own anchor and virtual columns");
}
void VirtualForwardDeletion(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto spaces = editor->Send(GetVirtualSpaceOptions);
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    SharedWordDeletionColumns(editor);
    for (const auto command : {DelLineRight, DelWordRight, DelWordRightEnd}) {
        for (const bool physical : {false, true}) {
            const auto anchor = physical ? 1 : 3;
            const auto gap = physical ? 0 : 4;
            const auto reset = [&](const char* text) {
                TestEditor::ResetStream(editor, text, anchor, 3);
                editor->Send(SetSelectionNAnchorVirtualSpace, 0, gap);
                editor->Send(SetSelectionNCaretVirtualSpace, 0, 2);
                Require(!editor->Send(GetSelectionEmpty), "the directed selection ends at a virtual caret");
            };
            reset("end");
            editor->Send(command);
            Require(TestEditor::Text(editor) == "end" && !editor->Send(CanUndo) &&
                        editor->Send(GetSelectionNCaretVirtualSpace, 0) == 2,
                    "forward deletion at a selection's virtual EOF caret never pads the file");
            if (command == DelLineRight) continue;
            constexpr auto original = "end\r\nnext";
            reset(original);
            {
                TestEditor::ProtectedStyle locked(editor);
                locked.Protect(4);
                editor->Send(command);
                Require(TestEditor::Text(editor) == original && !editor->Send(CanUndo) &&
                            editor->Send(GetSelectionNAnchorVirtualSpace, 0) == gap &&
                            editor->Send(GetSelectionNCaretVirtualSpace, 0) == 2,
                        "a blocked virtual word deletion leaves the original selection intact");
            }
            editor->Send(command);
            Require(TestEditor::Text(editor) == "end  next" && editor->Send(GetCurrentPos) == 5,
                    "word deletion joins from the caret without clearing selected text");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == original && !editor->Send(CanUndo) &&
                        editor->Send(GetAnchor) == anchor && editor->Send(GetSelectionNAnchorVirtualSpace, 0) == gap &&
                        editor->Send(GetSelectionNCaretVirtualSpace, 0) == 2,
                    "Undo restores the physical or virtual anchor and active virtual caret");
        }
    }
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::RectangularSelection));
    for (const auto command : {DelWordRight, DelWordRightEnd}) {
        TestEditor::ResetStream(editor, "end", 3, 3);
        editor->Send(SetRectangularSelectionAnchor, 1);
        editor->Send(SetRectangularSelectionCaret, 3);
        editor->Send(SetRectangularSelectionCaretVirtualSpace, 2);
        editor->Send(command);
        Require(TestEditor::Text(editor) == "end" && !editor->Send(CanUndo) && editor->Send(SelectionIsRectangle) &&
                    editor->Send(GetRectangularSelectionCaretVirtualSpace) == 2,
                "word deletion at a one-row rectangle's virtual EOF leaves the file untouched");
    }
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    for (const auto command : {Clear, DelLineRight, DelWordRight, DelWordRightEnd}) {
        TestEditor::ResetStream(editor, "end", 3, 3);
        editor->Send(SetSelectionNAnchorVirtualSpace, 0, 2);
        editor->Send(SetSelectionNCaretVirtualSpace, 0, 2);
        editor->Send(command);
        Require(TestEditor::Text(editor) == "end" && !editor->Send(CanUndo) && !editor->Send(GetModify) &&
                    editor->Send(GetSelectionNCaretVirtualSpace, 0) == 2,
                "forward deletion in virtual space beyond EOF does not insert padding");
        if (command == DelWordRight || command == DelWordRightEnd) continue;
        for (const bool reverse : {false, true}) {
            TestEditor::ResetStream(editor, "a\nbX", reverse ? 3 : 1, reverse ? 3 : 1);
            editor->Send(SetMultipleSelection, 1);
            editor->Send(SetAdditionalSelectionTyping, 1);
            editor->Send(AddSelection, reverse ? 1 : 3, reverse ? 1 : 3);
            const auto row = reverse ? 1 : 0;
            editor->Send(SetSelectionNAnchorVirtualSpace, row, 2);
            editor->Send(SetSelectionNCaretVirtualSpace, row, 2);
            editor->Send(command);
            editor->Send(command);
            const auto check = [&] {
                Require(TestEditor::Text(editor) == "a\nb" && editor->Send(GetSelections) == 2 &&
                            editor->Send(GetSelectionNCaretVirtualSpace, row) == 2,
                        "forward deletion skips a virtual caret and only removes real text on the other row");
            };
            check();
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "a\nbX" && !editor->Send(CanUndo) &&
                        editor->Send(GetSelectionNCaretVirtualSpace, row) == 2,
                    "one Undo restores the deleted character without virtual padding");
            editor->Send(Redo);
            check();
        }
    }
    TestEditor::ResetStream(editor, "a\nb", 1, 1);
    editor->Send(SetSelectionNAnchorVirtualSpace, 0, 2);
    editor->Send(SetSelectionNCaretVirtualSpace, 0, 2);
    editor->Send(Clear);
    Require(TestEditor::Text(editor) == "a  b", "a single virtual Delete can still join the next line");
    const auto tabs = editor->Send(GetUseTabs);
    editor->Send(SetUseTabs, 0);
    for (const auto command : {Clear, DelWordRight, DelWordRightEnd}) {
        constexpr auto original = "a\r  \r\nb";
        TestEditor::ResetStream(editor, original, 4, 4);
        editor->Send(SetSelectionNAnchorVirtualSpace, 0, 2);
        editor->Send(SetSelectionNCaretVirtualSpace, 0, 2);
        TestEditor::ProtectedStyle locked(editor);
        locked.Protect(5);
        editor->Send(command);
        Require(TestEditor::Text(editor) == original && !editor->Send(CanUndo) &&
                    editor->Send(GetSelectionNCaretVirtualSpace, 0) == 2,
                "a protected LF blocks virtual padding before deleting CRLF");
    }
    for (const auto command : {Clear, DelWordRight, DelWordRightEnd}) {
        constexpr auto original = "a\r  \nb";
        TestEditor::ResetStream(editor, original, 4, 4);
        editor->Send(SetSelectionNAnchorVirtualSpace, 0, 2);
        editor->Send(SetSelectionNCaretVirtualSpace, 0, 2);
        const auto row = editor->Send(MarkerAdd, 1, 0);
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "a\r    b" && editor->Send(GetCurrentPos) == 6,
                    "virtual forward deletion joins the next line at the requested column");
            Require(editor->Send(MarkerLineFromHandle, row) == 1,
                    "rewriting indentation before forward deletion preserves the current row's bookmark");
        };
        editor->Send(command);
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == original && !editor->Send(CanUndo) &&
                    editor->Send(GetSelectionNCaretVirtualSpace, 0) == 2 &&
                    editor->Send(MarkerLineFromHandle, row) == 1,
                "Undo restores the virtual caret, indentation and bookmark");
        editor->Send(Redo);
        check();
        editor->Send(MarkerDeleteHandle, row);
    }
    editor->Send(SetUseTabs, tabs);
    editor->Send(SetVirtualSpaceOptions, spaces);
}
void MixedWordSelections(EditorFrame* frame, const std::array<int, 4>& commands) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    constexpr auto before = "keep this word\n  other";
    for (const bool left : {false, true}) {
        for (const bool backwards : {false, true}) {
            TestEditor::ResetStream(editor, before);
            editor->Send(SetMultipleSelection, 1);
            editor->Send(SetAdditionalSelectionTyping, 1);
            editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
            editor->Send(Undo);
            editor->Send(SetSel, backwards ? 9 : 5, backwards ? 5 : 9);
            editor->Send(AddSelection, 17, 17);
            NativeSearch::Command(frame, commands[left ? 2 : 3]);
            Require(TestEditor::Text(editor) == before && editor->Send(GetSelections) == 1 &&
                        editor->Send(GetSelectionEmpty) && editor->Send(GetCurrentPos) == 17 &&
                        !editor->Send(CanUndo) && editor->Send(CanRedo),
                    "word commands collapse a secondary selection without deleting adjacent words or consuming Redo");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == std::string(before) + "!", "pending Redo remains usable");
        }
    }
}
void OvertypeX(EditorControl* editor) {
    using enum Scintilla::Message;
    editor->Send(SetOvertype, 1);
    wxKeyEvent event(wxEVT_CHAR);
    event.m_keyCode = event.m_uniChar = 'x';
    event.SetEventObject(editor);
    editor->GetEventHandler()->ProcessEvent(event);
    editor->Send(SetOvertype, 0);
}
void InteriorCharacterCarets(EditorControl* editor) {
    using enum Scintilla::Message;
    for (const std::string unit : {"é", "中", "😀", "\r\n"}) {
        const auto before = "a" + unit + "b";
        const auto end = static_cast<intptr_t>(before.size() - 1);
        for (const auto command : {Clear, DeleteBack, DeleteBackNotLine, EditToggleOvertype}) {
            const bool overtype = command == EditToggleOvertype;
            const bool back = command == DeleteBack || command == DeleteBackNotLine;
            const bool keepLine = unit == "\r\n" && command == DeleteBackNotLine;
            const auto after = keepLine ? before : overtype ? (unit == "\r\n" ? "ax\r\nb" : "axb") : "ab";
            for (intptr_t pos = 2; pos < end; ++pos) {
                for (const bool multiple : {false, true}) {
                    if (multiple && unit == "\r\n") continue;
                    TestEditor::ResetStream(editor, before.c_str(), pos, pos);
                    if (multiple) editor->Send(AddSelection, back ? end : 1, back ? end : 1);
                    if (overtype)
                        OvertypeX(editor);
                    else
                        editor->Send(command);
                    Require(TestEditor::Text(editor) == after && editor->Send(GetSelections) == 1,
                            "interior Delete, Backspace and overtype carets cannot split a character or consume its "
                            "neighbor");
                    if (keepLine) {
                        Require(!editor->Send(CanUndo), "Backspace without line joining leaves CRLF intact");
                        continue;
                    }
                    editor->Send(Undo);
                    Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo),
                            "one Undo restores the character at an interior caret");
                    editor->Send(Redo);
                    Require(TestEditor::Text(editor) == after, "Redo changes only the original character");
                }
            }
        }
    }
}
void OvertypeOverlappingCharacter(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto additional = editor->Send(GetAdditionalSelectionTyping);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    for (const std::string unit : {"中", "😀"}) {
        const auto before = "a" + unit + "bc";
        const auto end = static_cast<intptr_t>(1 + unit.size());
        for (const bool caretFirst : {false, true}) {
            for (const auto caret : {intptr_t{1}, end - 1, end}) {
                const int start = caret == 1 ? 2 : 1;
                TestEditor::ResetStream(editor, before.c_str(), caretFirst ? caret : start,
                                        caretFirst ? caret : start + 1);
                editor->Send(AddSelection, caretFirst ? start + 1 : caret, caretFirst ? start : caret);
                Require(editor->Send(GetSelections) == 2, "a partial selection and a separate caret");
                OvertypeX(editor);
                const auto expected = caret == end ? "axxc" : "axbc";
                Require(TestEditor::Text(editor) == expected,
                        "overtype replaces the same character once and preserves an adjacent target");
                if (caret != end) {
                    wxKeyEvent event(wxEVT_CHAR);
                    event.m_keyCode = event.m_uniChar = 'y';
                    event.SetEventObject(editor);
                    editor->GetEventHandler()->ProcessEvent(event);
                    Require(TestEditor::Text(editor) == "axybc", "the next character is inserted once per target");
                    editor->Send(Undo);
                }
                editor->Send(Undo);
                Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo), "Undo restores both targets");
                editor->Send(Redo);
                Require(TestEditor::Text(editor) == expected && editor->Send(GetSelections) == (caret == end ? 2 : 1),
                        "Redo restores one caret per complete character");
            }
        }
    }
    editor->Send(SetAdditionalSelectionTyping, additional);
    editor->Send(SetMultipleSelection, multiple);
}
void ProtectedCharacterDeletion(EditorControl* editor) {
    using enum Scintilla::Message;
    constexpr int protectedStyle = 60;
    const auto lexer = editor->Send(GetLexer);
    editor->Send(SetLexer, SCLEX_CONTAINER);
    editor->Send(StyleSetChangeable, protectedStyle, 0);
    editor->Send(TextHeight);
    const auto policy = editor->Send(GetBackSpaceUnIndents);
    const auto indent = editor->Send(GetIndent);
    editor->Send(SetIndent, 4);
    for (const int setting : {1, 2}) {
        editor->Send(SetBackSpaceUnIndents, setting);
        TestEditor::ResetStream(editor, "    abc", 4, 4);
        editor->Send(StartStyling, 1);
        editor->Send(SetStyling, 1, protectedStyle);
        editor->Send(DeleteBack);
        Require(TestEditor::Text(editor) == "    abc" && !editor->Send(CanUndo) && !editor->Send(GetModify) &&
                    editor->Send(GetCurrentPos) == 4 && editor->Send(GetAnchor) == 4,
                "Backspace cannot rewrite indentation or delete spaces containing a protected byte");
    }
    editor->Send(SetIndent, indent);
    editor->Send(SetBackSpaceUnIndents, policy);
    for (const std::string eol : {"\r", "\n", "\r\n"}) {
        const auto before = "a" + eol + "b";
        for (intptr_t pos = 1; pos <= static_cast<intptr_t>(eol.size()); ++pos) {
            TestEditor::ResetStream(editor, before.c_str(), pos, pos);
            editor->Send(StartStyling, 0);
            editor->Send(SetStyling, 2, protectedStyle);
            OvertypeX(editor);
            Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) && !editor->Send(GetModify) &&
                        editor->Send(GetCurrentPos) == pos && editor->Send(GetAnchor) == pos,
                    "overtype cannot insert between protected text and its line ending");
            editor->Send(StartStyling, 0);
            editor->Send(SetStyling, 1, 0);
            OvertypeX(editor);
            Require(TestEditor::Text(editor) == "ax" + eol + "b" && editor->Send(CanUndo),
                    "overtype may insert immediately before a protected line ending");
        }
    }
    for (const bool multiple : {false, true}) {
        TestEditor::ResetStream(editor, "a中b!", 1, 1);
        if (multiple) editor->Send(AddSelection, 4, 4);
        editor->Send(StartStyling, 3);
        editor->Send(SetStyling, 1, protectedStyle);
        OvertypeX(editor);
        Require(TestEditor::Text(editor) == (multiple ? "a中x!" : "a中b!") &&
                    editor->Send(GetSelectionNCaret, 0) == 1 && bool(editor->Send(CanUndo)) == multiple,
                "overtype skips a protected UTF-8 character without inserting beside it");
        if (multiple) {
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "a中b!" && !editor->Send(CanUndo),
                    "Undo restores the writable overtype without touching protected text");
        }
    }
    for (const std::string_view input : {"a\r\nb", "a中b"}) {
        const auto end = static_cast<intptr_t>(input.size() - 1);
        for (const bool back : {false, true}) {
            const auto caret = back ? end : 1;
            TestEditor::ResetStream(editor, input.data(), caret, caret);
            const auto protectedByte = back ? 1 : end - 1;
            editor->Send(StartStyling, protectedByte);
            editor->Send(SetStyling, 1, protectedStyle);
            Require(editor->Send(GetStyleIndexAt, protectedByte) == protectedStyle, "protect the far byte");
            const auto command = back ? DeleteBack : Clear;
            editor->Send(command);
            Require(TestEditor::Text(editor) == input && !editor->Send(CanUndo) && !editor->Send(GetModify) &&
                        editor->Send(GetCurrentPos) == caret && editor->Send(GetAnchor) == caret,
                    "Delete and Backspace preserve a partially protected CRLF or UTF-8 character");
            editor->Send(StartStyling, protectedByte);
            editor->Send(SetStyling, 1, 0);
            editor->Send(command);
            Require(TestEditor::Text(editor) == "ab" && editor->Send(CanUndo),
                    "removing protection allows deletion of the complete character");
        }
    }
    editor->Send(StyleSetChangeable, protectedStyle, 1);
    editor->Send(SetLexer, lexer);
}

void BlankLineDeletionWithCarets(EditorControl* editor) {
    using enum Scintilla::Message;
    constexpr auto lines = std::to_underlying(Scintilla::SelectionMode::Lines);
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    editor->Send(SetMultipleSelection, 1);
    for (const bool keepCarets : {false, true}) {
        editor->Send(SetAdditionalSelectionTyping, keepCarets);
        for (const auto command : {Clear, DeleteBack, DeleteBackNotLine}) {
            for (const auto* input : {"ab\r\n\ncd", "ab\r\n"}) {
                TestEditor::ResetStream(editor, input, 4, 4);
                editor->Send(AddSelection, 1, 1);
                editor->Send(SetMainSelection, 0);
                editor->Send(SetSelectionMode, lines);
                Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionEmpty),
                        "an empty main line and a secondary caret");
                editor->Send(command);
                if (std::string_view(input) == "ab\r\n") {
                    Require(TestEditor::Text(editor) == input && !editor->Send(CanUndo) &&
                                editor->Send(GetSelections) == 2,
                            "a trailing blank line has no terminator and must not delete preceding bytes");
                    continue;
                }
                Require(TestEditor::Text(editor) == "ab\r\ncd" && editor->Send(GetSelections) == (keepCarets ? 2 : 1) &&
                            (!keepCarets || editor->Send(GetSelectionNCaret, 1) == 1),
                        "a selected blank line consumes its own LF and leaves both neighbors untouched");
                editor->Send(Undo);
                Require(TestEditor::Text(editor) == input && !editor->Send(CanUndo) &&
                            editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 0 &&
                            editor->Send(GetSelectionMode) == lines,
                        "Undo restores the empty main line and the secondary caret");
            }
        }
    }
    editor->Send(SetAdditionalSelectionTyping, typing);
    editor->Send(SetMultipleSelection, multiple);
}

void SelectedLineDeletion(EditorControl* editor) {
    using enum Scintilla::Message;
    constexpr auto lines = std::to_underlying(Scintilla::SelectionMode::Lines);
    for (const auto command : {DelLineLeft, DelLineRight}) {
        constexpr auto before = "keep\rabc\nnext";
        const bool left = command == DelLineLeft;
        TestEditor::ResetStream(editor, before, left ? 7 : 6, left ? 8 : 5);
        editor->Send(SetMultipleSelection, 1);
        editor->Send(SetAdditionalSelectionTyping, 1);
        editor->Send(AddSelection, left ? 6 : 7, left ? 5 : 8);
        editor->Send(command);
        Require(TestEditor::Text(editor) == "keep\r\nnext" && editor->Send(GetCurrentPos) == 6,
                "deleting from multiple selected ranges cannot erase the neighboring row");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                    !editor->Send(GetSelectionEmpty),
                "one Undo restores both selected ranges before line deletion");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == "keep\r\nnext", "Redo keeps the neighboring rows");
        const auto edge = command == DelLineLeft ? 8 : 5;
        for (const bool reverse : {false, true}) {
            const auto first = reverse ? 6 : edge;
            const auto second = reverse ? edge : 6;
            TestEditor::ResetStream(editor, before, first, first);
            editor->Send(SetMultipleSelection, 1);
            editor->Send(SetAdditionalSelectionTyping, 1);
            editor->Send(AddSelection, second, second);
            editor->Send(command);
            if (TestEditor::Text(editor) != "keep\r\nnext")
                std::println(stderr, "overlap left={} reverse={} text={:?}", command == DelLineLeft, reverse,
                             TestEditor::Text(editor));
            Require(TestEditor::Text(editor) == "keep\r\nnext" && editor->Send(GetSelections) == 1 &&
                        editor->Send(GetCurrentPos) == 6,
                    "overlapping line deletions cannot reach another row after CR and LF join");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetSelectionNCaret, 0) == first && editor->Send(GetSelectionNCaret, 1) == second,
                    "Undo restores both carets on the original row");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == "keep\r\nnext" && editor->Send(GetCurrentPos) == 6,
                    "Redo leaves the caret after the joined CRLF");
        }
        TestEditor::ResetStream(editor, before, left ? 7 : 6, edge);
        editor->Send(AddSelection, 6, 6);
        editor->Send(SetMainSelection, 0);
        editor->Send(SetSelectionMode, lines);
        editor->Send(command);
        Require(TestEditor::Text(editor) == "keep\r\nnext" && editor->Send(GetCurrentPos) == 6,
                "line-mode carets on the same row cannot delete through a newly joined CRLF");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetSelectionMode) == lines && editor->Send(GetSelectionNCaret, 1) == 6,
                "Undo restores the selected row and its interior caret");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == "keep\r\nnext" && editor->Send(GetCurrentPos) == 6,
                "Redo keeps the neighboring rows intact");
    }
    struct Case {
        const char* input;
        int anchor, caret;
        const char* expected;
        int after;
    };
    constexpr Case cases[] = {
        {"a\r\n\nq", 3, 3, "a\r\nq", 3},
        {"\nq", 0, 0, "q", 0},
        {"a\rB\n\nq", 3, 2, "a\r\n\nq", 3},
        {"a\rB\r\nC\n\nq", 6, 2, "a\r\n\nq", 3},
    };
    const auto lexer = editor->Send(GetLexer);
    editor->Send(SetLexer, SCLEX_CONTAINER);
    constexpr int protectedStyle = 60;
    editor->Send(StyleSetChangeable, protectedStyle, 0);
    editor->Send(TextHeight);
    for (const bool blank : {false, true}) {
        const auto input = blank ? "a\n\r\nq" : "a\nBC\r\nq";
        TestEditor::ResetStream(editor, input, 2, 2);
        // Protect the second byte of the row, away from the caret.
        editor->Send(StartStyling, 3);
        editor->Send(SetStyling, 1, protectedStyle);
        Require(editor->Send(GetStyleIndexAt, 3) == protectedStyle, "apply protection to the caret row");
        if (blank)
            editor->DeleteWord(false);
        else
            editor->DeleteLine();
        Require(TestEditor::Text(editor) == input && !editor->Send(CanUndo) && !editor->Send(GetModify) &&
                    editor->Send(GetCurrentPos) == 2 && editor->Send(GetAnchor) == 2,
                "Delete Line and forward word deletion on a blank line respect protected bytes");
        editor->Send(SetSel, 0, 0);
        editor->DeleteLine();
        Require(TestEditor::Text(editor) == input + 2 && editor->Send(CanUndo),
                "a protected row does not block deletion of its writable neighbor");
    }
    editor->Send(StyleSetChangeable, protectedStyle, 1);
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 0);
    for (const bool secondary : {false, true}) {
        for (const bool reverse : {false, true}) {
            TestEditor::ResetStream(editor, "a\nB\nC\nnext", reverse ? 5 : 2, reverse ? 2 : 5);
            if (secondary) {
                editor->Send(AddSelection, 0, 0);
                editor->Send(SetMainSelection, 0);
            }
            editor->Send(SetSelectionMode, lines);
            editor->DeleteLine();
            Require(TestEditor::Text(editor) == (reverse ? "a\nC\nnext" : "a\nB\nnext"),
                    "Delete Line only removes the row at the caret");
            Require(editor->Send(GetSelections) == (secondary ? 2 : 1) && editor->Send(GetMainSelection) == 0,
                    "Delete Line preserves secondary carets until the next command");
            editor->Send(Clear);
            Require(TestEditor::Text(editor) == "a\nnext", "the remaining line selection excludes the following row");
            editor->Send(Undo);
            TestEditor::RequireSelection(editor, reverse ? 3 : 2, reverse ? 2 : 3, "Undo restores the remaining row");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "a\nB\nC\nnext" && !editor->Send(CanUndo),
                    "the two deletion commands undo separately");
        }
    }
    editor->Send(SetAdditionalSelectionTyping, 1);
    for (const bool reverse : {false, true}) {
        TestEditor::ResetStream(editor, "a\nB\nC\nnext\nZ", reverse ? 5 : 2, reverse ? 2 : 5);
        editor->Send(AddSelection, 12, 11);
        editor->Send(SetMainSelection, 0);
        editor->Send(SetSelectionMode, lines);
        editor->DeleteLine();
        Require(TestEditor::Text(editor) == (reverse ? "a\nC\nnext\nZ" : "a\nB\nnext\nZ"),
                "Delete Line keeps the selected text in the other range");
        editor->DeleteLine();
        Require(TestEditor::Text(editor) == "a\nnext\nZ" && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetSelectionNStart, 1) == 7 && editor->Send(GetSelectionNEnd, 1) == 8,
                "repeated Delete Line stays on the selected rows even with a nonempty secondary range");
        editor->Send(Undo);
        TestEditor::RequireSelection(editor, reverse ? 3 : 2, reverse ? 2 : 3, "Undo restores the surviving row");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "a\nB\nC\nnext\nZ" && !editor->Send(CanUndo),
                "the two caret-row deletions undo separately");
    }
    editor->Send(SetAdditionalSelectionTyping, 0);
    TestEditor::ResetStream(editor, "a\nB\nnext", 2, 2);
    editor->Send(AddSelection, 0, 0);
    editor->Send(SetMainSelection, 0);
    editor->Send(SetSelectionMode, lines);
    editor->DeleteLine();
    Require(TestEditor::Text(editor) == "a\nnext" && editor->Send(GetSelections) == 2 &&
                editor->Send(GetSelectionNCaret, 1) == 0 && editor->Send(GetCurrentPos) == 2 &&
                editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Stream),
            "consuming the only selected row keeps the secondary caret without selecting the next row");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "a\nB\nnext" && editor->Send(GetSelectionMode) == lines &&
                editor->Send(GetSelections) == 2 && !editor->Send(CanUndo),
            "Undo restores the selected row and secondary caret");
    editor->Send(SetAdditionalSelectionTyping, typing);
    editor->Send(SetMultipleSelection, multiple);
    for (const auto input : {"a\nB\nnext", "a\rB\n\nnext"}) {
        const bool mixed = input[1] == '\r';
        const auto expected = mixed ? "a\r\n\nnext" : "a\nnext";
        const int after = mixed ? 3 : 2;
        TestEditor::ResetStream(editor, input, 2, 2);
        editor->Send(SetSelectionMode, lines);
        editor->DeleteLine();
        Require(TestEditor::Text(editor) == expected, "Delete Line retains a neighboring unselected blank line");
        Require(editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Stream),
                "Delete Line consumes the selected row without selecting the next one");
        TestEditor::RequireSelection(editor, after, after, "Delete Line leaves a normal caret");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == input && editor->Send(GetSelectionMode) == lines && !editor->Send(CanUndo),
                "Undo restores the row selected for Delete Line");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == expected, "Redo removes only the selected row");
        editor->Send(Clear);
        Require(TestEditor::Text(editor) == (mixed ? "a\r\nnext" : "a\next"),
                "Delete after Delete Line removes only one character");
    }
    for (const auto command : {DeleteBack, DeleteBackNotLine, Clear}) {
        for (const auto& [input, anchor, caret, expected, after] : cases) {
            TestEditor::ResetStream(editor, input, anchor, caret);
            editor->Send(SetSelectionMode, lines);
            Require(editor->Send(GetSelectionMode) == lines, "whole lines selected for deletion");
            editor->Send(command);
            Require(TestEditor::Text(editor) == expected,
                    "deleting selected rows preserves adjacent lines and the previous terminator");
            TestEditor::RequireSelection(editor, after, after, "deletion leaves a caret outside CRLF");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == input && editor->Send(GetSelectionMode) == lines &&
                        !editor->Send(CanUndo),
                    "one Undo restores the selected lines");
            TestEditor::RequireSelection(editor, anchor, caret, "Undo restores line selection direction");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == expected, "Redo removes only the selected rows");
            TestEditor::RequireSelection(editor, after, after, "Redo leaves a caret outside CRLF");
        }
        TestEditor::ResetStream(editor, "a\r\n", 3, 3);
        editor->Send(SetSelectionMode, lines);
        editor->Send(command);
        Require(TestEditor::Text(editor) == "a\r\n" && !editor->Send(CanUndo),
                "an empty final row has no terminator to remove");
        TestEditor::ResetStream(editor, "a\r\n\nq", 3, 3);
        editor->Send(SetSelectionMode, lines);
        editor->Send(SetReadOnly, 1);
        editor->Send(command);
        editor->Send(SetReadOnly, 0);
        Require(TestEditor::Text(editor) == "a\r\n\nq" && !editor->Send(CanUndo) &&
                    editor->Send(GetSelectionMode) == lines,
                "read-only deletion retains the empty line selection");

        TestEditor::ResetStream(editor, "a\r\nq");
        editor->Send(SetSelectionMode, lines);
        editor->Send(StyleSetChangeable, protectedStyle, 0);
        editor->Send(TextHeight);
        editor->Send(StartStyling, 2);
        editor->Send(SetStyling, 1, protectedStyle);
        Require(editor->Send(GetStyleIndexAt, 2) == protectedStyle, "LF has the protected style");
        editor->Send(command);
        editor->Send(StyleSetChangeable, protectedStyle, 1);
        Require(TestEditor::Text(editor) == "a\r\nq" && !editor->Send(CanUndo),
                "a protected LF blocks deletion of its whole row");
    }
    editor->Send(SetLexer, lexer);
}
void OriginalEditing(EditorFrame* frame, const std::array<int, 4>& commands) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestEditor::UseFixedWidthFont(editor);
    for (const auto command : {Clear, DeleteBack}) {
        const auto caret = command == Clear ? 2 : 5;
        TestEditor::ResetStream(editor, "a\rABC\nq", caret, caret);
        editor->Send(command);
        editor->Send(command);
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "a\rABC\nq" && !editor->Send(CanUndo),
                "adjacent character deletions still coalesce without joining CRLF");
    }
    for (const auto input : {"a\rB\n\nq", "a\rB\r\n\nq"}) {
        for (const auto caret : {2, 3}) {
            TestEditor::ResetStream(editor, input, caret, caret);
            editor->Send(LineDelete);
            const auto check = [&] {
                Require(TestEditor::Text(editor) == "a\r\n\nq", "Delete Line preserves the following empty LF row");
                TestEditor::RequireSelection(editor, 3, 3, "Delete Line leaves the caret on the retained empty row");
            };
            check();
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == input && !editor->Send(CanUndo) && !editor->Send(GetModify),
                    "Undo restores the deleted row and both separators");
            TestEditor::RequireSelection(editor, caret, caret, "Undo restores original caret");
            editor->Send(Redo);
            check();
        }
    }
    for (const auto command : {DelLineLeft, DelLineRight, DelWordLeft, DelWordRight, Clear, DeleteBack}) {
        const auto caret = command == DelLineLeft || command == DelWordLeft || command == DeleteBack ? 3 : 2;
        TestEditor::ResetStream(editor, "a\rB\nq", caret, caret);
        editor->Send(command);
        Require(TestEditor::Text(editor) == "a\r\nq", "deletion joins surrounding CR and LF");
        TestEditor::RequireSelection(editor, 3, 3, "deletion keeps caret outside CRLF");
        editor->Send(Undo);
        TestEditor::RequireSelection(editor, caret, caret, "Undo restores original caret");
        editor->Send(Redo);
        TestEditor::RequireSelection(editor, 3, 3, "Redo keeps caret outside CRLF");
    }
    for (const auto& row : DeleteReference::fixtures) {
        for (const bool keyboard : {false, true}) {
            Prepare(editor, row);
            frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
            Compare(editor, row.before, row.name, "before");
            Require(frame->GetMenuBar()->IsEnabled(commands[row.command]) == row.enabled,
                    "original deletion entries require a nonempty document and remain available in read-only mode");
            std::println("Deletion: {} command={} via {}", row.name, row.command,
                         keyboard ? "native key" : "native menu");
            std::fflush(stdout);
            if (keyboard)
                DeleteKey(frame, row.command);
            else
                NativeSearch::Command(frame, commands[row.command]);
            Compare(editor, row.after, row.name, "after");
            if (editor->Send(CanUndo)) NativeSearch::Command(frame, wxID_UNDO);
            Compare(editor, row.undone, row.name, "undo");
            if (editor->Send(CanRedo)) NativeSearch::Command(frame, wxID_REDO);
            Compare(editor, row.redone, row.name, "redo");
        }
    }
    std::puts("PASS: 56 pinned original cases via native menu and keys, including exact selections and Undo/Redo");
}
void NativeWordDeletion(EditorFrame* frame, const std::array<int, 4>& commands) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    editor->Send(SetReadOnly, 0);
    const TestFiles::TemporaryRoot directory;
    const auto path = directory.Path() / "words.txt";
    TestFiles::WriteBytes(path, "seed");
    const EncodingChoice gbk(FileEncoding::Gbk, false, true);
    Require(frame->OpenRestartDocument(TestFiles::Filename(path), gbk, {}, false, 0, 0).status == OpenStatus::Opened,
            "load native GBK word deletion fixture");
    const auto check = [&](const std::string& before, NativeByteRanges raw, intptr_t caret, bool left,
                           const std::string& after) {
        editor->Send(TargetWholeDocument);
        editor->ReplaceTargetWithNativeBytes(before, raw);
        editor->Send(GotoPos, caret);
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        NativeSearch::Command(frame, commands[left ? 2 : 3]);
        if (TestEditor::Text(editor) != after) {
            std::println(stderr, "native deletion left={} caret={} length={} expected={}", left, caret,
                         editor->Send(GetLength), after.size());
            return false;
        }
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && *editor->RawNativeBytes() == raw && !editor->Send(CanUndo) &&
                    !editor->Send(GetModify),
                "Undo restores the native word");
        editor->Send(Redo);
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == after,
                "Redo saves complete native characters");
        return true;
    };
    bool passed = check("\x81]!", {{0, 2}}, 0, false, "!");
    passed &= check("!\x81]", {{1, 3}}, 3, true, "!");
    passed &= check("\x81]!", {{0, 2}}, 3, true, "\x81]");
    passed &= check("!\x81]", {{1, 3}}, 0, false, "\x81]");
    passed &= check("\x81]\x81[  end", {{0, 4}}, 0, false, "end");
    passed &= check("start \x81]\x81[  ", {{6, 10}}, 12, true, "start ");
    passed &= check("\x81]!", {{0, 2}}, 1, true, "!");
    passed &= check("!\x81]", {{1, 3}}, 2, false, "!");
    passed &= check("!\x81\x81\x81]", {{1, 5}}, 5, true, "!");
    passed &= check("!\x81\x81]", {{1, 4}}, 4, true, "!\x81\x81");
    passed &= check("中\x81]!end", {{3, 5}}, 0, false, "!end");
    Require(passed, "word deletion separates GBK characters from adjacent punctuation");

    for (const bool left : {true, false}) {
        constexpr auto source = "a\x81]b";
        editor->Send(TargetWholeDocument);
        editor->ReplaceTargetWithNativeBytes(source, {{1, 3}});
        editor->Send(SetSel, 2, 2);
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        NativeSearch::Command(frame, commands[left ? 0 : 1]);
        const auto expected = left ? "b" : "a";
        Require(TestEditor::Text(editor) == expected && editor->RawNativeBytes()->empty(),
                "deleting to a line edge consumes the entire GBK pair");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == source && *editor->RawNativeBytes() == NativeByteRanges{{1, 3}} &&
                    !editor->Send(CanUndo),
                "undo restores the complete native character after line deletion");
        editor->Send(Redo);
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == expected,
                "redo saves the line without an orphaned GBK byte");
    }
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes("  \x81]!x", {{2, 4}});
    editor->Send(SetSel, 0, 0);
    editor->Send(EmptyUndoBuffer);
    editor->Send(DelWordRightEnd);
    Require(TestEditor::Text(editor) == "!x" && editor->RawNativeBytes()->empty(),
            "delete to word end skips leading spaces and stops before punctuation after a native pair");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "  \x81]!x" && *editor->RawNativeBytes() == NativeByteRanges{{2, 4}},
            "undo restores spaces and the native pair");
    for (const auto command : {DelWordLeft, DelWordRight, DelWordRightEnd}) {
        const bool left = command == DelWordLeft;
        editor->Send(TargetWholeDocument);
        editor->ReplaceTargetWithNativeBytes("!\x81] !", {{1, 3}});
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSel, 2, 2);
        editor->Send(AddSelection, left ? 3 : 1, left ? 3 : 1);
        editor->Send(command);
        Require(TestEditor::Text(editor) == (command == DelWordRight ? "!!" : "! !") &&
                    editor->RawNativeBytes()->empty(),
                "two word carets on the same GBK pair remove it once and respect the trailing space boundary");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "!\x81] !" && *editor->RawNativeBytes() == NativeByteRanges{{1, 3}} &&
                    editor->Send(GetSelections) == 2 && !editor->Send(CanUndo),
                "one Undo restores both native word carets and the full pair");
    }

    for (const auto command : {Clear, DeleteBack, DeleteBackNotLine, DelWordLeft, DelWordRight, DelWordRightEnd,
                               DelLineLeft, DelLineRight}) {
        constexpr auto source = "a\r\x81]\nq";
        editor->Send(TargetWholeDocument);
        editor->ReplaceTargetWithNativeBytes(source, {{2, 4}});
        editor->Send(SetSel, 3, 3);
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        editor->Send(command);
        Require(TestEditor::Text(editor) == "a\r\nq", "deletion at a GBK trail removes the entire character");
        TestEditor::RequireSelection(editor, 3, 3, "deletion from a GBK trail moves past the joined CRLF");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == source && *editor->RawNativeBytes() == NativeByteRanges{{2, 4}} &&
                    !editor->Send(CanUndo),
                "one Undo restores the GBK pair");
        editor->Send(Redo);
        TestEditor::RequireSelection(editor, 3, 3, "Redo leaves the caret after the joined CRLF");
    }

    for (const auto command : {Clear, DeleteBack, DeleteBackNotLine}) {
        for (const auto& pair : {std::string("\x81]"), std::string("\xe4\xb8")}) {
            const auto source = pair + "\xadZ!";
            editor->Send(TargetWholeDocument);
            editor->ReplaceTargetWithNativeBytes(source, {{0, 4}});
            const auto position = command == Clear ? 0 : 2;
            editor->Send(SetSel, position, position);
            editor->Send(EmptyUndoBuffer);
            editor->Send(SetSavePoint);
            editor->Send(command);
            Require(TestEditor::Text(editor) == "\xadZ!" && *editor->RawNativeBytes() == NativeByteRanges{{0, 2}},
                    "single-character deletion respects GBK pairs even when their bytes resemble UTF-8");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == source && *editor->RawNativeBytes() == NativeByteRanges{{0, 4}} &&
                        !editor->Send(CanUndo) && !editor->Send(GetModify),
                    "Undo restores both native pairs");
            TestEditor::RequireSelection(editor, position, position, "Undo restores the original native caret");
            editor->Send(Redo);
            Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == "\xadZ!",
                    "Redo saves the intact second GBK character");
        }
    }

    for (const int position : {0, 1}) {
        editor->Send(TargetWholeDocument);
        editor->ReplaceTargetWithNativeBytes("\x81]!", {{0, 2}});
        editor->Send(SetSel, position, position);
        editor->Send(EmptyUndoBuffer);
        constexpr int protectedStyle = 60;
        const auto lexer = editor->Send(GetLexer);
        editor->Send(SetLexer, SCLEX_CONTAINER);
        editor->Send(StyleSetChangeable, protectedStyle, 0);
        editor->Send(TextHeight);
        editor->Send(StartStyling, 1 - position);
        editor->Send(SetStyling, 1, protectedStyle);
        OvertypeX(editor);
        Require(TestEditor::Text(editor) == "\x81]!" && *editor->RawNativeBytes() == NativeByteRanges{{0, 2}} &&
                    !editor->Send(CanUndo) && editor->Send(GetCurrentPos) == position,
                "overtype skips a GBK pair if either byte is protected");
        editor->Send(StyleSetChangeable, protectedStyle, 1);
        editor->Send(SetLexer, lexer);
        OvertypeX(editor);
        Require(TestEditor::Text(editor) == "x!" && editor->RawNativeBytes()->empty(),
                "overtype replaces the complete GBK pair at its start");
        TestEditor::RequireSelection(editor, 1, 1, "overtype keeps the caret after the new character");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "\x81]!" && *editor->RawNativeBytes() == NativeByteRanges{{0, 2}} &&
                    !editor->Send(CanUndo),
                "Undo restores an overwritten GBK character");
    }

    for (const bool reverse : {false, true}) {
        const std::string source = "a\x81!\x81]b";
        const NativeByteRanges raw{{1, 2}, {3, 5}};
        editor->Send(TargetWholeDocument);
        editor->ReplaceTargetWithNativeBytes(source, raw);
        editor->Send(SetSel, reverse ? 3 : 2, reverse ? 3 : 2);
        editor->Send(AddSelection, reverse ? 2 : 3, reverse ? 2 : 3);
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        editor->Send(Clear);
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "a\x{81}b" && *editor->RawNativeBytes() == NativeByteRanges{{1, 2}} &&
                        editor->Send(GetSelections) == 1 && editor->Send(GetCurrentPos) == 2,
                    "deleting a separator and the pair to its right preserves the earlier isolated lead");
        };
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == source && *editor->RawNativeBytes() == raw &&
                    editor->Send(GetSelections) == 2 && !editor->Send(CanUndo),
                "Undo restores both native runs before the separator was removed");
        editor->Send(Redo);
        check();
    }
    for (const bool overwrite : {false, true}) {
        for (const bool reverse : {false, true}) {
            editor->Send(TargetWholeDocument);
            editor->ReplaceTargetWithNativeBytes("a\x81]!?", {{1, 3}});
            editor->Send(SetSelection, reverse ? 2 : 1, reverse ? 2 : 1);
            editor->Send(AddSelection, reverse ? 1 : 2, reverse ? 1 : 2);
            editor->Send(EmptyUndoBuffer);
            editor->Send(SetSavePoint);
            if (overwrite)
                OvertypeX(editor);
            else
                editor->Send(Clear);
            const auto check = [&] {
                Require(TestEditor::Text(editor) == (overwrite ? "ax!?" : "a!?") && editor->RawNativeBytes()->empty() &&
                            editor->Send(GetSelections) == 1 && editor->Send(GetCurrentPos) == (overwrite ? 2 : 1),
                        "two carets on the same GBK pair cannot delete or overwrite its neighbor");
            };
            check();
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "a\x81]!?" && *editor->RawNativeBytes() == NativeByteRanges{{1, 3}} &&
                        editor->Send(GetSelections) == 2 && editor->Send(GetCurrentPos) == (reverse ? 1 : 2) &&
                        !editor->Send(CanUndo),
                    "Undo restores both original native carets and the primary position");
            editor->Send(Redo);
            check();
        }
    }

    for (const bool reverse : {false, true}) {
        editor->Send(TargetWholeDocument);
        editor->ReplaceTargetWithNativeBytes("a\x81]!?z", {{1, 3}});
        editor->Send(SetSelection, reverse ? 2 : 1, reverse ? 2 : 1);
        editor->Send(AddSelection, reverse ? 1 : 2, reverse ? 1 : 2);
        editor->Send(AddSelection, 6, 5);
        editor->Send(EmptyUndoBuffer);
        OvertypeX(editor);
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "ax!?x" && editor->RawNativeBytes()->empty() &&
                        editor->Send(GetSelections) == 2 && editor->Send(GetCurrentPos) == 5,
                    "a separate selection does not make two carets overwrite the same GBK character twice");
        };
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "a\x81]!?z" && *editor->RawNativeBytes() == NativeByteRanges{{1, 3}} &&
                    editor->Send(GetSelections) == 3 && editor->Send(GetCurrentPos) == 6 && !editor->Send(CanUndo),
                "Undo restores the selected text and both native overtype carets");
        editor->Send(Redo);
        check();
    }

    const std::string before = "\x81]!\n\x81[!";
    const NativeByteRanges raw{{0, 2}, {4, 6}};
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes(before, raw);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    editor->Send(SetSelection, 0, 0);
    editor->Send(AddSelection, 4, 4);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    editor->Send(SetReadOnly, 1);
    NativeSearch::Command(frame, commands[3]);
    Require(TestEditor::Text(editor) == before && *editor->RawNativeBytes() == raw && !editor->Send(CanUndo),
            "read-only native deletion leaves both words intact");
    editor->Send(SetReadOnly, 0);
    NativeSearch::Command(frame, commands[3]);
    Require(TestEditor::Text(editor) == "!\n!" && editor->RawNativeBytes()->empty() &&
                editor->Send(GetSelections) == 2 && editor->Send(GetCurrentPos) == 2,
            "multi-caret deletion tracks native ranges as earlier words disappear");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == before && *editor->RawNativeBytes() == raw && !editor->Send(CanUndo),
            "one Undo restores both native words");
    editor->Send(Clear);
    Require(TestEditor::Text(editor) == "!\n!" && editor->RawNativeBytes()->empty(),
            "Delete removes one complete native character at each caret");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == before && *editor->RawNativeBytes() == raw && !editor->Send(CanUndo),
            "one Undo restores both deleted characters");
    for (const auto command : {DelLineLeft, DelLineRight, Clear, DeleteBack, DeleteBackNotLine}) {
        const bool right = command == DelLineRight || command == Clear;
        constexpr auto source = "aA\r\x81]\nbB";
        const auto expected = right ? "a\r\n\nb" : "A\r\n\nB";
        editor->Send(ClearSelections);
        editor->Send(TargetWholeDocument);
        editor->ReplaceTargetWithNativeBytes(source, {{3, 5}});
        editor->Send(SetRectangularSelectionAnchor, 1);
        editor->Send(SetRectangularSelectionCaret, 7);
        // Pin the middle caret between the two marked bytes regardless of font metrics.
        editor->Send(SetSelectionNAnchor, 1, 4);
        editor->Send(SetSelectionNCaret, 1, 4);
        Require(editor->Send(GetSelections) == 3 && editor->Send(GetSelectionEmpty) &&
                    editor->Send(GetSelectionNCaret, 1) == 4 && editor->IsNativeTrailByte(4),
                "middle column caret lands on the GBK trail");
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        editor->Send(command);
        const auto checkColumn = [&] {
            Require(TestEditor::Text(editor) == expected && editor->RawNativeBytes()->empty() &&
                        editor->Send(GetSelections) == 3 && editor->Send(GetSelectionNCaret, 1) == 3,
                    "column deletion keeps GBK characters and adjacent line endings intact");
        };
        checkColumn();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == source && *editor->RawNativeBytes() == NativeByteRanges{{3, 5}} &&
                    !editor->Send(CanUndo) && !editor->Send(GetModify),
                "Undo restores both marked bytes and the mixed line endings");
        editor->Send(Redo);
        checkColumn();
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == expected,
                "Redo saves all three rows without either half of the GBK character");
    }
    TestEditor::UseFixedWidthFont(editor);
    for (const auto command : {Clear, DeleteBack, DeleteBackNotLine}) {
        const std::string source = "\x81X\x81\n\x81X\x81";
        const NativeByteRanges marks{{0, 1}, {2, 3}, {4, 5}, {6, 7}};
        editor->Send(ClearSelections);
        editor->Send(TargetWholeDocument);
        editor->ReplaceTargetWithNativeBytes(source, marks);
        const auto column = command == Clear ? 1 : 2;
        editor->Send(SetRectangularSelectionAnchor, column);
        editor->Send(SetRectangularSelectionCaret, column + 4);
        editor->Send(EmptyUndoBuffer);
        editor->Send(command);
        const auto checkJoined = [&] {
            Require(TestEditor::Text(editor) == "\x81\x81\n\x81\x81" && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetSelectionEmpty),
                    "column deletion joins two pairs of isolated GBK bytes");
            Require(editor->Send(GetSelectionNCaret, 0) == 2 && editor->Send(GetSelectionNCaret, 1) == 5,
                    "both column carets follow the newly joined native characters");
        };
        checkJoined();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == source && *editor->RawNativeBytes() == marks && !editor->Send(CanUndo),
                "one Undo separates the native pairs on both rows");
        editor->Send(Redo);
        checkJoined();
    }
    const auto savedBackspace = editor->Send(GetBackSpaceUnIndents);
    const auto savedIndent = editor->Send(GetIndent);
    constexpr int smartBackspace = 2;
    editor->Send(SetBackSpaceUnIndents, smartBackspace);
    editor->Send(SetIndent, 4);
    for (const auto command : {DeleteBack, DeleteBackNotLine}) {
        for (const intptr_t spaces : {4, 5, 6, 7}) {
            const std::string source = std::string("\x81Z") + std::string(spaces, ' ') + "!";
            editor->Send(ClearSelections);
            editor->Send(TargetWholeDocument);
            editor->ReplaceTargetWithNativeBytes(source, {{0, 2}});
            editor->Send(SetSel, spaces + 2, spaces + 2);
            editor->Send(EmptyUndoBuffer);
            Require(editor->Send(GetColumn, spaces + 2, -1) == spaces + 1, "GBK pair occupies one column");
            editor->Send(command);
            Require(TestEditor::Text(editor) == "\x81Z   !", "smart Backspace stops at native column four");
            TestEditor::RequireSelection(editor, 5, 5, "caret follows three remaining spaces after a GBK pair");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == source && !editor->Send(CanUndo), "Undo restores the native padding");
            editor->Send(Redo);
            TestEditor::RequireSelection(editor, 5, 5, "Redo restores the native indentation stop");
        }
        const std::string mixedRows = "a    !\n\x81Z      !";
        editor->Send(ClearSelections);
        editor->Send(TargetWholeDocument);
        editor->ReplaceTargetWithNativeBytes(mixedRows, {{7, 9}});
        editor->Send(SetSelection, 5, 5);
        editor->Send(AddSelection, 15, 15);
        editor->Send(EmptyUndoBuffer);
        editor->Send(command);
        Require(TestEditor::Text(editor) == "a   !\n\x81Z   !" && editor->Send(GetSelectionNCaret, 0) == 4 &&
                    editor->Send(GetSelectionNCaret, 1) == 11 && editor->Send(GetBackSpaceUnIndents) == smartBackspace,
                "ordinary and native rows use their own indentation stops without changing Backspace settings");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == mixedRows && !editor->Send(CanUndo),
                "one Undo restores padding at both carets");
        const auto additional = editor->Send(GetAdditionalSelectionTyping);
        editor->Send(SetAdditionalSelectionTyping, 0);
        editor->Send(SetSel, 0, 1);
        editor->Send(AddSelection, 15, 15);
        editor->Send(command);
        Require(TestEditor::Text(editor) == "a    !\n\x81Z   !" && editor->Send(GetCurrentPos) == 12,
                "a filtered secondary selection cannot change the main GBK indentation stop");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == mixedRows && !editor->Send(CanUndo),
                "one Undo restores the filtered native padding");
        editor->Send(SetAdditionalSelectionTyping, additional);
        for (const bool native : {true, false}) {
            const std::string source = native ? "abc\x81    \x81" : "A\r    \nB";
            const auto expected = native ? "abc\x81\x81" : "A\r\nB";
            const auto caret = native ? 8 : 6;
            const auto after = native ? 5 : 3;
            const NativeByteRanges marks = native ? NativeByteRanges{{3, 4}, {8, 9}} : NativeByteRanges{};
            editor->Send(ClearSelections);
            editor->Send(TargetWholeDocument);
            editor->ReplaceTargetWithNativeBytes(source, marks);
            editor->Send(SetSel, caret, caret);
            editor->Send(EmptyUndoBuffer);
            editor->Send(command);
            Require(TestEditor::Text(editor) == expected, "smart Backspace clears all four separating spaces");
            TestEditor::RequireSelection(editor, after, after, "smart Backspace skips the joined pair");
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == source && *editor->RawNativeBytes() == marks && !editor->Send(CanUndo),
                    "one Undo restores the separating spaces");
            editor->Send(Redo);
            TestEditor::RequireSelection(editor, after, after, "Redo restores the smart Backspace caret");
        }
    }
    editor->Send(SetIndent, savedIndent);
    editor->Send(SetBackSpaceUnIndents, savedBackspace);
    const std::string outer = "0123456789";
    const std::string projected = outer + "\n\x81]!\n" + outer;
    const auto middle = static_cast<intptr_t>(outer.size() + 1);
    const NativeByteRanges marked{{middle, middle + 2}};
    editor->Send(ClearSelections);
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes(projected, marked);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    const auto bottom = editor->Send(PositionFromLine, 2);
    intptr_t column = 1;
    for (const bool reverse : {false, true}) {
        // Grow the rectangle until it first covers the glyph on the middle row.
        for (column = 1; column < middle; ++column) {
            editor->Send(SetRectangularSelectionAnchor, reverse ? bottom + column : 0);
            editor->Send(SetRectangularSelectionCaret, reverse ? 0 : bottom + column);
            if (editor->Send(GetSelectionNEnd, 1) > middle) break;
        }
        Require(editor->Send(GetSelections) == 3 && editor->Send(GetSelectionNStart, 1) == middle &&
                    editor->Send(GetSelectionNEnd, 1) == middle + 2,
                "a rectangle projected across a GBK character includes its trail");
        if (!reverse) {
            editor->Send(CharLeftRectExtend);
            editor->Send(CharRightRectExtend);
            Require(editor->Send(GetSelectionNEnd, 1) == middle + 2,
                    "keyboard extension from an ASCII row also selects the entire GBK character");
        }
        editor->Send(Clear);
        const auto remaining = outer.substr(column);
        Require(TestEditor::Text(editor) == remaining + "\n!\n" + remaining && editor->RawNativeBytes()->empty(),
                "a projected rectangle removes the GBK pair but keeps adjacent punctuation");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == projected && *editor->RawNativeBytes() == marked &&
                    editor->Send(GetSelectionNEnd, 1) == middle + 2 && !editor->Send(CanUndo),
                "Undo restores the native pair and the full selected range on the middle row");
        editor->Send(SetRectangularSelectionAnchor, reverse ? bottom + column : column);
        editor->Send(SetRectangularSelectionCaret, reverse ? column : bottom + column);
        Require(editor->Send(GetSelectionEmpty), "a zero-width rectangle stays empty across a native pair");
        const auto typed = outer.substr(0, column) + "X" + remaining;
        const auto expected = typed + "\n\x81]X!\n" + typed;
        wxKeyEvent event(wxEVT_CHAR);
        event.m_keyCode = event.m_uniChar = 'X';
        event.SetEventObject(editor);
        editor->GetEventHandler()->ProcessEvent(event);
        const auto checkTyped = [&] {
            Require(TestEditor::Text(editor) == expected &&
                        *editor->RawNativeBytes() == NativeByteRanges{{middle + 1, middle + 3}},
                    "column typing inserts after the complete GBK pair and keeps its byte markings");
        };
        checkTyped();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == projected && *editor->RawNativeBytes() == marked &&
                    editor->Send(GetSelectionNCaret, 1) == middle + 2 && !editor->Send(CanUndo),
                "Undo restores the column caret outside the GBK pair");
        editor->Send(Redo);
        checkTyped();
        editor->Send(Undo);
        editor->Send(SetRectangularSelectionCaret, reverse ? middle - 1 : bottom + middle - 1);
        Require(editor->Send(GetSelectionNStart, 1) != middle + 1,
                "a selection starting inside the GBK character cannot leave its lead behind");

        const auto from = reverse ? bottom + column : column;
        editor->Send(SetSel, from, from);
        editor->Send(ChooseCaretX);
        editor->Send(reverse ? LineUp : LineDown);
        TestEditor::RequireSelection(editor, middle + 2, middle + 2, "vertical motion passes the GBK trail");
        editor->Send(reverse ? LineDown : LineUp);
        TestEditor::RequireSelection(editor, from, from, "vertical motion retains the original display column");
        editor->Send(reverse ? LineUpExtend : LineDownExtend);
        TestEditor::RequireSelection(editor, from, reverse ? middle : middle + 2,
                                     "vertical extension includes both bytes of the GBK character");
        editor->Send(Clear);
        Require(TestEditor::Text(editor) ==
                        (reverse ? outer + "\n" + remaining : outer.substr(0, column) + "!\n" + outer) &&
                    editor->RawNativeBytes()->empty(),
                "vertical selection deletion keeps adjacent punctuation and ordinary text");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == projected && *editor->RawNativeBytes() == marked && !editor->Send(CanUndo),
                "Undo restores both lines and the full native pair after a vertical selection");
    }
    // One page of movement leaves one visible line in common.
    const auto page = editor->Send(LinesOnScreen) - 1;
    Require(page > 0, "the editor shows at least two lines");
    const auto padding = std::string(page, '\n');
    const auto target = static_cast<intptr_t>(outer.size()) + page;
    const auto last = target + 3 + page;
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes(outer + padding + "\x81]!" + padding + outer, {{target, target + 2}});
    for (const bool reverse : {false, true}) {
        const auto from = reverse ? last + column : column;
        editor->Send(GotoPos, from);
        editor->Send(ChooseCaretX);
        editor->Send(reverse ? PageUpExtend : PageDownExtend);
        TestEditor::RequireSelection(editor, from, reverse ? target : target + 2,
                                     "page extension includes both bytes of the GBK character");
    }
    const auto pair = page + middle;
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes(padding + projected + padding, {{pair, pair + 2}});
    for (const bool up : {false, true}) {
        const auto from = page + (up ? bottom : 0) + column;
        const auto top = up ? 1 : page + 1;
        for (const auto command : {up ? LineScrollUp : LineScrollDown, MoveCaretInsideView}) {
            editor->Send(SetSel, from, from);
            editor->Send(ChooseCaretX);
            editor->Send(SetFirstVisibleLine, command == MoveCaretInsideView ? top : up ? 2 : page);
            editor->Send(command);
            TestEditor::RequireSelection(editor, pair + 2, pair + 2, "scrolling keeps the caret outside a GBK pair");
            if (command != MoveCaretInsideView)
                Require(editor->Send(GetFirstVisibleLine) == top, "caret repair preserves one-line scrolling");
        }
    }
    editor->Send(SetSavePoint);
    Require(frame->NewDocument(), "close native word fixture");
}
void FilePolicy(EditorFrame* frame, const std::array<int, 4>& commands) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    editor->Send(SetReadOnly, 0);
    editor->Send(SetSavePoint);
    const TestFiles::TemporaryRoot directory;
    const auto path = directory.Path() / "delete-menu.txt";
    const std::string bytes("\x{ff}\x{fe}o\0n\0e\0 \0t\0w\0o\0", 16);
    TestFiles::WriteBytes(path, bytes);
    Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened,
            "open independently encoded UTF-16 bytes");
    const wxString originalPath = frame->DocumentPath();
    for (const int command : commands) {
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(frame->GetMenuBar()->IsEnabled(command) && TestEditor::Text(editor) == "one two" &&
                    !editor->Send(GetModify) && !editor->Send(CanUndo) && frame->DocumentPath() == originalPath &&
                    frame->DocumentEncoding() == FileEncoding::Utf16Le && frame->DocumentHasBom(),
                "exposing deletion menus preserves path, encoding, BOM, save point and text before execution");
    }
    for (const int command : {commands[2], commands[3]}) {
        editor->Send(SetSel, 7, 0);
        NativeSearch::Command(frame, command);
        Require(TestEditor::Text(editor) == "one two" && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                    frame->DocumentPath() == originalPath && frame->DocumentEncoding() == FileEncoding::Utf16Le &&
                    frame->DocumentHasBom(),
                "selection-only original word deletion retains the existing file format and save point");
    }
    Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == bytes,
            "selection-only word deletion saves the independently read original UTF-16LE/BOM disk bytes");
    Require(frame->NewDocument(), "close clean owned file before its temporary directory is released");
}
class DeleteMenuFixture {
public:
    bool Start() {
        const int language = wxTheApp->argc > 1 ? wxAtoi(wxTheApp->argv[1]) : 1033;
        AppLocalization::Initialize(static_cast<uint16_t>(language));
        settings_ = std::make_unique<SettingsStore>();
        settings_->values = OriginalSettings{};
        settings_->values.lineSelection = 0;
        auto* frame = std::make_unique<EditorFrame>(settings_.get()).release();
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame, language](bool ready) { Execute(frame, language, ready); });
        return true;
    }
    int Run() const {
        wxTheApp->OnRun();
        return result_;
    }

private:
    void Execute(EditorFrame* frame, int language, bool ready) noexcept {
        try {
            Require(ready, "owned native frame is presented");
            const auto commands = MenuCommands(frame, language);
            WordDeletionAtCarets(frame, commands);
            SharedVirtualDeletion(frame, commands[2]);
            ProtectedDeletionRanges(frame->Editor());
            VirtualForwardDeletion(frame->Editor());
            InteriorCharacterCarets(frame->Editor());
            OvertypeOverlappingCharacter(frame->Editor());
            MixedWordSelections(frame, commands);
            NativeWordDeletion(frame, commands);
            OriginalEditing(frame, commands);
            FilePolicy(frame, commands);
            SelectedLineDeletion(frame->Editor());
            BlankLineDeletionWithCarets(frame->Editor());
            ProtectedCharacterDeletion(frame->Editor());
            RepeatedColumnDeletion(frame->Editor());
            std::puts("PASS: original deletion menu, shortcuts and file policy");
            result_ = 0;
        } catch (const std::exception& error) {
            DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
        }
        frame->Destroy();
        wxTheApp->ExitMainLoop();
    }
    int result_ = 1;
    std::unique_ptr<SettingsStore> settings_;
};
} // namespace
WXNOTEPAD_NATIVE_FIXTURE(DeleteMenuFixture);
