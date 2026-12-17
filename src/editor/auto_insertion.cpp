#include "editor/editor_control.h"
#include "editor/ascii_character.h"
#include "editor/completion_escape.h"
#include "editor/default_word_character.h"
#include <SciLexer.h>
#include <optional>

namespace {
enum AutoInsertCharacter { Parenthesis, Brace, SquareBracket, AngleBracket, DoubleQuote, SingleQuote, Backtick, Comma };
bool CanCloseSingleQuote(EditorControl& editor, const CompletionStyles& styles, intptr_t position, int style) {
    if ((style == 0 && styles.lexer == SCLEX_VISUALBASIC) ||
        (style != 0 &&
         (style == styles.noneSingleQuotedStyle || (styles.lexer == SCLEX_HTML && style == SCE_HB_DEFAULT))))
        return false;
    const auto prefixByte = [&](intptr_t pos) {
        // All non-ASCII bytes are word characters here. Use the lead byte
        // so an ASCII-looking trail cannot stand in for punctuation or a prefix.
        return static_cast<int>(editor.Send(Scintilla::Message::GetCharAt, editor.NativeCharacterBoundary(pos, -1)));
    };
    const int previous = prefixByte(position - 2);
    if (!IsDefaultWordCharacter(previous))
        return styles.lexer != SCLEX_RUST && styles.lexer != SCLEX_REBOL && styles.lexer != SCLEX_VERILOG;
    if (!styles.characterPrefix) return false;
    const int previous2 = prefixByte(position - 3);
    if (!IsDefaultWordCharacter(previous2)) return CompletionStyleContains(styles.characterPrefixes, previous);
    if (styles.lexer == SCLEX_FORTRAN) return previous == '_';
    // Require a token boundary before a two-character prefix (menu8, attr).
    if (position > 3 && IsDefaultWordCharacter(prefixByte(position - 4))) return false;
    if (styles.lexer == SCLEX_CPP) return previous2 == 'u' && previous == '8';
    // LexPython::EnterPyStringState pairs a raw marker with one other prefix.
    return styles.lexer == SCLEX_PYTHON && ((Ascii::Lower(previous) == 'r') != (Ascii::Lower(previous2) == 'r')) &&
           CompletionStyleContains(styles.characterPrefixes, previous) &&
           CompletionStyleContains(styles.characterPrefixes, previous2);
}
bool IsEscapedInsertion(EditorControl& editor, const CompletionStyles& styles, intptr_t position) {
    using enum Scintilla::Message;
    const int previous = static_cast<int>(editor.Send(GetCharAt, position - 2));
    const int previousStyle = static_cast<int>(editor.Send(GetStyleIndexAt, position - 2));
    if (!previousStyle || !previous || previous != styles.escapeCharacterStart) return false;
    const int style = static_cast<int>(editor.Send(GetStyleIndexAt, position - 1));
    // Original IsEscapeCharOrFormatSpecifier(..., punctuation=true).
    if (style != 0 && styles.escapeCharacterStyle) {
        const bool embeddedEscape =
            (styles.lexer == SCLEX_PHPSCRIPT || styles.lexer == SCLEX_HTML) &&
            (previousStyle == js_style(SCE_JS_ESCAPECHAR) || previousStyle == css_style(SCE_CSS_ESCAPECHAR));
        if (previousStyle != styles.escapeCharacterStyle && !embeddedEscape) return false;
    }
    if (CompletionStyleContains(styles.rawStrings, previousStyle)) return false;
    return HasOddEscapeRun(editor, position - 2, previous);
}
bool InCharacterLiteral(const CompletionStyles& styles, int previousStyle, int nextStyle) {
    if (previousStyle == 0 || !styles.characterLiteralStyle) return false;
    if (previousStyle == styles.characterLiteralStyle && nextStyle == styles.characterLiteralStyle) return true;
    return styles.lexer == SCLEX_RUST && previousStyle == SCE_RUST_BYTE_CHARACTER &&
           nextStyle == SCE_RUST_BYTE_CHARACTER;
}
std::optional<AutoInsertCharacter> AutoInsertIndex(int ch) {
    switch (ch) {
    case '(':
        return Parenthesis;
    case '{':
        return Brace;
    case '[':
        return SquareBracket;
    case '<':
        return AngleBracket;
    case '"':
        return DoubleQuote;
    case '\'':
        return SingleQuote;
    case '`':
        return Backtick;
    case ',':
        return Comma;
    default:
        return std::nullopt;
    }
}
} // namespace

