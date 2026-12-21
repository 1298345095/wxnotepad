#include "editor/editor_core.h"
#include "editor/command_undo_group.h"
#include "editor/go_to_location.h"
#include "editor/native_byte_runs.h"
#include "editor/platform/native_encoding.h"
#include "editor/target_edit.h"
#include "editor/stream_carets.h"
#include <algorithm>
#include <iterator>
#include <limits>
#include <utility>
#include <vector>
#include <wx/scopeguard.h>

namespace core = Scintilla::Internal;
using Scintilla::ColumnType;
using Scintilla::Message;

namespace {
// Document::FindColumn, GetColumn and CountCharactersAndColumns at
// Notepad4 89b8b36. Only marked spans use the document's native code page.
struct Measurements {
    intptr_t position;
    intptr_t characters;
    intptr_t column;
};

// Keep the caret on the same visual row. At the adjusted stop a second
// wrapped Home/End must still reach the logical line boundary.
Sci::Position DisplayBoundary(const core::Document& doc, Message message, Sci::Position from, Sci::Position edge) {
    using enum Message;
    switch (message) {
    case HomeWrap:
    case HomeWrapExtend:
        return edge == from ? doc.LineStartPosition(from) : edge;
    case VCHomeWrap:
    case VCHomeWrapExtend:
        return edge == from ? doc.VCHomePosition(from) : edge;
    case LineEndWrap:
    case LineEndWrapExtend:
        return edge == from ? doc.LineEndPosition(from) : edge;
    default:
        return edge;
    }
}

intptr_t Gb18030Width(const core::Document& doc, intptr_t position, intptr_t end) {
    char bytes[4];
    const auto count = std::min<intptr_t>(end - position, sizeof(bytes));
    doc.GetCharRange(bytes, position, count);
    return std::max(1, NativeLegacyCharacterWidth({bytes, static_cast<size_t>(count)}, Gb18030CodePage));
}

// A valid-looking UTF-8 sequence cannot span a change of encoding.
// Its unmarked fragments are incomplete and each byte stands alone.
bool MixedUtf8(const core::Document& doc, const NativeByteRanges& raw, intptr_t pos) {
    if (raw.empty() || !core::UTF8IsTrailByte(doc.UCharAt(pos))) return false;
    Sci::Position start = pos;
    Sci::Position end = pos;
    return doc.InGoodUTF8(pos, start, end) && NativeByteRuns::Intersects(raw, start, end);
}

// Relative queries count CR and LF separately. Only marked bytes use
// the original code page, even when a run also spells valid UTF-8.
intptr_t RelativeStep(EditorControl& editor, const core::Document& doc, const NativeByteRanges& raw, int page,
                      intptr_t pos, int direction, bool codeUnits) {
    const auto byte = direction < 0 ? pos - 1 : pos;
    if (!NativeByteRuns::Intersects(raw, byte, byte + 1)) {
        if (MixedUtf8(doc, raw, direction < 0 ? byte : pos + 1)) return pos + direction;
        const auto next = codeUnits ? doc.NextPositionUTF16(pos, direction) : doc.NextPosition(pos, direction);
        return next;
    }
    const auto next = editor.NativeCharacterBoundary(pos + direction, direction);
    // Four-byte GB18030 sequences can encode either one or two UTF-16 units.
    constexpr intptr_t fourByteWidth = 4;
    if (codeUnits && page == Gb18030CodePage && std::abs(next - pos) == fourByteWidth) {
        char bytes[fourByteWidth];
        doc.GetCharRange(bytes, std::min(pos, next), fourByteWidth);
        if (NativeUtf16Units({bytes, sizeof(bytes)}, page) == 2) return pos + (next - pos) / 2;
    }
    return next;
}

Measurements Measure(const core::Document& doc, const NativeByteRanges& raw, int page, Measurements result,
                     intptr_t end, unsigned tabWidth, intptr_t target = std::numeric_limits<intptr_t>::max()) {
    auto range = std::ranges::upper_bound(raw, result.position, {}, &NativeByteRange::end);
    const bool dbcs = core::IsDBCSCodePage(page);
    while (result.position < end && result.column < target) {
        const auto pos = result.position;
        const auto ch = doc.UCharAt(pos);
        const auto nextColumn = ch == '\t' && tabWidth ? (result.column / tabWidth + 1) * tabWidth : result.column + 1;
        if (nextColumn > target) break;
        while (range != raw.end() && range->end <= pos)
            ++range;
        auto next = pos + 1;
        if (range != raw.end() && range->start <= pos) {
            if (page == Gb18030CodePage)
                next = pos + Gb18030Width(doc, pos, range->end);
            else if (dbcs && next < range->end && core::DBCSIsLeadByte(page, ch) &&
                     core::DBCSIsTrailByte(page, doc.UCharAt(next)))
                ++next;
        } else if (ch >= 0x80) {
            next = doc.NextPosition(pos, 1);
            if (range != raw.end() && next > range->start) next = pos + 1;
        }
        if (next > end) break;
        result.position = next;
        ++result.characters;
        result.column = nextColumn;
    }
    return result;
}
} // namespace

