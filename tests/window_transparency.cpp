#include "diagnostics/print.h"
#include "native_key_helpers.h"
#include "native_paint_helpers.h"
#include "editor_test_helpers.h"
#include "app/localization.h"
#include "settings/settings_store.h"
#include "file_helpers.h"
#include "app/command_ids.h"
#include <wx/log.h>
#include <wx/apptrait.h>
#include <wx/menu.h>
#include <wx/dialog.h>
#include <wx/modalhook.h>
#include <wx/weakref.h>
#include <optional>
#include <source_location>
#ifdef __WXGTK__
#include <X11/Xatom.h>
#endif

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

constexpr auto NativeObservationBudget = std::chrono::seconds(3);
template <class Predicate>
void Await(Predicate ready, const char* message,
           std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() +
                                                            NativeObservationBudget) {
    do {
        wxYield();
        if (ready()) return;
        wxMilliSleep(10);
    } while (std::chrono::steady_clock::now() < deadline);
    Require(false, message);
}

struct Opacity {
    bool applied = false;
    unsigned alpha = 255;
    bool operator==(const Opacity&) const = default;
};

Opacity NativeOpacity(wxTopLevelWindow* frame) {
#ifdef __WXMSW__
    const auto window = static_cast<HWND>(frame->GetHandle());
    const bool layered = (::GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_LAYERED) != 0;
    if (!layered) return {};
    BYTE alpha = 0;
    COLORREF key = 0;
    DWORD flags = 0;
    Require(::GetLayeredWindowAttributes(window, &key, &alpha, &flags) && flags == LWA_ALPHA,
            "native Windows whole HWND has an observable alpha attribute");
    return {true, alpha};
#elif defined(__WXGTK__)
    auto* window = gtk_widget_get_window(GTK_WIDGET(frame->GetHandle()));
    if (!GDK_IS_X11_DISPLAY(gdk_window_get_display(window))) return {};
    auto* display = GDK_WINDOW_XDISPLAY(window);
    Atom type = 0;
    int format = 0;
    unsigned long count = 0, remaining = 0;
    unsigned char* bytes = nullptr;
    const int status =
        XGetWindowProperty(display, GDK_WINDOW_XID(window), XInternAtom(display, "_NET_WM_WINDOW_OPACITY", False), 0, 1,
                           False, XA_CARDINAL, &type, &format, &count, &remaining, &bytes);
    Require(status == Success, "native X11 opacity query succeeds");
    if (type == 0) {
        if (bytes) XFree(bytes);
        return {};
    }
    Require(type == XA_CARDINAL && format == 32 && count == 1 && remaining == 0 && bytes,
            "X11 whole-window alpha is a real CARDINAL property");
    const auto value = *reinterpret_cast<unsigned long*>(bytes);
    XFree(bytes);
    return {true, static_cast<unsigned>((value & 0xffffffffUL) >> 24)};
#endif
}

constexpr int UnreadableActiveState = -1;

std::optional<bool> NativeActive(wxTopLevelWindow* frame) {
#ifdef __WXMSW__
    return ::GetForegroundWindow() == static_cast<HWND>(frame->GetHandle());
#elif defined(__WXGTK__)
    auto* window = gtk_widget_get_window(GTK_WIDGET(frame->GetHandle()));
    if (!window) return std::nullopt;
    auto* nativeDisplay = gdk_window_get_display(window);
    if (!GDK_IS_X11_DISPLAY(nativeDisplay)) return gtk_window_is_active(GTK_WINDOW(frame->GetHandle())) != FALSE;
    auto* display = GDK_WINDOW_XDISPLAY(window);
    // Focused or WM-owned parent windows may be destroyed between X11 requests.
    gdk_x11_display_error_trap_push(nativeDisplay);
    const auto active = [&]() -> std::optional<bool> {
        Window focus = 0;
        int revert = 0;
        XGetInputFocus(display, &focus, &revert);
        // _NET_WM_STATE_FOCUSED can remain set on an owner while its modal
        // transient has input focus. Observe the actual native input hierarchy.
        while (focus != 0 && focus != PointerRoot && focus != DefaultRootWindow(display)) {
            if (focus == GDK_WINDOW_XID(window)) return true;
            Window root = 0, parent = 0, *children = nullptr;
            unsigned count = 0;
            const bool queried = XQueryTree(display, focus, &root, &parent, &children, &count) != 0;
            if (children) XFree(children);
            if (!queried) return std::nullopt;
            focus = parent;
        }
        return false;
    }();
    return gdk_x11_display_error_trap_pop(nativeDisplay) == 0 ? active : std::nullopt;
#endif
}

