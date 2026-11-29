#pragma once

// Temporary PR 306 observation. Enable only in the isolated diagnostic run.
#ifdef __WXGTK__
#include "app/editor_frame.h"
#include <wx/eventfilter.h>
#include <gdk/gdkx.h>
#include <X11/extensions/XInput2.h>
#undef BadAlloc
#undef None
#undef Status
#include <array>
#include <chrono>
#include <cstdio>

namespace NativeReleaseDebug {
class Scope final : public wxEventFilter {
public:
    using Clock = std::chrono::steady_clock;
    Scope(EditorFrame* frame, int key, const bool& received) : received_(received) {
        wxString enabled;
        if (key != WXK_F3 || !wxGetEnv("WXNOTEPAD_PR306_RELEASE_DEBUG", &enabled) || enabled != "1") return;
        auto* widget = GTK_WIDGET(frame->GetHandle());
        display_ = gtk_widget_get_display(widget);
        if (!GDK_IS_X11_DISPLAY(display_)) return;
        const auto bytes = frame->Editor()->Send(Scintilla::Message::GetLength);
        if (bytes < 1024 * 1024 - 1) return;
        enabled_ = true;
        scope_ = ++nextScope_;
        native_ = gdk_x11_display_get_xdisplay(display_);
        int firstEvent = 0, firstError = 0;
        XQueryExtension(native_, "XInputExtension", &inputOpcode_, &firstEvent, &firstError);
        gdk_window_add_filter(nullptr, NativeEvent, this);
        constexpr std::array names{"event", "key-press-event", "key-release-event", "event-after"};
        for (std::size_t index = 0; index < names.size(); ++index) {
            signals_[index] = g_signal_lookup(names[index], GTK_TYPE_WIDGET);
            GSignalQuery query{};
            g_signal_query(signals_[index], &query);
            if (signals_[index] && !(query.signal_flags & G_SIGNAL_NO_HOOKS))
                hooks_[index] = g_signal_add_emission_hook(signals_[index], 0, GtkEvent, this, nullptr);
            Record("hook", "signal=%s signal_id=%u hook=%lu", names[index], signals_[index], hooks_[index]);
        }
        clock_ = gtk_widget_get_frame_clock(widget);
        if (clock_) {
            g_object_ref(clock_);
            beforePaint_ = g_signal_connect(clock_, "before-paint", G_CALLBACK(BeforePaint), this);
            afterPaint_ = g_signal_connect_after(clock_, "after-paint", G_CALLBACK(AfterPaint), this);
            flushEvents_ = g_signal_connect(clock_, "flush-events", G_CALLBACK(FlushEvents), this);
            resumeEvents_ = g_signal_connect_after(clock_, "resume-events", G_CALLBACK(ResumeEvents), this);
        }
        wxEvtHandler::AddFilter(this);
        Record("scope.begin", "bytes=%lld frame=%p editor=%p clock=%p", static_cast<long long>(bytes),
               static_cast<void*>(frame), static_cast<void*>(frame->Editor()), static_cast<void*>(clock_));
    }
    ~Scope() override {
        if (!enabled_) return;
        Snapshot("scope.end");
        wxEvtHandler::RemoveFilter(this);
        gdk_window_remove_filter(nullptr, NativeEvent, this);
        for (std::size_t index = 0; index < hooks_.size(); ++index)
            if (hooks_[index]) g_signal_remove_emission_hook(signals_[index], hooks_[index]);
        if (clock_) {
            for (const auto handler : {beforePaint_, afterPaint_, flushEvents_, resumeEvents_})
                if (handler) g_signal_handler_disconnect(clock_, handler);
            g_object_unref(clock_);
        }
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

    void BeginWait(Clock::time_point deadline) {
        if (!enabled_) return;
        deadline_ = deadline;
        waiting_ = true;
        Snapshot("wait.begin");
    }
    void EndWait() {
        Snapshot("wait.end");
        waiting_ = false;
        if (enabled_ && !received_) ServerFailure();
    }
    class Iteration {
    public:
        explicit Iteration(Scope& scope) : scope_(scope) {
            scope_.Snapshot("iteration.begin");
            if (scope_.enabled_) started_ = g_get_monotonic_time();
        }
        ~Iteration() {
            if (scope_.enabled_) scope_.Snapshot("iteration.end", g_get_monotonic_time() - started_);
        }
        Iteration(const Iteration&) = delete;
        Iteration& operator=(const Iteration&) = delete;

    private:
        Scope& scope_;
        gint64 started_ = 0;
    };
    int FilterEvent(wxEvent& event) override {
        const auto type = event.GetEventType();
        if (type == wxEVT_CHAR_HOOK || type == wxEVT_KEY_DOWN || type == wxEVT_KEY_UP) {
            const auto& key = static_cast<wxKeyEvent&>(event);
            Record("wx.key", "phase=%s key=%d modifiers=%d target=%p focus=%p",
                   type == wxEVT_CHAR_HOOK ? "char-hook" : type == wxEVT_KEY_DOWN ? "down" : "up",
                   key.GetKeyCode(), key.GetModifiers(), static_cast<void*>(event.GetEventObject()),
                   static_cast<void*>(wxWindow::FindFocus()));
        }
        return Event_Skip;
    }

private:
    template <typename... Args>
    void Record(const char* event, const char* format, Args... args) const {
        if (!enabled_) return;
        auto* source = g_main_current_source();
        const char* sourceName = source ? g_source_get_name(source) : nullptr;
        const auto remaining = waiting_
                                   ? std::chrono::duration_cast<std::chrono::microseconds>(deadline_ - Clock::now()).count()
                                   : 0;
        std::fprintf(stderr,
                     "[DEBUG-pr306-release] mono_us=%lld pid=%lu scope=%u event=%s waiting=%d received=%d "
                     "remaining_us=%lld depth=%d priority=%d source=%s ",
                     static_cast<long long>(g_get_monotonic_time()), wxGetProcessId(), scope_, event, waiting_,
                     received_, static_cast<long long>(remaining), g_main_depth(),
                     source ? g_source_get_priority(source) : 0, sourceName ? sourceName : "-");
        std::fprintf(stderr, format, args...);
        std::fputc('\n', stderr);
        std::fflush(stderr);
    }
    void Snapshot(const char* event, gint64 elapsed = 0) const {
        if (!enabled_) return;
        struct Prefix {
            int remaining;
            int opcode;
            int presses = 0;
            int releases = 0;
        } prefix{XEventsQueued(native_, QueuedAlready), inputOpcode_};
        const int nativeQueued = prefix.remaining;
        if (nativeQueued) {
            XEvent peek{};
            // Reuse FocusEditor's finite, header-only peek. Never fetch or remove input.
            XPeekIfEvent(native_, &peek,
                         +[](Display*, XEvent* pending, XPointer data) -> Bool {
                             auto& prefix = *reinterpret_cast<Prefix*>(data);
                             const bool xi = pending->type == GenericEvent && pending->xcookie.extension == prefix.opcode;
                             prefix.presses += pending->type == KeyPress || (xi && pending->xcookie.evtype == XI_KeyPress);
                             prefix.releases += pending->type == KeyRelease || (xi && pending->xcookie.evtype == XI_KeyRelease);
                             return --prefix.remaining == 0;
                         },
                         reinterpret_cast<XPointer>(&prefix));
        }
        Record(event,
               "elapsed_us=%lld long_dispatch=%d native_queued=%d "
               "native_key_presses=%d native_key_releases=%d frame=%lld",
               static_cast<long long>(elapsed), elapsed >= 100000, nativeQueued, prefix.presses,
               prefix.releases, clock_ ? static_cast<long long>(gdk_frame_clock_get_frame_counter(clock_)) : -1LL);
    }
    void ServerFailure() const {
        // The original wait has already failed. These read-only round trips
        // cannot deliver another key event or turn failure into success.
        int gdkType = -1;
        unsigned int gdkKey = 0;
        if (auto* pending = gdk_display_peek_event(display_)) {
            gdkType = pending->type;
            if (pending->type == GDK_KEY_PRESS || pending->type == GDK_KEY_RELEASE) gdkKey = pending->key.keyval;
            gdk_event_free(pending);
        }
        Record("gdk.failure", "head_type=%d head_key=%u", gdkType, gdkKey);
        char keymap[32]{};
        const int queried = XQueryKeymap(native_, keymap);
        const auto f3 = XKeysymToKeycode(native_, GDK_KEY_F3);
        const auto leftAlt = XKeysymToKeycode(native_, GDK_KEY_Alt_L);
        const auto rightAlt = XKeysymToKeycode(native_, GDK_KEY_Alt_R);
        const auto down = [&](KeyCode key) {
            return key && (static_cast<unsigned char>(keymap[key / 8]) & (1u << (key % 8)));
        };
        Window focus = 0;
        int revert = 0;
        const int focusRead = XGetInputFocus(native_, &focus, &revert);
        Record("server.failure",
               "keymap_read=%d f3_code=%u f3_down=%d alt_left_down=%d alt_right_down=%d "
               "focus_read=%d focus_xid=%lu revert=%d",
               queried, static_cast<unsigned int>(f3), down(f3), down(leftAlt), down(rightAlt), focusRead,
               static_cast<unsigned long>(focus), revert);
    }
    static GdkFilterReturn NativeEvent(GdkXEvent* value, GdkEvent*, gpointer data) {
        auto& self = *static_cast<Scope*>(data);
        const auto& event = *static_cast<XEvent*>(value);
        const bool core = event.type == KeyPress || event.type == KeyRelease;
        const bool xi = event.type == GenericEvent && event.xcookie.extension == self.inputOpcode_ &&
                        (event.xcookie.evtype == XI_KeyPress || event.xcookie.evtype == XI_KeyRelease);
        if (core || xi)
            self.Record("x11.key", "type=%d xi_type=%d keycode=%d cookie_data=%d", event.type,
                        xi ? event.xcookie.evtype : 0, core ? static_cast<int>(event.xkey.keycode) : -1,
                        xi && event.xcookie.data != nullptr);
        return GDK_FILTER_CONTINUE;
    }
    static gboolean GtkEvent(GSignalInvocationHint* hint, guint count, const GValue* values, gpointer data) {
        if (count < 2) return TRUE;
        const auto* event = static_cast<const GdkEvent*>(g_value_get_boxed(values + 1));
        if (!event || (event->type != GDK_KEY_PRESS && event->type != GDK_KEY_RELEASE)) return TRUE;
        auto& self = *static_cast<Scope*>(data);
        self.Record("gtk.key", "signal=%s phase=%s keyval=%u hardware_keycode=%u state=%u widget=%p window=%p",
                    g_signal_name(hint->signal_id), event->type == GDK_KEY_PRESS ? "down" : "up", event->key.keyval,
                    event->key.hardware_keycode, event->key.state, g_value_get_object(values),
                    static_cast<void*>(event->key.window));
        return TRUE;
    }
    static void BeforePaint(GdkFrameClock* clock, gpointer data) {
        auto& self = *static_cast<Scope*>(data);
        self.paintStarted_ = g_get_monotonic_time();
        self.Record("frame.begin", "frame=%lld", static_cast<long long>(gdk_frame_clock_get_frame_counter(clock)));
    }
    static void AfterPaint(GdkFrameClock* clock, gpointer data) {
        auto& self = *static_cast<Scope*>(data);
        self.Record("frame.end", "frame=%lld elapsed_us=%lld",
                    static_cast<long long>(gdk_frame_clock_get_frame_counter(clock)),
                    static_cast<long long>(self.paintStarted_ ? g_get_monotonic_time() - self.paintStarted_ : 0));
    }
    static void FlushEvents(GdkFrameClock*, gpointer data) {
        static_cast<Scope*>(data)->Record("frame.flush-events", "phase=begin");
    }
    static void ResumeEvents(GdkFrameClock*, gpointer data) {
        static_cast<Scope*>(data)->Record("frame.resume-events", "phase=end");
    }
    const bool& received_;
    bool enabled_ = false;
    bool waiting_ = false;
    unsigned int scope_ = 0;
    inline static unsigned int nextScope_ = 0;
    Clock::time_point deadline_{};
    GdkDisplay* display_ = nullptr;
    Display* native_ = nullptr;
    int inputOpcode_ = 0;
    GdkFrameClock* clock_ = nullptr;
    gint64 paintStarted_ = 0;
    gulong beforePaint_ = 0, afterPaint_ = 0, flushEvents_ = 0, resumeEvents_ = 0;
    std::array<guint, 4> signals_{};
    std::array<gulong, 4> hooks_{};
};
} // namespace NativeReleaseDebug
#endif
