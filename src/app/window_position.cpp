#include "app/editor_frame.h"
#include "app/new_window.h"
#include "app/status_fields.h"
#include "editor/editor_control.h"
#include "settings/settings_store.h"
#include <wx/display.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/translation.h>
#include <algorithm>
#include <utility>
#include <limits>
#include <cstdint>
#ifdef __WXMSW__
#include <windows.h>
#elif defined(__WXGTK__)
#include <X11/Xatom.h>
#include <gdk/gdkx.h>
#include <gtk/gtk.h>
#endif

namespace {
// Notepad4 89b8b36, InitInstance and SnapToDefaultPos; licenses/Notepad4.txt.
// Original coordinates and inset are pixels, independent of the editor's DPI.
constexpr int DefaultInset = 16;
enum PlacementFlags : unsigned {
    SystemDefault = 1,
    DefaultLeft = 2,
    DefaultRight = 3,
    AlignLeft = 4,
    AlignRight = 8,
    AlignTop = 16,
    AlignBottom = 32,
    FullArea = 64,
    Margin = 128,
};
std::optional<unsigned> ParseAdvancedPosition(const wxString& argument) {
    if (argument.empty()) return std::nullopt;
    const auto name = argument.Lower();
    if (name == "0" || name == "o") return SystemDefault;
    if (name == "d" || name == "s") return DefaultRight;
    if (name == "dl" || name == "sl") return DefaultLeft;
    unsigned flags = 0;
    for (const auto letter : argument.Lower()) {
        switch (letter.GetValue()) {
        case 'f':
            flags = (flags & ~(AlignLeft | AlignRight | AlignTop | AlignBottom)) | FullArea;
            break;
        case 'l':
            flags = (flags & ~(AlignRight | FullArea)) | AlignLeft;
            break;
        case 'r':
            flags = (flags & ~(AlignLeft | FullArea)) | AlignRight;
            break;
        case 't':
            flags = (flags & ~(AlignBottom | FullArea)) | AlignTop;
            break;
        case 'b':
            flags = (flags & ~(AlignTop | FullArea)) | AlignBottom;
            break;
        case 'm':
            if (!flags) flags = FullArea;
            flags |= Margin;
            break;
        default:
            return std::nullopt;
        }
    }
    return flags;
}
wxRect DefaultRectangle(const wxRect& work) {
    const int height = std::max(1, work.height - 2 * DefaultInset);
    const int width = std::max(1, std::min(work.width - 2 * DefaultInset, height));
    return {work.GetRight() + 1 - width - DefaultInset, work.y + DefaultInset, width, height};
}
wxRect FitRectangle(wxRect normal, const wxRect& work, wxPoint offset) {
    normal.width = std::min(normal.width, work.width);
    normal.height = std::min(normal.height, work.height);
    // Even a valid workspace coordinate can overflow when adding the taskbar offset.
    const auto fit = [](int value, int delta, int origin, int slack) {
        return static_cast<int>(std::clamp<int64_t>(int64_t{value} + delta, origin, int64_t{origin} + slack));
    };
    normal.x = fit(normal.x, offset.x, work.x, work.width - normal.width);
    normal.y = fit(normal.y, offset.y, work.y, work.height - normal.height);
    return normal;
}
wxDisplay PositionDisplay(const wxPoint& point) {
    int display = wxDisplay::GetFromPoint(point);
#ifdef __WXMSW__
    const POINT nativePoint{point.x, point.y};
    MONITORINFO monitor{sizeof(MONITORINFO)};
    if (::GetMonitorInfoW(::MonitorFromPoint(nativePoint, MONITOR_DEFAULTTONEAREST), &monitor))
        display = wxDisplay::GetFromPoint(wxPoint(monitor.rcMonitor.left, monitor.rcMonitor.top));
#else
    if (display == wxNOT_FOUND) {
        double shortestDistance = std::numeric_limits<double>::max();
        for (unsigned index = 0; index < wxDisplay::GetCount(); ++index) {
            const auto bounds = wxDisplay(index).GetGeometry();
            const double dx = static_cast<double>(point.x) - std::clamp(point.x, bounds.x, bounds.GetRight());
            const double dy = static_cast<double>(point.y) - std::clamp(point.y, bounds.y, bounds.GetBottom());
            const double distance = dx * dx + dy * dy;
            if (distance < shortestDistance) {
                shortestDistance = distance;
                display = static_cast<int>(index);
            }
        }
    }
#endif
    return wxDisplay(display == wxNOT_FOUND ? 0 : static_cast<unsigned>(display));
}
wxDisplay RectangleDisplay(const wxRect& rectangle) {
#ifdef __WXMSW__
    const RECT rect{rectangle.x, rectangle.y, rectangle.x + rectangle.width, rectangle.y + rectangle.height};
    MONITORINFO monitor{sizeof(MONITORINFO)};
    if (::GetMonitorInfoW(::MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST), &monitor))
        return PositionDisplay(wxPoint(monitor.rcMonitor.left, monitor.rcMonitor.top));
#else
    int greatestArea = 0;
    unsigned selected = 0;
    for (unsigned index = 0; index < wxDisplay::GetCount(); ++index) {
        const auto overlap = wxDisplay(index).GetGeometry().Intersect(rectangle);
        const int area = overlap.width * overlap.height;
        if (area > greatestArea) {
            greatestArea = area;
            selected = index;
        }
    }
    if (greatestArea > 0) return wxDisplay(selected);
#endif
    return PositionDisplay(rectangle.GetPosition());
}
void PositionError(wxWindow* window, const SettingsStore* settings) {
    if (!settings) return;
    wxMessageBox(wxString::Format(_("Could not write %s"), settings->Path()), _("Could not save settings"),
                 wxOK | wxICON_ERROR, window);
}
#ifdef __WXGTK__
wxSize X11DecorationSize(GdkWindow* window, wxSize fallback) {
    auto* display = gdk_window_get_display(window);
    Atom type = None;
    int format = 0;
    unsigned long count = 0, remaining = 0;
    unsigned char* data = nullptr;
    const int status = XGetWindowProperty(GDK_DISPLAY_XDISPLAY(display), GDK_WINDOW_XID(window),
                                          gdk_x11_get_xatom_by_name_for_display(display, "_NET_FRAME_EXTENTS"), 0, 4,
                                          False, XA_CARDINAL, &type, &format, &count, &remaining, &data);
    if (status == Success && type == XA_CARDINAL && format == 32 && count == 4 && remaining == 0 && data) {
        const auto* extents = reinterpret_cast<const unsigned long*>(data);
        const auto scale = static_cast<unsigned>(gdk_window_get_scale_factor(window));
        // Match wxGTK's per-edge conversion from X11 pixels to GTK logical units.
        const uint64_t width = static_cast<uint64_t>(extents[0] / scale) + extents[1] / scale;
        const uint64_t height = static_cast<uint64_t>(extents[2] / scale) + extents[3] / scale;
        if (width <= std::numeric_limits<int>::max() && height <= std::numeric_limits<int>::max())
            fallback = wxSize(static_cast<int>(width), static_cast<int>(height));
    }
    if (data) XFree(data);
    return fallback;
}
#endif
} // namespace

