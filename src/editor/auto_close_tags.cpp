// Adapted from Notepad4 89b8b36 EditAutoC.cpp::EditAutoCloseXMLTag.
#include "editor/platform/core_headers.h"
#include "editor/editor_control.h"
#include "editor/html_tag.h"
#include <Scintilla.h>
#include <SciLexer.h>
#include <LexerModule.h>
#include <algorithm>
#include <array>
#include <string_view>

namespace {
constexpr intptr_t TagLookBackBytes = 511;
bool IsAttributeString(intptr_t style) {
    return style == SCE_H_DOUBLESTRING || style == SCE_H_SINGLESTRING;
}

bool StartsPhpBlock(std::string_view text) {
    // SCE_H_QUESTION also marks XML processing instructions.
    return text.starts_with("<?=") || text.starts_with("<?php");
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

bool HtmlTag::HasPairedPhpOpeningTag(std::string_view text) {
    // Dialog input has no styles. Use the same lexer as the live editor
    // without touching the user's document or its undo history.
    if (!text.contains('>')) return false;
    Scintilla::Internal::Document input(Scintilla::DocumentOption::Default);
    input.SetUndoCollection(false);
    const auto length = input.InsertString(0, text);
    Scintilla::Internal::LexerInstance lexer(Lexilla::LexerModule::Find(SCLEX_PHPSCRIPT)->Create());
    lexer->Lex(0, length, SCE_H_DEFAULT, &input);
    for (auto pos = text.find_first_of("<>", 1); pos != text.npos; pos = text.find_first_of("<>", pos + 1)) {
        const auto style = input.StyleAt(pos);
        if (IsAttributeString(style) || style >= SCE_PHP_DEFAULT) continue;
        if (style == SCE_H_QUESTION) {
            if (text[pos] == '<' && !StartsPhpBlock(text.substr(pos))) return false;
            continue;
        }
        return text[pos] == '>' && style == SCE_H_TAG && text[pos - 1] != '/';
    }
    return false;
}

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
    std::array<char, TagLookBackBytes + 1> text{};
    for (intptr_t index = 0; index < size; ++index)
        text[index] = static_cast<char>(editor_.Send(Message::GetCharAt, start + index));
    const auto styleAt = [&](intptr_t index) { return editor_.Send(Message::GetStyleIndexAt, start + index); };
    // PHP temporarily interrupts the surrounding HTML style. Walk back over
    // complete blocks only, ignoring delimiter text inside PHP strings.
    const auto previous = [&](intptr_t index) {
        if (styles.lexer != SCLEX_PHPSCRIPT) return index - 1;
        auto prefix = std::string_view(text.data(), index);
        while (prefix.ends_with("?>") && styleAt(index - 1) == SCE_H_QUESTION) {
            auto begin = prefix.rfind("<?");
            while (begin != std::string_view::npos && styleAt(begin) != SCE_H_QUESTION)
                begin = prefix.substr(0, begin).rfind("<?");
            if (begin == std::string_view::npos) break;
            if (!StartsPhpBlock(prefix.substr(begin))) break;
            index = static_cast<intptr_t>(begin);
            prefix = prefix.substr(0, begin);
        }
        return index - 1;
    };
    intptr_t opening = previous(size - 1);
    if (opening < 0 || text[opening] == '/') return false;
    if (const auto style = styleAt(opening); markup && IsAttributeString(style)) {
        // Both quotes have the attribute style. Only a closing quote
        // follows another byte of that style in the surrounding HTML.
        const char quote = style == SCE_H_DOUBLESTRING ? '"' : '\'';
        const auto before = previous(opening);
        if (text[opening] != quote || before < 0 || styleAt(before) != style) return true;
        opening = before;
    }
    while (opening >= 0) {
        // Neither angle bracket in a quoted attribute delimits the outer tag.
        const char ch = text[opening];
        if ((ch == '<' || ch == '>') && (!markup || !IsAttributeString(styleAt(opening)))) {
            if (ch == '>') return false;
            break;
        }
        opening = previous(opening);
    }
    if (opening < 0) return false;
    const auto style = styleAt(opening);
    if (markup && (style == SCE_H_CDATA || CompletionStyleContains(styles.comments, static_cast<unsigned>(style))))
        return true;
    if (style && (style == styles.operatorStyle || style == styles.operatorStyle2 ||
                  (markup && (style == js_style(SCE_JS_OPERATOR) || style == js_style(SCE_JS_OPERATOR2)))))
        return true;
    std::string tag;
    for (++opening; HtmlTag::IsNameCharacter(static_cast<unsigned char>(text[opening])); ++opening)
        tag += text[opening];
    if (tag.empty()) return false;
    if (markup && !HtmlTag::CanCloseAfterName(static_cast<unsigned char>(text[opening]))) return false;
    if (!styles.xml && HtmlTag::IsVoid(tag)) return true;
    const auto insertion = "</" + tag + ">";
    editor_.Send(Message::ReplaceSel, 0, reinterpret_cast<intptr_t>(insertion.c_str()));
    editor_.Send(Message::SetSel, position, position);
    return true;
}
