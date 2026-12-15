#include "editor/occurrence_marking.h"
#include <utility>
#include "editor/bookmarks.h"
#include "editor/editor_ids.h"
#include "editor/editor_core.h"
#include "editor/search_boundaries.h"
#include "editor/platform/utf8_scalar.h"
#include <ScintillaStructures.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <string_view>

// Adapted from Notepad4 89b8b36, Edit.cpp::EditMarkAll and EditEncoding.cpp.
// BSD-3-Clause; see licenses/Notepad4.txt.

namespace {
using Scintilla::Message;
constexpr unsigned Multiline = 0x1000;
constexpr unsigned Bookmark = 0x2000;
constexpr unsigned SelectMatches = 0x4000;
constexpr unsigned FromFindAll = 0x8000;
constexpr unsigned SearchForLineEnd = 0x10000;
constexpr intptr_t MeasuredSize = 1024 * 1024;
constexpr double TimeSlot = 100;

// Pinned EditEncoding.cpp::IsStringCaseSensitiveW and its Unicode 17 table.
// This optimization also preserves Start's unchanged-query/bookmark semantics.
constexpr std::array<uint8_t, 304> CaseSensitivityIndex = {
    0,  0,   0, 0,  144, 145, 0,   0,  0,  0,  0, 0,  146, 147, 0,  0,  1,  0,  0,  2,  0,  0,  0,  0,  148, 0,
    0,  0,   3, 4,  5,   6,   0,   7,  0,  0,  8, 0,  75,  76,  0,  0,  0,  77, 9,  10, 0,  0,  0,  0,  0,   0,
    0,  0,   0, 0,  0,   0,   0,   0,  0,  0,  0, 0,  0,   0,   0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,   0,
    0,  0,   0, 0,  0,   0,   0,   0,  0,  0,  0, 0,  0,   0,   0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,   0,
    0,  214, 0, 0,  0,   0,   149, 0,  0,  0,  0, 0,  0,   0,   0,  0,  0,  0,  0,  78, 0,  0,  0,  79, 0,   0,
    0,  0,   0, 8,  48,  49,  0,   0,  0,  0,  0, 8,  8,   50,  0,  0,  0,  0,  51, 49, 0,  0,  0,  0,  0,   52,
    53, 0,   0, 0,  8,   8,   8,   8,  54, 8,  8, 8,  50,  8,   55, 56, 8,  57, 58, 59, 0,  60, 53, 8,  61,  0,
    0,  0,   0, 0,  0,   0,   0,   62, 8,  63, 8, 8,  8,   64,  8,  8,  8,  65, 8,  66, 0,  0,  0,  0,  0,   0,
    0,  0,   8, 67, 68,  0,   0,   0,  0,  69, 8, 70, 71,  72,  73, 74, 0,  0,  75, 76, 8,  8,  0,  0,  77,  0,
    0,  0,   0, 0,  0,   0,   0,   2,  2,  0,  0, 0,  0,   0,   8,  8,  78, 0,  0,  76, 79, 68, 0,  0,  0,   80,
    81, 82,  0, 0,  0,   0,   0,   0,  8,  83, 8, 83, 0,   0,   76, 84, 85, 0,  0,  0,  0,  0,  0,  0,  0,   8,
    8,  0,   0, 0,  8,   8,   0,   86, 87, 0,  8, 8,  88,  0,   0,  0,  0,  0,
};
constexpr std::array<uint32_t, 89> CaseSensitivityMask = {
    0x00000000U, 0x00000000U, 0x07fffffeU, 0x07fffffeU, 0x00000000U, 0x00200000U, 0xff7fffffU, 0xff7fffffU, 0xffffffffU,
    0xfeffffffU, 0xffffffffU, 0xffffffffU, 0xffffdfffU, 0xb3fff3ffU, 0xfffffff0U, 0xffffffffU, 0xffffffffU, 0xfc0ffffdU,
    0x1adfffffU, 0x20269f7bU, 0x60041f8dU, 0x50000000U, 0x00000000U, 0x00000000U, 0x00081583U, 0x00020000U, 0x00000024U,
    0xb8cf0000U, 0xffffd740U, 0xfffffffbU, 0xffe3ffffU, 0xefbfffffU, 0xffffffffU, 0xffffffffU, 0xffffffffU, 0xffffffffU,
    0xfffffc03U, 0xffffffffU, 0xffffffffU, 0xffffffffU, 0xffffffffU, 0xfffeffffU, 0x007fffffU, 0xfffffffeU, 0x000000ffU,
    0x00000000U, 0x00000000U, 0x00000000U, 0xffff20bfU, 0xe7ffffffU, 0x3f3fffffU, 0xffff07ffU, 0x22000000U, 0x00004000U,
    0x4fffffffU, 0xaaff3f3fU, 0x3fffffffU, 0x5fdfffffU, 0x0fcf1fdcU, 0x1fdc1fffU, 0x00040c40U, 0x00000018U, 0xffc00000U,
    0x000003ffU, 0xc06dffffU, 0x000c780fU, 0x000020bfU, 0x00003fffU, 0x0fffffffU, 0xfffcfffcU, 0xfe00ffffU, 0xffdf38ffU,
    0xffff7fffU, 0x1fffffffU, 0x00600000U, 0x00080000U, 0xffff0000U, 0x00f8007fU, 0x0000ffffU, 0xff0fffffU, 0xf7ff0000U,
    0xffb7f7ffU, 0x1bfbfffbU, 0x0007ffffU, 0xffff003fU, 0x0000003fU, 0xf9ffffffU, 0x000fffffU, 0x0000000fU,
};
bool CaseSensitiveSelection(std::string_view text) {
    // The Unicode table is indexed by scalars, including supplementary
    // letters that wxString iterates as separate UTF-16 units on Windows.
    while (!text.empty()) {
        const auto scalar = WindowsUtf8::ReadScalar(text);
        if (!scalar.valid) return true;
        text.remove_prefix(scalar.consumed);
        auto ch = scalar.value;
        if (ch < 0x600) {
            if ((CaseSensitivityMask[ch >> 5] >> (ch & 31)) & 1) return true;
        } else if (ch <= 0x1e943) {
            auto block = ch >> 8;
            unsigned index = CaseSensitivityIndex[block & 0x7f];
            block = index ^ (block >> 1);
            index &= ((block - 0x40) >> 8) & 0x3f;
            if (!index) continue;
            ch &= 0xff;
            index = CaseSensitivityIndex[120 + (index << 3) + (ch >> 5)];
            if ((CaseSensitivityMask[index] >> (ch & 31)) & 1) return true;
        }
    }
    return false;
}

void MarkRanges(EditorControl& editor, std::span<const OccurrenceRange> ranges, unsigned flags,
                intptr_t& bookmarkLine) {
    for (const auto& range : ranges) {
        using enum Scintilla::Message;
        if (!(flags & SelectMatches)) editor.Send(IndicatorFillRange, range.start, range.length);
        if (!(flags & Bookmark)) continue;
        auto line = editor.Send(LineFromPosition, range.start);
        const auto last = flags & Multiline ? editor.Send(LineFromPosition, range.start + range.length - 1) : line;
        line = std::max(line, bookmarkLine + 1);
        for (; line <= last; ++line)
            EditorBookmarks::Add(editor, line);
        bookmarkLine = last;
    }
}
} // namespace

