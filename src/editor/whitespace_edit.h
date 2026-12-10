#pragma once

#include "editor/editor_control.h"
#include "editor/native_byte_runs.h"
#include <UniConversion.h>
#include <utility>

// Tab stops and wrap widths count UTF-16 units. An ill-formed byte occupies one unit.
inline unsigned ConsumeUtf16Columns(std::string_view bytes, size_t& offset) {
    using namespace Scintilla::Internal;
    const auto width = UTF8Classify(bytes.substr(offset)) & UTF8MaskWidth;
    offset += width;
    return UTF16LengthFromUTF8ByteCount(width);
}

// Collect ordered whitespace edits before touching the Scintilla buffer. Unchanged
// spans keep both their original bytes and their native-encoding provenance.
class EditorControl::WhitespaceEdit {
public:
    explicit WhitespaceEdit(EditorControl& editor)
        : WhitespaceEdit(editor, SelectionLineStart(editor), editor.Send(Scintilla::Message::GetSelectionEnd)) {}

    WhitespaceEdit(EditorControl& editor, intptr_t start, intptr_t end)
        : editor_(editor), native_(editor.RawNativeBytes()), start_(start),
          bytes_(reinterpret_cast<const char*>(editor.Send(Scintilla::Message::GetRangePointer, start, end - start)),
                 static_cast<size_t>(end - start)) {}

    std::string_view Bytes() const { return bytes_; }

    void Replace(size_t begin, size_t end, std::string_view whitespace) {
        if (bytes_.substr(begin, end - begin) == whitespace) return;
        if (!consumed_) output_.reserve(bytes_.size());
        CopyTo(begin);
        output_ += whitespace;
        consumed_ = end;
    }

    void Apply(bool replaceIdentical = false) {
        if (!consumed_ && !replaceIdentical) return;
        CopyTo(bytes_.size());
        editor_.ReplaceRangeAndSelect(start_, start_ + static_cast<intptr_t>(bytes_.size()), output_,
                                      std::move(ranges_));
    }

private:
    static intptr_t SelectionLineStart(EditorControl& editor) {
        using enum Scintilla::Message;
        const auto line = editor.Send(LineFromPosition, editor.Send(GetSelectionStart));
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
};
