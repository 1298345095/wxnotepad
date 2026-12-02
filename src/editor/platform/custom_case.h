#pragma once
#include <string>
#include <string_view>

// Original core mapping values and resource IDs passed through CustomCaseMapping.
namespace CustomCaseCommand {
inline constexpr int Upper = 1;
inline constexpr int Lower = 2;
inline constexpr int CharacterToHex = 40202;
inline constexpr int HexToCharacter = 40203;
inline constexpr int EscapeC = 40204;
inline constexpr int UnescapeC = 40205;
inline constexpr int EscapeHtml = 40206;
inline constexpr int UnescapeHtml = 40207;
inline constexpr int Invert = 40208;
inline constexpr int Sentence = 40209;
inline constexpr int Title = 40210;
inline constexpr int Fullwidth = 40211;
inline constexpr int Halfwidth = 40212;
inline constexpr int SimplifiedChinese = 40213;
inline constexpr int TraditionalChinese = 40214;
inline constexpr int Hiragana = 40215;
inline constexpr int Katakana = 40216;
inline constexpr int MalayalamLatin = 40217;
inline constexpr int DevanagariLatin = 40218;
inline constexpr int CyrillicLatin = 40219;
inline constexpr int BengaliLatin = 40220;
inline constexpr int HangulDecomposition = 40221;
inline constexpr int HanjaToHangul = 40222;
} // namespace CustomCaseCommand

std::string MapCustomCase(std::string_view text, int command);

// UTF-16 code units, including on platforms with 32-bit wchar_t. The pinned
// Sort Lines Ignore Case option uses NLS uppercase without linguistic casing.
std::wstring OriginalNlsUppercase(std::wstring_view text);
