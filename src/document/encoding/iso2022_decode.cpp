// Original Notepad4 89b8b36 zero-flags ISO-2022 file conversion boundary.
// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
#include "document/encoding/iso2022_decode.h"
#include "document/encoding/euc_jp_codec.h"
#include "document/encoding/chinese_cns_codec.h"
#include "document/encoding/japanese_korean_codec.h"
#include "document/encoding/wx_conversion.h"
#include <array>
#include <wx/strconv.h>
#ifdef __WXMSW__
#include <windows.h>
#endif

namespace {
#ifndef __WXMSW__
#include "iso2022_decode_mappings.h"
enum class Plane { Ascii, Korean, Gb, Cns1, Cns2, Jis, Jis212, Kana };
struct Designation {
    std::string_view bytes;
    Plane active;
    Plane shifted;
};
constexpr std::array designations = {
    Designation{"&@$B", Plane::Jis, Plane::Jis},        Designation{"\x1b(B", Plane::Ascii, Plane::Ascii},
    Designation{"\x1b(J", Plane::Ascii, Plane::Kana},     Designation{"\x1b(I", Plane::Kana, Plane::Kana},
    Designation{"\x1b$@", Plane::Jis, Plane::Jis},        Designation{"\x1b$B", Plane::Jis, Plane::Jis},
    Designation{"\x1b$(@", Plane::Jis, Plane::Jis},       Designation{"\x1b$(B", Plane::Jis, Plane::Jis},
    Designation{"\x1b$(D", Plane::Jis212, Plane::Jis212}, Designation{"\x1b$)A", Plane::Gb, Plane::Gb},
    Designation{"\x1b$)C", Plane::Korean, Plane::Korean}, Designation{"\x1b$)G", Plane::Cns1, Plane::Cns1},
    Designation{"\x1b$*H", Plane::Cns2, Plane::Cns2},
};
constexpr unsigned char Escape = 0x1b;
constexpr unsigned char ShiftOut = 0x0e;
constexpr unsigned char ShiftIn = 0x0f;

std::string DecodeCapturedPlane(std::string_view bytes) {
    const auto& leads = iso2022Page20936Leads;
    const auto& singles = iso2022Page20936Singles;
    const auto& pairs = iso2022Page20936Pairs;
    std::wstring text;
    for (size_t offset = 0; offset < bytes.size();) {
        const auto lead = static_cast<unsigned char>(bytes[offset++]);
        if (leads[lead] && offset < bytes.size() && bytes[offset] != '\0') {
            const auto trail = static_cast<unsigned char>(bytes[offset++]);
            text += static_cast<wchar_t>(pairs[(lead - 0xa1) * 256 + trail]);
        } else
            text += static_cast<wchar_t>(singles[lead]);
    }
    return EncodingConversion::FromWide(wxMBConvUTF8(), text).value();
}
std::string DecodePlane(std::string_view bytes, Plane plane) {
    if (plane == Plane::Korean) return DecodeJapaneseKorean(bytes, FileEncoding::EucKr).value();
    if (plane == Plane::Jis || plane == Plane::Jis212) return DecodeEucJp(bytes).value();
    if (plane == Plane::Cns1 || plane == Plane::Cns2) return DecodeChineseCns(bytes, false).value();
    return DecodeCapturedPlane(bytes);
}
#endif
} // namespace

std::optional<std::string> DecodeIso2022(std::string_view bytes, unsigned page, NativeByteRanges* raw) {
    if (raw) raw->clear();
    if (bytes.empty()) return std::string{};
#ifdef __WXMSW__
    const auto count = static_cast<int>(bytes.size());
    const int size = MultiByteToWideChar(page, 0, bytes.data(), count, nullptr, 0);
    // The original successfully opens an empty buffer when NLS produces zero
    // characters (including designation-only and certain embedded-NUL inputs).
    if (!size) return std::string{};
    std::wstring text(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(page, 0, bytes.data(), count, text.data(), size);
    return EncodingConversion::FromWide(wxMBConvUTF8(), text);
#else
    (void)page;
    std::string result;
    const auto appendRaw = [&](std::string_view part) {
        for (const unsigned char ch : part) {
            const auto position = static_cast<intptr_t>(result.size());
            if (raw && ch >= 0x80) {
                if (!raw->empty() && raw->back().end == position)
                    raw->back().end = position + 1;
                else
                    raw->push_back({position, position + 1});
            }
            result += static_cast<char>(ch);
        }
    };
    Plane active = Plane::Ascii;
    Plane shifted = Plane::Ascii;
    bool initialShifts = true;
    size_t offset = 0;
    while (offset < bytes.size()) {
        const auto ch = static_cast<unsigned char>(bytes[offset]);
        if (initialShifts && (ch == ShiftIn || ch == ShiftOut)) {
            active = ch == ShiftOut ? shifted : Plane::Ascii;
            ++offset;
            continue;
        }
        initialShifts = false;
        if (ch == Escape) {
            bool found = false;
            for (const auto& designation : designations) {
                if (!bytes.substr(offset).starts_with(designation.bytes)) continue;
                offset += designation.bytes.size();
                active = designation.active;
                shifted = designation.shifted;
                initialShifts = found = true;
                break;
            }
            if (found) continue;
            active = shifted = Plane::Ascii;
            result += static_cast<char>(Escape);
            ++offset;
            continue;
        }
        if ((active == Plane::Ascii && ch == ShiftOut) || (active != Plane::Ascii && ch == ShiftIn)) {
            active = ch == ShiftOut ? shifted : Plane::Ascii;
            initialShifts = true;
            ++offset;
            continue;
        }
        if (active == Plane::Ascii) {
            auto end = offset + 1;
            while (end < bytes.size() && bytes[end] != Escape && bytes[end] != ShiftOut)
                ++end;
            // Linux retains undesignated high-bit fragments as marked raw bytes.
            appendRaw(bytes.substr(offset, end - offset));
            offset = end;
        } else if (active == Plane::Kana) {
            if (!ch) {
                active = Plane::Ascii;
                continue;
            }
            const auto kana = ch & 0x7f;
            const wchar_t scalar =
                kana >= 0x21 && kana <= 0x5f ? static_cast<wchar_t>(0xff61 + kana - 0x21) : L'\u30fb';
            result += EncodingConversion::FromWide(wxMBConvUTF8(), std::wstring_view(&scalar, 1)).value();
            ++offset;
        } else {
            auto end = offset;
            while (end + 1 < bytes.size() && bytes[end] != Escape && bytes[end] != ShiftIn && bytes[end + 1] != '\0')
                end += 2;
            std::string transformed(bytes.substr(offset, end - offset));
            const bool secondPlane = active == Plane::Cns2 || active == Plane::Jis212;
            for (size_t index = 0; index < transformed.size(); ++index) {
                const auto value = static_cast<unsigned char>(transformed[index]);
                transformed[index] = static_cast<char>(secondPlane && index % 2 ? value & 0x7f : value | 0x80);
            }
            result += DecodePlane(transformed, active);
            offset = end;
            if (offset < bytes.size() && bytes[offset] != Escape && bytes[offset] != ShiftIn) {
                // NLS stops the entire remaining conversion at a NUL trail,
                // except the final incomplete pair which remains raw text.
                if (offset + 2 < bytes.size() && bytes[offset + 1] == '\0') return result;
                if (bytes[offset] != ShiftOut) appendRaw(bytes.substr(offset, 1));
                ++offset;
            }
        }
    }
    return result;
#endif
}