bool WindowManagerActive([[maybe_unused]] wxTopLevelWindow* frame) {
#ifdef __WXGTK__
    auto* window = gtk_widget_get_window(GTK_WIDGET(frame->GetHandle()));
    if (GDK_IS_X11_DISPLAY(gdk_window_get_display(window))) {
        auto* display = GDK_WINDOW_XDISPLAY(window);
        Atom type = 0;
        int format = 0;
        unsigned long count = 0, remaining = 0;
        unsigned char* bytes = nullptr;
        XGetWindowProperty(display, DefaultRootWindow(display), XInternAtom(display, "_NET_ACTIVE_WINDOW", False), 0, 1,
                           False, XA_WINDOW, &type, &format, &count, &remaining, &bytes);
        const bool active = type == XA_WINDOW && format == 32 && count == 1 && bytes &&
                            *reinterpret_cast<unsigned long*>(bytes) == GDK_WINDOW_XID(window);
        if (bytes) XFree(bytes);
        return active;
    }
#endif
    return true;
}

bool MinimizedWithFocusReleased(wxTopLevelWindow* frame, [[maybe_unused]] wxTopLevelWindow* fallback) {
    if (!frame->IsIconized()) return false;
#ifdef __WXGTK__
    if (GDK_IS_X11_DISPLAY(gtk_widget_get_display(GTK_WIDGET(frame->GetHandle())))) {
        // Openbox can publish IconicState before processing the resulting focus
        // fallback. Observe that real transition before requesting restoration.
        return NativeActive(fallback) == true && WindowManagerActive(fallback);
    }
#endif
    return true;
}

