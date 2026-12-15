#include "editor/editor_core.h"
#include "editor/command_undo_group.h"
#include "editor/character_boundary.h"
#include "editor/target_edit.h"
#include "editor/stream_carets.h"
#include "editor/bookmarks.h"
#include "editor/ascii_character.h"
#include "editor/generated/completion_constants.h"
#include <cstring>
#include <utility>
#include <ScintillaTypes.h>
#include <SciLexer.h>
#include <algorithm>
#include <numeric>
#include <string>
#include <string_view>
#include <vector>

using Scintilla::Message;

namespace {
std::string IndentPadding(EditorControl& editor) {
    using enum Scintilla::Message;
    auto padding = editor.Send(GetIndent);
    char character = ' ';
    if (editor.Send(GetTabIndents)) {
        if (!editor.Send(GetUseTabs))
            padding = editor.Send(GetTabWidth);
        else {
            padding = 1;
            character = '\t';
        }
    }
    return std::string(static_cast<size_t>(padding), character);
}

void AppendClosingLine(EditorControl& editor, intptr_t line, bool delimiter, std::string_view leadingWhitespace,
                       std::string_view keywordEnd, std::string& insertion) {
    using enum Scintilla::Message;
    const auto next = editor.Send(GetCharAt, editor.Send(PositionFromLine, line));
    if (!keywordEnd.empty() || (delimiter && (next == '}' || next == ']' || next == ')'))) {
        const auto eol = static_cast<Scintilla::EndOfLine>(editor.Send(GetEOLMode));
        insertion += eol == Scintilla::EndOfLine::Lf ? "\n" : eol == Scintilla::EndOfLine::Cr ? "\r" : "\r\n";
        insertion += leadingWhitespace;
        insertion += keywordEnd;
    }
}

// Original keyword indentation uses the selected dialect and its folding list.
enum AutoIndentType { AutoIndentType_None, AutoIndentType_IndentOnly, AutoIndentType_IndentAndClose };
bool ContainsAsciiIgnoringCase(std::string_view text, std::string_view needle) {
    return std::search(text.begin(), text.end(), needle.begin(), needle.end(),
                       [](unsigned char left, unsigned char right) {
                           return Ascii::Lower(left) == Ascii::Lower(right);
                       }) != text.end();
}
#include "editor/generated/keyword_indentation.h"

void AdjustKeywordIndent(EditorControl& editor, intptr_t line, bool& indent, std::string_view& keywordEnd) {
    if (!indent || (editor.Send(Message::GetFoldLevel, line) & std::to_underlying(Scintilla::FoldLevel::HeaderFlag)))
        return;
    const auto parent = editor.Send(Message::GetFoldParent, line);
    if (parent + 1 != line) {
        indent = false;
        keywordEnd = {};
        return;
    }
    const auto child = editor.Send(Message::GetLastChild, parent, -1);
    if (editor.Send(Message::LineLength, child)) keywordEnd = {};
}
} // namespace

void EditorControl::IndentLines(bool forwards) {
    Send(forwards ? Message::LineIndent : Message::LineDedent);
}

