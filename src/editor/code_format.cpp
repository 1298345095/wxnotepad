// Adapted from Notepad4 89b8b36 Bridge.cpp: AddStyleSeparator, CodePretty and
// EditFormatCode. Original BSD 3-Clause notice: licenses/Notepad4.txt.
#include "editor/editor_control.h"
#include "editor/editor_core.h"
#include "editor/character_boundary.h"
#include "editor/default_word_character.h"
#include "editor/native_byte_runs.h"
#include "editor/selection_scope.h"
#include "syntax/syntax_catalog.h"
#include <Scintilla.h>
#include <SciLexer.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
enum {
    SpaceOption_None = 0,
    SpaceOption_IndentAfter = 1,
    SpaceOption_SpaceBefore = 2,
    SpaceOption_SpaceAfter = 4,
    SpaceOption_NewLineBefore = 8,
    SpaceOption_NewLineAfter = 16,
    SpaceOption_DanglingStmt = 32,
    SpaceOption_PushBrace = 64,
    SpaceOption_PopBrace = 128,
};

int AddStyleSeparator(const SyntaxDefinition& syntax, int ch, int chPrev, int style) noexcept {
    if ((style >= syntax.original.stringStyleFirst && style <= syntax.original.stringStyleLast) ||
        (syntax.lexer == SCLEX_JSON && (style == SCE_JSON_PROPERTYNAME)) ||
        (syntax.lexer == SCLEX_JAVASCRIPT && (style == SCE_JS_KEY || style == SCE_JS_OPERATOR_PF))) {
        return SpaceOption_None;
    }
    // a++ + ++b, a + +1, a-- - --b, a - -1
    if (ch == '+' || ch == '-') {
        if (style == SCE_CSS_OPERATOR2 && syntax.lexer == SCLEX_CSS) {
            // '+' and '-' inside math function requires space on both side
            return SpaceOption_SpaceBefore | SpaceOption_SpaceAfter;
        }
        if (ch == chPrev) {
            return SpaceOption_SpaceBefore;
        }
    }
    // var name; return .5; CSS property: 1 #1 .5 --name;
    if (IsDefaultWordCharacter(chPrev)) {
        if (IsDefaultWordCharacter(ch) || (ch == '-' && syntax.lexer == SCLEX_CSS)) {
            // TODO: improve CSS An+B when B is negative, https://www.w3.org/TR/css-syntax-3/#anb-microsyntax
            return SpaceOption_SpaceBefore;
        }
        if ((ch == '.' || ch == '$' || ch == '#') && style != syntax.original.operatorStyle &&
            style != syntax.original.operatorStyle2) {
            return SpaceOption_SpaceBefore;
        }
    }
    return SpaceOption_None;
}

bool StartsWithUnicodeLineSeparator(std::string_view text) {
    return text.starts_with("\xe2\x80\xa8") || text.starts_with("\xe2\x80\xa9");
}

// The JS lexer ends // only at CR or LF. It can miss a template opener
// after U+2028 or U+2029, leaving even later lines styled as ordinary code.
bool JavaScriptLineComment(int style) {
    return style == SCE_JS_COMMENTLINE || style == SCE_JS_COMMENTLINEDOC;
}

bool HasJavaScriptCommentBreak(std::string_view text, const auto& styleAt) {
    for (auto i = text.find('\xe2'); i != text.npos; i = text.find('\xe2', i + 1)) {
        if (StartsWithUnicodeLineSeparator(text.substr(i)) && JavaScriptLineComment(styleAt(i))) return true;
    }
    return false;
}

std::string_view JavaScriptLineTerminator(std::string_view text) {
    if (text.starts_with("\r\n")) return text.substr(0, 2);
    if (text.front() == '\r' || text.front() == '\n') return text.substr(0, 1);
    if (StartsWithUnicodeLineSeparator(text)) return text.substr(0, 3);
    return {};
}

bool CanEndJavaScriptStatement(int previous) {
    return std::string_view(";{([,:").find(static_cast<char>(previous)) == std::string_view::npos;
}

bool ContinuesJavaScriptOperator(char left, int right) {
    if (right == '=') return std::string_view("=!<>+-*/%&|^?").contains(left);
    if (right == left) return std::string_view("+-*<>&|?").contains(left);
    return (left == '=' && right == '>') || (left == '?' && right == '.');
}

bool KeepJavaScriptSpace(int previousStyle, int previous, int next, std::string_view left);
bool LineCommentStyle(int lexer, int style);

constexpr auto HexDigits = std::string_view("0123456789abcdefABCDEF");

size_t BracedIdentifierEscapeLength(std::string_view text) {
    constexpr auto prefix = std::string_view(R"(\u{)");
    if (!text.starts_with(prefix)) return 0;
    const auto end = text.find_first_not_of(HexDigits, prefix.size());
    if (end == std::string_view::npos || end == prefix.size() || text[end] != '}') return 0;
    return end + 1;
}

// A selection can leave the backslash or closing brace outside the
// formatter's buffer. Only restyle the selected part of the escape.
void RestoreJavaScriptEdgeEscape(EditorControl& editor, intptr_t start, intptr_t end, intptr_t cut,
                                 std::string& packed) {
    using enum Scintilla::Message;
    const auto line = editor.Send(LineFromPosition, cut);
    const auto first = editor.Send(PositionFromLine, line);
    const auto last = editor.Send(GetLineEndPosition, line);
    if (cut <= first || cut >= last) return;
    const auto* bytes = reinterpret_cast<const char*>(editor.Send(GetRangePointer, first, last - first));
    const std::string_view text(bytes, static_cast<size_t>(last - first));
    const auto slash = text.rfind('\\', cut - first - 1);
    if (slash == text.npos) return;
    const auto from = first + static_cast<intptr_t>(slash);
    const auto to = from + static_cast<intptr_t>(BracedIdentifierEscapeLength(text.substr(slash)));
    if (to <= cut || editor.Send(GetStyleIndexAt, from) < SCE_JS_IDENTIFIER) return;
    std::fill(packed.begin() + (std::max(start, from) - start), packed.begin() + (std::min(end, to) - start),
              SCE_JS_IDENTIFIER);
}

bool IsCssMathSign(int ch, int style) {
    return style == SCE_CSS_OPERATOR2 && (ch == '+' || ch == '-');
}

bool CssValuesWouldMerge(int previous, int previousStyle, int next) {
    // A comment alone can separate a condition keyword from '(' or a
    // number from a fraction. A tag such as h1 can still adjoin a class.
    if (next == '.') return previousStyle == SCE_CSS_NUMBER;
    // CSS identifiers can end in a hyphen or continue with an escape.
    return (IsDefaultWordCharacter(previous) || previous == '-') &&
           (IsDefaultWordCharacter(next) || next == '-' || next == '\\' || next == '(');
}

