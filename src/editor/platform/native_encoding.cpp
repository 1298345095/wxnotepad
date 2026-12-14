#include "editor/platform/native_encoding.h"
#include "text/gb18030_mappings.h"
#include "editor/native_byte_runs.h"
#include "ScintillaTypes.h"
#include "ILexer.h"
#include "CharClassify.h"
#include <algorithm>
#include <climits>
#include <optional>
#include <utility>

namespace {
bool Gb18030DigitPair(std::string_view bytes) {
    return bytes.size() >= 2 && IsDbcsLeadByte(static_cast<unsigned char>(bytes[0]), Scintilla::Internal::cp936) &&
           bytes[1] >= '0' && bytes[1] <= '9';
}

bool StartsNativeBytePair(std::string_view bytes, unsigned page) {
    if (page != Gb18030CodePage) return StartsWithDbcsPair(bytes, page);
    // GB18030 uses GBK pairs and four-byte sequences made of two
    // lead/digit pairs. Each digit may be typed outside a hex escape.
    return StartsWithDbcsPair(bytes, Scintilla::Internal::cp936) || Gb18030DigitPair(bytes);
}

#ifdef __WXMSW__
std::optional<std::string> Convert(std::string_view input, UINT source, UINT target, DWORD flags) {
    if (input.empty()) return std::string();
    if (input.size() > INT_MAX) return std::nullopt;
    const auto length = static_cast<int>(input.size());
    const int units = MultiByteToWideChar(source, flags, input.data(), length, nullptr, 0);
    if (!units) return std::nullopt;
    std::wstring wide(static_cast<size_t>(units), L'\0');
    if (MultiByteToWideChar(source, flags, input.data(), length, wide.data(), units) != units) return std::nullopt;
    const int size = WideCharToMultiByte(target, 0, wide.data(), units, nullptr, 0, nullptr, nullptr);
    if (!size) return std::nullopt;
    std::string output(static_cast<size_t>(size), '\0');
    if (WideCharToMultiByte(target, 0, wide.data(), units, output.data(), size, nullptr, nullptr) != size)
        return std::nullopt;
    return output;
}

// GB18030 is the widest supported legacy encoding.
constexpr size_t maxLegacyCharacterBytes = 4;
constexpr size_t nativeDecodeBlockBytes = 4096;
constexpr size_t nativeEncodeBlockBytes = 1024 * 1024;

std::optional<std::string> DecodeRoundTrip(std::string_view bytes, UINT page) {
    auto text = Convert(bytes, page, CP_UTF8, MB_ERR_INVALID_CHARS);
    if (text && Convert(*text, CP_UTF8, page, 0) == bytes) return text;
    return std::nullopt;
}

size_t AppendNativeCharacter(std::string_view bytes, UINT page, std::string& result, NativeByteRanges& raw) {
    size_t rawWidth = 1;
    const auto maximum = std::min(maxLegacyCharacterBytes, bytes.size());
    for (size_t width = 1; width <= maximum; ++width) {
        const auto part = bytes.substr(0, width);
        if (const auto text = Convert(part, page, CP_UTF8, MB_ERR_INVALID_CHARS)) {
            if (Convert(*text, CP_UTF8, page, 0) == part) {
                result += *text;
                return width;
            }
            rawWidth = width; // A valid alias must keep its original encoding.
            break;
        }
    }
    const auto start = static_cast<intptr_t>(result.size());
    result += bytes.substr(0, rawWidth);
    const auto end = static_cast<intptr_t>(result.size());
    if (!raw.empty() && raw.back().end == start)
        raw.back().end = end;
    else
        raw.push_back({start, end});
    return rawWidth;
}

size_t AppendNativeBlock(std::string_view bytes, UINT page, std::string& result, NativeByteRanges& raw,
                         size_t limit = nativeDecodeBlockBytes) {
    const auto length = std::min(limit, bytes.size());
    // The next character may straddle the boundary by up to three bytes.
    for (size_t trim = 0; trim < std::min(length, maxLegacyCharacterBytes); ++trim) {
        const auto prefix = bytes.substr(0, length - trim);
        if (auto text = DecodeRoundTrip(prefix, page)) {
            if (result.empty() && prefix.size() == bytes.size())
                result = std::move(*text);
            else
                result += *text;
            return prefix.size();
        }
    }
    // An alias or malformed byte should only force per-character conversion
    // in its immediate vicinity. Keep lookahead across each smaller block.
    constexpr size_t retryBlockBytes = 128;
    size_t offset = 0;
    while (offset < length) {
        const auto rest = bytes.substr(offset);
        offset += length > retryBlockBytes ? AppendNativeBlock(rest, page, result, raw, retryBlockBytes)
                                           : AppendNativeCharacter(rest, page, result, raw);
    }
    return offset;
}
#endif
} // namespace

