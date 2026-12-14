#include "editor/editor_core.h"
#include "editor/character_boundary.h"
#include "editor/command_undo_group.h"
#include "editor/native_byte_runs.h"
#include "editor/target_edit.h"
#include <algorithm>
#include <vector>

namespace core = Scintilla::Internal;
using Scintilla::CharacterClass;

namespace {
enum class WordScan { NextStart, NextEnd, SameClass, WordOnly };

struct WordCharacter {
    CharacterClass type;
    intptr_t width;
};

WordCharacter ReadWordCharacter(const core::Document& doc, const NativeByteRanges& raw,
                                const core::DBCSCharClassify& dbcs, intptr_t position, bool left,
                                intptr_t& chainStart) {
    const auto pair = [&](intptr_t start) {
        return dbcs.IsLeadByte(doc.UCharAt(start)) && dbcs.IsTrailByte(doc.UCharAt(start + 1));
    };
    const auto byte = left ? position - 1 : position;
    const auto range = std::ranges::upper_bound(raw, byte, {}, &NativeByteRange::end);
    CharacterClass current;
    intptr_t width;
    if (range == raw.end() || byte < range->start) {
        const auto ch = left ? doc.CharacterBefore(position) : doc.CharacterAfter(position);
        current = doc.WordCharacterClass(ch.character);
        width = ch.widthBytes;
    } else {
        if (left) {
            // Every adjacent pair in this chain is valid. Pair from its
            // start, reusing that boundary on subsequent backward steps.
            if (byte < chainStart) {
                chainStart = byte;
                while (chainStart > range->start && pair(chainStart - 1))
                    --chainStart;
            }
            width = (position - chainStart) % 2 ? 1 : 2;
        } else {
            width = position + 1 < range->end && pair(position) ? 2 : 1;
        }
        const auto start = left ? position - width : position;
        const auto lead = doc.UCharAt(start);
        if (width == 2)
            current = dbcs.ClassifyCharacter(core::CharacterExtracted::DBCS(lead, doc.UCharAt(start + 1)).character);
        else
            current = lead < 0x80 ? doc.WordCharacterClass(lead) : dbcs.ClassifyCharacter(lead);
    }
    return {current, width};
}

// Document::WordPartLeft/Right groups adjacent non-ASCII characters. A
// native trail byte can otherwise masquerade as a letter or underscore.
intptr_t WordPartBoundary(EditorControl& editor, const core::Document& doc, const NativeByteRanges& raw,
                          const core::DBCSCharClassify& dbcs, intptr_t position, bool left) {
    auto chainStart = position;
    bool nonAscii = false;
    while (left ? position > 0 : position < doc.LengthNoExcept()) {
        const auto width = ReadWordCharacter(doc, raw, dbcs, position, left, chainStart).width;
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
            return start + editor.IsNativeTrailByte(start);
        }
        position += left ? -width : width;
    }
    return position;
}

// Document::NextWordStart, NextWordEnd and ExtendWordSelect at Notepad4 89b8b36, with the pinned DBCS
// classifier for retained native characters inside the UTF-8 document.
intptr_t WordBoundary(const core::Document& doc, const NativeByteRanges& raw, const core::DBCSCharClassify& dbcs,
                      intptr_t position, bool left, WordScan scan) {
    // Moving to the next start or previous end consumes spaces after the run.
    const bool trailingSpaces = scan == (left ? WordScan::NextEnd : WordScan::NextStart);
    const bool leadingSpaces = scan == (left ? WordScan::NextStart : WordScan::NextEnd);
    auto chainStart = position;
    std::optional<CharacterClass> group;
    while (left ? position > 0 : position < doc.LengthNoExcept()) {
        const auto [current, width] = ReadWordCharacter(doc, raw, dbcs, position, left, chainStart);
        if (scan == WordScan::WordOnly && current < CharacterClass::word) break;
        if (group && current != *group && (!trailingSpaces || current != CharacterClass::space)) break;
        if (!leadingSpaces || current != CharacterClass::space) group = current;
        position += left ? -width : width;
    }
    return position;
}
} // namespace

bool EditorControl::UsesNativeWordBoundaries() const {
    return core::IsDBCSCodePage(static_cast<int>(nativeBufferCodePage_.value_or(0))) && !RawNativeBytes()->empty();
}

bool EditorControl::IsNativeWordStart(intptr_t position) {
    bool result = false;
    if (UsesNativeWordBoundaries())
        core_->RunNativeOperation([&] { result = core_->IsNativeWordRange(position, std::nullopt); });
    return result;
}

