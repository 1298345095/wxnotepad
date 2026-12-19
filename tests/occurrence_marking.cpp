#include "syntax_menu_helpers.h"
#include "editor/editor_ids.h"
#include "ILoader.h"
#include "diagnostics/print.h"
#include "native_search_helpers.h"
#include "native_paint_helpers.h"
#include <wx/app.h>
#include <cstdio>
#include <print>
#include <stdexcept>
#include <vector>
#include <chrono>
#include <wx/stattext.h>

namespace {
using Scintilla::Message;
using namespace NativeSearch;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void SelectByMouse(EditorControl* editor, intptr_t start, intptr_t end) {
    using enum Scintilla::Message;
    const auto x1 = editor->Send(PointXFromPosition, 0, start);
    const auto x2 = editor->Send(PointXFromPosition, 0, end);
    const auto y = editor->Send(PointYFromPosition, 0, start) + editor->Send(TextHeight, 0) / 2;
#ifdef __WXMSW__
    auto handle = static_cast<HWND>(editor->GetHandle());
    SendMessageW(handle, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x1, y));
    SendMessageW(handle, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x2, y));
    SendMessageW(handle, WM_LBUTTONUP, 0, MAKELPARAM(x2, y));
#elif defined(__WXGTK__)
    auto* widget = editor->GetConnectWidget();
    auto* device = gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(widget)));
    for (auto type : {GDK_BUTTON_PRESS, GDK_MOTION_NOTIFY, GDK_BUTTON_RELEASE}) {
        auto* event = gdk_event_new(type);
        event->any.window = static_cast<GdkWindow*>(g_object_ref(editor->GTKGetDrawingWindow()));
        event->any.send_event = TRUE;
        if (type == GDK_MOTION_NOTIFY) {
            event->motion.x = x2;
            event->motion.y = y;
            event->motion.state = GDK_BUTTON1_MASK;
        } else {
            event->button.time = GDK_CURRENT_TIME;
            event->button.x = type == GDK_BUTTON_PRESS ? x1 : x2;
            event->button.y = y;
            event->button.button = 1;
            event->button.state = type == GDK_BUTTON_RELEASE ? GDK_BUTTON1_MASK : 0;
        }
        gdk_event_set_device(event, device);
        gtk_widget_event(widget, event);
        gdk_event_free(event);
    }
#endif
    NativePaint::Complete(editor);
    Require(editor->Send(GetSelectionStart) == start && editor->Send(GetSelectionEnd) == end,
            "native mouse drag changes the actual editor selection");
}

