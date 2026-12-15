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
    bool multiline = false;
    intptr_t firstLine = 0;
    intptr_t lastLine = 0;
    intptr_t caretLine = 0;
    intptr_t anchorLine = 0;
    SelectionColumns columns;
    Scintilla::SelectionMode mode;
    bool rectangular;

    explicit PaddingSelection(EditorControl& editor)
        : mode(static_cast<Scintilla::SelectionMode>(editor.Send(Message::GetSelectionMode))),
          rectangular(IsRectangularSelection(mode)) {
        using enum Scintilla::Message;
        if (!rectangular) {
            const auto selectionEnd = editor.Send(GetSelectionEnd);
            firstLine = editor.Send(LineFromPosition, editor.Send(GetSelectionStart));
            lastLine = editor.Send(LineFromPosition, selectionEnd);
            // Padding earlier lines moves the byte offsets. Remember the
            // original selection scope before expanding the work to all rows.
            multiline = firstLine != lastLine;
            if (!multiline && !IsWholeLineSelection(editor)) {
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
            columns = GetSelectionColumns(editor, mode, anchor, caret);
            firstLine = std::min(caretLine, anchorLine);
            lastLine = std::max(caretLine, anchorLine);
            if (mode == Scintilla::SelectionMode::Thin) {
                maxColumn = columns.caret;
                return;
            }
            for (auto line = firstLine; line <= lastLine; ++line) {
                const auto end = editor.Send(GetLineSelEndPosition, line);
                if (end >= 0) maxColumn = std::max(maxColumn, editor.Send(GetColumn, end, line));
            }
        }
    }

    void Restore(EditorControl& editor) const {
        using enum Scintilla::Message;
        if (multiline) {
            const auto caret = editor.Send(GetCurrentPos);
            const auto anchor = editor.Send(GetAnchor);
            const auto start = editor.Send(PositionFromLine, firstLine);
            const auto end = reducedSelection ? editor.Send(PositionFromLine, lastLine + 1)
                                              : editor.Send(GetLineEndPosition, lastLine);
            editor.Send(SetSel, caret < anchor ? end : start, caret < anchor ? start : end);
        } else if (rectangular) {
            const auto caret = editor.Send(FindColumn, caretLine, columns.caret);
            const auto anchor = editor.Send(FindColumn, anchorLine, columns.anchor);
            RestoreRectangle(editor, mode, anchor, caret, columns.emptyRowSpace);
        }
    }
};
} // namespace

bool EditorControl::PadWithSpaces(bool skipEmpty, bool noUndoGroup) {
    // EditPadWithSpaces, Notepad4 89b8b36; see licenses/Notepad4.txt.
    const PaddingSelection selection(*this);

    const auto paddingLength = [&](intptr_t line, intptr_t end) -> intptr_t {
        // A thin caret in virtual space has no intersection with the line
        // bytes, but its row still participates in column padding.
        if (selection.rectangular) {
            const auto selectedEnd = Send(Message::GetLineSelEndPosition, line);
            if (end > selectedEnd && !(selection.mode == Scintilla::SelectionMode::Thin && selectedEnd < 0)) return 0;
        }
        if (skipEmpty && Send(Message::PositionFromLine, line) >= end) return 0;
        return selection.maxColumn - Send(Message::GetColumn, end, line);
    };
    // ReplaceTarget bypasses protection. Check all participating ends before padding the first row.
    if (RangeContainsProtected(Send(Message::PositionFromLine, selection.firstLine),
                               Send(Message::PositionFromLine, selection.lastLine + 1))) {
        for (auto line = selection.firstLine; line <= selection.lastLine; ++line) {
            const auto end = Send(Message::GetLineEndPosition, line);
            if (paddingLength(line, end) > 0 && IsProtectedEdit(*this, end, end)) return false;
        }
    }
    const std::string padding(static_cast<size_t>(selection.maxColumn), ' ');
    const TargetEditGroup group(*this, !noUndoGroup);
    const auto revision = DocumentRevision();
    for (auto line = selection.firstLine; line <= selection.lastLine; ++line) {
        const auto end = Send(Message::GetLineEndPosition, line);
        const auto length = paddingLength(line, end);
        if (length <= 0) continue;
        if (!group.Insert(end, std::string_view(padding).substr(0, static_cast<size_t>(length)))) return false;
    }

    // Rebuilding unchanged corners with FindColumn discards virtual space.
    if (selection.rectangular && DocumentRevision() == revision) return true;
    selection.Restore(*this);
    if (!selection.rectangular) RepairLineEditSelections(*this, revision, false);
    return true;
}