bool EditorControl::UsesNativeCharacterBoundaries() const {
    return (nativeBufferCodePage_ == Gb18030CodePage || UsesDbcsCodePage()) && !RawNativeBytes()->empty();
}

intptr_t EditorControl::NativeCharacterBoundary(intptr_t position, int direction) {
    if (nativeBufferCodePage_ == Gb18030CodePage) return core_->Gb18030Boundary(position, direction);
    return core_->IsNativeTrailByte(position) ? position + direction : position;
}

intptr_t EditorControl::Core::Gb18030Boundary(intptr_t position, int direction) {
    const auto raw = RawNativeBytes();
    const auto range = std::ranges::upper_bound(*raw, position, {}, &NativeByteRange::end);
    if (range == raw->end() || position <= range->start) return position;
    // A GBK pair can precede any number of four-byte characters. Remember
    // how far to back up at each block so reverse scans stay linear too.
    constexpr intptr_t BlockBytes = 64;
    const auto revision = window_.DocumentRevision();
    auto& index = gb18030Index_;
    if (index.revision != revision || index.range != *range) {
        index.revision = revision;
        index.range = *range;
        index.overlaps.clear();
    }
    const auto block = std::min((position - range->start) / BlockBytes, std::ssize(index.overlaps));
    auto start = range->start + block * BlockBytes;
    if (block) start -= index.overlaps[block - 1];
    auto next = range->start + (std::ssize(index.overlaps) + 1) * BlockBytes;
    while (start < position) {
        const auto end = start + Gb18030Width(*pdoc, start, range->end);
        if (end >= next) {
            try {
                index.overlaps.push_back(static_cast<unsigned char>(end == next ? 0 : next - start));
                next += BlockBytes;
            } catch (const std::bad_alloc&) {
                // The index is optional. Finish this lookup without extending it.
                next = std::numeric_limits<intptr_t>::max();
            }
        }
        if (end > position) return direction < 0 ? start : end;
        start = end;
    }
    return position;
}

void EditorControl::Core::RestoreNativeRectangleRanges(bool refreshStyles) {
    if (sel.selType != core::Selection::SelTypes::rectangle || !window_.nativeBufferCodePage_ ||
        *window_.nativeBufferCodePage_ == Scintilla::CpUtf8 || RawNativeBytes()->empty())
        return;
    // Resolve pending zoom metrics now so painting cannot reproject the
    // rectangle after the byte positions have been restored.
    if (refreshStyles && !stylesValid) RunNativeOperation([&] { RefreshStyleData(); });
    // SetRectangularRange projects both corners through pixel coordinates.
    // Adjacent native bytes may share a glyph when they spell valid UTF-8.
    const auto restore = [&](core::SelectionPosition& projected, core::SelectionPosition corner) {
        const auto from = projected.Position();
        const auto to = corner.Position();
        // Leave virtual space and boundaries in ordinary UTF-8 text to the core.
        if (from == to || to < 0 || to > pdoc->LengthNoExcept() ||
            !NativeByteRuns::Intersects(*RawNativeBytes(), std::min(from, to), std::max(from, to)) ||
            window_.NativeCharacterBoundary(to, 1) != to)
            return;
        projected = corner;
    };
    const auto corners = sel.RectangularCopy();
    restore(sel.Range(0).anchor, corners.anchor);
    restore(sel.Range(sel.Count() - 1).caret, corners.caret);
    if (!window_.UsesNativeCharacterBoundaries()) return;
    // Projected rows can select part of a multibyte character.
    // Leave zero-width column carets empty.
    for (size_t i = 0; i < sel.Count(); ++i)
        AlignCharacterRange(sel.Range(i));
}

Sci::Position EditorControl::Core::PositionFromLineX(Sci::Line line, int x) {
    // PasteRectangular projects each subsequent row independently of
    // selection ranges. Match an empty column caret inside a native pair.
    const auto pos = ScintillaBase::PositionFromLineX(line, x);
    return window_.NativeCharacterBoundary(pos, 1);
}

Sci::Position EditorControl::Core::CharacterBoundary(Sci::Position position, int direction, bool checkLineEnd) const {
    // Adjacent literal bytes can resemble UTF-8. Only the native code
    // page determines boundaries inside a marked span.
    const auto raw = RawNativeBytes();
    if (NativeByteRuns::Intersects(*raw, position, position + 1) && !pdoc->IsCrLf(position - 1))
        return window_.NativeCharacterBoundary(position, direction);
    if (MixedUtf8(*pdoc, *raw, position)) return position;
    return pdoc->MovePositionOutsideChar(position, direction, checkLineEnd);
}

void EditorControl::Core::AlignCharacterRange(core::SelectionRange& range, bool checkLineEnd) const {
    const auto start = range.Start().Position();
    const auto end = range.End().Position();
    const auto last = CharacterBoundary(end, 1, checkLineEnd);
    if (start == end) {
        if (last != end) range = core::SelectionRange(last);
        return;
    }
    const auto first = CharacterBoundary(start, -1, checkLineEnd);
    if (first != start) range.StartSet(core::SelectionPosition(first));
    if (last != end) range.EndSet(core::SelectionPosition(last));
}