void Ranges(EditorControl* editor, const std::vector<std::pair<intptr_t, intptr_t>>& expected, const char* message) {
    std::vector<std::pair<intptr_t, intptr_t>> actual;
    for (intptr_t pos = 0; pos < editor->Send(Message::GetLength); ++pos) {
        if (!editor->Send(Message::IndicatorValueAt, 8, pos)) continue;
        if (!actual.empty() && actual.back().second == pos)
            ++actual.back().second;
        else
            actual.emplace_back(pos, pos + 1);
    }
    Require(actual == expected, message);
}
void CheckSelectionSeparator(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto eol = editor->Send(GetEOLMode);
    const auto separator = [&](const char* value) {
        editor->Send(SetCopySeparator, 0, reinterpret_cast<intptr_t>(value));
        editor->FlushPendingUIUpdate();
    };
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>("one two one|two one:two one\ntwo one\rtwo"));
    editor->Send(SetSel, 0, 3);
    editor->Send(AddSelection, 7, 4);
    editor->FlushPendingUIUpdate();
    Ranges(editor, {{24, 31}}, "automatic marking joins the selected ranges with LF");
    const auto revision = editor->SelectionRevision();
    separator("+");
    Ranges(editor, {}, "the combined selection has no match yet");
    editor->Send(AppendText, 8, reinterpret_cast<intptr_t>(" one+two"));
    editor->FlushPendingUIUpdate();
    Ranges(editor, {{40, 47}}, "an append introduces the first match without moving either selection");
    Require(editor->SelectionRevision() == revision, "the append keeps both selection ranges");
    separator("|");
    Ranges(editor, {{8, 15}}, "custom separator refreshes the combined needle");
    separator(":");
    Ranges(editor, {{16, 23}}, "a separator of the same byte length changes the needle");
    separator("");
    Ranges(editor, {{24, 31}}, "clearing the separator restores the current line ending");
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Cr));
    editor->FlushPendingUIUpdate();
    Ranges(editor, {{32, 39}}, "the default separator follows the new line ending");
    editor->Occurrences().FindAll("one two", Scintilla::FindOption::MatchCase, false, false);
    separator("|");
    separator("");
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    editor->FlushPendingUIUpdate();
    Ranges(editor, {{0, 7}}, "separator changes leave explicit Find All results intact");
    Require(editor->Occurrences().FindAllCount() == 1 && editor->SelectionRevision() == revision,
            "separator changes keep the search count and the actual selection");
    editor->Send(SetEOLMode, eol);
}
void CheckDocumentTransitions(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    auto& marks = editor.Occurrences();
    const auto find = [&](const char* query) { marks.FindAll(query, Scintilla::FindOption::MatchCase, false, false); };
    editor.Send(SetText, 0, reinterpret_cast<intptr_t>("one two"));
    editor.Send(SetReadOnly, 1);
    for (const auto command : {ClearAll, SetText}) {
        find("one");
        const auto revision = editor.DocumentRevision();
        editor.Send(command, 0, reinterpret_cast<intptr_t>("rejected"));
        Require(Text(&editor) == "one two" && revision == editor.DocumentRevision(),
                "rejected edits retain read-only content and revision");
        find("two");
        Ranges(&editor, {{4, 7}}, "rejected edits do not orphan the previous search indicators");
    }
    editor.Send(SetReadOnly, 0);
    editor.SetLineNumbersVisible(true);
    const auto narrow = editor.Send(GetMarginWidthN, 0);
    const auto original = editor.Send(GetDocPointer);
    editor.Send(AddRefDocument, 0, original);
    const auto replacement = editor.Send(CreateDocument);
    Require(replacement != 0, "create a new empty editor document");
    const auto revision = editor.DocumentRevision();
    editor.Send(SetDocPointer, 0, replacement);
    editor.Send(ReleaseDocument, 0, replacement);
    Require(revision != editor.DocumentRevision(), "switching documents invalidates revision-based results");
    const auto empty = editor.DocumentRevision();
    editor.Send(SetText, 0, reinterpret_cast<intptr_t>(""));
    Require(editor.DocumentRevision() != empty, "empty replacements invalidate results without a text notification");
    editor.Send(SetCodePage, Scintilla::CpUtf8);
    const auto manyLines = "中" + std::string(100, '\n');
    editor.Send(SetText, 0, reinterpret_cast<intptr_t>(manyLines.c_str()));
    editor.Send(SetSel, 0, 3);
    Require(editor.SelectionCharacterCount() == 1 && editor.Send(GetMarginWidthN, 0) > narrow,
            "cache a three-byte selection and the three-digit line number margin");
    editor.Send(SetDocPointer, 0, original);
    editor.Send(ReleaseDocument, 0, original);
    Ranges(&editor, {}, "reattaching the original document does not revive stale search indicators");
    editor.Send(SetSel, 0, 3);
    Require(editor.SelectionCharacterCount() == 3,
            "selection character count uses the reattached document at identical byte offsets");
    Require(editor.Send(GetMarginWidthN, 0) == narrow, "a document switch remeasures the line number margin");
}

void CheckDetachedDocuments(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    editor.Send(SetText, 0, reinterpret_cast<intptr_t>("one\ntwo\nthree"));
    editor.Send(SetSel, 3, 1);
    editor.Send(HideLines, 1, 1);
    const auto active = editor.Send(GetDocPointer);
    const auto revision = editor.DocumentRevision();
    Require(!editor.Send(GetLineVisible, 1), "hide the middle line of the active document");

    const auto spare = editor.Send(CreateDocument, 32);
    Require(spare != 0, "create detached storage");
    editor.Send(ReleaseDocument, 0, spare);
    const bool hidden = !editor.Send(GetLineVisible, 1);
    if (!hidden) std::println(stderr, "Creating a detached document revealed a hidden line");

    // Hold an independent reference while checking an idempotent attachment.
    editor.Send(AddRefDocument, 0, active);
    editor.Send(SetDocPointer, 0, active);
    editor.Send(ReleaseDocument, 0, active);
    const bool selected = editor.Send(GetAnchor) == 3 && editor.Send(GetCurrentPos) == 1;
    if (!selected) std::println(stderr, "Reattaching the active document reset its selection");
    Require(hidden && selected && !editor.Send(GetLineVisible, 1) && editor.DocumentRevision() == revision,
            "creating spare storage or retaining the same document keeps the active view");

    auto* loader = reinterpret_cast<Scintilla::ILoader*>(editor.Send(CreateLoader, 32));
    Require(loader && loader->AddData("new\n", 4) == 0 && loader->AddData("text", 4) == 0,
            "the loader accepts successive chunks through its public interface");
    const auto loaded = reinterpret_cast<intptr_t>(loader->ConvertToDocument());
    Require(loaded && !editor.Send(GetLineVisible, 1) && editor.Send(GetDocPointer) == active,
            "creating and filling a loader preserves the current document and view");
    editor.Send(SetDocPointer, 0, loaded);
    editor.Send(ReleaseDocument, 0, loaded);
    Require(Text(&editor) == "new\ntext" && editor.Send(GetLineVisible, 1),
            "the new document has its own unfolded view");
}

