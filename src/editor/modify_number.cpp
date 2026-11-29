#include "editor/editor_control.h"
#include "editor/ascii_character.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <limits>

// Adapted from Notepad4 89b8b36 Edit.cpp::EditModifyNumber;
// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
bool EditorControl::ModifyNumber(bool increase) {
    using enum Scintilla::Message;
    const auto length = Send(GetSelText);
    if (length == 0) return true;
    if (Send(SelectionIsRectangle)) return false;
    constexpr size_t NumberBufferSize = 32;
    if (length >= static_cast<intptr_t>(NumberBufferSize)) return true;
    std::array<char, NumberBufferSize> number{};
    Send(GetSelText, 0, reinterpret_cast<intptr_t>(number.data()));
    const char* start = number.data();
    while (*start && std::strchr(" \t\n\r\f\v", *start))
        ++start;
    const bool negative = *start == '-';
    if (*start == '+' || negative) ++start;
    const char* hexadecimal = std::strpbrk(number.data(), "xX");
    const int radix = hexadecimal ? 16 : 10;
    if (hexadecimal && start[0] == '0' && (start[1] == 'x' || start[1] == 'X') && Ascii::HexDigit(start[2]) >= 0)
        start += 2;
    uint32_t value = 0;
    const auto numberEnd = std::find(number.begin(), number.end(), '\0');
    const auto numberLength = static_cast<size_t>(numberEnd - number.begin());
    const auto parsed = std::from_chars(start, number.data() + numberLength, value, radix);
    if (parsed.ptr == start) return true;
    // Windows strtoul saturates before applying the sign on overflow. Its
    // unsigned long is 32 bits even on x64; Linux unsigned long is wider.
    constexpr auto Maximum = std::numeric_limits<uint32_t>::max();
    if (parsed.ec == std::errc::result_out_of_range)
        value = Maximum;
    else if (negative)
        value = uint32_t{0} - value;
    if (increase && value < Maximum)
        ++value;
    else if (!increase && value > 0)
        --value;
    const int width = static_cast<int>(numberLength) - (hexadecimal ? 2 : 0);
    int written = 0;
    if (!hexadecimal)
        written = std::snprintf(number.data(), number.size(), "%0*u", width, value);
    else if (*hexadecimal == 'X')
        written = std::snprintf(number.data(), number.size(), "%#0*X", width, value);
    else
        written = std::snprintf(number.data(), number.size(), "%#0*x", width, value);
    ReplaceRangeAndSelect(Send(GetSelectionStart), Send(GetSelectionEnd),
                          std::string_view(number.data(), static_cast<size_t>(written)));
    return true;
}