bool HasGlobalWindowCoordinates() {
#ifdef __WXGTK__
    return GDK_IS_X11_DISPLAY(gdk_display_get_default());
#else
    return true;
#endif
}

#ifdef __WXGTK__
void EditorFrame::InitializeInitialWindowPosition() {
    if (!HasGlobalWindowCoordinates()) return;
    initialWindowPositionHandler_ = g_signal_connect(
        GTK_WIDGET(GetHandle()), "event-after", G_CALLBACK(+[](GtkWidget* widget, GdkEvent* event, gpointer data) {
            if (event->any.window == gtk_widget_get_window(widget) &&
                (event->type == GDK_MAP || event->type == GDK_CONFIGURE || event->type == GDK_WINDOW_STATE))
                static_cast<EditorFrame*>(data)->ApplyInitialWindowRectangle(event->type == GDK_CONFIGURE);
        }),
        this);
}

void EditorFrame::FinishInitialWindowPosition() {
    if (initialWindowPositionHandler_) {
        g_signal_handler_disconnect(GTK_WIDGET(GetHandle()), initialWindowPositionHandler_);
        initialWindowPositionHandler_ = 0;
    }
    initialWindowRectangle_.reset();
}

void EditorFrame::DoSetSize(int x, int y, int width, int height, int sizeFlags) {
    // wxFrame::Create can dispatch here before the editor and the later GTK
    // placement fields have been initialized by the two-phase constructor.
    if (creatingNativeFrame_ || !initialWindowPositionHandler_) {
        wxFrame::DoSetSize(x, y, width, height, sizeFlags);
        return;
    }
    const bool ordinary = !FullScreenActive();
    const bool initial = ordinary && (!initialWindowRectangle_ || !initialWindowRectangle_->requested);
    // Show can precede Map. Keep the latest ordinary sizing intent until the
    // first native request; fullscreen's own bounds retain its normal history.
    // A later explicit sizing operation supersedes the startup operation. Its
    // GTK acknowledgement must never reapply an older initial rectangle.
    if (ordinary && !initial && initialWindowRectangle_) FinishInitialWindowPosition();
    auto target = initialWindowRectangle_ ? initialWindowRectangle_->rectangle : GetRect();
    wxFrame::DoSetSize(x, y, width, height, sizeFlags);
    if (!initial || (!initialWindowRectangle_ && !(sizeFlags & wxSIZE_ALLOW_MINUS_ONE) && x == wxDefaultCoord &&
                     y == wxDefaultCoord))
        return;
    if ((sizeFlags & wxSIZE_ALLOW_MINUS_ONE) || x != wxDefaultCoord) target.x = x;
    if ((sizeFlags & wxSIZE_ALLOW_MINUS_ONE) || y != wxDefaultCoord) target.y = y;
    target.SetSize(GetSize());
    initialWindowRectangle_ = InitialWindowRectangle{target, sizeFlags};
    CaptureNormalWindowPosition();
}

