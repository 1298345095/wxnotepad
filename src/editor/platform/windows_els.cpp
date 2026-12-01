// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
#include "editor/platform/windows_els.h"
#include "editor/platform/custom_case.h"
#include <cstring>
#ifdef __WXMSW__
#include <wx/string.h>
#include <elscore.h>

namespace {
class WindowsEls {
public:
    WindowsEls() : library_(LoadLibraryExW(L"elscore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        if (!library_) return;
        getServices_ = reinterpret_cast<decltype(getServices_)>(GetProcAddress(library_, "MappingGetServices"));
        freeServices_ = reinterpret_cast<decltype(freeServices_)>(GetProcAddress(library_, "MappingFreeServices"));
        recognize_ = reinterpret_cast<decltype(recognize_)>(GetProcAddress(library_, "MappingRecognizeText"));
        freeBag_ = reinterpret_cast<decltype(freeBag_)>(GetProcAddress(library_, "MappingFreePropertyBag"));
    }
    ~WindowsEls() {
        if (library_) FreeLibrary(library_);
    }
    WindowsEls(const WindowsEls&) = delete;
    WindowsEls& operator=(const WindowsEls&) = delete;

    std::optional<std::string> Map(std::string_view text, const GUID& service) const {
        if (!getServices_ || !freeServices_ || !recognize_ || !freeBag_) return std::nullopt;
        MAPPING_ENUM_OPTIONS options{};
        options.Size = sizeof(options);
        options.pGuid = const_cast<GUID*>(&service);
        MAPPING_SERVICE_INFO* services = nullptr;
        DWORD count = 0;
        if (FAILED(getServices_(&options, &services, &count))) return std::nullopt;
        std::optional<std::string> result;
        if (services && count) {
            const auto input = wxString::FromUTF8(text.data(), text.size()).ToStdWstring();
            MAPPING_PROPERTY_BAG bag{};
            bag.Size = sizeof(bag);
            if (SUCCEEDED(recognize_(services, input.data(), static_cast<DWORD>(input.size()), 0, nullptr, &bag))) {
                // Successful empty/leading-NUL data remains distinct from failure.
                result = std::string{};
                if (bag.dwRangesCount && bag.prgResultRanges) {
                    const auto& range = bag.prgResultRanges[0];
                    const auto* output = static_cast<const wchar_t*>(range.pData);
                    const size_t length = range.dwDataSize / sizeof(wchar_t);
                    if (output && length) result = wxString(output, length).ToStdString(wxConvUTF8);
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
} // namespace

std::optional<std::string> MapWindowsEls(std::string_view text, const GUID& service) {
    static const WindowsEls services;
    return services.Map(text, service);
}
bool IsElsTransliteration(int command) {
    return command >= CustomCaseCommand::MalayalamLatin && command <= CustomCaseCommand::HangulDecomposition;
}

std::optional<std::string> MapElsTransliteration(std::string_view text, int command) {
    // Pinned Notepad4 EditMapTextCase selects these Windows services.
    static constexpr GUID Malayalam{0xd8b983b1, 0xf8bf, 0x4a2b, {0xbc, 0xd5, 0x5b, 0x5e, 0xa2, 0x06, 0x13, 0xe1}};
    static constexpr GUID Devanagari{0xc4a4dcfe, 0x2661, 0x4d02, {0x98, 0x35, 0xf4, 0x81, 0x87, 0x10, 0x98, 0x03}};
    static constexpr GUID Cyrillic{0x3dd12a98, 0x5afd, 0x4903, {0xa1, 0x3f, 0xe1, 0x7e, 0x6c, 0x0b, 0xfe, 0x01}};
    static constexpr GUID Bengali{0xf4dfd825, 0x91a4, 0x489f, {0x85, 0x5e, 0x9a, 0xd9, 0xbe, 0xe5, 0x57, 0x27}};
    static constexpr GUID Hangul{0x4ba2a721, 0xe43d, 0x41b7, {0xb3, 0x30, 0x53, 0x6a, 0xe1, 0xe4, 0x88, 0x63}};
    const GUID* service = nullptr;
    switch (command) {
    case CustomCaseCommand::MalayalamLatin:
        service = &Malayalam;
        break;
    case CustomCaseCommand::DevanagariLatin:
        service = &Devanagari;
        break;
    case CustomCaseCommand::CyrillicLatin:
        service = &Cyrillic;
        break;
    case CustomCaseCommand::BengaliLatin:
        service = &Bengali;
        break;
    case CustomCaseCommand::HangulDecomposition:
        service = &Hangul;
        break;
    default:
        return std::nullopt;
    }
    auto result = MapWindowsEls(text, *service);
    // Map explicit length, then compare only through the first NUL, like
    // EditMapTextCase. Successful empty/leading-NUL results are no change.
    const std::string original(text);
    if (result && (result->empty() || !result->front() || std::strcmp(original.c_str(), result->c_str()) == 0))
        return original;
    return result;
}
#endif
