#include "document/encoding/iso2022_jp_codec.h"
#include "document/encoding/wx_conversion.h"
#include "UniConversion.h"
#include <algorithm>
#include <array>
#include <wx/strconv.h>
#ifdef __WXMSW__
#include <windows.h>
#endif

namespace {
#ifndef __WXMSW__
#include "iso2022_jp_mappings.h"
enum class OutputState { Ascii, Jis208, Jis212, Kana };
#endif
} // namespace

bool IsIso2022JpEncoding(FileEncoding encoding) {
    return encoding == FileEncoding::Iso2022Jp || encoding == FileEncoding::CsIso2022Jp ||
           encoding == FileEncoding::Iso2022JpSosi;
}

LegacyEncoded EncodeIso2022Jp(std::string_view utf8, FileEncoding encoding, const NativeByteRanges& raw) {
    if (utf8.empty()) return {{}, false};
#ifdef __WXMSW__
    (void)raw;
    const auto text = EncodingConversion::ToWide(wxMBConvUTF8(), utf8).value();
    const auto page = FindFileEncodingInfo(encoding).codePage;
    const auto count = static_cast<int>(text.size());
    const int capacity = WideCharToMultiByte(page, 0, text.data(), count, nullptr, 0, nullptr, nullptr);
    std::string bytes(static_cast<size_t>(capacity), '\0');
    WideCharToMultiByte(page, 0, text.data(), count, bytes.data(), capacity, nullptr, nullptr);
    // Original EditSaveFile deliberately omits the no-best-fit/loss-prompt
    // pass for these zero-flags pages. Substitution does not report loss.
    return {bytes, false};
#else
    OutputState state = OutputState::Ascii;
    bool kanaDesignated = false;
    std::string bytes;
    const auto select = [&](OutputState next) {
        if (state == next) return;
        switch (next) {
        case OutputState::Ascii:
            bytes += "\x1b(B";
            break;
        case OutputState::Jis208:
            bytes += "\x1b$B";
            break;
        case OutputState::Jis212:
            bytes += "\x1b$(D";
            break;
        case OutputState::Kana:
            if (encoding == FileEncoding::CsIso2022Jp)
                bytes += "\x1b(I";
            else {
                if (!kanaDesignated) bytes += "\x1b(J";
                kanaDesignated = true;
                bytes += '\x0e';
            }
            break;
        }
        state = next;
    };
    auto range = raw.begin();
    for (size_t offset = 0; offset < utf8.size();) {
        if (range != raw.end() && offset == static_cast<size_t>(range->start)) {
            select(OutputState::Ascii);
            const auto end = static_cast<size_t>(range->end);
            bytes.append(utf8.substr(offset, end - offset));
            offset = end;
            ++range;
            continue;
        }
        const auto* lead = reinterpret_cast<const unsigned char*>(utf8.data() + offset);
        const auto width = Scintilla::Internal::UTF8BytesOfLead(*lead);
        const auto scalar = static_cast<unsigned>(Scintilla::Internal::UnicodeFromUTF8(lead));
        if (scalar >= 0xff61 && scalar <= 0xff9f && encoding != FileEncoding::Iso2022Jp) {
            select(OutputState::Kana);
            bytes += static_cast<char>(0x21 + scalar - 0xff61);
        } else {
            const auto found = std::lower_bound(iso2022JpEncodeMappings.begin(), iso2022JpEncodeMappings.end(), scalar,
                                                [](const auto& row, unsigned value) { return row.scalar < value; });
            if (found != iso2022JpEncodeMappings.end() && found->scalar == scalar) {
                select(found->value & 0x10000 ? OutputState::Jis212 : OutputState::Jis208);
                bytes += static_cast<char>(found->value >> 8);
                bytes += static_cast<char>(found->value);
            } else {
                select(OutputState::Ascii);
                if (scalar < 128)
                    bytes += static_cast<char>(scalar);
                else
                    bytes.append(Scintilla::Internal::UTF16LengthFromUTF8ByteCount(width), '?');
            }
        }
        offset += width;
    }
    select(OutputState::Ascii);
    return {bytes, false};
#endif
}