void EditorFrame::ApplyInitialWindowRectangle(bool configured) {
    auto* widget = GTK_WIDGET(GetHandle());
    if (!gtk_widget_get_mapped(widget)) return;
    if (!initialWindowRectangle_) {
        FinishInitialWindowPosition();
        return;
    }
    auto* window = gtk_widget_get_window(widget);
    // GTK marks its widget mapped before the WM has made this X window viewable.
    XWindowAttributes attributes{};
    if (!XGetWindowAttributes(GDK_WINDOW_XDISPLAY(window), GDK_WINDOW_XID(window), &attributes) ||
        attributes.map_state != IsViewable)
        return;
    if (IsMaximized()) {
        FinishInitialWindowPosition();
        return;
    }
    if (pendingMaximize_ || FullScreenActive() || IsIconized()) return;
    GdkRectangle outer{};
    gdk_window_get_frame_extents(window, &outer);
    const auto target = initialWindowRectangle_->rectangle;
    const wxRect actual(outer.x, outer.y, outer.width, outer.height);
    // A WM may constrain the requested rectangle. Its real Configure is also
    // acknowledgement: subsequent native user moves must resume normal capture.
    if (GetRect() == actual && (actual == target || (configured && initialWindowRectangle_->requested))) {
        FinishInitialWindowPosition();
        CaptureNormalWindowPosition();
        return;
    }
    if (initialWindowRectangle_->requested) return;
    initialWindowRectangle_->requested = true;
    // The WM can resize between the outer and client geometry queries. Read its
    // decoration record directly instead of treating that size change as borders.
    const auto decoration =
        X11DecorationSize(window, wxSize(m_decorSize.left + m_decorSize.right, m_decorSize.top + m_decorSize.bottom));
    wxFrame::DoSetSize(target.x, target.y, target.width, target.height,
                       initialWindowRectangle_->sizeFlags | wxSIZE_ALLOW_MINUS_ONE);
    // wxGTK skips native geometry requests when its cache already matches.
    // Issue this one post-map request using the actual native decoration size.
    gtk_window_move(GTK_WINDOW(widget), target.x, target.y);
    gtk_window_resize(GTK_WINDOW(widget), std::max(1, target.width - decoration.x),
                      std::max(1, target.height - decoration.y));
}
#endif

bool EditorFrame::InitialWindowPositionPending() const {
#ifdef __WXGTK__
    return initialWindowRectangle_.has_value();
#else
    return false;
#endif
}

void SetInitialWindowRectangle(EditorFrame& window, const wxRect& rectangle, int sizeFlags) {
#ifdef __WXMSW__
    const auto previousDpi = window.GetDPI();
#endif
    window.SetSize(rectangle, sizeFlags);
#ifdef __WXMSW__
    // wxNonOwnedWindow::HandleDPIChange applies Windows' scaled suggested
    // rectangle during a cross-monitor move. Explicit position arguments and
    // saved outer rectangles are physical pixels, so restore their size after
    // that synchronous DPI transition. Ordinary user moves keep wx's scaling.
    if (window.GetDPI() != previousDpi) window.SetSize(rectangle, sizeFlags);
#endif
}