void ReportActivationFailure(wxTopLevelWindow* frame, const std::source_location& caller) noexcept {
    // Read only after the original activation assertion has failed. These are
    // post-failure observations, not the last predicate sample or a retry.
    try {
        const wxLogNull silenceCaptureErrors;
        const auto bounds = frame->GetScreenRect();
        DiagnosticPrint::Print(
            stderr,
            "[DEBUG-pr384-ci] activation-failure post-failure file={} line={} stage={} pid={} shown={} "
            "iconized={} fullscreen={} stay-on-top={} bounds={},{},{},{}\n",
            caller.file_name(), caller.line(), caller.function_name(), wxGetProcessId(), frame->IsShown(),
            frame->IsIconized(), frame->IsFullScreen(), (frame->GetWindowStyleFlag() & wxSTAY_ON_TOP) != 0, bounds.x,
            bounds.y, bounds.width, bounds.height);
#ifdef __WXGTK__
        auto* widget = GTK_WIDGET(frame->GetHandle());
        auto* window = gtk_widget_get_window(widget);
        DiagnosticPrint::Print(
            stderr, "[DEBUG-pr384-ci] gtk mapped={} realized={} visible={} active={} gdk-window={}\n",
            gtk_widget_get_mapped(widget), gtk_widget_get_realized(widget), gtk_widget_get_visible(widget),
            gtk_window_is_active(GTK_WINDOW(widget)), reinterpret_cast<uintptr_t>(window));
        if (!window) return;
        auto* nativeDisplay = gdk_window_get_display(window);
        if (!GDK_IS_X11_DISPLAY(nativeDisplay)) return;
        auto* display = GDK_WINDOW_XDISPLAY(window);
        const auto target = GDK_WINDOW_XID(window);
        const auto root = DefaultRootWindow(display);
        gdk_x11_display_error_trap_push(nativeDisplay);
        Window focus = 0;
        int revert = 0;
        XGetInputFocus(display, &focus, &revert);
        DiagnosticPrint::Print(stderr, "[DEBUG-pr384-ci] x11 target={} root={} native-focus={} revert={}\n", target,
                               root, focus, revert);
        const auto property = [&](Window owner, const char* name, bool atomValues = false) {
            const auto propertyAtom = XInternAtom(display, name, True);
            if (!propertyAtom) {
                DiagnosticPrint::Print(stderr, "[DEBUG-pr384-ci] property owner={} name={} absent-atom\n", owner, name);
                return;
            }
            Atom type = 0;
            int format = 0;
            unsigned long count = 0, remaining = 0;
            unsigned char* bytes = nullptr;
            constexpr long MaximumPropertyWords = 64; // 32-bit X11 protocol words.
            const int status = XGetWindowProperty(display, owner, propertyAtom, 0, MaximumPropertyWords, False,
                                                  AnyPropertyType, &type, &format, &count, &remaining, &bytes);
            DiagnosticPrint::Print(stderr,
                                   "[DEBUG-pr384-ci] property owner={} name={} status={} type={} format={} "
                                   "count={} remaining={}\n",
                                   owner, name, status, type, format, count, remaining);
            if (format == 32 && bytes) {
                const auto* values = reinterpret_cast<unsigned long*>(bytes);
                for (unsigned long index = 0; index < count; ++index) {
                    char* atomName = atomValues ? XGetAtomName(display, values[index]) : nullptr;
                    DiagnosticPrint::Print(stderr,
                                           "[DEBUG-pr384-ci] property-value name={} index={} value={} atom={}\n", name,
                                           index, values[index], atomName ? atomName : "");
                    if (atomName) XFree(atomName);
                }
            }
            if (bytes) XFree(bytes);
        };
        property(root, "_NET_ACTIVE_WINDOW");
        property(target, "WM_STATE");
        property(target, "_NET_WM_STATE", true);
        property(target, "_NET_WM_USER_TIME");
        property(target, "_NET_WM_WINDOW_OPACITY");
        const auto hierarchy = [&](Window current, const char* role) {
            constexpr unsigned MaximumHierarchyDepth = 16;
            for (unsigned depth = 0; current != 0 && current != PointerRoot && depth < MaximumHierarchyDepth; ++depth) {
                XWindowAttributes attributes{};
                const int attributesRead = XGetWindowAttributes(display, current, &attributes);
                Window queriedRoot = 0, parent = 0, *children = nullptr;
                unsigned count = 0;
                const int treeRead = XQueryTree(display, current, &queriedRoot, &parent, &children, &count);
                if (children) XFree(children);
                DiagnosticPrint::Print(
                    stderr,
                    "[DEBUG-pr384-ci] hierarchy role={} depth={} window={} attributes-read={} map-state={} "
                    "override-redirect={} rect={},{},{},{} tree-read={} root={} parent={}\n",
                    role, depth, current, attributesRead, attributes.map_state, attributes.override_redirect,
                    attributes.x, attributes.y, attributes.width, attributes.height, treeRead, queriedRoot, parent);
                if (!treeRead || current == queriedRoot || parent == current) break;
                current = parent;
            }
        };
        hierarchy(target, "target");
        hierarchy(focus, "focus");
        DiagnosticPrint::Print(stderr, "[DEBUG-pr384-ci] x11-query-error={}\n",
                               gdk_x11_display_error_trap_pop(nativeDisplay));
#elif defined(__WXMSW__)
        DiagnosticPrint::Print(stderr, "[DEBUG-pr384-ci] windows target={} native-foreground={}\n",
                               reinterpret_cast<uintptr_t>(frame->GetHandle()),
                               reinterpret_cast<uintptr_t>(::GetForegroundWindow()));
#endif
    } catch (const std::exception& error) {
        DiagnosticPrint::Print(stderr, "[DEBUG-pr384-ci] activation-capture-error={}\n", error.what());
    } catch (...) {
        std::fputs("[DEBUG-pr384-ci] activation-capture-error=unknown exception\n", stderr);
    }
}

void Activate(wxTopLevelWindow* frame, const std::source_location& caller = std::source_location::current()) {
#ifdef __WXMSW__
    NativeFocus::Activate(static_cast<HWND>(frame->GetHandle()), static_cast<HWND>(frame->GetHandle()));
#elif defined(__WXGTK__)
    gtk_window_present(GTK_WINDOW(frame->GetHandle()));
#endif
    try {
        Await([frame] { return NativeActive(frame) == true && WindowManagerActive(frame); },
              "owned native top-level really receives activation");
    } catch (...) {
        ReportActivationFailure(frame, caller);
        throw;
    }
}

