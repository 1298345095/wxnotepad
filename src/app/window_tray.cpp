#include "app/window_tray.h"
#include "app/editor_frame.h"
#include "app/tray_icon.h"
#include "editor/editor_control.h"
#include <wx/weakref.h>
#include <utility>

void WindowTray::BindEvents([[maybe_unused]] bool startInTray) {
#ifdef __WXGTK__
    if (startInTray) {
        firstPaintPending_ = true;
        frame_.Bind(wxEVT_PAINT, &WindowTray::OnStartupPaint, this);
    }
#endif
    frame_.Bind(wxEVT_ICONIZE, &WindowTray::OnIconize, this);
}

bool WindowTray::UseTrayOnMinimize() const {
    return !nativeFallback_ && frame_.Preferences().minimizeToTray;
}

void WindowTray::OnIconize(wxIconizeEvent& event) {
    if (event.IsIconized() && UseTrayOnMinimize())
        Minimize();
    else if (!event.IsIconized() && frame_.IsShown()) {
        icon_.reset();
        nativeFallback_ = false;
    }
    event.Skip();
}

#ifdef __WXGTK__
void WindowTray::OnStartupPaint(wxPaintEvent& event) {
    event.Skip();
    // Let GTK commit its initial map/configure before we hide or iconize.
    if (std::exchange(firstPaintPending_, false) && minimizePending_) CallAfter(&WindowTray::MinimizeAfterPaint);
}

void WindowTray::MinimizeAfterPaint() {
    if (std::exchange(minimizePending_, false)) Minimize();
}
#endif

void WindowTray::Iconize(bool iconize) {
    if (!iconize)
        Restore(false);
    else if (UseTrayOnMinimize())
        Minimize();
    else
        frame_.wxFrame::Iconize();
}

void WindowTray::Minimize() {
#ifdef __WXGTK__
    if (firstPaintPending_) {
        minimizePending_ = true;
        return;
    }
#endif
    if (icon_) return;
    const wxWeakRef<WindowTray> tray(this);
    const wxWeakRef<EditorFrame> frame(&frame_);
    icon_ = std::make_shared<ApplicationTrayIcon>(
        [tray] {
            if (tray) tray->CallAfter(&WindowTray::Restore, true);
        },
        [frame] {
            if (frame) frame->CallAfter(&EditorFrame::ExitApplication);
        });
    const std::weak_ptr<ApplicationTrayIcon> requested(icon_);
    icon_->Publish(frame_.GetTitle(), [tray, requested](bool published) {
        if (tray) tray->CallAfter(&WindowTray::CompletePublication, requested, published);
    });
}

void WindowTray::CompletePublication(std::weak_ptr<ApplicationTrayIcon> requested, bool published) {
    if (!icon_ || requested.lock() != icon_) return;
    if (published)
        frame_.Hide();
    else {
        icon_.reset();
        nativeFallback_ = true;
        frame_.wxFrame::Iconize();
    }
}

void WindowTray::Withdraw() {
#ifdef __WXGTK__
    minimizePending_ = false;
#endif
    icon_.reset();
    nativeFallback_ = false;
}

void WindowTray::Restore(bool activate) {
    const bool fromTray = static_cast<bool>(icon_);
    Withdraw();
    frame_.wxFrame::Iconize(false);
    if (fromTray) {
        frame_.Show();
        frame_.ApplyAlwaysOnTop();
    }
    if (activate) {
        frame_.Raise();
        frame_.Editor()->SetFocus();
    }
}

void WindowTray::RestoreIfPublished() {
    if (icon_) Restore(true);
}

void WindowTray::UpdateTitle(const wxString& title) {
    if (icon_) icon_->UpdateTitle(title);
}