bool EditorControl::SelectSearchMatches(std::span<const OccurrenceRange> matches, bool firstBatch) {
    if (matches.empty()) return true;
    const auto completed = core_->RunNativeOperation([&] {
        // Continue advances past each nonempty match and checks the selection
        // revision between slices. Earlier ranges cannot overlap this batch.
        for (const auto& match : matches) {
            const Scintilla::Internal::SelectionRange range(match.start + match.length, match.start);
            if (firstBatch) {
                Send(Message::ClearSelections);
                core_->sel.SetSelection(range);
                firstBatch = false;
            } else {
                core_->sel.AddSelectionWithoutTrim(range);
            }
        }
    });
    // Publish once per batch, including any ranges added before an allocation failure.
    Send(Message::SetMainSelection, core_->sel.Main());
    return completed;
}

OccurrenceMarking::OccurrenceMarking(EditorControl& editor) : editor_(editor), timer_(this) {
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        if (pending_) Continue();
    });
}

OccurrenceMarking::~OccurrenceMarking() {
    timer_.Stop();
}

void OccurrenceMarking::Reset(unsigned flags, std::string text, KeepMarks keep) {
    const bool hadResult = matchCount_ || pending_ || (flags_ & FromFindAll);
    timer_.Stop();
    if (keep == KeepMarks::None && matchCount_) {
        editor_.Send(Message::SetIndicatorCurrent, EditorIndicator::Occurrence);
        editor_.Send(Message::IndicatorClearRange, 0, editor_.Send(Message::GetLength));
    }
    if (keep != KeepMarks::All && (bookmarkLine_ >= 0 || bookmarkForFindAll_) && ((flags | flags_) & Bookmark) &&
        ((flags & (Bookmark | FromFindAll)) || !bookmarkForFindAll_))
        editor_.Send(Message::MarkerDeleteAll, EditorMarker::Bookmark);
    bookmarkRemoval_ = BookmarkRemoval::None;
    flags_ = flags;
    text_ = std::move(text);
    documentRevision_ = editor_.DocumentRevision();
    firstSelection_ = true;
    pending_ = false;
    ignoredSelection_.reset();
    incrementSize_ = 1;
    duration_ = 64;
    matchCount_ = 0;
    lastMatch_ = 0;
    stopPosition_ = 0;
    bookmarkLine_ = -1;
    if (hadResult) editor_.QueueStateChange(EditorStateChange::Matches);
}

