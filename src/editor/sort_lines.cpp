#include "editor/editor_control.h"
#include "editor/native_byte_runs.h"
#include "editor/platform/custom_case.h"
#include "editor/platform/sort_collation.h"
#include "editor/selection_scope.h"
#include "editor/target_edit.h"
#include "UniConversion.h"
#include <ScintillaTypes.h>
#include <algorithm>
#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.

namespace {
using namespace Scintilla::Internal;

constexpr unsigned wholeLineTieBreakOptions = SortOption::Column | SortOption::FileType;

struct SortLine {
    std::string bytes;
    intptr_t start;
    intptr_t index;
    bool dropped = false;
    std::wstring sortText;
    size_t entryOffset = 0;
    std::optional<OriginalLogicalKey> entryKey;
    std::optional<OriginalLogicalKey> lineKey;
};

size_t ColumnOffset(std::wstring_view text, intptr_t column, intptr_t tabWidth) {
    size_t offset = 0;
    intptr_t current = 0;
    intptr_t tabs = tabWidth;
    while (offset < text.size()) {
        const auto ch = text[offset];
        if (ch == L'\t') {
            if (current + tabs > column) break;
            current += tabs;
            tabs = tabWidth;
            ++offset;
        } else if (current < column) {
            ++current;
            if (--tabs == 0) tabs = tabWidth;
            ++offset;
            if (ch >= 0xd800 && ch <= 0xdbff && offset < text.size() && text[offset] >= 0xdc00 &&
                text[offset] <= 0xdfff)
                ++offset;
        } else {
            break;
        }
    }
    return offset;
}

void AppendUnicodeKey(std::wstring& text, std::string_view bytes) {
    while (!bytes.empty()) {
        const auto width = UTF8Classify(bytes) & UTF8MaskWidth;
        if (width == 1) {
            const auto byte = static_cast<unsigned char>(bytes.front());
            // Lone low surrogates distinguish raw bytes from all valid Unicode scalars.
            text += static_cast<wchar_t>(byte < 0x80 ? byte : SURROGATE_TRAIL_FIRST + byte);
        } else {
            wchar_t units[2];
            const auto count = UTF16FromUTF8(bytes.substr(0, width), units, std::size(units));
            text.append(units, count);
        }
        bytes.remove_prefix(width);
    }
}

std::wstring SortKey(std::string_view bytes, intptr_t start, const NativeByteRanges& raw) {
    std::wstring text;
    text.reserve(bytes.size());
    const auto end = start + static_cast<intptr_t>(bytes.size());
    auto position = start;
    auto range = std::ranges::upper_bound(raw, start, {}, &NativeByteRange::end);
    for (; range != raw.end() && range->start < end; ++range) {
        const auto first = std::max(start, range->start);
        AppendUnicodeKey(text, bytes.substr(position - start, first - position));
        position = std::min(end, range->end);
        // Joined native bytes can spell valid UTF-8. Keep them opaque to decoding and case folding.
        for (unsigned char byte : bytes.substr(first - start, position - first))
            text += static_cast<wchar_t>(SURROGATE_TRAIL_FIRST + byte);
    }
    AppendUnicodeKey(text, bytes.substr(position - start));
    return text;
}

SortLine ReadSortLine(EditorControl& editor, intptr_t line, unsigned options, intptr_t column,
                      const NativeByteRanges& raw) {
    using enum Scintilla::Message;
    const auto start = editor.Send(PositionFromLine, line);
    const auto end = editor.Send(GetLineEndPosition, line);
    std::string_view bytes(reinterpret_cast<const char*>(editor.Send(GetRangePointer, start, end - start)),
                           static_cast<size_t>(end - start));
    auto text = SortKey(bytes, start, raw);
    SortLine entry{std::string(bytes), start, line};
    entry.sortText = options & SortOption::IgnoreCase ? OriginalNlsUppercase(text) : std::move(text);
    if (options & SortOption::Column) {
        entry.entryOffset = ColumnOffset(entry.sortText, column, editor.Send(GetTabWidth));
    } else if (options & SortOption::FileType) {
        entry.entryOffset = OriginalExtensionOffset(entry.sortText);
    }
    if (options & SortOption::LogicalNumber) {
        entry.entryKey.emplace(std::wstring_view(entry.sortText).substr(entry.entryOffset));
        if (options & wholeLineTieBreakOptions) entry.lineKey.emplace(entry.sortText);
    }
    return entry;
}

bool CompareSortLines(const SortLine& left, const SortLine& right, unsigned options) {
    const bool secondary = options & wholeLineTieBreakOptions;
    int compared = 0;
    if (options & SortOption::LogicalNumber) {
        compared = left.entryKey->Compare(*right.entryKey);
        if (compared == 0 && secondary) compared = left.lineKey->Compare(*right.lineKey);
    }
    if (compared == 0) {
        compared = std::wstring_view(left.sortText)
                       .substr(left.entryOffset)
                       .compare(std::wstring_view(right.sortText).substr(right.entryOffset));
        if (compared == 0 && secondary) compared = left.sortText.compare(right.sortText);
        if (compared == 0) {
            compared = left.index < right.index ? -1 : left.index > right.index ? 1 : 0;
            if (options & SortOption::MergeDuplicate) compared = -compared;
        }
    }
    if (options & SortOption::Descending) compared = -compared;
    return compared < 0;
}

void MarkDroppedLines(std::vector<SortLine>& lines, unsigned options) {
    bool lastDuplicate = false;
    for (size_t i = 0; i < lines.size(); ++i) {
        unsigned drop;
        if (i + 1 < lines.size() && lines[i].sortText == lines[i + 1].sortText) {
            lastDuplicate = true;
            drop = SortOption::MergeDuplicate | SortOption::RemoveDuplicate;
        } else {
            drop = lastDuplicate ? SortOption::RemoveDuplicate : SortOption::RemoveUnique;
            lastDuplicate = false;
        }
        lines[i].dropped = (options & drop) != 0;
    }
}

void OrderSortLines(std::vector<SortLine>& lines, unsigned options) {
    if (options & SortOption::Shuffle) {
        auto state = static_cast<uint32_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
                .count());
        for (size_t i = lines.size() - 1; i > 0; --i) {
            state = state * 1103515245 + 12345;
            const size_t index = ((state >> 16) & 0x7fff) % i;
            std::swap(lines[i], lines[index]);
        }
        return;
    }
    std::sort(lines.begin(), lines.end(), [options](const SortLine& left, const SortLine& right) {
        return CompareSortLines(left, right, options);
    });
    if (options > SortOption::Shuffle) MarkDroppedLines(lines, options);
    if (options & SortOption::DontSort)
        std::sort(lines.begin(), lines.end(),
                  [](const SortLine& left, const SortLine& right) { return left.index < right.index; });
}

