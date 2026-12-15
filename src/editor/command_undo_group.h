#pragma once

#include "editor/platform/core_headers.h"
#include <utility>

// Line commands temporarily select whole lines or navigate before their first
// edit. Keep the caller's initial selection and let UndoGroup capture the final
// one after the command has restored the intended caret or range.
class CommandUndoGroup final {
public:
    using Selection = std::optional<Scintilla::Internal::SelectionWithScroll>;
    static Selection Capture(Scintilla::Internal::Editor& editor) {
        if (!editor.pdoc->IsCollectingUndo() ||
            editor.undoSelectionHistoryOption == Scintilla::UndoSelectionHistoryOption::Disabled)
            return std::nullopt;
        return Scintilla::Internal::SelectionWithScroll{editor.sel.ToString(),
                                                        editor.WndProc(Scintilla::Message::GetFirstVisibleLine, 0, 0)};
    }
    explicit CommandUndoGroup(Scintilla::Internal::Editor& editor, bool groupEdits = true)
        : CommandUndoGroup(editor, Capture(editor), groupEdits) {}
    CommandUndoGroup(Scintilla::Internal::Editor& editor, Selection selection, bool groupEdits = true)
        : editor_(editor), initialAction_(editor.pdoc->UndoCurrent()), selection_(std::move(selection)),
          group_(editor.pdoc, groupEdits) {}
    ~CommandUndoGroup() {
        if (!selection_ || !editor_.modelState || editor_.pdoc->UndoCurrent() <= initialAction_) return;
        // Only update a new group entry, never an enclosing group's selection.
        auto& stack = editor_.modelState->historyForUndo.stack;
        if (const auto it = stack.find(initialAction_ + 1); it != stack.end()) it->second = std::move(*selection_);
    }

private:
    Scintilla::Internal::Editor& editor_;
    const int initialAction_;
    Selection selection_;
    Scintilla::Internal::UndoGroup group_;
};
