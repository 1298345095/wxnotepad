#include "editor/character_boundary.h"
#include "editor/command_undo_group.h"
#include "editor/editor_core.h"
#include "editor/target_edit.h"
#include <wx/scopeguard.h>
#include <algorithm>
#include <vector>

using Scintilla::Message;

namespace {
bool ProtectedLineMove(const auto& core, Sci::Line first, Sci::Line last, bool upwards) {
    // A block rotation moves the adjacent row as well, including its
    // separator. At EOF the core may replace the preceding separator.
    const auto start = core.pdoc->LineStart(upwards ? first - 1 : first);
    const auto end = core.pdoc->LineStart(upwards ? last + 1 : last + 2);
    return core.RangeContainsProtected(start, end);
}

bool PrepareLineMove(EditorControl& editor, intptr_t first, intptr_t last, bool upwards, Scintilla::EndOfLine& mode) {
    using enum Scintilla::Message;
    // The core rotates two adjacent blocks, deleting the selected one
    // before finding its destination by line number. Keep each of the
    // three new boundaries from joining CR to LF during that rotation.
    const auto after = upwards ? last + 1 : last + 2;
    if (editor.Send(GetReadOnly)) return true;
    const auto left = editor.Send(PositionFromLine, upwards ? first - 1 : first);
    const auto right = editor.Send(PositionFromLine, upwards ? first : last + 1);
    const auto end = editor.Send(PositionFromLine, after);
    const auto joins = [&](intptr_t before, intptr_t next) {
        return before > 0 && editor.Send(GetCharAt, before - 1) == '\r' && editor.Send(GetCharAt, next) == '\n';
    };
    const TargetEditGroup edit(editor, false);
    if (joins(left, right)) {
        if (!edit.Insert(right, "\r")) return false;
    } else if (after == editor.Send(GetLineCount)) {
        // At EOF the core drops the left block's last separator and
        // generates one after the right block in the current mode.
        using enum Scintilla::EndOfLine;
        // Either direction can rotate an empty final row after a lone CR.
        if ((mode == Lf && right == end && left > 0 && editor.Send(GetCharAt, left - 1) == '\r') ||
            (!upwards && mode == Cr && first < last && editor.Send(GetCharAt, left) == '\n'))
            mode = CrLf;
        return true;
    } else if (joins(end, left)) {
        if (!edit.Insert(end, "\n")) return false;
    } else if (joins(right, end)) {
        if (!edit.Insert(right, "\n")) return false;
    } else {
        return true;
    }
    // The original endpoint may now be inside the widened separator.
    editor.Send(SetSel, editor.Send(PositionFromLine, first), editor.Send(PositionFromLine, last + 1));
    return true;
}
} // namespace

bool EditorControl::Core::TransposeAcrossMixedEndings() {
    const auto line = pdoc->SciLineFromPosition(sel.MainCaret());
    if (!line || pdoc->IsReadOnly()) return false;
    if (RangeContainsProtected(pdoc->LineStart(line - 1), pdoc->LineEnd(line))) return true;

    // LineTranspose swaps content while leaving separators in place.
    // It clears both rows first. Even a temporary CR/LF join transfers
    // the intervening row's markers to its neighbour.
    const auto start = pdoc->LineStart(line);
    const auto separator = pdoc->LineEnd(line - 1);
    if (start - separator != 1) return false;
    const auto previous = pdoc->LineStart(line - 1);
    const auto end = pdoc->LineEnd(line);
    const bool beforeLF = previous > 0 && pdoc->CharAt(previous - 1) == '\r' && pdoc->CharAt(separator) == '\n';
    const bool afterCR = pdoc->CharAt(separator) == '\r' && pdoc->CharAt(end) == '\n';
    if (!beforeLF && !afterCR) return false;

    const Scintilla::Internal::UndoGroup group(pdoc);
    if (pdoc->InsertString(beforeLF ? separator : start, beforeLF ? "\r" : "\n")) {
        // Appending LF at the caret can leave it inside the widened separator.
        SetEmptySelection(start + 1);
        ScintillaBase::KeyCommand(Message::LineTranspose);
        // Only an incoming empty row needs the widened separator permanently.
        if (beforeLF ? start != end : previous != separator)
            pdoc->DeleteChars(pdoc->LineEnd(line - 1) + (beforeLF ? 0 : 1), 1);
    }
    return true;
}

