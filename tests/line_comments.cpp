#include "syntax_menu_helpers.h"
#include "diagnostics/print.h"
#include "status_helpers.h"
#include "app/editor_frame.h"
#include <array>
#include "native_search_helpers.h"
#include "native_key_helpers.h"
#include "protected_style.h"
#include "file_helpers.h"
#include "settings/settings_store.h"
#include <wx/app.h>
#include <wx/menu.h>
#include <wx/ffile.h>
#include <chrono>
#include <wx/modalhook.h>
#include <cstdio>
#include <print>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void Toggle(EditorFrame* frame) {
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", "Toggle Line Comment");
    Require(id != wxNOT_FOUND, "Edit menu exposes Toggle Line Comment");
    NativeSearch::Command(frame, id);
}
void Choose(EditorFrame* frame, const char* language) {
    TestSyntax::SelectScheme(frame, language, NativeSearch::Command);
}
void Range(EditorControl* editor, intptr_t anchor, intptr_t caret) {
    TestEditor::RequireSelection(editor, anchor, caret,
                                 "original anchor/caret adjustment preserves selection direction");
}
void NativeKey(EditorControl* editor, bool divide, bool shift = false, bool alt = false) {
#ifdef __WXMSW__
    const bool handled =
        NativeSearch::WindowsShortcut(editor, divide ? VK_DIVIDE : VK_OEM_2,
                                      {{VK_CONTROL, 0x80}, {VK_SHIFT, shift ? 0x80 : 0}, {VK_MENU, alt ? 0x80 : 0}});
    Require(handled || shift || alt,
            divide ? "native Ctrl+Divide accelerator is handled" : "native Ctrl+/ accelerator is handled");
#else
    wxString focusFile;
    NativeKeys::FocusEditor(static_cast<EditorFrame*>(wxGetTopLevelParent(editor)), "wxnotepad", focusFile);
    bool received = false;
    wxEvtHandler observer;
    observer.Bind(wxEVT_KEY_UP, [&received, divide](wxKeyEvent& event) {
        // Previous native input can still release modifiers after this request.
        const int key = event.GetKeyCode();
        if (divide ? key == WXK_NUMPAD_DIVIDE || key == WXK_DIVIDE : key == '/' || key == '?') received = true;
        event.Skip();
    });
    editor->PushEventHandler(&observer);
    {
        wxFFile request(focusFile, "wb");
        request.Write(wxString("key:ctrl+") + (shift ? "shift+" : "") + (alt ? "alt+" : "") +
                      (divide ? "KP_Divide" : "slash"));
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!received && std::chrono::steady_clock::now() < deadline) {
        wxYield();
        wxMilliSleep(10);
    }
    editor->PopEventHandler(false);
    Require(received, divide ? "native private-display Divide release reaches editor"
                             : "native private-display slash release reaches editor");
#endif
    wxYield();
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
void ProtectedMarkers(EditorControl* editor) {
    using enum Scintilla::Message;
    TestEditor::ProtectedStyle style(editor);
    for (const auto position : {0, 3, 4}) {
        constexpr auto before = "  // \n// next";
        TestEditor::ResetStream(editor, before, 12, 1);
        style.Protect(position);
        editor->ToggleLineComments("//", true);
        Require(TestEditor::Text(editor) == "  // \nnext", "protect the entire marker removal and handle later rows");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo), "undo restores editable prefixes");
    }
    TestEditor::ResetStream(editor, "// word", 6, 3);
    style.Protect(1);
    editor->ToggleLineComments("//", true);
    Require(TestEditor::Text(editor) == "// word" && !editor->Send(CanUndo), "a locked prefix stays intact");
    Range(editor, 6, 3);
    TestEditor::ResetStream(editor, "  word", 5, 2);
    style.Protect(1);
    style.Protect(2);
    editor->ToggleLineComments("//", true);
    Require(TestEditor::Text(editor) == "  word" && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "a comment prefix cannot split protected indentation and text");
    Range(editor, 5, 2);
    for (const std::string row : {"  two", "    // two", " "}) {
        const std::string before = "  one\n" + row + "\n  three";
        TestEditor::ResetStream(editor, before.c_str(), before.size(), 0);
        const auto position = row == " " ? 7 : 8;
        style.Protect(position - 1);
        style.Protect(position);
        editor->ToggleLineComments("//", true);
        const auto after = "  // one\n" + row + "\n  // three";
        Require(TestEditor::Text(editor) == after, "skip a locked marker position but still comment editable lines");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo), "undo both editable prefixes together");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == after, "redo skips the protected row");
    }
}
void Protection(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    {
        RectangleFeedback feedback;
        TestEditor::RequireThinRectangleUnchanged(
            editor, [&] { Toggle(frame); }, "line comments preserve thin rectangular carets");
        Require(feedback.count == 1, "line comments warn for a thin rectangle");
    }
    const int id = frame->GetMenuBar()->FindMenuItem("Edit", "Toggle Line Comment");
    TestEditor::ResetStream(editor, "alpha\nbeta", 0, 5);
    Choose(frame, "Plain Text");
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(!frame->GetMenuBar()->IsEnabled(id), "Plain Text has original no-line-comment capability");
    wxCommandEvent plainCommand(wxEVT_MENU, id);
    frame->GetEventHandler()->ProcessEvent(plainCommand);
    Require(TestEditor::Text(editor) == "alpha\nbeta" && !editor->Send(CanUndo),
            "Plain Text command retains bytes and history");
    Choose(frame, "C/C++");
    editor->Send(SetReadOnly, 1);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame->GetMenuBar()->IsEnabled(id),
            "original read-only line-comment menu retains its lexer capability gate");
    wxCommandEvent readOnlyCommand(wxEVT_MENU, id);
    frame->GetEventHandler()->ProcessEvent(readOnlyCommand);
    Require(TestEditor::Text(editor) == "alpha\nbeta" && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "read-only command retains bytes, save point and history");
    editor->Send(SetReadOnly, 0);
    Toggle(frame);
    editor->Send(Undo);
    editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
    editor->Send(SetRectangularSelectionAnchor, 0);
    editor->Send(SetRectangularSelectionCaret, 7);
    const auto anchor = editor->Send(GetRectangularSelectionAnchor);
    const auto caret = editor->Send(GetRectangularSelectionCaret);
    RectangleFeedback feedback;
    Toggle(frame);
    Require(feedback.count == 1, "rectangular selection reports original unsupported operation");
    Require(TestEditor::Text(editor) == "alpha\nbeta" && !editor->Send(CanUndo) && editor->Send(CanRedo) &&
                !editor->Send(GetModify) && editor->Send(GetRectangularSelectionAnchor) == anchor &&
                editor->Send(GetRectangularSelectionCaret) == caret,
            "unsupported rectangle retains bytes, selection, save point, undo and pending redo");
    editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Stream)));
    std::puts("PASS: Plain Text, read-only and original rectangular-selection warning preserve document/history");
}
void SavedBytes(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const auto directory = TestFiles::TemporaryDirectory("wxnotepad-line-comment");
    std::filesystem::create_directory(directory);
    struct Fixture {
        const char* name;
        FileEncoding encoding;
        std::string before;
        std::string after;
    };
    const std::array<Fixture, 3> fixtures = {{
        {"utf8", FileEncoding::Utf8, "\x{ef}\x{bb}\x{bf}中文\r\nB\nlast", "\x{ef}\x{bb}\x{bf}// 中文\r\n// B\n// last"},
        {"gbk", FileEncoding::Gbk, "\x{d6}\x{d0}\x{ce}\x{c4}\rB\r\nlast\n",
         "// \x{d6}\x{d0}\x{ce}\x{c4}\r// B\r\n// last\n"},
        {"utf16", FileEncoding::Utf16Le,
         std::string("\x{ff}\x{fe}\x{2d}\x{4e}\x{87}\x{65}\x{0d}\0\x{0a}\0\x{42}\0", 12),
         std::string("\x{ff}\x{fe}/\0/\0 \0\x{2d}\x{4e}\x{87}\x{65}\x{0d}\0\x{0a}\0/\0/\0 \0\x{42}\0", 24)},
    }};
    for (const auto& fixture : fixtures) {
        using enum Scintilla::Message;
        const auto path = directory / (std::string(fixture.name) + ".cpp");
        {
            std::ofstream file(path, std::ios::binary);
            file.write(fixture.before.data(), static_cast<std::streamsize>(fixture.before.size()));
        }
        editor->Send(SetSavePoint);
        Require(frame->Open(wxString::FromUTF8(path.string()), fixture.encoding).status == OpenStatus::Opened,
                "open encoded fixture through application");
        editor->Send(SelectAll);
        Toggle(frame);
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == fixture.after,
                "comment Save preserves exact encoding, BOM, EOL bytes and final newline");
        Require(StatusMetadata(frame).Contains("C/C++"), "comment retains document language");
        editor->Send(Undo);
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == fixture.before,
                "one Undo restores independent original disk bytes");
        editor->Send(Redo);
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == fixture.after,
                "one Redo restores independent commented disk bytes");
    }
    std::filesystem::remove_all(directory);
    std::puts(
        "PASS: independent UTF-8 BOM, GBK, UTF-16LE BOM disk bytes, mixed EOLs, final newline, language and Undo/Redo");
}
void BlankLineComments(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestEditor::ResetStream(editor, "b\n\nq", 0, 2);
    editor->SelectLines();
    Toggle(frame);
    Require(TestEditor::Text(editor) == "// b\n//\nq", "comment includes the last selected empty line");
    Toggle(frame);
    Require(TestEditor::Text(editor) == "b\n\nq", "uncomment restores both selected lines");
    editor->Send(SetTabWidth, 4);
    bool aligned = true;
    const auto check = [&](const char* original, std::string_view expected, bool tabs) {
        editor->Send(SetUseTabs, tabs);
        TestEditor::ResetStream(editor, original);
        editor->Send(SelectAll);
        Toggle(frame);
        const auto actual = TestEditor::Text(editor);
        if (actual != expected) {
            std::println(stderr, "Blank comment size: {} expected {} (tabs={})", actual.size(), expected.size(), tabs);
            aligned = false;
        }
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == original && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "one undo restores the exact blank lines");
    };
    check("\n\n", "//\n//\n", false);
    check("  \r\n\t\n", "  //\r\n\t//\n", true);
    check("    a\n  \n    b", "    // a\n    //\n    // b", false);
    check("\t  a\n  \n\t  b", "\t  // a\n  \t  //\n\t  // b", true);
    check("\t  a\n\t\n\t  b", "\t  // a\n\t  //\n\t  // b", true);
    check("  a\n    \n  b", "  // a\n  //   \n  // b", false);
    Require(aligned, "blank lines keep their own indentation or pad only to the shared comment column");
}

