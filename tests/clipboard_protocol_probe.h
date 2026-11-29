#pragma once

#include <wx/wx.h>
#include <wx/ffile.h>
#include <chrono>
#include <cstdio>
#include <print>

namespace ClipboardProtocolProbe {
inline bool Enabled() {
    static const bool enabled = [] {
        wxString value;
        return wxGetEnv("WXNOTEPAD_CLIPBOARD_PROTOCOL_PROBE", &value) && value == "1";
    }();
    return enabled;
}
inline long long Now() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
inline void Record(const char* event, const wxString& detail = {}) {
    if (!Enabled()) return;
    std::println(stderr, "CLIPBOARD_PROTOCOL_PROBE mono_us={} pid={} event={} detail={}", Now(), wxGetProcessId(),
                 event, detail.utf8_string());
    std::fflush(stderr);
}
inline void Failure(const wxString& detail) {
    if (!Enabled()) return;
    Record("failure", detail);
    wxString focus;
    if (!wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &focus)) return;
    const auto snapshot = wxString::Format("mono_us=%lld\tevent=clipboard.protocol-failure\townedPid=%lu\t%s\n", Now(),
                                           wxGetProcessId(), detail);
    bool written = false;
    {
        wxFFile output(focus + ".failure.tmp", "wb");
        written = output.IsOpened() && output.Write(snapshot);
    }
    if (written) wxRenameFile(focus + ".failure.tmp", focus + ".failure", true);
}
} // namespace ClipboardProtocolProbe