void CheckBookmarkNavigation(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    editor.Send(SetText, 0, reinterpret_cast<intptr_t>("hit\nhit\nmanual"));
    editor.Send(SetSel, 0, 3);
    editor.FlushPendingUIUpdate();
    editor.Occurrences().SetOptions(MarkOccurrenceOption_Enabled | MarkOccurrenceOption_Bookmark);
    const auto manual = editor.Send(MarkerAdd, 2, EditorMarker::Bookmark);
    editor.GoToBookmark(true);
    editor.FlushPendingUIUpdate();
    Require(editor.Send(GetCurrentPos) == 4 && editor.Occurrences().MatchCount() == 2,
            "jumping to a matching bookmark keeps automatic marks");
    editor.Send(EditToggleOvertype);
    editor.FlushPendingUIUpdate();
    Require(editor.Send(MarkerLineFromHandle, manual) == 2 && editor.Occurrences().MatchCount() == 2 &&
                editor.Send(IndicatorValueAt, 8, 0) && editor.Send(IndicatorValueAt, 8, 4),
            "changing insertion mode after a bookmark jump keeps manual bookmarks and automatic marks");
    editor.Send(SetSel, 8, 14);
    editor.FlushPendingUIUpdate();
    Ranges(&editor, {{8, 14}}, "a new selection after the jump still refreshes automatic marks");
}
void CheckBookmarkReuse(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    auto& marks = editor.Occurrences();
    marks.SetOptions(0);
    editor.Send(SetText, 0, reinterpret_cast<intptr_t>("one one\none\nmanual"));
    const auto manual = editor.Send(MarkerAdd, 0, EditorMarker::Bookmark);
    const auto other = editor.Send(MarkerAdd, 2, EditorMarker::Bookmark);
    const auto select = [&] { marks.FindAll("one", Scintilla::FindOption::MatchCase, false, true, true); };
    select();
    const auto first = editor.Send(MarkerHandleFromLine, 1, 0);
    const bool reused =
        editor.Send(MarkerHandleFromLine, 0, 0) == manual && editor.Send(MarkerNumberFromLine, 0, 1) < 0;
    select();
    const bool stable = editor.Send(MarkerHandleFromLine, 1, 0) == first && editor.Send(MarkerNumberFromLine, 1, 1) < 0;
    if (!reused || !stable) std::println(stderr, "Bookmark reuse: manual={} repeated={}", reused, stable);
    Require(reused && stable && first >= 0 && editor.Send(MarkerHandleFromLine, 2, 0) == other,
            "Select All reuses existing manual and matching bookmarks without stacking new handles");
    editor.Send(MarkerDelete, 1, EditorMarker::Bookmark);
    select();
    Require((editor.Send(MarkerGet, 1) & EditorMarker::BookmarkMask) && editor.Send(GetSelections) == 3,
            "a repeated Select All still restores a missing bookmark and selects every match");
}

void CheckFindAllBookmarkLifetime(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    auto& marks = editor.Occurrences();
    marks.SetOptions(0);
    const auto find = [&] { marks.FindAll("hit", Scintilla::FindOption::MatchCase, false, true); };
    constexpr char text[] = "hit\nmanual";
    const auto load = [&] { editor.Send(SetText, 0, reinterpret_cast<intptr_t>(text)); };
    const auto checkManual = [&] {
        const auto manual = editor.Send(MarkerAdd, 1, EditorMarker::Bookmark);
        find();
        return manual >= 0 && editor.Send(MarkerHandleFromLine, 1, 0) == manual;
    };
    load();
    find();
    editor.Send(MarkerDeleteAll, EditorMarker::Bookmark);
    find();
    const bool restored = editor.Send(MarkerGet, 0) & EditorMarker::BookmarkMask;
    load();
    const bool replaced = checkManual();
    const auto original = editor.Send(GetDocPointer);
    editor.Send(AddRefDocument, 0, original);
    const auto other = editor.Send(CreateDocument);
    Require(other != 0, "create a separate search document");
    editor.Send(SetDocPointer, 0, other);
    editor.Send(ReleaseDocument, 0, other);
    editor.Send(AddText, sizeof(text) - 1, reinterpret_cast<intptr_t>(text));
    const bool switched = checkManual();
    editor.Send(SetDocPointer, 0, original);
    editor.Send(ReleaseDocument, 0, original);
    if (!restored || !replaced || !switched)
        std::println(stderr, "Find All bookmarks: repeat={} replaced={} switched={}", restored, replaced, switched);
    Require(restored, "repeating a bookmarked Find All after Clear All restores the missing markers");
    Require(replaced && switched, "the first bookmarked search of a new document retains its manual bookmarks");

    SearchSession search(editor);
    SearchRequest request;
    request.options.regularExpression = true;
    request.bookmarkMatchedLines = true;
    bool retained = true;
    for (const auto* pattern : {"absent", "(?=hit)", "^", "$", "("}) {
        load();
        find();
        request.query = pattern;
        search.Configure(request);
        const auto result = search.FindAll();
        Require(result.status == (request.query == "(" ? FindStatus::InvalidPattern : FindStatus::Found) &&
                    editor.Send(MarkerNext, 0, EditorMarker::BookmarkMask) == -1,
                "a search with no bookmarkable ranges removes the previous search's markers");
        if (!checkManual()) {
            std::println(stderr, "Lost manual bookmark after {}", pattern);
            retained = false;
        }
    }
    Require(retained, "a search that placed no bookmarks cannot own later manual bookmarks");
}

