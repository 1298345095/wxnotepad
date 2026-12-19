#include "settings/word_completion_io.h"
#include "settings/ini_preference_writer.h"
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
    // The original reads the section value directly. Quotes are completion
    // characters themselves, and an empty field keeps the default set.
    if (const auto field = document.FindValue("AutoCFillUpPunctuation", "Settings")) {
        const auto punctuation = field->Strip(wxString::both);
        if (!punctuation.empty()) completion.SetFillUpPunctuation(punctuation);
    }
    return completion;
}

void Write(IniDocument& document, const WordCompletionSettings& completion, const WordCompletionSettings* previous) {
    const WordCompletionSettings defaults;
    WordCompletionSettings stored;
    auto merged = completion;
    if (previous) {
        document.IndexValues();
        stored = Read(document);
        for (const auto field : {&WordCompletionSettings::completeOption, &WordCompletionSettings::fillUpMask,
                                 &WordCompletionSettings::completeScope, &WordCompletionSettings::scanWordScope}) {
            merged.*field = MergePreferenceFlags(completion.*field, previous->*field, stored.*field);
        }
    }
    const IniPreferenceWriter write{document, merged, defaults, previous, stored};
    write("AutoCompleteOption", &WordCompletionSettings::completeOption);
    document.WriteInt("AutoCompleteScope",
                      merged.completeScope | (merged.scanWordScope << WordCompletionLimits::ScanScopeShift),
                      WordCompletionLimits::DefaultScopes);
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
