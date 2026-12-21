#pragma once

#include "editor/editor_control.h"

// Return the last line covered so forward scans can reuse blank-line lookahead.
inline intptr_t EnsureFoldLevels(EditorControl& editor, intptr_t line, bool indentation = true) {
    using enum Scintilla::Message;
    // A command can arrive before paint styles a recent edit. Indentation
    // folders need the next nonblank line to identify the current header.
    const auto lineCount = editor.Send(GetLineCount);
    if (editor.Send(GetEndStyled) < editor.Send(GetLength)) {
        auto next = line + 1;
        while (indentation && next < lineCount &&
               editor.Send(GetLineIndentPosition, next) == editor.Send(GetLineEndPosition, next))
            ++next;
        editor.Send(Colourise, 0, next < lineCount ? editor.Send(PositionFromLine, next + 1) : -1);
        return next - 1;
    }
    return lineCount - 1;
}
