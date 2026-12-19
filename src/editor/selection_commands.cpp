#include "editor/editor_control.h"
#include "editor/editor_core.h"
#include "editor/fold_levels.h"
#include "editor/character_boundary.h"
#include "editor/line_body_changes.h"
#include "editor/native_byte_runs.h"
#include "editor/target_edit.h"
#include "editor/stream_carets.h"
#include <algorithm>
#include <numeric>
#include <utility>
#include <wx/scopeguard.h>

namespace {
bool JoinsUtf8AtStart(const Scintilla::Internal::Document& document, intptr_t start, intptr_t end,
                      std::string_view replacement) {
    using namespace Scintilla::Internal;
    const auto first = replacement.empty() ? document.UCharAt(end) : static_cast<unsigned char>(replacement.front());
    if (!UTF8IsTrailByte(first)) return false;
    // Binary decoders can supply just the middle bytes of a character.
    // Check the resulting scalar without changing ordinary Redo selections.
    auto lead = start - 1;
    while (lead > 0 && start - lead < UTF8MaxBytes && UTF8IsTrailByte(document.UCharAt(lead)))
        --lead;
    if (!UTF8IsFirstByte(document.UCharAt(lead))) return false;
    char bytes[UTF8MaxBytes];
    const auto prefix = start - lead;
    document.GetCharRange(bytes, lead, prefix);
    auto size = prefix + replacement.copy(bytes + prefix, sizeof(bytes) - prefix);
    while (size < sizeof(bytes) && end < document.LengthNoExcept())
        bytes[size++] = document.CharAt(end++);
    return UTF8DrawBytes(bytes, size) > prefix;
}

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
    // The core may already have removed duplicates before a caret between
    // CR and LF moved to the same boundary as the next caret.
    editor.core_->MergeStreamCaretsAfterEdit();
}

void EditorControl::RepairReplacementSelections(uint64_t previousRevision) {
    if (DocumentRevision() == previousRevision) return;
    // Preserve each row before repairing boundaries. Adjusting just the
    // corners can hide an interior caret between a newly joined CR and LF.
    core_->SyncEditedColumn();
    RepairJoinedCharacters(*this);
}

void EditorControl::Core::SyncEditedColumn() {
    if (sel.IsRectangular()) RunNativeOperation([this] { SyncColumnRanges(sel.selType); });
}

void EditorControl::Core::RepairLineEditSelections(uint64_t previousRevision, bool mayJoinLines) {
    using enum Scintilla::Message;
    auto& editor = window_;
    if (editor.DocumentRevision() == previousRevision) return;
    // A whole row that collapsed inside CRLF no longer exists. Release
    // line mode before snapping its caret onto the next, unselected row.
    using SelTypes = Scintilla::Internal::Selection::SelTypes;
    if (mayJoinLines && sel.selType == SelTypes::lines && sel.RangeMain().Empty() && sel.MainCaret() > 0 &&
        pdoc->IsCrLf(sel.MainCaret() - 1)) {
        editor.Send(ChangeSelectionMode, std::to_underlying(Scintilla::SelectionMode::Stream));
        sel.SetMoveExtends(false);
    }
    // Stream endpoints can split untouched characters even when no lines
    // joined. Repair every range before Redo records the new selection.
    if (sel.selType == SelTypes::stream || mayJoinLines || editor.UsesNativeCharacterBoundaries())
        RepairJoinedCharacters(editor);
}

