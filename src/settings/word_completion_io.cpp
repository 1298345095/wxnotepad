#include "settings/word_completion_io.h"
#include "settings/ini_document.h"
#include <algorithm>

namespace WordCompletionIO {
WordCompletionSettings Read(const IniDocument& document) {
    WordCompletionSettings completion;
    completion.completeOption = document.ReadInt("AutoCompleteOption", completion.completeOption);
    const int scopes = document.ReadInt("AutoCompleteScope", WordCompletionLimits::DefaultScopes);
    completion.completeScope = scopes & WordCompletionLimits::ScopeMask;
    completion.scanWordScope = scopes >> WordCompletionLimits::ScanScopeShift;
    completion.scanWordsTimeout = std::max(document.ReadInt("AutoCScanWordsTimeout", completion.scanWordsTimeout),
                                           WordCompletionLimits::MinScanTimeoutMs);
    completion.ignoreCase = document.ReadBool("AutoCIgnoreCase", completion.ignoreCase);
    completion.latexInputMethod = document.ReadBool("LaTeXInputMethod", completion.latexInputMethod);
    completion.visibleItemCount = std::max(document.ReadInt("AutoCVisibleItemCount", completion.visibleItemCount),
                                           WordCompletionLimits::MinVisibleRows);
    completion.minWordLength =
        std::max(document.ReadInt("AutoCMinWordLength", completion.minWordLength), WordCompletionLimits::MinWordLength);
    completion.minNumberLength = std::max(document.ReadInt("AutoCMinNumberLength", completion.minNumberLength),
                                          WordCompletionLimits::MinNumberLength);
    completion.fillUpMask = document.ReadInt("AutoCFillUpMask", completion.fillUpMask);
    completion.SetFillUpPunctuation(document.ReadString("AutoCFillUpPunctuation", completion.fillUpPunctuation));
    return completion;
}

void Write(IniDocument& document, const WordCompletionSettings& completion, const WordCompletionSettings& defaults) {
    document.WriteInt("AutoCompleteOption", completion.completeOption, defaults.completeOption);
    document.WriteInt("AutoCompleteScope",
                      completion.completeScope | (completion.scanWordScope << WordCompletionLimits::ScanScopeShift),
                      WordCompletionLimits::DefaultScopes);
    document.WriteInt("AutoCScanWordsTimeout", completion.scanWordsTimeout, defaults.scanWordsTimeout);
    document.WriteBool("AutoCIgnoreCase", completion.ignoreCase, defaults.ignoreCase);
    document.WriteBool("LaTeXInputMethod", completion.latexInputMethod, defaults.latexInputMethod);
    document.WriteInt("AutoCVisibleItemCount", completion.visibleItemCount, defaults.visibleItemCount);
    document.WriteInt("AutoCMinWordLength", completion.minWordLength, defaults.minWordLength);
    document.WriteInt("AutoCMinNumberLength", completion.minNumberLength, defaults.minNumberLength);
    document.WriteInt("AutoCFillUpMask", completion.fillUpMask, defaults.fillUpMask);
    document.WriteString("AutoCFillUpPunctuation", completion.fillUpPunctuation, defaults.fillUpPunctuation);
}
} // namespace WordCompletionIO
