#pragma once

#include <string>
#include <string_view>
#include "UniConversion.h"

namespace Utf16 {
inline std::string ToUtf8(std::wstring_view remaining) {
    using namespace Scintilla::Internal;
    std::string replacement;
    // These core UTF-16 helpers stop at NUL. Convert each segment so the
    // original explicit-length WideCharToMultiByte behavior is retained.
    while (!remaining.empty()) {
        const auto nul = remaining.find(L'\0');
        const auto segment = remaining.substr(0, nul);
        const auto offset = replacement.size();
        const auto byteLength = UTF8Length(segment);
        replacement.resize(offset + byteLength);
        UTF8FromUTF16(segment, replacement.data() + offset, byteLength);
        if (nul == std::wstring_view::npos) break;
        replacement += '\0';
        remaining.remove_prefix(nul + 1);
    }
    return replacement;
}
} // namespace Utf16
