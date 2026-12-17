#include "editor/native_byte_history.h"
#include "editor/native_byte_runs.h"
#include <algorithm>

namespace {
constexpr intptr_t PendingDropPosition = -1;

void Append(NativeByteRanges& output, intptr_t start, intptr_t end) {
    if (start == end) return;
    if (!output.empty() && output.back().end == start)
        output.back().end = end;
    else
        output.push_back({start, end});
}
} // namespace

NativeByteHistory::NativeByteHistory() : empty_(std::make_shared<const NativeByteRanges>()), current_(empty_) {
}

void NativeByteHistory::ExpectInsertion(intptr_t position, intptr_t length, NativeByteRanges ranges,
                                        const char* source) {
    if (ranges.empty()) return;
    // Enclosures and moves prepare the snapshot and its undo node before
    // deletion. DropAt resolves the final insertion position afterwards.
    if (expected_ && (expected_->position == position || expected_->position == PendingDropPosition) &&
        expected_->length == length && expected_->source == source && *expected_->ranges == ranges) {
        expected_->position = position;
        return;
    }
    if (!rangeInsertions_.empty()) {
        // The core has shifted the copied ranges past the opening delimiter.
        // Transfer them to the prepared snapshot at the live insertion point.
        auto& pending = rangeInsertions_.back();
        *pending.ranges = std::move(ranges);
        expected_.emplace(position, length, std::move(pending.ranges), source);
        reservedAction_ = std::move(pending.node);
        rangeInsertions_.pop_back();
    } else {
        expected_.emplace(position, length, std::make_shared<const NativeByteRanges>(std::move(ranges)), source);
    }
    active_ = true;
}

void NativeByteHistory::ReserveReplacement(intptr_t start, intptr_t end, bool collecting, const NativeTextCopy* moved) {
    if (end <= start) return;
    if (moved) ExpectInsertion(PendingDropPosition, static_cast<intptr_t>(moved->bytes.size()), moved->raw);
    // Even a plain suffix may move ahead of existing native ranges.
    if (!expected_ && (current_->empty() || (!moved && end >= current_->back().end))) return;
    // ReplaceTarget and ReplaceSel delete first. Reserve the insertion's byte
    // ranges and undo node while the original target is still intact.
    const auto first = std::ranges::lower_bound(*current_, start, {}, &NativeByteRange::start);
    const auto last = std::ranges::upper_bound(first, current_->end(), end, {}, &NativeByteRange::end);
    // A run crossing both boundaries leaves a piece on either side of
    // the replacement once a temporary separator splits it.
    const bool split = first != current_->begin() && (first - 1)->end > end;
    const auto remaining = current_->size() - static_cast<size_t>(last - first) + split;
    // An enclosing keystroke can already have reserved this copy before
    // inserting a temporary separator. Reuse its storage and Undo node.
    if (!reservedInsertion_) reservedInsertion_ = std::make_shared<NativeByteRanges>();
    reservedInsertion_->reserve(remaining + (expected_ ? expected_->ranges->size() : 0) + 1);
    if (collecting && expected_ && (reservedAction_.empty() || reservedAction_.mapped() != expected_->ranges)) {
        Actions prepared;
        prepared.emplace(0, expected_->ranges);
        reservedAction_ = prepared.extract(prepared.begin());
    }
}

void NativeByteHistory::ReserveEnclosure(intptr_t start, intptr_t end) {
    if (start >= end || current_->empty() || end >= current_->back().end) return;
    // Both plain insertions shift existing bytes. The first can split
    // one run, so the second may start with an additional range.
    const auto range = std::ranges::upper_bound(*current_, start, {}, &NativeByteRange::end);
    const bool split = range->start < start;
    reservedInsertion_ = std::make_shared<NativeByteRanges>();
    reservedInsertion_->reserve(current_->size() + 1);
    reservedSuffix_ = std::make_shared<NativeByteRanges>();
    reservedSuffix_->reserve(current_->size() + split + 1);
}

void NativeByteHistory::ReserveRangeEdits(size_t insertions) {
    // Padding and text at the same destination split at most one raw
    // range per row. Alternate snapshots so a tall rectangle only needs
    // storage for the current and next edit.
    for (auto& buffer : rangeBuffers_) {
        buffer = std::make_shared<NativeByteRanges>();
        buffer->reserve(current_->size() + insertions);
    }
}

size_t NativeByteHistory::RangeCount(intptr_t start, intptr_t end) const {
    if (start >= end) return 0;
    const auto first = std::ranges::upper_bound(*current_, start, {}, &NativeByteRange::end);
    const auto last = std::ranges::lower_bound(first, current_->end(), end, {}, &NativeByteRange::start);
    return static_cast<size_t>(last - first);
}