void CheckBatchChanges(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    auto& marks = editor.Occurrences();
    editor.Send(SetText, 0, reinterpret_cast<intptr_t>("a\nb"));
    marks.FindAll("a\nb", Scintilla::FindOption::MatchCase, true, false);
    Require(marks.FindAllCount() == 1, "the original LF match is recorded");
    auto revision = editor.DocumentRevision();
    editor.Send(ConvertEOLs, std::to_underlying(Scintilla::EndOfLine::CrLf));
    editor.FlushPendingUIUpdate();
    Require(Text(&editor) == "a\r\nb", "the core performed batched line ending conversion");
    const bool converted = editor.DocumentRevision() != revision && !marks.FindAllCount();
    if (!converted) std::println(stderr, "Line ending conversion retained a stale revision or Find All count");
    revision = editor.DocumentRevision();
    editor.Send(ConvertEOLs, std::to_underlying(Scintilla::EndOfLine::CrLf));
    Require(editor.DocumentRevision() == revision, "a no-op conversion preserves the revision");

    editor.Send(SetText, 0, reinterpret_cast<intptr_t>("abc"));
    editor.Send(SetSel, 0, 3);
    Require(editor.SelectionCharacterCount() == 3, "cache the original three characters");
    revision = editor.DocumentRevision();
    editor.Send(BeginUndoAction, 0, 1);
    editor.Send(TargetWholeDocument);
    editor.Send(ReplaceTarget, 3, reinterpret_cast<intptr_t>("中"));
    editor.Send(EndUndoAction, 0, 1);
    editor.Send(SetSel, 0, 3);
    const auto characters = editor.SelectionCharacterCount();
    const bool counted = editor.DocumentRevision() != revision && characters == 1;
    if (!counted) std::println(stderr, "Batched replacement retained an incorrect selection count");

    editor.Send(SetText, 0, reinterpret_cast<intptr_t>("A \nB \nC "));
    editor.Send(BeginUndoAction, 0, 1);
    editor.StripTrailingBlanks(true);
    editor.Send(EndUndoAction, 0, 1);
    const bool stripped = Text(&editor) == "A\nB\nC";
    if (!stripped) std::println(stderr, "Batch cleanup stopped after one successful deletion");
    Require(converted && counted && stripped, "batching UI notifications must retain document change tracking");
}