wxColour DesktopPixel(wxTopLevelWindow* owner, const wxPoint& point) {
    Require(owner->GetScreenRect().Contains(point), "pixel sampling stays within the owned window");
#ifdef __WXMSW__
    const auto composition = ::LoadLibraryW(L"dwmapi.dll");
    Require(composition != nullptr, "supported Windows exposes its real desktop compositor");
    const auto flush = reinterpret_cast<HRESULT(WINAPI*)()>(::GetProcAddress(composition, "DwmFlush"));
    const bool flushed = flush && SUCCEEDED(flush());
    ::FreeLibrary(composition);
    Require(flushed, "native desktop composition completes before owned screen sampling");
    HDC screen = ::GetDC(nullptr);
    Require(screen != nullptr, "read owned composited Windows pixels");
    const COLORREF pixel = ::GetPixel(screen, point.x, point.y);
    ::ReleaseDC(nullptr, screen);
    Require(pixel != CLR_INVALID, "native composited Windows pixel is readable");
    return wxColour(GetRValue(pixel), GetGValue(pixel), GetBValue(pixel));
#elif defined(__WXGTK__)
    auto* window = gtk_widget_get_window(GTK_WIDGET(owner->GetHandle()));
    auto* display = GDK_WINDOW_XDISPLAY(window);
    auto* image = XGetImage(display, DefaultRootWindow(display), point.x, point.y, 1, 1, AllPlanes, ZPixmap);
    Require(image != nullptr, "read actual composited owned X11 desktop pixels");
    XColor color{};
    color.pixel = image->f.get_pixel(image, 0, 0);
    image->f.destroy_image(image);
    XQueryColor(display, DefaultColormap(display, DefaultScreen(display)), &color);
    return wxColour(color.red >> 8, color.green >> 8, color.blue >> 8);
#endif
}

#ifdef __WXGTK__
std::optional<wxColour> NativeFramePixel(wxTopLevelWindow* owner, const wxPoint& point) {
    auto* window = gtk_widget_get_window(GTK_WIDGET(owner->GetHandle()));
    if (!window) return std::nullopt;
    auto* nativeDisplay = gdk_window_get_display(window);
    auto* display = GDK_WINDOW_XDISPLAY(window);
    // The WM owns these parents and may replace them between X11 requests.
    gdk_x11_display_error_trap_push(nativeDisplay);
    const auto pixel = [&]() -> std::optional<wxColour> {
        Window outer = GDK_WINDOW_XID(window);
        while (true) {
            Window root = 0, parent = 0, *children = nullptr;
            unsigned count = 0;
            const bool queried = XQueryTree(display, outer, &root, &parent, &children, &count) != 0;
            if (children) XFree(children);
            if (!queried || !parent) return std::nullopt;
            if (parent == root) break;
            outer = parent;
        }
        int x = 0, y = 0;
        Window child = 0;
        if (!XTranslateCoordinates(display, DefaultRootWindow(display), outer, point.x, point.y, &x, &y, &child))
            return std::nullopt;
        auto* image = XGetImage(display, outer, x, y, 1, 1, AllPlanes, ZPixmap);
        if (!image) return std::nullopt;
        XColor color{};
        color.pixel = image->f.get_pixel(image, 0, 0);
        image->f.destroy_image(image);
        XQueryColor(display, DefaultColormap(display, DefaultScreen(display)), &color);
        return wxColour(color.red >> 8, color.green >> 8, color.blue >> 8);
    }();
    return gdk_x11_display_error_trap_pop(nativeDisplay) == 0 ? pixel : std::nullopt;
}
#endif

void ObserveOpacity(EditorFrame* frame, Opacity expected) {
    try {
        Await([frame, expected] { return NativeOpacity(frame) == expected; },
              "native whole-window opacity matches independently captured original attributes");
    } catch (...) {
        const auto actual = NativeOpacity(frame);
        const auto active = NativeActive(frame);
        std::printf("native opacity observed applied=%d alpha=%u; expected applied=%d alpha=%u active=%d\n",
                    actual.applied, actual.alpha, expected.applied, expected.alpha,
                    active.has_value() ? static_cast<int>(*active) : UnreadableActiveState);
        throw;
    }
}

int Command(EditorFrame* frame, const wxString& caption) {
    const int id = frame->GetMenuBar()->FindMenuItem(_("Sett&ings"), caption);
    Require(id != wxNOT_FOUND, "localized original settings command exists");
    return id;
}

