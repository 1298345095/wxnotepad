#pragma once

#include "editor/editor_control.h"
#include "editor/character_boundary.h"
#include "editor/line_body_changes.h"
#include "editor/native_byte_runs.h"
#include "editor/platform/native_encoding.h"
#include "editor/platform/utf8_scalar.h"
#include <utility>
#include <vector>

// Match the original UTF-16 conversion for tab stops and wrapping while
// leaving incomplete sequences intact in the source bytes.
inline unsigned ConsumeUtf16Columns(std::string_view bytes, size_t& offset) {
    const auto scalar = WindowsUtf8::ReadScalar(bytes.substr(offset));
    offset += scalar.consumed;
    return scalar.value >= Scintilla::Internal::SUPPLEMENTAL_PLANE_FIRST ? 2 : 1;
}

// Collect ordered whitespace edits before touching the Scintilla buffer. Unchanged
// spans keep both their original bytes and their native-encoding provenance.
class EditorControl::WhitespaceEdit {
public:
    explicit WhitespaceEdit(EditorControl& editor)
        : WhitespaceEdit(editor, SelectionLineStart(editor), editor.Send(Scintilla::Message::GetSelectionEnd)) {}

    WhitespaceEdit(EditorControl& editor, intptr_t start, intptr_t end)
        : editor_(editor), native_(editor.RawNativeBytes()), start_(start) {
        AlignFormattingRange(editor, start_, end);
        const auto length = end - start_;
        const auto data = editor.Send(Scintilla::Message::GetRangePointer, start_, length);
        bytes_ = std::string_view(reinterpret_cast<const char*>(data), static_cast<size_t>(length));
    }

    std::string_view Bytes() const { return bytes_; }

    intptr_t ConsumeColumns(size_t& offset) const {
        if (static_cast<unsigned char>(bytes_[offset]) < 0x80 || native_->empty() || !editor_.nativeBufferCodePage_)
            return ConsumeUtf16Columns(bytes_, offset);

        const auto position = start_ + static_cast<intptr_t>(offset);
        const auto range = std::ranges::upper_bound(*native_, position, {}, &NativeByteRange::end);
        if (range == native_->end()) return ConsumeUtf16Columns(bytes_, offset);
        if (position < range->start) return ConsumeUtf16Columns(bytes_.substr(0, range->start - start_), offset);

        // Measure a native run together so multibyte characters stay intact.
        // Leave word separators and line endings for the caller.
        auto run = bytes_.substr(offset, range->end - position);
        using namespace std::string_view_literals;
        run = run.substr(0, run.find_first_of(" \t\r\n\v\f\0"sv));
        offset += run.size();
        return static_cast<intptr_t>(NativeUtf16Units(run, *editor_.nativeBufferCodePage_));
    }

    void Replace(size_t begin, size_t end, std::string_view whitespace) {
        if (bytes_.substr(begin, end - begin) == whitespace) return;
        if (!consumed_) output_.reserve(bytes_.size());
        const bool separate = bytes_.substr(consumed_, begin - consumed_).find_first_of("\r\n") != bytes_.npos;
        CopyTo(begin);
        // Coalesce changes on one row, but never replace a copied line
        // ending. Deleting it would merge the next row's markers into this one.
        // A leading break belongs to an empty first row. Keep its edit
        // separate even when joining it to the next row with a space.
        const bool insertsBreak = whitespace.starts_with('\r') || whitespace.starts_with('\n');
        const bool paragraph =
            begin < end && (bytes_[begin] == '\r' || bytes_[begin] == '\n') && (begin == 0 || insertsBreak);
        using enum LineChange::Kind;
        if (changes_.empty() || separate || paragraph || !CanExtend(changes_.back(), insertsBreak))
            changes_.push_back({begin, end, output_.size(), 0, paragraph ? Paragraph : Body});
        // A generated LF must start a separate break after a lone CR,
        // including when that CR lies just outside the replacement.
        if (whitespace.starts_with('\n')) {
            const bool afterCR = output_.empty()
                                     ? start_ > 0 && editor_.Send(Scintilla::Message::GetCharAt, start_ - 1) == '\r'
                                     : output_.back() == '\r';
            if (afterCR) output_ += '\r';
        }
        output_ += whitespace;
        changes_.back().end = end;
        changes_.back().outputEnd = output_.size();
        consumed_ = end;
    }

    void Apply(bool replaceIdentical = false) {
        if (!consumed_ && !replaceIdentical) return;
        CopyTo(bytes_.size());
        if ((bytes_.find_first_of("\r\n") != bytes_.npos || output_.find_first_of("\r\n") != output_.npos) &&
            !editor_.Send(Scintilla::Message::GetReadOnly))
            return ApplyChanges();
        editor_.ReplaceRangeAndSelect(start_, start_ + static_cast<intptr_t>(bytes_.size()), output_,
                                      std::move(ranges_));
    }

private:
    bool CanExtend(const LineChange& change, bool insertsBreak) const {
        if (change.kind == LineChange::Kind::Paragraph) return false;
        if (change.begin && bytes_[change.begin - 1] != '\r' && bytes_[change.begin - 1] != '\n') return true;
        // Inserting line breaks at column zero moves markers past all of
        // them. Keep indentation separate from wraps after the first word.
        return !insertsBreak && (change.outputBegin == change.outputEnd ||
                                 (output_[change.outputBegin] != '\r' && output_[change.outputBegin] != '\n'));
    }

    void ApplyChanges();
    static intptr_t SelectionLineStart(EditorControl& editor) {
        using enum Scintilla::Message;
        // GetSelectionEmpty checks all ranges, but conversions operate on
        // the main one. Only expand a real selection to the line start.
        const auto start = editor.Send(GetSelectionStart);
        if (start == editor.Send(GetSelectionEnd)) return start;
        const auto line = editor.Send(LineFromPosition, start);
        return editor.Send(PositionFromLine, line);
    }

    void CopyTo(size_t limit) {
        if (consumed_ == limit) return;
        const auto first = start_ + static_cast<intptr_t>(consumed_);
        const auto last = start_ + static_cast<intptr_t>(limit);
        NativeByteRuns::CopyRanges(ranges_, *native_, first, last, static_cast<intptr_t>(output_.size()));
        output_ += bytes_.substr(consumed_, limit - consumed_);
    }

    EditorControl& editor_;
    NativeByteSnapshot native_;
    intptr_t start_;
    std::string_view bytes_;
    size_t consumed_ = 0;
    std::string output_;
    NativeByteRanges ranges_;
    std::vector<LineChange> changes_;
};
