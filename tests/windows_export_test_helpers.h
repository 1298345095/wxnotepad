#pragma once
#include "editor_test_helpers.h"
#include <array>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <windows.h>

namespace TestWindows {
// Replace or restore instruction bytes only inside the owned fixture process.
inline void ReplaceExportBytes(void* address, const unsigned char* bytes, std::size_t byteCount) {
    DWORD previous = 0;
    if (!VirtualProtect(address, byteCount, PAGE_EXECUTE_READWRITE, &previous)) std::abort();
    std::memcpy(address, bytes, byteCount);
    FlushInstructionCache(GetCurrentProcess(), address, byteCount);
    DWORD discarded = 0;
    if (!VirtualProtect(address, byteCount, previous, &discarded)) std::abort();
}

// Fail only the real OS boundary inside the owned fixture process.
class UnavailableApi {
public:
    UnavailableApi(HMODULE module, const char* name, DWORD result)
        : address_(reinterpret_cast<void*>(GetProcAddress(module, name))) {
        if (!address_) throw TestEditor::Failure("system API failure fixture resolves the actual export");
        std::memcpy(saved_.data(), address_, saved_.size());
        const std::array<unsigned char, 6> stub{0xb8,
                                                static_cast<unsigned char>(result),
                                                static_cast<unsigned char>(result >> 8),
                                                static_cast<unsigned char>(result >> 16),
                                                static_cast<unsigned char>(result >> 24),
                                                0xc3};
        ReplaceExportBytes(address_, stub.data(), stub.size());
    }
    ~UnavailableApi() { ReplaceExportBytes(address_, saved_.data(), saved_.size()); }
    UnavailableApi(const UnavailableApi&) = delete;
    UnavailableApi& operator=(const UnavailableApi&) = delete;

private:
    void* address_;
    std::array<unsigned char, 6> saved_{};
};
} // namespace TestWindows