void CheckPixels(EditorFrame* frame, wxFrame* backdrop, int always, const std::array<wxPoint, 2>& points) {
    Activate(backdrop);
    std::array<wxColour, 2> behind;
    for (size_t index = 0; index < points.size(); ++index) {
        Await(
            [backdrop, &points, index] {
                return backdrop->GetScreenRect().Contains(points[index]) &&
                       DesktopPixel(backdrop, points[index]) == wxColour(9, 63, 231);
            },
            "actual owned contrast backdrop is painted before native opacity measurement");
        behind[index] = DesktopPixel(backdrop, points[index]);
    }
    Activate(frame);
    frame->Editor()->SetFocus();
    NativePaint::Complete(frame->Editor());
    std::array<wxColour, 2> opaque;
    for (size_t index = 0; index < points.size(); ++index) {
        Await(
            [frame, &points, &behind, index] {
                if (!frame->GetScreenRect().Contains(points[index])) return false;
                const auto presented = DesktopPixel(frame, points[index]);
                if (presented == behind[index]) return false;
#ifdef __WXGTK__
                return presented == NativeFramePixel(frame, points[index]);
#else
                return true;
#endif
            },
            "opaque owner reaches the desktop before measuring its original pixel colors");
        opaque[index] = DesktopPixel(frame, points[index]);
    }
    NativeSearch::Command(frame, always);
    ObserveOpacity(frame, {true, 191});
    // The fixed original supplied alpha 191. These desktop pixels independently
    // establish that the compositor blends both the editor and native caption.
    for (size_t index = 0; index < points.size(); ++index) {
        const auto blend = [](unsigned front, unsigned back) { return (front * 191 + back * 64) / 255; };
        const auto expected = wxColour(blend(opaque[index].Red(), behind[index].Red()),
                                       blend(opaque[index].Green(), behind[index].Green()),
                                       blend(opaque[index].Blue(), behind[index].Blue()));
        const auto sample = DesktopPixel(frame, points[index]);
        std::printf(
            "composited pixel %zu at %d,%d: behind=%u,%u,%u opaque=%u,%u,%u expected=%u,%u,%u observed=%u,%u,%u\n",
            index, points[index].x, points[index].y, behind[index].Red(), behind[index].Green(), behind[index].Blue(),
            opaque[index].Red(), opaque[index].Green(), opaque[index].Blue(), expected.Red(), expected.Green(),
            expected.Blue(), sample.Red(), sample.Green(), sample.Blue());
        Require(std::abs(int(opaque[index].Red()) - int(expected.Red())) +
                        std::abs(int(opaque[index].Green()) - int(expected.Green())) +
                        std::abs(int(opaque[index].Blue()) - int(expected.Blue())) >
                    15,
                "owned backdrop provides a visible contrast for whole-window compositing");
        Await(
            [&] {
                const auto actual = DesktopPixel(frame, points[index]);
                return std::abs(int(actual.Red()) - int(expected.Red())) <= 5 &&
                       std::abs(int(actual.Green()) - int(expected.Green())) <= 5 &&
                       std::abs(int(actual.Blue()) - int(expected.Blue())) <= 5;
            },
            "actual desktop pixels blend through both caption and editor at original opacity");
    }
    NativeSearch::Command(frame, always);
    ObserveOpacity(frame, {});
}

class ModalOpacity final : public wxModalDialogHook {
public:
    explicit ModalOpacity(EditorFrame* frame) : frame_(frame) { Register(); }
    ~ModalOpacity() override { Unregister(); }
    int Enter(wxDialog* dialog) override {
        if (dialog->GetParent() != frame_) return wxID_NONE;
        frame_->CallAfter([this, dialog] {
            try {
                Await([this] { return NativeActive(frame_) == false; }, "actual modal dialog deactivates its owner");
                ObserveOpacity(frame_, {true, 191});
                Require(NativeOpacity(dialog) == Opacity{}, "owned dialog remains opaque and usable");
                opened = true;
            } catch (...) {
                failure = std::current_exception();
            }
            dialog->EndModal(wxID_CANCEL);
        });
        return wxID_NONE;
    }
    bool opened = false;
    std::exception_ptr failure;

private:
    EditorFrame* frame_;
};

