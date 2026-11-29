#include "diagnostics/print.h"
#include "editor_test_helpers.h"
#include "native_key_helpers.h"
#include <gdk/gdkx.h>
#include <chrono>
#include <cstdio>

// Keep GNU ld's reserved ABI spellings in linker labels.
extern "C" void RealFrameExtents(GdkWindow*, GdkRectangle*) asm("__real_gdk_window_get_frame_extents");
extern "C" void WrapFrameExtents(GdkWindow*, GdkRectangle*) asm("__wrap_gdk_window_get_frame_extents");

namespace {
const wxRect Expected(100, 120, 640, 480);

bool ResizeNative(GdkWindow* window, unsigned width, unsigned height) {
    auto* display = GDK_WINDOW_XDISPLAY(window);
    const auto xid = GDK_WINDOW_XID(window);
    XResizeWindow(display, xid, width, height);
    XFlush(display);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    do {
        XWindowAttributes attributes{};
        if (XGetWindowAttributes(display, xid, &attributes) && attributes.width == static_cast<int>(width) &&
            attributes.height == static_cast<int>(height))
            return true;
        wxMilliSleep(1);
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
}

void Require(bool value, const char* message) {
    if (!value) throw TestEditor::Failure(message);
}
} // namespace

class GeometryApp final : public wxApp {
public:
    bool ObserveFrameExtents(GdkWindow* window, GdkRectangle* rectangle) {
        if (!observingStartupEvent_ || !observedFrame_ || changedGeometry_ ||
            !observedFrame_->InitialWindowPositionPending() ||
            window != gtk_widget_get_window(GTK_WIDGET(observedFrame_->GetHandle())))
            return false;
        XWindowAttributes attributes{};
        if (!XGetWindowAttributes(GDK_WINDOW_XDISPLAY(window), GDK_WINDOW_XID(window), &attributes) ||
            attributes.map_state != IsViewable)
            return false;
        changedGeometry_ = true;
        const auto scale = static_cast<unsigned>(gdk_window_get_scale_factor(window));
        // The WM changes this owned window between the application's outer
        // and client queries. Both measurements are real server geometry.
        if (!ResizeNative(window, 800 * scale, 600 * scale)) {
            geometryFailure_ = "owned native outer-snapshot resize was not applied";
            return false;
        }
        RealFrameExtents(window, rectangle);
        if (!ResizeNative(window, 700 * scale, 500 * scale))
            geometryFailure_ = "owned native client-snapshot resize was not applied";
        std::printf("Native outer snapshot=%d,%d,%d,%d; later client=%u,%u\n", rectangle->x, rectangle->y,
                    rectangle->width, rectangle->height, 700 * scale, 500 * scale);
        return true;
    }
    bool OnInit() override {
        if (!GDK_IS_X11_DISPLAY(gdk_display_get_default())) {
            std::puts("SKIP: native decoration race requires X11");
            status_ = 77;
            return true;
        }
        auto* frame = new EditorFrame();
        frame->SetSize(Expected);
        observedFrame_ = frame;
        auto* widget = GTK_WIDGET(frame->GetHandle());
        const guint signal = g_signal_lookup("event-after", GTK_TYPE_WIDGET);
        // GTK's own configure handling can also ask for frame extents. Arm only
        // when it has finished and the application's startup handler will run.
        const gulong hook = g_signal_add_emission_hook(
            signal, 0,
            +[](GSignalInvocationHint*, guint count, const GValue* values, gpointer data) -> gboolean {
                auto& app = *static_cast<GeometryApp*>(data);
                auto* target = GTK_WIDGET(app.observedFrame_->GetHandle());
                if (count == 2 && g_value_get_object(&values[0]) == target) {
                    const auto* event = static_cast<const GdkEvent*>(g_value_get_boxed(&values[1]));
                    app.observingStartupEvent_ =
                        event->any.window == gtk_widget_get_window(GTK_WIDGET(target)) &&
                        (event->type == GDK_MAP || event->type == GDK_CONFIGURE || event->type == GDK_WINDOW_STATE);
                }
                return TRUE;
            },
            this, nullptr);
        g_signal_connect_after(widget, "event-after", G_CALLBACK(+[](GtkWidget*, GdkEvent*, gpointer data) {
                                   static_cast<GeometryApp*>(data)->observingStartupEvent_ = false;
                               }),
                               this);
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame, signal, hook](bool ready) {
            try {
                Require(changedGeometry_, "native resize occurs between the startup geometry observations");
                Require(!geometryFailure_, geometryFailure_ ? geometryFailure_ : "native geometry is available");
                GdkRectangle native{};
                RealFrameExtents(gtk_widget_get_window(GTK_WIDGET(frame->GetHandle())), &native);
                const wxRect actual(native.x, native.y, native.width, native.height);
                DiagnosticPrint::Print(stdout, "Final native rectangle={},{},{},{}\n", actual.x, actual.y, actual.width,
                                       actual.height);
                Require(actual == Expected && frame->GetRect() == Expected,
                        "startup preserves the requested outer rectangle across independent native resizes");
                Require(ready, "owned frame is presented after the native geometry change");
                std::puts("PASS: native resizing cannot be mistaken for window decorations");
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                status_ = 1;
            }
            g_signal_remove_emission_hook(signal, hook);
            observedFrame_ = nullptr;
            frame->Destroy();
        });
        return true;
    }
    int OnRun() override {
        if (status_ != 77) wxApp::OnRun();
        return status_;
    }

private:
    EditorFrame* observedFrame_ = nullptr;
    bool changedGeometry_ = false;
    bool observingStartupEvent_ = false;
    const char* geometryFailure_ = nullptr;
    int status_ = 0;
};

extern "C" void WrapFrameExtents(GdkWindow* window, GdkRectangle* rectangle) {
    auto* app = dynamic_cast<GeometryApp*>(wxTheApp);
    if (app) {
        if (app->ObserveFrameExtents(window, rectangle)) return;
    }
    RealFrameExtents(window, rectangle);
}
wxIMPLEMENT_APP(GeometryApp);