namespace {
void MergeUnorderedCarets(Scintilla::Internal::Selection& selection) noexcept try {
    // Sort indices only. Among identical carets the earliest selection
    // survives, including when a later duplicate was the main caret.
    const auto count = selection.Count();
    std::vector<size_t> order(count);
    std::iota(order.begin(), order.end(), size_t{});
    std::ranges::sort(order, [&](size_t i, size_t j) {
        const auto& a = selection.Range(i);
        const auto& b = selection.Range(j);
        return a == b ? i < j : a < b;
    });
    auto main = selection.Main();
    size_t kept = 0;
    for (const size_t i : order) {
        const auto& range = selection.Range(i);
        if (kept && range.Empty() && range == selection.Range(order[kept - 1])) {
            if (main == i) main = order[kept - 1];
        } else {
            order[kept++] = i;
        }
    }
    if (kept == count) return;
    order.resize(kept);
    std::ranges::sort(order);
    for (size_t i = 0; i < kept; ++i) {
        if (order[i] == main) main = i;
        if (order[i] != i) selection.Range(i) = selection.Range(order[i]);
    }
    while (selection.Count() > kept)
        selection.DropSelection(selection.Count() - 1);
    selection.SetMain(main);
} catch (const std::bad_alloc&) {
    // The original selection is intact if the index allocation fails.
    selection.RemoveDuplicates();
}
} // namespace

std::vector<const Scintilla::Internal::SelectionRange*>
OrderedSelectionRanges(const Scintilla::Internal::Selection& selection, SelectionOrder order) {
    std::vector<const Scintilla::Internal::SelectionRange*> ranges;
    ranges.reserve(selection.Count());
    for (size_t i = 0; i < selection.Count(); ++i)
        ranges.push_back(&selection.Range(i));
    // Scintilla sorts by caret for raw copies. Walking the union requires
    // the leftmost start first, even for nested and reversed ranges.
    std::ranges::sort(ranges, [order](const auto* left, const auto* right) {
        if (order == SelectionOrder::Start && left->Start() != right->Start()) return left->Start() < right->Start();
        return *left < *right;
    });
    return ranges;
}

void RemoveDuplicateCarets(Scintilla::Internal::Selection& selection) noexcept {
    if (selection.selType != Scintilla::Internal::Selection::SelTypes::stream) {
        selection.RemoveDuplicates();
        return;
    }
    // Only empty ranges can merge. Ignore text selections when checking
    // whether the carets are ordered in either direction.
    const auto count = selection.Count();
    if (count < 2) return;
    bool ascending = true;
    bool descending = true;
    bool duplicates = false;
    size_t previous = count;
    for (size_t i = 0; i < count; ++i) {
        const auto& range = selection.Range(i);
        if (!range.Empty()) continue;
        if (previous != count) {
            const auto before = selection.Range(previous).caret;
            if (range.caret < before)
                ascending = false;
            else if (before < range.caret)
                descending = false;
            else
                duplicates = true;
            if (!ascending && !descending) {
                MergeUnorderedCarets(selection);
                return;
            }
        }
        previous = i;
    }
    if (!duplicates) return;
    // Compact in creation order, transferring the main index to the
    // retained caret even when text selections lie between equal carets.
    previous = count;
    size_t kept = 0;
    auto main = selection.Main();
    for (size_t i = 0; i < count; ++i) {
        const auto& range = selection.Range(i);
        if (range.Empty()) {
            if (previous != count && range == selection.Range(previous)) {
                if (i == main) main = previous;
                continue;
            }
            previous = kept;
        }
        if (i == main) main = kept;
        if (kept != i) selection.Range(kept) = range;
        ++kept;
    }
    while (selection.Count() > kept)
        selection.DropSelection(selection.Count() - 1);
    selection.SetMain(main);
}

void EditorControl::Core::MergeStreamCaretsAfterEdit() {
    // Boundary repairs can bring distinct byte carets to the same insertion
    // point. Merge them before EndUndoAction records the redo ranges.
    if (sel.selType != Scintilla::Internal::Selection::SelTypes::stream || sel.Count() < 2) return;
    const auto count = sel.Count();
    RemoveDuplicateCarets(sel);
    if (sel.Count() != count) InvalidateWholeSelection();
}

void FixSelectionBoundaries(EditorControl& editor) {
    AdjustSelections(editor, [&](intptr_t anchor, intptr_t caret) {
        return std::pair{SnapToCharacterBoundary(editor, anchor, BoundaryDirection::Forward),
                         SnapToCharacterBoundary(editor, caret, BoundaryDirection::Forward)};
    });
}

