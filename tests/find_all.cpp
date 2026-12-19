#include "syntax_menu_helpers.h"
#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include "app/window_request.h"
#include "editor/editor_control.h"
#include "search/search_session.h"
#include "document/document_session.h"
#include "native_search_helpers.h"
#include "native_paint_helpers.h"
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/filename.h>
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <print>
#include <chrono>
#include <stdexcept>
#include <utility>

namespace {
using Scintilla::Message;
using namespace NativeSearch;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void Load(EditorControl* editor, const std::string& bytes) {
    using enum Scintilla::Message;
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(bytes.c_str()));
    editor->Send(MarkerDeleteAll, 0);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    NativePaint::Complete(editor);
}
void SlicedFindAll(EditorControl* editor, wxTextCtrl* query, const wxButton* action, const wxStaticText* result) {
    // The first search slice covers at most its initial 1 MiB
    // window plus a line. Short lines keep the trailing matches
    // outside that window without relying on elapsed search time.
    std::string slicedText;
    constexpr size_t ShortLineBytes = 64;
    const std::string shortLine = std::string(ShortLineBytes - 1, 'x') + '\n';
    constexpr size_t PrefixLines = size_t{48} * 1024;
    for (size_t line = 0; line < PrefixLines; ++line)
        slicedText += shortLine;
    slicedText += "cat cat cat\n";
    Load(editor, slicedText);
    query->SetValue("cat");
#ifdef __WXMSW__
    const auto handle = static_cast<HWND>(action->GetHandle());
    SendMessageW(static_cast<HWND>(query->GetParent()->GetHandle()), WM_COMMAND,
                 MAKEWPARAM(GetDlgCtrlID(handle), BN_CLICKED), reinterpret_cast<LPARAM>(handle));
#elif defined(__WXGTK__)
    gtk_button_clicked(GTK_BUTTON(action->GetHandle()));
#endif
    Require(result->GetLabel() == "0 matches", "Find All initially reports the unfinished search count");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (result->GetLabel() != "3 matches" && std::chrono::steady_clock::now() < deadline) {
        wxYield();
        if (result->GetLabel() != "3 matches") wxMilliSleep(1);
    }
    Require(editor->Send(Message::IndicatorValueAt, 8, static_cast<intptr_t>(slicedText.rfind("cat"))),
            "sliced Find All reaches the last match");
    Require(result->GetLabel() == "3 matches", "Find All refreshes its count after later search slices");
    Require(Text(editor) == slicedText && !editor->Send(Message::GetModify) && !editor->Send(Message::CanUndo),
            "sliced Find All preserves bytes and history");
    std::puts("PASS: native Find All refreshes the initial partial count after asynchronous search");
    constexpr size_t firstSlice = 1024 * 1024;
    const auto start = firstSlice - ShortLineBytes * 2;
    const auto end = firstSlice + ShortLineBytes * 4;
    slicedText.replace(start, 5, "BEGIN");
    slicedText.replace(end, 3, "END");
    Load(editor, slicedText);
    auto* dialog = query->GetParent();
    Toggle(wxDynamicCast(wxWindow::FindWindowByName("Regular expression", dialog), wxCheckBox), true);
    query->SetValue(R"(BEGIN[\s\S]*END)");
    Click(dialog, action->GetId());
    NativePaint::Complete(editor);
    Require(result->GetLabel() == "1 match" && editor->Send(Message::IndicatorValueAt, 8, start) &&
                editor->Send(Message::IndicatorValueAt, 8, end + 2),
            "a multiline Boost pattern can span the first search slice with dot-all off");

    constexpr auto boundary = firstSlice + ShortLineBytes;
    constexpr auto crossing = boundary - 4;
    slicedText.replace(crossing, 6, "AB\r\nCD");
    slicedText.replace(end, 6, "AB\r\nCD");
    Load(editor, slicedText);
    SearchSession search(*editor);
    search.Configure({"", "", {}, true, true});
    editor->Send(Message::SetSel, end, end + 6);
    Require(search.SaveSelectionAsFindText(false), "capture the literal multiline selection");
    search.FindAll();
    const auto timeout = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (editor->Occurrences().Pending() && std::chrono::steady_clock::now() < timeout) {
        wxYield();
        wxMilliSleep(1);
    }
    Require(!editor->Occurrences().Pending() && search.MatchCount() == 2 &&
                editor->Send(Message::IndicatorValueAt, 8, crossing) &&
                editor->Send(Message::IndicatorValueAt, 8, boundary + 1) &&
                editor->Send(Message::IndicatorValueAt, 8, end),
            "a literal multiline selection crossing a slice is marked exactly once");
    const auto line = editor->Send(Message::LineFromPosition, crossing);
    Require((editor->Send(Message::MarkerGet, line) & 1) && (editor->Send(Message::MarkerGet, line + 1) & 1),
            "literal newlines bookmark the same lines as transformed escapes");

    // Each Kelvin sign folds to one ASCII k. The matched prefix extends
    // farther back from the slice boundary than the entire query length.
    constexpr intptr_t foldedStart = boundary - 8;
    slicedText.replace(foldedStart, 10, "\u212a\u212a\r\nCD");
    slicedText.replace(end, 6, "kk\r\nCD");
    Load(editor, slicedText);
    search.Configure({"kk\r\nCD", "", {}, true, true});
    for (const bool select : {false, true}) {
        search.FindAll(select);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (editor->Occurrences().Pending() && std::chrono::steady_clock::now() < deadline) {
            wxYield();
            wxMilliSleep(1);
        }
        Require(!editor->Occurrences().Pending() && search.MatchCount() == 2,
                "folded multiline matches across a search slice count once each");
        if (select)
            Require(editor->Send(Message::GetSelections) == 2 &&
                        editor->Send(Message::GetSelectionNAnchor, 0) == foldedStart &&
                        editor->Send(Message::GetSelectionNCaret, 0) == boundary + 2,
                    "Select All keeps the full folded range across slices");
        else
            Require(editor->Send(Message::IndicatorValueAt, 8, foldedStart) &&
                        editor->Send(Message::IndicatorValueAt, 8, boundary + 1),
                    "Find All highlights the full folded range across slices");
    }
}
void DenseSelectAll(EditorControl* editor) {
    using enum Scintilla::Message;
    using Clock = std::chrono::steady_clock;
    constexpr intptr_t matches = 12000;
    constexpr intptr_t matchesPerLine = 60;
    std::string input;
    for (intptr_t i = 0; i < matches; ++i)
        input += ((i + 1) % matchesPerLine == 0) ? "a\n" : "a";
    Load(editor, input);
    editor->Send(SetRectangularSelectionAnchor, 1);
    editor->Send(SetRectangularSelectionCaret, matchesPerLine + 3);
    const auto begin = Clock::now();
    editor->Occurrences().FindAll("a", Scintilla::FindOption::MatchCase, false, false, true);
    while (editor->Occurrences().Pending() && Clock::now() - begin < std::chrono::seconds(5)) {
        wxYield();
        wxMilliSleep(1);
    }
    std::println(stderr, "{} matches selected in {} ms", matches,
                 std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - begin).count());
    Require(!editor->Occurrences().Pending() && editor->Occurrences().MatchCount() == matches &&
                editor->Send(GetSelections) == matches && editor->Send(GetMainSelection) == matches - 1 &&
                !editor->Send(SelectionIsRectangle),
            "dense Select All keeps each match and replaces the rectangle");
    for (intptr_t i = 0; i < matches; ++i) {
        const auto offset = i + i / matchesPerLine;
        Require(editor->Send(GetSelectionNAnchor, i) == offset && editor->Send(GetSelectionNCaret, i) == offset + 1,
                "adjacent matches remain separate and ordered across batches");
    }
    Require(Text(editor) == input && !editor->Send(GetModify) && !editor->Send(CanUndo),
            "selecting many matches leaves text and history alone");
    editor->Send(ClearSelections);
}
class FindAllApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        frame->Show();
        CallAfter([this, frame] {
            try {
                auto* editor = frame->Editor();
                editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("one one\none"));
                editor->Send(Message::EmptyUndoBuffer);
                editor->Send(Message::SetSavePoint);
                editor->Send(Message::SetSel, 4, 7);
                NativePaint::Complete(editor);
                Command(frame, wxID_FIND);
                auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame), wxTextCtrl);
                const auto* action = wxDynamicCast(wxWindow::FindWindowByName("Find All", frame), wxButton);
                Require(query && action, "native Find exposes Find All");
                query->SetValue("one");
                Click(query->GetParent(), action->GetId());
                NativePaint::Complete(editor);
                const auto* result = wxDynamicCast(wxWindow::FindWindowByName("Find All result", frame), wxStaticText);
                Require(result && result->GetLabel() == "3 matches", "Find All reports whole-document count");
                Require(editor->Send(Message::IndicatorValueAt, 8, 0) &&
                            editor->Send(Message::IndicatorValueAt, 8, 4) &&
                            editor->Send(Message::IndicatorValueAt, 8, 8),
                        "Find All marks every occurrence");
                Selection(editor, 4, 7, "Find All preserves selection");
                const auto overtype = editor->Send(Message::GetOvertype);
                for (const bool direct : {false, true}) {
                    if (direct)
                        editor->Send(Message::SetOvertype, overtype);
                    else
                        editor->Send(Message::EditToggleOvertype);
                    NativePaint::Complete(editor);
                    Require(editor->Send(Message::GetOvertype) == (direct ? overtype : !overtype) &&
                                result->GetLabel() == "3 matches" && editor->Occurrences().FindAllCount() == 3,
                            "changing insertion mode preserves explicit Find All results");
                }
                Require(Text(editor) == "one one\none" && !editor->Send(Message::GetModify) &&
                            !editor->Send(Message::CanUndo),
                        "Find All preserves bytes and history");
                std::puts("PASS: native Find All whole-document count, indicators, selection and history");
                auto* bookmark = wxDynamicCast(wxWindow::FindWindowByName("Bookmark matched line", frame), wxCheckBox);
                auto* regex = wxDynamicCast(wxWindow::FindWindowByName("Regular expression", frame), wxCheckBox);
                Require(bookmark && regex && !bookmark->GetValue(), "bookmark option defaults off");
                const auto marked = [&](intptr_t pos) { return editor->Send(Message::IndicatorValueAt, 8, pos); };
                const auto run = [&] {
                    NativePaint::Complete(editor);
                    Click(query->GetParent(), action->GetId());
                    NativePaint::Complete(editor);
                };
                const auto load = [&](const std::string& bytes) { Load(editor, bytes); };
                Toggle(bookmark, true);
                run();
                Require((editor->Send(Message::MarkerGet, 0) & 1) && (editor->Send(Message::MarkerGet, 1) & 1),
                        "Find All bookmarks each matched line");
                const auto saveFind = frame->GetMenuBar()->FindMenuItem("Search", "Save Find Text");
                Command(frame, saveFind);
                NativePaint::Complete(editor);
                Require(result->GetLabel() == "3 matches" && marked(0), "saving the same query retains its matches");
                query->SetValue("on");
                run();
                query->SetValue("draft");
                Command(frame, saveFind);
                NativePaint::Complete(editor);
                Require(query->GetValue() == "draft" && result->GetLabel().empty() && !marked(0) &&
                            (editor->Send(Message::MarkerGet, 0) & 1),
                        "saving a different selection clears stale matches but retains the draft and bookmarks");
                query->SetValue("one");
                run();
                Toggle(regex, true);
                query->SetValue("[");
                Require(marked(0) && result->GetLabel() == "3 matches", "draft edits keep the submitted results");
                Click(query->GetParent(), wxID_FORWARD);
                NativePaint::Complete(editor);
                Require(!marked(0) && result->GetLabel().empty() && (editor->Send(Message::MarkerGet, 0) & 1),
                        "a failed Find Next clears the old query's count and marks but keeps bookmarks");
                Toggle(regex, false);
                query->SetValue("one");
                run();
                query->SetValue("one ");
                Require(marked(0) && result->GetLabel() == "3 matches",
                        "editing the query retains submitted Find All state until a dialog action");
                editor->Send(Message::GotoPos, 0);
                Click(query->GetParent(), wxID_FORWARD);
                NativePaint::Complete(editor);
                Require(
                    marked(0) && !marked(4) && result->GetLabel().empty() && (editor->Send(Message::MarkerGet, 0) & 1),
                    "changed-query FindNext replaces Find All with automatic selection marks and retains bookmarks");
                Toggle(bookmark, false);
                query->SetValue("one");
                run();
                Require(editor->Send(Message::MarkerNext, 0, 1) == 0,
                        "Find All without bookmarks retains markers after automatic selection takes channel ownership");
                editor->Send(Message::InsertText, 0, reinterpret_cast<intptr_t>("!"));
                NativePaint::Complete(editor);
                Require(result->GetLabel().empty() && !marked(1), "edits invalidate count and occurrence marks");
                editor->Send(Message::Undo);
                NativePaint::Complete(editor);
                run();
                Require(editor->Send(Message::CanRedo), "marking preserves pending redo");
                editor->Send(Message::Redo);
                Require(Text(editor) == "!one one\none", "marking retains original redo edit");
                std::puts("PASS: bookmark default, enable/disable, query/edit invalidation and redo");

                load("\U00010400 \U00010428");
                query->SetValue(wxString::FromUTF8("\U00010400"));
                run();
                Require(result->GetLabel() == "2 matches" && marked(0) && marked(5),
                        "Find All folds supplementary Deseret letters");

                load("one one\none");
                Toggle(regex, true);
                Toggle(bookmark, true);
                query->SetValue("(?=one)");
                run();
                Require(result->GetLabel() == "3 matches" && !marked(0) &&
                            editor->Send(Message::MarkerNext, 0, 1) == -1,
                        "zero-width matches count without marks or bookmarks");
                query->SetValue("^");
                run();
                Require(result->GetLabel() == "1 match" && !marked(0), "original caret anchor line-count rule");
                query->SetValue("$");
                run();
                Require(result->GetLabel() == "2 matches" && !marked(3), "original dollar anchor line-count rule");
                query->SetValue("(");
                run();
                editor->Send(Message::ZoomIn);
                NativePaint::Complete(editor);
                Require(result->GetLabel() == "Invalid regular expression" && !marked(0),
                        "invalid patterns clear markings and retain error feedback across editor UI updates");
                WindowRequest request;
                request.search = StartupSearch{"one"};
                Require(frame->ReceiveWindowRequest(request) == OpenStatus::Opened, "receive a search without a file");
                NativePaint::Complete(editor);
                Require(result->GetLabel().empty() && query->GetValue() == "(",
                        "a forwarded search clears the old regex error without changing the open draft");
                run();
                Require(result->GetLabel() == "Invalid regular expression", "the draft can be resubmitted");
                editor->Send(Message::InsertText, 0, reinterpret_cast<intptr_t>("!"));
                NativePaint::Complete(editor);
                Require(result->GetLabel().empty(), "document edits clear stale invalid-pattern feedback");
                editor->Send(Message::Undo);
                NativePaint::Complete(editor);
                query->SetValue("absent");
                run();
                Require(result->GetLabel() == "0 matches", "no matches reports zero");
                std::puts("PASS: original empty-match and anchor counts, invalid regex and no matches");

                load("abc");
                Toggle(bookmark, false);
                query->SetValue("a|(?=b)|c");
                run();
                Require(result->GetLabel() == "3 matches" && marked(0) && !marked(1) && marked(2),
                        "zero-width matches do not shift the next nonempty highlight");
                load("a\nb");
                Toggle(bookmark, true);
                query->SetValue("a\\n|b");
                run();
                Require(result->GetLabel() == "2 matches" && marked(2) && (editor->Send(Message::MarkerGet, 0) & 1) &&
                            (editor->Send(Message::MarkerGet, 1) & 1),
                        "adjacent matches on different lines each bookmark their own starting line");

                load("a\nb\na\nb");
                query->SetValue("a\\nb");
                run();
                Require(result->GetLabel() == "2 matches" && marked(0) && marked(4) &&
                            (editor->Send(Message::MarkerGet, 0) & 1) && !(editor->Send(Message::MarkerGet, 1) & 1) &&
                            (editor->Send(Message::MarkerGet, 2) & 1),
                        "multiline regex marks whole matches and bookmarks original start-line scope");
                load("中文 中文");
                Toggle(regex, false);
                query->SetValue(wxString::FromUTF8("文"));
                run();
                Require(result->GetLabel() == "2 matches" && marked(3) && marked(10) && !marked(0),
                        "Unicode matches retain UTF-8 indicator boundaries");
                Require(Text(editor) == "中文 中文" && !editor->Send(Message::GetModify) &&
                            !editor->Send(Message::CanUndo),
                        "matching preserves Unicode bytes and clean history");
                std::puts("PASS: multiline regex bookmark scope and Unicode byte boundaries");

                SlicedFindAll(editor, query, action, result);
                DenseSelectAll(editor);

                load("void f() {\n  needle();\n}\n");
                TestSyntax::SelectScheme(frame, "C/C++", Command);
                editor->Send(Message::Colourise, 0, -1);
                editor->Send(Message::FoldAll,
                             static_cast<uintptr_t>(std::to_underlying(Scintilla::FoldAction::Contract)));
                Require(!editor->Send(Message::GetLineVisible, 1), "folded fixture hides matched line");
                query->SetValue("needle");
                run();
                Require(result->GetLabel() == "1 match" && marked(13) && !editor->Send(Message::GetLineVisible, 1),
                        "Find All marks folded content without opening folds");
                const auto path = wxFileName::CreateTempFileName("wxnotepad-find-all-");
                DocumentSession document(*editor);
                Require(document.SaveAs(path).status == SaveStatus::Saved, "marked document saves");
