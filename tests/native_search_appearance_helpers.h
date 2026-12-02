#pragma once

#include "native_search_helpers.h"
#include "native_focus_helpers.h"
#include <wx/display.h>
#ifdef __WXGTK__
#include <gdk/gdkx.h>
#include <X11/Xatom.h>
#endif

namespace SearchAppearanceTest {
inline void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
template <class Predicate> void Await(Predicate ready, const char* message) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    do {
        wxYield();
        if (ready()) return;
        wxMilliSleep(10);
    } while (std::chrono::steady_clock::now() < deadline);
    Require(false, message);
}
inline bool Coordinates() {
#ifdef __WXGTK__
    return GDK_IS_X11_DISPLAY(gdk_display_get_default());
#else
    return true;
#endif
}
inline void Activate(wxTopLevelWindow* window) {
#ifdef __WXMSW__
    NativeFocus::Activate(static_cast<HWND>(window->GetHandle()), static_cast<HWND>(window->GetHandle()));
    Await([window] { return ::GetForegroundWindow() == static_cast<HWND>(window->GetHandle()); },
          "owned native top-level receives actual foreground activation");
#elif defined(__WXGTK__)
    gtk_window_present(GTK_WINDOW(window->GetHandle()));
    Await([window] { return gtk_window_is_active(GTK_WINDOW(window->GetHandle())); },
          "owned native top-level receives actual compositor activation");
#endif
}
inline int Alpha(wxTopLevelWindow* window) {
#ifdef __WXMSW__
    const auto handle = static_cast<HWND>(window->GetHandle());
    if (!(::GetWindowLongPtrW(handle, GWL_EXSTYLE) & WS_EX_LAYERED)) return -1;
    BYTE alpha = 0;
    COLORREF key = 0;
    DWORD flags = 0;
    Require(::GetLayeredWindowAttributes(handle, &key, &alpha, &flags) && flags == LWA_ALPHA,
            "whole dialog HWND exposes its real native alpha");
    return alpha;
#elif defined(__WXGTK__)
    if (!Coordinates()) return -1;
    auto* native = gtk_widget_get_window(GTK_WIDGET(window->GetHandle()));
    auto* display = GDK_WINDOW_XDISPLAY(native);
    Atom type = 0;
    int format = 0;
    unsigned long count = 0, remaining = 0;
    unsigned char* data = nullptr;
    Require(XGetWindowProperty(display, GDK_WINDOW_XID(native), XInternAtom(display, "_NET_WM_WINDOW_OPACITY", False),
                               0, 1, False, XA_CARDINAL, &type, &format, &count, &remaining, &data) == Success,
            "whole-dialog X11 opacity query succeeds");
    int alpha = -1;
    if (type != 0) {
        Require(type == XA_CARDINAL && format == 32 && count == 1 && remaining == 0 && data,
                "dialog opacity has the real X11 CARDINAL representation");
        alpha = static_cast<int>((*reinterpret_cast<unsigned long*>(data) & 0xffffffffUL) >> 24);
    }
    if (data) XFree(data);
    return alpha;
#endif
}
// Adapted from the existing #347 native transparency fixture; read only points
// inside this test's owned windows, including the actual composited caption.
inline wxColour DesktopPixel(wxTopLevelWindow* owner, const wxPoint& point) {
    Require(owner->GetScreenRect().Contains(point), "desktop sampling remains inside an owned window");
#ifdef __WXMSW__
    const auto composition = ::LoadLibraryW(L"dwmapi.dll");
    Require(composition != nullptr, "Windows desktop compositor is available");
    const auto flush = reinterpret_cast<HRESULT(WINAPI*)()>(::GetProcAddress(composition, "DwmFlush"));
    const bool flushed = flush && SUCCEEDED(flush());
    ::FreeLibrary(composition);
    Require(flushed, "desktop composition finishes before sampling");
    HDC screen = ::GetDC(nullptr);
    const COLORREF pixel = ::GetPixel(screen, point.x, point.y);
    ::ReleaseDC(nullptr, screen);
    Require(pixel != CLR_INVALID, "owned composited Windows pixel is readable");
    return wxColour(GetRValue(pixel), GetGValue(pixel), GetBValue(pixel));
#elif defined(__WXGTK__)
    auto* native = gtk_widget_get_window(GTK_WIDGET(owner->GetHandle()));
    auto* display = GDK_WINDOW_XDISPLAY(native);
    auto* image = XGetImage(display, DefaultRootWindow(display), point.x, point.y, 1, 1, AllPlanes, ZPixmap);
    Require(image != nullptr, "actual owned composited X11 pixels are readable");
    XColor colour{};
    colour.pixel = image->f.get_pixel(image, 0, 0);
    image->f.destroy_image(image);
    XQueryColor(display, DefaultColormap(display, DefaultScreen(display)), &colour);
    return wxColour(colour.red >> 8, colour.green >> 8, colour.blue >> 8);
#endif
}
} // namespace SearchAppearanceTest