void Selections(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    editor->Send(SetUseTabs, 0);
    const char* original = "    alpha\r\n  beta\n\n    // kept\rnext";
    const char* commented = "  //   alpha\r\n  // beta\n  //\n  //   // kept\rnext";
    TestEditor::ResetStream(editor, original);
    editor->Send(SetSel, 3, editor->Send(PositionFromLine, 4));
    Toggle(frame);
    Require(TestEditor::Text(editor) == commented, "common column, blank line and deeper comment match original");
    Range(editor, 0, editor->Send(PositionFromLine, 4));
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == original && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "one Undo restores exact mixed EOL bytes and save point");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == commented, "one Redo restores whole comment group");
    const auto redoCaret = editor->Send(PositionFromLine, 4);
    Range(editor, redoCaret, redoCaret);
    editor->Send(SetSel, editor->Send(PositionFromLine, 4), 3);
    Toggle(frame);
    Require(TestEditor::Text(editor) == original, "uncomment reverses whole original multiline edit");
    Range(editor, editor->Send(PositionFromLine, 4), 0);
    TestEditor::ResetStream(editor, "  // alpha\n  plain\n    //  deep\n  //\nend");
    editor->Send(SetSel, 0, editor->Send(PositionFromLine, 4));
    Toggle(frame);
    Require(TestEditor::Text(editor) == "  alpha\n  plain\n     deep\n\nend",
            "first commented line deletes only comments and one pad");
    const char* joined = "// a\r//\n// b\n// outside";
    TestEditor::ResetStream(editor, joined);
    editor->Send(SetSel, editor->Send(PositionFromLine, 3), 0);
    Toggle(frame);
    Require(TestEditor::Text(editor) == "a\r\nb\n// outside",
            "uncommenting a marker between CR and LF never removes a comment beyond the selection");
    Range(editor, 5, 0);
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == joined && !editor->Send(CanUndo), "one Undo restores all selected markers");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == "a\r\nb\n// outside", "Redo leaves the unselected marker intact");
    TestEditor::ResetStream(editor, "a\r//\nb", 3, 3);
    Toggle(frame);
    Require(TestEditor::Text(editor) == "a\r\nb", "uncommenting a marker-only line joins its two line endings");
    Range(editor, 3, 3);
    editor->Send(Undo);
    editor->Send(Redo);
    Range(editor, 3, 3);
    TestEditor::ResetStream(editor, "  plain\n  // existing\n");
    editor->Send(SelectAll);
    Toggle(frame);
    Require(TestEditor::Text(editor) == "  // plain\n  // existing\n",
            "add action leaves already-commented line at common column alone");
    TestEditor::ResetStream(editor, "\talpha\n    beta\n");
    editor->Send(SetTabWidth, 4);
    editor->Send(SelectAll);
    Toggle(frame);
    Require(TestEditor::Text(editor) == "\t// alpha\n    // beta\n", "common column uses visual tab indentation");
    TestEditor::ResetStream(editor, "   ", 3, 3);
    Toggle(frame);
    Require(TestEditor::Text(editor) == "   //", "single blank line receives prefix without trailing pad");
    Range(editor, 3, 3);
    std::puts("PASS: common indentation, mixed/comment-only/blank lines, reverse selections, excluded endpoint, caret "
              "and one-step Undo/Redo");
}
class LineCommentsApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        settings_->values.warnLineEndings = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "native line-comment view is presented before menu and keyboard actions");
                auto* editor = frame->Editor();
                wxString configured;
                const bool spaced = !wxGetEnv("WXNOTEPAD_COMMENT_SPACED", &configured) || configured == "1";
                Choose(frame, "C/C++");
                editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("  call();\r\nnext();"));
                editor->Send(Message::GotoPos, 4);
                Toggle(frame);
                Require(TestEditor::Text(editor) == (spaced ? "  // call();\r\nnext();" : "  //call();\r\nnext();"),
                        "current C++ line uses configured original prefix spacing");
                std::puts("PASS: native Toggle Line Comment menu uses original C++ prefix and default spacing");
                if (spaced) {
                    BlankLineComments(frame);
                    Selections(frame);
                }
                ProtectedMarkers(editor);
                Protection(frame);
                for (const auto* language : {"C/C++", "Python", "JSON"}) {
                    Choose(frame, language);
                    TestEditor::ResetStream(editor, "  value\nnext", 4, 4);
                    NativeKey(editor, false);
                    const std::string expected = std::string(language) == "Python"
                                                     ? (spaced ? "  # value\nnext" : "  #value\nnext")
                                                     : (spaced ? "  // value\nnext" : "  //value\nnext");
                    const auto actual = TestEditor::Text(editor);
                    if (actual != expected)
                        std::println(stderr, "Ctrl+/ language={} status={} expected=<{}> actual=<{}> focusEditor={:d}",
                                     language, StatusMetadata(frame).utf8_str().data(), expected.c_str(),
                                     actual.c_str(), wxWindow::FindFocus() == editor);
                    Require(actual == expected, "actual Ctrl+/ uses scheme prefix and settings spacing");
                    NativeKey(editor, true);
                    Require(TestEditor::Text(editor) == "  value\nnext",
                            "actual Ctrl+Divide toggles same shared command");
                    NativeKey(editor, false, true);
                    NativeKey(editor, true, false, true);
                    Require(TestEditor::Text(editor) == "  value\nnext",
                            "Shift or Alt added to shortcut does not toggle comments");
                }
                std::puts("PASS: actual native Ctrl+/, Ctrl+Divide and exact modifiers for C/C++, Python and JSON");
                if (spaced) SavedBytes(frame);
                NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Settings", "Save Settings Now"));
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
wxIMPLEMENT_APP(LineCommentsApp);