bool KeepCssSpace(int previous, int previousStyle, int next, int style) {
    // In SCSS and Less, joining the font or grid separator to a line
    // comment would move the start of the comment one slash to the left.
    if (previous == '/' && next == '/') return true;
    // A gap following an escaped space or punctuation can be a combinator.
    if (previousStyle == SCE_CSS_ESCAPECHAR) return true;
    // A comment can hide the other selector just outside the selection.
    // Retain an existing gap without adding one to div/**/.card.
    const auto blockComment = [](int token) {
        return token == SCE_CSS_COMMENTBLOCK || token == SCE_CSS_COMMENTBLOCKDOC;
    };
    if (blockComment(previousStyle) || blockComment(style)) return true;
    // Either side of a binary + or - may be outside a partial selection.
    if (IsCssMathSign(previous, previousStyle) || IsCssMathSign(next, style)) return true;
    // AddStyleSeparator cannot see the token outside a selection. Keep
    // separate values such as "1px solid" and "10px -2px" at either edge.
    if (CssValuesWouldMerge(previous, previousStyle, next)) return true;
    // Whitespace between simple selectors is itself a combinator. A comment
    // without surrounding whitespace does not introduce one.
    if (!(IsDefaultWordCharacter(previous) || previous == ')' || previous == ']' || previous == '*' ||
          previous == '&' || previous == '-'))
        return false;
    // In selector functions the lexer can style the type in a:hover
    // as a property. An escaped type name starts with a backslash.
    return next == '.' || next == '#' || next == '[' || next == '&' || next == '\\' ||
           (next == '*' && style == SCE_CSS_OPERATOR) || (next == ':' && style != SCE_CSS_OPERATOR) ||
           style == SCE_CSS_TAG || style == SCE_CSS_PROPERTY || style == SCE_CSS_UNKNOWN_PROPERTY;
}

enum class BlockCut { Outside, InOpener, AfterOpener, Body };

struct FormattingEdges {
    int before = -1;
    int beforeStyle = 0;
    int after = -1;
    int afterStyle = 0;
    BlockCut blockCut = BlockCut::Outside;
};

// The leading pipe of a no-namespace type selector belongs to the
// selector. Keep it distinct from the column combinator || and |=.
void RestoreCssNamespace(EditorControl& editor, intptr_t end, std::string& packed, size_t length,
                         FormattingEdges& edges) {
    const std::string_view text(packed.data() + length + 1, length);
    const auto typeFollows = [](int ch) { return IsDefaultWordCharacter(ch) || ch == '*' || ch == '-' || ch == '\\'; };
    for (auto i = text.find('|'); i != text.npos; i = text.find('|', i + 1)) {
        if ((i ? text[i - 1] : edges.before) == '|') continue;
        const int next = i + 1 < length ? static_cast<uint8_t>(text[i + 1]) : edges.after;
        if (packed[i] == SCE_CSS_OPERATOR && typeFollows(next)) packed[i] = SCE_CSS_TAG;
    }
    if (edges.after == '|' && !text.ends_with('|') && edges.afterStyle == SCE_CSS_OPERATOR &&
        typeFollows(static_cast<int>(editor.Send(Scintilla::Message::GetCharAt, end + 1))))
        edges.afterStyle = SCE_CSS_TAG;
}

// Outside strings the CSS lexer styles escaped whitespace and punctuation
// as trivia or operators. Restore those bytes before either formatter runs.
void RestoreCssEscapes(EditorControl& editor, intptr_t start, std::string& packed, size_t length,
                       FormattingEdges& edges) {
    using enum Scintilla::Message;
    const std::string_view text(packed.data() + length + 1, length);
    // A selection may cut through the escape or start after its terminator.
    // Recover the escape state just before the byte to the left of the cut.
    constexpr intptr_t maxHexDigits = 6;
    auto left = start > 0 ? start - 1 : 0;
    // CRLF counts as one terminator, even when the cut falls after LF.
    if (edges.before == '\n' && left > 0 && editor.Send(GetCharAt, left - 1) == '\r') --left;
    auto pos = left;
    while (pos > 0 && left - pos < maxHexDigits &&
           HexDigits.contains(static_cast<char>(editor.Send(GetCharAt, pos - 1))))
        --pos;
    auto digits = left - pos;
    const auto firstDigit = pos;
    while (pos > 0 && editor.Send(GetCharAt, pos - 1) == '\\' &&
           editor.Send(GetStyleIndexAt, pos - 1) == SCE_CSS_OPERATOR && !editor.IsNativeTrailByte(pos - 1))
        --pos;
    bool escaped = (firstDigit - pos) % 2 != 0;
    bool escapedCR = false;
    const auto restore = [&](int ch, int style, intptr_t position) {
        if (std::exchange(escapedCR, false) && ch == '\n') return SCE_CSS_ESCAPECHAR;
        if (escaped) {
            if (digits < maxHexDigits && HexDigits.contains(static_cast<char>(ch))) {
                ++digits;
                return style;
            }
            // The first space terminates a hex escape. A second space
            // separates selectors and must remain a distinct character.
            const bool lineBreak = digits && (ch == '\r' || ch == '\n' || ch == '\f');
            if ((style == SCE_CSS_DEFAULT && (ch == ' ' || ch == '\t' || lineBreak)) ||
                (!digits && (style == SCE_CSS_OPERATOR || style == SCE_CSS_OPERATOR2)))
                style = SCE_CSS_ESCAPECHAR;
            escapedCR = lineBreak && ch == '\r';
        }
        escaped = ch == '\\' && style == SCE_CSS_OPERATOR && !editor.IsNativeTrailByte(position);
        digits = 0;
        return style;
    };
    if (start > 0) edges.beforeStyle = restore(edges.before, edges.beforeStyle, start - 1);
    if (!escaped && !escapedCR && !text.contains('\\')) return;
    for (size_t i = 0; i < length; ++i)
        packed[i] = static_cast<char>(restore(text[i], packed[i], start + static_cast<intptr_t>(i)));
}

// A nested selector can continue across lines. Look only as far as the
// first rule boundary, ignoring punctuation inside comments and strings.
intptr_t CssRuleEnd(EditorControl& editor, intptr_t start) {
    using enum Scintilla::Message;
    const auto length = editor.Send(GetLength);
    while (start < length) {
        const auto limit = editor.Send(PositionFromLine, editor.Send(LineFromPosition, start) + 1);
        if (limit <= start) break;
        if (editor.Send(GetEndStyled) < limit) editor.Send(Colourise, start, limit);
        const auto* bytes = reinterpret_cast<const char*>(editor.Send(GetRangePointer, start, limit - start));
        const std::string_view line(bytes, static_cast<size_t>(limit - start));
        for (size_t pos = line.find_first_of("{};"); pos != line.npos; pos = line.find_first_of("{};", pos + 1)) {
            const auto boundary = start + static_cast<intptr_t>(pos);
            if (editor.Send(GetStyleIndexAt, boundary) == SCE_CSS_OPERATOR) return boundary + 1;
        }
        start = limit;
    }
    return length;
}

bool CssSelectorFunction(std::string_view before) {
    auto start = before.size();
    while (start && (IsDefaultWordCharacter(static_cast<uint8_t>(before[start - 1])) || before[start - 1] == '-'))
        --start;
    if (start == before.size()) return false;
    if (start && before[start - 1] == ':') return true;
    return std::ranges::equal(before.substr(start), std::string_view("selector"),
                              [](char ch, char lower) { return ch == lower || ch == lower - ('a' - 'A'); });
}