bool ApplyPublicWindowPosition(EditorFrame& window, const wxString& argument) {
    const auto position = ParseWindowPosition(argument);
    return position && ApplyWindowPosition(window, *position);
}

bool IsAdvancedWindowPosition(const wxString& argument) {
    return ParseAdvancedPosition(argument).has_value();
}

bool IsSystemDefaultWindowPosition(const wxString& argument) {
    return ParseAdvancedPosition(argument) == SystemDefault;
}

bool ApplyAdvancedWindowPosition(EditorFrame& window, const wxString& argument) {
    const auto parsed = ParseAdvancedPosition(argument);
    if (!parsed) return false;
    if (*parsed == SystemDefault) return true;
    unsigned primary = 0;
    for (unsigned index = 0; index < wxDisplay::GetCount(); ++index) {
        if (wxDisplay(index).IsPrimary()) {
            primary = index;
            break;
        }
    }
    const auto work = wxDisplay(primary).GetClientArea();
    const auto flags = *parsed;
    const bool horizontal = flags & (AlignLeft | AlignRight);
    const bool vertical = flags & (AlignTop | AlignBottom);
    wxRect target{flags & AlignRight ? work.width / 2 : work.x, flags & AlignBottom ? work.height / 2 : work.y,
                  horizontal ? work.width / 2 : work.width, vertical ? work.height / 2 : work.height};
    if (flags & FullArea) target = work;
    if (flags & Margin) {
        constexpr int OuterMarginPixels = 8;
        constexpr int InnerMarginPixels = 4;
        target.Offset(flags & AlignRight ? InnerMarginPixels : OuterMarginPixels,
                      flags & AlignBottom ? InnerMarginPixels : OuterMarginPixels);
        target.width -= horizontal ? OuterMarginPixels + InnerMarginPixels : 2 * OuterMarginPixels;
        target.height -= vertical ? OuterMarginPixels + InnerMarginPixels : 2 * OuterMarginPixels;
    }
    if (flags == DefaultLeft || flags == DefaultRight) {
        target = DefaultRectangle(work);
        if (flags == DefaultLeft) target.x = work.x + DefaultInset;
    }
    if (HasGlobalWindowCoordinates())
        SetInitialWindowRectangle(window, target, wxSIZE_ALLOW_MINUS_ONE);
    else {
        window.SetSize(target.GetSize());
        // TRANSLATORS: Advanced startup placement on Wayland requests size only; the compositor owns global position.
        window.SetStatusText(_("Wayland manages window position and alignment; only the size was requested."),
                             StatusField::Feedback);
    }
    window.SendSizeEvent();
    window.RememberInitialWindowPosition(false);
    window.Maximize(false);
    return true;
}

bool ApplyWindowPosition(EditorFrame& window, const WindowPosition& position) {
    const auto& rectangle = position.normal;
    if (rectangle.width <= 0 || rectangle.height <= 0 ||
        static_cast<int64_t>(rectangle.x) + rectangle.width > std::numeric_limits<int>::max() ||
        static_cast<int64_t>(rectangle.y) + rectangle.height > std::numeric_limits<int>::max())
        return false;
    if (!HasGlobalWindowCoordinates()) {
        window.SetSize(position.normal.GetSize());
        // Before first map GTK can defer size notifications until after the
        // compositor maximizes. Capture the requested normal size first.
        window.SendSizeEvent();
        window.RememberInitialWindowPosition(position.maximized);
        window.Maximize(position.maximized);
        return true;
    }
    const auto display = RectangleDisplay(rectangle);
    const auto work = display.GetClientArea();
    wxPoint offset;
#ifdef __WXMSW__
    // WINDOWPLACEMENT exports workspace coordinates. CreateWindow/SetSize take
    // screen coordinates: add the monitor's taskbar work-area offset exactly once.
    offset = work.GetPosition() - display.GetGeometry().GetPosition();
#endif
    SetInitialWindowRectangle(window, FitRectangle(rectangle, work, offset), wxSIZE_ALLOW_MINUS_ONE);
    window.SendSizeEvent();
    window.RememberInitialWindowPosition(position.maximized);
    window.Maximize(position.maximized);
    return true;
}