#ifdef __WXMSW__
                std::ifstream saved(std::filesystem::path(path.ToStdWstring()), std::ios::binary);
#else
                std::ifstream saved(path.ToStdString(wxConvUTF8), std::ios::binary);
#endif
                const std::string disk{std::istreambuf_iterator<char>(saved), std::istreambuf_iterator<char>()};
                saved.close();
                wxRemoveFile(path);
                Require(disk == "void f() {\n  needle();\n}\n", "Find All preserves independently read disk bytes");
                document.New();
                NativePaint::Complete(editor);
                Require(result->GetLabel().empty() && editor->Send(Message::MarkerNext, 0, 1) == -1 && !marked(0),
                        "document replacement clears count, marks and bookmarks");
                Toggle(regex, true);
                query->SetValue("(");
                run();
                Require(result->GetLabel() == "Invalid regular expression",
                        "Find All validates a regex even when the document is empty");
                query->SetValue(R"(\A\z)");
                run();
                Require(result->GetLabel() == "1 match", "Find All counts an empty-document assertion once");
                query->SetValue("$");
                run();
                Require(result->GetLabel() == "1 match", "original dollar anchor counts an empty document");
                document.New();
                NativePaint::Complete(editor);
                Require(result->GetLabel().empty(), "replacing an already empty document invalidates its count");
                query->SetValue("");
                Require(!action->IsEnabled(), "Find All disables on an empty query");
                std::puts("PASS: folded content, disk bytes, replacement invalidation and empty query");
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
wxIMPLEMENT_APP(FindAllApp);
