#pragma once
#include "editor_test_helpers.h"
#include <wx/modalhook.h>
#include <wx/msgdlg.h>
#include <array>
#include <cstring>
#include <windows.h>
#include <elscore.h>

namespace TestEls {
// Patch only the actual ELS boundary inside this owned Windows x64 fixture.
class ApiPatch {
public:
    explicit ApiPatch(const char* name)
        : library_(LoadLibraryExW(L"elscore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)),
          address_(reinterpret_cast<void*>(GetProcAddress(library_, name))) {
        if (!address_) throw TestEditor::Failure("resolve actual Windows ELS export");
        std::memcpy(saved_.data(), address_, saved_.size());
    }
    virtual ~ApiPatch() {
        Restore();
        FreeLibrary(library_);
    }
    void Fail() { Replace({0xb8, 0x05, 0x40, 0x00, 0x80, 0xc3}); }

protected:
    void Restore() { Replace(saved_); }
    void Replace(const std::array<unsigned char, 12>& bytes) {
        DWORD previous = 0;
        if (!VirtualProtect(address_, bytes.size(), PAGE_EXECUTE_READWRITE, &previous)) std::abort();
        std::memcpy(address_, bytes.data(), bytes.size());
        FlushInstructionCache(GetCurrentProcess(), address_, bytes.size());
        DWORD discarded = 0;
        if (!VirtualProtect(address_, bytes.size(), previous, &discarded)) std::abort();
    }
    HMODULE library_;
    void* address_;

private:
    std::array<unsigned char, 12> saved_{};
};
class LaterRecognitionFailure final : public ApiPatch {
public:
    LaterRecognitionFailure() : ApiPatch("MappingRecognizeText") {
        current_ = this;
        Install();
    }
    ~LaterRecognitionFailure() override { current_ = nullptr; }
    unsigned calls = 0;
    bool firstChanges = false;

private:
    static inline LaterRecognitionFailure* current_ = nullptr;
    void Install() {
        // mov rax, callback; jmp rax. Restore original export before forwarding.
        std::array<unsigned char, 12> stub{0x48, 0xb8};
        const auto callback = reinterpret_cast<uintptr_t>(&Recognize);
        std::memcpy(stub.data() + 2, &callback, sizeof(callback));
        stub[10] = 0xff;
        stub[11] = 0xe0;
        Replace(stub);
    }
    static HRESULT WINAPI Recognize(MAPPING_SERVICE_INFO* service, LPCWSTR text, DWORD length, DWORD index,
                                    MAPPING_OPTIONS* options, MAPPING_PROPERTY_BAG* bag) {
        auto* self = current_;
        self->Restore();
        ++self->calls;
        HRESULT result = E_FAIL;
        if (self->calls == 1) {
            result = reinterpret_cast<decltype(&MappingRecognizeText)>(self->address_)(service, text, length, index,
                                                                                       options, bag);
            if (SUCCEEDED(result) && bag->dwRangesCount && bag->prgResultRanges[0].pData) {
                const auto& range = bag->prgResultRanges[0];
                self->firstChanges =
                    std::wstring(text, length) !=
                    std::wstring(static_cast<const wchar_t*>(range.pData), range.dwDataSize / sizeof(wchar_t));
            }
        }
        self->Install();
        return result;
    }
};
class FailureFeedback final : public wxModalDialogHook {
public:
    FailureFeedback() { Register(); }
    int Enter(wxDialog* dialog) override {
        auto* message = dynamic_cast<wxMessageDialog*>(dialog);
        if (!message) throw TestEditor::Failure("ELS failure uses public warning dialog");
        ++count;
        text = message->GetMessage();
        return wxID_OK;
    }
    unsigned count = 0;
    wxString text;
};
} // namespace TestEls
