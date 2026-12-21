#include "diagnostics/print.h"
#include "app/localization.h"
#include "document/document_session.h"
#include "editor/editor_ids.h"
#include "native_search_helpers.h"
#include "native_paint_helpers.h"
#include "file_helpers.h"
#include <wx/filename.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace {
using Scintilla::Message;
constexpr long EnglishLanguageId = 1033;
constexpr long SimplifiedChineseLanguageId = 2052;
constexpr long TraditionalChineseLanguageId = 1028;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void Load(EditorControl* editor, const char* text, intptr_t anchor = 0, intptr_t caret = 0) {
    TestEditor::ResetStream(editor, text, anchor, caret);
    editor->Send(Message::MarkerDeleteAll, EditorMarker::Bookmark);
    NativePaint::Complete(editor);
}
void Selections(EditorControl* editor, std::initializer_list<std::pair<intptr_t, intptr_t>> ranges, intptr_t main) {
    Require(editor->Send(Message::GetSelections) == static_cast<intptr_t>(ranges.size()),
            "Select All creates exactly the original number of real selections");
    size_t index = 0;
    for (const auto& [anchor, caret] : ranges) {
        Require(editor->Send(Message::GetSelectionNAnchor, index) == anchor &&
                    editor->Send(Message::GetSelectionNCaret, index) == caret,
                "Select All retains exact UTF-8 anchors and carets in document order");
        ++index;
    }
    Require(editor->Send(Message::GetMainSelection) == main, "last original match is the main selection");
}
void NativeType(EditorControl* editor) {
#ifdef __WXMSW__
    BYTE previous[256];
    Require(GetKeyboardState(previous), "read owned native typing thread state");
    BYTE modified[256];
    std::copy(std::begin(previous), std::end(previous), std::begin(modified));
    for (const int modifier : {VK_CONTROL, VK_MENU, VK_SHIFT})
        modified[modifier] = 0;
    Require(SetKeyboardState(modified), "native typing uses released shortcut modifiers");
    const auto handle = static_cast<HWND>(editor->GetHandle());
    SendMessageW(handle, WM_KEYDOWN, 'X', 1);
    SendMessageW(handle, WM_CHAR, 'X', 1);
    SendMessageW(handle, WM_KEYUP, 'X', (LPARAM{KF_UP | KF_REPEAT} << 16) | 1);
    SetKeyboardState(previous);
#elif defined(__WXGTK__)
    auto* widget = editor->GetConnectWidget();
    auto* event = gdk_event_new(GDK_KEY_PRESS);
    event->key.window = static_cast<GdkWindow*>(g_object_ref(editor->GTKGetDrawingWindow()));
    event->key.send_event = TRUE;
    event->key.time = GDK_CURRENT_TIME;
    event->key.keyval = GDK_KEY_X;
    gdk_event_set_device(event, gdk_seat_get_keyboard(gdk_display_get_default_seat(gtk_widget_get_display(widget))));
    gtk_widget_event(widget, event);
    gdk_event_free(event);
#endif
    NativePaint::Complete(editor);
}
struct FindControls {
    EditorControl* editor;
    wxTextCtrl* query;
    const wxButton* selectAll;
    const wxStaticText* result;
    long language;
    wxString CountLabel(size_t count) const {
        return language == SimplifiedChineseLanguageId ? wxString::Format(wxString::FromUTF8("%zu 处匹配"), count)
               : language == TraditionalChineseLanguageId
                   ? wxString::Format(wxString::FromUTF8("%zu 個符合項目"), count)
               : count == 1 ? wxString("1 match")
                            : wxString::Format("%zu matches", count);
    }
    void Select(const wxString& text, size_t count) const {
        query->SetValue(text);
        NativeSearch::Click(query->GetParent(), selectAll->GetId());
        NativePaint::Complete(editor);
        Require(result->GetLabel() == CountLabel(count), "native Select All reports the original full match count");
    }
    wxCheckBox* Option(const char* name) const {
        auto* option = wxDynamicCast(wxWindow::FindWindowByName(name, query->GetParent()), wxCheckBox);
        Require(option, "native Find search option exists");
        return option;
    }
    void Toggle(const char* name, bool value) const { NativeSearch::Toggle(Option(name), value); }
};
void MatchOptions(const FindControls& find) {
    auto* editor = find.editor;
    Load(editor, "cat Cat cats cat");
    find.Select("cat", 4);
    Selections(editor, {{0, 3}, {4, 7}, {8, 11}, {13, 16}}, 3);
    find.Toggle("Match case", true);
    find.Select("cat", 3);
    Selections(editor, {{0, 3}, {8, 11}, {13, 16}}, 2);
    find.Toggle("Whole word", true);
    find.Select("cat", 2);
    Selections(editor, {{0, 3}, {13, 16}}, 1);
    find.Toggle("Match case", false);
    find.Select("cat", 3);
    Selections(editor, {{0, 3}, {4, 7}, {13, 16}}, 2);
    find.Toggle("Whole word", false);
    Load(editor, "cat cut coat cat");
    find.Toggle("Wildcard search", true);
    find.Select("c?t", 3);
    Selections(editor, {{0, 3}, {4, 7}, {13, 16}}, 2);
    find.Toggle("Regular expression", true);
    find.Select("c(a|u)t", 3);
    Selections(editor, {{0, 3}, {4, 7}, {13, 16}}, 2);
    find.Toggle("Regular expression", false);
    Load(editor, "猫😀 x 猫😀");
    find.Select(wxString::FromUTF8("猫😀"), 2);
    Selections(editor, {{0, 7}, {10, 17}}, 1);
    Load(editor, "\U00010400 \U00010428");
    find.Select(wxString::FromUTF8("\U00010428"), 2);
    Selections(editor, {{0, 4}, {5, 9}}, 1);
    find.Toggle("Match case", true);
    find.Select(wxString::FromUTF8("\U00010428"), 1);
    Selections(editor, {{5, 9}}, 0);
    find.Toggle("Match case", false);
    Load(editor, "cat dog cat dog");
    SearchSession search(*editor);
    search.Configure({"cat"});
    Require(search.FindAll(true).count == 2, "select matches before changing insertion mode");
    editor->FlushPendingUIUpdate();
    for (int i = 0; i < 2; ++i) {
        editor->Send(Message::EditToggleOvertype);
        editor->FlushPendingUIUpdate();
        Require(search.MatchCount() == 2, "changing insertion mode retains Select All results");
        Selections(editor, {{0, 3}, {8, 11}}, 1);
    }
    Require(search.FindAll(true).count == 2, "select both matches before the next UI update");
    editor->Send(Message::SetSel, 4, 7);
    editor->FlushPendingUIUpdate();
    Require(!search.MatchCount() && editor->Send(Message::IndicatorValueAt, EditorIndicator::Occurrence, 12),
            "a manual selection supersedes an unpainted Select All result");
    Require(search.FindAll(true).count == 2, "select the matches again");
    editor->Send(Message::DropSelectionN, 0);
    editor->FlushPendingUIUpdate();
    Require(!search.MatchCount() && editor->Send(Message::IndicatorValueAt, EditorIndicator::Occurrence, 0),
            "dropping another selection keeps the main range but restores automatic marking");
    Load(editor, "cat dog cat");
    for (const auto message : {Message::SetSelectionNCaret, Message::SetSelectionNAnchor, Message::SetSelectionNStart,
                               Message::SetSelectionNEnd, Message::SetSelectionNCaretVirtualSpace,
                               Message::SetSelectionNAnchorVirtualSpace}) {
        Require(search.FindAll(true).count == 2, "select two matches before editing an additional range");
        Selections(editor, {{0, 3}, {8, 11}}, 1);
        const auto revision = editor->SelectionRevision();
        editor->Send(Message::SetSelectionNCaret, 0, 3);
        Require(editor->SelectionRevision() == revision, "rewriting the same range preserves the selection revision");
        editor->Send(message, 0, 1);
        editor->FlushPendingUIUpdate();
        Require(editor->SelectionRevision() != revision && !search.MatchCount(),
                "editing an additional range supersedes the pending Select All count");
    }
    Require(search.FindAll(true).count == 2, "select a match at the end of the line");
    const auto revision = editor->SelectionRevision();
    editor->Send(Message::SetSelectionNCaretVirtualSpace, 1, 2);
    editor->FlushPendingUIUpdate();
    Require(editor->SelectionRevision() != revision && !search.MatchCount(),
            "moving the main caret into virtual space supersedes Select All");
    Load(editor, "cat dog cat", 4, 7);
    editor->Send(Message::SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Rectangle));
    search.Configure({"absent"});
    Require(!search.FindAll(true).count && editor->Send(Message::SelectionIsRectangle),
            "no hits leave the previous rectangular selection alone");
    search.Configure({"cat"});
    Require(search.FindAll(true).count == 2, "select matches outside the original rectangle");
    Selections(editor, {{0, 3}, {8, 11}}, 1);
    Require(!editor->Send(Message::SelectionIsRectangle) && editor->Send(Message::GetSelectionStart) == 8 &&
                editor->Send(Message::GetSelectionEnd) == 11,
            "the main match replaces the old rectangular selection bounds");
    Load(editor, "aaa");
    find.Select("a", 3);
    Selections(editor, {{0, 1}, {1, 2}, {2, 3}}, 2);
    std::puts("PASS: literal, case, whole word, wildcard, regex, Unicode and adjacent match ranges");
}
void EmptyMatches(const FindControls& find) {
    auto* editor = find.editor;
    Load(editor, "abc", 3, 1);
    find.Select("absent", 0);
    Selections(editor, {{3, 1}}, 0);
    find.Toggle("Regular expression", true);
    Load(editor, "one one\none", 7, 4);
    find.Select("(?=one)", 3);
    Selections(editor, {{7, 4}}, 0);
    editor->Send(Message::SetSel, 0, 3);
    NativePaint::Complete(editor);
    Require(editor->Send(Message::IndicatorValueAt, EditorIndicator::Occurrence, 8),
            "zero-width Select All leaves the next manual selection free to mark occurrences");
    Load(editor, "a\nb\n", 2, 3);
    find.Select("^", 2);
    Selections(editor, {{2, 3}}, 0);
    find.Select("$", 3);
    Selections(editor, {{2, 3}}, 0);
    Load(editor, "中", 3, 0);
    find.Select(R"((?=.)|\z)", 2);
    Selections(editor, {{3, 0}}, 0);
    find.Select(R"(.|\z)", 1);
    Selections(editor, {{0, 3}}, 0);
    Load(editor, "a b c Z", 6, 7);
    find.Select("a|(?=b)|c", 3);
    Selections(editor, {{0, 1}, {4, 5}}, 1);
    const auto options = editor->Occurrences().Options();
    editor->Occurrences().SetOptions(0);
    find.Select("a|c", 2);
    editor->Send(Message::SetSel, 7, 7);
    find.Select("a|c", 2);
    Selections(editor, {{0, 1}, {4, 5}}, 1);
    editor->Occurrences().SetOptions(options);
    find.Toggle("Regular expression", false);
    std::puts("PASS: empty matches, anchors and repeated Select All preserve the intended selection ranges");
}
void MarkingsAndMultiline(const FindControls& find) {
    auto* editor = find.editor;
    constexpr uintptr_t BookmarkMask = uintptr_t{1} << EditorMarker::Bookmark;
    Load(editor, "one one\none");
    find.Toggle("Bookmark matched line", true);
    find.Select("one", 3);
    Selections(editor, {{0, 3}, {4, 7}, {8, 11}}, 2);
    Require((editor->Send(Message::MarkerGet, 0) & BookmarkMask) &&
                (editor->Send(Message::MarkerGet, 1) & BookmarkMask) &&
                !editor->Send(Message::IndicatorValueAt, EditorIndicator::Occurrence, 0),
            "Select All creates bookmarks and selections instead of occurrence indicators");
    const auto* findAll = wxDynamicCast(wxWindow::FindWindowByName("Find All", find.query->GetParent()), wxButton);
    Require(findAll, "separate Find All remains available");
    NativeSearch::Click(find.query->GetParent(), findAll->GetId());
    NativePaint::Complete(editor);
    Selections(editor, {{0, 3}, {4, 7}, {8, 11}}, 2);
    Require(editor->Send(Message::IndicatorValueAt, EditorIndicator::Occurrence, 0) &&
                editor->Send(Message::IndicatorValueAt, EditorIndicator::Occurrence, 8),
            "Find All retains its indicator behavior and preserves real selections");
    find.Select("one", 3);
    Require(!editor->Send(Message::IndicatorValueAt, EditorIndicator::Occurrence, 0),
            "Select All takes ownership of shared occurrence state without painting indicators");
    Load(editor, "a\nb a\nb");
    find.Toggle("Transform backslashes", true);
    find.Select("a\\nb", 2);
    Selections(editor, {{0, 3}, {4, 7}}, 1);
    Require((editor->Send(Message::MarkerGet, 0) & BookmarkMask) &&
                (editor->Send(Message::MarkerGet, 1) & BookmarkMask) &&
                (editor->Send(Message::MarkerGet, 2) & BookmarkMask),
            "transformed multiline selections bookmark every spanned line");
    Load(editor, "a\nb a\nb");
    find.Toggle("Regular expression", true);
    find.Select("a\\nb", 2);
    Selections(editor, {{0, 3}, {4, 7}}, 1);
    Require((editor->Send(Message::MarkerGet, 0) & BookmarkMask) &&
                (editor->Send(Message::MarkerGet, 1) & BookmarkMask) &&
                !(editor->Send(Message::MarkerGet, 2) & BookmarkMask),
            "regex multiline selections retain original start-line bookmark scope");
    find.Toggle("Regular expression", false);
    find.Toggle("Bookmark matched line", false);
    Load(editor, "head\nneedle\ntail\n");
    const auto foldBase = static_cast<intptr_t>(Scintilla::FoldLevel::Base);
    editor->Send(Message::SetFoldLevel, 0, foldBase | static_cast<intptr_t>(Scintilla::FoldLevel::HeaderFlag));
    editor->Send(Message::SetFoldLevel, 1, foldBase + 1);
    editor->Send(Message::SetFoldLevel, 2, foldBase);
    editor->Send(Message::FoldLine, 0, static_cast<intptr_t>(Scintilla::FoldAction::Contract));
    Require(!editor->Send(Message::GetFoldExpanded, 0) && !editor->Send(Message::GetLineVisible, 1),
            "fixture has collapsed matched content");
    find.Select("needle", 1);
    Selections(editor, {{5, 11}}, 0);
    Require(!editor->Send(Message::GetFoldExpanded, 0) && !editor->Send(Message::GetLineVisible, 1),
            "Select All does not open folded matched content");
    editor->Send(Message::FoldLine, 0, static_cast<intptr_t>(Scintilla::FoldAction::Expand));
    std::puts("PASS: distinct Find All marks, bookmarks, multiline ranges and folded content");
}
void TypingAndHistory(EditorFrame* frame, const FindControls& find) {
    auto* editor = find.editor;
    for (const bool multiple : {false, true}) {
        Load(editor, "one one\none");
        editor->Send(Message::SetMultipleSelection, multiple);
        editor->Send(Message::SetAdditionalSelectionTyping, 1);
        editor->Send(Message::SetUndoSelectionHistory,
                     static_cast<uintptr_t>(std::to_underlying(Scintilla::UndoSelectionHistoryOption::Enabled)));
        find.Select("one", 3);
        Require((editor->Send(Message::GetMultipleSelection) != 0) == multiple,
                "Select All leaves the multiple-selection preference unchanged");
        NativeSearch::Click(find.query->GetParent(), wxID_CANCEL);
        NativeType(editor);
        Require(NativeSearch::Text(editor) == "X X\nX", "actual native typing edits every applicable selected match");
        editor->Send(Message::Undo);
        NativePaint::Complete(editor);
        Require(NativeSearch::Text(editor) == "one one\none" && !editor->Send(Message::GetModify),
                "one Undo restores all typed matches and the save point");
        Selections(editor, {{0, 3}, {4, 7}, {8, 11}}, 2);
        NativeSearch::Command(frame, wxID_FIND);
        find.Select("one", 3);
        Require(editor->Send(Message::CanRedo), "Select All preserves an existing redo action");
        editor->Send(Message::Redo);
        NativePaint::Complete(editor);
        Require(NativeSearch::Text(editor) == "X X\nX", "Redo restores the native edit across all matches");
        Selections(editor, {{1, 1}, {3, 3}, {5, 5}}, 2);
    }
    Load(editor, "one one\none");
    editor->Send(Message::SetMultipleSelection, 0);
    editor->Send(Message::SetAdditionalSelectionTyping, 0);
    find.Select("one", 3);
    NativeSearch::Click(find.query->GetParent(), wxID_CANCEL);
    NativeType(editor);
    Require(NativeSearch::Text(editor) == "one one\nX", "disabled additional-selection typing edits only main");
    editor->Send(Message::Undo);
    Require(NativeSearch::Text(editor) == "one one\none", "main-only typing retains its normal Undo behavior");
    Selections(editor, {{0, 3}, {4, 7}, {8, 11}}, 2);
    editor->Send(Message::SetAdditionalSelectionTyping, 1);
    NativeSearch::Command(frame, wxID_FIND);
    std::puts("PASS: unchanged multiselection preference, actual native typing and Undo/Redo selections");
}
void DocumentIdentity(const FindControls& find) {
    auto* editor = find.editor;
    TestFiles::TemporaryRoot cleanup;
    const auto nativePath = cleanup.Path() / "select-matches.txt";
    const auto path = TestFiles::Filename(nativePath);
    const std::string bytes("\x{ff}\x{fe}\x{2b}\x{73}\x{20}\0\x{2b}\x{73}", 8);
    {
        std::ofstream output(nativePath, std::ios::binary);
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        Require(output.good(), "write independent UTF-16LE fixture");
    }
    DocumentSession document(*editor);
    Require(document.Load(DocumentLoad::Open{path}).status == OpenStatus::Opened,
            "open independently encoded file before selecting matches");
    const auto current = document.CurrentEncoding();
    const auto source = document.DiskSourceEncoding();
    editor->Send(Message::InsertText, 0, reinterpret_cast<intptr_t>("!"));
    editor->Send(Message::Undo);
    NativePaint::Complete(editor);
    const auto revision = editor->DocumentRevision();
    find.Select(wxString::FromUTF8("猫"), 2);
    Selections(editor, {{0, 3}, {4, 7}}, 1);
    Require(NativeSearch::Text(editor) == "猫 猫" && document.Path() == path && document.CurrentEncoding() == current &&
                document.DiskSourceEncoding() == source && editor->DocumentRevision() == revision &&
                !document.IsModified() && !editor->Send(Message::GetModify) && !editor->Send(Message::CanUndo) &&
                editor->Send(Message::CanRedo),
            "Select All preserves file identity, both encodings, revision, save point and existing text history");
    std::ifstream input(nativePath, std::ios::binary);
    const std::string disk{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    input.close();
    Require(disk == bytes, "Select All leaves independent on-disk UTF-16LE bytes unchanged");
    Require(wxRemoveFile(path), "remove owned encoded fixture");
    std::puts("PASS: independent disk bytes, path, source/current encoding and pending redo remain unchanged");
}
void ManyMatches(const FindControls& find) {
    auto* editor = find.editor;
    std::string many;
    constexpr intptr_t MatchCount = 300;
    for (intptr_t index = 0; index < MatchCount; ++index)
        many += "a ";
    Load(editor, many.c_str());
    find.Select("a", MatchCount);
    Require(editor->Send(Message::GetSelections) == MatchCount &&
                editor->Send(Message::GetMainSelection) == MatchCount - 1,
            "many matches retain every separate selection and the final main range");
    for (intptr_t index = 0; index < MatchCount; ++index)
        Require(editor->Send(Message::GetSelectionNAnchor, index) == 2 * index &&
                    editor->Send(Message::GetSelectionNCaret, index) == 2 * index + 1,
                "many selections retain exact document-order positions");
    constexpr size_t PrefixLines = size_t{48} * 1024;
    constexpr size_t ShortLineBytes = 64;
    const std::string shortLine = std::string(ShortLineBytes - 1, 'x') + '\n';
    std::string large;
    for (size_t line = 0; line < PrefixLines; ++line)
        large += shortLine;
    const auto start = static_cast<intptr_t>(large.size());
    large += "cat cat cat\n";
    Load(editor, large.c_str());
    find.query->SetValue("cat");
    NativeSearch::Click(find.query->GetParent(), find.selectAll->GetId());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (find.result->GetLabel() != find.CountLabel(3) && std::chrono::steady_clock::now() < deadline) {
        wxYield();
        wxMilliSleep(1);
    }
    NativePaint::Complete(editor);
    Require(find.result->GetLabel() == find.CountLabel(3), "incremental Select All reaches the final match count");
    Selections(editor, {{start, start + 3}, {start + 4, start + 7}, {start + 8, start + 11}}, 2);
    Require(NativeSearch::Text(editor) == large && !editor->Send(Message::GetModify) && !editor->Send(Message::CanUndo),
            "incremental selections preserve large-document bytes and clean history");
    std::puts("PASS: many ranges and incremental large-document selection completion");
}
void ModeControls(EditorFrame* frame, const FindControls& find) {
    const auto* findAll = wxDynamicCast(wxWindow::FindWindowByName("Find All", find.query->GetParent()), wxButton);
    Require(findAll && find.selectAll->GetPosition().y > findAll->GetPosition().y,
            "Find places Select All below Find All, matching the original action order");
    find.query->SetValue("");
    Require(!find.selectAll->IsEnabled(), "Select All disables for an empty query");
    NativeSearch::Command(frame, wxID_REPLACE);
    const auto* replaceAll = wxDynamicCast(find.query->GetParent()->FindWindow(wxID_REPLACE_ALL), wxButton);
    auto* replacement =
        wxDynamicCast(wxWindow::FindWindowByName("Replacement text", find.query->GetParent()), wxTextCtrl);
    Require(!find.selectAll->IsShown() && replaceAll && replaceAll->IsShown() && replacement,
            "Replace keeps Replace All while hiding Find's Select All entry");
    Load(find.editor, "cat cat");
    find.query->SetValue("cat");
    replacement->SetValue("X");
    NativeSearch::Click(find.query->GetParent(), wxID_REPLACE_ALL);
    Require(NativeSearch::Text(find.editor) == "X X", "Replace All still replaces every occurrence");
    find.editor->Send(Message::Undo);
    Require(NativeSearch::Text(find.editor) == "cat cat", "Replace All retains its one-action Undo");
    NativeSearch::Command(frame, wxID_FIND);
    Require(find.selectAll->IsShown() && !replaceAll->IsShown(), "Find restores Select All on returning from Replace");
    std::puts("PASS: original action order, empty-query enablement and distinct Replace All mode");
}
class SelectAllApp final : public wxApp {
public:
    bool OnInit() override {
        long language = EnglishLanguageId;
        if (argc == 2)
            Require(wxString(argv[1]).ToLong(&language) &&
                        (language == EnglishLanguageId || language == SimplifiedChineseLanguageId ||
                         language == TraditionalChineseLanguageId),
                    "native Select All fixture uses an existing release language");
        AppLocalization::Initialize(static_cast<uint16_t>(language));
        auto* frame = new EditorFrame;
        frame->Show();
        CallAfter([this, frame, language] {
            try {
                auto* editor = frame->Editor();
                editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("one one\none"));
                editor->Send(Message::EmptyUndoBuffer);
                editor->Send(Message::SetSavePoint);
                editor->Send(Message::SetSel, 4, 7);
                NativePaint::Complete(editor);
                NativeSearch::Command(frame, wxID_FIND);
                auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame), wxTextCtrl);
                const auto* action = wxDynamicCast(wxWindow::FindWindowByName("Select All matches", frame), wxButton);
                Require(query && action && action->IsShown() && action->IsEnabled(),
                        "native Find exposes enabled Select All below Find All for a nonempty query");
                const wxString expected = language == SimplifiedChineseLanguageId ? wxString::FromUTF8("选择全部(&S)")
                                          : language == TraditionalChineseLanguageId
                                              ? wxString::FromUTF8("選取全部(&S)")
                                              : wxString("&Select All");
                Require(action->GetLabel() == expected, "Select All uses the selected release-language caption");
                query->SetValue("one");
                NativeSearch::Click(query->GetParent(), action->GetId());
                NativePaint::Complete(editor);
                Selections(editor, {{0, 3}, {4, 7}, {8, 11}}, 2);
                Require(NativeSearch::Text(editor) == "one one\none" && !editor->Send(Message::GetModify) &&
                            !editor->Send(Message::CanUndo),
                        "selecting matches preserves document bytes, save point and text undo history");
                std::puts("PASS: native Select All matches creates real ranges and the original main selection");
                const auto* result = wxDynamicCast(wxWindow::FindWindowByName("Find All result", frame), wxStaticText);
                Require(result, "native Find exposes its shared match count");
                const FindControls find{editor, query, action, result, language};
                MatchOptions(find);
                EmptyMatches(find);
                MarkingsAndMultiline(find);
                TypingAndHistory(frame, find);
                DocumentIdentity(find);
                ManyMatches(find);
                ModeControls(frame, find);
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
wxIMPLEMENT_APP(SelectAllApp);
