#include "editor/editor_control.h"
#include "editor/editor_core.h"
#include "editor/fold_levels.h"
#include "editor/character_boundary.h"
#include "editor/target_edit.h"
#include <algorithm>
#include <utility>

namespace {
std::pair<intptr_t, intptr_t> OutsideJoinedCharacters(EditorControl& editor, intptr_t anchor, intptr_t caret) {
    // An edit can join CR/LF, a native pair or fragments of a UTF-8
    // character. Exclude any joined character crossing a selection edge.
    const auto first = SnapToCharacterBoundary(editor, std::min(anchor, caret), BoundaryDirection::Forward);
    if (anchor == caret) return {first, first};
    const auto last = SnapToCharacterBoundary(editor, std::max(anchor, caret), BoundaryDirection::Backward);
    // Both endpoints can fall inside the same newly completed character.
    if (last <= first) return {first, first};
    return anchor < caret ? std::pair{first, last} : std::pair{last, first};
}
} // namespace

std::pair<intptr_t, intptr_t> AlignedSelectionRange(EditorControl& editor) {
    using enum Scintilla::Message;
    auto start = editor.Send(GetSelectionStart);
    auto end = editor.Send(GetSelectionEnd);
    // Keep a caret empty and expand a byte selection outwards. Resolve both
    // offsets before any edit can change the character boundaries.
    if (!editor.Send(GetReadOnly)) {
        const bool empty = start == end;
        end = SnapToCharacterBoundary(editor, end, BoundaryDirection::Forward);
        start = empty ? end : SnapToCharacterBoundary(editor, start, BoundaryDirection::Backward);
    }
    return {start, end};
}

void SetSelectionAfterEdit(EditorControl& editor, intptr_t anchor, intptr_t caret) {
    using enum Scintilla::Message;
    if (editor.Send(GetReadOnly)) {
        // Offsets computed for the proposed edit can split characters in the unchanged text.
        anchor = SnapToCharacterBoundary(editor, anchor, BoundaryDirection::Backward);
        caret = SnapToCharacterBoundary(editor, caret, BoundaryDirection::Backward);
        editor.Send(SetSel, anchor, caret);
    } else {
        const auto [fixedAnchor, fixedCaret] = OutsideJoinedCharacters(editor, anchor, caret);
        editor.Send(SetSel, fixedAnchor, fixedCaret);
    }
}

namespace {
void MergeStreamCarets(Scintilla::Internal::Selection& selection) noexcept {
    // Collapsing ordered search results leaves ordered carets. Compact
    // equal neighbors in place instead of comparing every pair.
    const auto count = selection.Count();
    for (size_t i = 0; i < count; ++i) {
        const auto& range = selection.Range(i);
        if (!range.Empty() || (i && range.caret < selection.Range(i - 1).caret)) {
            selection.RemoveDuplicates();
            return;
        }
    }
    size_t last = 0;
    auto main = selection.Main();
    for (size_t i = 1; i < count; ++i) {
        if (selection.Range(i) != selection.Range(last)) {
            ++last;
            if (last != i) selection.Range(last) = selection.Range(i);
        }
        if (i == main) main = last;
    }
    while (selection.Count() > last + 1)
        selection.DropSelection(selection.Count() - 1);
    selection.SetMain(main);
}

void AdjustSelections(EditorControl& editor, const auto& adjust) {
    using enum Scintilla::Message;
    if (editor.Send(SelectionIsRectangle)) {
        const auto anchor = editor.Send(GetRectangularSelectionAnchor);
        const auto caret = editor.Send(GetRectangularSelectionCaret);
        const auto [fixedAnchor, fixedCaret] = adjust(anchor, caret);
        if (fixedAnchor != anchor) editor.Send(SetRectangularSelectionAnchor, fixedAnchor);
        if (fixedCaret != caret) editor.Send(SetRectangularSelectionCaret, fixedCaret);
        return;
    }
    const auto count = editor.Send(GetSelections);
    for (intptr_t i = 0; i < count; ++i) {
        const auto anchor = editor.Send(GetSelectionNAnchor, i);
        const auto caret = editor.Send(GetSelectionNCaret, i);
        const auto [fixedAnchor, fixedCaret] = adjust(anchor, caret);
        if (fixedAnchor != anchor) editor.Send(SetSelectionNAnchor, i, fixedAnchor);
        if (fixedCaret != caret) editor.Send(SetSelectionNCaret, i, fixedCaret);
    }
}
} // namespace

void RepairJoinedCharacters(EditorControl& editor) {
    AdjustSelections(editor,
                     [&](intptr_t anchor, intptr_t caret) { return OutsideJoinedCharacters(editor, anchor, caret); });
}

void EditorControl::Core::RepairLineEditSelections(uint64_t previousRevision, bool mayJoinLines) {
    using enum Scintilla::Message;
    auto& editor = window_;
    if (editor.DocumentRevision() == previousRevision) return;
    const bool stream = editor.Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Stream);
    const bool mayJoin = mayJoinLines || editor.UsesNativeCharacterBoundaries();
    if (!stream && !mayJoin) return;
    AdjustSelections(editor, [&](intptr_t anchor, intptr_t caret) {
        // A line command can leave a byte caret inside an untouched character,
        // even if no lines joined. Keep Undo's original byte offset intact.
        if (stream && anchor == caret) {
            const auto position = SnapToCharacterBoundary(editor, caret, BoundaryDirection::Forward);
            return std::pair{position, position};
        }
        return mayJoin ? OutsideJoinedCharacters(editor, anchor, caret) : std::pair{anchor, caret};
    });
    // Deleting the text between two carets can leave both at the same
    // insertion point. Merge before EndUndoAction records the redo ranges.
    if (stream && sel.Count() > 1) {
        const auto count = sel.Count();
        MergeStreamCarets(sel);
        if (sel.Count() != count) InvalidateWholeSelection();
    }
}

