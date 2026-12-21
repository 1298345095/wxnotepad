#include "settings/search_settings.h"
#include "settings/original_settings.h"
#include "search/search_session.h"
#include <utility>

namespace {
constexpr int MatchCase = 4;
constexpr int WholeWord = 2;
constexpr int WordStart = 0x10;
constexpr int Regex = 0x20;
constexpr int PosixRegex = 0x40;
constexpr int Cxx11Regex = 0x80;
constexpr int DotAll = 0x100;
constexpr int TransformBackslashes = 8 << 10;
constexpr int WildcardSearch = 16 << 10;
constexpr int LastReplaceEmpty = 32 << 10;
constexpr int SearchMode = MatchCase | WholeWord | WordStart | Regex | PosixRegex | Cxx11Regex | DotAll |
                           TransformBackslashes | WildcardSearch;
constexpr int NoWrap = 4 << 4;
constexpr int BookmarkMatches = 8;
constexpr int CloseFind = 1 << 4;
constexpr int CloseReplace = 2 << 4;
} // namespace

int MergeSearchFlags(const OriginalSettings& current, const OriginalSettings& saved, int previousFlags, int storedFlags,
                     SearchHistoryEdits edits) {
    // The search engine and mode belong to the submitted query. A find-only
    // action leaves the last replacement (including an empty one) independent.
    int changed = current.findReplaceFlag ^ previousFlags;
    if (edits.find || (changed & SearchMode) || (!current.recentFind.empty() && current.recentFind != saved.recentFind))
        changed |= SearchMode;
    if (edits.HasReplacement() || (!current.recentReplace.empty() && current.recentReplace != saved.recentReplace))
        changed |= LastReplaceEmpty;
    return (current.findReplaceFlag & changed) | (storedFlags & ~changed);
}

void RestoreSearchSettings(SearchSession& search, const OriginalSettings& settings) {
    SearchRequest request;
    const int flags = settings.findReplaceFlag;
    request.options.matchCase = (flags & MatchCase) != 0;
    request.options.wholeWord = (flags & WholeWord) != 0;
    request.options.wordStart = (flags & WordStart) != 0;
    request.options.regularExpression = (flags & Regex) != 0;
    request.options.boostRegex = !request.options.regularExpression || (flags & Cxx11Regex) != 0;
    request.options.dotAll = (flags & DotAll) != 0;
    request.options.transformBackslashes = (flags & TransformBackslashes) != 0;
    request.options.wildcardSearch = (flags & WildcardSearch) != 0;
    request.wrapAround = (settings.findReplaceOption & NoWrap) == 0;
    request.bookmarkMatchedLines = (settings.findReplaceOption & BookmarkMatches) != 0;
    request.preferBoostRegex = (settings.findReplaceOption & FindReplaceOption_UseBoostRegex) != 0;
    request.closeAfterFind = (settings.findReplaceOption & CloseFind) != 0;
    request.closeAfterReplace = (settings.findReplaceOption & CloseReplace) != 0;
    search.Configure(std::move(request));
    search.RestoreHistory(settings.recentFind, settings.recentReplace, (flags & LastReplaceEmpty) != 0);
}

void CaptureSearchSettings(const SearchSession& search, OriginalSettings& settings) {
    const auto& request = search.Request();
    // Preserve unrelated original bits. The global checkbox preference and the
    // submitted engine flags can differ after toggling Boost without searching.
    auto& flags = settings.findReplaceFlag;
    flags &= ~(SearchMode | LastReplaceEmpty);
    const int regexFlags = Regex | (request.options.boostRegex ? Cxx11Regex : PosixRegex);
    flags |= (request.options.matchCase ? MatchCase : 0) | (request.options.wholeWord ? WholeWord : 0) |
             (request.options.wordStart ? WordStart : 0) | (request.options.dotAll ? DotAll : 0) |
             (request.options.regularExpression ? regexFlags : 0) |
             (request.options.transformBackslashes ? TransformBackslashes : 0) |
             (request.options.wildcardSearch ? WildcardSearch : 0) | (search.LastReplaceEmpty() ? LastReplaceEmpty : 0);
    settings.findReplaceOption =
        (settings.findReplaceOption &
         ~(NoWrap | BookmarkMatches | FindReplaceOption_UseBoostRegex | CloseFind | CloseReplace)) |
        (request.wrapAround ? 0 : NoWrap) | (request.bookmarkMatchedLines ? BookmarkMatches : 0) |
        (request.preferBoostRegex ? FindReplaceOption_UseBoostRegex : 0) | (request.closeAfterFind ? CloseFind : 0) |
        (request.closeAfterReplace ? CloseReplace : 0);
    settings.recentFind = search.RecentFind();
    settings.recentReplace = search.RecentReplace();
}
