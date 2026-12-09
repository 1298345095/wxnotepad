#include "document/encoding/document_codec.h"
#include "document/encoding/gbk_codec.h"
#include "document/encoding/chinese_codec.h"
#include "document/encoding/japanese_korean_codec.h"
#include "document/encoding/euc_jp_codec.h"
#include "document/encoding/iso2022_jp_codec.h"
#include "document/encoding/iso2022_decode.h"
#include "document/encoding/iso2022_kr_cn_codec.h"

#include "document/encoding/utf7_hz_codec.h"
#include "document/encoding/mac_cjk_codec.h"
#include "document/encoding/utf16_codec.h"
#include "document/encoding/single_byte_codec.h"
#include "editor/platform/native_encoding.h"
#include "UniConversion.h"
#include <wx/translation.h>

namespace {
LegacyEncoded EncodeLegacy(std::string_view bytes, FileEncoding encoding) {
    using enum FileEncoding;
    if (encoding == Gbk) return EncodeGbk(bytes);
    if (IsSingleByteEncoding(encoding)) return EncodeSingleByte(bytes, encoding);
    if (encoding == EucJp) return EncodeEucJp(bytes);
    if (IsIso2022JpEncoding(encoding)) return EncodeIso2022Jp(bytes, encoding);
    if (IsIso2022KrCnEncoding(encoding)) return EncodeIso2022KrCn(bytes, encoding);

    if (encoding == Utf7) return EncodeUtf7(bytes);
    if (encoding == Hz) return EncodeHz(bytes);
    if (encoding == Windows932 || encoding == Windows949 || encoding == EucKr || encoding == Johab)
        return EncodeJapaneseKorean(bytes, encoding);
    if (IsMacCjkEncoding(encoding)) return EncodeMacCjk(bytes, encoding);
    return EncodeChinese(bytes, encoding);
}

LegacyEncoded EncodeUnmarkedNativeText(std::string_view bytes, FileEncoding encoding) {
    // Notepad4 EditSaveFile writes CPI_DEFAULT bytes without conversion. The
    // migrated buffer holds Unicode text plus any undecodable native bytes
    // produced by Base64 Decode. Retain those bytes while encoding text runs.
    LegacyEncoded result{{}, false};
    const auto appendText = [&](std::string_view text) {
        const auto encoded = EncodeLegacy(text, encoding);
        result.bytes += encoded.bytes;
        result.loss |= encoded.loss;
    };
    size_t run = 0;
    for (size_t offset = 0; offset < bytes.size();) {
        const auto status = Scintilla::Internal::UTF8Classify(bytes.substr(offset));
        if (status & Scintilla::Internal::UTF8MaskInvalid) {
            if (run != offset) appendText(bytes.substr(run, offset - run));
            result.bytes += bytes[offset++];
            run = offset;
        } else {
            offset += static_cast<size_t>(status & Scintilla::Internal::UTF8MaskWidth);
        }
    }
    if (run != bytes.size()) appendText(bytes.substr(run));
    return result;
}

LegacyEncoded EncodeNativeBuffer(std::string_view bytes, FileEncoding encoding, const NativeByteRanges& raw) {
    LegacyEncoded result{{}, false};
    const auto appendText = [&](std::string_view text) {
        const auto encoded = EncodeUnmarkedNativeText(text, encoding);
        result.bytes += encoded.bytes;
        result.loss |= encoded.loss;
    };
    intptr_t position = 0;
    for (const auto& range : raw) {
        if (position < range.start)
            appendText(bytes.substr(static_cast<size_t>(position), static_cast<size_t>(range.start - position)));
        result.bytes += bytes.substr(static_cast<size_t>(range.start), static_cast<size_t>(range.end - range.start));
        position = range.end;
    }
    if (position < static_cast<intptr_t>(bytes.size())) appendText(bytes.substr(static_cast<size_t>(position)));
    return result;
}

std::expected<LegacyEncoded, wxString> EncodeLegacyForSave(const std::string& bytes, FileEncoding encoding,
                                                           bool nativeDefault, const NativeByteRanges& raw) {
    if ((IsIso2022JpEncoding(encoding) || IsIso2022KrCnEncoding(encoding)) && !raw.empty()) {
        size_t offset = 0;
        for (const auto& range : raw) {
            const auto start = static_cast<size_t>(range.start);
            if (!IsUtf8(std::string_view(bytes).substr(offset, start - offset)))
                return std::unexpected(_("The document contains invalid UTF-8."));
            offset = static_cast<size_t>(range.end);
        }
        if (!IsUtf8(std::string_view(bytes).substr(offset)))
            return std::unexpected(_("The document contains invalid UTF-8."));
        return LegacyEncoded{IsIso2022JpEncoding(encoding) ? EncodeIso2022Jp(bytes, encoding, raw).bytes
                                                           : EncodeIso2022KrCn(bytes, encoding, raw).bytes,
                             false};
    }
    const bool validUtf8 = IsUtf8(bytes);
    if (!validUtf8 && !nativeDefault) return std::unexpected(_("The document contains invalid UTF-8."));
    return nativeDefault && (!validUtf8 || !raw.empty()) ? EncodeNativeBuffer(bytes, encoding, raw)
                                                         : EncodeLegacy(bytes, encoding);
}

bool IsLegacyEncoding(FileEncoding encoding) {
    using enum FileEncoding;
    return encoding == Gbk || IsSingleByteEncoding(encoding) || encoding == Gb18030 || encoding == Big5 ||
           encoding == ChineseCns || encoding == Windows932 || encoding == Windows949 || encoding == EucKr ||
           encoding == Johab || encoding == EucJp || encoding == Utf7 || encoding == Hz ||
           IsIso2022JpEncoding(encoding) || IsIso2022KrCnEncoding(encoding) || IsMacCjkEncoding(encoding);
}

wxString DecodeLegacyDocument(LoadedDocument& loaded) {
    using enum FileEncoding;
    auto& bytes = loaded.text;
    if (loaded.encoding == Utf7 || loaded.encoding == Hz) {
        bytes = (loaded.encoding == Utf7 ? DecodeUtf7(bytes) : DecodeHz(bytes)).value();
    } else if (loaded.encoding == Gbk) {
        const auto decoded = DecodeGbk(bytes);
        if (!decoded) return wxString(_("The file is not valid GBK (CP936). The document was not changed."));
        bytes = *decoded;
    } else if (IsIso2022KrCnEncoding(loaded.encoding) || IsIso2022JpEncoding(loaded.encoding)) {
        bytes = DecodeIso2022(bytes, FindFileEncodingInfo(loaded.encoding).codePage, &loaded.raw).value();
    } else if (IsSingleByteEncoding(loaded.encoding)) {
        bytes = DecodeSingleByte(bytes, loaded.encoding);
    } else if (IsMacCjkEncoding(loaded.encoding)) {
        bytes = DecodeMacCjk(bytes, loaded.encoding).value();
    } else if (loaded.encoding == Windows932 || loaded.encoding == Windows949 || loaded.encoding == EucKr ||
               loaded.encoding == Johab || loaded.encoding == EucJp) {
        const auto decoded =
            loaded.encoding == EucJp ? DecodeEucJp(bytes) : DecodeJapaneseKorean(bytes, loaded.encoding);
        if (!decoded)
            // TRANSLATORS: New wxnotepad source-decoding failure for Windows-932 or Windows-949 files.
            return wxString(_("The file could not be decoded with the selected Japanese or Korean encoding."));
        bytes = *decoded;
    } else if (loaded.encoding == Gb18030 || loaded.encoding == Big5 || loaded.encoding == ChineseCns) {
        const auto decoded = DecodeChinese(bytes, loaded.encoding);
        if (!decoded) return wxString(_("The file could not be decoded with the selected Chinese encoding."));
        bytes = *decoded;
    }
    return {};
}

} // namespace