namespace {
enum class RangeMerge { Text, CutLines, Insertion, Fold };
bool IncludeRange(const core::SelectionRange& range, RangeMerge mode) noexcept {
    // Text-only commands leave virtual selections and empty carets alone.
    return mode == RangeMerge::Insertion || mode == RangeMerge::Fold || range.Length();
}
bool SeparateRanges(const core::SelectionRange& left, const core::SelectionRange& right, RangeMerge mode) noexcept {
    // Cut Line must see the entire contiguous deletion before checking
    // whether a surviving CR and LF would join across it.
    if (mode == RangeMerge::CutLines) return left.End().Position() < right.Start().Position();
    // A caret at the start of a selection shares its insertion point.
    // A caret at the end and two adjoining text ranges remain distinct.
    return left.Empty() ? left.caret < right.Start() : left.End() <= right.Start();
}
bool OrderedEditRanges(const core::Selection& selection, RangeMerge mode) noexcept {
    bool ascending = true;
    bool descending = true;
    const core::SelectionRange* previous = nullptr;
    for (size_t i = 0; i < selection.Count(); ++i) {
        const auto& current = selection.Range(i);
        if (!IncludeRange(current, mode)) continue;
        if (previous) {
            ascending = ascending && SeparateRanges(*previous, current, mode);
            descending = descending && SeparateRanges(current, *previous, mode);
            if (!ascending && !descending) return false;
        }
        previous = &current;
    }
    return true;
}

// Adjacent selections can share a character after expansion. Keep the
// primary range's direction and the original order of unrelated ranges.
size_t MergeExpandedRanges(std::vector<core::SelectionRange>& ranges, size_t main, RangeMerge mode) {
    std::vector<size_t> order;
    for (size_t i = 0; i < ranges.size(); ++i)
        if (IncludeRange(ranges[i], mode)) order.push_back(i);
    if (order.size() < 2) return main;
    // Process a selection before a caret on its first character.
    std::ranges::stable_sort(order, {}, [&](size_t i) { return std::pair{ranges[i].Start(), ranges[i].Empty()}; });
    size_t previous = order.front();
    for (size_t i = 1; i < order.size(); ++i) {
        const auto next = order[i];
        if (SeparateRanges(ranges[previous], ranges[next], mode)) {
            previous = next;
            continue;
        }
        if (ranges[next].Empty()) {
            // Keep just one insertion point on a shared character or fold header.
            if (main == next) main = previous;
            ranges[next] = core::SelectionRange(Sci::invalidPosition);
            continue;
        }
        const auto start = ranges[previous].Start();
        const auto end = std::max(ranges[previous].End(), ranges[next].End());
        const auto keep = next == main ? next : previous;
        ranges[keep].StartSet(start);
        ranges[keep].EndSet(end);
        ranges[keep == next ? previous : next] = core::SelectionRange(Sci::invalidPosition);
        previous = keep;
    }
    const auto discarded = [](const auto& range) { return !range.caret.IsValid(); };
    main -= std::count_if(ranges.begin(), ranges.begin() + main, discarded);
    std::erase_if(ranges, discarded);
    return main;
}

core::SelectionRange VisibleFoldRange(const core::Document& doc, const core::IContractionState& folds,
                                      const core::SelectionRange& range) {
    auto start = range.Start();
    auto end = range.End();
    const auto first = doc.SciLineFromPosition(start.Position());
    const auto last = doc.SciLineFromPosition(end.Position());
    const bool hiddenStart = !folds.GetVisible(first);
    const bool hiddenEnd = !folds.GetVisible(last);
    if (!hiddenStart && !hiddenEnd) return range;

    // Hidden lines occupy no display rows. The preceding row belongs
    // to the header and the following row starts after the hidden block.
    // Trim towards the selection so folding cannot select new text.
    if (hiddenEnd) {
        const auto after = folds.DisplayFromDoc(last);
        const auto header = folds.DocFromDisplay(after - 1);
        if (hiddenStart && folds.DisplayFromDoc(first) == after) return core::SelectionRange(doc.LineStart(header));
        end.SetPosition(doc.LineEnd(header));
    }
    if (hiddenStart) start.SetPosition(doc.LineStart(folds.DocFromDisplay(folds.DisplayFromDoc(first))));
    // The visible endpoint may be in virtual space beyond the header.
    end = std::max(start, end);
    return range.caret < range.anchor ? core::SelectionRange(start, end) : core::SelectionRange(end, start);
}
} // namespace