namespace {
namespace core = Scintilla::Internal;
struct IndentBlock {
    Sci::Line first;
    Sci::Line last;
    size_t index;
    bool reverse;
    bool main;
    bool multiline;
    Sci::Position virtualSpace = 0;
};

bool UsesStreamEndpoint(const core::Selection& selection, size_t index) noexcept {
    // Line mode expands only the main range. A secondary range ending at
    // column zero still excludes that row, including on repeated indents.
    using SelTypes = core::Selection::SelTypes;
    return selection.selType == SelTypes::stream || (selection.selType == SelTypes::lines && index != selection.Main());
}

std::vector<IndentBlock> IndentBlocks(const core::Selection& selection, const core::Document& doc, Message message) {
    std::vector<IndentBlock> blocks;
    std::vector<IndentBlock> independent;
    const bool tabKey = message == Message::Tab || message == Message::BackTab;
    const bool rectangle = selection.IsRectangular();
    const auto count = rectangle ? 1 : selection.Count();
    blocks.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const auto range = rectangle ? selection.RectangularCopy() : selection.Range(i);
        const auto first = doc.SciLineFromPosition(range.Start().Position());
        auto last = doc.SciLineFromPosition(range.End().Position());
        const bool multiline = first < last;
        if (tabKey && !multiline) {
            // Preserve inline stops and single-line replacements. Only a
            // leading caret or BackTab inside indentation rewrites the row.
            if (!doc.tabIndents || (message == Message::BackTab && range.caret.VirtualSpace()) ||
                (message == Message::Tab && !range.Empty()) ||
                range.caret.Position() > doc.GetLineIndentPosition(first)) {
                independent.push_back({first, last, i, false, i == selection.Main(), false});
                continue;
            }
        }
        // Only a stream selection crossing a line break excludes its final
        // column-zero endpoint. A selected prefix includes its own line.
        if (UsesStreamEndpoint(selection, i) && first < last && range.End().Position() == doc.LineStart(last)) --last;
        blocks.push_back({first, last, i, range.caret <= range.anchor, rectangle || i == selection.Main(), multiline,
                          range.caret.VirtualSpace()});
    }
    if (blocks.empty()) return independent;

    // Disjoint byte ranges can still cover the same logical row. Merge
    // overlapping line spans, retaining selection order and the main direction.
    std::ranges::stable_sort(blocks, {}, &IndentBlock::first);
    size_t current = 0;
    for (size_t i = 1; i < blocks.size(); ++i) {
        auto& block = blocks[current];
        const auto next = blocks[i];
        if (next.first > block.last) {
            blocks[++current] = next;
            continue;
        }
        block.last = std::max(block.last, next.last);
        if (next.main || (!block.main && next.index < block.index)) block.reverse = next.reverse;
        block.index = std::min(block.index, next.index);
        block.main |= next.main;
        block.multiline |= next.multiline;
        // On a blank row Tab pads to the furthest caret before indenting
        // the shared whitespace once. Keep the earliest index for ordering.
        block.virtualSpace = std::max(block.virtualSpace, next.virtualSpace);
    }
    blocks.resize(current + 1);
    blocks.insert(blocks.end(), independent.begin(), independent.end());
    std::ranges::sort(blocks, {}, &IndentBlock::index);
    return blocks;
}
} // namespace

bool EditorControl::Core::IndentTouchesProtected(Message message) const noexcept {
    const bool tabKey =
        (message == Message::Tab || message == Message::BackTab) && sel.selType != core::Selection::SelTypes::lines;
    for (size_t i = 0; i < sel.Count(); ++i) {
        const auto& range = sel.Range(i);
        const auto start = range.Start().Position();
        const auto end = range.End().Position();
        const auto first = pdoc->SciLineFromPosition(start);
        auto last = pdoc->SciLineFromPosition(end);
        if (tabKey && first == last) {
            const bool replace = message == Message::Tab;
            if (replace && IsProtectedEdit(window_, start, end)) return true;
            // Virtual padding can append after protected whitespace. Only
            // the following indentation step would rewrite that prefix.
            if (!pdoc->tabIndents || (!replace && range.caret.VirtualSpace())) continue;
            const auto indent = pdoc->GetLineIndentPosition(first);
            const auto pos = replace ? start : range.caret.Position();
            if (pos > indent) continue;
            // Removing the selection can expose more leading whitespace.
            auto limit = indent;
            if (replace && end > indent) {
                limit = end;
                while (pdoc->CharAt(limit) == ' ' || pdoc->CharAt(limit) == '\t')
                    ++limit;
            }
            if (RangeContainsProtected(pdoc->LineStart(first), limit)) return true;
            continue;
        }
        if (UsesStreamEndpoint(sel, i) && first < last && end == pdoc->LineStart(last)) --last;
        for (auto line = first; line <= last; ++line) {
            const auto left = pdoc->LineStart(line);
            const auto indent = pdoc->GetLineIndentPosition(line);
            // Document::Indent skips blank rows. On an unindented text
            // row, only forward indentation writes at the line start.
            if (left == indent &&
                (message == Message::LineDedent || message == Message::BackTab || left == pdoc->LineEnd(line)))
                continue;
            if (IsProtectedEdit(window_, left, indent)) return true;
        }
    }
    return false;
}