void EditorFrame::RememberInitialWindowPosition(bool maximized) {
#ifdef __WXGTK__
    normalWindowPosition_.normal = initialWindowRectangle_ ? initialWindowRectangle_->rectangle : GetRect();
#else
    normalWindowPosition_.normal = GetRect();
#endif
    normalWindowPosition_.maximized = maximized;
    pendingMaximize_ = maximized;
}

WindowPosition EditorFrame::CaptureNormalWindowPosition(PositionCapture capture) {
#ifdef __WXGTK__
    if (initialWindowRectangle_) {
        normalWindowPosition_.normal = initialWindowRectangle_->rectangle;
        normalWindowPosition_.coordinates = true;
        normalWindowPosition_.screen = RectangleDisplay(normalWindowPosition_.normal).GetGeometry().GetSize();
        return normalWindowPosition_;
    }
    if (FullScreenActive() || IsIconized()) return normalWindowPosition_;
    auto* native = gtk_widget_get_window(GTK_WIDGET(GetHandle()));
    if (native && (gdk_window_get_state(native) & GDK_WINDOW_STATE_FULLSCREEN)) return normalWindowPosition_;
#endif
    if (pendingMaximize_) {
        if (!IsMaximized()) return normalWindowPosition_;
        pendingMaximize_ = false;
    }
#ifndef __WXGTK__
    if (FullScreenActive() || IsIconized()) return normalWindowPosition_;
#endif
    auto position = normalWindowPosition_;
    position.coordinates = HasGlobalWindowCoordinates();
    position.screen = wxDisplay(this).GetGeometry().GetSize();
    auto normal = position.normal;
#ifdef __WXMSW__
    WINDOWPLACEMENT placement{sizeof(WINDOWPLACEMENT)};
    const auto window = static_cast<HWND>(GetHandle());
    if (!::GetWindowPlacement(window, &placement)) return normalWindowPosition_;
    const auto& rect = placement.rcNormalPosition;
    normal = wxRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
    position.maximized = ::IsZoomed(window) || (placement.flags & WPF_RESTORETOMAXIMIZED);
#else
    position.maximized = IsMaximized();
    if (!IsMaximized()) {
        normal = GetRect();
#ifdef __WXGTK__
        if (capture == PositionCapture::Native && native && HasGlobalWindowCoordinates()) {
            // The WM can apply a resize before GTK delivers its allocation.
            // Persist the real outer rectangle, not wx's previous cached size.
            GdkRectangle rectangle{};
            gdk_window_get_frame_extents(native, &rectangle);
            normal = wxRect(rectangle.x, rectangle.y, rectangle.width, rectangle.height);
        }
#endif
    }
#endif
    if (normal.width > 0 && normal.height > 0) position.normal = normal;
    // Native export must not overwrite a newer, still-pending wx size request
    // used when relaunching a child window.
    if (capture == PositionCapture::Requested) normalWindowPosition_ = position;
    return position;
}

void EditorFrame::RestoreWindowPosition() {
    normalWindowPosition_.normal = GetRect();
    normalWindowPosition_.coordinates = HasGlobalWindowCoordinates();
    auto display = PositionDisplay(settings_ ? settings_->LastWindowPosition() : wxPoint{});
    normalWindowPosition_.screen = display.GetGeometry().GetSize();
    if (!settings_) return;
    const auto saved = settings_->LoadWindowPosition(normalWindowPosition_.screen, normalWindowPosition_.coordinates);
    if (saved && ApplyWindowPosition(*this, *saved)) {
        // Applying the placement caches the fitted normal rectangle before
        // maximize. Keep it when the saved monitor no longer fits this desktop.
        normalWindowPosition_.coordinates = saved->coordinates;
        normalWindowPosition_.screen = saved->screen;
    } else if (normalWindowPosition_.coordinates) {
        // Original InitInstance uses SPI_GETWORKAREA for an absent resolution
        // record, even if the generic monitor hint points to another screen.
        unsigned primary = 0;
        for (unsigned index = 0; index < wxDisplay::GetCount(); ++index) {
            if (wxDisplay(index).IsPrimary()) {
                primary = index;
                break;
            }
        }
        SetSize(DefaultRectangle(wxDisplay(primary).GetClientArea()));
        CaptureNormalWindowPosition();
    }
}

