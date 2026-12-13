#include "editor/editor_control.h"
#include "editor/selection_scope.h"
#include "editor/target_edit.h"
#include <algorithm>
#include <string>

namespace {
using Scintilla::Message;
struct PaddingSelection {
    intptr_t maxColumn = 0;
    bool reducedSelection = false;
    intptr_t selectionStart = 0;
    intptr_t selectionEnd = 0;
    intptr_t firstLine = 0;
    intptr_t lastLine = 0;
    intptr_t caretLine = 0;
    intptr_t anchorLine = 0;
    intptr_t caretColumn = 0;
    intptr_t anchorColumn = 0;
    Scintilla::SelectionMode mode;
    bool rectangular;

    explicit PaddingSelection(EditorControl& editor)
        : mode(static_cast<Scintilla::SelectionMode>(editor.Send(Message::GetSelectionMode))),
          rectangular(IsRectangularSelection(mode)) {
        using enum Scintilla::Message;
        if (!rectangular) {
            selectionStart = editor.Send(GetSelectionStart);
            selectionEnd = editor.Send(GetSelectionEnd);
            firstLine = editor.Send(LineFromPosition, selectionStart);
            lastLine = editor.Send(LineFromPosition, selectionEnd);
            if (firstLine == lastLine && !IsWholeLineSelection(editor)) {
                firstLine = 0;
                lastLine = editor.Send(GetLineCount) - 1;
            } else if (IsExclusiveLineStart(editor, selectionEnd, lastLine)) {
                --lastLine;
                reducedSelection = true;
            }
            for (auto line = firstLine; line <= lastLine; ++line) {
                const auto end = editor.Send(GetLineEndPosition, line);
                maxColumn = std::max(maxColumn, editor.Send(GetColumn, end, line));
            }
        } else {
            const auto caret = editor.Send(GetCurrentPos);
            const auto anchor = editor.Send(GetAnchor);
            caretLine = editor.Send(LineFromPosition, caret);
            anchorLine = editor.Send(LineFromPosition, anchor);
            caretColumn = editor.Send(GetColumn, caret, caretLine);
            anchorColumn = editor.Send(GetColumn, anchor, anchorLine);
            firstLine = std::min(caretLine, anchorLine);
            lastLine = std::max(caretLine, anchorLine);
            for (auto line = firstLine; line <= lastLine; ++line) {
                const auto end = editor.Send(GetLineSelEndPosition, line);
                if (end >= 0) maxColumn = std::max(maxColumn, editor.Send(GetColumn, end, line));
            }
            if (mode == Scintilla::SelectionMode::Thin) anchorColumn = caretColumn = maxColumn;
        }
    }

    void Restore(EditorControl& editor) const {
        using enum Scintilla::Message;
        if (!rectangular &&
            editor.Send(LineFromPosition, selectionStart) != editor.Send(LineFromPosition, selectionEnd)) {
            const auto caret = editor.Send(GetCurrentPos);
            const auto anchor = editor.Send(GetAnchor);
            const auto start = editor.Send(PositionFromLine, firstLine);
            const auto end = reducedSelection ? editor.Send(PositionFromLine, lastLine + 1)
                                              : editor.Send(GetLineEndPosition, lastLine);
            editor.Send(SetSel, caret < anchor ? end : start, caret < anchor ? start : end);
        } else if (rectangular) {
            const auto caret = editor.Send(FindColumn, caretLine, caretColumn);
            const auto anchor = editor.Send(FindColumn, anchorLine, anchorColumn);
            RestoreRectangle(editor, mode, anchor, caret);
        }
    }
};
} // namespace

bool EditorControl::PadWithSpaces(bool skipEmpty, bool noUndoGroup) {
    // EditPadWithSpaces, Notepad4 89b8b36; see licenses/Notepad4.txt.
    const PaddingSelection selection(*this);

    const std::string padding(static_cast<size_t>(selection.maxColumn), ' ');
    const TargetEditGroup group(*this, !noUndoGroup);
    for (auto line = selection.firstLine; line <= selection.lastLine; ++line) {
        const auto selectedEnd = Send(Message::GetLineSelEndPosition, line);
        const auto end = Send(Message::GetLineEndPosition, line);
        // A thin caret in virtual space has no intersection with the line
        // bytes, but its row still participates in column padding.
        if (selection.rectangular && end > selectedEnd &&
            !(selection.mode == Scintilla::SelectionMode::Thin && selectedEnd < 0))
            continue;
        if (skipEmpty && Send(Message::PositionFromLine, line) >= end) continue;
        const auto length = selection.maxColumn - Send(Message::GetColumn, end, line);
        if (length <= 0) continue;
        if (!group.Insert(end, std::string_view(padding).substr(0, static_cast<size_t>(length)))) return false;
    }

    selection.Restore(*this);
    return true;
}