void EditorControl::Core::RepairFoldSelection() {
    if (!pcs->HiddenLines()) return;
    const auto previous = sel.RangeMain();
    if (sel.IsRectangular()) {
        // Reprojecting a hidden corner at column zero would select new
        // text on every remaining row. Trim only the hidden outer rows.
        const auto hidden = [&](size_t row) {
            return !pcs->GetVisible(pdoc->SciLineFromPosition(sel.Range(row).caret.Position()));
        };
        size_t first = 0;
        size_t end = sel.Count();
        while (first < end && hidden(first))
            ++first;
        while (end > first && hidden(end - 1))
            --end;
        if (!first && end == sel.Count()) return;
        if (first == end) {
            SetEmptySelection(VisibleFoldRange(*pdoc, *pcs, previous).caret);
        } else {
            auto corners = sel.RectangularCopy();
            if (first) corners.anchor = sel.Range(first).anchor;
            if (end < sel.Count()) corners.caret = sel.Range(end - 1).caret;
            std::vector<core::SelectionRange> rows;
            rows.reserve(end - first);
            for (size_t i = first; i < end; ++i)
                rows.push_back(sel.Range(i));
            InvalidateWholeSelection();
            sel.SetRanges(rows);
            sel.SetMain(rows.size() - 1);
            sel.Rectangular() = corners;
            SyncColumnRanges(sel.selType);
            MovedCaret(sel.RangeMain().caret, previous.caret, false, caretPolicies);
            InvalidateWholeSelection();
        }
    } else if (sel.Count() == 1 || sel.selType != core::Selection::SelTypes::stream) {
        const auto range = VisibleFoldRange(*pdoc, *pcs, previous);
        if (range == previous) return;
        // Only a move outside the old selection lands on an unselected
        // header. A surviving blank line still scopes whole-line edits.
        if (range.Empty() && sel.selType == core::Selection::SelTypes::lines && !previous.Contains(range.caret))
            SetEmptySelection(range.caret);
        else
            SetSelection(range.caret, range.anchor);
    } else {
        AdjustedRanges adjusted;
        for (size_t i = 0; i < sel.Count(); ++i) {
            const auto range = VisibleFoldRange(*pdoc, *pcs, sel.Range(i));
            if (adjusted.ranges.empty()) {
                if (range == sel.Range(i)) continue;
                adjusted.ranges.reserve(sel.Count());
                for (size_t j = 0; j < i; ++j)
                    adjusted.ranges.push_back(sel.Range(j));
            }
            adjusted.ranges.push_back(range);
        }
        if (adjusted.ranges.empty()) return;
        adjusted.main = MergeExpandedRanges(adjusted.ranges, sel.Main(), RangeMerge::Fold);
        ApplyStreamRanges(adjusted);
        ++selectionRevision_;
    }
    if (sel.RangeMain() != previous) {
        EnsureCaretVisible();
        UpdateSystemCaret();
    }
}