void OccurrenceMarking::Clear() {
    Reset(0, {});
}

void OccurrenceMarking::Stop() {
    // Find All bookmarks survive ordinary selection changes, but ownership
    // must not follow the editor into a different document.
    Clear();
    bookmarkForFindAll_ = false;
}

void OccurrenceMarking::SetOptions(int options) {
    options_ = options;
    if (options & MarkOccurrenceOption_Enabled)
        MarkSelection(false);
    else
        Clear();
}

void OccurrenceMarking::IgnoreCurrentSelectionUpdate() {
    ignoredSelection_ = editor_.SelectionRevision();
}

void OccurrenceMarking::Update(Scintilla::Update updated) {
    using enum Scintilla::Update;
    // The pinned core reports edits as Text, including appends that leave
    // the current selection untouched.
    const bool changed = Scintilla::FlagSet(updated, Text | Content);
    if ((flags_ & FromFindAll) && documentRevision_ != editor_.DocumentRevision()) Clear();
    if (Scintilla::FlagSet(updated, Selection)) {
        // Overtype toggles also report Selection. Keep explicit results
        // until the selection really changes, even across repeated updates.
        if (ignoredSelection_ == editor_.SelectionRevision()) {
            if (!(flags_ & FromFindAll)) ignoredSelection_.reset();
            return;
        }
        ignoredSelection_.reset();
        if (!(options_ & MarkOccurrenceOption_Enabled)) return;
        if (!editor_.Send(Message::GetSelectionEmpty)) {
            MarkSelection(changed);
            return;
        }
        // The selected word can lie beyond the first slice. A zero count
        // does not mean the scan is finished.
        if (matchCount_ || pending_) Clear();
    } else if (changed && !text_.empty() && !(flags_ & FromFindAll)) {
        // A combined selection need not occur verbatim anywhere. An edit
        // outside the selected ranges can introduce its first match.
        MarkSelection(true);
    }
}

void OccurrenceMarking::MarkSelection(bool changed) {
    const auto start = editor_.Send(Message::GetSelectionStart);
    const auto end = editor_.Send(Message::GetSelectionEnd);
    if (start == end ||
        editor_.Send(Message::LineFromPosition, start) != editor_.Send(Message::LineFromPosition, end)) {
        Clear();
        return;
    }
    unsigned flags = (options_ & MarkOccurrenceOption_Bookmark) ? Bookmark : 0;
    if (options_ & MarkOccurrenceOption_WholeWord) {
        flags |= static_cast<unsigned>(std::to_underlying(Scintilla::FindOption::WholeWord));
        const auto wordEnd = editor_.Send(Message::WordEndPosition, start, true);
        if (wordEnd != end || !editor_.Send(Message::IsRangeWord, start, wordEnd)) {
            Clear();
            return;
        }
    }
    // Match the selected bytes directly. Clipboard text maps embedded NULs to spaces.
    auto text = editor_.SelectedBytes(std::nullopt, SelectionFormat::Binary);
    if (text.empty()) {
        Clear();
        return;
    }
    if ((options_ & MarkOccurrenceOption_MatchCase) || !CaseSensitiveSelection(text))
        flags |= static_cast<unsigned>(std::to_underlying(Scintilla::FindOption::MatchCase));
    // The main range is on one line, but other ranges and their copy
    // separators can span lines. Resume with the same overlap as Find All.
    if (text.find_first_of("\r\n") != std::string::npos) flags |= Multiline;
    Start(changed, flags, std::move(text));
}

