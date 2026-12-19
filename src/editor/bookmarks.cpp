#include "editor/editor_core.h"
#include "editor/bookmarks.h"
#include "editor/editor_ids.h"
#include <utility>
#include <ScintillaTypes.h>
#include <cstdlib>

using Scintilla::Message;

void EditorBookmarks::Add(EditorControl& editor, intptr_t line) {
    if (!(editor.Send(Message::MarkerGet, line) & EditorMarker::BookmarkMask))
        editor.Send(Message::MarkerAdd, line, EditorMarker::Bookmark);
}

bool EditorBookmarks::Remove(EditorControl& editor, intptr_t line) {
    // Joining lines merges their marker handles. Scintilla deletes just
    // one handle per MarkerDelete, while the UI shows one bookmark per line.
    bool removed = false;
    while (editor.Send(Message::MarkerGet, line) & EditorMarker::BookmarkMask) {
        editor.Send(Message::MarkerDelete, line, EditorMarker::Bookmark);
        removed = true;
    }
    return removed;
}

void EditorBookmarks::Toggle(EditorControl& editor, intptr_t line) {
    if (!Remove(editor, line)) editor.Send(Message::MarkerAdd, line, EditorMarker::Bookmark);
}

void EditorControl::ToggleBookmark() {
    // Original EditToggleBookmarkAt at 89b8b36; the marker is shared with Find All.
    EditorBookmarks::Toggle(*this, Send(Message::LineFromPosition, Send(Message::GetCurrentPos)));
}

void EditorControl::GoToBookmark(bool forwards) {
    using enum Scintilla::CaretPolicy;
    // Original Notepad4.cpp::BME_EDIT_BOOKMARKNEXT/PREV, including its caret policy.
    const auto line = Send(Message::LineFromPosition, Send(Message::GetCurrentPos));
    const auto message = forwards ? Message::MarkerNext : Message::MarkerPrevious;
    auto target = Send(message, forwards ? line + 1 : line - 1, EditorMarker::BookmarkMask);
    if (target < 0) target = Send(message, forwards ? 0 : Send(Message::GetLineCount), EditorMarker::BookmarkMask);
    if (target < 0) return;
    Send(Message::EnsureVisible, target);
    Send(Message::GotoLine, target);
    Occurrences().IgnoreCurrentSelectionUpdate();
    Send(Message::SetYCaretPolicy,
         static_cast<uintptr_t>(std::to_underlying(Slop)) | static_cast<uintptr_t>(std::to_underlying(Strict)) |
             static_cast<uintptr_t>(std::to_underlying(Even)),
         10);
    Send(Message::ScrollCaret);
    Send(Message::SetYCaretPolicy, static_cast<uintptr_t>(std::to_underlying(Even)), 0);
}

void EditorControl::SelectAllBookmarks() {
    // Original EditBookmarkSelectAll: reverse whole-line ranges, earliest nearest tie.
    const auto& doc = *core_->pdoc;
    auto line = doc.MarkerNext(0, EditorMarker::BookmarkMask);
    if (line < 0) return;
    core_->RunNativeOperation([&] {
        const auto current = doc.SciLineFromPosition(core_->sel.MainCaret());
        size_t main = 0;
        auto minimum = std::abs(line - current);
        // Distinct bookmarked lines never overlap. Build the stream selection
        // before replacing the old one, without trimming all preceding rows.
        Scintilla::Internal::Selection selected;
        selected.SetSelection({doc.LineStart(line), doc.LineStart(line + 1)});
        while ((line = doc.MarkerNext(line + 1, EditorMarker::BookmarkMask)) >= 0) {
            selected.AddSelectionWithoutTrim({doc.LineStart(line), doc.LineStart(line + 1)});
            const auto difference = std::abs(line - current);
            if (difference < minimum) {
                minimum = difference;
                main = selected.Main();
            }
        }
        Send(Message::ClearSelections);
        core_->sel = std::move(selected);
        Send(Message::SetMainSelection, main);
        Occurrences().IgnoreCurrentSelectionUpdate();
    });
}
