#include "document/encoding/utf7_hz_codec.h"
#include "document/encoding/utf16_codec.h"
#include "UniConversion.h"
#include <algorithm>
#include <iterator>

namespace {
#include "hz_mappings.h"
constexpr std::string_view base64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr unsigned utf16UnitBits = 16;
constexpr unsigned base64Bits = 6;

void AppendUtf16Be(std::string& bytes, unsigned unit) {
    bytes += static_cast<char>(unit >> 8);
    bytes += static_cast<char>(unit);
}
bool Utf7Direct(unsigned unit) {
    return unit == 0 || unit == '\t' || unit == '\n' || unit == '\r' || unit == ' ' || (unit >= 'A' && unit <= 'Z') ||
           (unit >= 'a' && unit <= 'z') || (unit >= '0' && unit <= '9') ||
           (unit < 128 && std::string_view("'(),-./:?").find(static_cast<char>(unit)) != std::string_view::npos);
}
template <size_t Size> std::optional<unsigned> Mapped(const HzMapping (&table)[Size], unsigned value) {
    const auto found = std::lower_bound(std::begin(table), std::end(table), value,
                                        [](const HzMapping& row, unsigned key) { return row.from < key; });
    return found != std::end(table) && found->from == value ? std::optional(found->to) : std::nullopt;
}
bool Gb2312Lead(unsigned value) {
    return (value >= 0xa1 && value <= 0xa9) || (value >= 0xb0 && value <= 0xf7);
}
std::optional<std::string> DecodeGb2312(std::string_view bytes) {
    std::string wide;
    for (size_t offset = 0; offset < bytes.size(); ++offset) {
        const auto first = static_cast<unsigned char>(bytes[offset]);
        unsigned unit = hzSingles[first];
        if (Gb2312Lead(first) && offset + 1 < bytes.size() && bytes[offset + 1] != '\0') {
            const auto second = static_cast<unsigned char>(bytes[++offset]);
            unit = Mapped(hzDecode, (first << 8) | second).value_or('?');
        }
        AppendUtf16Be(wide, unit);
    }
    return DecodeUtf16Be(wide);
}
bool ConsumeHzEscape(std::string_view bytes, size_t& offset, bool& shifted, std::string& gb2312) {
    if (bytes[offset] != '~' || offset + 1 >= bytes.size()) return false;
    const char next = bytes[offset + 1];
    if (next == '{' || next == '}') {
        shifted = next == '{';
        ++offset;
        return true;
    }
    if (next == '~' || next == '\n') {
        if (next == '~') gb2312 += '~';
        ++offset;
        return true;
    }
    return false;
}
} // namespace

std::optional<std::string> DecodeUtf7(std::string_view bytes) {
    std::string wide;
    for (size_t offset = 0; offset < bytes.size();) {
        const auto ch = static_cast<unsigned char>(bytes[offset++]);
        if (ch != '+') {
            AppendUtf16Be(wide, ch);
            continue;
        }
        if (offset < bytes.size() && bytes[offset] == '-') {
            AppendUtf16Be(wide, '+');
            ++offset;
            continue;
        }
        unsigned accumulator = 0;
        unsigned bits = 0;
        while (offset < bytes.size()) {
            const auto value = base64.find(bytes[offset]);
            if (value == std::string_view::npos) break;
            ++offset;
            accumulator = (accumulator << base64Bits) | static_cast<unsigned>(value);
            bits += base64Bits;
            if (bits >= utf16UnitBits) {
                bits -= utf16UnitBits;
                AppendUtf16Be(wide, (accumulator >> bits) & 0xffff);
            }
        }
        // Windows discards incomplete shifted units and accepts non-zero padding.
        if (offset < bytes.size() && bytes[offset] == '-') ++offset;
    }
    return DecodeUtf16Be(wide);
}

LegacyEncoded EncodeUtf7(std::string_view utf8) {
    const auto wide = EncodeUtf16Be(utf8);
    if (!wide) return {{}, true};
    std::string bytes;
    bool shifted = false;
    unsigned accumulator = 0;
    unsigned bits = 0;
    const auto close = [&] {
        if (!shifted) return;
        if (bits) bytes += base64[(accumulator << (base64Bits - bits)) & 63];
        bytes += '-';
        shifted = false;
        accumulator = bits = 0;
    };
    for (size_t offset = 0; offset < wide->size(); offset += 2) {
        const unsigned unit =
            (static_cast<unsigned char>((*wide)[offset]) << 8) | static_cast<unsigned char>((*wide)[offset + 1]);
        if (Utf7Direct(unit)) {
            close();
            bytes += static_cast<char>(unit);
        } else if (unit == '+') {
            close();
            bytes += "+-";
        } else {
            if (!shifted) {
                bytes += '+';
                shifted = true;
            }
            accumulator = (accumulator << utf16UnitBits) | unit;
            bits += utf16UnitBits;
            while (bits >= base64Bits) {
                bits -= base64Bits;
                bytes += base64[(accumulator >> bits) & 63];
            }
        }
    }
    close();
    return {bytes, false};
}

std::optional<std::string> DecodeHz(std::string_view bytes) {
    std::string gb2312;
    bool shifted = false;
    for (size_t offset = 0; offset < bytes.size(); ++offset) {
        const auto first = static_cast<unsigned char>(bytes[offset]);
        if (ConsumeHzEscape(bytes, offset, shifted, gb2312)) continue;
        if (shifted && offset + 1 < bytes.size() && bytes[offset + 1] != '\0') {
            gb2312 += static_cast<char>(first | 0x80);
            gb2312 += static_cast<char>(static_cast<unsigned char>(bytes[++offset]) | 0x80);
        } else {
            gb2312 += static_cast<char>(first);
        }
    }
    return DecodeGb2312(gb2312);
}

LegacyEncoded EncodeHz(std::string_view utf8) {
    std::string gb2312;
    for (size_t offset = 0; offset < utf8.size();) {
        const auto* lead = reinterpret_cast<const unsigned char*>(utf8.data() + offset);
        const auto width = Scintilla::Internal::UTF8BytesOfLead(*lead);
        const auto scalar = static_cast<unsigned>(Scintilla::Internal::UnicodeFromUTF8(lead));
        if (scalar < 128) {
            gb2312 += static_cast<char>(scalar);
        } else if (const auto value = Mapped(hzEncode, scalar); value.has_value()) {
            if (*value > 255) gb2312 += static_cast<char>(*value >> 8);
            gb2312 += static_cast<char>(*value);
        } else {
            gb2312.append(Scintilla::Internal::UTF16LengthFromUTF8ByteCount(width), '?');
        }
        offset += width;
    }
    std::string bytes;
    bool shifted = false;
    for (size_t offset = 0; offset < gb2312.size(); ++offset) {
        const auto first = static_cast<unsigned char>(gb2312[offset]);
        if (first >= 128) {
            // Native HZ consumes any high byte as a pair and discards a final orphan.
            if (offset + 1 == gb2312.size()) break;
            if (!shifted) bytes += "~{";
            shifted = true;
            bytes += static_cast<char>(first & 0x7f);
            bytes += static_cast<char>(static_cast<unsigned char>(gb2312[++offset]) & 0x7f);
        } else {
            if (shifted) bytes += "~}";
            shifted = false;
            bytes += static_cast<char>(first);
            if (first == '~') bytes += '~';
        }
    }
    // CP52936 deliberately leaves the final Chinese shift open.
    return {bytes, DecodeHz(bytes) != utf8};
}