bool EditorControl::Core::CollectStreamRanges(StreamEdit edit, AdjustedRanges& adjusted) const {
    const bool inserting =
        edit == StreamEdit::InsertFiltered || edit == StreamEdit::InsertEach || edit == StreamEdit::InsertMain;
    const bool transform = edit == StreamEdit::SelectionEach || IsTextMapping(edit);
    const bool column = sel.IsRectangular() && (inserting || edit == StreamEdit::Overtype || transform);
    if ((!column && !HasStreamRanges()) || pdoc->IsReadOnly()) return true;
    // The editor filters secondary ranges before most edits. Never merge
    // their text into the main range when they will be discarded.
    // ReplaceSel and Paste Once clear the whole rectangle. Typing and
    // Enter can discard its other rows before even looking at their bytes.
    const bool mainOnly = FiltersStreamRanges(edit) && !(column && edit == StreamEdit::InsertMain);
    const bool deleting = edit == StreamEdit::Overtype || (edit == StreamEdit::Backspace && DeletingAtCarets());
    auto& ranges = adjusted.ranges;
    const auto copyRanges = [&] {
        ranges.reserve(sel.Count());
        for (size_t j = 0; j < sel.Count(); ++j)
            ranges.push_back(sel.Range(j));
    };
    for (size_t i = 0; i < sel.Count(); ++i) {
        if (mainOnly && i != sel.Main()) continue;
        auto range = sel.Range(i);
        // The column commands already handle ordinary and virtual carets.
        // Only move a split caret here, before the command starts editing.
        if (column && !range.Length() &&
            (transform || CharacterBoundary(range.caret.Position(), 1) == range.caret.Position()))
            continue;
        // ReplaceSel and Paste Once can clear secondary selections, but
        // never insert at a secondary caret.
        if (edit == StreamEdit::InsertMain && i != sel.Main() && range.Empty()) continue;
        if (deleting && range.Empty()) {
            // Resolve carets on the same character before the first edit
            // exposes its neighbor. Backspace uses the far edge, overtype the near one.
            const auto pos = range.caret.Position();
            const auto fixed = CharacterBoundary(pos, edit == StreamEdit::Backspace ? 1 : -1);
            // At a line ending InsertCharacter inserts without calling
            // DeleteCharacterAt, so its protection check does not run.
            if (edit == StreamEdit::Overtype && vs.ProtectionActive() && pdoc->IsPositionInLineEnd(fixed) &&
                IsProtectedEdit(window_, fixed, fixed))
                return false;
            if (fixed == pos) continue;
            if (vs.ProtectionActive() && window_.IsNativeTrailByte(pos) &&
                RangeContainsProtected(window_.NativeCharacterBoundary(pos, -1),
                                       window_.NativeCharacterBoundary(pos, 1)))
                continue;
            range = core::SelectionRange(fixed);
            adjusted.removeDuplicates = true;
        } else {
            if (!range.Length()) {
                // A purely virtual selection collapses before any document
                // notification can record its other endpoint for Undo.
                if (!range.Empty()) adjusted.hasVirtualSelection = true;
                if (!inserting && edit != StreamEdit::Overtype) continue;
            }
            // Mappings preserve a selection of an individual CR or LF.
            AlignCharacterRange(range, !IsTextMapping(edit));
            // Only the start column determines where replacement text goes.
            // An end beyond the last selected byte would absorb a temporary
            // separator inserted at that byte boundary before the edit.
            if ((inserting || edit == StreamEdit::Overtype) && range.Length() && range.End().VirtualSpace())
                range.EndSet(core::SelectionPosition(range.End().Position()));
            // Carets and virtual selections have no protected bytes. Check
            // the actual insertion point, after aligning split characters.
            if (vs.ProtectionActive() && !range.Length() &&
                (i == sel.Main() || (edit != StreamEdit::InsertMain && !FiltersStreamRanges(edit)))) {
                const auto pos = range.caret.Position();
                if (IsProtectedEdit(window_, pos, pos)) return false;
            }
        }
        if (range == sel.Range(i)) continue;
        // Duplicate only reads the source. Its insertion point is checked
        // with the other destinations after the ranges have been merged.
        if (edit != StreamEdit::SelectionEach && RangeContainsProtected(range)) return false;
        if (ranges.empty()) copyRanges();
        ranges[i] = range;
    }
    // Each rectangle row keeps its own range and direction. Merging or
    // sorting would disconnect the rows from the two selection corners.
    if (column) {
        adjusted.main = sel.Main();
        return true;
    }
    const bool each = edit == StreamEdit::Overtype || edit == StreamEdit::InsertEach;
    // Overlap can predate character alignment. Transform each selected byte
    // once, keeping separate insertion points only for commands that use them.
    const auto mode = each                           ? RangeMerge::Insertion
                      : edit == StreamEdit::CutLines ? RangeMerge::CutLines
                                                     : RangeMerge::Text;
    const bool mergeText =
        edit == StreamEdit::CutLines || edit == StreamEdit::SelectionEach || edit == StreamEdit::MapUnion;
    if (ranges.empty()) {
        if ((each || mergeText) && !FiltersStreamRanges(edit) && !OrderedEditRanges(sel, mode)) {
            copyRanges();
            adjusted.main = MergeExpandedRanges(ranges, sel.Main(), mode);
            if (ranges.size() == sel.Count()) ranges.clear();
        }
        return true;
    }
    if (ranges.size() > 1) {
        adjusted.main = mainOnly || sel.Empty() ? sel.Main() : MergeExpandedRanges(ranges, sel.Main(), mode);
        if (inserting && !mainOnly) adjusted.removeDuplicates = true;
    }
    return true;
}

void EditorControl::Core::ApplyStreamRanges(const AdjustedRanges& adjusted) {
    if (adjusted.ranges.empty()) return;
    if (sel.IsRectangular()) {
        for (size_t i = 0; i < sel.Count(); ++i)
            sel.Range(i) = adjusted.ranges[i];
        return;
    }
    if (sel.Count() == 1) {
        const auto& range = adjusted.ranges.front();
        SetSelection(range.caret, range.anchor);
        return;
    }
    const auto previous = sel.RangeMain().caret;
    InvalidateWholeSelection();
    // A merged stream range may now be the only selection. Don't let
    // ClearSelection expand it again to include an unselected terminator.
    if (sel.selType == core::Selection::SelTypes::lines && adjusted.ranges.size() < sel.Count()) {
        sel.selType = core::Selection::SelTypes::stream;
        sel.SetMoveExtends(false);
    }
    sel.SetRanges(adjusted.ranges);
    sel.SetMain(adjusted.main);
    if (adjusted.removeDuplicates) RemoveDuplicateCarets(sel);
    MovedCaret(sel.RangeMain().caret, previous, false, caretPolicies);
    InvalidateWholeSelection();
}

void EditorControl::Core::AlignStreamRanges(bool ensureVisible) {
    if (sel.selType != core::Selection::SelTypes::stream) return;
    const auto previous = sel.RangeMain().caret;
    bool changed = false;
    for (size_t i = 0; i < sel.Count(); ++i) {
        auto range = sel.Range(i);
        AlignCharacterRange(range);
        if (range == sel.Range(i)) continue;
        if (!changed) InvalidateWholeSelection();
        sel.Range(i) = range;
        changed = true;
    }
    if (changed) {
        RemoveDuplicateCarets(sel);
        MovedCaret(sel.RangeMain().caret, previous, ensureVisible, caretPolicies);
        InvalidateWholeSelection();
    }
}