void CheckNative(EditorFrame* frame, bool unavailable) {
#ifdef __WXMSW__
    const auto window = static_cast<HWND>(frame->GetHandle());
    const auto editorWindow = static_cast<HWND>(frame->Editor()->GetHandle());
    Require(::AreDpiAwarenessContextsEqual(::GetWindowDpiAwarenessContext(window),
                                           DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) &&
                ::AreDpiAwarenessContextsEqual(::GetWindowDpiAwarenessContext(editorWindow),
                                               DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) &&
                ::GetDpiForWindow(window) == ::GetDpiForWindow(editorWindow),
            "transparent frame and native editor retain the real Per-Monitor V2 DPI context");
    HIGHCONTRASTW contrast{sizeof(contrast)};
    Require(::SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) != FALSE,
            "read the isolated Windows accessibility state");
    std::printf("native Windows DPI=%u high-contrast=%d\n", ::GetDpiForWindow(window),
                (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0);
#endif
    const int always = Command(frame, _("&Transparent Mode\tCtrl+0"));
    const int inactive = Command(frame, _("Transparent on Los&ing Focus"));
    auto* menu = frame->GetMenuBar()->FindItem(always)->GetMenu();
    const auto alwaysPosition = menu->GetMenuItems().IndexOf(frame->GetMenuBar()->FindItem(always));
    Require(alwaysPosition >= 2 && menu->FindItemByPosition(alwaysPosition - 1)->IsSeparator() &&
                menu->FindItemByPosition(alwaysPosition - 2)->GetItemLabel() == _("Show Stat&usbar\tShift+F11") &&
                menu->FindItemByPosition(alwaysPosition + 1)->GetId() == inactive,
            "original transparency pair follows Show Statusbar separator in Appearance");
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame->GetMenuBar()->FindItem(always)->IsEnabled() != unavailable,
            "Windows and the owned composited X11 session enable real whole-window opacity; other backends do not");
    if (!frame->GetMenuBar()->FindItem(always)->IsEnabled()) {
        Require(!frame->GetMenuBar()->FindItem(inactive)->IsEnabled() &&
                    !frame->GetMenuBar()->FindItem(always)->IsChecked() &&
                    !frame->GetMenuBar()->FindItem(inactive)->IsChecked() &&
                    frame->GetMenuBar()->FindItem(always)->GetHelp() ==
                        _("Window transparency is unavailable on this desktop."),
                "unsupported whole-window backend is explicitly unavailable in the current interface language");
        NativeSearch::Command(frame, always);
        ObserveOpacity(frame, {});
        return;
    }
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestEditor::ResetStream(editor, "alpha beta\nsecond\n");
    editor->Send(InsertText, 3, reinterpret_cast<intptr_t>("!"));
    editor->Send(InsertText, 9, reinterpret_cast<intptr_t>("#"));
    editor->Send(Undo);
    editor->Send(SetSel, 9, 2);
    const auto unchanged = [&] {
        Require(TestEditor::Text(editor) == "alp!ha beta\nsecond\n" && editor->Send(GetAnchor) == 9 &&
                    editor->Send(GetCurrentPos) == 2 && editor->Send(CanUndo) && editor->Send(CanRedo) &&
                    editor->Send(GetModify),
                "window commands preserve document bytes, reversed selection, savepoint and both history directions");
    };
    // GTK can dispatch a temporary allocation after the initial presentation.
    // Share the existing backdrop preparation budget before freezing either rectangle.
    const auto preparationDeadline = std::chrono::steady_clock::now() + NativeObservationBudget;
    auto geometryPresented = std::make_shared<bool>(false);
    NativeKeys::AfterPresentation(frame, [geometryPresented](bool ready) { *geometryPresented = ready; });
    Await([geometryPresented] { return *geometryPresented; }, "owned editor geometry is natively presented",
          preparationDeadline);
    const auto bounds = frame->GetRect();
    const auto pixelBounds = frame->GetScreenRect();
    const std::array points{editor->ClientToScreen(wxPoint(160, 110)),
                            wxPoint(pixelBounds.x + pixelBounds.width * 3 / 4, pixelBounds.y + 15)};
    auto* peer = new wxFrame(nullptr, wxID_ANY, "Owned transparency backdrop", bounds.GetPosition() - wxPoint(70, 70),
                             bounds.GetSize() + wxSize(140, 140));
    peer->SetBackgroundColour(wxColour(9, 63, 231));
    peer->Show();
    try {
        Await([peer] { return peer->IsShownOnScreen(); }, "owned contrast backdrop is visible", preparationDeadline);
        CheckPixels(frame, peer, always, points);
        NativeKeys::Shortcut(frame, '0', true);
        ObserveOpacity(frame, {true, 191});
        Activate(peer);
        ObserveOpacity(frame, {true, 191});
        Activate(frame);
        NativeKeys::Shortcut(frame, '0', true);
        ObserveOpacity(frame, {});
        NativeSearch::Command(frame, inactive);
        ObserveOpacity(frame, {});
        Activate(peer);
        ObserveOpacity(frame, {true, 191});
        Activate(frame);
        ObserveOpacity(frame, {});
        ModalOpacity modal(frame);
        NativeSearch::Command(frame, std::to_underlying(AppCommand::GoToLine));
        if (modal.failure) std::rethrow_exception(modal.failure);
        Require(modal.opened, "real Go To Line dialog remains usable over the faded owner");
        Activate(frame);
        ObserveOpacity(frame, {});
        frame->Iconize();
        Await([frame, peer] { return MinimizedWithFocusReleased(frame, peer); }, "real native minimize completes");
        ObserveOpacity(frame, {true, 191});
        frame->Iconize(false);
        Activate(frame);
        ObserveOpacity(frame, {});
        NativeSearch::Command(frame, always);
        ObserveOpacity(frame, {true, 191});
        frame->Iconize();
        Await([frame, peer] { return MinimizedWithFocusReleased(frame, peer); },
              "always-transparent native frame minimizes");
        ObserveOpacity(frame, {true, 191});
        frame->Iconize(false);
        Activate(frame);
        ObserveOpacity(frame, {true, 191});
        NativeKeys::Shortcut(frame, WXK_F11, false);
        ObserveOpacity(frame, {true, 191});
        NativeKeys::Shortcut(frame, WXK_F11, false);
        Await([frame, bounds] { return frame->GetRect() == bounds; }, "native full screen restores original geometry");
        NativeKeys::Shortcut(frame, 'T', false, true, true);
        ObserveOpacity(frame, {true, 191});
        NativeKeys::Shortcut(frame, 'T', false, true, true);
        NativeSearch::Command(frame, inactive);
        ObserveOpacity(frame, {});
        NativeKeys::Shortcut(frame, WXK_F11, false);
        ObserveOpacity(frame, {});
        Activate(peer);
        ObserveOpacity(frame, {true, 191});
        Activate(frame);
        ObserveOpacity(frame, {});
        NativeKeys::Shortcut(frame, WXK_F11, false);
        NativeKeys::Shortcut(frame, 'T', false, true, true);
        Activate(peer);
        ObserveOpacity(frame, {true, 191});
        Activate(frame);
        ObserveOpacity(frame, {});
        NativeKeys::Shortcut(frame, 'T', false, true, true);
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(frame->GetMenuBar()->FindItem(inactive)->IsChecked() &&
                    !frame->GetMenuBar()->FindItem(always)->IsChecked(),
                "switching transparency modes keeps the original mutually exclusive menu checks");
        unchanged();
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == "alp!ha be#ta\nsecond\n",
                "native Redo remains available after window transitions");
        editor->Send(Undo);
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "alpha beta\nsecond\n", "native Undo returns to the original document");
        NativeSearch::Command(frame, inactive);
    } catch (...) {
        peer->Destroy();
        throw;
    }
    peer->Destroy();
}

