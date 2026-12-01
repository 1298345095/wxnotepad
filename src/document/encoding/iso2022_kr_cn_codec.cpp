// Original Notepad4 89b8b36 zero-flags CP50225/50227/50229 Save boundary.
// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
#include "document/encoding/iso2022_kr_cn_codec.h"
#include "document/encoding/wx_conversion.h"
#include "UniConversion.h"
#include <algorithm>
#include <array>
#include <span>
#include <wx/strconv.h>
#ifdef __WXMSW__
#include <windows.h>
#endif

namespace {
#ifndef __WXMSW__
#include "iso2022_kr_cn_mappings.h"
std::span<const Iso2022ScalarMapping> Mappings(FileEncoding encoding) {
    if (encoding == FileEncoding::Iso2022Kr) return iso2022Page50225;
    if (encoding == FileEncoding::Iso2022CnSimplified) return iso2022Page50227;
    return iso2022Page50229;
}
#endif
} // namespace

bool IsIso2022KrCnEncoding(FileEncoding encoding) {
    return encoding == FileEncoding::Iso2022Kr || encoding == FileEncoding::Iso2022CnSimplified ||
           encoding == FileEncoding::Iso2022CnTraditional;
}

LegacyEncoded EncodeIso2022KrCn(std::string_view utf8, FileEncoding encoding, const NativeByteRanges& raw) {
    if (utf8.empty()) return {{}, false};
#ifdef __WXMSW__
    (void)raw;
    const auto text = EncodingConversion::ToWide(wxMBConvUTF8(), utf8).value();
    const auto page = FindFileEncodingInfo(encoding).codePage;
    const auto count = static_cast<int>(text.size());
    const int size = WideCharToMultiByte(page, 0, text.data(), count, nullptr, 0, nullptr, nullptr);
    std::string bytes(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(page, 0, text.data(), count, bytes.data(), size, nullptr, nullptr);
    // IsZeroFlagsCodePage in original EditSaveFile deliberately skips the
    // used-default-character test and therefore does not show a loss prompt.
    return {bytes, false};
#else
    const auto mappings = Mappings(encoding);
    const char designation = encoding == FileEncoding::Iso2022Kr             ? 'C'
                             : encoding == FileEncoding::Iso2022CnSimplified ? 'A'
                                                                             : 'G';
    std::string bytes;
    unsigned designated = 0;
    bool shifted = false;
    size_t rawIndex = 0;
    for (size_t offset = 0; offset < utf8.size();) {
        if (rawIndex < raw.size() && static_cast<size_t>(raw[rawIndex].start) == offset) {
            if (shifted) bytes += '\x0f';
            shifted = false;
            const auto end = static_cast<size_t>(raw[rawIndex++].end);
            bytes += utf8.substr(offset, end - offset);
            offset = end;
            continue;
        }
        const auto* lead = reinterpret_cast<const unsigned char*>(utf8.data() + offset);
        const auto width = Scintilla::Internal::UTF8BytesOfLead(*lead);
        const auto scalar = static_cast<unsigned>(Scintilla::Internal::UnicodeFromUTF8(lead));
        const auto found = std::lower_bound(mappings.begin(), mappings.end(), scalar,
                                            [](const auto& item, unsigned value) { return item.scalar < value; });
        const auto encoded = found != mappings.end() && found->scalar == scalar ? found->encoded : unsigned{'?'};
        constexpr unsigned DoubleByte = 0x8000;
        if (encoded & DoubleByte) {
            const unsigned plane = encoded & 0x10000 ? 2 : 1;
            if (designated != plane) {
                bytes += plane == 2 ? "\x1b$*H" : "\x1b$)";
                if (plane == 1) bytes += designation;
                designated = plane;
            }
            if (!shifted) bytes += '\x0e';
            shifted = true;
            bytes += static_cast<char>((encoded >> 8) & 0x7f);
            bytes += static_cast<char>(encoded & 0xff);
        } else {
            if (shifted) bytes += '\x0f';
            shifted = false;
            bytes += static_cast<char>(encoded);
            if (scalar > 0xffff) bytes += '?';
        }
        offset += width;
    }
    return {bytes, false};
#endif
}
