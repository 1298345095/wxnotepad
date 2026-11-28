// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
#include "editor/platform/chinese_conversion.h"
#include <cstring>
#ifdef __WXMSW__
#include <wx/string.h>
#include <windows.h>
#include <elscore.h>
#include <optional>
#else
#include "editor/platform/chinese_nls_data.h"
#include "editor/platform/utf8_scalar.h"
#include <algorithm>
#include <span>
#endif

namespace {
#ifdef __WXMSW__
class ChineseEls {
public:
    ChineseEls() : library_(LoadLibraryExW(L"elscore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        if (!library_) return;
        getServices_ = reinterpret_cast<decltype(getServices_)>(GetProcAddress(library_, "MappingGetServices"));
        freeServices_ = reinterpret_cast<decltype(freeServices_)>(GetProcAddress(library_, "MappingFreeServices"));
        recognize_ = reinterpret_cast<decltype(recognize_)>(GetProcAddress(library_, "MappingRecognizeText"));
        freeBag_ = reinterpret_cast<decltype(freeBag_)>(GetProcAddress(library_, "MappingFreePropertyBag"));
    }
    ~ChineseEls() {
        if (library_) FreeLibrary(library_);
    }
    ChineseEls(const ChineseEls&) = delete;
    ChineseEls& operator=(const ChineseEls&) = delete;

    std::optional<std::string> Map(std::string_view text, bool simplified) const {
        if (!getServices_ || !freeServices_ || !recognize_ || !freeBag_) return std::nullopt;
        // The same local services selected by pinned EditMapTextCase.
        static constexpr GUID ToSimplified{
            0xa3a8333b, 0xf4fc, 0x42f6, {0xa0, 0xc4, 0x04, 0x62, 0xfe, 0x73, 0x17, 0xcb}};
        static constexpr GUID ToTraditional{
            0x3caccdc8, 0x5590, 0x42dc, {0x9a, 0x7b, 0xb5, 0xa6, 0xb5, 0xb3, 0xb6, 0x3b}};
        MAPPING_ENUM_OPTIONS options{};
        options.Size = sizeof(options);
        options.pGuid = const_cast<GUID*>(simplified ? &ToSimplified : &ToTraditional);
        MAPPING_SERVICE_INFO* services = nullptr;
        DWORD count = 0;
        if (FAILED(getServices_(&options, &services, &count))) return std::nullopt;
        std::optional<std::string> result;
        if (services && count) {
            const auto input = wxString::FromUTF8(text.data(), text.size()).ToStdWstring();
            MAPPING_PROPERTY_BAG bag{};
            bag.Size = sizeof(bag);
            if (SUCCEEDED(recognize_(services, input.data(), static_cast<DWORD>(input.size()), 0, nullptr, &bag))) {
                if (bag.dwRangesCount && bag.prgResultRanges) {
                    const auto& range = bag.prgResultRanges[0];
                    const auto* output = static_cast<const wchar_t*>(range.pData);
                    const size_t length = range.dwDataSize / sizeof(wchar_t);
                    // A leading NUL supplies no ELS buffer in the original and
                    // therefore enters its NLS fallback before the no-change gate.
                    if (output && length && output[0]) result = wxString(output, length).ToStdString(wxConvUTF8);
                }
                freeBag_(&bag);
            }
        }
        if (services) freeServices_(services);
        return result;
    }

private:
    HMODULE library_;
    decltype(&MappingGetServices) getServices_ = nullptr;
    decltype(&MappingFreeServices) freeServices_ = nullptr;
    decltype(&MappingRecognizeText) recognize_ = nullptr;
    decltype(&MappingFreePropertyBag) freeBag_ = nullptr;
};
#endif

std::string NlsChinese(std::string_view text, bool simplified) {
#ifdef __WXMSW__
    const auto input = wxString::FromUTF8(text.data(), text.size()).ToStdWstring();
    if (input.empty()) return std::string(text);
    const DWORD flags = simplified ? LCMAP_SIMPLIFIED_CHINESE : LCMAP_TRADITIONAL_CHINESE;
    const int count = LCMapStringEx(LOCALE_NAME_USER_DEFAULT, flags, input.data(), static_cast<int>(input.size()),
                                    nullptr, 0, nullptr, nullptr, 0);
    if (!count) return std::string(text);
    std::wstring output(count, L'\0');
    if (!LCMapStringEx(LOCALE_NAME_USER_DEFAULT, flags, input.data(), static_cast<int>(input.size()), output.data(),
                       count, nullptr, nullptr, 0))
        return std::string(text);
    return wxString(output).ToStdString(wxConvUTF8);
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
    static const ChineseEls services;
    const auto mapped = services.Map(text, simplified);
    auto output = mapped ? *mapped : NlsChinese(text, simplified);
#else
    auto output = NlsChinese(text, simplified);
#endif
    // Pinned EditMapTextCase maps the full explicit length, then compares only
    // through the first UTF-16 NUL before committing the original core edit.
    if (output.empty() || output.front() == '\0' || std::strcmp(original.c_str(), output.c_str()) == 0) return original;
    return output;
}