bool EditorControl::Core::ExtendNativeRectangle(bool right) {
    const auto base = sel.IsRectangular() ? sel.RectangularCopy() : sel.RangeMain();
    const auto from = base.caret.Position();
    const auto byte = right ? from : from - 1;
    if (base.caret.VirtualSpace() || byte < 0 || byte >= pdoc->LengthNoExcept() ||
        !NativeByteRuns::Intersects(*RawNativeBytes(), byte, byte + 1) || pdoc->IsPositionInLineEnd(byte))
        return false;
    const auto to = NativeColumn(right ? Message::PositionAfter : Message::PositionBefore, from, 0);
    if (RangeContainsProtected(std::min(from, to), std::max(from, to))) return false;

    // Editor::HorizontalMove extends the outer corner by a UTF-8 character.
    // Use the native step, then let Scintilla project the intervening rows.
    if (ac.Active()) AutoCompleteCancel();
    if (ct.inCallTipMode) ct.CallTipCancel();
    InvalidateWholeSelection();
    if (!sel.IsRectangular()) sel.DropAdditionalRanges();
    sel.selType = core::Selection::SelTypes::rectangle;
    sel.Rectangular() = core::SelectionRange(core::SelectionPosition(to), base.anchor);
    SetRectangularRange();
    RestoreNativeRectangleRanges();
    MovedCaret(sel.RangeMain().caret, core::SelectionPosition(Sci::invalidPosition), true, caretPolicies);
    InvalidateWholeSelection();
    SetLastXChosen();
    return true;
}

bool EditorControl::Core::MoveNativeCharacter(Message message) {
    using enum Message;
    const bool right = message == CharRight || message == CharRightExtend || message == CharRightRectExtend;
    const bool home = message == HomeDisplay || message == HomeDisplayExtend || message == HomeWrap ||
                      message == HomeWrapExtend || message == VCHomeDisplay || message == VCHomeDisplayExtend ||
                      message == VCHomeWrap || message == VCHomeWrapExtend;
    const bool display = home || message == LineEndDisplay || message == LineEndDisplayExtend ||
                         message == LineEndWrap || message == LineEndWrapExtend;
    if (!display && !right && message != CharLeft && message != CharLeftExtend && message != CharLeftRectExtend)
        return false;
    if (display && (sel.IsRectangular() || !Wrapping() || !window_.UsesNativeCharacterBoundaries())) return false;
    if (sel.selType == core::Selection::SelTypes::lines || !window_.nativeBufferCodePage_ ||
        *window_.nativeBufferCodePage_ == Scintilla::CpUtf8 || RawNativeBytes()->empty())
        return false;
    if (message == CharRightRectExtend || message == CharLeftRectExtend || (sel.IsRectangular() && sel.MoveExtends()))
        return ExtendNativeRectangle(right);
    if (sel.IsRectangular()) return false;

    // Editor::HorizontalMove and SelectionMove at 89b8b36. Only replace the
    // UTF-8 step inside marked text. Keep core selection and virtual-space rules.
    if (ac.Active()) AutoCompleteCancel();
    if (sel.MoveExtends() && !display) message = right ? CharRightExtend : CharLeftExtend;
    const bool extend = sel.MoveExtends() || message == CharRightExtend || message == CharLeftExtend ||
                        message == HomeDisplayExtend || message == HomeWrapExtend || message == VCHomeDisplayExtend ||
                        message == VCHomeWrapExtend || message == LineEndDisplayExtend || message == LineEndWrapExtend;
    InvalidateWholeSelection();
    if (!multipleSelection || !additionalSelectionTyping) sel.DropAdditionalRanges();
    for (size_t index = 0; index < sel.Count(); ++index) {
        auto& range = sel.Range(index);
        // Plain Left/Right collapse to the selection edge in the direction
        // of travel. A byte selection may end inside a native character.
        if (!display && !extend && !range.Empty()) {
            AlignCharacterRange(range);
            range = core::SelectionRange(right ? range.End() : range.Start());
            continue;
        }
        const auto from = range.caret.Position();
        const auto moved = PositionMove(message, range.caret);
        auto next = moved.Position();
        core::SelectionPosition caret;
        if (display) {
            const auto edge = window_.NativeCharacterBoundary(next, home ? 1 : -1);
            if (edge != next) next = DisplayBoundary(*pdoc, message, from, edge);
            caret = MovePositionSoVisible(next, next < from ? -1 : 1);
        } else if (next == from || next <= 0 || next >= pdoc->LengthNoExcept() ||
                   (!NativeByteRuns::Intersects(*RawNativeBytes(), next, next + 1) &&
                    !MixedUtf8(*pdoc, *RawNativeBytes(), next)) ||
                   pdoc->IsPositionInLineEnd(next) || RangeContainsProtected(next - 1, next + 1)) {
            caret = MovePositionSoVisible(moved, moved < range.caret ? -1 : 1);
        } else {
            caret = core::SelectionPosition(NativeColumn(right ? PositionAfter : PositionBefore, from, 0));
        }
        range = extend ? core::SelectionRange(caret, range.anchor) : core::SelectionRange(caret);
        if (extend) {
            AlignCharacterRange(range);
            sel.TrimOtherSelections(index, range);
        }
    }
    RemoveDuplicateCarets(sel);
    MovedCaret(sel.RangeMain().caret, core::SelectionPosition(Sci::invalidPosition), true, caretPolicies);
    InvalidateWholeSelection();
    SetLastXChosen();
    return true;
}

