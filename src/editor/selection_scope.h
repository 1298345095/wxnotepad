#pragma once

#include "editor/editor_control.h"
#include <ScintillaTypes.h>
#include <algorithm>
#include <utility>

// SelectionIsRectangle only reports Rectangle. After a column edit the
// core switches to Thin, whose limits still span multiple separate carets.
inline bool IsRectangularSelection(Scintilla::SelectionMode mode) {
    return mode == Scintilla::SelectionMode::Rectangle || mode == Scintilla::SelectionMode::Thin;
}

inline bool IsRectangularSelection(EditorControl& editor) {
    return IsRectangularSelection(
        static_cast<Scintilla::SelectionMode>(editor.Send(Scintilla::Message::GetSelectionMode)));
}

// TargetFromSelection uses only the main range, even for rectangles.
// GetSelectionEmpty also counts text in unrelated secondary ranges.
inline bool HasMainSelectionText(EditorControl& editor) {
    using enum Scintilla::Message;
    const auto main = editor.Send(GetMainSelection);
    return editor.Send(GetSelectionNStart, main) != editor.Send(GetSelectionNEnd, main);
}

struct SelectionColumns {
    intptr_t anchor = 0;
    intptr_t caret = 0;
    intptr_t emptyRowSpace = 0;
};

inline SelectionColumns GetSelectionColumns(EditorControl& editor, Scintilla::SelectionMode mode, intptr_t anchor,
                                            intptr_t caret) {
    using enum Scintilla::Message;
    if (mode != Scintilla::SelectionMode::Thin)
        return {editor.Send(GetColumn, anchor, -1), editor.Send(GetColumn, caret, -1)};
    // Either or both corners may be virtual. Use the physical carets
    // between them, without counting rendered space widths as characters.
    const auto count = editor.Send(GetSelections);
    intptr_t column = 0;
    intptr_t emptyRowSpace = 0;
    intptr_t virtualColumn = 0;
    bool allVirtual = true;
    for (intptr_t i = 0; i < count; ++i) {
        const auto pos = editor.Send(GetSelectionNCaret, i);
        const auto physical = editor.Send(GetColumn, pos, -1);
        const auto space = editor.Send(GetSelectionNCaretVirtualSpace, i);
        if (!space) allVirtual = false;
        virtualColumn = std::max(virtualColumn, physical + space);
        column = std::max(column, physical);
        if (!physical) emptyRowSpace = std::max(emptyRowSpace, space);
    }
    // When every row ends before the caret, no physical stop represents
    // the selected column. Include the requested padding beyond the text.
    if (allVirtual) column = virtualColumn;
    return {column, column, emptyRowSpace};
}

inline void RestoreRectangle(EditorControl& editor, Scintilla::SelectionMode mode, intptr_t anchor, intptr_t caret,
                             intptr_t emptyRowSpace) {
    using enum Scintilla::Message;
    editor.Send(SetRectangularSelectionCaret, caret);
    editor.Send(SetRectangularSelectionAnchor, anchor);
    if (mode != Scintilla::SelectionMode::Thin) return;
    // Use the other corner's rendered position on the short row. The space
    // width need not equal the character width, even at the same column.
    auto anchorSpace = editor.Send(GetSelectionNCaretVirtualSpace, 0);
    auto caretSpace = editor.Send(GetSelectionNAnchorVirtualSpace, editor.Send(GetSelections) - 1);
    // Two empty corners cannot project a column onto each other.
    if (emptyRowSpace && !editor.Send(GetColumn, anchor, -1) && !editor.Send(GetColumn, caret, -1))
        anchorSpace = caretSpace = emptyRowSpace;
    if (anchorSpace) editor.Send(SetRectangularSelectionAnchorVirtualSpace, anchorSpace);
    if (caretSpace) editor.Send(SetRectangularSelectionCaretVirtualSpace, caretSpace);
    // Setting either corner switches Thin back to Rectangle.
    editor.Send(ChangeSelectionMode, std::to_underlying(mode));
    if (!editor.Send(GetSelectionEmpty)) editor.Send(SetCurrentPos, caret);
}

// LineSelectionRange ends before the last line break. On an empty line
// both endpoints can coincide even though the line is explicitly selected.
inline bool IsWholeLineSelection(EditorControl& editor) {
    return editor.Send(Scintilla::Message::GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Lines);
}

inline bool IsExclusiveLineStart(EditorControl& editor, intptr_t end, intptr_t line) {
    return end <= editor.Send(Scintilla::Message::PositionFromLine, line) &&
           editor.Send(Scintilla::Message::GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Stream);
}

// Deleting complete rows between CR and an empty LF row would consume
// the retained row. Leave the last deleted LF to finish the CRLF instead.
inline intptr_t LineDeletionEnd(EditorControl& editor, intptr_t start, intptr_t end) {
    using enum Scintilla::Message;
    if (start > 0 && end > start && editor.Send(GetCharAt, start - 1) == '\r' && editor.Send(GetCharAt, end) == '\n' &&
        editor.Send(GetCharAt, end - 1) == '\n')
        return end - 1;
    return end;
}
