// Adapted from Notepad4 89b8b36 EditAutoC.cpp: language keyword sources.
// Copyright and BSD 3-Clause license: licenses/Notepad4.txt.
#include "editor/completion_keywords.h"
#include "editor/completion_candidates.h"
#include "editor/completion_styles.h"
#include "editor/generated/completion_constants.h"
#include "syntax/syntax_catalog.h"
#include <SciLexer.h>
#include <LaTeXInput.h>
#include <array>
#include <span>

namespace {
#include "editor/completion_extra_words.h"
#include "editor/generated/apache_completion.h"
#include "syntax/generated/css_scheme_data.h"
#include "syntax/generated/vbs_scheme_data.h"
#include "syntax/generated/php_scheme_data.h"

static constexpr bool IsCppCommentStyle(int style) noexcept {
    return style == SCE_C_COMMENT || style == SCE_C_COMMENTLINE || style == SCE_C_COMMENTDOC ||
           style == SCE_C_COMMENTLINEDOC || style == SCE_C_COMMENTDOC_TAG || style == SCE_C_COMMENTDOC_TAG_XML;
}

void AddList(CompletionCandidates& words, const SyntaxDefinition& syntax, size_t index) {
    if (index < syntax.keywords.size()) words.AddKeywords(syntax.keywords[index].text);
}
const NP2_KEYWORDS* ExtraWordsFor(const SyntaxDefinition& definition) {
    using enum SyntaxLanguage;
    if (definition.original.schemeId == OriginalScheme_CPP) return &kwDoxyDoc;
    if (definition.language == Xsd) return &kwXmlSchema;
    if (definition.language == Xslt) return &kwXmlStylesheet;
    if (definition.language == Plist) return &kwPList;
    if (definition.language == ApacheConfig) return &kwApache;
    return nullptr;
}

// Bind the pinned generated rules to their syntax and prefix observations.
// Keeping this host private leaves the generated declaration/data unchanged.
class SpecialKeywords final {
    const SyntaxDefinition& definition_;
    const SpecialCompletionContext& settings_;
    const NP2_KEYWORDS* ExtraWords() const { return ExtraWordsFor(definition_); }
    bool IsDocWordChar(unsigned ch) const { return CompletionStyleContains(settings_.styles.wordCharacters, ch); }
    using AddWordResult = SpecialCompletionResult;
    static constexpr auto AddWordResult_None = SpecialCompletionResult::Continue;
    static constexpr auto AddWordResult_Finish = SpecialCompletionResult::Finish;
    static constexpr auto AddWordResult_IgnoreLexer = SpecialCompletionResult::IgnoreLexer;

public:
    SpecialKeywords(const SyntaxDefinition& definition, const SpecialCompletionContext& context)
        : definition_(definition), settings_(context) {}

#include "editor/generated/special_completion.h"
};
} // namespace

void AddCompletionKeywords(CompletionCandidates& words, const SyntaxDefinition& definition, int currentStyle) {
    auto add = [&](std::span<const SyntaxKeywords> groups) {
        for (const auto& group : groups)
            if (!(group.attributes & SyntaxKeywordAttribute::NoAutoComp)) words.AddKeywords(group.text);
    };
    if (definition.lexer != SCLEX_PHPSCRIPT) add(definition.keywords);
    if (const auto* extra = ExtraWordsFor(definition);
        extra && !(definition.lexer == SCLEX_CPP && !IsCppCommentStyle(currentStyle)))
        for (const char* group : *extra)
            words.AddKeywords(group);
    if (SyntaxSettingsLanguage(definition.language) == SyntaxLanguage::TypeScript)
        add(SyntaxFor(SyntaxLanguage::JavaScript).keywords);
    if (definition.lexer == SCLEX_HTML || definition.lexer == SCLEX_PHPSCRIPT) {
        if (currentStyle >= SCE_PHP_DEFAULT)
            add(phpLists);
        else if (currentStyle >= css_style(SCE_CSS_DEFAULT))
            add(cssLists);
        else if (currentStyle >= js_style(SCE_JS_DEFAULT))
            add(SyntaxFor(SyntaxLanguage::JavaScript).keywords);
        else if (currentStyle >= SCE_HB_DEFAULT)
            add(vbsLists);
    }
    if (definition.lexer == SCLEX_PHPSCRIPT || definition.lexer == SCLEX_JAVASCRIPT ||
        definition.lexer == SCLEX_MARKDOWN) {
        const auto& html = SyntaxFor(SyntaxLanguage::Html);
        for (const auto index : {0, 7, 8})
            AddList(words, html, index);
    }
}

SpecialCompletionResult AddSpecialCompletionKeywords(CompletionCandidates& words, const SyntaxDefinition& definition,
                                                     const SpecialCompletionContext& context) {
    return SpecialKeywords(definition, context)
        .AutoC_AddSpecWord(words, context.currentStyle, context.previousStyle, context.character,
                           context.previousCharacter);
}
