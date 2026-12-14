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
        : editor_(editor), native_(editor.UsesNativeWordBoundaries()) {
        using enum Scintilla::FindOption;
        if (flags & std::to_underlying(RegExp)) return;
        if (editor.IsNativePair(pattern) && !Scintilla::Internal::UTF8IsValid(pattern))
            pair_ = pattern;
        else if (native_ && !(flags & std::to_underlying(MatchCase)))
            foldedLiteral_ = pattern;
        if (native_) wordFlags_ = flags & std::to_underlying(WholeWord | WordStart);
    }

    unsigned CandidateFlags(unsigned flags) const { return flags & ~wordFlags_; }

    // Two adjacent native pairs can look like one UTF-8 scalar. The core
    // skips the boundary between them even for a byte-exact search. Only
    // bypass it for a single native pair that cannot also be Unicode text.
    std::optional<intptr_t> FindPair(intptr_t from, intptr_t to) const {
        if (pair_.empty()) return std::nullopt;
        // The last marked pair can disappear during Replace All. Do not
        // resume matching its bytes inside unmarked Unicode characters.
        const auto raw = editor_.RawNativeBytes();
        if (raw->empty()) return -1;
        const bool forward = from <= to;
        const auto first = std::max(std::min(from, to), raw->front().start);
        const auto length = std::min(std::max(from, to), raw->back().end) - first;
        if (length < 2) return -1;
        const auto* data =
            reinterpret_cast<const char*>(editor_.Send(Scintilla::Message::GetRangePointer, first, length));
        const std::string_view bytes(data, length);
        auto at = forward ? bytes.find(pair_) : bytes.rfind(pair_);
        while (at != bytes.npos) {
            const auto pos = first + static_cast<intptr_t>(at);
            if (editor_.IsNativeTrailByte(pos + 1)) return pos;
            if (!forward && !at) break;
            at = forward ? bytes.find(pair_, at + 1) : bytes.rfind(pair_, at - 1);
        }
        return -1;
    }

    bool Accepts(intptr_t start, intptr_t end) const {
        using enum Scintilla::Message;
        if (!native_) return true;
        if (!foldedLiteral_.empty() && !MatchesNativeBytes(start, end)) return false;
        if (wordFlags_ & std::to_underlying(Scintilla::FindOption::WholeWord))
            return editor_.Send(IsRangeWord, start, end) != 0;
        if (editor_.IsNativeTrailByte(end)) return false;
        // Word Start accepts prefixes. Scanning to the end of the word for
        // every candidate makes repeated letters quadratic.
        return wordFlags_ ? editor_.IsNativeWordStart(start) : !editor_.IsNativeTrailByte(start);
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
    std::string_view pair_;
    std::string_view foldedLiteral_;
    unsigned wordFlags_ = 0;
};