bool EditorControl::Core::IsNativeWordRange(intptr_t start, std::optional<intptr_t> end) {
    const auto length = pdoc->LengthNoExcept();
    if (start < 0 || start >= length || window_.IsNativeTrailByte(start)) return false;
    if (end && (start >= *end || *end > length || window_.IsNativeTrailByte(*end))) return false;
    const auto raw = RawNativeBytes();
    const auto& dbcs = NativeWordClasses(static_cast<int>(*window_.nativeBufferCodePage_));
    // Document::IsWordAt tests the two edges independently, including punctuation.
    const auto edge = [&](intptr_t position, bool ending) {
        // Only the immediate predecessor is needed. Its cached boundary
        // avoids a fresh backward scan through the entire native word.
        auto chainStart = position - 1;
        if (position && IsNativeTrailByte(chainStart)) --chainStart;
        const auto before = position == 0 ? CharacterClass::space
                                          : ReadWordCharacter(*pdoc, *raw, dbcs, position, true, chainStart).type;
        const auto after = position == length ? CharacterClass::space
                                              : ReadWordCharacter(*pdoc, *raw, dbcs, position, false, chainStart).type;
        return before != after && (ending ? before : after) >= CharacterClass::punctuation;
    };
    return edge(start, false) && (!end || edge(*end, true));
}

const core::DBCSCharClassify& EditorControl::Core::NativeWordClasses(int page) {
    // Completion can query many word boundaries. Expand the page's classification table once.
    if (page != nativeWordPage_ || !nativeWordClasses_) {
        nativeWordClasses_ = std::make_unique<core::DBCSCharClassify>(page);
        nativeWordPage_ = page;
    }
    return *nativeWordClasses_;
}

