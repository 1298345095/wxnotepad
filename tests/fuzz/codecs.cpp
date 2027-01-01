#include "support.h"
#include "document/encoding/chinese_codec.h"
#include "document/encoding/document_codec.h"
#include "document/encoding/encoding_detection.h"
#include "document/encoding/euc_jp_codec.h"
#include "document/encoding/gbk_codec.h"
#include "document/encoding/iso2022_decode.h"
#include "document/encoding/iso2022_jp_codec.h"
#include "document/encoding/iso2022_kr_cn_codec.h"
#include "document/encoding/japanese_korean_codec.h"
#include "document/encoding/mac_cjk_codec.h"
#include "document/encoding/single_byte_codec.h"
#include "document/encoding/utf16_codec.h"
#include "document/encoding/utf7_hz_codec.h"
#include <array>

namespace {
constexpr std::array iso2022JpEncodings = {FileEncoding::Iso2022Jp, FileEncoding::CsIso2022Jp,
                                           FileEncoding::Iso2022JpSosi};
constexpr std::array iso2022KrCnEncodings = {FileEncoding::Iso2022Kr, FileEncoding::Iso2022CnSimplified,
                                             FileEncoding::Iso2022CnTraditional};
constexpr std::array macCjkEncodings = {FileEncoding::MacChineseSimplified, FileEncoding::MacChineseTraditional,
                                        FileEncoding::MacJapanese, FileEncoding::MacKorean};

void CheckDecoded(const std::optional<std::string>& text) {
    if (text) Fuzz::Check(IsUtf8(*text), "a successful decoder returns valid UTF-8, including embedded NUL");
}

void CheckStrictPair(const std::optional<std::string>& lenient, const std::optional<std::string>& strict) {
    CheckDecoded(lenient);
    CheckDecoded(strict);
    if (strict)
        Fuzz::Check(lenient.has_value() && *lenient == *strict,
                    "strict decoding succeeds only with the same Unicode output as lenient decoding");
}

void CheckRawRanges(std::string_view text, const NativeByteRanges& raw) {
    size_t offset = 0;
    const auto limit = static_cast<intptr_t>(text.size());
    for (const auto& range : raw) {
        Fuzz::Check(range.start >= static_cast<intptr_t>(offset) && range.start < range.end && range.end <= limit,
                    "native byte ranges remain sorted, non-empty, disjoint and within bounds");
        const auto start = static_cast<size_t>(range.start);
        Fuzz::Check(IsUtf8(text.substr(offset, start - offset)),
                    "decoded spans outside native byte ranges remain valid UTF-8");
        offset = static_cast<size_t>(range.end);
    }
    Fuzz::Check(IsUtf8(text.substr(offset)), "trailing decoded span outside native byte ranges remains valid UTF-8");
}

void CheckIso2022Decoded(const std::optional<std::string>& decoded, const NativeByteRanges& raw,
                         FileEncoding jpEncoding, FileEncoding krCnEncoding) {
    if (!decoded) return;
    CheckRawRanges(*decoded, raw);
    for (const auto encoding : {jpEncoding, krCnEncoding}) {
        const auto encoded = FindFileEncodingInfo(encoding).family == CodecFamily::Iso2022Jp
                                 ? EncodeIso2022Jp(*decoded, encoding, raw)
                                 : EncodeIso2022KrCn(*decoded, encoding, raw);
        NativeByteRanges reRaw;
        if (const auto reDecoded = DecodeIso2022(encoded.bytes, FindFileEncodingInfo(encoding).codePage, &reRaw))
            CheckRawRanges(*reDecoded, reRaw);
    }
}

void CheckUtf16(std::string_view text) {
    const auto little = EncodeUtf16Le(text);
    const auto big = EncodeUtf16Be(text);
    if (!little || !big) Fuzz::Fail("valid UTF-8 is representable in either UTF-16 byte order");
    Fuzz::Check(DecodeUtf16Le(*little) == text && DecodeUtf16Be(*big) == text,
                "valid Unicode roundtrips through UTF-16 without changing scalars");
}

void CheckUtf7AndHzEncode(std::string_view text) {
    const auto utf7 = EncodeUtf7(text);
    Fuzz::Check(!utf7.loss && DecodeUtf7(utf7.bytes) == text,
                "UTF-7 encodes and roundtrips every valid UTF-8 scalar without loss");
    const auto hz = EncodeHz(text);
    const auto hzDecoded = DecodeHz(hz.bytes);
    if (!hzDecoded) Fuzz::Fail("HZ-encoded output decodes to a buffer");
    Fuzz::Check(IsUtf8(*hzDecoded), "HZ-encoded output decodes to valid UTF-8");
    if (!hz.loss) Fuzz::Check(*hzDecoded == text, "lossless HZ encoding preserves Unicode");
}

void CheckLegacy(std::string_view text) {
    using enum FileEncoding;
    const auto gbk = EncodeGbk(text);
    if (!gbk.loss) Fuzz::Check(DecodeGbk(gbk.bytes) == text, "lossless GBK encoding preserves Unicode");
    for (const auto encoding : {Gb18030, Big5, ChineseCns}) {
        const auto encoded = EncodeChinese(text, encoding);
        if (!encoded.loss)
            Fuzz::Check(DecodeChinese(encoded.bytes, encoding) == text, "lossless Chinese encoding preserves Unicode");
    }
    for (const auto encoding : {Windows1252, Dos437}) {
        const auto encoded = EncodeSingleByte(text, encoding);
        if (!encoded.loss)
            Fuzz::Check(DecodeSingleByte(encoded.bytes, encoding) == text,
                        "lossless single-byte encoding preserves Unicode");
    }
    for (const auto encoding : {Windows932, Windows949, EucKr, Johab}) {
        const auto encoded = EncodeJapaneseKorean(text, encoding);
        if (!encoded.loss)
            Fuzz::Check(DecodeJapaneseKorean(encoded.bytes, encoding) == text,
                        "lossless Japanese/Korean encoding preserves Unicode");
    }
    const auto eucJp = EncodeEucJp(text);
    if (!eucJp.loss) Fuzz::Check(DecodeEucJp(eucJp.bytes) == text, "lossless EUC-JP encoding preserves Unicode");
    for (const auto encoding : macCjkEncodings) {
        const auto encoded = EncodeMacCjk(text, encoding);
        if (!encoded.loss)
            Fuzz::Check(DecodeMacCjk(encoded.bytes, encoding) == text, "lossless Mac CJK encoding preserves Unicode");
    }
    for (const auto encoding : iso2022JpEncodings) {
        const auto encoded = EncodeIso2022Jp(text, encoding);
        NativeByteRanges raw;
        if (const auto decoded = DecodeIso2022(encoded.bytes, FindFileEncodingInfo(encoding).codePage, &raw))
            CheckRawRanges(*decoded, raw);
    }
    for (const auto encoding : iso2022KrCnEncodings) {
        const auto encoded = EncodeIso2022KrCn(text, encoding);
        NativeByteRanges raw;
        if (const auto decoded = DecodeIso2022(encoded.bytes, FindFileEncodingInfo(encoding).codePage, &raw))
            CheckRawRanges(*decoded, raw);
    }
}

void CheckSelectedEncoding(const FileEncodingInfo& info, std::string_view payload, bool bom) {
    if (info.family == CodecFamily::SingleByte) {
        const auto decoded = DecodeSingleByte(payload, info.encoding);
        Fuzz::Check(IsUtf8(decoded), "every single-byte value has a valid Unicode mapping");
        const auto encoded = EncodeSingleByte(decoded, info.encoding);
        Fuzz::Check(!encoded.loss && DecodeSingleByte(encoded.bytes, info.encoding) == decoded,
                    "single-byte decoded characters re-encode without Unicode loss");
        if (IsUtf8(payload)) {
            const auto fromUtf8 = EncodeSingleByte(payload, info.encoding);
            if (!fromUtf8.loss)
                Fuzz::Check(DecodeSingleByte(fromUtf8.bytes, info.encoding) == payload,
                            "lossless single-byte encoding preserves Unicode");
        }
    }

    LoadedDocument loaded{.text = std::string(payload),
                          .raw = {},
                          .encoding = info.encoding,
                          .bom = bom && info.family == CodecFamily::Unicode,
                          .systemDefault = false,
                          .systemOem = false,
                          .variables = {}};
    if (DecodeLoadedDocument(loaded, {}, std::nullopt).empty()) {
        CheckRawRanges(loaded.text, loaded.raw);
        const auto encoded =
            EncodeDocument(loaded.text, EncodingChoice(loaded.encoding, loaded.bom, false, false), loaded.raw);
        Fuzz::Check(encoded.has_value(), "a decoded document re-encodes through EncodeDocument");
        if (info.family != CodecFamily::Unicode) {
            const auto nativeEncoded =
                EncodeDocument(loaded.text, EncodingChoice(loaded.encoding, false, true, false), loaded.raw);
            Fuzz::Check(nativeEncoded.has_value(), "a decoded legacy document re-encodes through the native path");
        }
    }
}
} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    using enum FileEncoding;
    Fuzz::InitializeWx();
    const auto bytes = Fuzz::Bytes(data, size);

    CheckDecoded(DecodeUtf16Le(bytes));
    CheckDecoded(DecodeUtf16Be(bytes));
    const auto utf7 = DecodeUtf7(bytes);
    Fuzz::Check(utf7.has_value() && IsUtf8(*utf7), "UTF-7 decoder always returns valid UTF-8");
    const auto hz = DecodeHz(bytes);
    Fuzz::Check(hz.has_value() && IsUtf8(*hz), "HZ decoder always returns valid UTF-8");

    const auto selector = size ? data[0] : uint8_t{0};
    const auto jpEncoding = iso2022JpEncodings[selector % iso2022JpEncodings.size()];
    const auto krCnEncoding = iso2022KrCnEncodings[(selector / 3) % iso2022KrCnEncodings.size()];
    NativeByteRanges isoRaw;
    CheckIso2022Decoded(DecodeIso2022(bytes, FindFileEncodingInfo(jpEncoding).codePage, &isoRaw), isoRaw, jpEncoding,
                        krCnEncoding);