void CheckPendingSelection(EditorControl* editor) {
    using enum Scintilla::Message;
    auto& marks = editor->Occurrences();
    constexpr intptr_t prefixBytes = 3 * 1024 * 1024;
    std::string text(prefixBytes, ' ');
    for (size_t i = 1023; i < text.size(); i += 1024)
        text[i] = '\n';
    // The initial 1 MiB window extends through the next line ending.
    constexpr intptr_t boundary = 1024 * 1024 + 1024;
    text.replace(0, 7, "one two");
    text.replace(boundary - 4, 7, "one\ntwo");
    text += "late\n";
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(text.c_str()));
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    const auto eol = editor->Send(GetEOLMode);
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    editor->Send(SetSel, 0, 3);
    editor->Send(AddSelection, 7, 4);
    editor->FlushPendingUIUpdate();
    const auto timeout = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (marks.Pending() && std::chrono::steady_clock::now() < timeout) {
        wxYield();
        wxMilliSleep(1);
    }
    Require(!marks.Pending() && marks.MatchCount() == 1 && editor->Send(IndicatorValueAt, 8, boundary - 4) &&
                editor->Send(IndicatorValueAt, 8, boundary + 2),
            "automatic marking finds the combined selection across a slice boundary exactly once");
    editor->Send(SetEOLMode, eol);
    const auto start = [&] {
        editor->Send(SetSel, prefixBytes, prefixBytes + 4);
        editor->FlushPendingUIUpdate();
        Require(marks.Pending() && !marks.MatchCount(), "the first slice precedes the selected word");
    };
    constexpr auto outside = std::to_underlying(Scintilla::Status::OutsideDocument);
    editor->Send(SetStatus, outside);
    start();
    Require(editor->Send(GetStatus) == outside, "automatic marking preserves a preceding command failure");
    editor->Send(SetStatus, std::to_underlying(Scintilla::Status::Ok));
    editor->Send(SetSel, prefixBytes, prefixBytes);
    editor->FlushPendingUIUpdate();
    Require(!marks.Pending(), "collapsing a selection cancels the unfinished scan before its first match");
    start();
    editor->Send(AppendText, 4, reinterpret_cast<intptr_t>("late"));
    editor->FlushPendingUIUpdate();
    editor->Send(SetStatus, outside);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (marks.Pending() && std::chrono::steady_clock::now() < deadline) {
        wxYield();
        wxMilliSleep(1);
    }
    Require(!marks.Pending() && marks.MatchCount() == 2 && editor->Send(IndicatorValueAt, 8, prefixBytes) &&
                editor->Send(IndicatorValueAt, 8, prefixBytes + 5),
            "an edit while the first match is pending restarts automatic marking");
    Require(editor->Send(GetStatus) == outside, "timer slices preserve intervening command failures");
    editor->Send(SetStatus, std::to_underlying(Scintilla::Status::Ok));
    editor->Send(SetSavePoint);

    const auto finish = [&] {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (marks.Pending() && std::chrono::steady_clock::now() < end) {
            wxYield();
            wxMilliSleep(1);
        }
        Require(!marks.Pending(), "the pending scan finishes");
    };
    editor->Send(SetSel, prefixBytes, prefixBytes);
    editor->FlushPendingUIUpdate();
    start();
    editor->Send(AppendText, 5, reinterpret_cast<intptr_t>(" late"));
    // Deliver the scan timer before paint can report the pending text edit.
    wxTimer timer(&marks);
    wxTimerEvent tick(timer);
    marks.ProcessEvent(tick);
    editor->FlushPendingUIUpdate();
    finish();
    Require(marks.MatchCount() == 3 && editor->Send(IndicatorValueAt, 8, prefixBytes + 10),
            "a timer before the text notification must restart the automatic scan");

    const auto options = marks.Options();
    marks.SetOptions(0);
    marks.FindAll("late", Scintilla::FindOption::MatchCase, false, false);
    Require(marks.Pending(), "explicit Find All has not reached the matches");
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    wxTimerEvent findTick(timer);
    marks.ProcessEvent(findTick);
    Require(!marks.Pending() && !marks.FindAllCount() && !editor->Send(IndicatorValueAt, 8, prefixBytes),
            "a timer after an edit cancels explicit Find All even before paint");
    const auto bookmark = [&] { marks.FindAll("two", Scintilla::FindOption::MatchCase, false, true); };
    const auto laterLine = editor->Send(LineFromPosition, boundary);
    bookmark();
    Require(marks.Pending() && marks.MatchCount() == 1 && (editor->Send(MarkerGet, 0) & EditorMarker::BookmarkMask),
            "the first search slice has bookmarked just the first match");
    editor->Send(MarkerDeleteAll, EditorMarker::Bookmark);
    finish();
    Require(marks.FindAllCount() == 2 && editor->Send(IndicatorValueAt, 8, boundary) &&
                editor->Send(MarkerNext, 0, EditorMarker::BookmarkMask) == -1,
            "Clear All during a scan suppresses later bookmarks without interrupting highlighting");
    bookmark();
    editor->Send(MarkerDelete, 0, EditorMarker::Bookmark);
    finish();
    Require(editor->Send(MarkerNext, 0, EditorMarker::BookmarkMask) == laterLine,
            "removing one bookmark leaves later matching lines eligible");
    bookmark();
    finish();
    Require((editor->Send(MarkerGet, 0) & EditorMarker::BookmarkMask) &&
                (editor->Send(MarkerGet, laterLine) & EditorMarker::BookmarkMask),
            "repeating Find All restores both matching bookmarks");
    bool retained = true;
    for (const bool earlyMatch : {false, true}) {
        if (earlyMatch) editor->Send(InsertText, 0, reinterpret_cast<intptr_t>("late "));
        editor->Send(SetSel, 9, 9);
        marks.FindAll("late", Scintilla::FindOption::MatchCase, false, false, true);
        Require(marks.Pending() && marks.MatchCount() == (earlyMatch ? 1u : 0u),
                "Select All yields before the final matches");
        editor->Send(SetSel, 12, 8);
        editor->FlushPendingUIUpdate();
        finish();
        if (marks.Pending() || marks.FindAllCount() || editor->Send(GetSelections) != 1 ||
            editor->Send(GetAnchor) != 12 || editor->Send(GetCurrentPos) != 8) {
            std::println(stderr, "Interrupted Select All: early match={} selections={}", earlyMatch,
                         editor->Send(GetSelections));
            retained = false;
        }
    }
    marks.SetOptions(options);
    editor->Send(SetSavePoint);
    Require(retained, "an unfinished Select All must not overwrite or extend a later manual selection");
}

class OccurrenceApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        frame->Show();
        CallAfter([this, frame] {
            try {
                auto* editor = frame->Editor();
                auto* menus = frame->GetMenuBar();
                const int off = menus->FindMenuItem("View", "Off");
                Require(off != wxNOT_FOUND, "native Mark Occurrences Off command exists");
                frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
                Require(!menus->FindItem(off)->IsChecked(), "original default enables occurrence marking");
                constexpr char withNul[] = "a\0b a b A\0B";
                editor->Send(Message::AddText, sizeof(withNul) - 1, reinterpret_cast<intptr_t>(withNul));
                editor->Send(Message::SetSel, 0, 3);
                NativePaint::Complete(editor);
                Ranges(editor, {{0, 3}, {8, 11}}, "automatic marking distinguishes embedded NULs from spaces");
                editor->Send(Message::SetSel, 1, 2);
                NativePaint::Complete(editor);
                Ranges(editor, {{1, 2}, {9, 10}}, "selecting a NUL highlights only other NUL bytes");
                editor->Send(Message::SetSel, 6, 5);
                NativePaint::Complete(editor);
                Ranges(editor, {{3, 4}, {5, 6}, {7, 8}}, "switching from a NUL to a space refreshes the marks");
                editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("one ONE stone one\nONE one\n"));
                editor->Send(Message::EmptyUndoBuffer);
                editor->Send(Message::SetSavePoint);
                editor->Send(Message::SetSel, 0, 3);
                NativePaint::Complete(editor);
                for (intptr_t position : {0, 4, 10, 14, 18, 22})
                    Require(editor->Send(Message::IndicatorValueAt, 8, position) != 0,
                            "automatic marking includes case-insensitive substring matches");
                Require(editor->Send(Message::GetAnchor) == 0 && editor->Send(Message::GetCurrentPos) == 3 &&
                            !editor->Send(Message::GetModify) && !editor->Send(Message::CanUndo),
                        "automatic marking preserves selection, bytes and history");
                Command(frame, off);
                Require(!editor->Send(Message::IndicatorValueAt, 8, 0), "Off clears occurrence indicators");
                std::puts("PASS: native occurrence default, selection matching, history and Off");
                SearchSession search(*editor);
                SearchRequest request;
                request.query = "missing";
                search.Configure(request);
                Require(search.FindAll().count == 0, "initial Find All has no matches");
                editor->Send(Message::AppendText, 7, reinterpret_cast<intptr_t>("missing"));
                Require(search.FindAll().count == 1, "repeating Find All sees matches added after an empty result");
                editor->Send(Message::Undo);
                request.query = "ONE";
                request.options.matchCase = true;
                request.bookmarkMatchedLines = true;
                search.Configure(request);
                Require(search.FindAll().count == 2, "explicit Find All marks its independent query");
                Command(frame, off);
                Require(!search.MatchCount().has_value() && editor->Send(Message::IndicatorValueAt, 8, 0) &&
                            (editor->Send(Message::MarkerGet, 1) & 1),
                        "automatic marking replaces Find All count and ranges while retaining Find All bookmarks");
                Require(search.Request().query == "ONE" && search.Request().options.matchCase &&
                            search.RecentFind().empty(),
                        "automatic marking preserves explicit find options and history");
                std::puts("PASS: shared occurrence and Find All indicator/bookmark ownership");
                const int matchCase = menus->FindMenuItem("View", "Match Case");
                const int wholeWord = menus->FindMenuItem("View", "Match Whole Word Only");
                const int bookmark = menus->FindMenuItem("View", "Bookmark Matched Line");
                Require(matchCase != wxNOT_FOUND && wholeWord != wxNOT_FOUND && bookmark != wxNOT_FOUND,
                        "native occurrence option commands exist");
                Command(frame, matchCase);
                Ranges(editor, {{0, 3}, {10, 13}, {14, 17}, {22, 25}}, "original case-sensitive substring ranges");
                Command(frame, wholeWord);
                Ranges(editor, {{0, 3}, {14, 17}, {22, 25}}, "original whole-word selection ranges");
                Command(frame, bookmark);
                editor->Send(Message::MarkerAdd, 2, 0);
                editor->Send(Message::SetSel, 8, 11);
                NativePaint::Complete(editor);
                Require(!editor->Send(Message::IndicatorValueAt, 8, 0) && editor->Send(Message::MarkerNext, 0, 1) == -1,
                        "partial-word selection clears automatic markers including shared manual bookmarks");
                Command(frame, off);
                frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
                Require(menus->FindItem(off)->IsChecked() && !menus->FindItem(matchCase)->IsEnabled() &&
                            !menus->FindItem(wholeWord)->IsEnabled() && !menus->FindItem(bookmark)->IsEnabled() &&
                            menus->FindItem(matchCase)->IsChecked() && menus->FindItem(wholeWord)->IsChecked() &&
                            menus->FindItem(bookmark)->IsChecked(),
                        "Off disables controls and retains their checked option bits");
                Command(frame, off);
                Command(frame, matchCase);
                Command(frame, wholeWord);
                Command(frame, bookmark);
                const auto load = [&](const char* text, intptr_t anchor, intptr_t caret) {
                    using enum Scintilla::Message;
                    editor->Send(SetSelectionMode, 0);
                    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(text));
                    editor->Send(EmptyUndoBuffer);
                    editor->Send(SetSavePoint);
                    editor->Send(SetSel, anchor, caret);
                    NativePaint::Complete(editor);
                };
                load("one\ntwo one two", 0, 3);
                editor->Send(Message::MarkerAdd, 1, 0);
                editor->GoToBookmark(true);
                editor->Send(Message::SetSel, 4, 7);
                editor->FlushPendingUIUpdate();
                Ranges(editor, {{4, 7}, {12, 15}},
                       "a selection made before the bookmark jump is painted updates the needle");
                editor->Send(Message::MarkerDeleteAll, 0);
                load("one two", 0, 3);
                editor->Send(Message::AppendText, 4, reinterpret_cast<intptr_t>(" one"));
                editor->FlushPendingUIUpdate();
                Ranges(editor, {{0, 3}, {8, 11}}, "an append refreshes a completed scan without moving the selection");
                load("a  b  c", 1, 3);
                Ranges(editor, {{1, 3}, {4, 6}}, "whitespace is a valid automatic needle");
                load("one\none\n", 0, 4);
                Ranges(editor, {}, "multiline selection clears automatic occurrences");
                load("中文 中文 文", 3, 6);
                Ranges(editor, {{3, 6}, {10, 13}, {14, 17}}, "Unicode selection uses original UTF-8 byte boundaries");
                load("ä Ä ä", 0, 2);
                Ranges(editor, {{0, 2}, {3, 5}, {6, 8}}, "Unicode case folding uses the pinned editor matcher");
                load("\U00010400 \U00010428", 0, 4);
                Ranges(editor, {{0, 4}, {5, 9}}, "automatic marking folds supplementary Deseret letters");
                load("one ONE one", 7, 4);
                Ranges(editor, {{0, 3}, {4, 7}, {8, 11}}, "reversed selection retains the same needle");
                load("one two one two", 0, 3);
                editor->Send(Message::SetSelection, 7, 4);
                editor->FlushPendingUIUpdate();
                Ranges(editor, {{4, 7}, {12, 15}}, "SetSelection updates automatic occurrences");
                editor->Send(Message::SetRectangularSelectionAnchor, 0);
                editor->Send(Message::SetRectangularSelectionCaret, 3);
                editor->FlushPendingUIUpdate();
                Ranges(editor, {{0, 3}, {8, 11}}, "a single-line rectangle updates automatic occurrences");
                load("one two one two", 0, 3);
                editor->Send(Message::AddSelection, 7, 4);
                NativePaint::Complete(editor);
                Ranges(editor, {}, "multiple selections use original combined selection text");
                CheckSelectionSeparator(editor);
                load("one\none\n", 0, 7);
                editor->Send(Message::SetSelectionMode, 1);
                NativePaint::Complete(editor);
                Ranges(editor, {}, "rectangular multiline selection clears marks");
                load("one one", 0, 3);
                editor->Send(Message::InsertText, 3, reinterpret_cast<intptr_t>("one"));
                NativePaint::Complete(editor);
                Ranges(editor, {}, "edit collapsing the selection clears marks");
                editor->Send(Message::Undo);
                NativePaint::Complete(editor);
                Ranges(editor, {}, "original undo selection restoration leaves cleared marks until a selection update");
                Require(Text(editor) == "one one" && editor->Send(Message::CanRedo),
                        "mark clearing preserves Undo/Redo");
                load("one one", 0, 0);
                SelectByMouse(editor, 0, 3);
                Ranges(editor, {{0, 3}, {4, 7}}, "native mouse selection refreshes occurrence ranges");
                {
                    const auto x = editor->Send(Message::PointXFromPosition, 0, 4);
                    const auto end = editor->Send(Message::PointXFromPosition, 0, 7);
                    const wxRect area(static_cast<int>(x), 0, static_cast<int>(end - x),
                                      static_cast<int>(editor->Send(Message::TextHeight, 0)));
                    const auto marked = NativePaint::Read(editor, area);
                    Command(frame, off);
                    const auto cleared = NativePaint::Read(editor, area);
                    Require(marked != cleared, "native paint changes at the unselected occurrence when marking is off");
                    Command(frame, off);
                }
                TestSyntax::SelectScheme(frame, "C/C++", Command);
                Ranges(editor, {{0, 3}, {4, 7}}, "syntax changes preserve occurrence channel 8");
                load("one one\none", 0, 3);
                editor->Send(Message::MarkerAdd, 1, 0);
                Command(frame, menus->FindMenuItem("Search", "Goto Next"));
                Ranges(editor, {{0, 3}, {4, 7}, {8, 11}},
                       "bookmark navigation skips one original occurrence selection refresh");
                Require(editor->Send(Message::GetSelectionEmpty) && editor->Send(Message::GetCurrentPos) == 8,
                        "bookmark navigation collapses the actual selection while retaining occurrence marks");
                std::string large;
                const auto line = std::string("one") + std::string(1020, ' ') + "\n";
                for (int count = 0; count < 3072; ++count)
                    large += line;
                load(large.c_str(), 0, 3);
                const intptr_t lastNeedle = 3 * 1024 * 1024 - 1024;
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                while (!editor->Send(Message::IndicatorValueAt, 8, lastNeedle) &&
                       std::chrono::steady_clock::now() < deadline) {
                    wxYield();
                    wxMilliSleep(1);
                }
                Require(editor->Send(Message::IndicatorValueAt, 8, 0) &&
                            editor->Send(Message::IndicatorValueAt, 8, lastNeedle) &&
                            !editor->Send(Message::IndicatorValueAt, 8, lastNeedle + 3) && Text(editor) == large &&
                            !editor->Send(Message::GetModify) && !editor->Send(Message::CanUndo),
                        "original incremental marking reaches beyond 1 MiB without changing large-document state");
                CheckPendingSelection(editor);
                Require(frame->NewDocument(), "new document succeeds");
                NativePaint::Complete(editor);
                Ranges(editor, {}, "new document stops and clears occurrence work");
                load("one one", 0, 3);
                Command(frame, wxID_FIND);
                auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame), wxTextCtrl);
                auto* action = wxDynamicCast(wxWindow::FindWindowByName("Find All", frame), wxButton);
                auto* result = wxDynamicCast(wxWindow::FindWindowByName("Find All result", frame), wxStaticText);
                Require(query && action && result, "native Find All exposes its query, action and result");
                query->SetValue("one");
                Click(query->GetParent(), action->GetId());
                Require(result->GetLabel() == "2 matches", "native Find All reports the shared count");
                Command(frame, off);
                Require(result->GetLabel().empty(), "Off refreshes native Find All feedback when shared marks clear");
                Command(frame, off);
                load("123 123\nmanual", 0, 3);
                Command(frame, bookmark);
                editor->Send(Message::MarkerAdd, 1, 0);
                Command(frame, matchCase);
                Require(
                    editor->Send(Message::MarkerGet, 1) & 1,
                    "case-invariant selection retains original cached marking and manual bookmarks across Match Case");
                request.query = "123";
                request.options.matchCase = false;
                search.Configure(request);
                Require(search.FindAll().count == 2, "explicit numeric Find All marks both matches");
                editor->Send(Message::MarkerAdd, 1, 0);
                request.options.matchCase = true;
                search.Configure(request);
                Require(search.FindAll().count == 2 && (editor->Send(Message::MarkerGet, 1) & 1),
                        "unchanged explicit case-invariant marking retains manual bookmarks across search option "
                        "submission");
                load("one two one two", 0, 3);
                request.query = "two";
                search.Configure(request);
                Require(search.FindAll().count == 2, "Find All replaces the earlier selection marks");
                editor->Send(Message::SetSel, 8, 11);
                NativePaint::Complete(editor);
                Ranges(editor, {{0, 3}, {8, 11}}, "a later selection replaces explicit Find All ranges");
                Require(!search.MatchCount().has_value(), "a later selection releases explicit Find All count");
                std::puts("PASS: original option bits, Unicode/white/multiple/rectangular needles, edits, native "
                          "mouse/paint and large-document lifecycle");
                CheckDocumentTransitions(frame);
                CheckDetachedDocuments(frame);
                CheckBatchChanges(frame);
                CheckBookmarkReuse(frame);
                CheckBookmarkNavigation(frame);
                CheckFindAllBookmarkLifetime(frame);
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
            }
            frame->Destroy();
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
wxIMPLEMENT_APP(OccurrenceApp);
