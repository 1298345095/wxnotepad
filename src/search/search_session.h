#pragma once

#include "search/search_history_edits.h"
#include <cstdint>
#include <ScintillaTypes.h>
#include <wx/string.h>
#include <optional>
#include <functional>
#include <string>
#include <vector>

class EditorControl;
struct NativeTextCopy;
class wxCommandEvent;

struct SearchOptions {
    bool matchCase = false;
    bool wholeWord = false;
    bool regularExpression = false;
    bool transformBackslashes = false;
    bool wildcardSearch = false;
    bool wordStart = false;
    bool boostRegex = true;
    bool dotAll = false;
    // Original timestamp templates use the built-in engine without POSIX grouping.
    bool legacyRegex = false;
    bool operator==(const SearchOptions&) const = default;
};

struct SearchRequest {
    wxString query;
    wxString replacement;
    SearchOptions options;
    bool wrapAround = true;
    bool bookmarkMatchedLines = false;
    bool closeAfterFind = false;
    bool closeAfterReplace = false;
    // The global checkbox changes immediately; the submitted engine above
    // changes only when a search/replace action collects the dialog options.
    bool preferBoostRegex = true;
};

enum class SearchDirection : uint8_t { Forward, Backward };
enum class FindStatus : uint8_t { Found, NotFound, InvalidPattern, EmptyQuery, Cancelled, Failed };
struct FindResult {
    FindStatus status;
    bool wrapped = false;
    intptr_t start = 0;
    intptr_t end = 0;
};
struct FindAllResult {
    FindStatus status;
    size_t count = 0;
};
struct ReplaceOneResult {
    bool changed = false;
    std::optional<FindResult> next;
    bool editFailed = false;
};
enum class ReplaceAllStatus : uint8_t {
    Completed,
    InvalidPattern,
    ExpansionFailed,
    EditFailed,
    RectangularSelection,
    ReadOnly
};
struct ReplaceAllResult {
    ReplaceAllStatus status;
    size_t count = 0;
    bool changed = false;
};

// Uses the real editor's matcher, selection and history. Positions are UTF-8 bytes.
class SearchSession final {
public:
    explicit SearchSession(EditorControl& editor, std::function<void()> onSeedChanged = {});
    const SearchRequest& Request() const { return request_; }
    void Configure(SearchRequest request);
    void SeedFindText(wxString query, SearchOptions options);
    std::optional<wxString> SelectionAsFindText(size_t maxBytes, bool selectWord = false);
    bool SaveSelectionAsFindText(bool selectWord);
    std::optional<FindResult> FindSelection(SearchDirection direction);
    FindResult Find(SearchDirection direction, bool extendSelection = false);
    void SetWrapConfirmation(std::function<bool(SearchDirection)> confirm);
    void RestoreHistory(std::vector<wxString> find, std::vector<wxString> replace, bool lastReplaceEmpty);
    void Remember(bool replacement, bool seeded = false);
    void ClearHistory(bool replacement);
    SearchHistoryEdits HistoryEdits() const { return historyEdits_; }
    void MarkHistorySaved() { historyEdits_ = {}; }
    const std::vector<wxString>& RecentFind() const { return recentFind_; }
    const std::vector<wxString>& RecentReplace() const { return recentReplace_; }
    bool LastReplaceEmpty() const { return lastReplaceEmpty_; }
    bool HasFindText() const { return hasFindText_; }
    bool ReplacementInitialized() const { return hasFindText_ && replacementInitialized_; }
    FindAllResult FindAll(bool selectAll = false);
    std::optional<size_t> MatchCount();
    ReplaceOneResult ReplaceOne();
    ReplaceOneResult ReplaceNext();
    ReplaceAllResult ReplaceAll();
    enum class SelectionRepair { PreserveDirection, AfterUndoGroup };
    ReplaceAllResult ReplaceInSelection(SelectionRepair repair = SelectionRepair::PreserveDirection);

private:
    EditorControl& editor_;
    std::function<void()> onSeedChanged_;
    SearchRequest request_;
    std::optional<std::string> QueryBytes() const;
    std::optional<NativeTextCopy> ReplacementBytes() const;
    std::vector<wxString> recentFind_;
    std::vector<wxString> recentReplace_;
    SearchHistoryEdits historyEdits_;
    bool lastReplaceEmpty_ = false;
    bool hasFindText_ = false;
    bool replacementInitialized_ = false;
    bool replacementPrepared_ = false;
    std::function<bool(SearchDirection)> confirmWrap_;
    Scintilla::FindOption SearchFlags() const;
    bool UsesRegex() const;
    void SelectMatch(const FindResult& match);
    FindResult FindTarget(intptr_t start, SearchDirection direction, bool allowWrap);
    ReplaceOneResult ReplaceOne(bool applyReplacement);
    ReplaceAllResult ReplaceRange(bool inSelection, SelectionRepair repair);
};
