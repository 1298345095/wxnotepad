#pragma once

#include "editor/editor_control.h"
#include "editor/native_byte_runs.h"
#include <CaseConvert.h>
#include <ScintillaStructures.h>
#include <iterator>
#include <utility>

// The UTF-8 matcher cannot classify words in marked multibyte text.
// Match candidate bytes first, then use the same edges as Select Word.
class SearchBoundaries {
public:
    SearchBoundaries(EditorControl& editor, unsigned flags, std::string_view pattern)
        : editor_(editor), native_(editor.UsesNativeCharacterBoundaries()) {
        using enum Scintilla::FindOption;
        if (flags & std::to_underlying(RegExp)) return;
        caseFlag_ = flags & std::to_underlying(MatchCase);
        using namespace Scintilla::Internal;
        // Hex escapes can supply an incomplete UTF-8 character. The byte
        // matcher can then return only part of a valid document character.
        if (!pattern.empty()) {
            checkStart_ = UTF8IsTrailByte(static_cast<unsigned char>(pattern.front()));
            checkEnd_ = !UTF8IsAscii(pattern.back()) && !UTF8IsValid(pattern);
        }
        middle_ = pattern;
        if (native_) wordFlags_ = flags & std::to_underlying(WholeWord | WordStart);
        if (!editor.UsesDbcsCodePage() && !editor.RawNativeBytes()->empty()) {
            if (native_ || !(flags & std::to_underlying(WholeWord | WordStart))) SplitSingleByteEdges(pattern);
            if (!caseFlag_ && !middle_.empty()) foldedLiteral_ = pattern;
            return;
        }
        if (editor.IsNativePair(middle_.substr(0, 2)) && NativeByteRuns::IsMalformedByte(UTF8Classify(middle_))) {
            leading_ = middle_.substr(0, 2);
            middle_.remove_prefix(2);
        }
        if (middle_.size() >= 2) {
            const auto last = middle_.size() - 2;
            const auto pair = middle_.substr(last);
            // A native sequence can also begin with an apparent UTF-8
            // scalar, shifting the inferred pairing of every following byte.
            // If the end is a complete scalar the ordinary matcher can
            // locate it without guessing a trailing pair.
            if (editor.IsNativePair(pair) && !EndsWithScalar(middle_) &&
                (!UTF8IsTrailByte(static_cast<unsigned char>(pair.front())) || StartsAtBoundary(middle_, last))) {
                trailing_ = pair;
                middle_.remove_suffix(2);
            }
        }
        if (native_ && !caseFlag_ && !middle_.empty()) foldedLiteral_ = pattern;
    }

    unsigned CandidateFlags(unsigned flags) const { return flags & ~wordFlags_; }

    // Adjacent native characters can look like one UTF-8 scalar. The core
    // skips the boundary between them even for a byte-exact search.
    std::optional<Scintilla::CharacterRangeFull> FindNative(intptr_t from, intptr_t to) const {
        const bool before = leading_.empty();
        const auto anchor = before ? trailing_ : leading_;
        if (anchor.empty()) return std::nullopt;
        constexpr Scintilla::CharacterRangeFull missing{-1, -1};
        const bool forward = from <= to;
        auto first = std::min(from, to);
        auto last = std::max(from, to);
        if (!singleByteEdges_) {
            // Only a marked DBCS pair can anchor a mixed literal.
            const auto raw = editor_.RawNativeBytes();
            if (raw->empty()) return missing;
            first = std::max(first, raw->front().start);
            last = std::min(last, raw->back().end);
        }
        const auto length = last - first;
        if (length < std::ssize(anchor)) return missing;
        const auto* data =
            reinterpret_cast<const char*>(editor_.Send(Scintilla::Message::GetRangePointer, first, length));
        const std::string_view bytes(data, length);
        const auto limit = before ? std::min(from, to) : std::max(from, to);
        auto at = forward ? bytes.find(anchor) : bytes.rfind(anchor);
        while (at != bytes.npos) {
            const auto pos = first + static_cast<intptr_t>(at);
            // Include isolated, unmarked bytes too. Accepts rejects partial
            // matches inside unmarked Unicode characters.
            if (singleByteEdges_ || editor_.IsNativeTrailByte(pos + 1)) {
                Scintilla::CharacterRangeFull match{pos, pos + std::ssize(anchor)};
                auto& edge = before ? match.cpMin : match.cpMax;
                if (MatchAdjacent(middle_, edge, limit, before)) {
                    if (before || trailing_.empty()) return match;
                    const auto offset = static_cast<size_t>(edge - first);
                    if (offset < bytes.size() && bytes.substr(offset).starts_with(trailing_) &&
                        (singleByteEdges_ || editor_.IsNativeTrailByte(edge + 1))) {
                        match.cpMax += std::ssize(trailing_);
                        return match;
                    }
                } else if (editor_.Send(Scintilla::Message::GetStatus) != std::to_underlying(Scintilla::Status::Ok)) {
                    // FindTextFull also returns -1 on failure. Leave its status
                    // intact so the caller stops before editing a later match.
                    return missing;
                }
            }
            if (!forward && !at) break;
            at = forward ? bytes.find(anchor, at + 1) : bytes.rfind(anchor, at - 1);
        }
        return missing;
    }