// Inside a block the CSS lexer can classify "a:hover" as a property and
// value. A following rule block distinguishes this from a declaration.
void RestoreCssPseudoClasses(EditorControl& editor, intptr_t end, std::string& packed, size_t length,
                             FormattingEdges& edges) {
    using enum Scintilla::Message;
    const std::string_view text(packed.data() + length + 1, length);
    if (edges.after != ':' && !text.contains(':')) return;
    bool selector = false;
    size_t parentheses = 0;
    const auto start = end - static_cast<intptr_t>(length);
    // In the backwards scan, wait for '(' to distinguish :is(a:hover)
    // from a media feature like (orientation:landscape).
    struct PendingColon {
        size_t depth;
        size_t offset;
    };
    std::vector<PendingColon> pending;
    std::string_view prefix;
    const auto inspect = [&](int ch, int style, int next, intptr_t position) {
        if (style != SCE_CSS_OPERATOR) return style;
        if (ch == '{' || ch == '}' || ch == ';') {
            selector = ch == '{';
            parentheses = 0;
            pending.clear();
        } else if (ch == ')') {
            ++parentheses;
        } else if (ch == '(' && parentheses) {
            if (!pending.empty() && pending.back().depth == parentheses) {
                const bool inSelector = CssSelectorFunction(prefix.substr(0, position));
                do {
                    const auto offset = pending.back().offset;
                    pending.pop_back();
                    if (inSelector) {
                        if (offset == length)
                            edges.afterStyle = SCE_CSS_PSEUDOCLASS;
                        else
                            packed[offset] = SCE_CSS_PSEUDOCLASS;
                    }
                } while (!pending.empty() && pending.back().depth == parentheses);
            }
            --parentheses;
        } else if (ch == ':' && selector && (IsDefaultWordCharacter(next) || next == '-' || next == '\\')) {
            if (!parentheses) return SCE_CSS_PSEUDOCLASS;
            if (prefix.empty())
                prefix = {reinterpret_cast<const char*>(editor.Send(GetRangePointer, 0, end)),
                          static_cast<size_t>(end)};
            pending.push_back({parentheses, static_cast<size_t>(position - start)});
        }
        return style;
    };
    // A partial selection can end in the space before the pseudo-class.
    if (edges.after >= 0) {
        const auto ruleEnd = CssRuleEnd(editor, end);
        if (ruleEnd > end + 1) {
            const auto tailLength = ruleEnd - end - 1;
            const auto* bytes = reinterpret_cast<const char*>(editor.Send(GetRangePointer, end + 1, tailLength));
            std::string_view suffix(bytes, static_cast<size_t>(tailLength));
            while (!suffix.empty()) {
                const auto pos = suffix.find_last_of("{};()");
                if (pos == suffix.npos) break;
                inspect(suffix[pos], static_cast<int>(editor.Send(GetStyleIndexAt, end + 1 + pos)), 0, end + 1 + pos);
                suffix = suffix.substr(0, pos);
            }
        }
        edges.afterStyle =
            inspect(edges.after, edges.afterStyle, static_cast<int>(editor.Send(GetCharAt, end + 1)), end);
    }
    int next = edges.after;
    for (size_t pos = length; pos > 0;) {
        --pos;
        const auto ch = static_cast<unsigned char>(text[pos]);
        packed[pos] = static_cast<char>(inspect(ch, packed[pos], next, start + pos));
        next = ch;
    }
    // The function name can be outside the selection.
    auto left = prefix.substr(0, start);
    while (!pending.empty()) {
        const auto pos = left.find_last_of("{};()");
        if (pos == left.npos) break;
        inspect(left[pos], static_cast<int>(editor.Send(GetStyleIndexAt, pos)), 0, pos);
        left = left.substr(0, pos);
    }
}

class PrettyFormatter {
public:
    PrettyFormatter(std::string& output, const SyntaxDefinition& syntax, const char* styledText, size_t textLength,
                    EditorControl& editor, NativeByteRuns::OrderedCopy& copied)
        : output(output), copied(copied), syntax(syntax), styledText(styledText), textLength(textLength),
          editor(editor), textBuffer(styledText + textLength + 1), stylePrev(styledText[0]), styleBefore(stylePrev) {
        eolWidth = static_cast<unsigned>(editor.Send(Scintilla::Message::GetEOLMode));
        eol >>= 8 * (eolWidth >> 1);
        eolWidth = (eolWidth == SC_EOL_CRLF) ? 2 : 1;
    }

    void Run(FormattingEdges edges, const auto& nativePair) {
        // A partial selection can start or end in the only gap separating
        // two tokens. Either or both tokens can be outside the range.
        const std::string_view styles(styledText, textLength);
        if (edges.before >= 0) {
            const auto first = styles.find_first_not_of('\0');
            const bool onlyGap = first == std::string_view::npos;
            const int next = onlyGap ? edges.after : static_cast<uint8_t>(textBuffer[first]);
            const int style = onlyGap ? edges.afterStyle : styledText[first];
            if (syntax.lexer == SCLEX_JAVASCRIPT || KeepCssSpace(edges.before, edges.beforeStyle, next, style))
                CopyGap(0, std::min(first, textLength));
            if (onlyGap) return;
            // The selection may start between the two bytes of ${.
            if (syntax.lexer == SCLEX_JAVASCRIPT && edges.before == '$' && edges.beforeStyle == SCE_JS_OPERATOR2 &&
                textBuffer[0] == '{' && styledText[0] == SCE_JS_OPERATOR2)
                chPrev = '$';
        }
        bool pendingBreak = false;
        bool cssSpace = false;
        size_t escapeEnd = 0;
        for (size_t offset = 0; offset < textLength; ++offset) {
            FlushFullBuffer();
            uint8_t style = styledText[offset];
            if (syntax.lexer == SCLEX_JAVASCRIPT && JavaScriptLineComment(style) &&
                StartsWithUnicodeLineSeparator({textBuffer + offset, textLength - offset})) {
                output.append(fmtbuf.data(), fmtlen);
                CopyGap(offset, textLength - offset);
                return;
            }
            // The lexer switches to operator and number styles inside
            // \u{...}. These braces belong to the name, not a block.
            if (syntax.lexer == SCLEX_JAVASCRIPT && style >= SCE_JS_IDENTIFIER && textBuffer[offset] == '\\')
                escapeEnd = offset + BracedIdentifierEscapeLength({textBuffer + offset, textLength - offset});
            if (offset < escapeEnd) style = SCE_JS_IDENTIFIER;
            if (style == 0) {
                // A line break can terminate return/yield or separate a prefix
                // operator from the preceding statement even without a semicolon.
                if (syntax.lexer == SCLEX_JAVASCRIPT && chPrev > ' ' && CanEndJavaScriptStatement(chPrev) &&
                    !JavaScriptLineTerminator({textBuffer + offset, textLength - offset}).empty())
                    pendingBreak = true;
                if (syntax.lexer == SCLEX_CSS) cssSpace = true;
                styleBefore = 0;
                continue;
            }
            const uint8_t ch = textBuffer[offset];
            int spaceOption = style <= syntax.original.commentStyleMarker ? CommentSpacing(ch, offset)
                                                                          : TransitionSpacing(style, ch, offset);
            unsigned operatorLen = 0;
            if (style == syntax.original.operatorStyle || style == syntax.original.operatorStyle2) {
                spaceOption = OperatorSpacing(spaceOption, style, ch, offset, operatorLen, edges);
                // A selection may stop inside a token such as => or >>>=.
                // Inspect the next byte without copying it into the result.
                if (syntax.lexer == SCLEX_JAVASCRIPT && offset + std::max(1u, operatorLen) == textLength &&
                    ContinuesJavaScriptOperator(textBuffer[textLength - 1], edges.after)) {
                    spaceOption &= ~SpaceOption_SpaceAfter;
                    if (ch == '?' && edges.after == '.') spaceOption &= ~SpaceOption_SpaceBefore;
                } else if (syntax.lexer == SCLEX_CSS && offset + 1 == textLength && edges.after == '=') {
                    // A truncated >= or ~= looks like a selector combinator.
                    if (ch == '>') spaceOption &= ~SpaceOption_SpaceAfter;
                    if (ch == '~') spaceOption &= ~(SpaceOption_SpaceBefore | SpaceOption_SpaceAfter);
                }
            }
            if (cssSpace) {
                if (KeepCssSpace(chPrevNonWhite, stylePrev, ch, style)) spaceOption |= SpaceOption_SpaceBefore;
                cssSpace = false;
            }
            if (pendingBreak) {
                spaceOption |= SpaceOption_NewLineBefore;
                pendingBreak = false;
            }
            EmitBefore(spaceOption);
            EmitCharacter(style, ch, offset, operatorLen, spaceOption);
            // Keep the lead byte as the previous token. A trail byte can
            // look like a brace, an operator or an unstyled backslash.
            if (nativePair(offset, ch)) {
                ++offset;
                copied.Copy(offset, output.size() + fmtlen);
                fmtbuf[fmtlen++] = textBuffer[offset];
            }
            EmitAfter(style, spaceOption);
            stylePrev = style;
            styleBefore = style;
        }
        if (fmtlen != 0) output += std::string_view{fmtbuf.data(), fmtlen};
        if (edges.after >= 0 && (syntax.lexer == SCLEX_JAVASCRIPT ||
                                 KeepCssSpace(chPrevNonWhite, stylePrev, edges.after, edges.afterStyle))) {
            auto last = styles.find_last_not_of('\0');
            if (last != styles.npos && nativePair(last, textBuffer[last])) ++last;
            size_t start = last == std::string_view::npos ? 0 : last + 1;
            // Whitespace belonging to an escape cannot stand in for the
            // descendant combinator at the end of a selection.
            if (syntax.lexer == SCLEX_CSS && stylePrev == SCE_CSS_ESCAPECHAR) {
                CopyGap(start, textLength - start);
                return;
            }
            // A semicolon or closing brace already emitted a newline. Keep
            // the original indentation without doubling that line break.
            const std::string_view tail(textBuffer + start, textLength - start);
            if (output.ends_with('\n') || output.ends_with('\r')) {
                const auto line = tail.find_first_of("\r\n");
                if (line == std::string_view::npos) return;
                start += line + JavaScriptLineTerminator(tail.substr(line)).size();
            } else if (output.ends_with(' ') && tail.find_first_of("\r\n") == std::string_view::npos) {
                return;
            }
            CopyGap(start, textLength - start);
        }
    }

private:
    void CopyGap(size_t start, size_t length) {
        if (length == 0) return;
        copied.Copy(start, output.size(), length);
        output.append(textBuffer + start, length);
    }

