#include "diagnostics/print.h"
#include "document/encoding/encoding_detection.h"
#include "document/encoding/japanese_korean_codec.h"
#include "file_helpers.h"
#include <filesystem>
#include <cstdio>
#include <stdexcept>

namespace {
void CheckOriginalAliases() {
    for (const auto* alias : {"euc-kr", "euckr", "cseuckr", "Johab", "cp1361", "ms1361"}) {
        const auto source = MatchSourceEncoding(alias);
        const unsigned page =
            std::string_view(alias).starts_with("euc") || std::string_view(alias) == "cseuckr" ? 51949 : 1361;
        if (!source.encoding.has_value() || source.unsupportedCodePage.has_value() ||
            FindFileEncodingInfo(*source.encoding).codePage != page)
            throw std::runtime_error("original EUC-KR and Johab aliases must select available, distinct codecs");
    }
}
void CheckCapturedFiles() {
    const std::filesystem::path fixtures(KOREAN_MULTIBYTE_FIXTURES);
    const auto input = TestFiles::Bytes(fixtures / "all-single-pairs.bin");
    for (const int page : {51949, 1361}) {
        const auto choice = DefaultEncodingChoice(page);
        if (!choice.has_value() || EncodingSetting(*choice) != page || choice->systemDefault || choice->systemOem)
            throw std::runtime_error("explicit Korean numeric identity remains distinct from ANSI/OEM");
        const auto original = TestFiles::Bytes(fixtures / ("cp" + std::to_string(page) + ".utf8"));
        if (DecodeJapaneseKorean(input, choice->encoding) != original)
            throw std::runtime_error(
                "all Korean byte inputs must decode exactly as independently captured original Open");
        const auto saved = EncodeJapaneseKorean(original, choice->encoding);
        if (saved.loss || saved.bytes != TestFiles::Bytes(fixtures / ("cp" + std::to_string(page) + ".saved.bin")))
            throw std::runtime_error("Korean canonical Save bytes must match independently captured original Save");
        const auto loss = EncodeJapaneseKorean("가갂¥😀\r\n", choice->encoding);
        if (!loss.loss || loss.bytes != TestFiles::Bytes(fixtures / ("cp" + std::to_string(page) + ".loss.bin")))
            throw std::runtime_error(std::to_string(page) +
                                     ": Korean loss must match original Save; produced=" + loss.bytes);
    }
}
void CheckEncodingDistinctions() {
    if (DecodeJapaneseKorean("\x81\x41", FileEncoding::EucKr, true) != "\u0081A" ||
        DecodeJapaneseKorean("\x81\x41", FileEncoding::Windows949, true) != "갂" ||
        DecodeJapaneseKorean("\x88\x63", FileEncoding::Johab, true) != "갂")
        throw std::runtime_error("explicit EUC-KR and Johab retain distinctions from CP949");
    for (const auto encoding : {FileEncoding::EucKr, FileEncoding::Johab}) {
        const std::string lead(1, encoding == FileEncoding::EucKr ? '\xa1' : '\x88');
        if (DecodeJapaneseKorean(lead, encoding, true) || DecodeJapaneseKorean(lead + " ", encoding, true) ||
            DecodeJapaneseKorean(lead + std::string("\0", 1), encoding, true))
            throw std::runtime_error("strict Korean detection rejects truncated and malformed DBCS sequences");
        if (DecodeJapaneseKorean(lead + std::string("\0", 1), encoding) != std::string("?\0", 2))
            throw std::runtime_error("explicit malformed Korean Open retains following NUL");
    }
}
void CheckWindows949Aliases() {
    for (const auto* alias :
         {"ksx1001", "ksc56011987", "csksc5601", "isoir149", "korean", "ksc56011989", "cp949", "ms949", "uhc"}) {
        if (MatchSourceEncoding(alias).encoding != FileEncoding::Windows949)
            throw std::runtime_error("original CP949 aliases retain CP949 identity");
    }
}
} // namespace

int main() {
    try {
        CheckOriginalAliases();
        CheckCapturedFiles();
        CheckEncodingDistinctions();
        CheckWindows949Aliases();
        std::puts("PASS: original EUC-KR and Johab identities");
    } catch (const std::exception& error) {
        DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
        return 1;
    }
}
