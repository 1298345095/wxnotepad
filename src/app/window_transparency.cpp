#include "app/editor_frame.h"
#include "settings/settings_store.h"
#include <wx/menu.h>
#include <wx/translation.h>
#include <wx/msgdlg.h>
#ifdef __WXMSW__
#include <windows.h>
#elif defined(__WXGTK__)
#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#include <X11/Xatom.h>
#endif

bool EditorFrame::SupportsWindowTransparency() const {
    if (transparencyFailed_) return false;
#ifdef __WXMSW__
    return true; // Native layered windows are available on the supported Windows baseline.
#elif defined(__WXGTK__)
    auto* widget = GTK_WIDGET(GetHandle());
    auto* display = gtk_widget_get_display(widget);
    // GTK widget opacity on Wayland does not provide whole-window opacity
    // (including native children and decorations). Do not report it as support.
    if (!GDK_IS_X11_DISPLAY(display)) return false;
    auto* xdisplay = GDK_DISPLAY_XDISPLAY(display);
    const auto selection =
        wxString::Format("_NET_WM_CM_S%d", gdk_x11_screen_get_screen_number(gtk_widget_get_screen(widget)));
    return XGetSelectionOwner(xdisplay, XInternAtom(xdisplay, selection.utf8_str(), False)) != 0;
#else
    return false;
#endif
}

void EditorFrame::ApplyWindowTransparency(bool active) {
    if (!SupportsWindowTransparency()) return;
    const auto& preferences = settings_ ? settings_->values : defaults_;
    const bool transparent = preferences.transparentMode == TransparentMode::AlwaysOn ||
                             (preferences.transparentMode == TransparentMode::Inactive && !active);
    constexpr int FullyOpaque = 255;
    constexpr int PercentageScale = 100;
    const auto alpha = static_cast<unsigned char>(preferences.opacityLevel * FullyOpaque / PercentageScale);
#ifdef __WXMSW__
    // Adapt Notepad4 89b8b36 Helpers.cpp SetWindowTransparentMode. Keep the
    // layered style even at 100%, and remove it when the mode is inactive.
    const auto window = static_cast<HWND>(GetHandle());
    const auto style = ::GetWindowLongPtrW(window, GWL_EXSTYLE);
    ::SetWindowLongPtrW(window, GWL_EXSTYLE, transparent ? style | WS_EX_LAYERED : style & ~WS_EX_LAYERED);
    if (transparent && !::SetLayeredWindowAttributes(window, 0, alpha, LWA_ALPHA)) transparencyFailed_ = true;
    ::RedrawWindow(window, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN);
#elif defined(__WXGTK__)
    auto* window = gtk_widget_get_window(GTK_WIDGET(GetHandle()));
    if (!window) return; // The first show applies the preference after realization.
    auto* display = GDK_WINDOW_XDISPLAY(window);
    const auto property = XInternAtom(display, "_NET_WM_WINDOW_OPACITY", False);
    if (transparent) {
        constexpr unsigned long AlphaByteToCardinal = 0x01010101UL;
        const unsigned long opacity = alpha * AlphaByteToCardinal;
        XChangeProperty(display, GDK_WINDOW_XID(window), property, XA_CARDINAL, 32, PropModeReplace,
                        reinterpret_cast<const unsigned char*>(&opacity), 1);
    } else {
        XDeleteProperty(display, GDK_WINDOW_XID(window), property);
    }
    XFlush(display);
#endif
}

void EditorFrame::ToggleWindowTransparency(TransparentMode mode) {
    if (!SupportsWindowTransparency()) return;
    auto& preferences = settings_ ? settings_->values : defaults_;
    preferences.transparentMode = preferences.transparentMode == mode ? TransparentMode::Off : mode;
    ApplyWindowTransparency(true);
    if (transparencyFailed_)
        wxMessageBox(_("Window transparency is unavailable on this desktop."), "wxnotepad", wxOK | wxICON_WARNING,
                     this);
}
