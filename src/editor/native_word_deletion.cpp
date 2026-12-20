#include "editor/editor_core.h"
#include "editor/character_boundary.h"
#include "editor/command_undo_group.h"
#include "editor/native_byte_runs.h"
#include "editor/platform/native_encoding.h"
#include "editor/target_edit.h"
#include "editor/stream_carets.h"
#include <algorithm>
#include <vector>
#include <wx/scopeguard.h>

namespace core = Scintilla::Internal;
using Scintilla::CharacterClass;

namespace {
enum class WordScan { NextStart, NextEnd, SameClass, WordOnly };

struct WordCharacter {
    CharacterClass type;
    intptr_t width;
};

WordCharacter ReadWordCharacter(EditorControl& editor, const core::Document& doc, const NativeByteRanges& raw,
                                const core::DBCSCharClassify& dbcs, intptr_t position, bool left) {
    const auto byte = left ? position - 1 : position;
    if (!NativeByteRuns::Intersects(raw, byte, byte + 1)) {
        const auto ch = left ? doc.CharacterBefore(position) : doc.CharacterAfter(position);
        return {doc.WordCharacterClass(ch.character), ch.widthBytes};
    }
    // Share the cached character boundaries used by plain Left/Right.
    // GB18030 uses the GBK classifier for pairs and Unicode for four-byte characters.
    const auto start = left ? editor.NativeCharacterBoundary(byte, -1) : position;
    const auto end = left ? position : editor.NativeCharacterBoundary(byte + 1, 1);
    const auto width = end - start;
    const auto lead = doc.UCharAt(start);
    if (width == 4) {
        char bytes[4];
        doc.GetCharRange(bytes, start, width);
        const auto scalar = NativeDefaultEncodingCharacter({bytes, sizeof(bytes)}, Gb18030CodePage);
        return {doc.WordCharacterClass(scalar), width};
    }
    if (width == 2) {
        const auto pair = core::CharacterExtracted::DBCS(lead, doc.UCharAt(start + 1));
        return {dbcs.ClassifyCharacter(pair.character), width};
    }
    return {lead < 0x80 ? doc.WordCharacterClass(lead) : dbcs.ClassifyCharacter(lead), width};
}

// Document::WordPartLeft/Right groups adjacent non-ASCII characters. A
// native trail byte can otherwise masquerade as a letter or underscore.
intptr_t WordPartBoundary(EditorControl& editor, const core::Document& doc, const NativeByteRanges& raw,
                          const core::DBCSCharClassify& dbcs, intptr_t position, bool left) {
    bool nonAscii = false;
    while (left ? position > 0 : position < doc.LengthNoExcept()) {
        const auto width = ReadWordCharacter(editor, doc, raw, dbcs, position, left).width;
        const auto lead = doc.UCharAt(left ? position - width : position);
        if (lead >= 0x80) {
            nonAscii = true;
        } else if (nonAscii) {
            break;
        } else if (!doc.IsWordPartSeparator(lead)) {
            // Keep the core's ASCII case, punctuation and digit rules. A
            // backward scan may include the trail just before the ASCII run.
            if (!left) return doc.WordPartRight(position);
            const auto start = doc.WordPartLeft(position);
            return editor.NativeCharacterBoundary(start, 1);
        }
        position += left ? -width : width;
    }
    return position;
}

// Document::NextWordStart, NextWordEnd and ExtendWordSelect at Notepad4 89b8b36, with the pinned DBCS
// classifier for retained native characters inside the UTF-8 document.
intptr_t WordBoundary(EditorControl& editor, const core::Document& doc, const NativeByteRanges& raw,
                      const core::DBCSCharClassify& dbcs, intptr_t position, bool left, WordScan scan) {
    // Moving to the next start or previous end consumes spaces after the run.
    const bool trailingSpaces = scan == (left ? WordScan::NextEnd : WordScan::NextStart);
    const bool leadingSpaces = scan == (left ? WordScan::NextStart : WordScan::NextEnd);
    std::optional<CharacterClass> group;
    while (left ? position > 0 : position < doc.LengthNoExcept()) {
        const auto [current, width] = ReadWordCharacter(editor, doc, raw, dbcs, position, left);
        if (scan == WordScan::WordOnly && current < CharacterClass::word) break;
        if (group && current != *group && (!trailingSpaces || current != CharacterClass::space)) break;
        if (!leadingSpaces || current != CharacterClass::space) group = current;
        position += left ? -width : width;
    }
    return position;
}
} // namespace