void NativeByteHistory::ReserveRangeDeletion(intptr_t start, intptr_t end) {
    const auto count = RangeCount(start, end);
    if (!count) return;
    auto removed = std::make_shared<NativeByteRanges>();
    removed->reserve(count);
    Actions prepared;
    prepared.emplace(0, removed);
    rangeDeletions_.emplace_back(std::move(removed), prepared.extract(prepared.begin()));
}

void NativeByteHistory::ReserveRangeCopy(NativeByteRanges& copy, intptr_t start, intptr_t end, bool collecting) {
    const auto count = RangeCount(start, end);
    if (!count) return;
    copy.reserve(count);
    auto ranges = std::make_shared<NativeByteRanges>();
    Actions prepared;
    if (collecting) prepared.emplace(0, ranges);
    rangeInsertions_.emplace_back(std::move(ranges), prepared.extract(0));
}

void NativeByteHistory::ReserveDeferredDeletion(intptr_t start, intptr_t end, intptr_t inserted, bool collecting) {
    // A prepared range batch already owns the deletion nodes. Taking
    // a snapshot here would pin the scratch buffer needed by the insert.
    if (rangeBuffers_.front()) return;
    if (current_->empty() || start >= current_->back().end) return;
    // An insertion before these bytes shifts them together. Removing a
    // later range leaves them in place. Both preserve the relative undo
    // ranges, but the action index is only known at deletion time.
    BeforeChange(0, collecting, false, false, false, start, end - start);
    if (expected_) next_->reserve(current_->size() + expected_->ranges->size() + 1);
    reservedDeletion_.emplace(start + inserted, end - start, std::move(next_), std::move(preparedAction_));
}

void NativeByteHistory::ReserveSeparatedReplacement(intptr_t start, intptr_t end, bool collecting,
                                                    bool separatorBefore) {
    if (start >= end) return;
    ReserveDeferredDeletion(start, end, separatorBefore ? 1 : 0, collecting);
    ReserveReplacement(start, end, collecting);
    if (current_->empty() || end >= current_->back().end) return;
    // Removing the temporary separator shifts the same trailing runs as
    // inserting the replacement. Neither edit may allocate after deletion.
    reservedCleanup_ = std::make_shared<NativeByteRanges>();
    reservedCleanup_->reserve(reservedInsertion_->capacity());
}

void NativeByteHistory::FinishSeparatedReplacement() {
    // A nested InsertDocumentCopy can finish its own insertion before
    // the caller removes the separator.
    reservedCleanup_.reset();
    FinishRangeEdits();
}

void NativeByteHistory::FinishRangeEdits() {
    // A virtual indentation rewrite can finish its own insertion while
    // the remaining destinations still need their prepared history.
    rangeBuffers_ = {};
    rangeDeletions_.clear();
    rangeInsertions_.clear();
    FinishInsertion();
}

void NativeByteHistory::FinishInsertion() {
    expected_.reset();
    reservedDeletion_.reset();
    reservedInsertion_.reset();
    reservedSuffix_.reset();
    reservedAction_ = {};
    next_.reset();
    changed_.reset();
    preparedAction_.reset();
    if (current_->empty() && actions_.empty()) active_ = false;
}

