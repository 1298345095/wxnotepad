#include "editor/editor_control.h"
#include "editor/editor_core.h"
#include "editor/native_byte_runs.h"
#include "editor/selection_scope.h"
#include "editor/target_edit.h"
#include "editor/whitespace_edit.h"
#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <UniConversion.h>

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.

namespace {
constexpr intptr_t AlignmentBufferUnits = 1024;

struct AlignmentColumns {
    intptr_t minimumIndent = AlignmentBufferUnits;
    intptr_t maximumColumn = 0;
};

AlignmentColumns MeasureLines(EditorControl& editor, intptr_t first, intptr_t last) {
    AlignmentColumns columns;
    for (auto line = first; line <= last; ++line) {
        using enum Scintilla::Message;
        auto lineEnd = editor.Send(GetLineEndPosition, line);
        const auto indent = editor.Send(GetLineIndentPosition, line);
        if (indent >= lineEnd) continue;
        while (lineEnd > indent) {
            const auto ch = editor.Send(GetCharAt, lineEnd - 1);
            if (ch != ' ' && ch != '\t') break;
            --lineEnd;
        }
        columns.minimumIndent = std::min(columns.minimumIndent, editor.Send(GetLineIndentation, line));
        columns.maximumColumn = std::max(columns.maximumColumn, editor.Send(GetColumn, lineEnd, line));
    }
    return columns;
}

std::vector<std::string_view> AlignmentWords(std::string_view trimmed) {
    const auto firstWord = trimmed.find_first_not_of("\r\n\t ");
    if (firstWord == std::string_view::npos) return {};
    trimmed = trimmed.substr(firstWord, trimmed.find_last_not_of("\r\n\t ") - firstWord + 1);
    std::vector<std::string_view> words;
    while (!trimmed.empty()) {
        const auto wordEnd = trimmed.find_first_of(" \t");
        words.push_back(trimmed.substr(0, wordEnd));
        if (wordEnd == std::string_view::npos) break;
        trimmed.remove_prefix(wordEnd);
        const auto next = trimmed.find_first_not_of(" \t");
        if (next == std::string_view::npos) break;
        trimmed.remove_prefix(next);
    }
    return words;
}

struct AlignmentSpacing {
    intptr_t extra;
    intptr_t gaps;
    intptr_t perGap;
    intptr_t remainder;
};

AlignmentSpacing MeasureSpacing(intptr_t wordsLength, intptr_t wordCount, AlignmentMode mode, intptr_t width,
                                bool nextLineBlank, bool singleLine) {
    const auto gaps = wordCount - 1;
    const auto extraSpaces = width - wordsLength - gaps;
    const bool paragraph = mode == AlignmentMode::JustifyParagraph;
    const bool justify = (mode == AlignmentMode::Justify || paragraph) && gaps > 0 && wordsLength >= 2 &&
                         (!paragraph || !nextLineBlank || singleLine || wordsLength * 4 > width * 3);
    return {extraSpaces, gaps, justify ? (width - wordsLength) / gaps : 1, justify ? (width - wordsLength) % gaps : 0};
}

NativeTextCopy AlignWords(const std::vector<std::string_view>& words, AlignmentMode mode,
                          const AlignmentSpacing& spacing, std::string_view line, intptr_t start,
                          const NativeByteRanges& source) {
    NativeTextCopy output;
    auto& aligned = output.bytes;
    if (mode == AlignmentMode::Right && spacing.extra > 0) aligned.append(static_cast<size_t>(spacing.extra), ' ');
    auto oddSpaces = spacing.extra % 2;
    if (mode == AlignmentMode::Center && spacing.extra - oddSpaces > 0)
        aligned.append(static_cast<size_t>((spacing.extra - oddSpaces) / 2), ' ');
    for (size_t i = 0; i < words.size(); ++i) {
        if (i > 0) {
            if (spacing.perGap > 0) aligned.append(static_cast<size_t>(spacing.perGap), ' ');
            if (static_cast<intptr_t>(i) > spacing.gaps - spacing.remainder) aligned += ' ';
        }
        const auto first = start + (words[i].data() - line.data());
        NativeByteRuns::CopyRanges(output.raw, source, first, first + static_cast<intptr_t>(words[i].size()),
                                   static_cast<intptr_t>(aligned.size()));
        aligned += words[i];
        if (mode == AlignmentMode::Center && words.size() > 1 && oddSpaces > 0 && i + 1 >= words.size() / 2) {
            aligned += ' ';
            --oddSpaces;
        }
    }
    return output;
}

bool AlignmentFailed(EditorControl& editor) {
    using enum Scintilla::Message;
    return editor.Send(GetStatus) != std::to_underlying(Scintilla::Status::Ok) && !editor.Send(GetReadOnly);
}

template <typename LineView>
void AlignLine(EditorControl& editor, intptr_t line, AlignmentMode mode, AlignmentColumns columns, bool singleLine,
               const auto& replace) {
    using enum Scintilla::Message;
    const auto start = editor.Send(PositionFromLine, line);
    const auto lineEnd = editor.Send(GetLineEndPosition, line);
    const auto indent = editor.Send(GetLineIndentPosition, line);
    if (indent == lineEnd && lineEnd > 0) {
        editor.Send(DeleteRange, start, lineEnd - start);
        return;
    }
    // The original fixed UTF-16 input buffer includes line endings.
    // Reject clearly oversized lines before copying long trailing blanks.
    const auto length = editor.Send(LineLength, line);
    if (length > AlignmentBufferUnits * Scintilla::Internal::UTF8MaxBytes) return;
    const bool nextLineBlank = mode == AlignmentMode::JustifyParagraph &&
                               (editor.Send(GetLineCount) <= line + 1 || editor.Send(GetLineIndentPosition, line + 1) ==
                                                                             editor.Send(GetLineEndPosition, line + 1));
    const LineView view(editor, start, start + length);
    const auto text = view.Bytes();
    intptr_t units = 0;
    for (size_t offset = 0; offset < text.size();) {
        units += view.ConsumeColumns(offset);
        if (units > AlignmentBufferUnits) return;
    }
    const auto words = AlignmentWords(text);
    if (words.empty()) return;
    // Count with the same native character boundaries as GetColumn. Each
    // skipped space or tab occupies one byte and counts as one character.
    auto blanks = lineEnd - start;
    for (const auto word : words)
        blanks -= static_cast<intptr_t>(word.size());
    const auto wordsLength = editor.Send(CountCharacters, start, lineEnd) - blanks;
    const auto spacing = MeasureSpacing(wordsLength, static_cast<intptr_t>(words.size()), mode,
                                        columns.maximumColumn - columns.minimumIndent, nextLineBlank, singleLine);
    // Capture word offsets before indentation changes move the source bytes.
    auto aligned = AlignWords(words, mode, spacing, text, start, *editor.RawNativeBytes());
    auto targetStart = start;
    if (mode == AlignmentMode::Right || mode == AlignmentMode::Center) {
        editor.Send(SetLineIndentation, line, columns.minimumIndent);
        if (AlignmentFailed(editor)) return;
        targetStart = editor.Send(GetLineIndentPosition, line);
    }
    editor.Send(SetTargetRange, targetStart, editor.Send(GetLineEndPosition, line));
    replace(std::move(aligned));
    if (mode != AlignmentMode::Right && mode != AlignmentMode::Center && !AlignmentFailed(editor))
        editor.Send(SetLineIndentation, line, columns.minimumIndent);
}
} // namespace

