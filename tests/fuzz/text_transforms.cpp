#include "support.h"
#include "document/encoding/encoding_detection.h"
#include "editor/platform/character_hex.h"
#include "editor/platform/custom_case.h"
#include "editor/platform/escape_text.h"
#include "editor/platform/sort_collation.h"
#include "LaTeXInput.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <string>

namespace {
constexpr std::array caseCommands = {
    CustomCaseCommand::Title,     CustomCaseCommand::Sentence,          CustomCaseCommand::Invert,
    CustomCaseCommand::Fullwidth, CustomCaseCommand::Halfwidth,         CustomCaseCommand::Hiragana,
    CustomCaseCommand::Katakana,  CustomCaseCommand::SimplifiedChinese, CustomCaseCommand::TraditionalChinese,
};

std::wstring MakeUtf16Units(std::string_view bytes) {
    std::wstring result;
    result.reserve(bytes.size() / 2);
    for (size_t offset = 0; offset + 1 < bytes.size(); offset += 2) {
        const auto low = static_cast<unsigned>(static_cast<unsigned char>(bytes[offset]));
        const auto high = static_cast<unsigned>(static_cast<unsigned char>(bytes[offset + 1]));
        const auto unit = static_cast<uint16_t>(low | (high << 8U));
        result.push_back(static_cast<wchar_t>(unit));
    }
    return result;
}

bool IsSingleSupplementaryScalar(std::string_view utf8) {
    return utf8.size() == 4 && static_cast<unsigned char>(utf8[0]) >= 0xf0U;
}

void CheckCollation(std::string_view bytes) {
    const size_t third = bytes.size() / 3;
    const auto a = MakeUtf16Units(bytes.substr(0, third));
    const auto b = MakeUtf16Units(bytes.substr(third, third));
    const auto c = MakeUtf16Units(bytes.substr(third * 2));

    const OriginalLogicalKey ka(a);
    const OriginalLogicalKey kb(b);
    const OriginalLogicalKey kc(c);

    Fuzz::Check(ka.Compare(ka) == 0 && kb.Compare(kb) == 0 && kc.Compare(kc) == 0, "logical collation is reflexive");
    const int ab = ka.Compare(kb);
    const int ba = kb.Compare(ka);
    const int bc = kb.Compare(kc);
    const int cb = kc.Compare(kb);
    const int ac = ka.Compare(kc);
    const int ca = kc.Compare(ka);

    Fuzz::Check(ab == -ba && bc == -cb && ac == -ca, "logical collation is antisymmetric");
    if (ab <= 0 && bc <= 0) {
        Fuzz::Check(ac <= 0 && ((ab < 0 || bc < 0) ? ac < 0 : ac == 0), "logical collation is transitive");
    }
    if (ab >= 0 && bc >= 0) {
        Fuzz::Check(ac >= 0 && ((ab > 0 || bc > 0) ? ac > 0 : ac == 0), "logical collation is transitive");
    }

    const auto extension = OriginalExtensionOffset(a);
    Fuzz::Check(extension <= a.size() && (extension == a.size() || a[extension] == L'.'),
                "extension offset stays within bounds and points to a dot when found");

    const auto upper = OriginalNlsUppercase(a);
    Fuzz::Check(upper == OriginalNlsUppercase(a), "NLS uppercase is deterministic");
}

void CheckEscapesAndHex(std::string_view bytes, bool validUtf8) {
    const auto escapedC = MapEscapeText(bytes, CustomCaseCommand::EscapeC);
    Fuzz::Check(MapEscapeText(escapedC, CustomCaseCommand::UnescapeC) == bytes,
                "C escape/unescape roundtrips arbitrary byte sequences");
    (void)MapEscapeText(bytes, CustomCaseCommand::UnescapeC);

    const auto escapedHtml = MapEscapeText(bytes, CustomCaseCommand::EscapeHtml);
    Fuzz::Check(MapEscapeText(escapedHtml, CustomCaseCommand::UnescapeHtml) == bytes,
                "HTML escape/unescape roundtrips arbitrary byte sequences");
    (void)MapEscapeText(bytes, CustomCaseCommand::UnescapeHtml);

    const auto hex = CharacterToHex(bytes);
    Fuzz::Check(IsUtf8(hex), "CharacterToHex output is valid ASCII/UTF-8");
    const auto unhexed = HexToCharacter(bytes);
    if (validUtf8) {
        Fuzz::Check(IsUtf8(unhexed), "HexToCharacter preserves valid UTF-8");
        if (!IsSingleSupplementaryScalar(bytes)) {
            Fuzz::Check(HexToCharacter(hex) == bytes,
                        "CharacterToHex/HexToCharacter roundtrips valid UTF-8 outside the single-surrogate annotation");
        }
    }
}

void CheckCaseAndWidth(std::string_view bytes, uint8_t selector, bool validUtf8) {
    const int command = caseCommands[selector % caseCommands.size()];
    const auto mapped = MapCustomCase(bytes, command);
    Fuzz::Check(mapped == MapCustomCase(bytes, command), "MapCustomCase is deterministic");
    if (validUtf8) Fuzz::Check(IsUtf8(mapped), "MapCustomCase preserves valid UTF-8");
}

void CheckLatex(std::string_view bytes) {
    if (bytes.empty()) return;
    const auto direct = GetLaTeXInputUnicodeCharacter(bytes.data(), bytes.size());
    Fuzz::Check(direct == GetLaTeXInputUnicodeCharacter(bytes.data(), bytes.size()),
                "LaTeX/Emoji lookup is deterministic");
    const auto bounded = bytes.substr(0, std::min<size_t>(bytes.size(), MaxLaTeXInputBufferLength));
    (void)GetLaTeXInputUnicodeCharacter(bounded.data(), bounded.size());
    std::string emoji = ":";
    emoji.append(bounded.substr(0, std::min<size_t>(bounded.size(), MaxEmojiInputSequenceLength - 1)));
    (void)GetLaTeXInputUnicodeCharacter(emoji.data(), emoji.size());
}
} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    Fuzz::InitializeWx();
    const auto bytes = Fuzz::Bytes(data, size);
    const bool validUtf8 = IsUtf8(bytes);

    CheckCollation(bytes);
    CheckEscapesAndHex(bytes, validUtf8);
    if (size >= 1) {
        const auto payload = bytes.substr(1);
        CheckCaseAndWidth(payload, data[0], IsUtf8(payload));
    } else {
        CheckCaseAndWidth(bytes, 0, true);
    }
    CheckLatex(bytes);
    return 0;
}
