#include "diagnostics/print.h"
#include "editor/editor_control.h"
#include "document/document_session.h"
#include "file_helpers.h"
#include "ScintillaTypes.h"
#include <wx/wx.h>
#include <cstdio>
#include <print>
#include <utility>
#include <stdexcept>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void Key(EditorControl* editor, int key, bool control = false, bool shift = false) {
    wxKeyEvent event(wxEVT_KEY_DOWN);
    event.m_keyCode = key;
    event.m_controlDown = control;
    event.m_shiftDown = shift;
    event.SetEventObject(editor);
    editor->GetEventHandler()->ProcessEvent(event);
}
void Layout(EditorControl* editor) {
    for (int attempt = 0; attempt < 5; ++attempt) {
        wxYield();
        editor->Refresh();
        editor->Update();
        wxMilliSleep(10);
    }
}
void Selection(EditorControl* editor, intptr_t anchor, intptr_t caret, const char* message) {
    Require(editor->Send(Message::GetAnchor) == anchor && editor->Send(Message::GetCurrentPos) == caret, message);
}
void SeedHistory(EditorControl* editor) {
    using enum Scintilla::Message;
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
}
void Unchanged(EditorControl* editor, const std::string& expected) {
    using enum Scintilla::Message;
    std::string text(static_cast<size_t>(editor->Send(GetLength)) + 1, '\0');
    editor->Send(GetText, text.size(), reinterpret_cast<intptr_t>(text.data()));
    text.pop_back();
    Require(text == expected && !editor->Send(GetModify) && !editor->Send(CanUndo) && editor->Send(CanRedo),
            "navigation preserves text, save point and undo/redo availability");
    editor->Send(Redo);
    Require(editor->Send(GetLength) == static_cast<intptr_t>(expected.size() + 1),
            "pending redo still performs the original edit");
    editor->Send(Undo);
}
void CoincidentCarets(EditorControl* editor) {
    using enum Scintilla::Message;
    constexpr auto text = "abcde\nfgh";
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(text));
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    for (const auto command : {Home, LineEnd}) {
        SeedHistory(editor);
        editor->Send(SetSel, 1, 1);
        editor->Send(AddSelection, 7, 7);
        editor->Send(AddSelection, 3, 3);
        editor->Send(command);
        const auto first = command == Home ? 0 : 5;
        const auto second = command == Home ? 6 : 9;
        Require(editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNCaret, 0) == first &&
                    editor->Send(GetSelectionNCaret, 1) == second,
                "merge two nonadjacent carets on the first row");
        Require(editor->Send(GetMainSelection) == 0 && editor->Send(GetCurrentPos) == first,
                "Home and End keep the surviving caret on the primary row");
        Unchanged(editor, text);
    }
}
void Visible(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto position = editor->Send(GetCurrentPos);
    const auto x = editor->Send(PointXFromPosition, 0, position);
    const auto y = editor->Send(PointYFromPosition, 0, position);
    Require(x >= 0 && x < editor->GetClientSize().x && y >= 0 && y < editor->GetClientSize().y,
            "navigation reveals the caret on both axes");
}
void CheckNativeRows(EditorControl* editor, std::string_view character) {
    using enum Scintilla::Message;
    std::string source;
    for (int i = 0; i < 200; ++i)
        source += character;
    const auto width = static_cast<intptr_t>(character.size());
    const auto length = static_cast<intptr_t>(source.size());
    editor->Send(TargetWholeDocument);
    editor->ReplaceTargetWithNativeBytes(source, {{0, length}});
    editor->Send(SetWrapMode, std::to_underlying(Scintilla::Wrap::Char));
    editor->Send(GotoPos, 0);
    Layout(editor);
    Require(editor->Send(WrapCount, 0) > 3, "native characters span multiple display rows");
    const auto y = editor->Send(PointYFromPosition, 0, 0);
    intptr_t second = 0;
    while (second < length && editor->Send(PointYFromPosition, 0, second) == y)
        ++second;
    Require(second > 2 * width && second + 2 * width < length, "locate a wrapped row inside the native run");
    // A narrow row can have just two valid stops for a four-byte character.
    // Start each command from the other stop to avoid the repeated-key action.
    const auto first = (second + width - 1) / width * width;
    for (const bool home : {false, true}) {
        const auto inside = home ? first + width : first;
        for (const bool extend : {false, true}) {
            editor->Send(GotoPos, inside);
            Key(editor, home ? WXK_HOME : WXK_END, false, extend);
            const auto target = editor->Send(GetCurrentPos);
            if (target % width)
                std::println(stderr, "Wrapped {} at byte {}, next row starts at {}", home ? "Home" : "End", target,
                             second);
            Require((home ? target < inside : target > inside) && target % width == 0 &&
                        editor->Send(PointYFromPosition, 0, target) == editor->Send(PointYFromPosition, 0, inside),
                    "visual boundary keeps native characters intact on the same display row");
            Selection(editor, extend ? inside : target, target, "wrapped movement respects the selection anchor");
            Key(editor, home ? WXK_HOME : WXK_END, false, extend);
            const auto logical = home ? 0 : length;
            Selection(editor, extend ? inside : logical, logical, "repeated key reaches the logical boundary");
            editor->Send(GotoPos, inside);
            editor->Send(home ? (extend ? HomeDisplayExtend : HomeDisplay)
                              : (extend ? LineEndDisplayExtend : LineEndDisplay));
            Selection(editor, extend ? inside : target, target, "display commands share the native boundary");
        }
    }
}
void NativeWrappedNavigation(EditorControl* editor) {
    const TestFiles::TemporaryRoot directory;
    const auto path = directory.Path() / "wrapped.txt";
    TestFiles::WriteBytes(path, "seed");
    DocumentSession document(*editor);
    const EncodingChoice gbk(FileEncoding::Gbk, false, true);
    Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path), gbk}).status == OpenStatus::Opened,
            "open a GBK document for wrapped navigation");
    CheckNativeRows(editor, "\x81]");
    CheckNativeRows(editor, "\x81\x81");
    const EncodingChoice gb18030(FileEncoding::Gb18030, false, true);
    Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path), gb18030}).status == OpenStatus::Opened,
            "open a GB18030 document for wrapped navigation");
    CheckNativeRows(editor, "\x94\x39\xfc\x36");
}
class NavigationApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame =
            new wxFrame(nullptr, wxID_ANY, "Original navigation bindings", wxDefaultPosition, wxSize(360, 240));
        auto* editor = new EditorControl(frame);
        frame->Show();
        CallAfter([this, frame, editor] {
            try {
                using enum Scintilla::Message;
                std::string text = "\t  ";
                for (int repeat = 0; repeat < 35; ++repeat)
                    text += "word 中文😀 ";
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>(text.c_str()));
                SeedHistory(editor);
                editor->Send(SetWrapMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::Wrap::Word)));
                editor->Send(GotoPos, 0);
                Layout(editor);
                Require(editor->Send(WrapCount, 0) > 3, "fixture has continuation rows");
                const auto height = editor->Send(TextHeight, 0);
                const auto textLeft = editor->Send(PointXFromPosition, 0, 0);
                const auto rowStart = editor->Send(PositionFromPointClose, textLeft, height + 2);
                const auto insideRow = editor->Send(PositionFromPointClose, textLeft + 120, height + 2);
                Require(rowStart > 3 && insideRow > rowStart, "hit testing locates second visual row");
                editor->Send(GotoPos, insideRow);
                Key(editor, WXK_HOME);
                Selection(editor, rowStart, rowStart, "Home first reaches the continuation row start");
                Key(editor, WXK_HOME);
                Selection(editor, 3, 3, "Home at continuation start reaches logical indentation");
                Key(editor, WXK_HOME);
                Selection(editor, 0, 0, "Home at indentation reaches physical start");
                Key(editor, WXK_HOME);
                Selection(editor, 3, 3, "Home on first row toggles back to indentation");
                std::puts("PASS: wrapped Home continuation rows and first-row indentation toggle");
                editor->Send(GotoPos, insideRow);
                Key(editor, WXK_HOME, false, true);
                Selection(editor, insideRow, rowStart, "Shift+Home extends to continuation start");
                Key(editor, WXK_HOME, false, true);
                Selection(editor, insideRow, 3, "repeated Shift+Home retains anchor at logical indentation");
                // The pinned public display command supplies the font-dependent visual end;
                // literal logical endpoints below independently check the repeated-key rule.
                editor->Send(GotoPos, insideRow);
                editor->Send(LineEndDisplay);
                const auto rowEnd = editor->Send(GetCurrentPos);
                Require(rowEnd > insideRow && rowEnd < static_cast<intptr_t>(text.size()),
                        "second row ends before logical EOL");
                editor->Send(GotoPos, insideRow);
                Key(editor, WXK_END);
                Selection(editor, rowEnd, rowEnd, "End first reaches the visual row end");
                Key(editor, WXK_END);
                Selection(editor, static_cast<intptr_t>(text.size()), static_cast<intptr_t>(text.size()),
                          "repeated End reaches logical EOL");
                editor->Send(GotoPos, insideRow);
                Key(editor, WXK_END, false, true);
                Selection(editor, insideRow, rowEnd, "Shift+End extends to visual row end");
                Key(editor, WXK_END, false, true);
                Selection(editor, insideRow, static_cast<intptr_t>(text.size()),
                          "repeated Shift+End retains anchor at logical EOL");
                Visible(editor);
                editor->Send(GotoPos, 4);
                Key(editor, WXK_HOME);
                Selection(editor, 3, 3, "Home inside the first visual row reaches indentation");
                editor->Send(GotoPos, 4);
                Key(editor, WXK_END);
                Require(editor->Send(GetCurrentPos) > 4 && editor->Send(GetCurrentPos) < insideRow,
                        "End inside the first visual row stops before the continuation row");
                Unchanged(editor, text);
                editor->Send(SetWrapMode, 0);
                Layout(editor);
                editor->Send(GotoPos, text.size());
                Key(editor, WXK_HOME, false, true);
                Selection(editor, static_cast<intptr_t>(text.size()), 3,
                          "unwrapped Shift+Home reaches tab/space indentation");
                Key(editor, WXK_HOME, false, true);
                Selection(editor, static_cast<intptr_t>(text.size()), 0,
                          "unwrapped repeated Shift+Home reaches logical start");
                Key(editor, WXK_END, false, true);
                Selection(editor, static_cast<intptr_t>(text.size()), static_cast<intptr_t>(text.size()),
                          "unwrapped Shift+End reaches logical end");
                Visible(editor);
                Unchanged(editor, text);
                std::puts("PASS: wrapped End and Shift Home/End selection endpoints");
                Paragraphs(editor);
                editor->Send(SetWrapMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::Wrap::Word)));
                Paragraphs(editor);
                FoldedParagraphs(editor);
                NativeWrappedNavigation(editor);
                CoincidentCarets(editor);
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
    void Paragraphs(EditorControl* editor) {
        const std::string text = "\t  alpha中文😀\r\nbeta\r\n \t\r\n\r\nsecond\r\nline\r\n\t\r\nthird";
        const auto second = static_cast<intptr_t>(text.find("second"));
        const auto third = static_cast<intptr_t>(text.find("third"));
        editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(text.c_str()));
        SeedHistory(editor);
        Layout(editor);
        editor->Send(Message::GotoPos, 4);
        Key(editor, WXK_PAGEDOWN, true);
        Selection(editor, second, second, "Ctrl+PageDown skips nonempty lines and whitespace-only separators");
        Key(editor, WXK_PAGEDOWN, true, true);
        Selection(editor, second, third, "Ctrl+Shift+PageDown extends to next paragraph");
        Key(editor, WXK_PAGEUP, true, true);
        Selection(editor, second, second, "Ctrl+Shift+PageUp contracts selection to paragraph start");
        Key(editor, WXK_PAGEUP, true, true);
        Selection(editor, second, 0, "Ctrl+Shift+PageUp reverses selection through first paragraph");
        editor->Send(Message::GotoPos, second + 2);
        Key(editor, WXK_PAGEUP, true);
        Selection(editor, second, second, "Ctrl+PageUp inside a paragraph visits its own start");
        Key(editor, WXK_PAGEUP, true);
        Selection(editor, 0, 0, "Ctrl+PageUp at paragraph start visits previous paragraph");
        Key(editor, WXK_PAGEUP, true);
        Selection(editor, 0, 0, "paragraph up clamps at document start");
        editor->Send(Message::GotoPos, third);
        Key(editor, WXK_PAGEDOWN, true);
        Selection(editor, static_cast<intptr_t>(text.size()), static_cast<intptr_t>(text.size()),
                  "paragraph down clamps at document end");
        Visible(editor);
        Unchanged(editor, text);
        std::puts("PASS: paragraph navigation, whitespace separators, selection reversal and document boundaries");
    }
    void FoldedParagraphs(EditorControl* editor) {
        using enum Scintilla::Message;
        std::string text = "top\n\nheader\n\nhidden\n\nvisible\n\n";
        for (int line = 0; line < 60; ++line)
            text += "\t中文😀 long line\n";
        text += "\nlast";
        editor->Send(SetText, 0, reinterpret_cast<intptr_t>(text.c_str()));
        SeedHistory(editor);
        editor->Send(SetFoldLevel, 2, 0x2400);
        for (int line = 3; line <= 5; ++line)
            editor->Send(SetFoldLevel, line, 0x401);
        editor->Send(SetFoldLevel, 6, 0x400);
        editor->Send(SetFoldExpanded, 2, 0);
        editor->Send(HideLines, 3, 5);
        editor->Send(GotoPos, 5);
        Layout(editor);
        Key(editor, WXK_PAGEDOWN, true);
        Selection(editor, 21, 21, "paragraph down skips folded paragraph without expanding it");
        Key(editor, WXK_PAGEUP, true, true);
        Selection(editor, 21, 5, "extended paragraph up skips hidden paragraph and retains anchor");
        Key(editor, WXK_END);
        Selection(editor, 11, 11, "End on collapsed header retains its logical endpoint");
        Key(editor, WXK_HOME, false, true);
        Selection(editor, 11, 5, "Shift+Home on collapsed header retains its anchor");
        Require(!editor->Send(GetLineVisible, 4) && !editor->Send(GetFoldExpanded, 2),
                "navigation retains fold contraction");
        editor->Send(GotoPos, 21);
        Key(editor, WXK_PAGEDOWN, true);
        const auto body = static_cast<intptr_t>(text.find("\t中文"));
        Selection(editor, body, body, "paragraph down reaches the long paragraph");
        Key(editor, WXK_PAGEDOWN, true, true);
        Selection(editor, body, static_cast<intptr_t>(text.size()) - 4,
                  "extended paragraph down crosses offscreen lines");
        Visible(editor);
        Key(editor, WXK_PAGEUP, true);
        Selection(editor, body, body, "paragraph up returns from an offscreen paragraph");
        Visible(editor);
        Unchanged(editor, text);
        std::puts("PASS: folded paragraphs, wrapped caret visibility and preserved text/history");
    }
};
} // namespace
wxIMPLEMENT_APP(NavigationApp);
