#pragma once

#include <string>
#include <string_view>

namespace TestLog {
// Keep fixture diagnostics lossless and on one line, including arbitrary bytes,
// embedded NUL, terminal controls and non-UTF-8 names read from capture files.
inline std::string Hex(std::string_view field) {
    constexpr char digits[] = "0123456789abcdef";
    std::string output;
    for (const unsigned char byte : field) {
        output += digits[byte >> 4];
        output += digits[byte & 15];
    }
    return output;
}
} // namespace TestLog
