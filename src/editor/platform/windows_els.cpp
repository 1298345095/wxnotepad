// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
#include "editor/platform/windows_els.h"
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
} // namespace

std::optional<std::string> MapWindowsEls(std::string_view text, const GUID& service) {
    static const WindowsEls services;
    return services.Map(text, service);
}
#endif