void EditorControl::Core::RecordIdenticalConversion() {
    // Even a selection containing only line breaks gets a history entry.
    // A container action keeps the save point and selection history without
    // deleting any line starts or moving their markers.
    if (!pdoc->IsCollectingUndo()) return;
    const bool remember =
        Scintilla::FlagSet(undoSelectionHistoryOption, Scintilla::UndoSelectionHistoryOption::Enabled);
    if (remember) RememberSelectionForUndo(pdoc->UndoCurrent());
    const bool saved = pdoc->IsSavePoint();
    pdoc->AddUndoAction(0, false);
    if (remember) RememberSelectionOntoStack(pdoc->UndoCurrent());
    if (saved) NotifySavePoint(false);
}

namespace {
std::optional<std::vector<LineChange>> PlanLineChanges(EditorControl& editor, intptr_t start, intptr_t end,
                                                       std::string_view output, const NativeByteRanges& ranges) {
    using enum Scintilla::Message;
    const auto length = editor.Send(GetLength);
    if (start < 0 || start >= end || end > length || editor.Send(GetReadOnly)) return std::nullopt;
    const auto splitsCRLF = [&](intptr_t pos) {
        return pos > 0 && editor.Send(GetCharAt, pos - 1) == '\r' && editor.Send(GetCharAt, pos) == '\n';
    };
    const bool complete = !splitsCRLF(start) && !splitsCRLF(end);
    const bool atLineStart = start == editor.Send(PositionFromLine, editor.Send(LineFromPosition, start));
    const bool atLineEnd = end == editor.Send(GetLineEndPosition, editor.Send(LineFromPosition, end));
    const auto data = reinterpret_cast<const char*>(editor.Send(GetRangePointer, start, end - start));
    // Identical bytes can carry different native encoding provenance.
    const bool native = !ranges.empty() || NativeByteRuns::Intersects(*editor.RawNativeBytes(), start, end);
    return LineBodyChanges(
        {data, static_cast<size_t>(end - start)}, output,
        {.includeIdentical = native, .convertEndings = complete, .atLineStart = atLineStart, .atLineEnd = atLineEnd});
}

// Each native edit rebuilds the byte ranges. Compact the plan before
// widening separators so that conversions inside a run are written once.
std::span<LineChange> BatchNativeLineChanges(const Scintilla::Internal::Document& doc, intptr_t start,
                                             std::string_view output, std::span<LineChange> changes) {
    using enum LineChange::Kind;
    const auto body = [&](const LineChange& change) {
        if (change.kind != Body || change.begin == change.end || change.outputBegin == change.outputEnd) return false;
        const auto line = doc.SciLineFromPosition(start + change.begin);
        return !doc.GetMark(line, false) && start + change.end <= static_cast<size_t>(doc.LineEnd(line));
    };
    const auto removedRows = [&](const LineChange& change) {
        if (change.kind != Body || change.begin == change.end || change.outputBegin != change.outputEnd) return false;
        const auto begin = start + static_cast<intptr_t>(change.begin);
        const auto end = start + static_cast<intptr_t>(change.end);
        const auto first = doc.SciLineFromPosition(begin);
        const auto last = doc.SciLineFromPosition(end);
        if (begin != doc.LineStart(first) || end != doc.LineStart(last)) return false;
        for (auto line = first; line <= last; ++line)
            if (doc.GetMark(line, false)) return false;
        return true;
    };
    size_t count = 0;
    for (size_t i = 0; i < changes.size(); ++i) {
        auto run = changes[i];
        if (body(run)) {
            while (i + 1 < changes.size()) {
                const bool converting = changes[i + 1].kind == LineEnding;
                const auto next = converting ? i + 2 : i + 1;
                if (next >= changes.size() || !body(changes[next])) break;
                const auto& row = changes[next];
                const auto separator = output.substr(run.outputEnd, row.outputBegin - run.outputEnd);
                if (separator != "\r\n" && separator != "\r" && separator != "\n") break;
                if (!converting && row.begin - run.end != separator.size()) break;
                run.end = row.end;
                run.outputEnd = row.outputEnd;
                i = next;
            }
        } else if (removedRows(run)) {
            // Alternating deleted and retained rows. Copy only the single
            // unmarked row between deletions, keeping empty edges separate.
            while (i + 1 < changes.size() && removedRows(changes[i + 1])) {
                const auto& row = changes[i + 1];
                const auto retained = doc.SciLineFromPosition(start + run.end);
                if (doc.LineEnd(retained) == doc.LineStart(retained) ||
                    doc.LineStart(retained + 1) != start + static_cast<intptr_t>(row.begin) ||
                    doc.CharAt(start + row.end) == '\n')
                    break;
                run.end = row.end;
                run.outputEnd = row.outputEnd;
                ++i;
            }
        }
        changes[count++] = run;
    }
    return changes.first(count);
}
} // namespace