    static constexpr uint8_t braceObject = '{' + 1;
    static constexpr uint8_t braceTemplate = '{' + 2;
    static constexpr uint8_t bracketArray = '[' + 1;
    std::string& output;
    NativeByteRuns::OrderedCopy& copied;
    const SyntaxDefinition& syntax;
    const char* styledText;
    size_t textLength;
    EditorControl& editor;
    const char* textBuffer;
    std::array<char, 128> fmtbuf{};
    std::string braceStack = std::string(1, '\0'); // sentinel
    unsigned fmtlen = 0;
    uint32_t blockLevel = 0;
    uint32_t indentPrev = 0;
    uint8_t chPrev = 0;
    uint8_t chPrevNonWhite = 0;
    bool commentEndEOL = false;
    bool defaultCase = false;
    unsigned eol = '\r' | ('\n' << 8);
    unsigned eolWidth = 0;
    uint8_t braceTop = '\0';
    uint8_t stylePrev;
    uint8_t styleBefore;

    void FlushFullBuffer() {
        constexpr unsigned maxFmtLen = 128 - 4 - 4; // \r\n + 4 + \r\n
        if (fmtlen < maxFmtLen) return;
        // Keep the last character and EOL in the buffer.
        output += std::string_view{fmtbuf.data(), fmtlen - 4};
        memcpy(fmtbuf.data(), &fmtbuf[fmtlen - 4], 4);
        fmtlen = 4;
    }

    int CommentSpacing(uint8_t ch, size_t offset) {
        if (ch == '/' && (chPrev == '\n' || styleBefore == 0 || styleBefore > syntax.original.commentStyleMarker) &&
            textBuffer[offset + 1] == '/') {
            commentEndEOL = true; // fix indentation after comment line
        } else if (styledText[offset + 1] == 0 && (textBuffer[offset + 1] == '\n' || textBuffer[offset + 1] == '\r')) {
            commentEndEOL = true; // keep new line after block comment
            return SpaceOption_NewLineAfter;
        }
        return SpaceOption_None;
    }

    bool StartsCase(uint8_t style, uint8_t ch, size_t offset) const {
        return style == SCE_JS_WORD && syntax.lexer == SCLEX_JAVASCRIPT && (ch == 'c' || ch == 'd') &&
               (textBuffer[offset + 1] == 'a' || textBuffer[offset + 1] == 'e') &&
               (textBuffer[offset + 2] == 's' || textBuffer[offset + 2] == 'f');
    }

    int AfterParenthesis(uint8_t style, uint8_t ch) {
        if (syntax.lexer == SCLEX_JSON ||
            (stylePrev != syntax.original.operatorStyle && stylePrev != syntax.original.operatorStyle2))
            return SpaceOption_None;
        if (syntax.lexer == SCLEX_CSS) {
            if (ch == '+' || ch == '-' || (ch != ':' && style != SCE_CSS_OPERATOR))
                return SpaceOption_SpaceBefore; // CSS property: function() value; :not([class]):hover
        } else if (style != SCE_JS_OPERATOR && style != SCE_JS_OPERATOR2) {
            ++indentPrev; // if (), for (), while () statement
            return SpaceOption_NewLineBefore | SpaceOption_DanglingStmt;
        }
        return SpaceOption_None;
    }

    int TransitionSpacing(uint8_t style, uint8_t ch, size_t offset) {
        if (style == styleBefore) return SpaceOption_None;
        int spaceOption = AddStyleSeparator(syntax, ch, chPrev, style);
        if (syntax.lexer == SCLEX_JAVASCRIPT && styleBefore == 0 &&
            KeepJavaScriptSpace(stylePrev, chPrev, ch, {fmtbuf.data(), fmtlen}))
            spaceOption |= SpaceOption_SpaceBefore;
        if (StartsCase(style, ch, offset)) {
            defaultCase = true;
            spaceOption |= SpaceOption_NewLineBefore;
        }
        if (chPrev == ')') {
            spaceOption |= AfterParenthesis(style, ch);
        } else if ((stylePrev == SCE_CSS_AT_RULE && syntax.lexer == SCLEX_CSS) ||
                   (stylePrev == SCE_JS_WORD && syntax.lexer == SCLEX_JAVASCRIPT &&
                    (style <= SCE_JS_OPERATOR_PF || ch == '{' || ch == '[' || ch == '!' || ch == '~' ||
                     (ch == '(' && chPrev != 't')))) {
            spaceOption |= SpaceOption_SpaceBefore; // not set(), get();
        }
        return spaceOption;
    }

    int ColonSpacing() {
        int spaceOption = SpaceOption_SpaceAfter; // property: value
        if (syntax.lexer != SCLEX_JAVASCRIPT) return spaceOption;
        if (defaultCase && braceTop == '{') {
            defaultCase = false;
            spaceOption |= SpaceOption_NewLineAfter;
        } else if (stylePrev != SCE_JS_KEY && stylePrev != SCE_JS_LABEL &&
                   (stylePrev != SCE_JS_WORD || chPrev != 't')) {
            spaceOption |= SpaceOption_SpaceBefore; // ternary operator, not set: / get:
        }
        return spaceOption;
    }

