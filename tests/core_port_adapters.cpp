#include "editor/platform/conversion_port.h"
#include "editor/platform/parallel_port.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <print>
#include <stdexcept>
#include <string_view>

namespace {
using Clock = std::chrono::steady_clock;
Clock::time_point clockNow;
constexpr wchar_t Guard = L'\u263a';
constexpr unsigned Utf8CodePage = 65001;
constexpr unsigned GbkCodePage = 936;
constexpr unsigned Latin1CodePage = 28591;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void Conversion(unsigned codePage, std::string_view bytes, std::wstring_view expected) {
    const int length = static_cast<int>(bytes.size());
    const int units = static_cast<int>(expected.size());
    Require(MultiByteToWideChar(codePage, 0, bytes.data(), length, nullptr, 0) == units,
            "explicit-length preflight reports the required wide-character count");
    std::array<wchar_t, 8> output;
    output.fill(Guard);
    Require(MultiByteToWideChar(codePage, 0, bytes.data(), length, output.data(), units) == units,
            "the exact preflight capacity accepts the complete input");
    Require(std::wstring_view(output.data(), expected.size()) == expected && output[expected.size()] == Guard,
            "conversion preserves expected Unicode scalars and embedded NULs without appending a terminator");
    output.fill(Guard);
    Require(MultiByteToWideChar(codePage, 0, bytes.data(), length, output.data(), units - 1) == 0,
            "a short output buffer reports conversion failure");
    Require(output[expected.size() - 1] == Guard, "a short output buffer does not overwrite adjacent storage");
}

void InvalidConversion(unsigned codePage, std::string_view bytes) {
    const int length = static_cast<int>(bytes.size());
    Require(MultiByteToWideChar(codePage, 0, bytes.data(), length, nullptr, 0) == 0,
            "preflight rejects an incomplete or malformed multibyte character");
    std::array<wchar_t, 2> output = {Guard, Guard};
    Require(MultiByteToWideChar(codePage, 0, bytes.data(), length, output.data(), 1) == 0,
            "malformed input reports failure to the core's replacement-character path");
    Require(output.back() == Guard, "malformed input does not overwrite adjacent storage");
}

void ProcessorCount() {
    SYSTEM_INFO info{};
    GetNativeSystemInfo(&info);
    const unsigned active = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    Require(info.dwNumberOfProcessors > 0 && active == info.dwNumberOfProcessors,
            "both native CPU-count interfaces supply the same nonzero layout worker count");
    const unsigned available = std::thread::hardware_concurrency();
    if (available != 0) Require(active == available, "the core can use every hardware worker reported by the platform");
}

void RelativeDeadline() {
    using namespace std::chrono_literals;
    constexpr LARGE_INTEGER RelativeOneSecond100ns{-10'000'000};
    constexpr LARGE_INTEGER RelativeTwoSeconds100ns{-20'000'000};
    clockNow = Clock::time_point(42s);
    Require(Clock::now() == clockNow, "the test controls the monotonic clock boundary");
    const std::unique_ptr<void, decltype(&CloseHandle)> timer(CreateWaitableTimer(nullptr, true, nullptr), CloseHandle);
    Require(static_cast<bool>(timer), "the core can create its unnamed idle-layout timer");
    SetWaitableTimer(timer.get(), &RelativeOneSecond100ns, 0, nullptr, nullptr, false);
    clockNow = Clock::time_point(43s - 100ns);
    Require(!Scintilla::Internal::WaitableTimerExpired(timer.get()),
            "a negative native 100ns interval remains pending just before its relative deadline");
    clockNow = Clock::time_point(43s);
    Require(Scintilla::Internal::WaitableTimerExpired(timer.get()), "the timer expires exactly at its deadline");
    clockNow = Clock::time_point(44s);
    Require(Scintilla::Internal::WaitableTimerExpired(timer.get()), "expiry stays visible to later idle polls");
    SetWaitableTimer(timer.get(), &RelativeTwoSeconds100ns, 0, nullptr, nullptr, false);
    clockNow = Clock::time_point(45s);
    Require(!Scintilla::Internal::WaitableTimerExpired(timer.get()), "rearming clears the previous expired state");
    clockNow = Clock::time_point(46s);
    Require(Scintilla::Internal::WaitableTimerExpired(timer.get()), "rearming uses the new relative interval");
}

void LayoutAllocation() {
    auto positions = Scintilla::Internal::HeapPointerFreer::make_unique<int[]>(3);
    Require(positions && positions[0] == 0 && positions[1] == 0 && positions[2] == 0,
            "layout scratch arrays begin zero-initialized");
    positions[0] = 7;
    positions[2] = 19;
    Require(positions[0] == 7 && positions[1] == 0 && positions[2] == 19,
            "layout scratch arrays retain independent writable positions until owned cleanup");
}
} // namespace

// Wrap libstdc++'s steady_clock boundary, as used by Linux GCC and Clang builds.
// Advancing a fixed clock exercises expiry without sleeps or private timer state.
Clock::time_point WrapSteadyClockNow() asm("__wrap__ZNSt6chrono3_V212steady_clock3nowEv");
Clock::time_point WrapSteadyClockNow() {
    return clockNow;
}

int main() try {
    Conversion(Utf8CodePage, "A\xe4\xb8\xad\xf0\x9f\x99\x82", L"A\u4e2d\U0001f642");
    Conversion(Utf8CodePage, std::string_view("A\0\xc3\xa9", 4), std::wstring_view(L"A\0\u00e9", 3));
    Conversion(GbkCodePage, "\xd6\xd0\xce\xc4", L"\u4e2d\u6587");
    Conversion(Latin1CodePage, "A\x80\xe9\xff", L"A\u0080\u00e9\u00ff");
    InvalidConversion(Utf8CodePage, "\xe4\xb8");
    InvalidConversion(Utf8CodePage, "\xc0\xaf");
    InvalidConversion(GbkCodePage, "\xd6");
    ProcessorCount();
    RelativeDeadline();
    LayoutAllocation();
    std::puts("PASS: core conversion, worker-count, relative-deadline and layout-allocation adapters");
    return 0;
} catch (const std::exception& error) {
    std::println(stderr, "FAIL: {}", error.what());
    return 1;
}
