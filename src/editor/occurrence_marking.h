#pragma once

#include "settings/original_settings_constants.h"
#include <cstdint>
#include <ScintillaTypes.h>
#include <wx/timer.h>
#include <optional>
#include <string>

class EditorControl;

struct OccurrenceRange {
    intptr_t start;
    intptr_t length;
};

// Original EditMarkAll: automatic marking, Find All and Select All share scan state.
class OccurrenceMarking final : public wxEvtHandler {
public:
    explicit OccurrenceMarking(EditorControl& editor);
    ~OccurrenceMarking() override;
    int Options() const { return options_; }
    void SetOptions(int options);
    void IgnoreCurrentSelectionUpdate();
    void Update(Scintilla::Update updated);
    void Clear();
    void Stop();
    void BookmarksRemoved(bool all) {
        if (all)
            bookmarkRemoval_ = BookmarkRemoval::All;
        else if (bookmarkRemoval_ == BookmarkRemoval::None)
            bookmarkRemoval_ = BookmarkRemoval::Some;
    }
    void FindAll(std::string text, Scintilla::FindOption flags, bool multiline, bool bookmarks, bool selectAll = false);
    std::optional<size_t> FindAllCount() const;
    size_t MatchCount() const { return matchCount_; }
    bool Pending() const { return pending_; }

private:
    EditorControl& editor_;
    wxTimer timer_;
    int options_ = MarkOccurrenceOption_Default;
    unsigned flags_ = 0;
    uint64_t documentRevision_ = 0;
    uint64_t pendingSelectionRevision_ = 0;
    std::string text_;
    size_t matchCount_ = 0;
    intptr_t lastMatch_ = 0;
    intptr_t stopPosition_ = 0;
    intptr_t bookmarkLine_ = -1;
    bool bookmarkForFindAll_ = false;
    enum class BookmarkRemoval : uint8_t { None, Some, All };
    BookmarkRemoval bookmarkRemoval_ = BookmarkRemoval::None;
    bool pending_ = false;
    bool firstSelection_ = true;
    std::optional<uint64_t> ignoredSelection_;
    int incrementSize_ = 1;
    double duration_ = 64;
    enum class KeepMarks { None, All };
    void Reset(unsigned flags, std::string text, KeepMarks keep = KeepMarks::None);
    void Start(bool changed, unsigned flags, std::string text);
    void MarkSelection(bool changed);
    void Continue();
};
