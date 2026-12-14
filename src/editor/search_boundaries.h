#pragma once

#include "editor/editor_control.h"
#include "editor/native_byte_runs.h"
#include <CaseConvert.h>
#include <utility>

// The UTF-8 matcher cannot classify words in marked double-byte text.
// Match candidate bytes first, then use the same edges as Select Word.
class SearchBoundaries {
public:
    SearchBoundaries(EditorControl& editor, unsigned flags, std::string_view pattern)
        : editor_(editor), native_(editor.UsesNativeWordBoundaries()),
          foldedLiteral_(
              native_ && !(flags & std::to_underlying(Scintilla::FindOption::RegExp | Scintilla::FindOption::MatchCase))
                  ? pattern
                  : std::string_view{}),
          wordFlags_(native_ && !(flags & std::to_underlying(Scintilla::FindOption::RegExp))
                         ? flags &
                               std::to_underlying(Scintilla::FindOption::WholeWord | Scintilla::FindOption::WordStart)
                         : 0) {}

    unsigned CandidateFlags(unsigned flags) const { return flags & ~wordFlags_; }

    bool Accepts(intptr_t start, intptr_t end) const {
        using enum Scintilla::Message;
        if (!native_) return true;
        if (!foldedLiteral_.empty() && !MatchesNativeBytes(start, end)) return false;
        if (wordFlags_ & std::to_underlying(Scintilla::FindOption::WholeWord))
            return editor_.Send(IsRangeWord, start, end) != 0;
        if (editor_.IsNativeTrailByte(start) || editor_.IsNativeTrailByte(end)) return false;
        // Word Start accepts a prefix. Test the edge of the entire first
        // character class run, including punctuation, instead of the prefix.
        return !wordFlags_ || editor_.Send(IsRangeWord, start, editor_.Send(WordEndPosition, start, false));
    }

private:
    // The core already compared the folded strings. Align the original byte
    // offsets even when a Unicode prefix changes length (e.g. Kelvin sign to k).
    static size_t ConsumeFoldedCharacter(std::string_view& text) {
        using namespace Scintilla::Internal;
        const auto width = UTF8DrawBytes(text.data(), text.size());
        const auto* bytes = reinterpret_cast<const unsigned char*>(text.data());
        text.remove_prefix(width);
        if (width == 1) return 1;
        const auto* folded = CaseConvert(UnicodeFromUTF8(bytes), CaseConversion::fold);
        return folded ? std::char_traits<char>::length(folded) : width;
    }

    static bool SkipFoldedPrefix(std::string_view& pattern, std::string_view prefix) {
        size_t length = 0;
        while (!prefix.empty())
            length += ConsumeFoldedCharacter(prefix);
        while (length) {
            if (pattern.empty()) return false;
            const auto count = ConsumeFoldedCharacter(pattern);
            if (count > length) return false;
            length -= count;
        }
        return true;
    }

    bool MatchesNativeBytes(intptr_t start, intptr_t end) const {
        const auto raw = editor_.RawNativeBytes();
        auto range = std::ranges::upper_bound(*raw, start, {}, &NativeByteRange::end);
        if (range == raw->end() || range->start >= end) return true;
        const auto* bytes =
            reinterpret_cast<const char*>(editor_.Send(Scintilla::Message::GetRangePointer, start, end - start));
        std::string_view pattern = foldedLiteral_;
        intptr_t offset = start;
        for (; range != raw->end() && range->start < end; ++range) {
            const auto limit = std::min(end, range->end);
            for (auto pos = std::max(start, range->start); pos < limit; ++pos) {
                const auto byte = bytes[pos - start];
                if (static_cast<unsigned char>(byte) < 0x80 && !editor_.IsNativeTrailByte(pos)) continue;
                const std::string_view prefix(bytes + (offset - start), pos - offset);
                if (!SkipFoldedPrefix(pattern, prefix) || pattern.empty() || pattern.front() != byte) return false;
                pattern.remove_prefix(1);
                offset = pos + 1;
            }
        }
        return true;
    }

    EditorControl& editor_;
    bool native_;
    std::string_view foldedLiteral_;
    unsigned wordFlags_;
};
