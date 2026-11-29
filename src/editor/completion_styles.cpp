#include "editor/completion_styles.h"
#include "editor/default_word_character.h"
#include <SciLexer.h>

#include "editor/generated/completion_constants.h"
#include "editor/generated/completion_cache.h"

CompletionStyles CompletionStylesFor(const SyntaxDefinition& definition) {
    using enum SyntaxLanguage;
    CompletionStyles result;
    result.lexer = definition.lexer;
    result.language = definition.language;
    const auto& original = definition.original;
    result.angleBracketGeneric = (original.lexerAttributes & SyntaxLexerAttribute::AngleBracketGeneric) != 0;
    result.xml = SyntaxSettingsLanguage(definition.language) == Xml;
    result.operatorStyle = original.operatorStyle;
    result.operatorStyle2 = original.operatorStyle2;
    result.autoIndentWordStyle = original.autoIndentWordStyle;
    result.escapeCharacterStart = original.escapeCharacterStart;
    result.escapeCharacterStyle = original.escapeCharacterStyle;
    result.characterLiteralStyle = original.characterLiteralStyle;
    result.noneSingleQuotedStyle = original.noneSingleQuotedStyle;
    result.characterPrefix = (original.lexerAttributes & SyntaxLexerAttribute::CharacterPrefix) != 0;
    result.wordCharacters = DefaultWordCharacterMask;
    ApplyOriginalCompletionCache(result, original.schemeId);
    result.wordCharacters['.' >> 5] |= 1U << ('.' & 31);
    if (original.commentStyleMarker) result.comments[0] |= (1U << (original.commentStyleMarker + 1)) - 2;
    if (original.stringStyleLast) {
        for (int style = original.stringStyleFirst; style <= original.stringStyleLast; ++style)
            result.strings[style >> 5] |= 1U << (style & 31);
    }
    return result;
}
