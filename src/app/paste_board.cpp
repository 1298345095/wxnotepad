#include "app/paste_board.h"
#include "app/editor_frame.h"
#include "editor/editor_control.h"
#include "editor/platform/clipboard.h"
#include <wx/statusbr.h>
#include <wx/translation.h>
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#elif defined(__WXGTK__)
#include <gtk/gtk.h>
#include <gdk/gdkwayland.h>
#endif

PasteBoard::PasteBoard(EditorFrame& frame) : frame_(frame), timer_(this) {
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Capture(); }, timer_.GetId());
#ifdef __WXMSW__
    active_ = ::AddClipboardFormatListener(static_cast<HWND>(frame_.GetHandle())) != FALSE;
    sequence_ = ::GetClipboardSequenceNumber();
#elif defined(__WXGTK__)
    wayland_ = GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default());
    if (!wayland_) {
        auto* clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
        ownerChanged_ = g_signal_connect(clipboard, "owner-change",
                                         G_CALLBACK(+[](GtkClipboard*, GdkEventOwnerChange*, gpointer context) {
                                             static_cast<PasteBoard*>(context)->Changed();
                                         }),
                                         this);
        active_ = ownerChanged_ != 0;
    }
#endif
    // The initial clipboard is deliberately not imported by /b.
    constexpr int CheckIntervalMilliseconds = 100;
    if (active_) timer_.Start(CheckIntervalMilliseconds);
}

PasteBoard::~PasteBoard() {
    timer_.Stop();
#ifdef __WXMSW__
    if (active_) ::RemoveClipboardFormatListener(static_cast<HWND>(frame_.GetHandle()));
#elif defined(__WXGTK__)
    if (ownerChanged_) g_signal_handler_disconnect(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), ownerChanged_);
#endif
}

wxString PasteBoard::Label() const {
    // TRANSLATORS: Persistent window-title annotation for original /b mode.
    if (active_) return _("Paste Board");
    // TRANSLATORS: Wayland does not expose a desktop-wide background clipboard stream.
    return wayland_ ? _("Paste Board unavailable on Wayland") : _("Paste Board unavailable");
}

wxString PasteBoard::Error() const {
    if (active_) return {};
    // TRANSLATORS: /b remains a normal editable window when continuous capture is unavailable.
    return wayland_ ? _("Continuous clipboard capture is unavailable on Wayland. Use Paste to insert clipboard text.")
                    : _("Could not watch clipboard changes. Use Paste to insert clipboard text.");
}

void PasteBoard::Changed() {
    if (!active_) return;
    // Our own Copy supersedes any external offer still settling.
    pending_ = !EditorClipboard::IsOwnedBy(frame_);
    if (pending_) changedAt_ = std::chrono::steady_clock::now();
}

void PasteBoard::Capture() {
    // Notepad4.cpp::PasteBoardTimer at 89b8b36; see licenses/Notepad4.txt.
    constexpr auto SettleInterval = std::chrono::milliseconds(200);
    if (!pending_ || capturing_ || frame_.IsBeingDeleted() || wxTheApp->IsScheduledForDestruction(&frame_) ||
        std::chrono::steady_clock::now() - changedAt_ <= SettleInterval)
        return;
    pending_ = false;
    // The timer can run before the ownership notification is dispatched.
    if (EditorClipboard::IsOwnedBy(frame_)) return;
#ifdef __WXMSW__
    const auto sequence = ::GetClipboardSequenceNumber();
    if (sequence == sequence_) return;
#endif
    capturing_ = true;
    const auto result = frame_.Editor()->CapturePasteBoardClipboard();
    capturing_ = false;
    if (result == StartupClipboardResult::Deferred) {
        // Leave the offer unconsumed. A newer publication can still replace
        // it while the user finishes composing text.
        pending_ = true;
        return;
    }
#ifdef __WXMSW__
    sequence_ = sequence;
#endif
    if (result == StartupClipboardResult::EditFailed)
        // TRANSLATORS: Appending clipboard text failed, possibly after inserting part of it.
        frame_.SetStatusText(_("Could not finish inserting clipboard text."));
    else if (result == StartupClipboardResult::Failed)
        // TRANSLATORS: A continuous Paste Board native read failed; no edit was made.
        frame_.SetStatusText(_("Could not read clipboard text. The document was not changed."));
}
