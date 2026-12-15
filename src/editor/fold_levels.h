#pragma once

#include "editor/editor_control.h"
#include "syntax/syntax_catalog.h"
#include <algorithm>

inline bool NeedsFoldIndentation(EditorControl& editor, std::optional<SyntaxLanguage> language) {
    if (!language) return true;
    const auto& syntax = SyntaxFor(*language);
    // Retain lookahead when a host installed a lexer without the matching scheme.
    return editor.Send(Scintilla::Message::GetLexer) != syntax.lexer ||
           (syntax.original.lexerAttributes & SyntaxLexerAttribute::IndentBasedFolding) != 0;
}

// FoldPyDoc (LexerModule.h) and FoldYAMLDoc (LexYAML.cxx) both mark a
// comment-only line with 2 in the low two bits. YAML uses 3 for a block
// sequence, which must remain a possible first child.
inline bool IndentationCommentLine(intptr_t state) {
    constexpr int lineTypeMask = 3;
    constexpr int commentLine = 2;
    return (state & lineTypeMask) == commentLine;
}

inline bool IndentationGap(EditorControl& editor, intptr_t line) {
    using enum Scintilla::Message;
    return editor.Send(GetLineIndentPosition, line) == editor.Send(GetLineEndPosition, line) ||
           IndentationCommentLine(editor.Send(GetLineState, line));
}

// Return the last line covered so forward scans can reuse lookahead.
inline intptr_t EnsureFoldLevels(EditorControl& editor, intptr_t line, bool indentation) {
    using enum Scintilla::Message;
    // A command can arrive before paint styles a recent edit. Indentation
    // folders need the next line of code to identify the current header.
    const auto lineCount = editor.Send(GetLineCount);
    if (editor.Send(GetEndStyled) >= editor.Send(GetLength)) return lineCount - 1;
    auto next = line + 1;
    auto limit = next;
    intptr_t batch = 1;
    do {
        while (indentation && next < lineCount &&
               editor.Send(GetLineIndentPosition, next) == editor.Send(GetLineEndPosition, next))
            ++next;
        if (next >= limit) {
            // The folder backtracks over preceding comments on each call.
            // Grow the styled range rather than re-folding once per line.
            limit = next + std::min(batch, lineCount - next);
            editor.Send(Colourise, 0, limit < lineCount ? editor.Send(PositionFromLine, limit) : -1);
            if (limit == lineCount) return lineCount - 1;
            batch += std::min(batch, lineCount - batch);
        }
        if (!indentation || !IndentationCommentLine(editor.Send(GetLineState, next))) break;
        ++next;
    } while (next < lineCount);
    return next - 1;
}

inline intptr_t LastFoldChild(EditorControl& editor, intptr_t header, bool indentation, intptr_t level = -1) {
    using enum Scintilla::Message;
    auto last = editor.Send(GetLastChild, header, level);
    if (!indentation) return last;
    const auto length = editor.Send(GetLength);
    const auto count = editor.Send(GetLineCount);
    const auto firstBoundary = last;
    // GetLastChild can stop in a run of comments or blanks before the
    // indentation of the next statement is known. Recheck that boundary.
    while (last + 1 < count && editor.Send(GetEndStyled) < length) {
        const auto next = last + 1;
        if (!IndentationGap(editor, next)) break;
        // Resolve just the first gap. Grow lookahead only by the distance
        // gained on retries, independent of the already resolved prefix.
        const auto through = last + std::min(last - firstBoundary, count - 1 - last);
        const auto styled = editor.Send(GetEndStyled);
        EnsureFoldLevels(editor, through, true);
        if (editor.Send(GetEndStyled) == styled) break;
        const auto updated = editor.Send(GetLastChild, header, level);
        if (updated <= last) return updated;
        last = updated;
    }
    return last;
}