void NativeByteHistory::BeforeChange(int action, bool collecting, bool undo, bool redo, bool insertion,
                                     intptr_t position, intptr_t length, const char* source) {
    next_.reset();
    preparedAction_.reset();
    if (!active_) return;
    changed_ = empty_;
    if (!insertion && !undo && !redo && reservedDeletion_ && reservedDeletion_->position == position &&
        reservedDeletion_->length == length) {
        next_ = std::move(reservedDeletion_->next);
        preparedAction_ = std::move(reservedDeletion_->action);
        reservedDeletion_.reset();
        if (preparedAction_) {
            preparedAction_->index = action;
            if (!preparedAction_->node.empty()) preparedAction_->node.key() = action;
        }
        return;
    }
    const bool affectsExistingRanges = !current_->empty() && position < current_->back().end;
    if (undo || redo) {
        const auto found = actions_.find(undo ? action - 1 : action);
        if (found != actions_.end()) changed_ = found->second;
    } else if (insertion) {
        if (expected_ && expected_->length == length &&
            (expected_->source ? expected_->source == source : expected_->position == position))
            changed_ = expected_->ranges;
    } else if (!rangeDeletions_.empty() && NativeByteRuns::Intersects(*current_, position, position + length)) {
        // Earlier stream ranges can overlap this one. Record only the
        // live bytes that this Undo action actually removes.
        auto& pending = rangeDeletions_.back();
        NativeByteRuns::CopyRanges(*pending.ranges, *current_, position, position + length, 0);
        reservedAction_ = std::move(pending.node);
        rangeDeletions_.pop_back();
        changed_ = reservedAction_.mapped();
    } else if (affectsExistingRanges && (collecting || !rangeBuffers_.front())) {
        NativeByteRanges removed;
        NativeByteRuns::CopyRanges(removed, *current_, position, position + length, 0);
        if (!removed.empty()) changed_ = std::make_shared<const NativeByteRanges>(std::move(removed));
    }
    // Allocate before the core mutates text. The post-edit hook only fills the
    // reserved vector and publishes it, before optional host callbacks run.
    if (affectsExistingRanges || (insertion && !changed_->empty())) {
        // A separator inserted ahead of a deferred deletion must not
        // consume storage reserved for the replacement that follows it.
        if (insertion && reservedInsertion_ && !reservedDeletion_) {
            next_ = std::move(reservedInsertion_);
            reservedInsertion_ = std::move(reservedSuffix_);
        } else if (!insertion && length == 1 && reservedCleanup_ && changed_->empty() && !undo && !redo) {
            next_ = std::move(reservedCleanup_);
        } else if (rangeBuffers_.front() && !undo && !redo) {
            // Published snapshots can outlive an edit in a host callback.
            // Reuse only a buffer that no reader (including current_) owns.
            for (const auto& buffer : rangeBuffers_) {
                if (buffer.use_count() != 1) continue;
                next_ = buffer;
                next_->clear();
                break;
            }
        }
        if (!next_) next_ = std::make_shared<NativeByteRanges>();
        // Removing a row can only shrink or merge the existing runs.
        if (!insertion && rangeBuffers_.front())
            next_->reserve(current_->size());
        else
            next_->reserve(current_->size() + changed_->size() + 1);
    }
    if (!undo && !redo && collecting) PrepareAction(action);
}

void NativeByteHistory::PrepareAction(int action) {
    PendingAction pending{action, {}};
    if (!reservedAction_.empty() && reservedAction_.mapped() == changed_) {
        pending.node = std::move(reservedAction_);
        pending.node.key() = action;
    } else if (!changed_->empty()) {
        Actions prepared;
        prepared.emplace(action, changed_);
        pending.node = prepared.extract(prepared.begin());
    }
    preparedAction_ = std::move(pending);
}

void NativeByteHistory::Insert(intptr_t position, intptr_t length) {
    bool inserted = false;
    const auto insert = [&] {
        if (inserted) return;
        for (const auto& range : *changed_)
            Append(*next_, position + range.start, position + range.end);
        inserted = true;
    };
    for (const auto& range : *current_) {
        if (range.end <= position) {
            Append(*next_, range.start, range.end);
        } else if (range.start < position) {
            Append(*next_, range.start, position);
            insert();
            Append(*next_, position + length, range.end + length);
        } else {
            insert();
            Append(*next_, range.start + length, range.end + length);
        }
    }
    insert();
}

void NativeByteHistory::Delete(intptr_t position, intptr_t length) {
    for (const auto& range : *current_) {
        if (range.end <= position)
            Append(*next_, range.start, range.end);
        else if (range.start >= position + length)
            Append(*next_, range.start - length, range.end - length);
        else {
            if (range.start < position) Append(*next_, range.start, position);
            if (range.end > position + length) Append(*next_, position, range.end - length);
        }
    }
}

void NativeByteHistory::AfterChange(bool insertion, intptr_t position, intptr_t length) {
    if (next_) {
        if (insertion)
            Insert(position, length);
        else
            Delete(position, length);
        current_ = next_->empty() ? empty_ : std::move(next_);
        next_.reset();
    }
    // Every successful recorded edit discards its old redo branch. Only raw bytes need a node.
    if (preparedAction_) {
        actions_.erase(actions_.lower_bound(preparedAction_->index), actions_.end());
        if (!preparedAction_->node.empty()) actions_.insert(std::move(preparedAction_->node));
        preparedAction_.reset();
    }
}

void NativeByteHistory::ClearHistory() {
    actions_.clear();
    next_.reset();
    changed_.reset();
    preparedAction_.reset();
    active_ = !current_->empty();
}

void NativeByteHistory::Reset(NativeByteSnapshot initial) {
    current_ = initial ? std::move(initial) : empty_;
    expected_.reset();
    ClearHistory();
}