void EditorControl::Core::ReverseSelectedLines() {
    // Editor::LineReverse swaps the contents, leaving separators at their
    // original rows. Keep both separators while each pair is empty.
    const auto range = sel.RangeMain();
    if (range.Empty()) return;
    const bool whole = sel.selType == Scintilla::Internal::Selection::SelTypes::lines;
    const auto first = pdoc->SciLineFromPosition(range.Start().Position());
    const auto last = pdoc->SciLineFromPosition(range.End().Position() - (whole ? 0 : 1));
    if (first >= last || RangeContainsProtected(pdoc->LineStart(first), pdoc->LineEnd(last))) return;
    std::vector<Sci::Line> rows;
    for (auto line = first; line <= last; ++line) {
        if (!line || line - first == last - line) continue;
        const auto start = pdoc->LineStart(line);
        if (pdoc->CharAt(start - 1) != '\r') continue;
        if (pdoc->CharAt(pdoc->LineEnd(line)) == '\n') rows.push_back(line);
    }
    const CommandUndoGroup group(*this);
    WithSeparateRowEndings(rows, [&] {
        if (!whole) {
            ScintillaBase::KeyCommand(Message::LineReverse);
            return;
        }
        // LineReverse treats the end as exclusive. An empty EOF row has no
        // separator to include, so swap the outer pair before reversing the rest.
        auto begin = first;
        auto limit = last + 1;
        const auto start = pdoc->LineStart(first);
        if (pdoc->LineStart(last) == pdoc->LengthNoExcept()) {
            const auto length = pdoc->LineEnd(first) - start;
            if (length) {
                auto copy = CopyDocumentRange(start, start + length);
                if (InsertDocumentCopy(pdoc->LengthNoExcept(), std::move(copy)) != length) return;
                if (!pdoc->DeleteChars(start, length)) return;
            }
            ++begin;
            --limit;
        }
        if (limit - begin > 1) {
            sel.RangeMain() = Scintilla::Internal::SelectionRange(pdoc->LineStart(limit), pdoc->LineStart(begin));
            ScintillaBase::KeyCommand(Message::LineReverse);
        }
        const auto end = pdoc->LineEnd(last);
        if (range.caret < range.anchor)
            SetSelection(start, end);
        else
            SetSelection(end, start);
    });
}

void EditorControl::Core::DuplicateSelectedLines() {
    // Line mode excludes the final separator. Insert it before the copy,
    // keeping the original endpoints and any following row in place.
    const auto& range = sel.RangeMain();
    const auto start = range.Start().Position();
    const auto end = range.End().Position();
    const auto next = LineSelectionRange(range.caret, range.anchor, true).End().Position();
    const auto separator = next == end ? std::string(pdoc->EOLString()) : RangeText(end, next);
    InsertLineCopy(start, end, separator);
}

bool EditorControl::Core::InsertLineCopy(Sci::Position start, Sci::Position end, std::string_view separator) {
    // Reserve native byte origins for the entire insertion before writing
    // the separator. A rejected copy must not leave an extra blank line.
    auto copy = CopyDocumentRange(start, end);
    if ((separator == "\n" && end > 0 && pdoc->CharAt(end - 1) == '\r') ||
        (separator == "\r" && (copy.bytes.empty() ? pdoc->CharAt(end) == '\n' : copy.bytes.starts_with('\n'))))
        separator = "\r\n";
    copy.bytes.insert(0, separator);
    for (auto& span : copy.raw) {
        span.start += static_cast<intptr_t>(separator.size());
        span.end += static_cast<intptr_t>(separator.size());
    }
    return InsertDocumentCopy(end, std::move(copy)) != 0;
}

std::vector<Sci::Line> EditorControl::Core::DistinctCaretLines() const {
    std::vector<Sci::Line> rows;
    rows.reserve(sel.Count());
    for (size_t i = 0; i < sel.Count(); ++i)
        rows.push_back(pdoc->SciLineFromPosition(sel.Range(i).caret.Position()));
    std::ranges::sort(rows, std::greater{});
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
    return rows;
}

bool EditorControl::Core::DuplicateCaretLines() {
    const bool native = !RawNativeBytes()->empty();
    // A rectangle has one range per row. Expanding the main range in
    // line mode can leave other carets on that same row.
    if (!native && (sel.Count() < 2 || sel.IsRectangular())) return false;
    const auto rows = DistinctCaretLines();
    if (!native && rows.size() == sel.Count()) return false;

    // Editor::Duplicate inserts once per range. Visit each original row
    // once from the bottom, leaving every caret registered for adjustment.
    for (const auto line : rows)
        if (!InsertLineCopy(pdoc->LineStart(line), pdoc->LineEnd(line), pdoc->EOLString())) break;
    return true;
}

bool EditorControl::Core::MoveStreamBlock(bool upwards) {
    const auto first = pdoc->SciLineFromPosition(SelectionStart().Position());
    const auto end = SelectionEnd().Position();
    auto last = pdoc->SciLineFromPosition(end);
    // A stream endpoint at the next line start excludes that row, even at EOF.
    if (last > first && end == pdoc->LineStart(last)) --last;
    if (upwards ? first == 0 : last + 1 >= pdoc->LinesTotal()) return false;
    if (ProtectedLineMove(*this, first, last, upwards)) return false;

    auto& mode = pdoc->eolMode;
    wxON_BLOCK_EXIT_SET(mode, mode);
    if (!PrepareLineMove(window_, first, last, upwards, mode)) return false;
    // Editor::MoveSelectedLines derives the source line from its screen
    // position. Hidden rows share that position with the next visible row.
    if (!pcs->GetVisible(first) && !pdoc->IsReadOnly()) {
        WndProc(Message::EnsureVisible, first, 0);
        if (!pcs->GetVisible(first)) return false;
    }
    ScintillaBase::WndProc(upwards ? Message::MoveSelectedLinesUp : Message::MoveSelectedLinesDown, 0, 0);
    return true;
}

