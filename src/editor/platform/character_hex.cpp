// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
#include "editor/platform/character_hex.h"
#include "editor/ascii_character.h"
#include "editor/platform/utf8_scalar.h"
#include <cstdint>
#include <format>
#include <iterator>

namespace {
void AppendUtf16Scalar(std::u16string& result, uint32_t value) {
    if (value >= 0x10000) {
        result += static_cast<char16_t>(0xd800 + ((value - 0x10000) >> 10));
        value = 0xdc00 + (value & 0x3ff);
    }
    result += static_cast<char16_t>(value);
}
std::u16string Utf16(std::string_view text) {
    std::u16string result;
    for (size_t position = 0; position < text.size();) {
        const auto scalar = WindowsUtf8::ReadScalar(text.substr(position));
        AppendUtf16Scalar(result, scalar.value);
        position += scalar.consumed;
    }
    return result;
}
bool ReadHexEscape(std::string_view input, size_t& position, uint32_t& unit) {
    if (input.size() - position < 2) return false;
    const char prefix = input[position];
    const char form = input[position + 1];
    if (!((prefix == '\\' && (form == 'x' || form == 'u' || form == 'U')) || (prefix == 'U' && form == '+')))
        return false;
    const unsigned minimum = form == 'x' ? 2 : form == 'U' ? 8 : 4;
    const unsigned maximum = form == 'U' ? 8 : form == '+' ? 6 : 4;
    size_t end = position + 2;
    uint32_t value = 0;
    unsigned count = 0;
    while (end < input.size() && count < maximum) {
        const int digit = Ascii::HexDigit(input[end]);
        if (digit < 0) break;
        value = (value << 4) | digit;
        ++end;
        ++count;
    }
    if (count & 1) {
        --end;
        --count;
        value >>= 4;
    }
    if (count < minimum || value > 0x10ffff) return false;
    position = end;
    unit = value;
    return true;
}
} // namespace

std::string CharacterToHex(std::string_view text) {
    // EditCharacterToHex at pinned Notepad4 89b8b36: WCHAR formatting on both
    // platforms, including the extra annotation for exactly one surrogate pair.
    const auto input = Utf16(text);
    std::string result;
    for (const uint32_t unit : input) {
        if (unit <= 0xff)
            std::format_to(std::back_inserter(result), "\\x{:02X}", unit);
        else
            std::format_to(std::back_inserter(result), "\\u{:04X}", unit);
    }
    if (input.size() == 2 && input[0] >= 0xd800 && input[0] <= 0xdbff && input[1] >= 0xdc00 && input[1] <= 0xdfff) {
        const uint32_t scalar = 0x10000 + ((input[0] - 0xd800) << 10) + input[1] - 0xdc00;
        std::format_to(std::back_inserter(result), " U+{:06X}", scalar);
    }
    return result;
}

std::string HexToCharacter(std::string_view text) {
    // Escape syntax is ASCII. Copy all other bytes verbatim, including
    // incomplete UTF-8 at either end of a selection.
    std::string result;
    result.reserve(text.size());
    for (size_t position = 0; position < text.size();) {
        uint32_t value;
        if (!ReadHexEscape(text, position, value)) {
            result += text[position++];
            continue;
        }
        if (value >= 0xd800 && value <= 0xdbff) {
            auto next = position;
            uint32_t trail;
            if (ReadHexEscape(text, next, trail) && trail >= 0xdc00 && trail <= 0xdfff) {
                value = 0x10000 + ((value - 0xd800) << 10) + trail - 0xdc00;
                position = next;
            }
        }
        WindowsUtf8::AppendScalar(result, value);
    }
    return result;
}
