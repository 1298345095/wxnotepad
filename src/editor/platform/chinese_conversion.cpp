// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
#include "editor/platform/chinese_conversion.h"
#include <cstring>
#ifdef __WXMSW__
#include <wx/string.h>
#include <windows.h>
#include "editor/platform/windows_nls.h"
#include "editor/platform/windows_els.h"
#else
#include "editor/platform/chinese_nls_data.h"
#include "editor/platform/utf8_scalar.h"
#include <algorithm>
#include <span>
#endif

namespace {

std::string NlsChinese(std::string_view text, bool simplified) {
#ifdef __WXMSW__
    const auto input = wxString::FromUTF8(text.data(), text.size()).ToStdWstring();
    if (input.empty()) return std::string(text);
    const DWORD flags = simplified ? LCMAP_SIMPLIFIED_CHINESE : LCMAP_TRADITIONAL_CHINESE;
    const auto output = WindowsNls::Map(input, flags);
    return output ? wxString(*output).ToStdString(wxConvUTF8) : std::string(text);
#else
    const auto mappings = simplified ? std::span<const ChineseNlsData::Mapping>(ChineseNlsData::Simplified)
                                     : std::span<const ChineseNlsData::Mapping>(ChineseNlsData::Traditional);
    std::string output;
    bool beforeNull = true;
    bool changedPrefix = false;
    for (size_t position = 0; position < text.size();) {
        const auto scalar = WindowsUtf8::ReadScalar(text.substr(position));
        const auto found = std::ranges::lower_bound(mappings, scalar.value, {}, &ChineseNlsData::Mapping::source);
        const auto mapped = found != mappings.end() && found->source == scalar.value ? found->target : scalar.value;
        if (scalar.value == 0) beforeNull = false;
        if (beforeNull && mapped != scalar.value) changedPrefix = true;
        WindowsUtf8::AppendScalar(output, mapped);
        position += scalar.consumed;
    }
    // The original compares decoded UTF-16 prefixes. An overlapping selection
    // can pass a partial UTF-8 scalar; decoding it alone is not a mapping edit.
    return changedPrefix ? output : std::string(text);
#endif
}
} // namespace

std::string ConvertChinese(std::string_view text, bool simplified) {
    const std::string original(text);
    if (text.empty()) return original;
#ifdef __WXMSW__
    // The same local services selected by pinned EditMapTextCase.
    static constexpr GUID ToSimplified{0xa3a8333b, 0xf4fc, 0x42f6, {0xa0, 0xc4, 0x04, 0x62, 0xfe, 0x73, 0x17, 0xcb}};
    static constexpr GUID ToTraditional{0x3caccdc8, 0x5590, 0x42dc, {0x9a, 0x7b, 0xb5, 0xa6, 0xb5, 0xb3, 0xb6, 0x3b}};
    const auto mapped = MapWindowsEls(text, simplified ? ToSimplified : ToTraditional);
    // Preserve the original fallback for empty or leading-NUL ELS data.
    auto output = mapped && !mapped->empty() && mapped->front() ? *mapped : NlsChinese(text, simplified);
#else
    auto output = NlsChinese(text, simplified);
#endif
    // Pinned EditMapTextCase maps the full explicit length, then compares only
    // through the first UTF-16 NUL before committing the original core edit.
    if (output.empty() || output.front() == '\0' || std::strcmp(original.c_str(), output.c_str()) == 0) return original;
    return output;
}