void CloseOwned(EditorFrame* frame) {
    wxWeakRef<EditorFrame> alive(frame);
    frame->Close();
    Await([&alive] { return !alive; }, "ordinary native close destroys the owned configured frame");
}

void CheckStartupOpacity(EditorFrame* main, bool available, const char* value, unsigned alpha) {
    for (int mode : {0, 1, 2}) {
        const auto path =
            TestFiles::TemporaryDirectory("startup-" + std::string(value) + "-" + std::to_string(mode) + ".ini");
        TestFiles::WriteBytes(path, "[Settings]\nTransparentMode=" + std::to_string(mode) +
                                        "\n[Settings2]\nOpacityLevel=" + value + "\nKeep=untouched\n");
        SettingsStore preferences(TestFiles::Filename(path));
        auto* frame = new EditorFrame(&preferences);
        frame->Show();
        if (available)
            Activate(frame);
        else
            Await([frame] { return frame->IsShownOnScreen(); }, "unsupported configured frame is natively shown");
        ObserveOpacity(frame, available && mode == 1 ? Opacity{true, alpha} : Opacity{});
        if (mode == 0 && available) {
            Activate(main);
            ObserveOpacity(frame, {});
            Activate(frame);
            ObserveOpacity(frame, {});
        }
        if (mode == 2 && available) {
            Activate(main);
            ObserveOpacity(frame, {true, alpha});
            Activate(frame);
            ObserveOpacity(frame, {});
        }
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(frame->GetMenuBar()->FindItem(Command(frame, _("&Transparent Mode\tCtrl+0")))->IsChecked() ==
                        (available && mode == 1) &&
                    frame->GetMenuBar()->FindItem(Command(frame, _("Transparent on Los&ing Focus")))->IsChecked() ==
                        (available && mode == 2),
                "startup mode restores original menu checks only when native whole-window opacity is available");
        CloseOwned(frame);
        IniDocument saved(TestFiles::Filename(path));
        Require(saved.Load() && saved.ReadString("OpacityLevel", "missing", "Settings2") == value &&
                    saved.ReadString("Keep", "missing", "Settings2") == "untouched",
                "closing preserves original load-only opacity literals and adjacent settings");
    }
}

