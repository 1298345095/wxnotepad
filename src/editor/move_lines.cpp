#include "editor/editor_core.h"
#include <algorithm>

using Scintilla::Message;

void EditorControl::MoveLines(bool upwards) {
    // Notepad4 Edit.cpp::EditMoveUp/EditMoveDown at 89b8b36.
    const auto caret = Send(Message::GetCurrentPos);
    const auto anchor = Send(Message::GetAnchor);
    const auto caretLine = Send(Message::LineFromPosition, caret);
    const auto anchorLine = Send(Message::LineFromPosition, anchor);
    const bool singleLine = caretLine == anchorLine;
    auto first = std::min(caretLine, anchorLine);
    auto last = std::max(caretLine, anchorLine);
    if (!singleLine && std::max(caret, anchor) <= Send(Message::PositionFromLine, last)) --last;
    if (upwards ? first == 0 : last + 1 >= Send(Message::GetLineCount)) return;

    // The core temporarily selects whole lines (or jumps to the next line)
    // before the first edit. Preserve the selection from before that navigation.
    const auto initialAction = core_->pdoc->UndoCurrent();
    const auto topLine = Send(Message::GetFirstVisibleLine);
    const bool remember = core_->pdoc->IsCollectingUndo() &&
                          core_->undoSelectionHistoryOption != Scintilla::UndoSelectionHistoryOption::Disabled;
    auto selection = remember ? core_->sel.ToString() : std::string{};
    const Scintilla::Internal::UndoGroup group(core_->pdoc);
    if (singleLine) {
        const auto destination = caretLine + (upwards ? -1 : 1);
        const auto start = Send(Message::PositionFromLine, caretLine);
        if (!upwards) Send(Message::GotoLine, destination);
        Send(Message::LineTranspose);
        const auto target = Send(Message::PositionFromLine, destination);
        Send(Message::SetSel, target + anchor - start, target + caret - start);
        Send(Message::ChooseCaretX);
    } else {
        if (upwards) {
            Send(Message::MoveSelectedLinesUp);
            --first;
        } else {
            Send(Message::MoveSelectedLinesDown);
            ++first;
            last += 2;
        }
        const auto start = Send(Message::PositionFromLine, first);
        const auto end = Send(Message::PositionFromLine, last);
        Send(Message::SetSel, caret < anchor ? end : start, caret < anchor ? start : end);
    }
    // Only correct an entry the core actually recorded for this move. A nested
    // move must leave the outer group's original selection alone.
    if (remember && core_->modelState && core_->pdoc->UndoCurrent() > initialAction) {
        auto& stack = core_->modelState->historyForUndo.stack;
        if (const auto it = stack.find(initialAction + 1); it != stack.end())
            it->second = {std::move(selection), topLine};
    }
}