bool IsDbcsLeadByte(unsigned char byte, unsigned page) {
    using namespace Scintilla::Internal;
    return IsDBCSCodePage(page) && DBCSIsLeadByte(page, byte);
}

bool StartsWithDbcsPair(std::string_view bytes, unsigned page) {
    return bytes.size() >= 2 && IsDbcsLeadByte(static_cast<unsigned char>(bytes[0]), page) &&
           Scintilla::Internal::DBCSIsTrailByte(page, static_cast<unsigned char>(bytes[1]));
}

int NativeLegacyCharacterWidth(std::string_view bytes, unsigned page) {
    if (bytes.empty()) return 0;
    if (page == Gb18030CodePage) {
        if (Gb18030DigitPair(bytes)) return Gb18030DigitPair(bytes.substr(2)) ? 4 : 0;
        page = Scintilla::Internal::cp936;
    }
    if (!IsDbcsLeadByte(static_cast<unsigned char>(bytes.front()), page)) return 1;
    return StartsWithDbcsPair(bytes, page) ? 2 : 0;
}

std::string NativeDefaultEncodingBytes(std::string_view text) {
    return NativeBytesFromRanges(text, 0, {});
}

std::string NativeBytesFromRanges(std::string_view text, [[maybe_unused]] intptr_t start,
                                  [[maybe_unused]] const NativeByteRanges& ranges,
                                  [[maybe_unused]] std::optional<unsigned> codePage) {
#ifdef __WXMSW__
    if (const auto native = codePage.value_or(GetACP()); native != CP_UTF8) {
        // Bound both the intermediate UTF-16 allocation and the signed
        // Windows byte counts, even for a single multi-gigabyte text run.
        const auto encode = [native](auto part) {
            auto converted = Convert(part, CP_UTF8, native, 0);
            return converted ? std::move(*converted) : std::string(part);
        };
        return NativeByteRuns::Encode(text, start, ranges, encode, nativeEncodeBlockBytes);
    }
#endif
    return std::string(text);
}

std::string NativeDefaultEncodingBuffer(std::string_view bytes, NativeByteRanges& raw,
                                        [[maybe_unused]] std::optional<unsigned> codePage) {
    raw.clear();
#ifdef __WXMSW__
    if (const auto native = codePage.value_or(GetACP()); native != CP_UTF8) {
        // Validate round trips per block. A whole-file preflight would
        // allocate both a UTF-16 copy and a second encoded document.
        std::string result;
        if (bytes.size() > nativeDecodeBlockBytes) result.reserve(bytes.size());
        while (!bytes.empty())
            bytes.remove_prefix(AppendNativeBlock(bytes, native, result, raw));
        return result;
    }
#endif
    return std::string(bytes);
}

