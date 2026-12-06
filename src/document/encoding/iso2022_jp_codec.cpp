#include "document/encoding/iso2022_jp_codec.h"
#include "document/encoding/wx_conversion.h"
#include "UniConversion.h"
#include <algorithm>
#include <array>
#include <utility>

namespace {
#ifndef __WXMSW__
#include "iso2022_jp_mappings.h"
enum class OutputState { Ascii, Jis208, Jis212, Kana };
class JpOutput {
    OutputState state = OutputState::Ascii;
    bool kanaDesignated = false;
    FileEncoding encoding;

public:
    std::string bytes;
    explicit JpOutput(FileEncoding value) : encoding(value) {}
    void Select(OutputState next) {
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
    }
    void AppendScalar(unsigned scalar, unsigned width) {
        if (scalar >= 0xff61 && scalar <= 0xff9f && encoding != FileEncoding::Iso2022Jp) {
            Select(OutputState::Kana);
            bytes += static_cast<char>(0x21 + scalar - 0xff61);
            return;
        }
        const auto found = std::lower_bound(iso2022JpEncodeMappings.begin(), iso2022JpEncodeMappings.end(), scalar,
                                            [](const auto& row, unsigned value) { return row.scalar < value; });
        if (found != iso2022JpEncodeMappings.end() && found->scalar == scalar) {
            Select(found->value & 0x10000 ? OutputState::Jis212 : OutputState::Jis208);
            bytes += static_cast<char>(found->value >> 8);
            bytes += static_cast<char>(found->value);
        } else {
            Select(OutputState::Ascii);
            if (scalar < 128)
                bytes += static_cast<char>(scalar);
            else
                bytes.append(Scintilla::Internal::UTF16LengthFromUTF8ByteCount(width), '?');
        }
    }
};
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
    return {EncodingConversion::EncodeWindowsZeroFlags(utf8, FindFileEncodingInfo(encoding).codePage), false};
#else
    JpOutput output(encoding);
    auto range = raw.begin();
    for (size_t offset = 0; offset < utf8.size();) {
        if (range != raw.end() && offset == static_cast<size_t>(range->start)) {
            output.Select(OutputState::Ascii);
            const auto end = static_cast<size_t>(range->end);
            output.bytes.append(utf8.substr(offset, end - offset));
            offset = end;
            ++range;
            continue;
        }
        const auto* lead = reinterpret_cast<const unsigned char*>(utf8.data() + offset);
        const auto width = Scintilla::Internal::UTF8BytesOfLead(*lead);
        const auto scalar = static_cast<unsigned>(Scintilla::Internal::UnicodeFromUTF8(lead));
        output.AppendScalar(scalar, width);
        offset += width;
    }
    output.Select(OutputState::Ascii);
    return {std::move(output.bytes), false};
#endif
}
