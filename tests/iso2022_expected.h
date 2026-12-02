#pragma once

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#ifdef __WXMSW__
#include <windows.h>
#endif

namespace Iso2022Fixtures {
struct ExpectedBytes {
    std::string text;
    std::string saved;
};
inline ExpectedBytes ForHost(unsigned page, std::string_view bytes, std::string text, std::string saved) {
#ifdef __WXMSW__
    // The frozen malformed-input observations were captured with ACP 936.
    // Seven-bit ISO-2022 and the capture environment keep the literal oracle.
    constexpr unsigned CapturedAnsiCodePage = 936;
    if (GetACP() != CapturedAnsiCodePage && std::ranges::any_of(bytes, [](unsigned char ch) { return ch >= 128; })) {
        const int size = MultiByteToWideChar(page, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
        std::wstring native(static_cast<size_t>(size), L'\0');
        if (size) MultiByteToWideChar(page, 0, bytes.data(), static_cast<int>(bytes.size()), native.data(), size);
        const int utf8Size =
            size ? WideCharToMultiByte(CP_UTF8, 0, native.data(), size, nullptr, 0, nullptr, nullptr) : 0;
        text.resize(static_cast<size_t>(utf8Size));
        if (utf8Size) WideCharToMultiByte(CP_UTF8, 0, native.data(), size, text.data(), utf8Size, nullptr, nullptr);
        const int savedSize =
            size ? WideCharToMultiByte(page, 0, native.data(), size, nullptr, 0, nullptr, nullptr) : 0;
        saved.resize(static_cast<size_t>(savedSize));
        if (savedSize) WideCharToMultiByte(page, 0, native.data(), size, saved.data(), savedSize, nullptr, nullptr);
    }
#else
    (void)page;
    (void)bytes;
#endif
    return {std::move(text), std::move(saved)};
}
} // namespace Iso2022Fixtures