void EditorFrame::DefaultWindowPosition() {
    if (!HasGlobalWindowCoordinates()) {
        // TRANSLATORS: Wayland limitation: no compositor global-position protocol is available.
        SetStatusText(_("Window coordinates and default positioning are unavailable on Wayland."));
        return;
    }
    const bool restoring = FullScreenActive() || IsMaximized() || IsIconized();
    const auto work = wxDisplay(this).GetClientArea();
    auto target = DefaultRectangle(work);
    if (target == GetRect()) target.x = work.x + DefaultInset;
    if (restoring) pendingDefaultPosition_ = target;
    if (FullScreenActive()) SetFullScreen(false);
#ifdef __WXGTK__
    // This explicit ordinary placement supersedes fullscreen's maximize restore.
    pendingMaximize_ = false;
#endif
    if (IsIconized()) Iconize(false);
    Maximize(false);
    if (restoring) {
        ApplyPendingWindowPosition();
        return;
    }
    SetSize(target, wxSIZE_ALLOW_MINUS_ONE);
    CaptureNormalWindowPosition();
}

void EditorFrame::ApplyPendingWindowPosition() {
    if (!pendingDefaultPosition_ || IsMaximized() || IsIconized() || FullScreenActive()) return;
#ifdef __WXGTK__
    auto* window = gtk_widget_get_window(GTK_WIDGET(GetHandle()));
    if (window && (gdk_window_get_state(window) &
                   (GDK_WINDOW_STATE_MAXIMIZED | GDK_WINDOW_STATE_FULLSCREEN | GDK_WINDOW_STATE_ICONIFIED)))
        return;
#endif
    const auto target = pendingDefaultPosition_.value();
    pendingDefaultPosition_.reset();
    CallAfter([this, target] {
        SetSize(target, wxSIZE_ALLOW_MINUS_ONE);
        CaptureNormalWindowPosition();
    });
}

void EditorFrame::CopyWindowPosition() {
    if (!HasGlobalWindowCoordinates()) {
        SetStatusText(_("Window coordinates and default positioning are unavailable on Wayland."));
        return;
    }
    const auto position = CaptureNormalWindowPosition(PositionCapture::Native);
    const auto& rect = position.normal;
#ifdef __WXMSW__
    constexpr auto prefix = "/pos";
#else
    constexpr auto prefix = "-pos";
#endif
    const auto bytes =
        wxString::Format("%s %d,%d,%d,%d,%d", prefix, rect.x, rect.y, rect.width, rect.height, position.maximized)
            .utf8_string();
    editor_->Send(Scintilla::Message::CopyText, bytes.size(), reinterpret_cast<intptr_t>(bytes.c_str()));
}

void EditorFrame::AppendWindowPositionCommands(wxMenu* menu) {
    const int sticky = wxWindow::NewControlId();
    // TRANSLATORS: Original IDM_VIEW_STICKY_WINDOW_POSITION under Settings > Window Options.
    menu->AppendCheckItem(sticky, _("&Sticky Window Position"));
    Bind(
        wxEVT_MENU,
        [this](wxCommandEvent&) {
            auto& values = Preferences();
            if (settings_) {
                if ((!values.stickyWindowPosition && !SaveSettings(true)) ||
                    !settings_->SaveStickyWindowPosition(!values.stickyWindowPosition))
                    PositionError(this, settings_);
            } else
                values.stickyWindowPosition = !values.stickyWindowPosition;
            UpdateWindowUI(wxUPDATE_UI_RECURSE);
        },
        sticky);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& event) { event.Check(Preferences().stickyWindowPosition); }, sticky);
    const int clear = wxWindow::NewControlId();
    // TRANSLATORS: Original IDM_VIEW_CLEARWINPOS under Settings > Window Options.
    menu->Append(clear, _("Clear Position &History"));
    Bind(
        wxEVT_MENU,
        [this](wxCommandEvent&) {
            if (settings_ && !settings_->values.stickyWindowPosition && !settings_->ClearWindowPositionHistory())
                PositionError(this, settings_);
        },
        clear);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& event) { event.Enable(!Preferences().stickyWindowPosition); }, clear);
}

void EditorFrame::AppendCopyWindowPosition(wxMenu* menu) {
    const int copy = wxWindow::NewControlId();
    menu->AppendSeparator();
    // TRANSLATORS: Original CMD_COPYWINPOS, Edit > Copy to Clipboard.
    menu->Append(copy, _("&Window Position\tCtrl+Shift+K"));
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { CopyWindowPosition(); }, copy);
    Bind(wxEVT_UPDATE_UI, [](wxUpdateUIEvent& event) { event.Enable(HasGlobalWindowCoordinates()); }, copy);
}
