#pragma once

#include "editor/native_byte_ranges.h"
#include <array>
#include <map>
#include <optional>

// Provenance of bytes copied unchanged from a native ANSI buffer. The core
// owns text and undo actions; this records only the raw portions of each action.
class NativeByteHistory {
public:
    NativeByteHistory();
    NativeByteSnapshot Snapshot() const { return current_; }
    void ExpectInsertion(intptr_t position, intptr_t length, NativeByteRanges ranges, const char* source = nullptr);
    void ReserveReplacement(intptr_t start, intptr_t end, bool collecting, const NativeTextCopy* moved = nullptr);
    void ReserveEnclosure(intptr_t start, intptr_t end);
    bool RangeEditsActive() const noexcept { return rangeBuffers_.front() != nullptr; }
    void ReserveRangeEdits(size_t insertions);
    void ReserveRangeDeletion(intptr_t start, intptr_t end);
    void ReserveRangeCopy(NativeByteRanges& copy, intptr_t start, intptr_t end, bool collecting);
    void FinishRangeEdits();
    void ReserveDeferredDeletion(intptr_t start, intptr_t end, intptr_t inserted, bool collecting);
    void ReserveSeparatedReplacement(intptr_t start, intptr_t end, bool collecting, bool separatorBefore = false);
    void FinishSeparatedReplacement();
    void FinishInsertion();
    void BeforeChange(int action, bool collecting, bool undo, bool redo, bool insertion, intptr_t position,
                      intptr_t length, const char* source = nullptr);
    void AfterChange(bool insertion, intptr_t position, intptr_t length);
    void ClearHistory();
    void Reset(NativeByteSnapshot initial = {});

private:
    struct ExpectedInsertion {
        intptr_t position;
        intptr_t length;
        NativeByteSnapshot ranges;
        const char* source;
    };
    NativeByteSnapshot empty_;
    NativeByteSnapshot current_;
    using Actions = std::map<int, NativeByteSnapshot>;
    Actions actions_;
    struct PendingAction {
        int index;
        Actions::node_type node;
    };
    std::optional<PendingAction> preparedAction_;
    struct ReservedDeletion {
        intptr_t position;
        intptr_t length;
        std::shared_ptr<NativeByteRanges> next;
        std::optional<PendingAction> action;
    };
    std::optional<ReservedDeletion> reservedDeletion_;
    std::optional<ExpectedInsertion> expected_;
    std::shared_ptr<NativeByteRanges> reservedInsertion_;
    std::shared_ptr<NativeByteRanges> reservedSuffix_;
    std::shared_ptr<NativeByteRanges> reservedCleanup_;
    std::array<std::shared_ptr<NativeByteRanges>, 2> rangeBuffers_;
    struct RangeAction {
        std::shared_ptr<NativeByteRanges> ranges;
        Actions::node_type node;
    };
    std::vector<RangeAction> rangeDeletions_;
    std::vector<RangeAction> rangeInsertions_;
    Actions::node_type reservedAction_;
    NativeByteSnapshot changed_;
    std::shared_ptr<NativeByteRanges> next_;
    bool active_ = false;
    size_t RangeCount(intptr_t start, intptr_t end) const;
    void PrepareAction(int action);
    void Insert(intptr_t position, intptr_t length);
    void Delete(intptr_t position, intptr_t length);
};