intptr_t EditorControl::Core::NativeWordPosition(intptr_t position, bool left, bool onlyWord) {
    position = pdoc->ClampPositionIntoDocument(position);
    if (window_.IsNativeTrailByte(position)) position += left ? 1 : -1;
    const auto& dbcs = NativeWordClasses(static_cast<int>(*window_.nativeBufferCodePage_));
    const auto end = WordBoundary(*pdoc, *RawNativeBytes(), dbcs, position, left,
                                  onlyWord ? WordScan::WordOnly : WordScan::SameClass);
    return SnapToCharacterBoundary(window_, end, left ? BoundaryDirection::Backward : BoundaryDirection::Forward);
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
    if (!core::IsDBCSCodePage(page) || RawNativeBytes()->empty() || sel.selType != core::Selection::SelTypes::stream)
        return false;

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
        if (window_.IsNativeTrailByte(from)) from += left ? 1 : -1;
        const auto next = part ? WordPartBoundary(window_, *pdoc, *RawNativeBytes(), dbcs, from, left)
                               : WordBoundary(*pdoc, *RawNativeBytes(), dbcs, from, left,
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
    sel.RemoveDuplicates();
    MovedCaret(sel.RangeMain().caret, core::SelectionPosition(Sci::invalidPosition), true, caretPolicies);
    InvalidateWholeSelection();
    SetLastXChosen();
    return true;
}

bool EditorControl::Core::DeleteAtCarets(Scintilla::Message message, bool wordShortcut) {
    using enum Scintilla::Message;
    if (sel.selType != core::Selection::SelTypes::stream || pdoc->IsReadOnly()) return false;
    if (sel.Count() == 1 || (!additionalSelectionTyping && message != Clear)) {
        const auto caret = sel.RangeMain().caret;
        if (message == Clear && sel.Empty() && CharacterBoundary(caret.Position(), -1) != caret.Position()) {
            RunSelectionEdit([&] { DeleteCaretRanges(message, wordShortcut); });
            return true;
        }
        if (!sel.RangeMain().Empty() || !caret.VirtualSpace()) return false;
        // A single Delete can join the following line, but never beyond EOF.
        return message == DelLineRight ||
               ((message == Clear || message == DelWordRight || message == DelWordRightEnd) &&
                caret.Position() == pdoc->LengthNoExcept());
    }
    const auto hasVirtualCaret = [&] {
        for (size_t i = 0; i < sel.Count(); ++i)
            if (sel.Range(i).caret.VirtualSpace()) return true;
        return false;
    };
    // Removing a separator can pair a previously isolated lead with the
    // next caret's character. Resolve all native spans before editing.
    if (message == Clear) {
        if (!sel.Empty()) return false;
        if (!window_.UsesNativeWordBoundaries() && !hasVirtualCaret()) {
            bool aligned = true;
            for (size_t i = 0; i < sel.Count() && aligned; ++i) {
                const auto pos = sel.Range(i).caret.Position();
                aligned = CharacterBoundary(pos, -1) == pos;
            }
            if (aligned) return false;
        }
    }
    // For line deletion, disjoint rows retain the core's original selection
    // and Undo behavior unless realizing a virtual caret would add padding.
    if ((message == DelLineLeft || message == DelLineRight) && DistinctCaretLines().size() == sel.Count() &&
        (message == DelLineLeft || !hasVirtualCaret()))
        return false;
    RunSelectionEdit([&] { DeleteCaretRanges(message, wordShortcut); });
    return true;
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
    // Realizing a rightward caret can change offsets in every later row.
    // On an empty row Ctrl+Delete removes the row without padding it.
    if (!left) {
        for (size_t i = 0; i < sel.Count(); ++i) {
            auto& range = sel.Range(i);
            if (!range.caret.VirtualSpace() && range.Empty()) continue;
            if (range.caret.VirtualSpace() &&
                (message == Clear || message == DelLineRight || range.caret.Position() == pdoc->LengthNoExcept()))
                range = core::SelectionRange(range.caret);
            else if (wordShortcut && pdoc->IsLineStartPosition(range.caret.Position()))
                range.ClearVirtualSpace();
            else
                range = core::SelectionRange(RealizeVirtualSpace(range.caret));
        }
    }
    // Resolve every boundary before a deletion can expose a different
    // word or join CR and LF, moving a later caret onto the preceding row.
    const auto raw = RawNativeBytes();
    const auto page = static_cast<int>(window_.nativeBufferCodePage_.value_or(0));
    const bool native = core::IsDBCSCodePage(page) && !raw->empty();
    for (size_t i = 0; i < sel.Count(); ++i) {
        auto caret = sel.Range(i).caret;
        if (!left && caret.VirtualSpace()) continue;
        if (left) {
            if (wordShortcut && caret.VirtualSpace() && pdoc->IsLineStartPosition(caret.Position())) {
                caret.SetVirtualSpace(caret.VirtualSpace() - 1);
                sel.Range(i) = core::SelectionRange(caret);
                continue;
            }
            sel.Range(i).ClearVirtualSpace();
        }
        const auto pos = CharacterBoundary(caret.Position(), left ? 1 : -1);
        const auto line = pdoc->SciLineFromPosition(pos);
        const auto start = pdoc->LineStart(line);
        auto boundary = pos;
        if (message == Clear) {
            // Multiple Delete never removes a line ending.
            if (sel.Count() > 1 && pdoc->IsPositionInLineEnd(pos)) continue;
            boundary = window_.Send(PositionAfter, pos);
        } else if (toLineEdge) {
            boundary = left ? start : pdoc->LineEnd(line);
        } else if (wordShortcut && left && pos == start) {
            if (line) boundary = pdoc->LineEnd(line - 1);
        } else if (wordShortcut && left && pos <= pdoc->GetLineIndentPosition(line)) {
            boundary = start;
        } else if (wordShortcut && !left && start == pdoc->LineEnd(line)) {
            boundary = pdoc->LineStart(line + 1);
        } else if (native) {
            boundary = WordBoundary(*pdoc, *raw, NativeWordClasses(page), pos, left,
                                    toWordEnd ? WordScan::NextEnd : WordScan::NextStart);
        } else {
            boundary = toWordEnd ? pdoc->NextWordEnd(pos, 1) : pdoc->NextWordStart(pos, left ? -1 : 1);
        }
        const auto [from, to] = std::minmax(pos, boundary);
        if (from < to && !RangeContainsProtected(from, to)) ranges.emplace_back(from, to);
    }
    std::ranges::sort(ranges);
    size_t count = 0;
    for (const auto& range : ranges) {
        if (count && ranges[count - 1].second >= range.first)
            ranges[count - 1].second = std::max(ranges[count - 1].second, range.second);
        else
            ranges[count++] = range;
    }
    const auto lines = pdoc->LinesTotal();
    while (count) {
        const auto [start, end] = ranges[--count];
        if (!pdoc->DeleteChars(start, end - start)) break;
    }
    RepairJoinedCharacters(window_, lines);
    sel.RemoveDuplicates();
    MovedCaret(sel.RangeMain().caret, core::SelectionPosition(Sci::invalidPosition), true, caretPolicies);
    InvalidateWholeSelection();
    SetLastXChosen();
}

bool EditorControl::Core::DeleteNativeWordOrLine(Scintilla::Message message) {
    using enum Scintilla::Message;
    const bool left = message == DelWordLeft || message == DelLineLeft;
    if (!left && message != DelWordRight && message != DelWordRightEnd && message != DelLineRight) return false;
    const auto page = static_cast<int>(window_.nativeBufferCodePage_.value_or(0));
    if (!core::IsDBCSCodePage(page) || RawNativeBytes()->empty()) return false;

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
        if (window_.IsNativeTrailByte(caret)) caret += left ? 1 : -1;
        const auto scan = message == DelWordRightEnd ? WordScan::NextEnd : WordScan::NextStart;
        const auto boundary = message == DelLineLeft ? pdoc->LineStartPosition(caret)
                              : message == DelLineRight
                                  ? pdoc->LineEndPosition(caret)
                                  : WordBoundary(*pdoc, *RawNativeBytes(), NativeWordClasses(page), caret, left, scan);
        const auto start = left ? boundary : caret;
        const auto end = left ? caret : boundary;
        if (!RangeContainsProtected(start, end)) pdoc->DeleteChars(start, end - start);
    }
    sel.RemoveDuplicates();
    MovedCaret(sel.RangeMain().caret, core::SelectionPosition{}, true, caretPolicies);
    InvalidateWholeSelection();
    SetLastXChosen();
    return true;
}
