#include "editor/editor_core.h"
#include "editor/selection_scope.h"
#include "editor/target_edit.h"
#include <ScintillaTypes.h>
#include <ScintillaStructures.h>
#include <SciLexer.h>
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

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
            if (after == lineEnd) {
                // A standalone marker owns its indentation and line ending.
                search.chrgText = {editor.Send(PositionFromLine, line), editor.Send(PositionFromLine, line + 1)};
                return search.chrgText.cpMin;
            }
        }
        range.cpMin = forward ? lineEnd : editor.Send(PositionFromLine, line);
    }
    return -1;
}

// Match the nesting rules of the active lexer for the scheme's block markers.
// D and AviSynth nest different delimiters from the ones their commands insert.
bool NestableBlockComments(intptr_t lexer, bool newLine) {
    switch (lexer) {
    case SCLEX_CANGJIE:
    case SCLEX_DART:
    case SCLEX_FSHARP:
    case SCLEX_HASKELL:
    case SCLEX_JULIA:
    case SCLEX_KOTLIN:
    case SCLEX_MATHEMATICA:
    case SCLEX_NIM:
    case SCLEX_OCAML:
    case SCLEX_POWERBUILDER:
    case SCLEX_RUST:
    case SCLEX_SCALA:
    case SCLEX_SWIFT:
    case SCLEX_TYPST:
    case SCLEX_WASM:
        return true;
    case SCLEX_MATLAB:
        return newLine; // MATLAB and Octave, excluding Scilab.
    default:
        return false;
    }
}

bool FindNestedPair(EditorControl& editor, Scintilla::TextToFindFull& opening, Scintilla::TextToFindFull& closing,
                    Scintilla::CharacterRangeFull selection, bool newLine) {
    // Merge the two forward searches. Keep the next unused match so a long
    // sequence of openers never scans the same suffix for each closing marker.
    std::vector<Scintilla::CharacterRangeFull> stack;
    auto nextOpen = FindDelimiter(editor, opening, newLine);
    auto nextClose = FindDelimiter(editor, closing, newLine);
    while (nextClose >= 0) {
        const bool isOpen = nextOpen >= 0 && nextOpen < nextClose;
        const auto cursor = isOpen ? opening.chrgText.cpMax : closing.chrgText.cpMax;
        if (isOpen) {
            stack.push_back(opening.chrgText);
        } else if (!stack.empty()) {
            const auto candidate = stack.back();
            stack.pop_back();
            if (candidate.cpMin <= selection.cpMin && selection.cpMin < cursor && selection.cpMax <= cursor) {
                opening.chrgText = candidate;
                return true;
            }
        }
        if (nextOpen >= 0 && nextOpen < cursor) {
            opening.chrg.cpMin = cursor;
            nextOpen = FindDelimiter(editor, opening, newLine);
        }
        if (nextClose < cursor) {
            closing.chrg.cpMin = cursor;
            nextClose = FindDelimiter(editor, closing, newLine);
        }
    }
    return false;
}