int EditorControl::Core::TabAtStreamRanges(Message message) {
    const auto blocks = IndentBlocks(sel, *pdoc, message);
    // Tab stops depend on earlier insertions and leading dedents.
    // Keep the user's selection order separately for the final carets.
    const auto start = [&](const IndentBlock& block) { return sel.Range(block.index).Start(); };
    const bool mixedTabRanges =
        message == Message::Tab && !sel.Empty() &&
        std::ranges::any_of(blocks, [&](const IndentBlock& block) { return sel.Range(block.index).Empty(); });
    const bool columnDependent = message == Message::Tab ? !pdoc->useTabs || mixedTabRanges : pdoc->tabIndents;
    const bool reorder = columnDependent && !std::ranges::is_sorted(blocks, {}, start);
    if (!mixedTabRanges && !reorder && blocks.size() == sel.Count()) {
        const core::UndoGroup group(pdoc, message == Message::BackTab);
        const auto result = ApplyKeyCommand(message);
        if (message == Message::BackTab) RemoveDuplicateCarets(sel);
        return result;
    }
    std::vector<size_t> order;
    if (reorder) {
        order.resize(blocks.size());
        std::iota(order.begin(), order.end(), size_t{});
        std::ranges::stable_sort(order, {}, [&](size_t i) { return start(blocks[i]); });
    }
    std::vector<core::SelectionRange> ranges;
    ranges.reserve(blocks.size());
    size_t main = 0;
    for (size_t i = 0; i < blocks.size(); ++i) {
        const auto& block = blocks[reorder ? order[i] : i];
        if (block.main) main = ranges.size();
        if (block.multiline) {
            // Keep the exclusive end at column zero so the core treats the
            // range as a block even when it covers just one complete row.
            ranges.emplace_back(pdoc->LineStart(block.last + 1), pdoc->LineStart(block.first));
            if (block.reverse) ranges.back().Swap();
        } else if (block.virtualSpace) {
            ranges.emplace_back(core::SelectionPosition(pdoc->LineEnd(block.first), block.virtualSpace));
        } else {
            ranges.push_back(sel.Range(block.index));
        }
    }
    if (mixedTabRanges) {
        // Deleting a range pulls a trailing empty caret back to its start.
        // Insert there first, then replace each adjacent range. Nonempty
        // ranges follow insertions at their start, unlike empty carets.
        for (size_t i = ranges.size() - 1; i > 0; --i) {
            auto& caret = ranges[i];
            auto& left = ranges[i - 1];
            if (!caret.Empty() || !left.Length() || left.End() != caret.Start()) continue;
            const auto pos = left.Start().Position();
            const auto line = pdoc->SciLineFromPosition(pos);
            if (left.End().Position() > pdoc->LineEnd(line) ||
                (pdoc->tabIndents && pos <= pdoc->GetLineIndentPosition(line)))
                continue;
            caret = left;
            left = core::SelectionRange(pos);
        }
    }
    const CommandUndoGroup group(*this);
    int result = 0;
    RunSelectionEdit([&] {
        InvalidateWholeSelection();
        sel.SetRanges(ranges);
        sel.SetMain(main);
        result = ApplyKeyCommand(message);
        if (reorder && sel.Count() == order.size()) {
            for (size_t i = 0; i < order.size(); ++i)
                ranges[order[i]] = sel.Range(i);
            sel.SetRanges(ranges);
            sel.SetMain(order[main]);
        }
        if (message == Message::BackTab) RemoveDuplicateCarets(sel);
    });
    return result;
}