    bool StartsObject() const {
        return chPrevNonWhite == '=' || chPrevNonWhite == '(' || chPrevNonWhite == ',' || chPrevNonWhite == '[' ||
               (chPrevNonWhite == ':' && (braceTop == braceObject || braceTop == bracketArray));
    }

    int OpenBraceSpacing(uint8_t style, uint8_t ch) {
        int spaceOption = SpaceOption_None;
        if (ch == '{' && (chPrev == ')' || syntax.lexer == SCLEX_CSS))
            spaceOption |= SpaceOption_SpaceBefore; // if (...){}, CSS: selector {rule}
        if (syntax.lexer != SCLEX_JAVASCRIPT) {
            if (ch == '{' || syntax.lexer == SCLEX_JSON)
                spaceOption |= SpaceOption_NewLineAfter | SpaceOption_IndentAfter;
            return spaceOption;
        }
        spaceOption |= SpaceOption_PushBrace;
        if (chPrev == '$' && style == styleBefore) {
            braceTop = braceTemplate; // ${}
        } else if (StartsObject()) {
            braceTop = ch + 1;
            spaceOption |= SpaceOption_NewLineAfter | SpaceOption_IndentAfter;
        } else {
            braceTop = ch;
            if (ch == '{') {
                spaceOption |= SpaceOption_NewLineAfter | SpaceOption_IndentAfter;
                if (stylePrev >= SCE_JS_IDENTIFIER) spaceOption |= SpaceOption_SpaceBefore;
            }
        }
        return spaceOption;
    }

    int CloseBraceSpacing(uint8_t ch) {
        int spaceOption = SpaceOption_None;
        if ((ch == '}' && braceTop != braceTemplate) ||
            (ch == ']' && (braceTop == bracketArray || syntax.lexer == SCLEX_JSON))) {
            spaceOption |= SpaceOption_NewLineBefore | SpaceOption_NewLineAfter;
            if (blockLevel > 0) --blockLevel;
        }
        if (syntax.lexer == SCLEX_JAVASCRIPT && static_cast<uint8_t>(ch - braceTop) < 3)
            spaceOption |= SpaceOption_PopBrace;
        return spaceOption;
    }

    int CssOperatorSpacing(uint8_t style, uint8_t ch, size_t offset, unsigned& operatorLen) const {
        const uint8_t chNext = textBuffer[offset + 1];
        if ((ch == '>' || ch == '<') && chNext == '=') {
            operatorLen = 2;
            return SpaceOption_SpaceBefore | SpaceOption_SpaceAfter;
        }
        // KeepCssSpace preserves explicit descendant combinators around
        // the nesting selector. Adding spaces here would split &[attr] or &&.
        if (style == SCE_CSS_OPERATOR2 || ch == '>' // child combinator
            || (ch == '~' && chNext != '=')         // subsequent-sibling combinator
            || (ch == '|' && chNext == '|')         // column combinator
            || (ch == '+' && styledText[offset + 1] != SCE_CSS_NUMBER &&
                styledText[offset + 1] != SCE_CSS_DIMENSION)) { // next-sibling combinator
            if (ch == '|') operatorLen = 2;
            return SpaceOption_SpaceAfter | (chPrev != '(' ? SpaceOption_SpaceBefore : 0); // :has(> img)
        }
        return ch == '!' ? SpaceOption_SpaceBefore : SpaceOption_None; // !important
    }

    int SignSpacing() const {
        // Detect unary / binary operator, similar to FollowExpression().
        if (stylePrev == SCE_JS_WORD) return SpaceOption_SpaceBefore;
        if (chPrevNonWhite == ')' || chPrevNonWhite == ']' ||
            (stylePrev >= SCE_JS_NUMBER && stylePrev <= SCE_JS_OPERATOR_PF) ||
            (stylePrev >= SCE_JS_IDENTIFIER && stylePrev <= SCE_JS_CONSTANT))
            return SpaceOption_SpaceBefore | SpaceOption_SpaceAfter;
        return SpaceOption_None;
    }

    int JsPunctuationSpacing(uint8_t ch, size_t offset, unsigned& operatorLen) const {
        uint8_t chNext = textBuffer[offset + 1];
        if (chNext == '=' || (ch != '!' && ch == chNext)) {
            operatorLen = 2;
            chNext = textBuffer[offset + 2];
            if (chNext == '=' || chNext == '>') {
                operatorLen = 3;
                if (chNext == '>' && textBuffer[offset + 3] == '=') operatorLen = 4;
            }
            return SpaceOption_SpaceBefore | SpaceOption_SpaceAfter;
        }
        if (ch == '+' || ch == '-') {
            return SignSpacing();
        } else if (ch == '*' && stylePrev == SCE_JS_WORD) {
            return SpaceOption_SpaceAfter; // yield*, function*
        } else if (ch != '!' && (ch != '?' || chNext != '.')) {
            if (ch == '=' && chNext == '>') operatorLen = 2;
            return SpaceOption_SpaceBefore | SpaceOption_SpaceAfter;
        }
        return SpaceOption_None;
    }

    int OtherOperatorSpacing(uint8_t style, uint8_t ch, size_t offset, unsigned& operatorLen) {
        if (syntax.lexer == SCLEX_JSON) return SpaceOption_None;
        if (syntax.lexer == SCLEX_CSS) return CssOperatorSpacing(style, ch, offset, operatorLen);
        if (ch == '(') {
            braceTop = '(';
            return SpaceOption_PushBrace;
        }
        if (ch == ')') return braceTop == '(' ? SpaceOption_PopBrace : SpaceOption_None;
        if (ch == '.' || ch == '~' || ch == '$') return SpaceOption_None;
        return JsPunctuationSpacing(ch, offset, operatorLen);
    }

    void RemoveTrailingNewline(uint8_t ch, int spaceOption) {
        // Joining punctuation to a line comment would comment it out.
        if (chPrev != '\n' || LineCommentStyle(syntax.lexer, stylePrev)) return;
        if (ch == ',' || ch == ')' || ch == ';' || ch == '=' || ch == ':' || (ch == '.' && syntax.lexer != SCLEX_CSS) ||
            ((ch == ']' || ch == '}') && chPrevNonWhite == ch - 2)) {
            // JavaScript punctuation following {}, [], or an empty pair.
            chPrev = '\0';
            fmtlen -= eolWidth;
            if ((spaceOption & SpaceOption_NewLineBefore) == 0) chPrev = fmtbuf[fmtlen - 1];
        }
    }

    bool OpensJsxChild(size_t offset, const FormattingEdges& edges) const {
        const int previousStyle = offset ? styledText[offset - 1] : edges.beforeStyle;
        const int previous = offset ? textBuffer[offset - 1] : edges.before;
        return previousStyle == SCE_JSX_TAG || previousStyle == SCE_JSX_TEXT ||
               (previousStyle == SCE_JS_OPERATOR2 && previous == '}');
    }