bool FindBlockPair(EditorControl& editor, Scintilla::TextToFindFull& opening, Scintilla::TextToFindFull& closing,
                   Scintilla::CharacterRangeFull selection, bool newLine) {
    if (!opening.textLength || !closing.textLength) return false;
    const bool identical = std::strcmp(opening.lpstrText, closing.lpstrText) == 0;
    if (!identical && NestableBlockComments(editor.Send(Scintilla::Message::GetLexer), newLine))
        return FindNestedPair(editor, opening, closing, selection, newLine);

    // Consume each marker once. A slash at either edge of the body
    // can otherwise form a false delimiter with the adjacent marker.
    for (;;) {
        if (FindDelimiter(editor, opening, newLine) < 0 || opening.chrgText.cpMin > selection.cpMin) return false;
        closing.chrg.cpMin = opening.chrgText.cpMax;
        if (FindDelimiter(editor, closing, newLine) < 0) return false;
        if (selection.cpMin < closing.chrgText.cpMax) break;
        opening.chrg.cpMin = closing.chrgText.cpMax;
    }
    if (selection.cpMax > closing.chrgText.cpMax) return false;
    if (identical) return true;
    // Prefer an inner opener touched by the selection, but never
    // borrow bytes from the closing marker or the previous block.
    const auto lastSelected = selection.cpMax > selection.cpMin ? selection.cpMax - 1 : selection.cpMin;
    if (lastSelected < opening.chrgText.cpMax) return true;
    opening.chrg = {std::min(closing.chrgText.cpMin, lastSelected + opening.textLength), opening.chrgText.cpMin};
    return FindDelimiter(editor, opening, newLine) >= 0;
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

std::pair<intptr_t, intptr_t> EditorControl::Core::BlockCommentRange(intptr_t position, int commentStyleLast) {
    using Scintilla::Message;
    const auto lexer = window_.Send(Message::GetLexer);
    const auto length = pdoc->LengthNoExcept();
    const bool canStyle =
        lexer != SCLEX_CONTAINER && !Scintilla::FlagSet(pdoc->Options(), Scintilla::DocumentOption::StylesNone);
    auto styled = canStyle ? pdoc->GetEndStyled() : length;
    const auto commentAt = [&](intptr_t offset) {
        // Finish the caret line first. In long comments, avoid dispatching
        // a separate colourisation request for every subsequent line.
        if (offset >= styled) {
            constexpr intptr_t styleChunkBytes = 4096;
            const auto count = offset == position ? 1 : std::min(styleChunkBytes, length - offset);
            window_.Send(Message::Colourise, styled, offset + count);
            styled = pdoc->GetEndStyled();
            if (styled <= offset) styled = length;
        }
        return IsBlockCommentStyle(pdoc->StyleIndexAt(offset), lexer, commentStyleLast);
    };
    auto end = position;
    while (end < length && commentAt(end))
        ++end;
    auto start = position;
    if (end != position) {
        while (start > 0 && commentAt(start - 1))
            --start;
    }
    return {start, end};
}

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
bool EditorControl::ToggleBlockComments(const char* open, const char* close, int commentStyleLast, bool newLine,
                                        bool alternative) {
    using Scintilla::Message;
    // Adapted from Notepad4 89b8b36 EditAutoC.cpp::EditUncommentBlock and
    // EditToggleCommentBlock. Include line and documentation comment styles.
    const auto enclose = [this, open, close, newLine, alternative] {
        return EncloseBlockComment(*this, open, close, newLine, alternative);
    };
    const auto selectionStart = Send(Message::GetSelectionStart);
    const auto selectionEnd = Send(Message::GetSelectionEnd);
    auto [start, end] = core_->BlockCommentRange(selectionStart, commentStyleLast);
    if (start == end || end < selectionEnd) return enclose();
    // Adjacent comments can share one uninterrupted style run.
    const auto openLength = static_cast<Scintilla::Position>(std::strlen(open));
    const auto closeLength = static_cast<Scintilla::Position>(std::strlen(close));
    Scintilla::TextToFindFull opening{{start, end}, open, openLength, {0, 0}};
    Scintilla::TextToFindFull closing{{start, end}, close, closeLength, {0, 0}};
    if (!FindBlockPair(*this, opening, closing, {selectionStart, selectionEnd}, newLine)) return enclose();
    start = opening.chrgText.cpMin;
    end = closing.chrgText.cpMin;
    // Check both markers before removing either half of the pair.
    if (core_->RangeContainsProtected(start, opening.chrgText.cpMax) ||
        core_->RangeContainsProtected(end, closing.chrgText.cpMax))
        return true;
    const auto [alignedStart, alignedEnd] = AlignedSelectionRange(*this);
    const bool reversed = Send(Message::GetCurrentPos) < Send(Message::GetAnchor);
    const TargetEditGroup group(*this);
    const auto revision = DocumentRevision();
    const auto lines = Send(Message::GetLineCount);
    // Adjacent marker lines form one deletion. Removing the closing
    // line alone can turn the opening CR into CRLF and invalidate
    // the recorded end of the opening line.
    const bool adjacent = newLine && opening.chrgText.cpMax == end;
    if (adjacent) end = start;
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
    if (!adjacent) {
        if (newLine) opening.chrgText.cpMax = LineDeletionEnd(*this, start, opening.chrgText.cpMax);
        DeleteTextRange(*this, start, opening.chrgText.cpMax);
    }
    core_->RepairLineEditSelections(revision, Send(Message::GetLineCount) < lines);
    return true;
}