// Removing all text between a lone CR and LF merges the two line endings.
// Keep these rows addressable until their replacement text is in place.
std::vector<Sci::Line> EditorControl::Core::SelectedRowsBetweenCRAndLF(bool overtype) const {
    std::vector<Sci::Line> rows;
    for (size_t i = 0; i < sel.Count(); ++i) {
        const auto& range = sel.Range(i);
        const auto start = range.Start().Position();
        if (!start || pdoc->CharAt(start - 1) != '\r') continue;
        auto end = range.End().Position();
        if (overtype && range.Empty() && !pdoc->IsPositionInLineEnd(start))
            end = window_.Send(Message::PositionAfter, start);
        if (start == end || pdoc->CharAt(end) != '\n') continue;
        const auto line = pdoc->SciLineFromPosition(start);
        // InsertCharacter skips protected ranges individually. Other
        // selections can still replace all the text on their rows.
        if (end == pdoc->LineEnd(line) && !RangeContainsProtected(start, end)) rows.push_back(line);
    }
    return rows;
}

void EditorControl::Core::RestoreRowEndings(const std::vector<Sci::Line>& rows) {
    for (const auto line : rows) {
        const auto start = pdoc->LineStart(line);
        // An empty pasted row still needs two distinct line endings.
        if (start < pdoc->LineEnd(line) && pdoc->IsCrLf(start - 2)) pdoc->DeleteChars(start - 1, 1);
    }
}

int EditorControl::Core::TabAtCarets(Message message) {
    const bool back = message == Message::BackTab;
    const auto needsPadding = [&](const core::SelectionRange& range) {
        return range.Start().VirtualSpace() &&
               pdoc->SciLineFromPosition(range.Start().Position()) == pdoc->SciLineFromPosition(range.End().Position());
    };
    bool pad = false;
    for (size_t i = 0; !back && !pad && i < sel.Count(); ++i)
        pad = needsPadding(sel.Range(i));
    if (!pad && !sel.IsRectangular()) return ScintillaBase::KeyCommand(message);
    if (!back && pdoc->IsReadOnly()) {
        pdoc->CheckReadOnly();
        return 0;
    }
    const CommandUndoGroup group(*this);
    InvalidateWholeSelection();
    {
        // A wide tab can leave the middle row at a different column.
        // Keep each actual caret until we know if one column still fits.
        auto& mode = sel.selType;
        wxON_BLOCK_EXIT_SET(mode, mode);
        if (sel.IsRectangular()) mode = core::Selection::SelTypes::stream;
        if (!back) {
            // Editor::Indent only sees byte positions. Materialize the left
            // edge on short rows before it computes the next stop. Padding
            // itself must not be expanded as a native Tab insertion.
            wxON_BLOCK_EXIT_SET(keyInsertion_, keyInsertion_);
            keyInsertion_ = KeyInsertion::None;
            if (pad && sel.Count() > 1 && !pdoc->tabIndents) PadSharedIndentation(sel.SortedRanges(), true);
            for (size_t i = 0; i < sel.Count(); ++i) {
                if (!needsPadding(sel.Range(i))) continue;
                if (!PrepareVirtualIndentation(sel.Range(i).Start())) return 0;
                sel.Range(i) = core::SelectionRange(RealizeVirtualSpace(sel.Range(i).Start()));
            }
        }
        ScintillaBase::KeyCommand(message);
    }
    if (sel.IsRectangular()) SyncColumnCarets();
    InvalidateWholeSelection();
    if (caretSticky == Scintilla::CaretSticky::Off || (back && caretSticky == Scintilla::CaretSticky::WhiteSpace))
        SetLastXChosen();
    EnsureCaretVisible();
    return 0;
}

// Editor::LinesSplit at Notepad4 89b8b36, with break positions adjusted
// for native characters that the UTF-8 layout sees as separate bytes.
void EditorControl::Core::SplitNativeLines(int pixelWidth) {
    if (RangeContainsProtected(targetRange.start.Position(), targetRange.end.Position())) return;
    if (!pixelWidth) pixelWidth = static_cast<int>(GetTextRectangle().Width());
    const auto eol = pdoc->EOLString();
    const core::UndoGroup undo(pdoc);
    for (auto line = pdoc->SciLineFromPosition(targetRange.start.Position());
         line <= pdoc->SciLineFromPosition(targetRange.end.Position()); ++line) {
        const core::AutoSurface surface(this);
        if (!surface) continue;
        const auto start = pdoc->LineStart(line);
        const auto length = pdoc->LineEnd(line) - start;
        const auto layout = view.RetrieveLineLayout(line, *this);
        view.LayoutLine(*this, surface, vs, layout.get(), pixelWidth, core::LayoutLineOption::AutoUpdate,
                        layout->maxLineLength);
        Sci::Position inserted = 0;
        Sci::Position previous = 0;
        for (int row = 1; row < layout->lines; ++row) {
            Sci::Position offset = layout->LineStart(row);
            if (offset <= previous) continue;
            // Wrap before a character unless it alone exceeds the width.
            const auto base = start + inserted;
            const auto hit = base + offset;
            offset = window_.NativeCharacterBoundary(hit, -1) - base;
            if (offset <= previous) offset = window_.NativeCharacterBoundary(hit, 1) - base;
            if (offset >= length) break;
            const auto added = pdoc->InsertString(start + inserted + offset, eol);
            targetRange.end.Add(added);
            inserted += added;
            previous = offset;
        }
    }
}