int EditorControl::Core::IndentCaretLines(Message message) {
    // For an existing stream selection the original read-only command
    // still selects the affected lines. A lone caret must stay in place.
    if (pdoc->IsReadOnly() && sel.selType == core::Selection::SelTypes::stream && sel.Count() == 1 && !sel.Empty())
        return ScintillaBase::KeyCommand(message);
    const auto blocks = IndentBlocks(sel, *pdoc, message);
    const CommandUndoGroup group(*this);
    auto original = sel;
    const auto revision = window_.DocumentRevision();
    InvalidateWholeSelection();
    // A failed allocation while building or editing the temporary line
    // ranges must still reach the selection restoration below.
    int result = 0;
    RunNativeOperation([&] {
        sel.selType = core::Selection::SelTypes::stream;
        size_t main = 0;
        for (size_t i = 0; i < blocks.size(); ++i) {
            const auto& block = blocks[i];
            const auto end = pdoc->LineEnd(block.last);
            // Editor::Indent skips a single row if either endpoint is at its start.
            const core::SelectionRange range(end, block.first == block.last ? end : pdoc->LineStart(block.first));
            if (i == 0)
                sel.SetSelection(range);
            else
                sel.AddSelectionWithoutTrim(range);
            if (block.main) main = i;
        }
        sel.SetMain(main);
        result = ApplyIndent(message);
    });
    InvalidateWholeSelection();
    if (revision == window_.DocumentRevision()) {
        sel = std::move(original);
    } else if (original.IsRectangular()) {
        const auto& block = blocks.front();
        sel.selType = core::Selection::SelTypes::thin;
        sel.Rectangular() = core::SelectionRange(pdoc->LineStart(block.last), pdoc->LineStart(block.first));
        if (block.reverse) sel.Rectangular().Swap();
        SetRectangularRange();
    } else {
        sel.selType = original.selType;
        for (size_t i = 0; i < blocks.size(); ++i) {
            const auto& block = blocks[i];
            auto& range = sel.Range(i);
            const auto end = UsesStreamEndpoint(sel, i) ? pdoc->LineStart(block.last + 1) : pdoc->LineEnd(block.last);
            range = core::SelectionRange(end, pdoc->LineStart(block.first));
            if (block.reverse) range.Swap();
        }
    }
    InvalidateWholeSelection();
    SetLastXChosen();
    EnsureCaretVisible();
    return result;
}

int EditorControl::Core::ApplyIndent(Message message) {
    if (message == Message::LineIndent) return ScintillaBase::KeyCommand(message);
    const Scintilla::Internal::UndoGroup group(pdoc);
    // Removing the last indentation between a lone CR and an LF would
    // collapse two logical lines. Complete the CR before dedenting the row.
    bool widened = false;
    for (size_t i = 0; !pdoc->IsReadOnly() && i < sel.Count(); ++i) {
        const auto range = sel.Range(i);
        const auto first = pdoc->SciLineFromPosition(range.Start().Position());
        auto last = pdoc->SciLineFromPosition(range.End().Position());
        if (first == last && message == Message::BackTab) {
            if (!pdoc->tabIndents || range.caret.VirtualSpace()) continue;
        } else if (range.End().Position() == pdoc->LineStart(last)) {
            --last;
        }
        for (auto line = last; line >= first; --line) {
            const auto start = pdoc->LineStart(line);
            if (!start || pdoc->CharAt(start - 1) != '\r') continue;
            const auto end = pdoc->LineEnd(line);
            if (start == end || pdoc->CharAt(end) != '\n' || pdoc->GetLineIndentPosition(line) != end ||
                pdoc->GetLineIndentation(line) > pdoc->IndentSize())
                continue;
            if (!pdoc->InsertString(start, "\n")) return 0;
            widened = true;
        }
    }
    if (widened) FixSelectionBoundaries(window_);
    if (message == Message::BackTab) return TabAtCarets(message);
    return ScintillaBase::KeyCommand(message);
}

