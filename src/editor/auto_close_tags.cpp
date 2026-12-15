// Adapted from Notepad4 89b8b36 EditAutoC.cpp::EditAutoCloseXMLTag.
#include "editor/editor_control.h"
#include "editor/html_tag.h"
#include <SciLexer.h>
#include <algorithm>
#include <array>

namespace {
constexpr intptr_t TagLookBackBytes = 511;
bool InsideQuotedAttribute(EditorControl& editor, intptr_t previous) {
    using enum Scintilla::Message;
    const auto style = editor.Send(GetStyleIndexAt, previous);
    if (style != SCE_H_DOUBLESTRING && style != SCE_H_SINGLESTRING) return false;
    // StyleBeforeInput supplies both quotes and their contents with the
    // same style. Only the closing quote follows another byte of that style.
    const char quote = style == SCE_H_DOUBLESTRING ? '"' : '\'';
    return editor.Send(GetCharAt, previous) != quote || editor.Send(GetStyleIndexAt, previous - 1) != style;
}

bool IsPreprocessorLine(EditorControl& editor, intptr_t position, int lexer) {
    using enum Scintilla::Message;
    const auto directive = [&](char prefix, int style) {
        const auto first = editor.Send(GetLineIndentPosition, editor.Send(LineFromPosition, position));
        return editor.Send(GetCharAt, first) == prefix && editor.Send(GetStyleIndexAt, first) == style;
    };
    switch (lexer) {
    case SCLEX_CPP:
        return directive('#', SCE_C_PREPROCESSOR);
    case SCLEX_INNOSETUP:
        return directive('#', SCE_INNO_PREPROCESSOR);
    case SCLEX_VERILOG:
        return directive('`', SCE_V_DIRECTIVE);
    default:
        return false;
    }
}
} // namespace

bool TypingAssistance::CloseTag() {
    using Scintilla::Message;
    const auto position = editor_.Send(Message::GetCurrentPos);
    const auto start = std::max<intptr_t>(0, position - TagLookBackBytes);
    const auto size = position - start;
    if (size < 3 || !(completionSettings_.completeOption & WordCompletionOption::CloseTags)) return false;
    const auto& styles = styles_;
    int currentStyle = static_cast<int>(editor_.Send(Message::GetStyleIndexAt, position));
    if (styles.angleBracketGeneric &&
        (currentStyle == 0 || currentStyle == styles.operatorStyle || currentStyle == styles.operatorStyle2))
        return false;
    if (IsPreprocessorLine(editor_, position, styles.lexer)) return false;
    const bool markup = styles.lexer == SCLEX_HTML || styles.lexer == SCLEX_PHPSCRIPT;
    if (markup && InsideQuotedAttribute(editor_, position - 2)) return true;
    std::array<char, TagLookBackBytes + 1> text{};
    for (intptr_t index = 0; index < size; ++index)
        text[index] = static_cast<char>(editor_.Send(Message::GetCharAt, start + index));
    if (text[size - 2] == '/') return false;
    intptr_t opening = size - 2;
    while (opening >= 0) {
        // Neither angle bracket in a quoted attribute delimits the outer tag.
        const char ch = text[opening];
        if ((ch == '<' || ch == '>') && (!markup || !InsideQuotedAttribute(editor_, start + opening))) {
            if (ch == '>') return false;
            break;
        }
        --opening;
    }
    if (opening < 0) return false;
    const auto style = editor_.Send(Message::GetStyleIndexAt, start + opening);
    if (markup && (style == SCE_H_CDATA || CompletionStyleContains(styles.comments, static_cast<unsigned>(style))))
        return true;
    if (style && (style == styles.operatorStyle || style == styles.operatorStyle2 ||
                  (markup && (style == js_style(SCE_JS_OPERATOR) || style == js_style(SCE_JS_OPERATOR2)))))
        return true;
    std::string tag;
    for (++opening; HtmlTag::IsNameCharacter(static_cast<unsigned char>(text[opening])); ++opening)
        tag += text[opening];
    if (tag.empty()) return false;
    // Never insert just the ASCII prefix of a name such as ns:元素.
    if (markup && static_cast<unsigned char>(text[opening]) >= 0x80) return false;
    if (!styles.xml && HtmlTag::IsVoid(tag)) return true;
    const auto insertion = "</" + tag + ">";
    editor_.Send(Message::ReplaceSel, 0, reinterpret_cast<intptr_t>(insertion.c_str()));
    editor_.Send(Message::SetSel, position, position);
    return true;
}