void CheckConfiguration(EditorFrame* main) {
    const bool available = main->GetMenuBar()->FindItem(Command(main, _("&Transparent Mode\tCtrl+0")))->IsEnabled();
    // Literal alpha values come from the independent pinned-original VM capture,
    // original-03/observations.json, including invalid Settings2 values.
    const std::array<std::pair<const char*, unsigned>, 7> values{
        {{"0", 0U}, {"1", 2U}, {"50", 127U}, {"75", 191U}, {"100", 255U}, {"-1", 191U}, {"101", 191U}}};
    for (const auto& [value, alpha] : values)
        CheckStartupOpacity(main, available, value, alpha);
    for (const bool saveOnExit : {false, true}) {
        for (const bool explicitSave : {false, true}) {
            const auto path = TestFiles::TemporaryDirectory("lifecycle-" + std::to_string(saveOnExit) + "-" +
                                                            std::to_string(explicitSave) + ".ini");
            TestFiles::WriteBytes(path, std::string("[Settings]\nSaveSettings=") + (saveOnExit ? "1" : "0") +
                                            "\nTransparentMode=2\n[Settings2]\nOpacityLevel=50\n");
            SettingsStore preferences(TestFiles::Filename(path));
            auto* frame = new EditorFrame(&preferences);
            frame->Show();
            if (available)
                Activate(frame);
            else
                Await([frame] { return frame->IsShownOnScreen(); }, "unsupported lifecycle frame is natively shown");
            NativeSearch::Command(frame, Command(frame, _("&Transparent Mode\tCtrl+0")));
            ObserveOpacity(frame, available ? Opacity{true, 127} : Opacity{});
            if (explicitSave) NativeSearch::Command(frame, Command(frame, _("Save Settings &Now") + "\tF7"));
            CloseOwned(frame);
            SettingsStore restored(TestFiles::Filename(path));
            const auto expected =
                available && (saveOnExit || explicitSave) ? TransparentMode::AlwaysOn : TransparentMode::Inactive;
            Require(restored.values.transparentMode == expected && restored.values.opacityLevel == 50 &&
                        restored.values.saveSettings == saveOnExit,
                    "real mode command and Save Settings Now preserve original optional exit-save lifecycle");
        }
    }
    if (available) Activate(main);
}

void Check(EditorFrame* frame) {
    const int always = frame->GetMenuBar()->FindMenuItem(_("Sett&ings"), _("&Transparent Mode\tCtrl+0"));
    Require(always != wxNOT_FOUND, "original Transparent Mode command is present under Settings/Appearance");
}

class TransparencyAppTraits final : public wxGUIAppTraits {
public:
    wxLog* CreateLogTarget() override { return std::make_unique<wxLogStderr>().release(); }
};
class TransparencyApp final : public wxApp {
public:
    wxAppTraits* CreateTraits() override { return std::make_unique<TransparencyAppTraits>().release(); }
    bool OnInit() override {
        if (argc > 1) {
            long language = 0;
            Require(wxString(argv[1]).ToLong(&language), "language is an original LANGID");
            AppLocalization::Initialize(static_cast<uint16_t>(language));
        }
        const auto path = TestFiles::TemporaryDirectory("opacity.ini");
        if (argc > 3) {
            long mode = 0;
            Require(wxString(argv[3]).ToLong(&mode) && mode >= 0 && mode <= 2,
                    "color mode is an original configured value");
            TestFiles::WriteBytes(path, "[wxnotepad]\nColorMode=" + std::to_string(mode) + "\n");
        }
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(path));
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool ready) {
            try {
                Require(ready, "owned editor is natively presented");
                Check(frame);
                if (argc > 2) {
                    if (wxString(argv[2]) == "unavailable")
                        Require(
                            !frame->GetMenuBar()->FindItem(Command(frame, _("&Transparent Mode\tCtrl+0")))->IsEnabled(),
                            "a backend without compositing explicitly disables whole-window transparency");
                    bool unavailable = wxString(argv[2]) == "unavailable";
#ifdef __WXGTK__
                    unavailable =
                        unavailable || GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(GTK_WIDGET(frame->GetHandle())));
#endif
                    CheckNative(frame, unavailable);
                    CheckConfiguration(frame);
                }
                result_ = 0;
                std::puts("PASS: native whole-window transparency");
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            }
            frame->Destroy();
            ExitMainLoop();
        });
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }
    int OnExit() override { return result_; }

private:
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(TransparencyApp);
