#pragma once

#include <wx/wx.h>
#include <wx/ffile.h>
#include <chrono>
#include <cstdio>

namespace ClipboardPeerObservation {
inline long long MonotonicMicroseconds() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
struct KeyEvent {
    const char* phase = "none";
    int code = WXK_NONE;
    int modifiers = wxMOD_NONE;
    wxObject* target = nullptr;
    long long observed = 0;

    void Record(const char* eventPhase, const wxKeyEvent& event) {
        phase = eventPhase;
        code = event.GetKeyCode();
        modifiers = event.GetModifiers();
        target = event.GetEventObject();
        observed = MonotonicMicroseconds();
    }
};
inline const char* PendingKind(const wxString& pending) {
    if (pending.empty()) return "empty";
    if (pending == "gesture") return "gesture";
    if (pending == "peer") return "peer";
    if (pending == "peer-deferred") return "peer-deferred";
    if (pending == "editor") return "editor";
    return "other";
}
inline void Failure(const char* phase, wxWindow* intended, long peerPid, const KeyEvent& lastKey = {}) {
    const auto failedAt = MonotonicMicroseconds();
    wxString focusFile;
    const bool privateFocus = wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &focusFile);
    wxString pending;
    bool read = false;
    if (privateFocus) {
        wxFFile input(focusFile, "rb");
        read = input.IsOpened() && input.ReadAll(&pending);
    }
    auto* frame = wxDynamicCast(wxGetTopLevelParent(intended), wxTopLevelWindow);
    const auto snapshot = wxString::Format(
        "mono_us=%lld\tevent=clipboard.protocol-failure\townedPid=%lu\tpeerPid=%ld\tphase=%s"
        "\tfresh_pending_read=%d\tfresh_pending_empty=%d\tfresh_pending_kind=%s"
        "\tlast_key_phase=%s\tlast_key_code=%d\tlast_modifiers=%d\tlast_target=%p\tlast_key_mono_us=%lld"
        "\tcurrent_focus=%p\tintended_target=%p\tframeActive=%d\tintendedFocus=%d\n",
        failedAt, wxGetProcessId(), peerPid, phase, read, pending.empty(), PendingKind(pending), lastKey.phase,
        lastKey.code, lastKey.modifiers, static_cast<void*>(lastKey.target), lastKey.observed,
        static_cast<void*>(wxWindow::FindFocus()), static_cast<void*>(intended), frame && frame->IsActive(),
        intended->HasFocus());
    std::fputs("Native clipboard failure: ", stderr);
    std::fputs(snapshot.utf8_str().data(), stderr);
    std::fflush(stderr);
    if (!privateFocus) return;
    bool written = false;
    {
        wxFFile marker(focusFile + ".failure.tmp", "wb");
        written = marker.IsOpened() && marker.Write(snapshot);
    }
    if (!written || !wxRenameFile(focusFile + ".failure.tmp", focusFile + ".failure", true))
        std::fputs("Could not publish native clipboard failure snapshot\n", stderr);
}
} // namespace ClipboardPeerObservation