AlignmentResult EditorControl::AlignLines(AlignmentMode mode) {
    using enum AlignmentResult;
    // Adapted from Notepad4 89b8b36 Edit.cpp::EditAlignText.
    using Scintilla::Message;
    if (IsRectangularSelection(*this)) return RectangularSelection;
    const bool reversed = Send(Message::GetCurrentPos) < Send(Message::GetAnchor);
    const auto first = Send(Message::LineFromPosition, Send(Message::GetSelectionStart));
    const auto end = Send(Message::GetSelectionEnd);
    auto last = Send(Message::LineFromPosition, end);
    if (last > first && IsExclusiveLineStart(*this, end, last)) --last;
    // Each replacement includes the full row but leaves its EOL alone.
    // Check all affected rows before rewriting the first indentation.
    if (core_->RangeContainsProtected(Send(Message::PositionFromLine, first),
                                      Send(Message::GetLineEndPosition, last))) {
        for (auto line = first; line <= last; ++line) {
            if (core_->RangeContainsProtected(Send(Message::PositionFromLine, line),
                                              Send(Message::GetLineEndPosition, line)))
                return Complete;
        }
    }
    const auto columns = MeasureLines(*this, first, last);
    // Clearing a whitespace-only line can join CR and LF. The number of
    // lines after the selection stays fixed even when its last line shifts.
    const auto linesAfter = Send(Message::GetLineCount) - last - 1;
    const auto result = columns.maximumColumn < AlignmentBufferUnits ? Complete : LinesTooLong;
    const TargetEditGroup group(*this, result == Complete);
    if (result == Complete) {
        Send(Message::SetStatus, std::to_underlying(Scintilla::Status::Ok));
        const auto replace = [this](NativeTextCopy aligned) {
            ReplaceTargetWithNativeBytes(aligned.bytes, std::move(aligned.raw));
        };
        for (auto remaining = last - first + 1; remaining > 0; --remaining) {
            const auto line = Send(Message::GetLineCount) - linesAfter - remaining;
            AlignLine<WhitespaceEdit>(*this, line, mode, columns, first == last, replace);
            if (AlignmentFailed(*this)) return EditFailed;
        }
    }
    const auto selectionStart = Send(Message::PositionFromLine, first);
    const auto selectionEnd = Send(Message::PositionFromLine, Send(Message::GetLineCount) - linesAfter);
    Send(Message::SetSel, reversed ? selectionEnd : selectionStart, reversed ? selectionStart : selectionEnd);
    return result;
}
