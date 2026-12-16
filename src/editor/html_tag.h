#pragma once

#include "editor/ascii_character.h"
#include <string>
#include <string_view>

// Adapted from Notepad4 89b8b36 Helpers.h. See licenses/Notepad4.txt.
namespace HtmlTag {
// The input starts with the opening '<' and may include embedded PHP.
bool HasPairedPhpOpeningTag(std::string_view text);

constexpr bool IsNameCharacter(unsigned ch) noexcept {
    return (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || ch == ':' || ch == '_' ||
           ch == '-' || ch == '.';
}

// Only generate an end tag for a complete name followed by '>' or
// whitespace before attributes. A slash also rules out automatic closure.
constexpr bool CanCloseAfterName(unsigned ch) noexcept {
    return ch == '>' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\f';
}

inline bool IsVoid(std::string tag) {
    // Both original insertion paths deliberately close the one-letter <p>.
    if (tag.size() <= 1) return false;
    constexpr std::string_view VoidTags = " area base basefont br col command embed frame hr img input isindex keygen "
                                          "link meta param source track wbr ";
    for (auto& ch : tag)
        ch = static_cast<char>(Ascii::Lower(ch));
    return VoidTags.find(" " + tag + " ") != std::string_view::npos;
}
} // namespace HtmlTag
