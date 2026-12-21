#include "editor/editor_control.h"
#include "editor/editor_core.h"
#include "editor/ascii_character.h"
#include "editor/platform/native_encoding.h"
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
    // The original measures both the limit and the padding width in buffer
    // bytes. Each ANSI byte can occupy up to four bytes in the UTF-8 core.
    constexpr intptr_t MaxCoreBytes = 4 * (NumberBufferSize - 1);
    if (length > MaxCoreBytes) return true;
    const auto [source, first, last] =
        core_->ReadConversionSelection(Core::ConversionInput::Text, nativeBufferCodePage_);
    const auto& selected = source.bytes;
    if (selected.empty() || selected.size() >= NumberBufferSize) return true;
    const char* start = selected.c_str();
    while (*start && std::strchr(" \t\n\r\f\v", *start))
        ++start;
    const bool negative = *start == '-';
    if (*start == '+' || negative) ++start;
    // A native trail byte can look like x or X. Detect the marker in
    // decoded text while retaining the original byte width for padding.
    const auto characters =
        nativeBufferCodePage_ ? NativeDefaultEncodingUnicode(selected, nativeBufferCodePage_) : selected;
    const char* hexadecimal = std::strpbrk(characters.c_str(), "xX");
    const int radix = hexadecimal ? 16 : 10;
    if (hexadecimal && start[0] == '0' && (start[1] == 'x' || start[1] == 'X') && Ascii::HexDigit(start[2]) >= 0)
        start += 2;
    uint32_t value = 0;
    const auto parsed = std::from_chars(start, selected.data() + selected.size(), value, radix);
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
    std::array<char, NumberBufferSize> number{};
    const int width = static_cast<int>(selected.size()) - (hexadecimal ? 2 : 0);
    int written = 0;
    if (!hexadecimal)
        written = std::snprintf(number.data(), number.size(), "%0*u", width, value);
    else if (*hexadecimal == 'X')
        written = std::snprintf(number.data(), number.size(), "%#0*X", width, value);
    else
        written = std::snprintf(number.data(), number.size(), "%#0*x", width, value);
    ReplaceRangeAndSelect(first, last, std::string_view(number.data(), static_cast<size_t>(written)));
    return true;
}