bool EditorControl::Core::ReplaceLineChanges(intptr_t start, std::string_view output, const NativeByteRanges& ranges,
                                             std::span<LineChange> changes) {
    using enum Scintilla::Message;
    using enum LineChange::Kind;
    using enum Scintilla::EndOfLine;
    auto& editor = window_;
    constexpr auto ok = std::to_underlying(Scintilla::Status::Ok);
    if (changes.empty() && !RunNativeOperation([&] { RecordIdenticalConversion(); })) return false;
    if (changes.size() > 1 && (!ranges.empty() || !editor.RawNativeBytes()->empty()))
        changes = BatchNativeLineChanges(*pdoc, start, output, changes);
    const auto convert = [&](size_t offset, Scintilla::EndOfLine mode) {
        bool converted = false;
        if (!RunNativeOperation(
                [&] { converted = ConvertLineEnding(pdoc->SciLineFromPosition(start + offset), mode); }))
            return false;
        if (!converted) errorStatus = Scintilla::Status::Failure;
        return converted;
    };
    // Widen changed separators first. Converting adjacent CRs directly
    // to LFs (or vice versa) could otherwise join two logical rows while
    // replacing a body between them. Each single-byte EOL gains one byte.
    size_t extra = 0;
    bool converting = false;
    for (auto it = changes.rbegin(); it != changes.rend(); ++it) {
        if (it->kind != LineEnding) continue;
        converting = true;
        if (it->end - it->begin == 1) {
            if (!convert(it->begin, CrLf)) return false;
            ++extra;
        }
    }
    // Work backwards so the original offsets remain valid after the first edit.
    for (auto it = changes.rbegin(); it != changes.rend(); ++it) {
        if (it->kind == LineEnding) {
            if (it->end - it->begin == 1) --extra;
            continue;
        }
        if (it->kind == FollowingRows) {
            bool deleted = false;
            if (!RunNativeOperation(
                    [&] { deleted = DeleteFollowingRows(start + it->begin + extra, start + it->end + extra); }) ||
                !deleted)
                return false;
            continue;
        }
        if (it->kind == Paragraph) {
            const auto text = output.substr(it->outputBegin, it->outputEnd - it->outputBegin);
            bool converted = false;
            if (!RunNativeOperation(
                    [&] { converted = NormalizeParagraphBreak(start + it->begin, start + it->end, text); }) ||
                !converted)
                return false;
            continue;
        }
        const auto text = output.substr(it->outputBegin, it->outputEnd - it->outputBegin);
        NativeByteRanges raw;
        NativeByteRuns::CopyRanges(raw, ranges, it->outputBegin, it->outputEnd, 0);
        editor.Send(SetTargetRange, start + it->begin + extra, start + it->end + extra);
        if (raw.empty())
            editor.Send(ReplaceTarget, text.size(), reinterpret_cast<intptr_t>(text.data()));
        else
            editor.ReplaceTargetWithNativeBytes(text, std::move(raw));
        if (editor.Send(GetStatus) != ok) return false;
    }
    // With the bodies in place, final offsets are valid from left to right.
    if (converting) {
        for (const auto& change : changes) {
            if (change.kind != LineEnding || change.outputEnd - change.outputBegin != 1) continue;
            if (!convert(change.outputBegin, output[change.outputBegin] == '\r' ? Cr : Lf)) return false;
        }
    }
    editor.Send(SetTargetRange, start, start + static_cast<intptr_t>(output.size()));
    return true;
}