void OccurrenceMarking::Start(bool changed, unsigned flags, std::string text) {
    const bool same = !changed && documentRevision_ == editor_.DocumentRevision() &&
                      flags == (flags_ & ~SearchForLineEnd) && text == text_;
    const bool restoreBookmarks =
        bookmarkRemoval_ != BookmarkRemoval::None && (flags & FromFindAll) && (flags & Bookmark);
    if (same && !(flags & SelectMatches) && !restoreBookmarks) return;
    // Reapply selections or missing bookmarks without discarding manual ones.
    Reset(flags, std::move(text), same ? KeepMarks::All : KeepMarks::None);
    // Only a scan that actually bookmarks a line can own the shared markers.
    // Count-only anchors, empty results and invalid patterns place none.
    if (!same) bookmarkForFindAll_ = false;
    if ((flags & static_cast<unsigned>(std::to_underlying(Scintilla::FindOption::RegExp))) && text_.size() == 1 &&
        (text_[0] == '^' || text_[0] == '$')) {
        matchCount_ = static_cast<size_t>(editor_.Send(Message::GetLineCount) - (text_[0] == '^' ? 1 : 0));
        editor_.QueueStateChange(EditorStateChange::Matches);
        return;
    }
    if ((flags & static_cast<unsigned>(std::to_underlying(Scintilla::FindOption::RegExp))) && text_.size() > 1 &&
        text_.back() == '$' && text_[text_.size() - 2] != '\\')
        flags_ |= SearchForLineEnd;
    Continue();
}

void OccurrenceMarking::FindAll(std::string text, Scintilla::FindOption flags, bool multiline, bool bookmarks,
                                bool selectAll) {
    using enum Scintilla::FindOption;
    // Deliver older selection changes before explicit results take ownership of
    // the shared marks. Paint may otherwise report them after Find All returns.
    editor_.FlushPendingUIUpdate();
    auto findFlags = static_cast<unsigned>(std::to_underlying(flags));
    if (!(findFlags & static_cast<unsigned>(std::to_underlying(RegExp | MatchCase))) && !CaseSensitiveSelection(text))
        findFlags |= static_cast<unsigned>(std::to_underlying(MatchCase));
    Start(false,
          findFlags | FromFindAll | (multiline ? Multiline : 0) | (bookmarks ? Bookmark : 0) |
              (selectAll ? SelectMatches : 0),
          std::move(text));
    if (flags_ & FromFindAll) IgnoreCurrentSelectionUpdate();
}

std::optional<size_t> OccurrenceMarking::FindAllCount() const {
    return flags_ & FromFindAll ? std::optional(matchCount_) : std::nullopt;
}