    bool Accepts(intptr_t start, intptr_t end) const {
        using enum Scintilla::Message;
        if ((checkStart_ && SplitsCharacter(start)) || (checkEnd_ && SplitsCharacter(end))) return false;
        if (!foldedLiteral_.empty() && !MatchesNativeBytes(start, end)) return false;
        if (!native_) return true;
        if (wordFlags_ & std::to_underlying(Scintilla::FindOption::WholeWord))
            return editor_.Send(IsRangeWord, start, end) != 0;
        if (editor_.NativeCharacterBoundary(end, 1) != end) return false;
        // Word Start accepts prefixes. Scanning to the end of the word for
        // every candidate makes repeated letters quadratic.
        return wordFlags_ ? editor_.IsNativeWordStart(start) : editor_.NativeCharacterBoundary(start, -1) == start;
    }

private:
    // Marked single-byte characters can resemble a UTF-8 scalar together.
    // Match incomplete edge sequences exactly, leaving complete characters
    // in the middle to the core's case-aware matcher.
    void SplitSingleByteEdges(std::string_view pattern) {
        using namespace Scintilla::Internal;
        size_t first = 0;
        while (first < pattern.size() && NativeByteRuns::IsMalformedByte(UTF8Classify(pattern.substr(first))))
            ++first;
        size_t last = pattern.size();
        while (last > first && !EndsWithScalar(pattern.substr(first, last - first)))
            --last;
        leading_ = pattern.substr(0, first);
        middle_ = pattern.substr(first, last - first);
        trailing_ = pattern.substr(last);
        singleByteEdges_ = true;
    }

    static bool EndsWithScalar(std::string_view text) {
        using namespace Scintilla::Internal;
        size_t start = text.size() - 1;
        while (start && text.size() - start < UTF8MaxBytes && UTF8IsTrailByte(static_cast<unsigned char>(text[start])))
            --start;
        const auto status = UTF8Classify(text.substr(start));
        return !NativeByteRuns::IsMalformedByte(status) && (status & UTF8MaskWidth) == text.size() - start;
    }

    // Scintilla permits caret stops inside Unicode noncharacters. Literal
    // byte searches must still keep their complete UTF-8 encoding together.
    bool SplitsCharacter(intptr_t position) const {
        using enum Scintilla::Message;
        using namespace Scintilla::Internal;
        const auto length = editor_.Send(GetLength);
        if (position <= 0 || position >= length) return false;
        if (NativeByteRuns::Intersects(*editor_.RawNativeBytes(), position, position + 1))
            return editor_.NativeCharacterBoundary(position, -1) != position;
        constexpr intptr_t context = UTF8MaxBytes - 1;
        const auto first = std::max<intptr_t>(0, position - context);
        const auto last = position + std::min(context, length - position);
        char bytes[2 * context + 1];
        const Scintilla::TextRangeFull range{{first, last}, bytes};
        editor_.Send(GetTextRangeFull, 0, reinterpret_cast<intptr_t>(&range));
        auto start = position;
        while (start > first && UTF8IsTrailByte(static_cast<unsigned char>(bytes[start - first])))
            --start;
        if (start == position) return false;
        const auto width = UTF8Classify(bytes + (start - first), last - start) & UTF8MaskWidth;
        return start + width > position;
    }

    // A prefix may mix Unicode with several retained byte pairs. Consume
    // complete characters so the final pair cannot steal a Unicode suffix.
    bool StartsAtBoundary(std::string_view text, size_t offset) const {
        using namespace Scintilla::Internal;
        size_t pos = 0;
        while (pos < offset) {
            const auto status = UTF8Classify(text.substr(pos));
            if (NativeByteRuns::IsMalformedByte(status)) {
                if (!editor_.IsNativePair(text.substr(pos, 2))) return false;
                pos += 2;
            } else {
                pos += status & UTF8MaskWidth;
            }
        }
        return pos == offset;
    }

    // Ask the same literal matcher for the text immediately beside the
    // pair. Each folded byte can account for at most one UTF-8 scalar.
    bool MatchAdjacent(std::string_view text, intptr_t& edge, intptr_t limit, bool before) const {
        if (text.empty()) return true;
        constexpr intptr_t maxExpansion =
            Scintilla::Internal::UTF8MaxBytes * Scintilla::Internal::maxExpansionCaseConversion;
        const auto available = before ? edge - limit : limit - edge;
        if (!available) return false;
        const auto length = static_cast<intptr_t>(text.size());
        const auto factor = caseFlag_ ? 1 : maxExpansion;
        const auto extent = length > available / factor ? available : length * factor;
        const auto stop = before ? edge - extent : edge + extent;
        Scintilla::TextToFindFull find{{edge, stop}, text.data(), static_cast<intptr_t>(text.size()), {0, 0}};
        if (editor_.Send(Scintilla::Message::FindTextFull, caseFlag_, reinterpret_cast<intptr_t>(&find)) < 0)
            return false;
        if ((before ? find.chrgText.cpMax : find.chrgText.cpMin) != edge) return false;
        edge = before ? find.chrgText.cpMin : find.chrgText.cpMax;
        return before ? edge >= limit : edge <= limit;
    }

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
                if (static_cast<unsigned char>(byte) < 0x80 && editor_.NativeCharacterBoundary(pos, -1) == pos)
                    continue;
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
    bool singleByteEdges_ = false;
    bool checkStart_ = false;
    bool checkEnd_ = false;
    std::string_view leading_;
    std::string_view middle_;
    std::string_view trailing_;
    std::string_view foldedLiteral_;
    unsigned caseFlag_ = 0;
    unsigned wordFlags_ = 0;
};
