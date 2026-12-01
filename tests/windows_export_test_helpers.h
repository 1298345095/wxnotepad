#pragma once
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
} // namespace TestWindows
