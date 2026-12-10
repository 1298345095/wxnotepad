#include "settings/word_completion_io.h"
#include "settings/ini_preference_writer.h"
#include <algorithm>

namespace {
void WriteScopes(IniDocument& document, const WordCompletionSettings& values, const WordCompletionSettings* previous,
                 const WordCompletionSettings& stored) {
    const bool completeChanged = !previous || values.completeScope != previous->completeScope;
    const bool scanChanged = !previous || values.scanWordScope != previous->scanWordScope;
    if (!completeChanged && !scanChanged &&
        (values.completeScope != stored.completeScope || values.scanWordScope != stored.scanWordScope))
        return;
    // The two independently editable scopes share one INI key.
    const int completeScope = completeChanged ? values.completeScope : stored.completeScope;
    const int scanScope = scanChanged ? values.scanWordScope : stored.scanWordScope;
    document.WriteInt("AutoCompleteScope", completeScope | (scanScope << WordCompletionLimits::ScanScopeShift),
                      WordCompletionLimits::DefaultScopes);
}
} // namespace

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

void Write(IniDocument& document, const WordCompletionSettings& completion, const WordCompletionSettings* previous) {
    const WordCompletionSettings defaults;
    WordCompletionSettings stored;
    if (previous) {
        document.IndexValues();
        stored = Read(document);
    }
    const IniPreferenceWriter write{document, completion, defaults, previous, stored};
    write("AutoCompleteOption", &WordCompletionSettings::completeOption);
    WriteScopes(document, completion, previous, stored);
    write("AutoCScanWordsTimeout", &WordCompletionSettings::scanWordsTimeout);
    write("AutoCIgnoreCase", &WordCompletionSettings::ignoreCase);
    write("LaTeXInputMethod", &WordCompletionSettings::latexInputMethod);
    write("AutoCVisibleItemCount", &WordCompletionSettings::visibleItemCount);
    write("AutoCMinWordLength", &WordCompletionSettings::minWordLength);
    write("AutoCMinNumberLength", &WordCompletionSettings::minNumberLength);
    write("AutoCFillUpMask", &WordCompletionSettings::fillUpMask);
    write("AutoCFillUpPunctuation", &WordCompletionSettings::fillUpPunctuation);
}
} // namespace WordCompletionIO
