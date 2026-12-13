#include "editor/command_undo_group.h"
#include "editor/editor_core.h"
#include "editor/target_edit.h"
#include <algorithm>

using Scintilla::Message;

bool EditorControl::Core::TransposeAcrossMixedEndings() {
    const auto line = pdoc->SciLineFromPosition(sel.MainCaret());
    if (!line || pdoc->IsReadOnly()) return false;

    // LineTranspose swaps content while leaving separators in place.
    // Moving an empty line between CR and LF would collapse two lines.
    const auto start = pdoc->LineStart(line);
    const auto separator = pdoc->LineEnd(line - 1);
    if (start - separator != 1) return false;
    const auto previous = pdoc->LineStart(line - 1);
    const auto end = pdoc->LineEnd(line);
    const bool beforeLF =
        start == end && previous > 0 && pdoc->CharAt(previous - 1) == '\r' && pdoc->CharAt(separator) == '\n';
    const bool afterCR = previous == separator && pdoc->CharAt(separator) == '\r' && pdoc->CharAt(end) == '\n';
    if (!beforeLF && !afterCR) return false;

    const Scintilla::Internal::UndoGroup group(pdoc);
    if (pdoc->InsertString(beforeLF ? separator : start, beforeLF ? "\r" : "\n")) {
        // Appending LF at the caret can leave it inside the widened separator.
        SetEmptySelection(start + 1);
        ScintillaBase::KeyCommand(Message::LineTranspose);
    }
    return true;
}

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

    const CommandUndoGroup group(*core_);
    if (singleLine) {
        const auto destination = caretLine + (upwards ? -1 : 1);
        const auto start = Send(Message::PositionFromLine, caretLine);
        if (!upwards) Send(Message::GotoLine, destination);
        Send(Message::LineTranspose);
        const auto target = Send(Message::PositionFromLine, destination);
        SetSelectionAfterEdit(*this, target + anchor - start, target + caret - start);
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
}