intptr_t EditorControl::Core::NativeColumn(Message message, uintptr_t wParam, intptr_t lParam) {
    const auto raw = RawNativeBytes();
    const auto page = static_cast<int>(*window_.nativeBufferCodePage_);
    const auto tabs = static_cast<unsigned>(pdoc->tabInChars);
    const auto original = [&] { return ScintillaBase::WndProc(message, wParam, lParam); };
    const auto needsNativeMeasure = [&](intptr_t start, intptr_t end) {
        // An unmarked prefix or suffix can be part of an apparent UTF-8
        // character whose marked bytes are just outside the query.
        return start < end && (NativeByteRuns::Intersects(*raw, start, end) || MixedUtf8(*pdoc, *raw, start) ||
                               MixedUtf8(*pdoc, *raw, end));
    };
    if (message == Message::PositionRelative || message == Message::PositionRelativeCodeUnits ||
        message == Message::CountCodeUnits) {
        auto pos = pdoc->ClampPositionIntoDocument(static_cast<intptr_t>(wParam));
        if (message == Message::CountCodeUnits) {
            const auto end = pdoc->ClampPositionIntoDocument(lParam);
            if (!needsNativeMeasure(pos, end)) return original();
            intptr_t count = 0;
            for (; pos < end; pos = RelativeStep(window_, *pdoc, *raw, page, pos, 1, true))
                ++count;
            return count;
        }
        const auto limit = lParam < 0 ? 0 : pdoc->LengthNoExcept();
        const int direction = lParam < 0 ? -1 : 1;
        const bool codeUnits = message == Message::PositionRelativeCodeUnits;
        for (; lParam && pos != limit; lParam -= direction)
            pos = RelativeStep(window_, *pdoc, *raw, page, pos, direction, codeUnits);
        return pos;
    }
    if (message == Message::PositionBefore || message == Message::PositionAfter) {
        const auto length = pdoc->LengthNoExcept();
        if (wParam > static_cast<uintptr_t>(length)) return original();
        const auto step = message == Message::PositionAfter ? 1 : -1;
        return CharacterBoundary(static_cast<intptr_t>(wParam) + step, step);
    }
    if (message == Message::CountCharacters || message == Message::CountCharactersAndColumns) {
        auto* count = message == Message::CountCharactersAndColumns
                          ? reinterpret_cast<Scintilla::TextToFindFull*>(lParam)
                          : nullptr;
        auto start = pdoc->ClampPositionIntoDocument(count ? count->chrg.cpMin : static_cast<intptr_t>(wParam));
        const auto end = pdoc->ClampPositionIntoDocument(count ? count->chrg.cpMax : lParam);
        if (!needsNativeMeasure(start, end)) return original();
        start = window_.NativeCharacterBoundary(start, -1);
        const Measurements initial{start, count ? count->chrgText.cpMin : 0, count ? count->chrgText.cpMax : 0};
        const auto result = Measure(*pdoc, *raw, page, initial, end, tabs);
        if (!count) return result.characters;
        count->chrgText = {result.characters, result.column};
        return 0;
    }
    if (message == Message::GetColumn) {
        const auto pos = static_cast<intptr_t>(wParam);
        const auto line = lParam < 0 ? pdoc->SciLineFromPosition(pos) : lParam;
        const auto start = pdoc->LineStart(line);
        const auto end = std::min(pos, pdoc->LineEnd(line));
        if (!needsNativeMeasure(start, end)) return original();
        return Measure(*pdoc, *raw, page, {start, 0, 0}, end, tabs).column;
    }
    const auto* range =
        message == Message::FindColumnEx ? reinterpret_cast<const Scintilla::CharacterRangeFull*>(lParam) : nullptr;
    const auto line = range ? range->cpMin : static_cast<intptr_t>(wParam);
    const auto target = range ? range->cpMax : lParam;
    const auto type = range ? static_cast<ColumnType>(wParam) : ColumnType::Default;
    const auto start = pdoc->LineStart(line);
    const auto end = pdoc->LineEnd(line);
    if (target <= 0) return start;
    if (type == ColumnType::Byte) {
        if (target >= end - start) return end;
        return CharacterBoundary(start + target, -1, false);
    }
    if (!NativeByteRuns::Intersects(*raw, start, end)) return original();
    const auto explicitWidth = static_cast<unsigned>(type) >> InitialLocation::TabWidthShift;
    const auto width = type == ColumnType::Character ? 0 : explicitWidth ? explicitWidth : tabs;
    return Measure(*pdoc, *raw, page, {start, 0, 0}, end, width, target).position;
}
