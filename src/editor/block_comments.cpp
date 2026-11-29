#include "editor/editor_control.h"
#include <ScintillaTypes.h>
#include <ScintillaStructures.h>
#include <SciLexer.h>
#include <cstring>

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
bool EditorControl::ToggleBlockComments(const char* open, const char* close, int commentStyleLast, bool newLine,
                                        bool alternative) {
    using Scintilla::Message;
    // Adapted from Notepad4 89b8b36 EditAutoC.cpp::EditUncommentBlock and
    // EditToggleCommentBlock. Use the current styles, including line/doc styles;
    // the original command does not force pending highlighting to run.
    const auto enclose = [this, open, close, newLine, alternative] {
        auto prefix = wxString::FromUTF8(open);
        auto suffix = wxString::FromUTF8(close);
        if (newLine) {
            // EditAutoC.cpp::EditEncloseSelectionNewLine: the delimiter lines
            // always end with the document EOL; a partial source line also
            // needs an EOL before its delimiter.
            const auto mode = static_cast<Scintilla::EndOfLine>(Send(Message::GetEOLMode));
            const wxString eol = mode == Scintilla::EndOfLine::CrLf ? "\r\n"
                                 : mode == Scintilla::EndOfLine::Cr ? "\r"
                                                                    : "\n";
            const auto start = Send(Message::GetSelectionStart);
            const auto end = Send(Message::GetSelectionEnd);
            if (start != Send(Message::PositionFromLine, Send(Message::LineFromPosition, start))) prefix.Prepend(eol);
            if (end != Send(Message::PositionFromLine, Send(Message::LineFromPosition, end))) suffix.Prepend(eol);
            prefix += eol;
            suffix += eol;
        } else if (alternative) {
            // Toggle Line Comment falls back to a full-line enclosure only
            // after an attempted removal of an existing styled block.
            Send(Message::SetSelectionMode,
                 static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Lines)));
        }
        return EncloseSelection(prefix, suffix);
    };
    const auto lexer = Send(Message::GetLexer);
    const auto commentAt = [this, commentStyleLast, lexer](intptr_t position) {
        const auto style = Send(Message::GetStyleIndexAt, position);
        const bool javaScriptComment = style == js_style(SCE_JS_COMMENTLINE) ||
                                       style == js_style(SCE_JS_COMMENTBLOCK) ||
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
    Scintilla::TextToFindFull closing{
        {selectionStart, end}, close, static_cast<Scintilla::Position>(std::strlen(close)), {0, 0}};
    end = Send(Message::FindTextFull, 0, reinterpret_cast<intptr_t>(&closing));
    if (end < 0) return enclose();
    Scintilla::TextToFindFull opening{
        {selectionEnd, start + 1}, open, static_cast<Scintilla::Position>(std::strlen(open)), {0, 0}};
    start = Send(Message::FindTextFull, 0, reinterpret_cast<intptr_t>(&opening));
    if (start >= 0 && opening.chrgText.cpMax <= end) {
        if (newLine) {
            const auto firstLine = Send(Message::LineFromPosition, start);
            const auto lastLine = Send(Message::LineFromPosition, end);
            if (firstLine == lastLine || Send(Message::GetLineIndentPosition, firstLine) != start ||
                Send(Message::GetLineIndentPosition, lastLine) != end)
                return enclose();
            start = Send(Message::PositionFromLine, firstLine);
            end = Send(Message::PositionFromLine, lastLine);
            opening.chrgText.cpMax = Send(Message::PositionFromLine, firstLine + 1);
            closing.chrgText.cpMax = Send(Message::PositionFromLine, lastLine + 1);
        }
        Send(Message::BeginUndoAction);
        Send(Message::DeleteRange, end, closing.chrgText.cpMax - end);
        Send(Message::DeleteRange, start, opening.chrgText.cpMax - start);
        Send(Message::EndUndoAction);
        return true;
    }
    return enclose();
}