void OccurrenceMarking::Continue() {
    if (documentRevision_ != editor_.DocumentRevision()) {
        // A timer can precede paint. Let the pending edit restart automatic
        // marking before discarding the query from the previous revision.
        editor_.FlushPendingUIUpdate();
        if (documentRevision_ != editor_.DocumentRevision()) Clear();
        return;
    }
    // A timer can precede the next selection notification, and automatic
    // marking may be disabled. Never add matches to a newer selection.
    if (pending_ && (flags_ & SelectMatches) && pendingSelectionRevision_ != editor_.SelectionRevision()) {
        Clear();
        return;
    }
    using Clock = std::chrono::steady_clock;
    const auto begin = Clock::now();
    const auto previousCount = matchCount_;
    const bool wasPending = pending_;
    const auto length = editor_.Send(Message::GetLength);
    auto position = stopPosition_;
    // Boost expressions can consume arbitrarily many lines, including via an explicit
    // newline or character class when dot-all is off. Keep their complete matching
    // context; the time budget still yields between successive matches.
    const bool fullContext = (flags_ & std::to_underlying(Scintilla::FindOption::Cxx11RegEx)) != 0;
    auto limit =
        fullContext
            ? length
            : std::min(length, stopPosition_ + incrementSize_ * MeasuredSize + static_cast<intptr_t>(text_.size()));
    if (limit < length) {
        limit = editor_.Send(Message::PositionFromLine, editor_.Send(Message::LineFromPosition, limit) + 1);
        if (limit + MeasuredSize >= length) limit = length;
    }
    if (!fullContext && (flags_ & Multiline) && position > lastMatch_) {
        // A slice ends at a line boundary. Case folding can make the matching
        // document bytes longer than the query, but preserves its line breaks.
        // Counting both halves of CRLF only rescans one extra line per pair.
        const auto breaks = std::ranges::count(text_, '\n') + std::ranges::count(text_, '\r');
        const auto line = editor_.Send(Message::LineFromPosition, position);
        const auto first = editor_.Send(Message::PositionFromLine, std::max<intptr_t>(0, line - breaks));
        position = std::max(first, lastMatch_);
    }
    auto stop = position;
    std::array<OccurrenceRange, 240> ranges{};
    size_t index = 0;
    editor_.Send(Message::SetIndicatorCurrent, EditorIndicator::Occurrence);
    const auto mark = [this, &ranges, &index] {
        if (!index) return true;
        const auto batch = std::span(ranges).first(index);
        if (flags_ & SelectMatches) {
            if (!editor_.SelectSearchMatches(batch, firstSelection_)) {
                Clear();
                return false;
            }
            firstSelection_ = false;
            IgnoreCurrentSelectionUpdate();
        }
        // Clear All applies to the remaining slices too. Keep the original
        // query flags so a repeated Find All can restore its bookmarks.
        const auto flags = bookmarkRemoval_ == BookmarkRemoval::All ? flags_ & ~Bookmark : flags_;
        MarkRanges(editor_, batch, flags, bookmarkLine_);
        if (bookmarkLine_ >= 0 && (flags_ & FromFindAll)) bookmarkForFindAll_ = true;
        index = 0;
        return true;
    };
    // A background scan needs a clean search status, but must not erase
    // the result of the command that changed the selection or ran between slices.
    constexpr auto ok = std::to_underlying(Scintilla::Status::Ok);
    const auto previousStatus = wasPending || !(flags_ & FromFindAll) ? editor_.Send(Message::GetStatus) : ok;
    editor_.Send(Message::SetStatus, ok);
    const SearchBoundaries boundaries(editor_, flags_, text_);
    const auto searchFlags = boundaries.CandidateFlags(flags_);
    // Even an empty document needs one search to validate regexes and match empty assertions.
    for (;;) {
        Scintilla::TextToFindFull find{{position, limit}, text_.c_str(), static_cast<intptr_t>(text_.size()), {0, 0}};
        intptr_t found;
        if (const auto candidate = boundaries.FindNative(position, limit)) {
            find.chrgText = *candidate;
            found = candidate->cpMin;
        } else {
            found = editor_.Send(Message::FindTextFull, searchFlags, reinterpret_cast<intptr_t>(&find));
        }
        if (found < 0) {
            // A failed slice cannot establish a final count. Drop the
            // partial result instead of continuing at the next boundary.
            if (editor_.Send(Message::GetStatus) != std::to_underlying(Scintilla::Status::Ok)) {
                Clear();
                return;
            }
            stop = limit;
            break;
        }
        const auto count = find.chrgText.cpMax - found;
        const bool match = boundaries.Accepts(found, find.chrgText.cpMax);
        if (match) ++matchCount_;
        if (!count || !match) {
            if (found == length) {
                position = length;
                break;
            }
            position = editor_.Send(Message::PositionAfter, found);
            // Advancing over the last character still leaves an untested EOF assertion.
            if (position == length) continue;
        } else {
            if (index && found == ranges[index - 1].start + ranges[index - 1].length &&
                !(flags_ & (SelectMatches | Bookmark | SearchForLineEnd)))
                ranges[index - 1].length += count;
            else {
                ranges[index++] = {found, count};
                if (index == ranges.size() && !mark()) return;
            }
            position = find.chrgText.cpMax;
        }
        if (position >= limit || std::chrono::duration<double, std::milli>(Clock::now() - begin).count() >= TimeSlot)
            break;
    }
    if (!mark()) return;
    if (previousStatus != ok && editor_.Send(Message::GetStatus) == ok)
        editor_.Send(Message::SetStatus, previousStatus);
    stop = std::max(stop, position);
    pending_ = stop < length;
    if (pending_) {
        if (flags_ & SelectMatches) pendingSelectionRevision_ = editor_.SelectionRevision();
        const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
        const auto durationOne = MeasuredSize * elapsed / static_cast<double>(stop - stopPosition_);
        duration_ = std::max(0.25 * durationOne + 0.75 * duration_, 1.0);
        incrementSize_ = 1 + static_cast<int>(TimeSlot / duration_);
        timer_.StartOnce(1);
    }
    lastMatch_ = position;
    stopPosition_ = stop;
    if (!pending_ || !wasPending || previousCount != matchCount_) editor_.QueueStateChange(EditorStateChange::Matches);
}