    int OperatorSpacing(int spaceOption, uint8_t style, uint8_t ch, size_t offset, unsigned& operatorLen,
                        const FormattingEdges& edges) {
        switch (ch) {
        case ':':
            spaceOption |= ColonSpacing();
            break;
        case ',':
            spaceOption |= syntax.lexer == SCLEX_JSON || braceTop == braceObject || braceTop == bracketArray
                               ? SpaceOption_NewLineAfter
                               : SpaceOption_SpaceAfter;
            break;
        case ';':
            spaceOption |= braceTop == '(' ? SpaceOption_SpaceAfter : SpaceOption_NewLineAfter;
            break;
        case '{':
            // Spaces before the opening brace and newlines after the
            // closing brace become JSX text. Use the interpolation stack.
            if (syntax.language == SyntaxLanguage::Jsx && style == SCE_JS_OPERATOR2 && OpensJsxChild(offset, edges)) {
                braceTop = braceTemplate;
                spaceOption = SpaceOption_PushBrace;
                break;
            }
            [[fallthrough]];
        case '[':
            spaceOption |= OpenBraceSpacing(style, ch);
            break;
        case '}':
        case ']':
            // The opening ${ can be outside a partial selection. A line
            // break after this unmatched } would become literal text.
            if (syntax.lexer == SCLEX_JAVASCRIPT && style == SCE_JS_OPERATOR2 && ch == '}' && !braceTop) break;
            spaceOption |= CloseBraceSpacing(ch);
            break;
        default:
            spaceOption |= OtherOperatorSpacing(style, ch, offset, operatorLen);
            break;
        }
        RemoveTrailingNewline(ch, spaceOption);
        if (spaceOption & SpaceOption_PushBrace) {
            braceStack.push_back(static_cast<char>(braceTop));
        } else if (spaceOption & SpaceOption_PopBrace) {
            braceStack.pop_back();
            braceTop = braceStack.back();
        }
        return spaceOption;
    }

    void EmitBefore(int spaceOption) {
        if (chPrev > ' ' || (syntax.lexer == SCLEX_CSS && stylePrev == SCE_CSS_ESCAPECHAR)) {
            if (spaceOption & SpaceOption_NewLineBefore) {
                chPrev = '\n';
                memcpy(&fmtbuf[fmtlen], &eol, 2);
                fmtlen += eolWidth;
            } else if (spaceOption & SpaceOption_SpaceBefore) {
                fmtbuf[fmtlen++] = ' ';
            }
        }
        if (chPrev != '\n') return;
        uint32_t count = (spaceOption & SpaceOption_DanglingStmt) ? indentPrev : blockLevel;
        indentPrev = count;
        char indent = '\t';
        if (!editor.Send(Scintilla::Message::GetUseTabs)) {
            indent = ' ';
            count *= static_cast<unsigned>(editor.Send(Scintilla::Message::GetTabWidth));
        }
        if (count != 0) {
            output += std::string_view{fmtbuf.data(), fmtlen};
            fmtlen = 0;
            output.append(count, indent);
        }
    }

    void EmitCharacter(uint8_t style, uint8_t ch, size_t& offset, unsigned operatorLen, int& spaceOption) {
        // Copy a CSS escape terminator verbatim, including a selected half
        // of CRLF. It must not trigger indentation or newline removal.
        const bool escapedBreak =
            syntax.lexer == SCLEX_CSS && style == SCE_CSS_ESCAPECHAR && (ch == '\r' || ch == '\n');
        if ((ch == '\r' || ch == '\n') && !escapedBreak) {
            spaceOption |= SpaceOption_NewLineAfter;
            if (ch == '\r' && textBuffer[offset + 1] == '\n') ++offset;
            return;
        }
        if (ch > ' ' && style > syntax.original.commentStyleMarker) chPrevNonWhite = ch;
        copied.Copy(offset, output.size() + fmtlen, std::max(1u, operatorLen));
        if (operatorLen > 1) {
            memcpy(&fmtbuf[fmtlen], textBuffer + offset, operatorLen);
            fmtlen += operatorLen;
            offset += operatorLen - 1;
            chPrevNonWhite = chPrev = fmtbuf[fmtlen - 1];
        } else {
            chPrev = escapedBreak ? '\r' : ch;
            fmtbuf[fmtlen++] = static_cast<char>(ch);
        }
    }

    void EmitAfter(uint8_t style, int spaceOption) {
        if (spaceOption & SpaceOption_NewLineAfter) {
            blockLevel += spaceOption & SpaceOption_IndentAfter;
            chPrev = '\n';
            // Don't add indentation inside comments and strings.
            if ((!commentEndEOL && style <= syntax.original.commentStyleMarker) ||
                (style >= syntax.original.stringStyleFirst && style <= syntax.original.stringStyleLast))
                chPrev = '\r';
            commentEndEOL = false;
            defaultCase = false;
            memcpy(&fmtbuf[fmtlen], &eol, 2);
            fmtlen += eolWidth;
        } else if (spaceOption & SpaceOption_SpaceAfter) {
            chPrev = ' ';
            fmtbuf[fmtlen++] = ' ';
        }
    }
};

bool EndsInJavaScriptEscape(std::string_view left) {
    // The lexer styles the closing brace of \u{...} as an operator. A
    // selection can start inside the escape, cutting off part of its prefix.
    if (left.empty()) return true;
    left.remove_suffix(1);
    const auto brace = left.find_last_not_of(HexDigits);
    if (brace == std::string_view::npos) return true;
    if (left[brace] != '{' || brace + 1 == left.size()) return false;
    constexpr auto prefix = std::string_view(R"(\u{)");
    left = left.substr(0, brace + 1);
    return left.size() < prefix.size() ? prefix.ends_with(left) : left.ends_with(prefix);
}

bool KeepJavaScriptSpace(int previousStyle, int previous, int next, std::string_view left) {
    // A unary sign must stay separate from a prefix increment or decrement.
    // The lexer styles ++ and -- separately from ordinary operators.
    if (previous == next && (next == '+' || next == '-')) return true;
    // Trivia also separates identifiers, prefix operators and the legacy
    // HTML comment opener. Either token may be outside a partial selection.
    const auto word = [](int ch) { return ch == '$' || IsDefaultWordCharacter(ch); };
    if ((word(next) || next == '\\') && (word(previous) || (previous == '}' && EndsInJavaScriptEscape(left))))
        return true;
    if (previous == '<' && next == '!') return true;
    if (previous == '!' && next == '-' && (left.size() < 2 || left.ends_with("<!"))) return true;
    if (previous == '/' && (next == '/' || next == '*')) return true;
    if (previousStyle == SCE_JS_NUMBER && previous >= '0' && previous <= '9' && next == '.') return true;
    return previousStyle == SCE_JS_REGEX && word(next);
}

bool JavaScriptCommentTag(int style) {
    return style >= SCE_JS_COMMENTTAGAT && style <= SCE_JS_TASKMARKER;
}

int FormattingEdgeStyle(EditorControl& editor, int lexer, intptr_t position) {
    // TODO markers and documentation tags have the same styles inside
    // both kinds of JavaScript comments. Find the enclosing comment.
    using enum Scintilla::Message;
    auto style = static_cast<int>(editor.Send(GetStyleIndexAt, position));
    if (lexer == SCLEX_JAVASCRIPT) {
        while (position > 0 && JavaScriptCommentTag(style))
            style = static_cast<int>(editor.Send(GetStyleIndexAt, --position));
    }
    return style;
}

bool BlockCommentStyle(int lexer, int style) {
    if (lexer == SCLEX_JSON) return style == SCE_JSON_BLOCKCOMMENT;
    if (lexer == SCLEX_CSS) return style == SCE_CSS_COMMENTBLOCK || style == SCE_CSS_COMMENTBLOCKDOC;
    return style == SCE_JS_COMMENTBLOCK || style == SCE_JS_COMMENTBLOCKDOC || JavaScriptCommentTag(style);
}

bool LineCommentStyle(int lexer, int style) {
    if (lexer == SCLEX_JSON) return style == SCE_JSON_LINECOMMENT;
    if (lexer == SCLEX_CSS) return style == SCE_CSS_COMMENTLINE || style == SCE_CSS_COMMENTLINEDOC;
    return JavaScriptLineComment(style) || JavaScriptCommentTag(style);
}

