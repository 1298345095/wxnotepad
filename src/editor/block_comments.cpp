#include "editor/editor_core.h"
#include "editor/selection_scope.h"
#include "editor/target_edit.h"
#include <ScintillaTypes.h>
#include <ScintillaStructures.h>
#include <SciLexer.h>
#include <algorithm>
#include <cstring>
#include <string>

namespace {
bool EncloseBlockComment(EditorControl& editor, const char* open, const char* close, bool newLine, bool alternative) {
    using Scintilla::Message;
    const auto selectionMode = static_cast<Scintilla::SelectionMode>(editor.Send(Message::GetSelectionMode));
    // The original line-comment fallback accepts a single rectangular row.
    // Multiple rows and thin carets cannot be represented by one enclosure.
    if (IsRectangularSelection(selectionMode) &&
        (!alternative || newLine || selectionMode == Scintilla::SelectionMode::Thin ||
         editor.Send(Message::GetSelections) != 1))
        return false;
    if (newLine) {
        // EditAutoC.cpp::EditEncloseSelectionNewLine: the delimiter lines
        // always end with the document EOL; a partial source line also
        // needs an EOL before its delimiter.
        const auto mode = static_cast<Scintilla::EndOfLine>(editor.Send(Message::GetEOLMode));
        const char* eol = mode == Scintilla::EndOfLine::CrLf ? "\r\n" : mode == Scintilla::EndOfLine::Cr ? "\r" : "\n";
        auto [start, end] = AlignedSelectionRange(editor);
        const bool wholeLines = IsWholeLineSelection(editor) && end < editor.Send(Message::GetLength);
        if (wholeLines) {
            // Move the closing marker past the selected line's own separator.
            const auto last = editor.Send(Message::LineFromPosition, end);
            end = editor.Send(Message::PositionFromLine, last + 1);
        }
        const auto marker = [&](const char* text, intptr_t position, bool followedBySource) {
            std::string result;
            if (!wholeLines &&
                position != editor.Send(Message::PositionFromLine, editor.Send(Message::LineFromPosition, position)))
                result += eol;
            result += text;
            // A generated CR must not consume a neighbouring empty LF line.
            const bool widen = followedBySource && mode == Scintilla::EndOfLine::Cr &&
                               editor.Send(Message::GetCharAt, position) == '\n';
            result += widen ? "\r\n" : eol;
            return result;
        };
        EncloseTextRange(editor, start, end, marker(open, start, start != end), marker(close, end, true));
        return true;
    }
    if (alternative) {
        // Match Toggle Line Comment's scope without changing the selection
        // that Undo records or expanding it if either delimiter is blocked.
        const auto end = editor.Send(Message::GetSelectionEnd);
        const auto first = editor.Send(Message::LineFromPosition, editor.Send(Message::GetSelectionStart));
        auto last = editor.Send(Message::LineFromPosition, end);
        if (last > first && IsExclusiveLineStart(editor, end, last)) --last;
        EncloseTextRange(editor, editor.Send(Message::PositionFromLine, first),
                         editor.Send(Message::GetLineEndPosition, last), open, close);
        return true;
    }
    return editor.EncloseSelection(wxString::FromUTF8(open), wxString::FromUTF8(close));
}

intptr_t FindDelimiter(EditorControl& editor, Scintilla::TextToFindFull& search, bool newLine) {
    using enum Scintilla::Message;
    auto& range = search.chrg;
    const bool forward = range.cpMin < range.cpMax;
    while (forward ? range.cpMin < range.cpMax : range.cpMin > range.cpMax) {
        const auto position = editor.Send(FindTextFull, 0, reinterpret_cast<intptr_t>(&search));
        if (position < 0 || !newLine) return position;

        // Whole-line removal requires a standalone marker. An inline example
        // or a longer word such as AutoIt's "#ceiling" is still comment text.
        const auto line = editor.Send(LineFromPosition, position);
        const auto lineEnd = editor.Send(GetLineEndPosition, line);
        if (editor.Send(GetLineIndentPosition, line) == position) {
            auto after = search.chrgText.cpMax;
            while (after < lineEnd) {
                const auto ch = editor.Send(GetCharAt, after);
                if (ch != ' ' && ch != '\t') break;
                ++after;
            }
            if (after == lineEnd) return position;
        }
        range.cpMin = forward ? lineEnd : editor.Send(PositionFromLine, line);
    }
    return -1;
}

bool IsBlockCommentStyle(intptr_t style, intptr_t lexer, int commentStyleLast) {
    const bool javaScriptComment = style == js_style(SCE_JS_COMMENTLINE) || style == js_style(SCE_JS_COMMENTBLOCK) ||
                                   style == js_style(SCE_JS_COMMENTBLOCKDOC) ||
                                   style == js_style(SCE_JS_COMMENTTAGAT) || style == js_style(SCE_JS_TASKMARKER);
    // Original EditAutoC.cpp::InitAutoCompletionCache adds these
    // noncontiguous embedded comment styles to commentStyleMarker.
    if (lexer == SCLEX_HTML)
        return style == SCE_H_COMMENT || style == SCE_H_XCCOMMENT || style == SCE_H_SGML_COMMENT ||
               style == SCE_H_SGML_1ST_PARAM_COMMENT || style == SCE_HB_COMMENTLINE || javaScriptComment ||
               style == css_style(SCE_CSS_COMMENTBLOCK) || style == css_style(SCE_CSS_CDO_CDC);
    if (lexer == SCLEX_PHPSCRIPT &&
        (style == SCE_H_COMMENT || style == SCE_H_SGML_COMMENT ||
         (style >= SCE_PHP_COMMENTLINE && style <= SCE_PHP_TASKMARKER) || javaScriptComment ||
         style == css_style(SCE_CSS_COMMENTBLOCK) || style == css_style(SCE_CSS_CDO_CDC)))
        return true;
    if (lexer == SCLEX_MARKDOWN &&
        (style == SCE_H_COMMENT || style == SCE_H_SGML_COMMENT || style == STYLE_COMMENT_LINK))
        return true;
    return style > 0 && style <= commentStyleLast;
}
} // namespace

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
bool EditorControl::ToggleBlockComments(const char* open, const char* close, int commentStyleLast, bool newLine,
                                        bool alternative) {
    using Scintilla::Message;
    // Adapted from Notepad4 89b8b36 EditAutoC.cpp::EditUncommentBlock and
    // EditToggleCommentBlock. Include line and documentation comment styles.
    const auto enclose = [this, open, close, newLine, alternative] {
        return EncloseBlockComment(*this, open, close, newLine, alternative);
    };
    const auto lexer = Send(Message::GetLexer);
    const auto length = Send(Message::GetLength);
    const bool canStyle = lexer != SCLEX_CONTAINER && !(Send(Message::GetDocumentOptions) &
                                                        std::to_underlying(Scintilla::DocumentOption::StylesNone));
    auto styled = canStyle ? Send(Message::GetEndStyled) : length;
    const auto commentAt = [&](intptr_t position) {
        // An unpainted closing line must not truncate a multiline comment.
        // Colourise finishes the requested line. Keep paused styles intact.
        if (position >= styled && position < length) {
            Send(Message::Colourise, styled, position + 1);
            styled = Send(Message::GetEndStyled);
            if (styled <= position) styled = length;
        }
        return IsBlockCommentStyle(Send(Message::GetStyleIndexAt, position), lexer, commentStyleLast);
    };
    const auto selectionStart = Send(Message::GetSelectionStart);
    if (!commentAt(selectionStart)) return enclose();
    const auto selectionEnd = Send(Message::GetSelectionEnd);
    auto end = selectionStart;
    do {
        ++end;
    } while (commentAt(end));
    if (end < selectionEnd) return enclose();
    auto start = selectionStart;
    do {
        --start;
    } while (commentAt(start));
    // Adjacent comments can share one uninterrupted style run. Include a
    // delimiter overlapping the selection or under the caret. Identical
    // markers (SGML) still need separate forward and backward searches.
    const auto openLength = static_cast<Scintilla::Position>(std::strlen(open));
    const auto closeLength = static_cast<Scintilla::Position>(std::strlen(close));
    auto closeFrom = selectionStart;
    auto openFrom = selectionEnd;
    if (!newLine && std::strcmp(open, close) != 0) {
        const auto lastSelected = selectionEnd > selectionStart ? selectionEnd - 1 : selectionStart;
        closeFrom = std::max(start + 1, selectionStart - closeLength + 1);
        openFrom = std::min(end, lastSelected + openLength);
    }
    Scintilla::TextToFindFull closing{{closeFrom, end}, close, closeLength, {0, 0}};
    end = FindDelimiter(*this, closing, newLine);
    if (end < 0) return enclose();
    Scintilla::TextToFindFull opening{{openFrom, start + 1}, open, openLength, {0, 0}};
    start = FindDelimiter(*this, opening, newLine);
    if (start >= 0 && opening.chrgText.cpMax <= end) {
        if (newLine) {
            const auto firstLine = Send(Message::LineFromPosition, start);
            const auto lastLine = Send(Message::LineFromPosition, end);
            if (firstLine == lastLine) return enclose();
            start = Send(Message::PositionFromLine, firstLine);
            end = Send(Message::PositionFromLine, lastLine);
            opening.chrgText.cpMax = Send(Message::PositionFromLine, firstLine + 1);
            closing.chrgText.cpMax = Send(Message::PositionFromLine, lastLine + 1);
        }
        // Check both markers before removing either half of the pair.
        if (core_->RangeContainsProtected(start, opening.chrgText.cpMax) ||
            core_->RangeContainsProtected(end, closing.chrgText.cpMax))
            return true;
        const auto [alignedStart, alignedEnd] = AlignedSelectionRange(*this);
        const bool reversed = Send(Message::GetCurrentPos) < Send(Message::GetAnchor);
        const TargetEditGroup group(*this);
        const auto lines = Send(Message::GetLineCount);
        if (newLine) closing.chrgText.cpMax = LineDeletionEnd(*this, end, closing.chrgText.cpMax);
        if (!DeleteTextRange(*this, end, closing.chrgText.cpMax)) return true;
        // The first deletion records the original selection for Undo. Apply
        // only pre-existing splits here, before repairing newly joined pairs.
        if ((alignedStart != selectionStart || alignedEnd != selectionEnd) &&
            Send(Message::GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Stream)) {
            const auto main = Send(Message::GetMainSelection);
            if (alignedStart != selectionStart)
                Send(reversed ? Message::SetSelectionNCaret : Message::SetSelectionNAnchor, main, alignedStart);
            if (alignedEnd != selectionEnd) {
                const auto removed = std::clamp<intptr_t>(alignedEnd - end, 0, closing.chrgText.cpMax - end);
                Send(reversed ? Message::SetSelectionNAnchor : Message::SetSelectionNCaret, main, alignedEnd - removed);
            }
        }
        // Adjacent markers can expose a blank LF row only after the closing marker is gone.
        if (newLine) opening.chrgText.cpMax = LineDeletionEnd(*this, start, opening.chrgText.cpMax);
        DeleteTextRange(*this, start, opening.chrgText.cpMax);
        RepairJoinedCharacters(*this, lines);
        return true;
    }
    return enclose();
}
