#include "syntax_menu_helpers.h"
#include "diagnostics/print.h"
#include "document/document_session.h"
#include "editor/editor_control.h"
#include "app/editor_frame.h"
#include "file_helpers.h"
#include "native_key_helpers.h"
#include "native_paint_helpers.h"
#include "native_scroll_helpers.h"
#include "native_search_helpers.h"
#include <string_view>
#include <wx/wx.h>
#include <wx/filename.h>
#include <wx/file.h>
#include <cstdio>
#include <print>
#include <utility>
#include <stdexcept>

namespace {
using Scintilla::Message;
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void Write(const wxString& path, std::string_view bytes) {
    wxFile file(path, wxFile::write);
    Require(file.IsOpened() && file.Write(bytes.data(), bytes.size()) == bytes.size() && file.Close(),
            "fixture write must succeed");
}
std::string Text(EditorControl& editor) {
    std::string bytes(static_cast<size_t>(editor.Send(Message::GetLength)) + 1, '\0');
    editor.Send(Message::GetText, bytes.size(), reinterpret_cast<intptr_t>(bytes.data()));
    bytes.pop_back();
    return bytes;
}
void ReopenDisplacement(DocumentSession& document, EditorControl* editor, const wxString& path,
                        const std::string& bytes) {
    using enum Scintilla::Message;
    using enum OpenStatus;
    std::string wider;
    for (int line = 0; line < 100; ++line)
        wider += std::string(2000, 'y') + "\n";
    Write(path, wider);
    Require(document.Load(DocumentLoad::Open{path}).status == Opened && editor->Send(GetCurrentPos) == 60040 &&
                editor->Send(GetAnchor) == 60040,
            "large line displacement must use the original saved line/column jump, clearing selection");
    const auto caretY = editor->Send(PointYFromPosition, 0, 60040);
    Require(caretY >= 0 && caretY < editor->GetClientSize().y,
            "the fallback jump must keep the restored caret visible");
    Write(path, "short");
    Require(document.Load(DocumentLoad::Open{path}).status == Opened && editor->Send(GetCurrentPos) == 5 &&
                editor->Send(GetAnchor) == 5 && !editor->Send(CanUndo) && !editor->Send(CanRedo) &&
                !editor->Send(GetModify),
            "a deleted saved line jumps to EOF and successful load clears history at its save point");
    std::puts("PASS: changed disk content uses original fallback and EOF clipping");
    Write(path, bytes);
    Require(document.Load(DocumentLoad::Open{path}).status == Opened, "the displacement boundary fixture must load");
    editor->Send(SetSel, 6020, 6040);
    std::string fewerLines = bytes;
    for (size_t index = 0; index < 4; ++index)
        fewerLines[index * 201 + 200] = 'x';
    Write(path, fewerLines);
    Require(document.Load(DocumentLoad::Open{path}).status == Opened && editor->Send(GetAnchor) == 6020 &&
                editor->Send(GetCurrentPos) == 6040,
            "a displacement of exactly five in the original mixed line bases retains byte positions");
    Write(path, bytes);
    Require(document.Load(DocumentLoad::Open{path}).status == Opened, "the five-line fixture must reload");
    editor->Send(SetSel, 6020, 6040);
    fewerLines[4 * 201 + 200] = 'x';
    Write(path, fewerLines);
    Require(document.Load(DocumentLoad::Open{path}).status == Opened && editor->Send(GetAnchor) == 7045 &&
                editor->Send(GetCurrentPos) == 7045,
            "removing five preceding newlines crosses the original fallback threshold");
    Write(path, "abcdefghij");
    Require(document.Load(DocumentLoad::Open{path}).status == Opened, "the short single-line fixture must load");
    editor->Send(SetSel, 2, 9);
    Write(path, "tiny");
    Require(document.Load(DocumentLoad::Open{path}).status == Opened && editor->Send(GetAnchor) == 2 &&
                editor->Send(GetCurrentPos) == 4,
            "small line displacement lets the core clip each selection endpoint independently");
    std::puts("PASS: exact displacement boundary and raw endpoint clipping");
}

void ReopenDecisions(DocumentSession& document, EditorControl* editor, const wxString& path) {
    editor->Send(Message::InsertText, 0, reinterpret_cast<intptr_t>("dirty "));
    editor->Send(Message::SetSel, 2, 7);
    Write(path, "external\n");
    const auto revision = editor->DocumentRevision();
    Require(document.Load(DocumentLoad::Open{path, {}, [] { return false; }}).status == OpenStatus::Cancelled &&
                Text(*editor) == "dirty tiny" && editor->DocumentRevision() == revision &&
                editor->Send(Message::GetModify) && editor->Send(Message::CanUndo) &&
                editor->Send(Message::GetAnchor) == 2 && editor->Send(Message::GetCurrentPos) == 7 &&
                document.Language() == SyntaxLanguage::Python,
            "Cancel retains edited bytes, view, scheme and undo history");
    Require(document.Load(DocumentLoad::Open{std::nullopt}).status == OpenStatus::Cancelled &&
                document.Load(DocumentLoad::Open{path + ".missing"}).status == OpenStatus::Failed &&
                editor->DocumentRevision() == revision && editor->Send(Message::GetModify),
            "a cancelled chooser or failed load retains the existing document");
    Write(path, std::string(1, '\x{ff}'));
    Require(document.Load(DocumentLoad::Open{path, FileEncoding::Utf8}).status == OpenStatus::Failed &&
                Text(*editor) == "dirty tiny" && editor->Send(Message::CanUndo),
            "failed decoding retains edited bytes and history");
    Write(path, "external\n");
    Require(document.Load(DocumentLoad::Open{path}).status == OpenStatus::Opened && Text(*editor) == "external\n" &&
                !editor->Send(Message::GetModify) && !editor->Send(Message::CanUndo),
            "Discard reloads disk bytes and clears the previous edit history");
    editor->Send(Message::InsertText, 0, reinterpret_cast<intptr_t>("saved "));
    editor->Send(Message::SetSel, 2, 7);
    Write(path, "external replacement\n");
    Require(
        document.Load(DocumentLoad::Open{path, {}, [&document] { return document.Save().status == SaveStatus::Saved; }})
                    .status == OpenStatus::Opened &&
            Text(*editor) == "saved external\n" && editor->Send(Message::GetAnchor) == 2 &&
            editor->Send(Message::GetCurrentPos) == 7 && !editor->Send(Message::GetModify) &&
            !editor->Send(Message::CanUndo),
        "Save reloads the newly saved bytes rather than the stale pre-prompt read");
    wxFile saved(path, wxFile::read);
    std::string disk(static_cast<size_t>(saved.Length()), '\0');
    Require(saved.Read(disk.data(), disk.size()) == disk.size() && saved.Close() && disk == "saved external\n",
            "the independently read disk bytes must contain the Save decision's edited content");
    std::puts("PASS: cancelled/failed reopen, Discard and Save retain original transaction semantics");
}

void ReopenWrappedView(EditorFrame* frame, const wxString& path) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Write(path, "def example():\n    a = 1\n    b = 2\n    return a + b\n" + Text(*editor));
    Require(frame->Open(path).status == OpenStatus::Opened, "the fold fixture must open");
    const int wrap = frame->GetMenuBar()->FindMenuItem("View", "Word Wrap");
    Require(wrap != wxNOT_FOUND, "the reopen fixture requires the Word Wrap command");
    NativeSearch::Command(frame, wrap);
    editor->Send(Colourise, 0, -1);
    editor->Send(FoldLine, 0, std::to_underlying(Scintilla::FoldAction::Contract));
    NativePaint::Complete(editor);
    Require(!editor->Send(GetLineVisible, 1), "the preceding function must be folded");
    constexpr intptr_t topLine = 20;
    Require(editor->Send(WrapCount, topLine) > 1, "the saved top line must wrap");
    editor->Send(SetSel, 7, 2);
    const auto top = editor->Send(VisibleFromDocLine, topLine) + 1;
    editor->Send(SetFirstVisibleLine, top);
    NativePaint::Complete(editor);
    Require(editor->Send(GetFirstVisibleLine) == top && editor->Send(DocLineFromVisible, top) == topLine,
            "the viewport starts on the second row of the saved line");
    Require(frame->Open(path).status == OpenStatus::Opened, "the wrapped document must reopen");
    NativePaint::Complete(editor);
    const auto restored = editor->Send(GetFirstVisibleLine);
    Require(editor->Send(DocLineFromVisible, restored) == topLine &&
                restored == editor->Send(VisibleFromDocLine, topLine) + 1 && editor->Send(GetAnchor) == 7 &&
                editor->Send(GetCurrentPos) == 2 && !editor->Send(GetModify) && !editor->Send(CanUndo),
            "reopening must preserve the wrapped row and offscreen reversed selection after layout");
    NativeSearch::Command(frame, wrap);
    NativePaint::Complete(editor);
    editor->Send(FoldLine, 0, std::to_underlying(Scintilla::FoldAction::Contract));
    editor->Send(SetFirstVisibleLine, editor->Send(VisibleFromDocLine, topLine));
    Require(!editor->Send(GetLineVisible, 1) && editor->Send(GetFirstVisibleLine) < topLine,
            "folding shifts the unwrapped line up");
    Require(frame->Open(path).status == OpenStatus::Opened, "the unwrapped document must reopen");
    NativePaint::Complete(editor);
    Require(editor->Send(DocLineFromVisible, editor->Send(GetFirstVisibleLine)) == topLine,
            "reopening must preserve the top document line when earlier folds expand");
}

class ReopenApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        auto* editor = frame->Editor();
        frame->ShowWithoutActivating();
        NativeKeys::AfterPresentation(frame, [this, frame, editor](bool presented) {
            const wxString path = wxFileName::CreateTempFileName(
                                      TestFiles::Filename(TestFiles::TemporaryDirectory() / "wxnotepad-reopen-")) +
                                  ".cpp";
            try {
                using enum Scintilla::Message;
                Require(presented, "the native reopen view is presented before viewport scenarios");
                std::string bytes;
                for (int line = 0; line < 100; ++line)
                    bytes += std::string(200, 'x') + "\n";
                Write(path, bytes);
                DocumentSession document(*editor);
                Require(document.Load(DocumentLoad::Open{path}).status == OpenStatus::Opened,
                        "initial Open must succeed");
                document.SelectLanguage(SyntaxLanguage::Python);
                Require(NativeScroll::WaitForHorizontalRange(editor, true, 120),
                        "the initial long document supports the saved horizontal viewport");
                editor->Send(SetSel, 6020, 6040);
                editor->Send(SetFirstVisibleLine, 25);
                editor->Send(SetXOffset, 120);
                Require(document.Load(DocumentLoad::Open{path}).status == OpenStatus::Opened &&
                            document.Language() == SyntaxLanguage::Python &&
                            document.LanguageOverride() == SyntaxLanguage::Python && editor->Send(GetAnchor) == 6020 &&
                            editor->Send(GetCurrentPos) == 6040 && editor->Send(GetFirstVisibleLine) == 25 &&
                            editor->Send(GetXOffset) == 120,
                        "reopening the current path must preserve the effective scheme, selection and view");
                std::puts("PASS: same-path reopen preserves the manual scheme, selection and viewport");
                ReopenDisplacement(document, editor, path, bytes);

                ReopenDecisions(document, editor, path);

#ifdef __WXMSW__
                Require(document.Load(DocumentLoad::Open{path.Upper()}).status == OpenStatus::Opened &&
                            document.Language() == SyntaxLanguage::Python && editor->Send(GetAnchor) == 2 &&
                            editor->Send(GetCurrentPos) == 7,
                        "Windows ordinal case-equivalent path spelling must retain the current view and scheme");
#endif
                document.SelectLanguage(std::nullopt);
                Require(document.Load(DocumentLoad::Open{path}).status == OpenStatus::Opened &&
                            document.Language() == SyntaxLanguage::Cpp && !document.LanguageOverride() &&
                            editor->Send(GetAnchor) == 2 && editor->Send(GetCurrentPos) == 7,
                        "automatic language choice remains automatic on same-path reopen");
                wxFileName alternate(path);
                const wxString dotted =
                    alternate.GetPath() + wxFILE_SEP_PATH + "." + wxFILE_SEP_PATH + alternate.GetFullName();
                document.SelectLanguage(SyntaxLanguage::Python);
                Require(document.Load(DocumentLoad::Open{dotted}).status == OpenStatus::Opened &&
                            document.Language() == SyntaxLanguage::Cpp && !document.LanguageOverride() &&
                            document.Path() == path && editor->Send(GetCurrentPos) == 0 && editor->Send(GetAnchor) == 0,
                        "a distinct supplied path spelling uses ordinary Open, without a new alias identity rule");
                const wxString other = path.BeforeLast('.');
                Write(other, "different file\n");
                document.SelectLanguage(SyntaxLanguage::Python);
                Require(document.Load(DocumentLoad::Open{other}).status == OpenStatus::Opened &&
                            document.Language() == SyntaxLanguage::PlainText && !document.LanguageOverride() &&
                            Text(*editor) == "different file\n" && editor->Send(GetCurrentPos) == 0 &&
                            editor->Send(GetXOffset) == 0,
                        "opening a different file resets selection, scroll and automatic language classification");
                std::puts("PASS: native path recognition, automatic choice and different-file Open control");
                Require(frame->Open(path).status == OpenStatus::Opened, "the application Open must succeed");
                TestSyntax::SelectScheme(frame, "Python");
                Require(TestSyntax::SchemeSelected(frame, "Python"), "the manual language command must select Python");
                Require(frame->Open(path).status == OpenStatus::Opened && TestSyntax::SchemeSelected(frame, "Python"),
                        "the application reopen must retain the manual language choice");
                std::puts("PASS: application reopen keeps its language menu synchronized");
                Write(path, bytes);
                Require(frame->Open(path).status == OpenStatus::Opened, "frame viewport fixture must load");
                Require(NativeScroll::WaitForHorizontalRange(editor, true, 120),
                        "the frame long document supports the saved horizontal viewport");
                editor->Send(SetSel, 2, 7);
                editor->Send(SetFirstVisibleLine, 25);
                editor->Send(SetXOffset, 120);
                const auto reopened = frame->Open(path);
                Require(editor->GetScrollRange(wxHORIZONTAL) - editor->GetScrollThumb(wxHORIZONTAL) >= 120,
                        "reopen must restore a native range supporting the saved offset before the next paint");
                Require(reopened.status == OpenStatus::Opened && editor->Send(GetAnchor) == 2 &&
                            editor->Send(GetCurrentPos) == 7 && editor->Send(GetFirstVisibleLine) == 25 &&
                            editor->Send(GetXOffset) == 120 && TestSyntax::SchemeSelected(frame, "Python") &&
                            !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                            editor->Send(GetEOLMode) ==
                                static_cast<intptr_t>(std::to_underlying(Scintilla::EndOfLine::Lf)),
                        "frame reopen must preserve an offscreen selection and both viewport offsets");
                std::puts("PASS: frame reopen preserves offscreen caret, anchor, view and document state");
                Write(path, "# truncate-lines: nil\n" + bytes);
                Require(frame->Open(path).status == OpenStatus::Opened && editor->Send(GetWrapMode),
                        "a changed file variable must enable wrapping on reopen");
                const auto initialOffset = editor->Send(GetXOffset);
                NativePaint::Complete(editor);
                Require(initialOffset == 0 && editor->Send(GetXOffset) == 0 &&
                            editor->Send(DocLineFromVisible, editor->Send(GetFirstVisibleLine)) == 25,
                        "a wrapped reload must discard the old horizontal offset and retain the top document line");
                Write(path, bytes);
                Require(frame->Open(path).status == OpenStatus::Opened && !editor->Send(GetWrapMode),
                        "removing the wrap override restores the unwrapped view");
                ReopenWrappedView(frame, path);
                const std::string header = "# tab-width: 8; indent-tabs-mode: true\n";
                std::string tabbed = header;
                for (int index = 0; index < 100; ++index)
                    tabbed += "\t" + std::string(200, 'x') + "\n";
                Write(path, tabbed);
                Require(frame->Open(path).status == OpenStatus::Opened && editor->Send(GetTabWidth) == 8,
                        "frame must apply initial file tab settings");
                const auto tabCaret = static_cast<intptr_t>(header.size() + size_t{29} * 202 + 3);
                editor->Send(SetSel, tabCaret - 1, tabCaret);
                std::string changed = "# tab-width: 2; indent-tabs-mode: true\n";
                for (int index = 0; index < 100; ++index)
                    changed += "\t" + std::string(2000, 'y') + "\n";
                Write(path, changed);
                const auto expected = static_cast<intptr_t>(header.size() + size_t{29} * 2002 + 9);
                const auto changedResult = frame->Open(path);
                Require(changedResult.status == OpenStatus::Opened && editor->Send(GetTabWidth) == 2 &&
                            editor->Send(GetCurrentPos) == expected && editor->Send(GetAnchor) == expected &&
                            editor->Send(GetColumn, expected, 30) == 10,
                        "frame fallback must resolve the original saved column using the reloaded file tab width");
                std::puts("PASS: frame reopen uses new file tab width for the saved-column fallback");
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            }
            wxRemoveFile(path);
            wxRemoveFile(path.BeforeLast('.'));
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
wxIMPLEMENT_APP(ReopenApp);