bool EditorControl::UsesDbcsCodePage() const {
    return core::IsDBCSCodePage(static_cast<int>(nativeBufferCodePage_.value_or(0)));
}

bool EditorControl::IsNativeWordStart(intptr_t position) {
    bool result = false;
    if (UsesNativeCharacterBoundaries())
        core_->RunNativeOperation([&] { result = core_->IsNativeWordRange(position, std::nullopt); });
    return result;
}

bool EditorControl::Core::IsNativeWordRange(intptr_t start, std::optional<intptr_t> end) {
    const auto length = pdoc->LengthNoExcept();
    if (start < 0 || start >= length || window_.NativeCharacterBoundary(start, -1) != start) return false;
    if (end && (start >= *end || *end > length || window_.NativeCharacterBoundary(*end, 1) != *end)) return false;
    const auto raw = RawNativeBytes();
    const auto& dbcs = NativeWordClasses(static_cast<int>(*window_.nativeBufferCodePage_));
    // Document::IsWordAt tests the two edges independently, including punctuation.
    const auto edge = [&](intptr_t position, bool ending) {
        const auto before =
            position == 0 ? CharacterClass::space : ReadWordCharacter(window_, *pdoc, *raw, dbcs, position, true).type;
        const auto after = position == length ? CharacterClass::space
                                              : ReadWordCharacter(window_, *pdoc, *raw, dbcs, position, false).type;
        return before != after && (ending ? before : after) >= CharacterClass::punctuation;
    };
    return edge(start, false) && (!end || edge(*end, true));
}

const core::DBCSCharClassify& EditorControl::Core::NativeWordClasses(int page) {
    if (page == Gb18030CodePage) page = core::cp936;
    // Completion can query many word boundaries. Expand the page's classification table once.
    if (page != nativeWordPage_ || !nativeWordClasses_) {
        nativeWordClasses_ = std::make_unique<core::DBCSCharClassify>(page);
        nativeWordPage_ = page;
    }
    return *nativeWordClasses_;
}

intptr_t EditorControl::Core::NativeWordPosition(intptr_t position, bool left, bool onlyWord) {
    position = pdoc->ClampPositionIntoDocument(position);
    position = window_.NativeCharacterBoundary(position, left ? 1 : -1);
    const auto& dbcs = NativeWordClasses(static_cast<int>(*window_.nativeBufferCodePage_));
    const auto end = WordBoundary(window_, *pdoc, *RawNativeBytes(), dbcs, position, left,
                                  onlyWord ? WordScan::WordOnly : WordScan::SameClass);
    return SnapToCharacterBoundary(window_, end, left ? BoundaryDirection::Backward : BoundaryDirection::Forward);
}