wxString DecodeLoadedDocument(LoadedDocument& loaded, const EncodingOptions& options,
                              std::optional<unsigned> nativeAnsiCodePage) {
    using enum FileEncoding;
    auto& bytes = loaded.text;
    const bool utf16 = loaded.encoding == Utf16Le || loaded.encoding == Utf16Be;
    if (!utf16) loaded.variables = ReadOriginalFileVariables(bytes, options.noFileVariables, options.noEncodingTags);
    if (loaded.bom) bytes.erase(0, utf16 ? 2 : 3);
    if (loaded.systemDefault && (loaded.encoding != Utf8 || nativeAnsiCodePage.has_value())) {
        // Native ANSI keeps arbitrary bytes and aliases that cannot round-trip
        // through Unicode, just like the native Base64 Decode boundary.
        bytes = NativeDefaultEncodingBuffer(bytes, loaded.raw, nativeAnsiCodePage);
    } else if (IsLegacyEncoding(loaded.encoding)) {
        return DecodeLegacyDocument(loaded);
    } else if (utf16) {
        auto decoded = loaded.encoding == Utf16Be ? DecodeUtf16Be(bytes) : DecodeUtf16Le(bytes);
        if (!decoded)
            return wxString(loaded.encoding == Utf16Be ? _("The file is not valid UTF-16BE.")
                                                       : _("The file is not valid UTF-16LE."));
        bytes = std::move(*decoded);
        loaded.variables = ReadOriginalFileVariables(bytes, options.noFileVariables, options.noEncodingTags);
    } else if (!IsUtf8(bytes))
        return wxString(_("The file is not valid UTF-8. No other encoding was assumed."));
    return {};
}

std::expected<LegacyEncoded, wxString> EncodeDocument(std::string bytes, EncodingChoice current,
                                                      const NativeByteRanges& raw) {
    const auto encoding = current.encoding;
    using enum FileEncoding;
    if (IsLegacyEncoding(encoding)) {
        return EncodeLegacyForSave(bytes, encoding, current.systemDefault, raw);
    } else if (encoding == Utf16Le || encoding == Utf16Be) {
        auto encoded = encoding == Utf16Be ? EncodeUtf16Be(bytes) : EncodeUtf16Le(bytes);
        if (!encoded)
            return std::unexpected(encoding == Utf16Be ? _("The document could not be encoded as UTF-16BE.")
                                                       : _("The document could not be encoded as UTF-16LE."));
        bytes = std::move(*encoded);
        if (current.bom) bytes.insert(0, encoding == Utf16Be ? "\x{fe}\x{ff}" : "\x{ff}\x{fe}");
    } else if (current.bom)
        bytes.insert(0, "\x{ef}\x{bb}\x{bf}");
    return LegacyEncoded{std::move(bytes), false};
}
