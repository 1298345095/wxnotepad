#include "editor/comment_commands.h"
#include "editor/editor_control.h"
#include "syntax/syntax_catalog.h"
#include <SciLexer.h>
#include <utility>

bool CanToggleComments(SyntaxLanguage language, CommentCommand command) {
    const auto attribute =
        command == CommentCommand::Block ? SyntaxLexerAttribute::NoBlockComment : SyntaxLexerAttribute::NoLineComment;
    return (SyntaxFor(language).original.lexerAttributes & attribute) == 0;
}

bool ToggleComments(EditorControl& editor, SyntaxLanguage language, CommentCommand command,
                    const CommentOptions& options) {
    if (!CanToggleComments(language, command)) return true;
    using Scintilla::Message;
    const auto& syntax = SyntaxFor(language);
    const auto start = editor.Send(Message::GetSelectionStart);
    const auto line = editor.Send(Message::LineFromPosition, start);
    auto position = editor.Send(Message::GetCurrentPos);
    // A forward selection can end just before an unselected closing tag.
    // At EOF there is no style at the caret, even without a selection.
    const bool forward = position > start &&
                         editor.Send(Message::GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Stream);
    if (forward || (position > 0 && position == editor.Send(Message::GetLength)))
        position = editor.Send(Message::PositionBefore, position);
    // A paste can leave both embedded styles and per-line lexer state
    // pending until the next paint. Finish the line that supplies the rules.
    const bool embedded = syntax.lexer == SCLEX_HTML || syntax.lexer == SCLEX_PHPSCRIPT;
    const bool lineState = language == SyntaxLanguage::InnoSetup || language == SyntaxLanguage::Vim ||
                           language == SyntaxLanguage::GraphViz || language == SyntaxLanguage::Blockdiag;
    if ((embedded || lineState) && editor.Send(Message::GetLexer) != SCLEX_CONTAINER &&
        !(editor.Send(Message::GetDocumentOptions) & std::to_underlying(Scintilla::DocumentOption::StylesNone))) {
        const auto contextLine = embedded ? editor.Send(Message::LineFromPosition, position) : line;
        const auto end = editor.Send(Message::PositionFromLine, contextLine + 1);
        const auto styled = editor.Send(Message::GetEndStyled);
        if (styled < end) editor.Send(Message::Colourise, styled, end);
    }
    auto rules = SyntaxCommentsFor(language, static_cast<int>(editor.Send(Message::GetStyleIndexAt, position)),
                                   static_cast<int>(editor.Send(Message::GetLineState, line)));
    if (language == SyntaxLanguage::Assembly) {
        // Pinned EditToggleCommentLine: Sharp and At include a mandatory
        // boundary space independent of AutoInsertMask_SpaceAfterComment.
        switch (options.asmLineCommentChar) {
        case AsmLineCommentChar::Semicolon:
            rules.line = ";";
            break;
        case AsmLineCommentChar::Sharp:
            rules.line = "# ";
            break;
        case AsmLineCommentChar::Slash:
            rules.line = "//";
            break;
        case AsmLineCommentChar::At:
            rules.line = "@ ";
            break;
        }
    }
    const bool block = command == CommentCommand::Block;
    if (rules.line && (!block || !rules.open)) return editor.ToggleLineComments(rules.line, options.spaceAfterComment);
    if (rules.open)
        return editor.ToggleBlockComments(rules.open, rules.close, syntax.commentStyleLast, rules.blockNewLine, !block);
    return true;
}