void EditorControl::Core::RepairNativeMouseWord(core::Point point, bool initial) {
    if (selectionUnit != TextUnit::word || !HaveMouseCapture() || !window_.UsesNativeCharacterBoundaries()) return;
    // Editor::WordSelection classifies the backing UTF-8 bytes. A retained
    // trail byte can look like punctuation, so repair both ends of the word.
    if (initial) {
        auto hit = CharacterBoundary(PositionFromLocation(point, false, true), -1);
        if (pdoc->IsLineEndPosition(hit)) {
            if (hit == pdoc->LineStartPosition(hit)) return;
            hit = CharacterBoundary(hit - 1, -1);
        }
        wordSelectAnchorStartPos = NativeWordPosition(CharacterBoundary(hit + 1, 1), true, false);
        wordSelectAnchorEndPos = NativeWordPosition(hit, false, false);
        WordSelection(wordSelectInitialCaretPos);
        return;
    }
    // Match the core's directional rule: use the character on the inside
    // of the moving edge and never extend through an empty line.
    const auto hit = PositionFromLocation(point);
    if (hit < wordSelectAnchorStartPos && !pdoc->IsLineEndPosition(hit)) {
        const auto start = NativeWordPosition(CharacterBoundary(hit + 1, 1), true, false);
        if (start != sel.MainCaret()) TrimAndSetSelection(start, wordSelectAnchorEndPos);
    } else if (hit > wordSelectAnchorEndPos && hit > pdoc->LineStartPosition(hit)) {
        const auto end = NativeWordPosition(CharacterBoundary(hit - 1, -1), false, false);
        if (end != sel.MainCaret()) TrimAndSetSelection(end, wordSelectAnchorStartPos);
    }
}

