#pragma once

class CompletionCandidates;
struct CompletionStyles;
struct SyntaxDefinition;

// Observations at the current completion prefix, before the ordinary-style fallback.
struct SpecialCompletionContext {
    const CompletionStyles& styles;
    bool latexInputMethod;
    int currentStyle;
    int previousStyle;
    int character;
    int previousCharacter;
};

// Original special-keyword policy: keep ordinary sources, finish the special
// list, or search only document words after the special keyword list.
enum class SpecialCompletionResult { Continue, Finish, IgnoreLexer };

// Add language/dialect keywords in their original order. The candidate set owns
// matching and deduplication; these operations do not read or alter the editor.
void AddCompletionKeywords(CompletionCandidates& words, const SyntaxDefinition& definition, int currentStyle);
SpecialCompletionResult AddSpecialCompletionKeywords(CompletionCandidates& words, const SyntaxDefinition& definition,
                                                     const SpecialCompletionContext& context);