void FixSelectionBoundaries(EditorControl& editor) {
    AdjustSelections(editor, [&](intptr_t anchor, intptr_t caret) {
        return std::pair{SnapToCharacterBoundary(editor, anchor, BoundaryDirection::Forward),
                         SnapToCharacterBoundary(editor, caret, BoundaryDirection::Forward)};
    });
}

// Original Edit.cpp::EditReplaceRange; callers retain their own no-change rules.
void EditorControl::ReplaceRangeAndSelect(intptr_t start, intptr_t end, std::string_view replacement,
                                          NativeByteRanges ranges) {
    using enum Scintilla::Message;
    // ReplaceTarget bypasses selection protection. Check the actual
    // span, which may extend to the line start or a character boundary.
    if (IsProtectedEdit(*this, start, end)) return;
    const bool backwards = Send(GetAnchor) > Send(GetCurrentPos);
    // ReplaceTarget normally records Redo at start. If that byte would be
    // inside a new character, record the corrected selection with the replacement.
    const bool joinsAtStart =
        start > 0 && ((Send(GetCharAt, start - 1) == '\r' &&
                       (replacement.empty() ? Send(GetCharAt, end) == '\n' : replacement.front() == '\n')) ||
                      (UsesNativeCharacterBoundaries() && (replacement.empty() || !ranges.empty()) &&
                       NativeByteRuns::Intersects(*RawNativeBytes(), start - 1, start)));
    const TargetEditGroup group(*this, joinsAtStart);
    Send(SetStatus, std::to_underlying(Scintilla::Status::Ok));
    Send(SetTargetRange, start, end);
    if (ranges.empty())
        Send(ReplaceTarget, replacement.size(), reinterpret_cast<intptr_t>(replacement.data()));
    else
        ReplaceTargetWithNativeBytes(replacement, std::move(ranges));
    if (Send(GetStatus) != std::to_underlying(Scintilla::Status::Ok) && !Send(GetReadOnly)) return;
    const auto resultEnd = start + static_cast<intptr_t>(replacement.size());
    SetSelectionAfterEdit(*this, backwards ? resultEnd : start, backwards ? start : resultEnd);
}

// Adapted from Notepad4 Edit.cpp::EditSelectWord at 89b8b36; see licenses/Notepad4.txt.
void EditorControl::SelectWord() {
    using enum Scintilla::Message;
    const auto position = Send(GetCurrentPos);
    if (Send(GetSelectionEmpty)) {
        // Each scan reads the character on its own side of the caret.
        // At a byte offset inside a character, include it in both scans.
        const auto left = SnapToCharacterBoundary(*this, position, BoundaryDirection::Backward);
        const auto right = SnapToCharacterBoundary(*this, position, BoundaryDirection::Forward);
        auto start = Send(WordStartPosition, right, true);
        auto end = Send(WordEndPosition, left, true);
        // Neither word scan consumes punctuation or a line break.
        if (start > end) std::swap(start, end);
        if (start == end) {
            start = Send(WordEndPosition, position, false);
            end = Send(WordEndPosition, start, true);
        }
        if (start != end) {
            Send(SetSel, start, end);
            return;
        }
    }
    const auto line = Send(LineFromPosition, position);
    Send(SetSel, Send(GetLineIndentPosition, line), Send(GetLineEndPosition, line));
}

// Adapted from Notepad4 Edit.cpp::EditSelectLines at 89b8b36.
void EditorControl::SelectLines(bool currentBlock) {
    using enum Scintilla::Message;
    const bool lineSelection =
        (std::to_underlying(GetLineSelectionMode()) & std::to_underlying(LineSelectionMode::VisualStudio)) != 0;
    if (lineSelection && !currentBlock) {
        Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Lines)));
        return;
    }
    const auto caret = Send(GetCurrentPos);
    const auto anchor = Send(GetAnchor);
    auto caretLine = Send(LineFromPosition, caret);
    auto anchorLine = Send(LineFromPosition, anchor);
    bool backward = caret < anchor;
    if (currentBlock) {
        constexpr auto FoldHeader = static_cast<intptr_t>(std::to_underlying(Scintilla::FoldLevel::HeaderFlag));
        auto start = caretLine;
        const bool indentation = NeedsFoldIndentation(*this, styleLanguage_);
        EnsureFoldLevels(*this, start, indentation);
        if (!(Send(GetFoldLevel, start) & FoldHeader)) {
            start = Send(GetFoldParent, start);
            if (start < 0) {
                Send(SelectAll);
                return;
            }
        }
        const auto end = LastFoldChild(*this, start, indentation);
        backward = backward || (caret == anchor && end - caretLine > caretLine - start);
        anchorLine = backward ? end : start;
        caretLine = backward ? start : end;
    }
    const auto offset = lineSelection ? 0 : 1;
    if (backward)
        anchorLine += offset;
    else
        caretLine += offset;
    Send(SetSel, Send(PositionFromLine, anchorLine), Send(PositionFromLine, caretLine));
    if (lineSelection)
        Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Lines)));
    Send(ChooseCaretX);
}

void EditorControl::SelectCurrentBlockLines() {
    SelectLines(true);
}