bool EditorControl::Core::MoveNativeWord(Scintilla::Message message) {
    using enum Scintilla::Message;
    const bool left = message == WordLeft || message == WordLeftExtend || message == WordLeftEnd ||
                      message == WordLeftEndExtend || message == WordPartLeft || message == WordPartLeftExtend;
    const bool part = message == WordPartLeft || message == WordPartLeftExtend || message == WordPartRight ||
                      message == WordPartRightExtend;
    if (!left && !part && message != WordRight && message != WordRightExtend && message != WordRightEnd &&
        message != WordRightEndExtend)
        return false;
    const auto page = static_cast<int>(window_.nativeBufferCodePage_.value_or(0));
    if (!window_.UsesNativeCharacterBoundaries() || sel.selType != core::Selection::SelTypes::stream) return false;

    if (ac.Active()) AutoCompleteCancel();
    if (ct.inCallTipMode) ct.CallTipCancel();
    const bool extend = sel.MoveExtends() || message == WordLeftExtend || message == WordRightExtend ||
                        message == WordLeftEndExtend || message == WordRightEndExtend ||
                        message == WordPartLeftExtend || message == WordPartRightExtend;
    const bool toEnd = message == WordLeftEnd || message == WordRightEnd || message == WordLeftEndExtend ||
                       message == WordRightEndExtend;
    const auto& dbcs = NativeWordClasses(page);
    InvalidateWholeSelection();
    if (!multipleSelection || !additionalSelectionTyping) sel.DropAdditionalRanges();
    for (size_t index = 0; index < sel.Count(); ++index) {
        auto& range = sel.Range(index);
        auto from = range.caret.Position();
        from = window_.NativeCharacterBoundary(from, left ? 1 : -1);
        const auto next = part ? WordPartBoundary(window_, *pdoc, *RawNativeBytes(), dbcs, from, left)
                               : WordBoundary(window_, *pdoc, *RawNativeBytes(), dbcs, from, left,
                                              toEnd ? WordScan::NextEnd : WordScan::NextStart);
        auto caret = MovePositionSoVisible(next, left ? -1 : 1);
        // A valid native boundary may fall inside an accidental UTF-8 sequence.
        if (caret.Position() != next && NativeByteRuns::Intersects(*RawNativeBytes(), next, next + 1) &&
            !pdoc->IsPositionInLineEnd(next) && pcs->GetVisible(pdoc->SciLineFromPosition(next)) &&
            !RangeContainsProtected(next, caret.Position()))
            caret = core::SelectionPosition(next);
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

bool EditorControl::Core::DeleteAtCarets(Scintilla::Message message, bool wordShortcut) {
    using enum Scintilla::Message;
    if (pdoc->IsReadOnly()) return false;
    // DeleteColumn handles line fragments on a retained rectangle and
    // keeps its rows separate even when a deletion would join CR and LF.
    if (sel.IsRectangular() && additionalSelectionTyping && (message == DelLineLeft || message == DelLineRight))
        return false;
    const bool stream = sel.selType == core::Selection::SelTypes::stream;
    if (message == Clear && (!stream || !DeletingAtCarets())) return false;
    const bool filtered = !additionalSelectionTyping && sel.Count() > 1;
    // Let DeleteWord select its single-caret command (including virtual
    // Backspace and empty-line deletion) before filtering the other ranges.
    if (filtered && stream && wordShortcut) return false;
    const auto erase = [&] {
        // Discarding secondary ranges or column corners is tentative until
        // a writable row changes. Record the original selection before filtering.
        const bool tentative = filtered || sel.IsRectangular();
        RunSelectionEdit([&] { DeleteCaretRanges(message, wordShortcut); },
                         tentative ? SelectionCommit::OnTextChange : SelectionCommit::OnSuccess);
        return true;
    };
    if (filtered) return erase();
    // The core uses the raw caret as one end of every word or line
    // deletion. Resolve split characters before even the first edit,
    // including on secondary ranges retained in line mode.
    const auto split = [&](Sci::Position pos) { return CharacterBoundary(pos, -1) != pos; };
    const auto hasVirtualCaret = [&] {
        for (size_t i = 0; i < sel.Count(); ++i)
            if (sel.Range(i).caret.VirtualSpace()) return true;
        return false;
    };
    // The core collapses forward selections and clears leftward virtual
    // columns before checking protection. Plan those edits per range first.
    if ((stream || sel.IsRectangular()) && message != Clear && vs.ProtectionActive() &&
        (!sel.Empty() || hasVirtualCaret()))
        return erase();
    if (sel.Count() == 1) {
        const auto caret = sel.RangeMain().caret;
        // Dropping rectangle rows also requires dropping their corners.
        // Otherwise Redo reconstructs the original column around the edit.
        if ((sel.IsRectangular() && !additionalSelectionTyping) || split(caret.Position())) return erase();
        if (!caret.VirtualSpace()) return false;
        // Word and line deletion start at the active caret even when the
        // anchor is elsewhere. Only a writable join can require padding.
        if (message == DelLineRight) return true;
        if (message != Clear && message != DelWordRight && message != DelWordRightEnd) return false;
        return caret.Position() == pdoc->LengthNoExcept() || erase();
    }
    // Even independent rows share a native byte history. Plan all of
    // their spans before deleting the first character or line fragment.
    if (HasStreamRanges() && !RawNativeBytes()->empty()) return erase();
    const auto hasSplitCaret = [&] {
        for (size_t i = 0; i < sel.Count(); ++i)
            if (split(sel.Range(i).caret.Position())) return true;
        return false;
    };
    // In line mode a secondary caret may overlap the main row's deletion.
    // Plan all such ranges against the same document, as for stream carets.
    if (!HasStreamRanges()) {
        if (!hasSplitCaret()) return false;
    } else if (message == Clear) {
        // Removing a separator can pair a previously isolated lead with
        // the next caret's character. Resolve native spans before editing.
        if (!window_.UsesNativeCharacterBoundaries() && !hasVirtualCaret() && !hasSplitCaret()) return false;
    } else if ((message == DelLineLeft || message == DelLineRight) && (message == DelLineLeft || !hasVirtualCaret()) &&
               !hasSplitCaret() && DistinctCaretLines().size() == sel.Count()) {
        // Preserve the core's selection and Undo behavior on independent rows.
        return false;
    }
    return erase();
}

void EditorControl::Core::DeleteCaretRanges(Scintilla::Message message, bool wordShortcut) {
    using enum Scintilla::Message;
    const bool left = message == DelLineLeft || message == DelWordLeft;
    const bool toLineEdge = message == DelLineLeft || message == DelLineRight;
    const bool toWordEnd = message == DelWordRightEnd;
    if (ac.Active()) AutoCompleteCancel();
    if (ct.inCallTipMode) ct.CallTipCancel();
    std::vector<std::pair<Sci::Position, Sci::Position>> ranges;
    ranges.reserve(sel.Count());
    const CommandUndoGroup group(*this);
    FilterSelections();
    if (sel.IsRectangular() && !additionalSelectionTyping) {
        // The original corners still span rows dropped by FilterSelections.
        sel.selType = core::Selection::SelTypes::stream;
        sel.SetMoveExtends(false);
    }
    const auto page = static_cast<int>(window_.nativeBufferCodePage_.value_or(0));
    const bool native = window_.UsesNativeCharacterBoundaries();
    const auto boundaryAt = [&](Sci::Position pos) -> Sci::Position {
        if (message == Clear) return window_.Send(PositionAfter, pos);
        const auto line = pdoc->SciLineFromPosition(pos);
        const auto start = pdoc->LineStart(line);
        if (toLineEdge) return left ? start : pdoc->LineEnd(line);
        if (wordShortcut && left && pos == start) return line ? pdoc->LineEnd(line - 1) : start;
        if (wordShortcut && left && pos <= pdoc->GetLineIndentPosition(line)) return start;
        if (wordShortcut && !left && start == pdoc->LineEnd(line)) return pdoc->LineStart(line + 1);
        if (native)
            return WordBoundary(window_, *pdoc, *RawNativeBytes(), NativeWordClasses(page), pos, left,
                                toWordEnd ? WordScan::NextEnd : WordScan::NextStart);
        return toWordEnd ? pdoc->NextWordEnd(pos, 1) : pdoc->NextWordStart(pos, left ? -1 : 1);
    };
    const bool pad = !left && message != DelLineRight && (message != Clear || sel.Count() == 1);
    if (pad) {
        std::vector<core::SelectionRange*> carets;
        for (size_t i = 0; i < sel.Count(); ++i) {
            auto& range = sel.Range(i);
            const auto pos = range.caret.Position();
            if (!range.caret.VirtualSpace() || pos == pdoc->LengthNoExcept()) continue;
            if (vs.ProtectionActive() && RangeContainsProtected(pos, boundaryAt(pos))) continue;
            range = core::SelectionRange(range.caret);
            // On an empty row Ctrl+Delete removes the row without padding it.
            if (wordShortcut && pdoc->IsLineStartPosition(pos))
                range.ClearVirtualSpace();
            else
                carets.push_back(&range);
        }
        if (!carets.empty()) {
            // Rebuilding a blank prefix can move even a physical caret on
            // the same row. Preserve every column before finding word spans.
            for (size_t i = 0; i < sel.Count(); ++i)
                if (!sel.Range(i).caret.VirtualSpace()) carets.push_back(&sel.Range(i));
            std::ranges::sort(carets, {}, &core::SelectionRange::caret);
            PadSharedIndentation(carets);
            for (auto* range : carets) {
                if (!range->caret.VirtualSpace()) continue;
                if (!PrepareVirtualIndentation(range->caret)) return;
                *range = core::SelectionRange(RealizeVirtualSpace(range->caret));
            }
        }
    }
    // Resolve every boundary before a deletion can expose a different
    // word or join CR and LF, moving a later caret onto the preceding row.
    std::vector<std::pair<size_t, Sci::Position>> virtualCarets;
    for (size_t i = 0; i < sel.Count(); ++i) {
        auto& range = sel.Range(i);
        const auto caret = range.caret;
        if (caret.VirtualSpace() && (!left || (wordShortcut && pdoc->IsLineStartPosition(caret.Position())))) {
            if (left) range.BackSpaceVirtual();
            // Another deletion reaching this line end clears its virtual columns.
            // Preserve the result of this caret's own command before merging duplicates.
            if (range.Empty() && range.caret.VirtualSpace()) virtualCarets.emplace_back(i, range.caret.VirtualSpace());
            continue;
        }
        const auto pos = CharacterBoundary(caret.Position(), left ? 1 : -1);
        // Multiple Delete never removes a line ending.
        if (message == Clear && sel.Count() > 1 && pdoc->IsPositionInLineEnd(pos)) continue;
        const auto boundary = boundaryAt(pos);
        const auto [from, to] = std::minmax(pos, boundary);
        if (RangeContainsProtected(from, to)) continue;
        if (left)
            range.ClearVirtualSpace();
        else if (message != Clear)
            range = core::SelectionRange(caret);
        if (from < to) ranges.emplace_back(from, to);
    }
    std::ranges::sort(ranges);
    size_t count = 0;
    for (const auto& range : ranges) {
        if (count && ranges[count - 1].second >= range.first)
            ranges[count - 1].second = std::max(ranges[count - 1].second, range.second);
        else
            ranges[count++] = range;
    }
    const bool prepare = count > 1 && !RawNativeBytes()->empty();
    wxON_BLOCK_EXIT0([&] {
        if (prepare) nativeBytes_.FinishRangeEdits();
    });
    if (prepare) {
        nativeBytes_.ReserveRangeEdits(0);
        // Overlapping words and adjacent characters create one Undo action
        // per merged span. Deletion below starts with the rightmost span.
        if (pdoc->IsCollectingUndo()) {
            for (size_t i = 0; i < count; ++i)
                nativeBytes_.ReserveRangeDeletion(ranges[i].first, ranges[i].second);
        }
    }
    const auto lines = pdoc->LinesTotal();
    while (count) {
        const auto [start, end] = ranges[--count];
        if (!pdoc->DeleteChars(start, end - start)) break;
    }
    for (const auto& [index, space] : virtualCarets) {
        const auto pos = sel.Range(index).caret.Position();
        if (pdoc->IsLineEndPosition(pos)) sel.Range(index) = core::SelectionRange(core::SelectionPosition(pos, space));
    }
    if (sel.IsRectangular()) SyncColumnRanges(sel.selType);
    RepairAfterDeletion(lines);
    RemoveDuplicateCarets(sel);
    MovedCaret(sel.RangeMain().caret, core::SelectionPosition(Sci::invalidPosition), true, caretPolicies);
    InvalidateWholeSelection();
    SetLastXChosen();
}

bool EditorControl::Core::DeleteNativeWordOrLine(Scintilla::Message message) {
    using enum Scintilla::Message;
    const bool left = message == DelWordLeft || message == DelLineLeft;
    if (!left && message != DelWordRight && message != DelWordRightEnd && message != DelLineRight) return false;
    const auto page = static_cast<int>(window_.nativeBufferCodePage_.value_or(0));
    if (!window_.UsesNativeCharacterBoundaries()) return false;

    // ScintillaBase::KeyCommand and Editor::DelWordOrLine, preserving
    // virtual space, protected ranges, multi-caret order and undo grouping.
    if (ac.Active()) AutoCompleteCancel();
    if (ct.inCallTipMode) ct.CallTipCancel();
    if (!additionalSelectionTyping) {
        InvalidateWholeSelection();
        sel.DropAdditionalRanges();
    }
    const core::UndoGroup undo(pdoc, sel.Count() > 1 || !left);
    for (size_t i = 0; i < sel.Count(); ++i) {
        if (left)
            sel.Range(i).ClearVirtualSpace();
        else
            sel.Range(i) = core::SelectionRange(RealizeVirtualSpace(sel.Range(i).caret));
        auto caret = sel.Range(i).caret.Position();
        caret = window_.NativeCharacterBoundary(caret, left ? 1 : -1);
        const auto scan = message == DelWordRightEnd ? WordScan::NextEnd : WordScan::NextStart;
        const auto boundary = message == DelLineLeft    ? pdoc->LineStartPosition(caret)
                              : message == DelLineRight ? pdoc->LineEndPosition(caret)
                                                        : WordBoundary(window_, *pdoc, *RawNativeBytes(),
                                                                       NativeWordClasses(page), caret, left, scan);
        const auto start = left ? boundary : caret;
        const auto end = left ? caret : boundary;
        if (!RangeContainsProtected(start, end)) pdoc->DeleteChars(start, end - start);
    }
    RemoveDuplicateCarets(sel);
    MovedCaret(sel.RangeMain().caret, core::SelectionPosition{}, true, caretPolicies);
    InvalidateWholeSelection();
    SetLastXChosen();
    return true;
}
