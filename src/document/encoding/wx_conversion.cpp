#include "document/encoding/wx_conversion.h"
#include <wx/strconv.h>
#ifdef __WXMSW__
#include <climits>
#include <windows.h>
#include <utility>
#endif

std::optional<std::wstring> EncodingConversion::ToWide(const wxMBConv& converter, std::string_view bytes) {
    if (bytes.empty()) return std::wstring{};
    const auto size = converter.ToWChar(nullptr, 0, bytes.data(), bytes.size());
    if (size == wxCONV_FAILED) return std::nullopt;
    std::wstring text(size, L'\0');
    const auto written = converter.ToWChar(text.data(), text.size(), bytes.data(), bytes.size());
    if (written == wxCONV_FAILED) return std::nullopt;
    text.resize(written);
    return text;
}

std::optional<std::string> EncodingConversion::FromWide(const wxMBConv& converter, std::wstring_view text) {
    if (text.empty()) return std::string{};
    const auto size = converter.FromWChar(nullptr, 0, text.data(), text.size());
    if (size == wxCONV_FAILED) return std::nullopt;
    std::string bytes(size, '\0');
    const auto written = converter.FromWChar(bytes.data(), bytes.size(), text.data(), text.size());
    if (written == wxCONV_FAILED) return std::nullopt;
    bytes.resize(written);
    return bytes;
}

#ifdef __WXMSW__
std::optional<std::string> EncodingConversion::DecodeWindowsCodePage(std::string_view bytes, unsigned codePage,
                                                                     bool strict) {
    if (bytes.empty()) return std::string{};
    if (bytes.size() > INT_MAX) return std::nullopt;
    const int count = static_cast<int>(bytes.size());
    const DWORD flags = strict ? MB_ERR_INVALID_CHARS : 0;
    const int size = MultiByteToWideChar(codePage, flags, bytes.data(), count, nullptr, 0);
    if (!size) return std::nullopt;
    std::wstring text(static_cast<size_t>(size), L'\0');
    if (MultiByteToWideChar(codePage, flags, bytes.data(), count, text.data(), size) != size) return std::nullopt;
    return FromWide(wxMBConvUTF8(), text);
}

namespace {
// CP950's sizing query may underestimate the space needed to write a
// substituted pair. Saturate the original double allocation before narrowing.
constexpr int DbcsCapacity(size_t utf8Bytes) {
    constexpr size_t maxBytesPerUtf8Byte = 2;
    return utf8Bytes > INT_MAX / maxBytesPerUtf8Byte ? INT_MAX : static_cast<int>(utf8Bytes * maxBytesPerUtf8Byte);
}
static_assert(DbcsCapacity(INT_MAX / 2) == INT_MAX - 1);
static_assert(DbcsCapacity(INT_MAX / 2 + 1) == INT_MAX);

std::wstring WindowsInput(std::string_view utf8) {
    auto text = EncodingConversion::ToWide(wxMBConvUTF8(), utf8);
    if (!text || text->size() > INT_MAX || (!utf8.empty() && text->empty()))
        throw EncodingConversion::ConversionFailure{};
    return std::move(*text);
}
} // namespace

LegacyEncoded EncodingConversion::EncodeWindowsNoBestFit(std::string_view utf8, unsigned codePage) {
    const auto text = WindowsInput(utf8);
    if (text.empty()) return {{}, false};
    BOOL loss = FALSE;
    // Like the original, retain the no-best-fit output when substitution occurs;
    // only a lossless pass is followed by the zero-flags conversion.
    const int capacity = DbcsCapacity(utf8.size());
    std::string bytes(static_cast<size_t>(capacity), '\0');
    const int count = static_cast<int>(text.size());
    int written =
        WideCharToMultiByte(codePage, WC_NO_BEST_FIT_CHARS, text.data(), count, bytes.data(), capacity, nullptr, &loss);
    if (!written) throw ConversionFailure{};
    if (!loss) {
        written = WideCharToMultiByte(codePage, 0, text.data(), count, bytes.data(), capacity, nullptr, nullptr);
        if (!written) throw ConversionFailure{};
    }
    bytes.resize(static_cast<size_t>(written));
    return {std::move(bytes), loss != FALSE};
}

// Original Notepad4 89b8b36 EditSaveFile/IsZeroFlagsCodePage.
// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
std::string EncodingConversion::EncodeWindowsZeroFlags(std::string_view utf8, unsigned codePage) {
    const auto text = WindowsInput(utf8);
    if (text.empty()) return {};
    const auto count = static_cast<int>(text.size());
    const int capacity = WideCharToMultiByte(codePage, 0, text.data(), count, nullptr, 0, nullptr, nullptr);
    if (!capacity) throw ConversionFailure{};
    std::string bytes(static_cast<size_t>(capacity), '\0');
    if (WideCharToMultiByte(codePage, 0, text.data(), count, bytes.data(), capacity, nullptr, nullptr) != capacity)
        throw ConversionFailure{};
    return bytes;
}
#endif