// Adapted from Notepad4 EditAutoC.cpp::EditAutoIndent, pinned 89b8b36.
// Copyright and license: licenses/Notepad4.txt. Delimiter/colon/comment rules
// are scheme independent; keyword/fold rules use the selected original scheme.
void TypingAssistance::IndentNewLine() {
    using Scintilla::Message;
    // Editor::NewLine inserts every separator before sending one notification
    // per caret (two for CRLF, filtered in CharacterAdded). Even an unindented
    // line consumes its notification.
    const auto count = editor_.Send(Message::GetSelections);
    intptr_t index = 0;
    if (count > 1) {
        // A line split several times inherits indentation from the fragment
        // above it. Visit the new lines top to bottom without reordering sel.
        if (!nextIndentSelection_) {
            indentOrder_.clear();
            indentOrder_.reserve(static_cast<size_t>(count));
            for (intptr_t i = 0; i < count; ++i)
                indentOrder_.emplace_back(editor_.Send(Message::GetSelectionNCaret, i), i);
            if (!std::ranges::is_sorted(indentOrder_)) std::ranges::sort(indentOrder_);
        }
        if (nextIndentSelection_ >= indentOrder_.size()) return;
        index = indentOrder_[nextIndentSelection_++].second;
    }
    if (index >= count) return;
    // Earlier indentation may have moved this caret since the first notification.
    const auto position = editor_.Send(Message::GetSelectionNCaret, index);
    const auto line = editor_.Send(Message::LineFromPosition, position);
    if (line <= 0) return;
    const auto previousStart = editor_.Send(Message::PositionFromLine, line - 1);
    const auto previousEnd = editor_.Send(Message::GetLineEndPosition, line - 1);
    if (previousEnd == previousStart && EditorBookmarks::Remove(editor_, line - 1)) EditorBookmarks::Add(editor_, line);
    const auto length = editor_.Send(Message::LineLength, line - 1);
    if (length < 2) return;
    std::string previous(static_cast<size_t>(length) + 1, '\0');
    editor_.Send(Message::GetLine, line - 1, reinterpret_cast<intptr_t>(previous.data()));
    const auto contentLength = static_cast<size_t>(previousEnd - previousStart);
    // A native trail byte can look like an opening bracket or brace.
    const char last = contentLength && !editor_.IsNativeTrailByte(previousEnd - 1) ? previous[contentLength - 1] : '\0';
    const bool delimiter = last == '{' || last == '[' || last == '(';
    const bool comment = (last == '*' || last == '!') && contentLength >= 3 && previous[contentLength - 3] == '/' &&
                         previous[contentLength - 2] == '*';
    bool indent = delimiter || last == ':' || comment;
    const auto first = previous.find_first_not_of(" \t");
    std::string insertion = previous.substr(0, first);
    const auto leading = static_cast<intptr_t>(insertion.size());
    std::string_view keywordEnd;
    if (!indent && styles_.autoIndentWordStyle != 0 && first < contentLength &&
        editor_.Send(Message::GetStyleIndexAt, previousStart + leading) == styles_.autoIndentWordStyle) {
        AutoIndentType type;
        const char* end = EditKeywordIndent(SyntaxFor(styles_.language), previous.c_str() + first, &type);
        if (end) keywordEnd = end;
        indent = type != AutoIndentType_None;
        if (type == AutoIndentType_IndentAndClose && end) AdjustKeywordIndent(editor_, line, indent, keywordEnd);
    }
    auto caret = position + leading;
    if (indent) {
        if (comment) {
            insertion += " *";
            caret += 2;
        } else {
            const auto padding = IndentPadding(editor_);
            insertion += padding;
            caret += static_cast<intptr_t>(padding.size());
        }
        AppendClosingLine(editor_, line, delimiter, std::string_view(previous.data(), static_cast<size_t>(leading)),
                          keywordEnd, insertion);
    }
    if (!insertion.empty()) {
        const auto revision = editor_.DocumentRevision();
        if (count > 1) {
            // AddText collapses all selections to the main caret. A target
            // insertion lets the other carets move with the document.
            editor_.Send(Message::SetTargetRange, position, position);
            editor_.Send(Message::ReplaceTarget, insertion.size(), reinterpret_cast<intptr_t>(insertion.data()));
            if (editor_.DocumentRevision() != revision) {
                editor_.Send(Message::SetSelectionNAnchor, index, caret);
                editor_.Send(Message::SetSelectionNCaret, index, caret);
            }
            return;
        }
        editor_.Send(Message::AddText, insertion.size(), reinterpret_cast<intptr_t>(insertion.data()));
        if (indent && editor_.DocumentRevision() != revision) editor_.Send(Message::SetSel, caret, caret);
    }
}