void EditorControl::MoveLines(bool upwards) {
    // Notepad4 Edit.cpp::EditMoveUp/EditMoveDown at 89b8b36.
    const auto caret = Send(Message::GetCurrentPos);
    const auto anchor = Send(Message::GetAnchor);
    const auto caretLine = Send(Message::LineFromPosition, caret);
    const auto anchorLine = Send(Message::LineFromPosition, anchor);
    const bool singleLine = caretLine == anchorLine;
    // Only a stream selection excludes a final endpoint at column zero.
    // Rectangular and thin selections include every row they span.
    const auto mode = static_cast<Scintilla::SelectionMode>(Send(Message::GetSelectionMode));
    const bool includeLastRow = mode != Scintilla::SelectionMode::Stream;
    auto first = std::min(caretLine, anchorLine);
    auto last = std::max(caretLine, anchorLine);
    if (!singleLine && !includeLastRow && std::max(caret, anchor) <= Send(Message::PositionFromLine, last)) --last;
    if (upwards ? first == 0 : last + 1 >= Send(Message::GetLineCount)) return;
    // Check before navigating to the destination or collapsing a shaped selection.
    if (singleLine) {
        const auto lower = upwards ? first : first + 1;
        if (core_->RangeContainsProtected(Send(Message::PositionFromLine, lower - 1),
                                          Send(Message::GetLineEndPosition, lower)))
            return;
    } else if (ProtectedLineMove(*core_, first, last, upwards)) {
        return;
    }

    const CommandUndoGroup group(*core_);
    core_->RunSelectionEdit([&] {
        if (singleLine) {
            const auto destination = caretLine + (upwards ? -1 : 1);
            const auto start = Send(Message::PositionFromLine, caretLine);
            const auto end = Send(Message::GetLineEndPosition, caretLine);
            const bool writable = !Send(Message::GetReadOnly);
            const auto offset = [&](intptr_t position, intptr_t other) {
                if (!writable || mode == Scintilla::SelectionMode::Lines) return position - start;
                // Transpose moves content only. A byte inside CRLF belongs
                // at the end of this row even when the destination uses LF.
                const auto direction = position < other ? BoundaryDirection::Backward : BoundaryDirection::Forward;
                return std::min(end, SnapToCharacterBoundary(*this, position, direction)) - start;
            };
            const auto anchorOffset = offset(anchor, caret);
            const auto caretOffset = offset(caret, anchor);
            const auto original = core_->sel.IsRectangular() ? core_->sel.RectangularCopy() : core_->sel.RangeMain();
            if (!upwards) Send(Message::GotoLine, destination);
            Send(Message::LineTranspose);
            const auto target = Send(Message::PositionFromLine, destination);
            SetSelectionAfterEdit(*this, target + anchorOffset, target + caretOffset);
            // Transpose keeps the row's text. Restore each virtual endpoint
            // after SetSel has placed the physical bytes on the new row.
            if (writable) {
                if (original.anchor.VirtualSpace())
                    Send(Message::SetSelectionNAnchorVirtualSpace, 0, original.anchor.VirtualSpace());
                if (original.caret.VirtualSpace())
                    Send(Message::SetSelectionNCaretVirtualSpace, 0, original.caret.VirtualSpace());
                // Rectangle copies the main range into the two corners.
                // Thin only switches the mode, so initialize its corners first.
                if (mode == Scintilla::SelectionMode::Thin)
                    Send(Message::ChangeSelectionMode, std::to_underlying(Scintilla::SelectionMode::Rectangle));
                if (includeLastRow) Send(Message::ChangeSelectionMode, std::to_underlying(mode));
            }
            Send(Message::ChooseCaretX);
        } else {
            const bool finalBlank = includeLastRow && Send(Message::PositionFromLine, last) == Send(Message::GetLength);
            // Line mode would expand the core's exclusive end to include the
            // following line. Select the exact block once, including empty lines.
            if (includeLastRow) {
                Send(Message::SetSel, Send(Message::PositionFromLine, first),
                     Send(Message::PositionFromLine, last + 1));
            } else if (Send(Message::GetSelections) > 1) {
                // ClearSelection would delete all ranges while copying only the main block.
                Send(Message::SetSel, anchor, caret);
            }
            // An empty final line has no bytes to include in the stream range.
            // Move the preceding part first, then swap the final two lines.
            if (!core_->MoveStreamBlock(upwards)) return;
            if (upwards) {
                if (finalBlank && !Send(Message::GetReadOnly)) {
                    Send(Message::GotoLine, last);
                    Send(Message::LineTranspose);
                }
                --first;
            } else {
                ++first;
                last += 2;
            }
            const auto start = Send(Message::PositionFromLine, first);
            const auto end = Send(Message::PositionFromLine, last);
            Send(Message::SetSel, caret < anchor ? end : start, caret < anchor ? start : end);
        }
    });
}
