#pragma once

#include "editor_test_helpers.h"
#include <wx/wx.h>
#ifdef __WXMSW__
#include <imm.h>
#include <chrono>
#include <vector>

// Real IMM observation and physical input shared by the four Pinyin fixtures.
namespace NativeIme {
inline std::string Composition(HIMC context, DWORD field) {
    const LONG bytes = ImmGetCompositionStringW(context, field, nullptr, 0);
    if (bytes <= 0) return {};
    std::wstring text(static_cast<size_t>(bytes) / sizeof(wchar_t), L'\0');
    const LONG copied = ImmGetCompositionStringW(context, field, text.data(), static_cast<DWORD>(bytes));
    if (copied <= 0) return {};
    text.resize(static_cast<size_t>(copied) / sizeof(wchar_t));
    return wxString(text).utf8_string();
}

enum class LayoutMatch { First, Last };
inline HKL SimplifiedChineseLayout(LayoutMatch match) {
    const int count = GetKeyboardLayoutList(0, nullptr);
    std::vector<HKL> layouts(static_cast<size_t>(count));
    GetKeyboardLayoutList(count, layouts.data());
    HKL chinese = nullptr;
    for (const auto layout : layouts) {
        if (LOWORD(reinterpret_cast<uintptr_t>(layout)) == MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED)) {
            chinese = layout;
            if (match == LayoutMatch::First) break;
        }
    }
    return chinese;
}

inline HKL PreparePinyinLayout(int& result, LayoutMatch match, const char* optInMessage, const char* missingMessage) {
    if (!wxGetenv("WXNOTEPAD_TEST_PINYIN")) {
        std::puts(optInMessage);
        result = 77;
        return nullptr;
    }
    const auto chinese = SimplifiedChineseLayout(match);
    if (!chinese) {
        std::puts(missingMessage);
        result = 77;
        return nullptr;
    }
    return chinese;
}

inline void ObserveComposition(HWND window, UINT message, LPARAM lParam, std::string& preedit, std::string& committed,
                               int& ended) {
    if (message == WM_IME_COMPOSITION) {
        const auto context = ImmGetContext(window);
        const auto flags = static_cast<uintptr_t>(lParam);
        if (flags & GCS_COMPSTR) preedit = Composition(context, GCS_COMPSTR);
        if (flags & GCS_RESULTSTR) committed = Composition(context, GCS_RESULTSTR);
        ImmReleaseContext(window, context);
    }
    if (message == WM_IME_ENDCOMPOSITION) {
        preedit.clear();
        ++ended;
    }
}

inline void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
inline void Key(HWND frame, HWND window, WORD code, bool control) {
    Require(GetForegroundWindow() == frame && GetFocus() == window,
            "physical input remains confined to the owned focused editor");
    std::vector<INPUT> events;
    const auto add = [&events](WORD key, DWORD flags) {
        INPUT input{};
        input.type = INPUT_KEYBOARD;
        input.ki.wVk = key;
        input.ki.dwFlags = flags;
        events.push_back(input);
    };
    if (control) add(VK_CONTROL, 0);
    add(code, 0);
    add(code, KEYEVENTF_KEYUP);
    if (control) add(VK_CONTROL, KEYEVENTF_KEYUP);
    Require(SendInput(static_cast<UINT>(events.size()), events.data(), sizeof(INPUT)) == events.size(),
            "native keyboard input is delivered");
}

inline void Pinyin(HWND frame, HWND window, std::string& preedit, std::string& committed) {
    preedit.clear();
    committed.clear();
    constexpr WORD keys[] = {'N', 'I', 'H', 'A', 'O'};
    for (const WORD key : keys)
        Key(frame, window, key, false);
}
inline void ResetPrefix(EditorControl* editor, const std::string& prefix) {
    const auto end = static_cast<intptr_t>(prefix.size());
    TestEditor::ResetStream(editor, prefix.c_str(), end, end);
}
inline void AdvancePhase(int& phase, std::chrono::steady_clock::time_point& deadline) {
    ++phase;
    deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
}
inline void CancelComposition(HWND window) {
    if (const auto context = ImmGetContext(window)) {
        ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
        ImmReleaseContext(window, context);
    }
}
} // namespace NativeIme
#endif