std::string FormatSortLines(const std::vector<SortLine>& lines, std::string_view eol,
                            const NativeByteRanges& sourceRanges, NativeByteRanges& outputRanges) {
    std::string output;
    for (const auto& line : lines) {
        if (line.dropped) continue;
        // The UTF-16 sort key can map different input bytes to the same character.
        // Move the original bytes and their native encoding provenance together.
        NativeByteRuns::CopyRanges(outputRanges, sourceRanges, line.start,
                                   line.start + static_cast<intptr_t>(line.bytes.size()),
                                   static_cast<intptr_t>(output.size()));
        output += line.bytes;
        output += eol;
    }
    return output;
}

void RestoreSortRectangle(EditorControl& editor, Scintilla::SelectionMode selectionMode, intptr_t caretLine,
                          intptr_t anchorLine, intptr_t caretColumn, intptr_t anchorColumn, size_t eolLength) {
    using enum Scintilla::Message;
    const auto targetStart = editor.Send(GetTargetStart);
    auto targetEnd = editor.Send(GetTargetEnd);
    editor.Send(ClearSelections);
    if (targetStart == targetEnd) {
        SetSelectionAfterEdit(editor, targetStart, targetStart);
        return;
    }
    // A regular rectangle retains the original endpoint subtraction. For
    // Thin, the caller counts only a terminator actually written after the last row.
    targetEnd -= static_cast<intptr_t>(eolLength);
    const auto firstLine = editor.Send(LineFromPosition, targetStart);
    const auto lastLine = editor.Send(LineFromPosition, targetEnd);
    const auto caret = editor.Send(FindColumn, anchorLine > caretLine ? firstLine : lastLine, caretColumn);
    const auto anchor = editor.Send(FindColumn, anchorLine > caretLine ? lastLine : firstLine, anchorColumn);
    if (caret != anchor) {
        RestoreRectangle(editor, selectionMode, anchor, caret);
    } else if (selectionMode == Scintilla::SelectionMode::Thin) {
        // A single surviving row still has a column caret.
        editor.Send(SetSel, caret, caret);
    } else {
        editor.Send(SetSel, targetStart, targetStart);
    }
}
} // namespace