bool IsLineEnding(int ch) {
    return ch == '\r' || ch == '\n';
}

// A run of adjacent block comments can share a style. Consume each opener
// before looking for its closer: the star in /*/ cannot serve twice.
size_t UnclosedBlockStart(std::string_view run) {
    size_t start = 0;
    while (run.size() - start >= 2) {
        const auto close = run.find("*/", start + 2);
        if (close == run.npos) break;
        start = close + 2;
    }
    return start;
}

BlockCut BlockCutAt(EditorControl& editor, int lexer, intptr_t cut) {
    using enum Scintilla::Message;
    // Only a contiguous run of stars and slashes can make the delimiter
    // at the cut ambiguous. An ordinary comment byte is always in the body.
    const auto* bytes = reinterpret_cast<const char*>(editor.Send(GetRangePointer, 0, cut));
    auto start = cut;
    bool inBody = false;
    while (start > 0 && BlockCommentStyle(lexer, static_cast<int>(editor.Send(GetStyleIndexAt, start - 1)))) {
        const auto ch = bytes[start - 1];
        if (ch != '*' && ch != '/') {
            inBody = true;
            break;
        }
        --start;
    }
    if (start == cut) return BlockCut::Body;
    std::string_view run(bytes + start, static_cast<size_t>(cut - start));
    if (inBody) {
        const auto close = run.find("*/");
        if (close == run.npos) return BlockCut::Body;
        run.remove_prefix(close + 2);
    }
    switch (run.size() - UnclosedBlockStart(run)) {
    case 0:
        return BlockCut::Outside;
    case 1:
        return BlockCut::InOpener;
    case 2:
        return BlockCut::AfterOpener;
    default:
        return BlockCut::Body;
    }
}

// A comment crossing a selection edge must keep its delimiter.
// Adjacent comments can have the same style on both sides of the cut.
std::pair<size_t, size_t> CompressionBounds(std::string_view text, std::string_view styles, int lexer,
                                            FormattingEdges edges) {
    size_t first = 0;
    size_t limit = text.size();
    if (text.empty()) return {first, limit};
    const auto block = [lexer](int style) { return BlockCommentStyle(lexer, style); };
    const auto line = [lexer](int style) { return LineCommentStyle(lexer, style); };
    // JavaScript styles the interpreter directive as a line comment.
    // Keep its separator just like the end of a partially selected // line.
    const bool hashbang = lexer == SCLEX_JAVASCRIPT && edges.before < 0 && text.starts_with("#!");
    if (hashbang || (line(edges.beforeStyle) && !IsLineEnding(edges.before))) {
        const auto eol = text.find_first_of("\r\n");
        if (eol == text.npos) return {0, 0};
        first = eol + (text.substr(eol).starts_with("\r\n") ? 2 : 1);
    } else if (edges.blockCut != BlockCut::Outside) {
        if (edges.blockCut == BlockCut::Body && edges.before == '*' && text.front() == '/') {
            first = 1;
        } else if (const auto close = text.find("*/", edges.blockCut == BlockCut::InOpener ? 1 : 0);
                   close != text.npos) {
            first = close + 2;
        } else {
            // Removing comment text must neither split a delimiter nor
            // join the unselected edges into a new closing delimiter.
            if ((edges.before == '/' && text.front() == '*') || (text.back() == '*' && edges.after == '/') ||
                (edges.before == '*' && edges.after == '/'))
                return {0, 0};
            return {0, limit};
        }
    }
    if (line(edges.afterStyle) && !IsLineEnding(edges.after)) {
        // Stop at a previous line even if it has the same comment style.
        while (limit > first && !IsLineEnding(text[limit - 1]) && line(styles[limit - 1]))
            --limit;
    } else if (block(edges.afterStyle) && block(styles.back())) {
        while (limit > first && block(styles[limit - 1]))
            --limit;
        limit += UnclosedBlockStart(text.substr(limit));
    }
    return {first, limit};
}

std::string_view CompressCode(std::string& output, const char* styledText, size_t textLength,
                              const SyntaxDefinition& syntax, FormattingEdges edges,
                              NativeByteRuns::OrderedCopy& copied, const auto& nativePair) {
    const auto* textBuffer = styledText + textLength + 1;
    const std::string_view text(textBuffer, textLength);
    const auto [first, limit] = CompressionBounds(text, {styledText, textLength}, syntax.lexer, edges);
    if (first == limit) return text;
    // A separator in a+++b can grow the prefix before later gaps shrink it.
    // Keep the unread styles intact even when the output overtakes the input.
    output.reserve(textLength);
    if (first) {
        // An incomplete line comment or hashbang may already contain the
        // separator before the first byte the formatter will visit.
        if (syntax.lexer == SCLEX_JAVASCRIPT &&
            HasJavaScriptCommentBreak(text.substr(0, first), [&](size_t i) { return styledText[i]; }))
            return text;
        copied.Copy(0, 0, first);
        output += text.substr(0, first);
    }
    std::string_view pendingBreak;
    bool cssSpace = false;
    const auto emitBreak = [&] {
        copied.Copy(pendingBreak.data() - text.data(), output.size(), pendingBreak.size());
        output += pendingBreak;
        pendingBreak = {};
    };
    int chPrev = first ? text[first - 1] : 0;
    int stylePrev = static_cast<uint8_t>(styledText[first]);
    // Retained comment fragments still separate selectors and values.
    // Let KeepCssSpace see the comment on either side of the editable span.
    int tokenStyle = first ? edges.beforeStyle : SCE_JS_DEFAULT;
    const auto needsCssSpace = [&](int next, int style) {
        if (syntax.lexer != SCLEX_CSS || stylePrev > syntax.original.commentStyleMarker) return false;
        const auto previous = output.empty() ? edges.before : chPrev;
        const auto previousStyle = output.empty() ? edges.beforeStyle : tokenStyle;
        if (cssSpace) return KeepCssSpace(previous, previousStyle, next, style);
        // A removed comment can separate values even without whitespace.
        // It does not turn a compound selector such as a/**/.b into a descendant.
        return previousStyle > syntax.original.commentStyleMarker && style > syntax.original.commentStyleMarker &&
               CssValuesWouldMerge(previous, previousStyle, next);
    };
    const auto needsSeparator = [&](int next) {
        const auto previous = output.empty() ? edges.before : chPrev;
        return KeepJavaScriptSpace(output.empty() ? edges.beforeStyle : tokenStyle, previous, next, output);
    };
    for (size_t offset = first; offset < limit; ++offset) {
        const uint8_t style = styledText[offset];
        if (style <= syntax.original.commentStyleMarker) {
            if (syntax.lexer == SCLEX_JAVASCRIPT && JavaScriptLineComment(style) &&
                StartsWithUnicodeLineSeparator(text.substr(offset))) {
                if (!pendingBreak.empty()) emitBreak();
                copied.Copy(offset, output.size(), textLength - offset);
                output += text.substr(offset);
                return output;
            }
            // Removing a line terminator (even in a block comment) can change
            // automatic semicolon insertion. Delimiters with an unfinished
            // expression or an explicit semicolon allow the line break to go.
            if (syntax.lexer == SCLEX_JAVASCRIPT && pendingBreak.empty() &&
                (output.empty() ? edges.before >= 0 && !IsLineEnding(edges.before) : CanEndJavaScriptStatement(chPrev)))
                pendingBreak = JavaScriptLineTerminator(text.substr(offset));
            if (syntax.lexer == SCLEX_CSS && style == SCE_CSS_DEFAULT) cssSpace = true;
            stylePrev = style;
            continue;
        }
        const uint8_t ch = textBuffer[offset];
        constexpr uint8_t backslash = 0x5c;
        // Template tags can observe raw source through strings.raw.
        // JSX text and quoted attributes also treat the slash as data.
        const bool literal =
            syntax.lexer == SCLEX_JAVASCRIPT && (style == SCE_JS_TEMPLATELITERAL || style == SCE_JSX_TEXT ||
                                                 style == SCE_JSX_STRING_SQ || style == SCE_JSX_STRING_DQ);
        if (ch == backslash && !literal && style != syntax.original.escapeCharacterStyle) {
            const uint8_t next = textBuffer[offset + 1];
            if (next == '\n' || next == '\r') {
                offset += (next == '\r' && textBuffer[offset + 2] == '\n') ? 2 : 1;
                continue;
            }
        }
        const int spaceOption = style != stylePrev ? AddStyleSeparator(syntax, ch, chPrev, style) : SpaceOption_None;
        if (!pendingBreak.empty()) {
            emitBreak();
        } else if ((spaceOption & SpaceOption_SpaceBefore) || needsCssSpace(ch, style) ||
                   (syntax.lexer == SCLEX_JAVASCRIPT && stylePrev <= syntax.original.commentStyleMarker && offset &&
                    needsSeparator(ch))) {
            output += ' ';
        }
        cssSpace = false;
        tokenStyle = style;
        copied.Copy(offset, output.size());
        chPrev = ch;
        output += static_cast<char>(ch);
        if (nativePair(offset, ch)) {
            ++offset;
            copied.Copy(offset, output.size());
            output += textBuffer[offset];
        }
        if (spaceOption & SpaceOption_SpaceAfter) {
            chPrev = ' ';
            output += ' ';
        }
        stylePrev = style;
    }
    // A retained comment starts at the compression boundary even if it
    // falls inside the selection. Keep its slash separate from division.
    const int next = limit < textLength ? static_cast<uint8_t>(text[limit]) : edges.after;
    if (next >= 0) {
        if (!pendingBreak.empty())
            emitBreak();
        else if (needsCssSpace(next, edges.afterStyle) ||
                 (syntax.lexer == SCLEX_JAVASCRIPT && stylePrev <= syntax.original.commentStyleMarker &&
                  needsSeparator(next)))
            output += ' ';
    }
    if (limit < textLength) {
        copied.Copy(limit, output.size(), textLength - limit);
        output += text.substr(limit);
    }
    return output;
}

} // namespace