intptr_t EditorControl::ReplaceTargetPreservingLines(std::string_view text, NativeByteRanges ranges,
                                                     std::span<const TargetEdit> edits) {
    using enum Scintilla::Message;
    // Removing trailing rows needs the same plan even when no line
    // breaks remain in the output.
    const auto target = core_->ReplacementTarget();
    const auto start = target.start.Position();
    const auto end = target.end.Position();
    // One byte cannot contain both a retained body and its separator.
    const bool removesRows = !text.empty() && end - start > 1 && end > core_->pdoc->LineEndPosition(start);
    if (text.find_first_of("\r\n") != text.npos || removesRows) {
        if (auto changes = PlanLineChanges(*this, start, end, text, ranges)) {
            // Keep the original per-match movement of all selections even
            // when adjacent line endings are written together.
            auto selection = core_->sel;
            Send(SetStatus, std::to_underlying(Scintilla::Status::Ok));
            Send(BeginUndoAction, 0, 1);
            wxON_BLOCK_EXIT0([this] { Send(EndUndoAction, 0, 1); });
            if (!core_->ReplaceLineChanges(start, text, ranges, *changes)) return 0;
            const auto inserted = static_cast<intptr_t>(text.size());
            const TargetEdit single{end - start, inserted};
            if (edits.empty()) edits = {&single, 1};
            auto offset = start;
            for (const auto& edit : edits) {
                selection.MovePositions(false, offset, edit.removed);
                selection.MovePositions(true, offset, edit.inserted);
                offset += edit.inserted;
            }
            core_->sel = std::move(selection);
            return inserted;
        }
    }
    if (ranges.empty()) return Send(ReplaceTarget, text.size(), reinterpret_cast<intptr_t>(text.data()));
    return ReplaceTargetWithNativeBytes(text, std::move(ranges));
}

void EditorControl::Core::ApplyLineChanges(intptr_t start, std::string_view output, const NativeByteRanges& ranges,
                                           std::span<LineChange> changes) {
    using enum Scintilla::Message;
    auto& editor = window_;
    const bool backwards = editor.Send(GetAnchor) > editor.Send(GetCurrentPos);
    const auto resultEnd = start + static_cast<intptr_t>(output.size());
    constexpr auto ok = std::to_underlying(Scintilla::Status::Ok);
    editor.Send(SetStatus, ok);
    {
        // Batch the notifications as well as Undo.
        editor.Send(BeginUndoAction, 0, 1);
        wxON_BLOCK_EXIT0([&editor] { editor.Send(EndUndoAction, 0, 1); });
        if (!ReplaceLineChanges(start, output, ranges, changes)) return;
        // Match the Redo caret of a single ReplaceTarget.
        SetSelectionAfterEdit(editor, start, start);
    }
    SetSelectionAfterEdit(editor, backwards ? resultEnd : start, backwards ? start : resultEnd);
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
                      JoinsUtf8AtStart(*core_->pdoc, start, end, replacement) ||
                      (UsesNativeCharacterBoundaries() && (replacement.empty() || !ranges.empty()) &&
                       NativeByteRuns::Intersects(*RawNativeBytes(), start - 1, start)));
    const TargetEditGroup group(*this, joinsAtStart);
    Send(SetStatus, std::to_underlying(Scintilla::Status::Ok));
    Send(SetTargetRange, start, end);
    ReplaceTargetPreservingLines(replacement, std::move(ranges));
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