void AppendNativeCharacters(NativeByteRanges& output, std::string_view bytes, intptr_t offset, unsigned page) {
    for (size_t pos = 0; pos < bytes.size();) {
        if (static_cast<unsigned char>(bytes[pos]) <= 0x7f) {
            ++pos;
            continue;
        }
        const auto start = offset + static_cast<intptr_t>(pos);
        pos += StartsNativeBytePair(bytes.substr(pos), page) ? 2 : 1;
        const auto end = offset + static_cast<intptr_t>(pos);
        if (!output.empty() && output.back().end == start)
            output.back().end = end;
        else
            output.push_back({start, end});
    }
}

size_t NativeUtf16Units(std::string_view bytes, unsigned page) {
    // MultiByteToWideChar can consume punctuation after an invalid lead
    // byte. Count only pairs the editor treats as one native character.
    const bool dbcs = Scintilla::Internal::IsDBCSCodePage(page);
#ifdef __WXMSW__
    if (!dbcs && !bytes.empty() && bytes.size() <= INT_MAX) {
        const int units = MultiByteToWideChar(page, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
        if (units > 0) return static_cast<size_t>(units);
    }
#endif
    if (!dbcs && page != Gb18030CodePage) return bytes.size();
    size_t units = 0;
    while (!bytes.empty()) {
        const int width = std::max(1, NativeLegacyCharacterWidth(bytes, page));
        // Only four-byte GB18030 sequences can map to a surrogate pair.
        if (width == 4 && NativeDefaultEncodingCharacter(bytes, page) >= Scintilla::Internal::SUPPLEMENTAL_PLANE_FIRST)
            ++units;
        bytes.remove_prefix(width);
        ++units;
    }
    return units;
}

uint32_t NativeDefaultEncodingCharacter(std::string_view bytes, unsigned page) {
    if (bytes.empty()) return 0;
    const auto first = static_cast<unsigned char>(bytes.front());
    if (first <= 0x7f) return first;
#ifdef __WXMSW__
    if (page != CP_UTF8) {
        const int width = std::max(1, NativeLegacyCharacterWidth(bytes, page));
        wchar_t wide[2]{};
        MultiByteToWideChar(page, 0, bytes.data(), width, wide, 2);
        if (wide[0] >= 0xd800 && wide[0] <= 0xdbff && wide[1] >= 0xdc00 && wide[1] <= 0xdfff)
            return 0x10000 + ((static_cast<uint32_t>(wide[0]) - 0xd800) << 10) + wide[1] - 0xdc00;
        return static_cast<uint32_t>(wide[0]);
    }
#else
    if (page == Gb18030CodePage || page == Scintilla::Internal::cp936) {
        const auto width = NativeLegacyCharacterWidth(bytes, page);
        if (!width) return 0xdc80 + first;
        if (page == Gb18030CodePage) {
            unsigned value = 0;
            for (const unsigned char byte : bytes.substr(0, width))
                value = (value << 8) | byte;
            if (const auto compatible = Gb18030::CompatibilityDecode(value)) return *compatible;
        }
        static thread_local const wxCSConv gb18030("GB18030");
        static thread_local const wxCSConv gbk("CP936");
        const auto& converter = page == Gb18030CodePage ? gb18030 : gbk;
        wchar_t scalar{};
        if (converter.ToWChar(&scalar, 1, bytes.data(), width) == 1) return static_cast<uint32_t>(scalar);
        return 0xdc80 + first;
    }
#endif
    const auto status = Scintilla::Internal::UTF8Classify(bytes);
    if (status & Scintilla::Internal::UTF8MaskInvalid) return 0xdc80 + first;
    return static_cast<uint32_t>(
        Scintilla::Internal::UnicodeFromUTF8(reinterpret_cast<const unsigned char*>(bytes.data())));
}

std::string DecodeNativeSpans(std::string_view text, const NativeByteRanges& raw, unsigned page,
                              NativeByteRanges* decoded) {
    std::string result;
    size_t offset = 0;
    for (const auto& range : raw) {
        result += text.substr(offset, range.start - offset);
        const auto start = static_cast<intptr_t>(result.size());
        result += NativeDefaultEncodingUnicode(text.substr(range.start, range.end - range.start), page);
        if (decoded) decoded->push_back({start, static_cast<intptr_t>(result.size())});
        offset = range.end;
    }
    result += text.substr(offset);
    return result;
}

std::optional<std::string> NativeBufferToUnicode(std::string_view text, [[maybe_unused]] const NativeByteRanges& raw,
                                                 [[maybe_unused]] unsigned page) {
#ifdef __WXMSW__
    using namespace Scintilla::Internal;
    std::string result;
    result.reserve(text.size());
    auto range = raw.begin();
    size_t copied = 0;
    for (size_t pos = 0; pos < text.size();) {
        const auto start = pos;
        // Decode marked bytes and unmarked binary edits together. Limit
        // UTF-8 lookahead to the unmarked span even when the bytes line up.
        while (pos < text.size()) {
            const auto limit = range == raw.end() ? text.size() : static_cast<size_t>(range->start);
            if (pos == limit) {
                pos = static_cast<size_t>(range->end);
                ++range;
                continue;
            }
            if (pos > start && UTF8IsAscii(text[pos]) && StartsNativeBytePair(text.substr(pos - 1, 2), page)) {
                ++pos;
                continue;
            }
            if (!NativeByteRuns::IsMalformedByte(UTF8Classify(text.substr(pos, limit - pos)))) break;
            ++pos;
        }
        if (pos == start) {
            pos += UTF8BytesOfLead(static_cast<unsigned char>(text[pos]));
            continue;
        }
        result += text.substr(copied, start - copied);
        const auto decoded = Convert(text.substr(start, pos - start), page, CP_UTF8, 0);
        if (!decoded) return std::nullopt;
        result += *decoded;
        copied = pos;
    }
    result += text.substr(copied);
    return result;
#else
    return std::string(text);
#endif
}

std::string NativeDefaultEncodingUnicode(std::string_view bytes, [[maybe_unused]] std::optional<unsigned> codePage) {
#ifdef __WXMSW__
    if (const auto page = codePage.value_or(GetACP()); page != CP_UTF8) {
        if (auto text = Convert(bytes, page, CP_UTF8, 0)) return std::move(*text);
    }
#endif
    return std::string(bytes);
}

wxString NativeDefaultEncodingText(const wxString& text, unsigned codePage, size_t* nativeLength) {
    const auto bytes = NativeBytesFromRanges(text.utf8_string(), 0, {}, codePage);
    if (nativeLength) *nativeLength = bytes.size();
    return wxString::FromUTF8(NativeDefaultEncodingUnicode(bytes, codePage));
}

std::optional<std::string> NativeDefaultEncodingRoundTrip(std::string_view text, [[maybe_unused]] unsigned page) {
#ifdef __WXMSW__
    // EditConvertText uses explicit byte lengths and substitutes malformed sequences.
    using namespace Scintilla::Internal;
    std::string result;
    if (text.size() > nativeEncodeBlockBytes) result.reserve(text.size());
    while (!text.empty()) {
        // Keep continuation bytes with their lead, limiting lookahead even
        // when binary edits have inserted a long run of stray trail bytes.
        auto length = std::min(text.size(), nativeEncodeBlockBytes);
        const auto limit = std::min(text.size(), nativeEncodeBlockBytes + UTF8MaxBytes - 1);
        while (length < limit && UTF8IsTrailByte(static_cast<unsigned char>(text[length])))
            ++length;
        const auto bytes = Convert(text.substr(0, length), CP_UTF8, page, 0);
        if (!bytes) return std::nullopt;
        auto decoded = Convert(*bytes, page, CP_UTF8, 0);
        if (!decoded || (result.empty() && length == text.size())) return decoded;
        result += *decoded;
        text.remove_prefix(length);
    }
    return result;
#else
    return std::string(text);
#endif
}
