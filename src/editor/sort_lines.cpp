#include "editor/editor_control.h"
#include "editor/editor_core.h"
#include "editor/line_body_changes.h"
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

std::wstring SortKey(std::string_view bytes, intptr_t start, const NativeByteRanges& raw, bool ignoreCase) {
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
    if (ignoreCase) return OriginalNlsUppercase(text);
    return text;
}

SortLine ReadSortLine(EditorControl& editor, intptr_t line, unsigned options, intptr_t column,
                      const NativeByteRanges& raw) {
    using enum Scintilla::Message;
    const auto start = editor.Send(PositionFromLine, line);
    const auto end = editor.Send(GetLineEndPosition, line);
    // Each native byte has its own key unit, but a DBCS pair occupies just one column.
    const auto split = options & SortOption::Column ? editor.Send(FindColumn, line, column) : start;
    std::string_view bytes(reinterpret_cast<const char*>(editor.Send(GetRangePointer, start, end - start)),
                           static_cast<size_t>(end - start));
    SortLine entry{std::string(bytes), start, line};
    const bool ignoreCase = options & SortOption::IgnoreCase;
    if (split > start) {
        entry.sortText = SortKey(bytes.substr(0, split - start), start, raw, ignoreCase);
        entry.entryOffset = entry.sortText.size();
        entry.sortText += SortKey(bytes.substr(split - start), split, raw, ignoreCase);
    } else {
        entry.sortText = SortKey(bytes, start, raw, ignoreCase);
    }
    if (!(options & SortOption::Column) && (options & SortOption::FileType)) {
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

// Walk retained line starts in source order and pair them with the sorted
// output. Dropped rows form gaps. Only moved bodies need to be rewritten.
std::optional<std::vector<LineChange>> SortRowChanges(const std::vector<SortLine>& lines, intptr_t firstLine,
                                                      intptr_t start, std::string_view source,
                                                      std::string_view output) {
    std::vector<const SortLine*> retained;
    if (!std::ranges::is_sorted(lines, {}, &SortLine::index)) {
        // Pure permutations use the editor's batched line replacement.
        if (std::ranges::none_of(lines, &SortLine::dropped)) return std::nullopt;
        retained.resize(lines.size());
        for (const auto& line : lines) {
            if (!line.dropped) retained[line.index - firstLine] = &line;
        }
        std::erase(retained, nullptr);
    }
    size_t nextRetained = 0;
    std::vector<LineChange> changes;
    size_t consumed = 0;
    size_t written = 0;
    const auto removeUntil = [&](size_t end) {
        if (consumed < end) changes.push_back({consumed, end, written, written});
    };
    const auto ending = [](std::string_view rest) { return rest.substr(0, rest.starts_with("\r\n") ? 2 : 1); };
    for (const auto& result : lines) {
        if (result.dropped) continue;
        const auto& line = retained.empty() ? result : *retained[nextRetained++];
        const auto offset = static_cast<size_t>(line.start - start);
        removeUntil(offset);
        consumed = offset + line.bytes.size();
        if (line.index != result.index) changes.push_back({offset, consumed, written, written + result.bytes.size()});
        written += result.bytes.size();
        // An unterminated final row may have been followed by discarded rows.
        if (written == output.size()) {
            if (consumed < source.size())
                changes.push_back({consumed, source.size(), written, written, LineChange::Kind::FollowingRows});
            return changes;
        }
        const auto before = ending(source.substr(consumed));
        const auto after = ending(output.substr(written));
        if (before.empty()) return std::nullopt;
        // Clearing this body before removing a preceding row can join
        // its CR to our LF. Stage even an unchanged LF through CRLF so
        // both line starts survive the edit and its inverse.
        const bool joinsCRLF = result.bytes.empty() && before == "\n" && offset && source[offset - 1] == '\r';
        if (before != after || joinsCRLF)
            changes.push_back(
                {consumed, consumed + before.size(), written, written + after.size(), LineChange::Kind::LineEnding});
        consumed += before.size();
        written += after.size();
    }
    removeUntil(source.size());
    return changes;
}

void RestoreSortRectangle(EditorControl& editor, Scintilla::SelectionMode selectionMode, bool backwards,
                          SelectionColumns columns, size_t eolLength) {
    using enum Scintilla::Message;
    const auto targetStart = editor.Send(GetTargetStart);
    auto targetEnd = editor.Send(GetTargetEnd);
    editor.Send(ClearSelections);
    if (targetStart == targetEnd) {
        SetSelectionAfterEdit(editor, targetStart, targetStart);
        return;
    }
    // Only step back over a terminator actually written after the last row.
    targetEnd -= static_cast<intptr_t>(eolLength);
    const auto firstLine = editor.Send(LineFromPosition, targetStart);
    const auto lastLine = editor.Send(LineFromPosition, targetEnd);
    const auto caret = editor.Send(FindColumn, backwards ? firstLine : lastLine, columns.caret);
    const auto anchor = editor.Send(FindColumn, backwards ? lastLine : firstLine, columns.anchor);
    if (caret != anchor) {
        RestoreRectangle(editor, selectionMode, anchor, caret, columns.emptyRowSpace);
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
    // A rejected sort has no padded rows or new line endings to project
    // the rectangle onto. Keep its original corners and virtual spaces.
    if (rectangular && Send(Message::GetReadOnly)) return;
    const auto caretLine = Send(Message::LineFromPosition, caret);
    const auto anchorLine = Send(Message::LineFromPosition, anchor);
    const auto columns = GetSelectionColumns(*this, selectionMode, anchor, caret);
    const auto firstLine = std::min(caretLine, anchorLine);
    auto lastLine = std::max(caretLine, anchorLine);
    if (IsExclusiveLineStart(*this, Send(Message::GetSelectionEnd), lastLine)) --lastLine;
    if (lastLine - firstLine + 1 < 2) return;

    // Sorting replaces complete rows and their separators. Check them
    // before padding a rectangle, which can already change shorter rows.
    const auto targetStart = Send(Message::PositionFromLine, firstLine);
    auto targetEnd = Send(Message::PositionFromLine, lastLine + 1);
    if (core_->RangeContainsProtected(targetStart, targetEnd)) return;
    const TargetEditGroup group(*this);
    if (rectangular) {
        if (!PadWithSpaces(!(options & SortOption::Shuffle), true)) return;
        targetEnd = Send(Message::PositionFromLine, lastLine + 1);
    }
    const auto column = rectangular ? std::min(columns.caret, columns.anchor) : columns.caret;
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
    // Every retained row still has a separator here. Once the final
    // separator is removed a lone blank row also occupies zero bytes.
    const bool hasRows = !output.empty();
    const bool unterminated = Send(Message::GetLineEndPosition, lastLine) == targetEnd;
    if (hasRows && unterminated) output.resize(output.size() - eol.size());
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
    const auto replaceEnd = hasRows ? targetEnd : LineDeletionEnd(*this, targetStart, targetEnd);
    Send(Message::SetTargetRange, targetStart, replaceEnd);
    const bool readOnly = Send(Message::GetReadOnly);
    std::optional<std::vector<LineChange>> changes;
    if (!readOnly && hasRows) {
        const auto length = targetEnd - targetStart;
        const auto* data = reinterpret_cast<const char*>(Send(Message::GetRangePointer, targetStart, length));
        changes = SortRowChanges(lines, firstLine, targetStart, {data, static_cast<size_t>(length)}, output);
    }
    if (changes) {
        Send(Message::SetStatus, std::to_underlying(Scintilla::Status::Ok));
        if (!core_->ReplaceLineChanges(targetStart, output, outputRanges, *changes)) return;
    } else {
        const auto revision = DocumentRevision();
        // A permutation keeps one output body per source row. Retain
        // the line starts even when other bodies change places.
        const auto inserted = std::ranges::none_of(lines, &SortLine::dropped)
                                  ? ReplaceTargetPreservingLines(output, std::move(outputRanges))
                                  : ReplaceTargetWithNativeBytes(output, std::move(outputRanges));
        // Only a deletion needs the revision to distinguish success from
        // failure. Identical rows can exchange places without changing bytes.
        if (!readOnly &&
            (inserted != static_cast<intptr_t>(output.size()) || (output.empty() && DocumentRevision() == revision)))
            return;
    }
    if (!rectangular) {
        const auto end = targetStart + static_cast<intptr_t>(output.size());
        SetSelectionAfterEdit(*this, anchor > caret ? end : targetStart, anchor > caret ? targetStart : end);
    } else {
        const auto trailingBytes = unterminated ? 0 : eol.size();
        RestoreSortRectangle(*this, selectionMode, anchorLine > caretLine, columns, trailingBytes);
    }
}