void EditorControl::MergeDuplicateLines() {
    SortLines(SortOption::DontSort | SortOption::MergeDuplicate);
}
void EditorControl::RemoveDuplicateLines() {
    SortLines(SortOption::DontSort | SortOption::RemoveDuplicate);
}

void EditorControl::SortLines(unsigned options) {
    // EditSortLines, CmpSortLine and DontSortLine from Notepad4 89b8b36.
    using Scintilla::Message;
    const auto caret = Send(Message::GetCurrentPos);
    const auto anchor = Send(Message::GetAnchor);
    if (caret == anchor) return;
    const auto selectionMode = static_cast<Scintilla::SelectionMode>(Send(Message::GetSelectionMode));
    const bool rectangular = IsRectangularSelection(selectionMode);
    const auto caretLine = Send(Message::LineFromPosition, caret);
    const auto anchorLine = Send(Message::LineFromPosition, anchor);
    auto caretColumn = Send(Message::GetColumn, caret, caretLine);
    auto anchorColumn = Send(Message::GetColumn, anchor, anchorLine);
    if (selectionMode == Scintilla::SelectionMode::Thin)
        anchorColumn = caretColumn = std::max(anchorColumn, caretColumn);
    const auto firstLine = std::min(caretLine, anchorLine);
    auto lastLine = std::max(caretLine, anchorLine);
    if (IsExclusiveLineStart(*this, Send(Message::GetSelectionEnd), lastLine)) --lastLine;
    if (lastLine - firstLine + 1 < 2) return;

    const TargetEditGroup group(*this);
    if (rectangular && !PadWithSpaces(!(options & SortOption::Shuffle), true)) return;
    const auto targetStart = Send(Message::PositionFromLine, firstLine);
    const auto targetEnd = Send(Message::PositionFromLine, lastLine + 1);
    const auto column = rectangular ? std::min(caretColumn, anchorColumn) : caretColumn;
    const auto raw = RawNativeBytes();
    std::vector<SortLine> lines;
    lines.reserve(static_cast<size_t>(lastLine - firstLine + 1));
    for (auto line = firstLine; line <= lastLine; ++line) {
        lines.push_back(ReadSortLine(*this, line, options, column, *raw));
    }
    OrderSortLines(lines, options);
    const auto mode = static_cast<Scintilla::EndOfLine>(Send(Message::GetEOLMode));
    const std::string_view eol = mode == Scintilla::EndOfLine::CrLf ? "\r\n"
                                 : mode == Scintilla::EndOfLine::Cr ? "\r"
                                                                    : "\n";
    NativeByteRanges outputRanges;
    auto output = FormatSortLines(lines, eol, *raw, outputRanges);
    const bool unterminated = Send(Message::GetLineEndPosition, lastLine) == targetEnd;
    if (!output.empty() && unterminated) output.resize(output.size() - eol.size());
    // An LF after an outside CR, or a CR before an outside LF, would
    // consume an empty line. Widen only that generated separator to CRLF.
    if (output.starts_with('\n') && targetStart > 0 && Send(Message::GetCharAt, targetStart - 1) == '\r') {
        output.insert(output.begin(), '\r');
        for (auto& range : outputRanges) {
            ++range.start;
            ++range.end;
        }
    }
    if (output.ends_with('\r') && Send(Message::GetCharAt, targetEnd) == '\n') output += '\n';
    const auto replaceEnd = output.empty() && (rectangular || IsWholeLineSelection(*this))
                                ? LineDeletionEnd(*this, targetStart, targetEnd)
                                : targetEnd;
    Send(Message::SetTargetRange, targetStart, replaceEnd);
    // Ordinary replacement intentionally preserves the original identical-byte history.
    const auto revision = DocumentRevision();
    const auto inserted = ReplaceTargetWithNativeBytes(output, std::move(outputRanges));
    // Deleting the old lines alone changes the revision even when the
    // sorted bytes could not be inserted.
    if ((inserted != static_cast<intptr_t>(output.size()) || DocumentRevision() == revision) &&
        !Send(Message::GetReadOnly))
        return;
    if (!rectangular) {
        const auto end = targetStart + static_cast<intptr_t>(output.size());
        SetSelectionAfterEdit(*this, anchor > caret ? end : targetStart, anchor > caret ? targetStart : end);
    } else {
        const auto trailingBytes = unterminated && selectionMode == Scintilla::SelectionMode::Thin ? 0 : eol.size();
        RestoreSortRectangle(*this, selectionMode, caretLine, anchorLine, caretColumn, anchorColumn, trailingBytes);
    }
}