bool TypingAssistance::CanEncloseSelection(int ch, int mask) {
    // Editor::InsertCharacter wraps selected bytes only for brackets and
    // quotes. Angle brackets and commas are handled after typing.
    const auto index = AutoInsertIndex(ch);
    return index && *index != AngleBracket && *index != Comma && (mask & (1U << *index));
}

bool TypingAssistance::NeedsStylesBeforeInput(int ch) const {
    if (ch == '\n') return autoIndent_ && styles_.autoIndentWordStyle != 0;
    if (ch == '>') return completionSettings_.completeOption & WordCompletionOption::CloseTags;
    const auto index = AutoInsertIndex(ch);
    return index && (autoInsertMask_ & (1U << *index));
}

void TypingAssistance::SetAutoInsertMask(int mask) {
    autoInsertMask_ = mask;
    editor_.Send(Scintilla::Message::SetAutoInsertMask, mask);
}

bool EditorControl::IsOpenBraceMatched(intptr_t position, intptr_t startPosition) {
    using Scintilla::Message;
    constexpr intptr_t BraceLookAheadBytes = 4 * 1024;
    Send(Message::Colourise, 0, position + BraceLookAheadBytes);
    const auto match = Send(Message::BraceMatch, position, startPosition);
    return match >= 0 && Send(Message::GetStyleIndexAt, position) == Send(Message::GetStyleIndexAt, match) &&
           (position == 0 || Send(Message::BraceMatch, match, Send(Message::PositionBefore, position)) < 0);
}

// Port of Notepad4 89b8b36 EditAutoCloseBraceQuote and EditIsOpenBraceMatched.
// Called from the original core's character notification, after its insertion.
bool TypingAssistance::InsertMatchingCharacter(int ch) {
    using Scintilla::Message;
    const auto character = AutoInsertIndex(ch);
    if (!character) return false;
    const int index = *character;
    if (!(autoInsertMask_ & (1U << index))) return true;
    const auto position = editor_.Send(Message::GetCurrentPos);
    const int previous = static_cast<int>(editor_.Send(Message::GetCharAt, position - 2));
    const int next = static_cast<int>(editor_.Send(Message::GetCharAt, position));
    const int previousStyle = static_cast<int>(editor_.Send(Message::GetStyleIndexAt, position - 2));
    const int nextStyle = static_cast<int>(editor_.Send(Message::GetStyleIndexAt, position));
    const auto& styles = styles_;
    if (InCharacterLiteral(styles, previousStyle, nextStyle)) return true;
    if (ch != ',' && IsEscapedInsertion(editor_, styles, position)) return true;
    // Original GenerateAutoInsertMask(): matching ASCII closing character offsets.
    ch += (169U >> (2 * index)) & 3;
    if (index == SquareBracket && styles.lexer == SCLEX_SMALI) return true;
    if (index == AngleBracket && !CompletionStyleContains(styles.genericTypes, previousStyle)) return true;
    if (index == SingleQuote && !CanCloseSingleQuote(editor_, styles, position, previousStyle)) return true;
    if (index == Backtick && (styles.lexer == SCLEX_VERILOG || styles.lexer == SCLEX_VHDL)) return true;
    if (index == Comma) {
        ch = ' ';
        if (next == ' ' || next == '\t' || (previous == '\'' && next == '\'') || (previous == '"' && next == '"'))
            return true;
    }
    if (index < AngleBracket && editor_.IsOpenBraceMatched(position - 1, position)) return true;
    const char insertion[] = {static_cast<char>(ch), '\0'};
    const auto revision = editor_.DocumentRevision();
    editor_.Send(Message::ReplaceSel, 0, reinterpret_cast<intptr_t>(insertion));
    if (editor_.DocumentRevision() == revision) return true;
    const auto caret = index == Comma ? position + 1 : position;
    editor_.Send(Message::SetSel, caret, caret);
    if (index < AngleBracket) editor_.Send(Message::Colourise, 0, position + 1);
    return true;
}