#ifdef __WXMSW__
    CheckIso2022Decoded(DecodeIso2022(bytes, FindFileEncodingInfo(krCnEncoding).codePage, &isoRaw), isoRaw, jpEncoding,
                        krCnEncoding);
#endif

    CheckDecoded(DecodeGbk(bytes));
    for (const auto encoding : {Gb18030, Big5, ChineseCns})
        CheckStrictPair(DecodeChinese(bytes, encoding), DecodeChinese(bytes, encoding, true));
    for (const auto encoding : {Windows932, Windows949, EucKr, Johab})
        CheckStrictPair(DecodeJapaneseKorean(bytes, encoding), DecodeJapaneseKorean(bytes, encoding, true));
    CheckStrictPair(DecodeEucJp(bytes), DecodeEucJp(bytes, true));
    for (const auto encoding : macCjkEncodings) {
        const auto lenient = DecodeMacCjk(bytes, encoding);
        Fuzz::Check(lenient.has_value(), "lenient Mac CJK decoding always returns a buffer");
        CheckStrictPair(lenient, DecodeMacCjk(bytes, encoding, true));
    }
    for (const auto encoding : {Windows1252, Dos437}) {
        const auto decoded = DecodeSingleByte(bytes, encoding);
        Fuzz::Check(IsUtf8(decoded), "every single-byte value has a valid Unicode mapping");
        const auto encoded = EncodeSingleByte(decoded, encoding);
        Fuzz::Check(!encoded.loss && encoded.bytes == bytes, "CP1252 and DOS-437 roundtrip all source bytes");
    }

    if (size >= 1) {
        const auto all = ReloadEncodings();
        CheckSelectedEncoding(all[selector % all.size()], bytes.substr(1), (selector & 0x80U) != 0);
    }

    // Legacy encoders have a valid-UTF-8 precondition, enforced by DocumentSession.
    // Malformed byte streams are tested at the decoder/validator boundary instead.
    if (IsUtf8(bytes)) {
        CheckUtf16(bytes);
        CheckUtf7AndHzEncode(bytes);
        CheckLegacy(bytes);
    }
    return 0;
}