bool EditorControl::CanFormatCode(const SyntaxDefinition& syntax) {
    // Both formatters discard style zero. Without style storage this would
    // delete every byte, even when the selected scheme supports formatting.
    using enum Scintilla::Message;
    return (syntax.original.lexerAttributes & SyntaxLexerAttribute::CodePretty) &&
           !(Send(GetDocumentOptions) & std::to_underlying(Scintilla::DocumentOption::StylesNone)) &&
           Send(GetLexer) == syntax.lexer;
}

void EditorControl::FormatCode(CodeFormatting command, const SyntaxDefinition& syntax) {
    using enum Scintilla::Message;
    if (!CanFormatCode(syntax)) return;
    if (IsRectangularSelection(*this) && Send(GetSelectionEmpty)) return;
    auto start = Send(GetSelectionStart);
    auto end = Send(GetSelectionEnd);
    const bool wholeDocument = start == end;
    if (wholeDocument) {
        // An empty main caret can coexist with selected text in another range.
        if (IsWholeLineSelection(*this) || !Send(GetSelectionEmpty)) return;
        start = 0;
        end = Send(GetLength);
        if (!end) return;
    } else {
        AlignFormattingRange(*this, start, end);
    }
    try {
        // Include the first unselected byte even when it starts a new line.
        // Compress checks for a continuing block comment there, and CSS
        // distinguishes a pseudo-class from a property colon.
        const bool hasSuffix = end < Send(GetLength);
        const bool needNextStyle = command == CodeFormatting::Compress || syntax.lexer == SCLEX_CSS;
        const auto styleEnd =
            needNextStyle && hasSuffix ? Send(PositionFromLine, Send(LineFromPosition, end) + 1) : end;
        Send(Colourise, 0, styleEnd);
        if (syntax.lexer == SCLEX_JAVASCRIPT && start) {
            const auto* bytes = reinterpret_cast<const char*>(Send(GetRangePointer, 0, start));
            if (HasJavaScriptCommentBreak({bytes, static_cast<size_t>(start)},
                                          [&](size_t i) { return static_cast<int>(Send(GetStyleIndexAt, i)); }))
                return;
        }
        if (wholeDocument && core_->RangeContainsProtected(start, end)) return;
        std::string packed(2 * static_cast<size_t>(end - start) + 4, '\0');
        const Sci_TextRangeFull range{{start, end}, packed.data()};
        const auto textLength = static_cast<size_t>(Send(GetStyledTextFull, 0, reinterpret_cast<intptr_t>(&range)));
        const auto raw = RawNativeBytes();
        NativeByteRuns::OrderedCopy copied(*raw, start);
        const auto nativePair = [&](size_t offset, uint8_t ch) {
            return ch >= 0x80 && !raw->empty() && offset + 1 < textLength &&
                   IsNativeTrailByte(start + static_cast<intptr_t>(offset) + 1);
        };
        std::string output;
        std::string_view result;
        bool changed = false;
        FormattingEdges edges;
        if (syntax.lexer == SCLEX_JAVASCRIPT || syntax.lexer == SCLEX_CSS || command == CodeFormatting::Compress) {
            if (start > 0) {
                edges.before = static_cast<int>(Send(GetCharAt, start - 1));
                edges.beforeStyle = FormattingEdgeStyle(*this, syntax.lexer, start - 1);
            }
            if (hasSuffix) {
                edges.after = static_cast<int>(Send(GetCharAt, end));
                edges.afterStyle = FormattingEdgeStyle(*this, syntax.lexer, end);
            }
        }
        if (syntax.lexer == SCLEX_CSS) {
            RestoreCssEscapes(*this, start, packed, textLength, edges);
            RestoreCssNamespace(*this, end, packed, textLength, edges);
            RestoreCssPseudoClasses(*this, end, packed, textLength, edges);
        }
        if (command == CodeFormatting::Compress) {
            if (textLength && BlockCommentStyle(syntax.lexer, edges.beforeStyle) &&
                BlockCommentStyle(syntax.lexer, packed.front()))
                edges.blockCut = BlockCutAt(*this, syntax.lexer, start);
            result = CompressCode(output, packed.data(), textLength, syntax, edges, copied, nativePair);
            changed = result.size() < textLength;
        } else {
            if (syntax.lexer == SCLEX_JAVASCRIPT && !wholeDocument) {
                if (start > 0) RestoreJavaScriptEdgeEscape(*this, start, end, start, packed);
                if (hasSuffix) RestoreJavaScriptEdgeEscape(*this, start, end, end, packed);
            }
            PrettyFormatter(output, syntax, packed.data(), textLength, *this, copied).Run(edges, nativePair);
            changed = output.size() != textLength;
            result = output;
        }
        // The original deliberately compares lengths, including Pretty's equal-length no-op.
        if (changed) {
            if (wholeDocument) {
                Send(TargetWholeDocument);
                ReplaceTargetPreservingLines(result, std::move(copied.output));
            } else {
                ReplaceRangeAndSelect(start, end, result, std::move(copied.output));
            }
        }
    } catch (...) {
        // Original EditFormatCode ignores formatter/allocation exceptions.
        return;
    }
}
