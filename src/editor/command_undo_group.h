#pragma once

#include "editor/platform/core_headers.h"
#include <utility>

// Line commands temporarily select whole lines or navigate before their first
// edit. Keep the caller's initial selection and let UndoGroup capture the final
// one after the command has restored the intended caret or range.
class CommandUndoGroup final {
public:
    explicit CommandUndoGroup(Scintilla::Internal::Editor& editor)
        : editor_(editor), initialAction_(editor.pdoc->UndoCurrent()),
          topLine_(editor.WndProc(Scintilla::Message::GetFirstVisibleLine, 0, 0)), group_(editor.pdoc) {
        if (editor.pdoc->IsCollectingUndo() &&
            editor.undoSelectionHistoryOption != Scintilla::UndoSelectionHistoryOption::Disabled)
            selection_ = editor.sel.ToString();
    }
    ~CommandUndoGroup() {
        if (!selection_ || !editor_.modelState || editor_.pdoc->UndoCurrent() <= initialAction_) return;
        // Only update a new group entry, never an enclosing group's selection.
        auto& stack = editor_.modelState->historyForUndo.stack;
        if (const auto it = stack.find(initialAction_ + 1); it != stack.end())
            it->second = {std::move(*selection_), topLine_};
    }

private:
    Scintilla::Internal::Editor& editor_;
    const int initialAction_;
    const Sci::Line topLine_;
    std::optional<std::string> selection_;
    Scintilla::Internal::UndoGroup group_;
};
