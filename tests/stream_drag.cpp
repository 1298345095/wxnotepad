#include "editor/editor_control.h"
#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include "native_transform_helpers.h"
#include "file_command_driver.h"
#include "native_paint_helpers.h"
#include "native_focus_helpers.h"
#include <wx/wx.h>
#include <wx/dnd.h>
#include <wx/ffile.h>
#include <wx/filename.h>
#include <wx/stdpaths.h>
#include <wx/process.h>
#include "steady_stopwatch.h"
#include <cstdio>
#include <print>
#include <atomic>
#include <exception>
#include <stdexcept>
#include <thread>
#include <functional>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>
#ifdef __WXMSW__
#include <windows.h>
#elif defined(__WXGTK__)
#include "native_key_helpers.h"
#include <gtk/gtk.h>
#include <gdk/gdkwayland.h>
#endif

namespace {
enum class PeerDelay { None, Coordinates, SourcePress };
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void PrintBytes(const char* name, std::string_view value) {
    std::print(stderr, "{} ({:d} bytes):", name, value.size());
    for (const unsigned char byte : value)
        std::print(stderr, " {:02x}", static_cast<unsigned int>(byte));
    std::fputc('\n', stderr);
}
std::string Text(EditorControl* editor) {
    using Scintilla::Message;
    std::string value(static_cast<size_t>(editor->Send(Message::GetLength)) + 1, '\0');
    editor->Send(Message::GetText, value.size(), reinterpret_cast<intptr_t>(value.data()));
    value.pop_back();
    return value;
}
void Wait(int milliseconds) {
    TestClock::StopWatch watch;
    while (watch.Time() < milliseconds) {
        wxYield();
        wxMilliSleep(10);
    }
}
void WaitForDriver(const wxString& control) {
    TestClock::StopWatch watch;
    while (watch.Time() < 8000) {
        wxYield();
        wxFFile response(control, "rb");
        wxString pending;
        Require(response.IsOpened() && response.ReadAll(&pending), "read owned native input request state");
        if (pending.empty()) return;
        wxMilliSleep(10);
    }
    throw std::runtime_error("private native input driver must complete the owned gesture");
}
#ifdef __WXGTK__
wxString ReadDragState(const wxString& path) {
    if (!wxFileExists(path)) return {};
    wxFFile file(path, "rb");
    wxString phase;
    if (file.IsOpened()) file.ReadAll(&phase);
    return phase;
}
void PublishDragState(const wxString& path, const wxString& state) {
    wxFFile file(path + ".tmp", "wb");
    Require(file.IsOpened() && file.Write(state) && file.Close() && wxRenameFile(path + ".tmp", path, true),
            "publish owned native drag readiness");
}
using DragContextOwner = std::unique_ptr<GdkDragContext, decltype(&g_object_unref)>;
struct SourceStatus {
    wxString control;
    wxString identity;
    DragContextOwner context;
};

gboolean ObserveSourceAction(gpointer value) {
    const auto& source = *static_cast<SourceStatus*>(value);
    const auto phase = ReadDragState(source.control + ".drag-phase");
    if (phase != source.identity + ":start" && phase != source.identity + ":target") return G_SOURCE_REMOVE;
    const auto target = ReadDragState(source.control + ".drag-motion");
    if (target.StartsWith(source.identity + ":target:")) {
        const auto action = static_cast<unsigned int>(gdk_drag_context_get_selected_action(source.context.get()));
        const auto status = source.identity + wxString::Format(":target:%u", action);
        if (action != 0 && target == status) {
            PublishDragState(source.control + ".drag-action", status);
            DiagnosticPrint::Print(stderr, "Native drag gesture={} observed=source-selected-action\n",
                                   status.utf8_str().data());
            return G_SOURCE_REMOVE;
        }
    }
    return G_SOURCE_CONTINUE;
}
void ObserveNativeDrags(wxString* control) {
    // A handled drag-motion stops signal emission before connect_after handlers.
    // The idle runs after the native handler has returned and sent its status,
    // including action zero for a rejected read-only target.
    struct Observation {
        wxString path;
        wxString phase;
        GdkDragContext* target;
        const char* event;
    };
    static const auto queue = +[](const Observation& observation) {
        auto pending = std::make_unique<Observation>(
            observation.path, observation.phase,
            observation.target ? static_cast<GdkDragContext*>(g_object_ref(observation.target)) : nullptr,
            observation.event);
        g_idle_add_full(
            G_PRIORITY_DEFAULT_IDLE,
            +[](gpointer value) -> gboolean {
                const auto& observation = *static_cast<Observation*>(value);
                // Commit the native start/status/grab cleanup before the
                // independent input process can advance on this observation.
                gdk_display_sync(gdk_display_get_default());
                auto state = observation.phase;
                if (observation.target)
                    state += wxString::Format(":%u", gdk_drag_context_get_selected_action(observation.target));
                PublishDragState(observation.path, state);
                DiagnosticPrint::Print(stderr, "Native drag gesture={} observed={}\n", state.utf8_str().data(),
                                       observation.event);
                return G_SOURCE_REMOVE;
            },
            pending.release(),
            +[](gpointer value) {
                const std::unique_ptr<Observation> completed(static_cast<Observation*>(value));
                if (completed->target) g_object_unref(completed->target);
            });
    };
    // GtkWidget registers these signals during class initialization.
    auto* widgetClass = g_type_class_ref(GTK_TYPE_WIDGET);
    g_signal_add_emission_hook(
        g_signal_lookup("button-press-event", GTK_TYPE_WIDGET), 0,
        +[](GSignalInvocationHint*, guint, const GValue* arguments, gpointer value) -> gboolean {
            const auto& control = *static_cast<wxString*>(value);
            const auto phase = ReadDragState(control + ".drag-phase");
            const auto* event = static_cast<GdkEventButton*>(g_value_get_boxed(arguments + 1));
            if (phase.EndsWith(":start") && event->button == 1) {
                DiagnosticPrint::Print(stderr, "Native drag gesture={} press-type={:d} at={:.0f},{:.0f}\n",
                                       phase.utf8_str().data(), static_cast<int>(event->type), event->x, event->y);
                queue({control + ".drag-pressed", phase, nullptr, "button-press-processed"});
            }
            return TRUE;
        },
        control, nullptr);
    g_signal_add_emission_hook(
        g_signal_lookup("drag-begin", GTK_TYPE_WIDGET), 0,
        +[](GSignalInvocationHint*, guint, const GValue* arguments, gpointer value) -> gboolean {
            const auto& control = *static_cast<wxString*>(value);
            const auto phase = ReadDragState(control + ".drag-phase");
            if (!phase.EndsWith(":start")) return TRUE;
            queue({control + ".drag-started", phase, nullptr, "source-started"});
            auto* context = static_cast<GdkDragContext*>(g_value_get_object(arguments + 1));
            auto source = std::make_unique<SourceStatus>(
                control, phase.BeforeLast(':'),
                DragContextOwner(static_cast<GdkDragContext*>(g_object_ref(context)), &g_object_unref));
            g_timeout_add_full(
                G_PRIORITY_DEFAULT, 10, ObserveSourceAction, source.release(), +[](gpointer value) {
                    const std::unique_ptr<SourceStatus> completed(static_cast<SourceStatus*>(value));
                });
            return TRUE;
        },
        control, nullptr);
    g_signal_add_emission_hook(
        g_signal_lookup("drag-motion", GTK_TYPE_WIDGET), 0,
        +[](GSignalInvocationHint*, guint, const GValue* arguments, gpointer value) -> gboolean {
            const auto& control = *static_cast<wxString*>(value);
            const auto phase = ReadDragState(control + ".drag-phase");
            if (phase.EndsWith(":target"))
                queue({control + ".drag-motion", phase, static_cast<GdkDragContext*>(g_value_get_object(arguments + 1)),
                       "target-motion-processed"});
            return TRUE;
        },
        control, nullptr);
    g_signal_add_emission_hook(
        g_signal_lookup("drag-failed", GTK_TYPE_WIDGET), 0,
        +[](GSignalInvocationHint*, guint, const GValue* arguments, gpointer value) -> gboolean {
            const auto phase = ReadDragState(*static_cast<wxString*>(value) + ".drag-phase");
            DiagnosticPrint::Print(stderr, "Native drag gesture={} result={:d}\n", phase.utf8_str().data(),
                                   g_value_get_enum(arguments + 2));
            return TRUE;
        },
        control, nullptr);
    g_signal_add_emission_hook(
        g_signal_lookup("drag-end", GTK_TYPE_WIDGET), 0,
        +[](GSignalInvocationHint*, guint, const GValue*, gpointer value) -> gboolean {
            const auto& control = *static_cast<wxString*>(value);
            const auto phase = ReadDragState(control + ".drag-phase");
            queue({control + ".drag-ended", phase.BeforeLast(':') + ":end", nullptr, "source-ended"});
            return TRUE;
        },
        control, nullptr);
    g_type_class_unref(widgetClass);
}
#endif
wxPoint At(EditorControl* editor, intptr_t position) {
    using Scintilla::Message;
    const wxPoint point(static_cast<int>(editor->Send(Message::PointXFromPosition, 0, position)) + 1,
                        static_cast<int>(editor->Send(Message::PointYFromPosition, 0, position)) + 5);
    // Include the editor's native client border in the frame-relative gesture.
    return editor->GetParent()->ScreenToClient(editor->ClientToScreen(point));
}
// GTK uses the toolkit's actual native text view as the independent peer.
// Windows uses wx's OLE text data object, without the editor implementation.
#ifdef __WXGTK__
using PeerWindow = wxTextCtrl;
using NativeUri = std::unique_ptr<gchar, decltype(&g_free)>;
#else
using PeerWindow = wxPanel;
#endif
class NativePeer final : public PeerWindow {
public:
#ifdef __WXGTK__
    explicit NativePeer(wxWindow* parent)
        : PeerWindow(parent, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize, wxTE_MULTILINE) {
        Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
            value = GetValue();
            if (changed) changed();
        });
        // The peer's native text view permits both operations and defaults to
        // move. Keep its native hit testing, insertion and source deletion.
        g_signal_connect(
            GetConnectWidget(), "drag-motion",
            G_CALLBACK(
                +[](GtkWidget* widget, GdkDragContext* context, gint x, gint y, guint time, gpointer) -> gboolean {
                    const auto accepted = GTK_WIDGET_GET_CLASS(widget)->drag_motion(widget, context, x, y, time);
                    if (accepted)
                        gdk_drag_status(context, wxGetKeyState(WXK_CONTROL) ? GDK_ACTION_COPY : GDK_ACTION_MOVE, time);
                    return accepted;
                }),
            nullptr);
        g_signal_connect(GetConnectWidget(), "drag-begin",
                         G_CALLBACK(+[](GtkWidget*, GdkDragContext* context, gpointer value) {
                             auto& peer = *static_cast<NativePeer*>(value);
                             ++peer.sourceAttempts_;
                             peer.sourceStage_ = "begin";
                             peer.dragging_ = true;
                             peer.failed_ = false;
                             peer.failedResult_ = GTK_DRAG_RESULT_SUCCESS;
                             peer.deleted_ = false;
                             peer.operation_ = static_cast<GdkDragAction>(0);
                             peer.GetSelection(&peer.sourceStart_, &peer.sourceEnd_);
                             g_signal_connect(context, "drop-performed",
                                              G_CALLBACK(+[](GdkDragContext* context, guint, gpointer value) {
                                                  auto& peer = *static_cast<NativePeer*>(value);
                                                  peer.operation_ = gdk_drag_context_get_selected_action(context);
                                                  peer.sourceStage_ = "drop-performed";
                                              }),
                                              value);
                         }),
                         this);
        g_signal_connect(GetConnectWidget(), "drag-failed",
                         G_CALLBACK(+[](GtkWidget*, GdkDragContext*, GtkDragResult result, gpointer value) -> gboolean {
                             auto& peer = *static_cast<NativePeer*>(value);
                             peer.failed_ = true;
                             peer.failedResult_ = result;
                             peer.sourceStage_ = "failed";
                             return FALSE;
                         }),
                         this);
        g_signal_connect(GetConnectWidget(), "drag-data-delete",
                         G_CALLBACK(+[](GtkWidget*, GdkDragContext*, gpointer value) {
                             auto& peer = *static_cast<NativePeer*>(value);
                             peer.deleted_ = true;
                             peer.sourceStage_ = "delete";
                         }),
                         this);
        g_signal_connect(GetConnectWidget(), "drag-end", G_CALLBACK(+[](GtkWidget*, GdkDragContext*, gpointer value) {
                             auto& peer = *static_cast<NativePeer*>(value);
                             // GTK's Wayland source can omit drag-data-delete across native
                             // processes. This peer host owns successful move deletion just
                             // as its Windows OLE host does, after native acknowledgement.
                             if (!peer.failed_ && !peer.deleted_ && peer.operation_ == GDK_ACTION_MOVE &&
                                 GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default()))
                                 peer.Remove(peer.sourceStart_, peer.sourceEnd_);
                             peer.dragging_ = false;
                             peer.sourceStage_ = "end";
                         }),
                         this);
        g_signal_connect(GetConnectWidget(), "button-press-event",
                         G_CALLBACK(+[](GtkWidget*, GdkEventButton* event, gpointer value) -> gboolean {
                             auto& peer = *static_cast<NativePeer*>(value);
                             if (peer.files_.empty()) return FALSE;
                             peer.start_ = wxPoint(static_cast<int>(event->x), static_cast<int>(event->y));
                             peer.armed_ = event->button == 1;
                             return TRUE;
                         }),
                         this);
        g_signal_connect(GetConnectWidget(), "motion-notify-event",
                         G_CALLBACK(+[](GtkWidget* widget, GdkEventMotion* event, gpointer value) -> gboolean {
                             auto& peer = *static_cast<NativePeer*>(value);
                             if (peer.files_.empty()) return FALSE;
                             if (peer.armed_ && (event->state & GDK_BUTTON1_MASK) &&
                                 gtk_drag_check_threshold(widget, peer.start_.x, peer.start_.y,
                                                          static_cast<int>(event->x), static_cast<int>(event->y))) {
                                 peer.armed_ = false;
                                 auto* targets = gtk_target_list_new(nullptr, 0);
                                 gtk_target_list_add_uri_targets(targets, 1);
                                 gtk_target_list_add_text_targets(targets, 0);
                                 gtk_drag_begin_with_coordinates(widget, targets, GDK_ACTION_COPY, 1,
                                                                 reinterpret_cast<GdkEvent*>(event), -1, -1);
                                 gtk_target_list_unref(targets);
                             }
                             return TRUE;
                         }),
                         this);
        g_signal_connect(
            GetConnectWidget(), "drag-data-get",
            G_CALLBACK(+[](GtkWidget* widget, GdkDragContext*, GtkSelectionData* data, guint, guint, gpointer value) {
                auto& peer = *static_cast<NativePeer*>(value);
                if (peer.files_.empty()) {
                    if (peer.renderText) peer.renderText();
                    return;
                }
                if (gtk_selection_data_get_target(data) == gdk_atom_intern_static_string("text/uri-list")) {
                    std::vector<NativeUri> ownedUris;
                    std::vector<gchar*> uris;
                    ownedUris.reserve(peer.files_.size());
                    uris.reserve(peer.files_.size() + 1);
                    for (const auto& file : peer.files_) {
                        NativeUri uri(g_filename_to_uri(file.fn_str(), nullptr, nullptr), g_free);
                        uris.push_back(uri.get());
                        ownedUris.push_back(std::move(uri));
                    }
                    uris.push_back(nullptr);
                    gtk_selection_data_set_uris(data, uris.data());
                    std::fprintf(stderr, "native-file-offer: text/uri-list items=%zu\n", peer.files_.size());
                } else {
                    gtk_selection_data_set_text(data, "file offer text fallback", -1);
                }
                g_signal_stop_emission_by_name(widget, "drag-data-get");
            }),
            this);
#else
    explicit NativePeer(wxWindow* parent) : PeerWindow(parent, wxID_ANY) {
        SetBackgroundColour(*wxLIGHT_GREY);
        SetDropTarget(new Target(*this));
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& event) {
            ++sourcePresses_;
            start_ = event.GetPosition();
            armed_ = true;
            if (delayFirstPress) {
                delayFirstPress = false;
                constexpr int sourcePressDelayMilliseconds = 500;
                wxMilliSleep(sourcePressDelayMilliseconds);
            }
        });
        Bind(wxEVT_MOTION, [this](wxMouseEvent& event) {
            ++sourceMotions_;
            lastSourceMotion_ = event.GetPosition();
            lastSourceMotionLeftDown_ = event.LeftIsDown();
            if (!armed_ || !event.LeftIsDown() ||
                (std::abs(event.GetX() - start_.x) <= 4 && std::abs(event.GetY() - start_.y) <= 4))
                return;
            armed_ = false;
            dragging_ = true;
            ++sourceAttempts_;
            sourceStage_ = "begin";
            wxDataObjectComposite data;
            if (!files_.empty()) {
                auto* files = new wxFileDataObject;
                for (const auto& file : files_)
                    files->AddFile(file);
                data.Add(files, true);
                std::fprintf(stderr, "native-file-offer: CF_HDROP items=%zu\n", files_.size());
            }
            data.Add(new wxTextDataObject(value));
            wxDropSource source(this);
            source.SetData(data);
            result = source.DoDragDrop(files_.empty() ? wxDrag_DefaultMove : wxDrag_CopyOnly);
            if (result == wxDragMove) value.clear();
            if (changed) changed();
            dragging_ = false;
            sourceStage_ = "end";
        });
#endif
    }
    wxString value;
    bool delayFirstPress = false;
    wxDragResult result = wxDragNone;
    std::function<void()> changed;
#ifdef __WXGTK__
    std::function<void()> renderText;
#endif
    bool IsDragging() const { return dragging_; }
    void PrintSourceState(FILE* output = stderr) const {
        std::print(output, "Peer source stage={} attempts={:d} dragging={:d}", sourceStage_, sourceAttempts_,
                   dragging_);
#ifdef __WXGTK__
        std::print(output, " failed={:d} failed-result={:d} deleted={:d} native-action-mask={:d} selection={:d},{:d}",
                   failed_, static_cast<int>(failedResult_), deleted_, static_cast<unsigned int>(operation_),
                   sourceStart_, sourceEnd_);
#else
        std::fprintf(output, " native-result=%d", static_cast<int>(result));
        std::fprintf(output, " armed=%d presses=%u motions=%u press=%d,%d motion=%d,%d motion-left=%d files=%zu",
                     armed_, sourcePresses_, sourceMotions_, start_.x, start_.y, lastSourceMotion_.x,
                     lastSourceMotion_.y, lastSourceMotionLeftDown_, files_.size());
#endif
        const auto bounds = GetScreenRect();
        std::println(output, " screen-bounds={:d},{:d},{:d},{:d}", bounds.x, bounds.y, bounds.width, bounds.height);
    }
    void WaitForSource() const {
        // Failed native GTK drags can animate after pointer release. Observe
        // completion before starting another transfer from the same control.
        TestClock::StopWatch wait;
        while (dragging_ && wait.Time() < 3000)
            Wait(20);
        Require(!dragging_, "native peer source must finish the previous transfer");
    }
    wxString CurrentValue() const {
#ifdef __WXGTK__
        return GetValue();
#else
        return value;
#endif
    }
    void Assign(const wxString& text) {
        files_.clear();
        value = text;
#ifdef __WXGTK__
        ChangeValue(text);
        SetSelection(-1, -1);
#endif
    }
    void OfferFiles(const wxArrayString& files) {
        Assign("file offer text fallback");
        files_ = files;
    }

private:
    wxArrayString files_;
    bool dragging_ = false;
    unsigned int sourceAttempts_ = 0;
    const char* sourceStage_ = "idle";
#ifdef __WXMSW__
    unsigned int sourcePresses_ = 0;
    unsigned int sourceMotions_ = 0;
    wxPoint lastSourceMotion_;
    bool lastSourceMotionLeftDown_ = false;
#endif
#ifdef __WXGTK__
    bool failed_ = false;
    GtkDragResult failedResult_ = GTK_DRAG_RESULT_SUCCESS;
    bool deleted_ = false;
    GdkDragAction operation_ = static_cast<GdkDragAction>(0);
    long sourceStart_ = 0;
    long sourceEnd_ = 0;
#endif
    wxPoint start_;
    bool armed_ = false;
    class Target final : public wxTextDropTarget {
    public:
        explicit Target(NativePeer& peer) : peer_(peer) { SetDefaultAction(wxDragMove); }
        wxDragResult OnDragOver(wxCoord, wxCoord, wxDragResult action) override {
            return wxGetKeyState(WXK_CONTROL) ? wxDragCopy : action;
        }
        bool OnDropText(wxCoord, wxCoord, const wxString& text) override {
            peer_.value = text;
            if (peer_.changed) peer_.changed();
            return true;
        }

    private:
        NativePeer& peer_;
    };
};
// The Linux driver injects only into the private Xvfb/Weston output. Windows
// runs this native-input fixture on CI's desktop, never the shared local desktop.
void Drag([[maybe_unused]] wxFrame* frame, wxPoint from, wxPoint to, const wxString& modifier = {}, bool cancel = false,
          int pause = 200, const wxString& switchTo = {}, bool reject = false,
          [[maybe_unused]] long sourceProcess = 0) {
    wxString control;
    if (wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &control)) {
        static unsigned int gesture = 0;
        const auto identity = wxString::Format("%u", ++gesture);
#ifdef __WXGTK__
        PublishDragState(control + ".drag-phase", identity + ":start");
#endif
        std::println(stderr, "Native drag gesture={} from={:d},{:d} to={:d},{:d} modifier={} cancel={:d}",
                     identity.utf8_str().data(), from.x, from.y, to.x, to.y, modifier.utf8_str().data(), cancel);
        wxFFile request(control, "wb");
        const unsigned int action = reject ? 0 : modifier == "ctrl" ? 2 : 4;
        Require(request.Write(wxString::Format("drag:%d,%d,%d,%d,%s,%d,%d,%s,%s,%u", from.x, from.y, to.x, to.y,
                                               modifier, cancel, pause, switchTo, identity, action)),
                "publish private drag input");
        request.Close();
        WaitForDriver(control);
    }
#ifdef __WXMSW__
    else {
        from = frame->ClientToScreen(from);
        to = frame->ClientToScreen(to);
        auto native = [&](wxPoint point) { SetCursorPos(point.x, point.y); };
        auto key = [](WORD code, bool up) {
            INPUT input{};
            input.type = INPUT_KEYBOARD;
            input.ki.wVk = code;
            input.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
            Require(SendInput(1, &input, sizeof(input)) == 1, "send owned native drag modifier");
        };
        auto mouse = [](DWORD flags) {
            INPUT input{};
            input.type = INPUT_MOUSE;
            input.mi.dwFlags = flags;
            Require(SendInput(1, &input, sizeof(input)) == 1, "send owned native drag button");
        };
        const WORD code = modifier == "ctrl" ? VK_CONTROL : modifier == "shift" ? VK_SHIFT : 0;
        DWORD observedSourceProcess = 0;
        const auto sourceThread =
            GetWindowThreadProcessId(WindowFromPoint(POINT{from.x, from.y}), &observedSourceProcess);
        Require(!sourceProcess || observedSourceProcess == static_cast<DWORD>(sourceProcess),
                "native drag press must hit the owned source process");
        native(from);
        mouse(MOUSEEVENTF_LEFTDOWN);
        // Native input continues while the UI thread runs the OLE modal loop.
        std::atomic<bool> released = false;
        bool sourceStarted = !sourceProcess;
        GUITHREADINFO sourceState{sizeof(GUITHREADINFO)};
        std::jthread driver([&] {
            Sleep(150);
            native(from + wxPoint(10, 0));
            Sleep(200);
            if (sourceProcess) {
                constexpr int sourceReadyTimeoutMilliseconds = 3000;
                constexpr DWORD sourcePollMilliseconds = 10;
                TestClock::StopWatch wait;
                // The peer panel does not capture on press. Wait for OLE's
                // capture before raising another fullscreen window over it.
                while (!(sourceStarted = GetGUIThreadInfo(sourceThread, &sourceState) && sourceState.hwndCapture) &&
                       wait.Time() < sourceReadyTimeoutMilliseconds)
                    Sleep(sourcePollMilliseconds);
                if (!sourceStarted) {
                    mouse(MOUSEEVENTF_LEFTUP);
                    released = true;
                    return;
                }
            }
            if (code) key(code, false);
            if (!switchTo.empty()) {
                const auto target = FindWindowW(nullptr, ("wxnotepad stream drag " + switchTo).wc_str());
                SetForegroundWindow(target);
                Sleep(300);
            }
            native(to);
            Sleep(pause);
            if (cancel) key(VK_ESCAPE, false);
            mouse(MOUSEEVENTF_LEFTUP);
            released = true;
        });
        do {
            wxYield();
            if (!released) wxMilliSleep(10);
        } while (!released);
        driver.join();
        wxYield();
        // OLE chooses the action from the modifier state at Drop, after it
        // observes the button release. wxYield cannot return from the source's
        // synchronous mouse handler until DoDragDrop exits. Drain the released
        // input on this UI thread before releasing the modifier.
        if (code) {
            key(code, true);
            wxYield();
        }
        // Escape must also remain observable until QueryContinueDrag has
        // cancelled the native loop, including across the peer process.
        if (cancel) {
            key(VK_ESCAPE, true);
            wxYield();
        }
        if (!sourceStarted) {
            POINT cursor{};
            GetCursorPos(&cursor);
            std::fprintf(stderr,
                         "[DEBUG-343drop] source=%ld thread=%lu foreground=%p active=%p focus=%p capture=%p "
                         "flags=%lu from=%d,%d to=%d,%d cursor=%ld,%ld left=%d\n",
                         sourceProcess, sourceThread, GetForegroundWindow(), sourceState.hwndActive,
                         sourceState.hwndFocus, sourceState.hwndCapture, sourceState.flags, from.x, from.y, to.x, to.y,
                         cursor.x, cursor.y, (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
        }
        Require(sourceStarted, "native peer must enter OLE drag before switching to the drop target");
    }
#else
    else {
        throw std::runtime_error("native drag fixture requires the private display driver");
    }
#endif
}
void Front(const wxString& name) {
    wxString control;
    if (wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &control)) {
        wxFFile request(control, "wb");
        request.Write("front:wxnotepad stream drag " + name);
        request.Close();
        WaitForDriver(control);
    }
#ifdef __WXMSW__
    else {
        SetForegroundWindow(FindWindowW(nullptr, ("wxnotepad stream drag " + name).wc_str()));
        Wait(300);
    }
#endif
}
#ifdef __WXGTK__
wxPoint ClientOffset(wxWindow* window) {
    auto* widget = window->GetConnectWidget();
    int x = 0;
    int y = 0;
    Require(gtk_widget_translate_coordinates(widget, gtk_widget_get_toplevel(widget), 0, 0, &x, &y),
            "native widget must expose its offset inside the owned Wayland surface");
    return wxPoint(x, y);
}
#endif
class PeerProcess {
public:
    explicit PeerProcess(PeerDelay delay = PeerDelay::None)
        : directory(PrepareDirectory()),
          process(wxExecute("\"" + wxStandardPaths::Get().GetExecutablePath() + "\" " +
                                (delay == PeerDelay::Coordinates   ? "--peer-delayed-offset"
                                 : delay == PeerDelay::SourcePress ? "--peer-delayed-press"
                                                                   : "--peer") +
                                " \"" + directory + "\"",
                            wxEXEC_ASYNC)) {
        Require(process > 0, "start independent native drag peer process");
        TestClock::StopWatch wait;
        while (!wxFileExists(directory + "/ready") && wait.Time() < 5000)
            Wait(20);
        Require(wxFileExists(directory + "/ready"), "independent native peer must become ready");
    }
    PeerProcess(const PeerProcess&) = delete;
    PeerProcess& operator=(const PeerProcess&) = delete;
    ~PeerProcess() {
        wxFFile quit(directory + "/quit", "wb");
        quit.Close();
        TestClock::StopWatch wait;
        while (!wxFileExists(directory + "/done") && wait.Time() < 3000)
            Wait(20);
        if (!wxFileExists(directory + "/done")) wxKill(process, wxSIGTERM);
#ifdef __WXMSW__
        if (std::uncaught_exceptions()) {
            std::fprintf(stderr, "[DEBUG-343drop] peer shutdown-complete=%d final source state: ",
                         wxFileExists(directory + "/done"));
            try {
                PrintSourceState();
            } catch (const std::exception& error) {
                std::fprintf(stderr, "unavailable: %s\n", error.what());
            }
        }
#endif
        wxFileName::Rmdir(directory, wxPATH_RMDIR_RECURSIVE);
    }
    wxString Value() const {
        {
            wxFFile request(directory + "/read", "wb");
        }
        TestClock::StopWatch wait;
        while (wxFileExists(directory + "/read") && wait.Time() < 3000)
            Wait(20);
        Require(!wxFileExists(directory + "/read"), "native peer must report its current control value");
        wxFFile file(directory + "/value", "rb");
        wxString value;
        Require(file.IsOpened() && file.ReadAll(&value, wxConvUTF8), "read native peer's transferred bytes");
        return value;
    }
    void PrintSourceState() const {
        wxFFile file(directory + "/source-state", "rb");
        wxString state;
        if (file.IsOpened() && file.ReadAll(&state)) std::print(stderr, "{}", state.utf8_str().data());
    }
    void Seed(const wxString& text = wxString::FromUTF8("中😀\nline")) {
        wxFFile file(directory + "/seed", "wb");
        Require(file.Write(text, wxConvUTF8), "write native peer's next source text");
        file.Close();
        TestClock::StopWatch wait;
        while (wxFileExists(directory + "/seed") && wait.Time() < 3000)
            Wait(20);
        Require(!wxFileExists(directory + "/seed"), "peer must accept next Unicode source value");
    }
    void OfferFiles(const wxArrayString& paths) {
        const auto offer = directory + "/files";
        wxFFile file(offer + ".tmp", "wb");
        Require(file.Write(wxJoin(paths, '\n'), wxConvUTF8) && file.Close() && wxRenameFile(offer + ".tmp", offer),
                "publish peer's native file offer");
        TestClock::StopWatch wait;
        while (wxFileExists(directory + "/files") && wait.Time() < 3000)
            Wait(20);
        Require(!wxFileExists(directory + "/files"), "peer must accept native file offer");
    }
    wxString directory;
    long process;

private:
    static wxString PrepareDirectory() {
        const auto path = wxFileName::CreateTempFileName("wxnotepad-stream-peer-");
        wxRemoveFile(path);
        Require(wxMkdir(path), "create owned native peer IPC directory");
        return path;
    }
};
const wxPoint NativeWindowGrabOffset{100, 100};
const wxPoint NativePeerGrabDestination{950, 192};
void MoveNativeWindow(wxPoint from, wxPoint to) {
    wxString control;
    Require(wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &control), "move only an owned private-display window");
    {
        wxFFile request(control, "wb");
        Require(request.IsOpened() &&
                    request.Write(wxString::Format("move-peer:%d,%d,%d,%d", from.x, from.y, to.x, to.y)) &&
                    request.Close(),
                "publish the owned native window move");
    }
    WaitForDriver(control);
}
std::pair<wxPoint, wxPoint> WaylandOrigins(EditorControl* editor, const wxString& directory) {
    wxString control;
    Require(wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &control), "Wayland geometry requires the private driver");
    const auto response = wxFileName(control).GetPathWithSep() + "geometry";
    if (wxFileExists(response)) wxRemoveFile(response);
    {
        wxFFile request(control, "wb");
        request.Write("geometry");
    }
    TestClock::StopWatch wait;
    const auto offsetPath = directory + "/offset";
    while ((!wxFileExists(response) || !wxFileExists(offsetPath)) && wait.Time() < 5000)
        Wait(20);
    wxString positions;
    wxString offset;
    wxFFile geometry(response, "rb");
    wxFFile peerOffset(offsetPath, "rb");
    Require(geometry.IsOpened() && geometry.ReadAll(&positions) && peerOffset.IsOpened() && peerOffset.ReadAll(&offset),
            "read owned compositor positions and native peer widget offset");
    int mx, my, px, py, dx, dy;
    Require(std::sscanf(positions.utf8_str().data(), "%d,%d,%d,%d", &mx, &my, &px, &py) == 4 &&
                std::sscanf(offset.utf8_str().data(), "%d,%d", &dx, &dy) == 2,
            "owned native geometry must contain both window origins");
#ifdef __WXGTK__
    return {wxPoint(mx, my) + ClientOffset(editor), wxPoint(px + dx, py + dy)};
#else
    return {};
#endif
}
void SelfDrags(wxFrame* frame, EditorControl* editor) {
    using Scintilla::Message;
    NativePaint::Complete(editor);
    editor->Send(Message::SetXOffset, 0);
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("one two three"));
    editor->Send(Message::SetSel, 0, 3);
    editor->Send(Message::EmptyUndoBuffer);
    editor->Send(Message::SetSavePoint);
#ifdef __WXMSW__
    const auto owned = static_cast<HWND>(frame->GetHandle());
    const auto intended = static_cast<HWND>(editor->GetHandle());
    NativeFocus::Activate(owned, intended);
    Require(GetForegroundWindow() == owned && GetFocus() == intended,
            "native self drag requires the owned editor foreground and focus");
#endif
    Drag(frame, At(editor, 1), At(editor, 13));
    Require(Text(editor) == " two threeone", "native self drag must move stream text");
    editor->Send(Message::Undo);
    Require(Text(editor) == "one two three" && !editor->Send(Message::CanUndo) && !editor->Send(Message::GetModify),
            "native move must be one undo action returning to save point");
    std::puts("PASS: native stream move and one-step undo");
    editor->Send(Message::SetSel, 0, 3);
    Drag(frame, At(editor, 1), At(editor, 13), "ctrl");
    if (Text(editor) != "one two threeone") std::println(stderr, "Observed Ctrl drag text: <{}>", Text(editor).c_str());
    Require(Text(editor) == "one two threeone", "Ctrl native drag must copy stream text");
    editor->Send(Message::Undo);
    Require(Text(editor) == "one two three", "copy must undo in one action");
    editor->Send(Message::SetSel, 0, 3);
    Drag(frame, At(editor, 1), At(editor, 2));
    Require(Text(editor) == "one two three" && !editor->Send(Message::CanUndo),
            "moving inside the source selection must be a no-op");
    editor->Send(Message::SetSel, 0, 3);
    Drag(frame, At(editor, 1), At(editor, 13), {}, true);
    Require(Text(editor) == "one two three" && !editor->Send(Message::GetModify) &&
                editor->Send(Message::GetSelectionStart) == 0 && editor->Send(Message::GetSelectionEnd) == 3 &&
                !editor->HasCapture(),
            "cancelled native drag must preserve source text, selection, save point and release capture");
    std::puts("PASS: Ctrl copy, self-drop and cancelled drag");
}
void JoinedDropSelections(wxFrame* frame, EditorControl* editor) {
    using enum Scintilla::Message;
    const auto mode = editor->Send(GetEOLMode);
    for (const bool copy : {false, true}) {
        for (const bool leading : {false, true}) {
            const auto source = leading ? "ab\nmo\retc" : "ab\nmore\nlast";
            const auto expected =
                leading ? (copy ? "ab\nmo\r\nmoetc" : "ab\r\nmoetc") : (copy ? "ab\nmoreab\r\nlast" : "moreab\r\nlast");
            const auto start = copy ? 7 : 4;
            editor->Send(SetEOLMode, std::to_underlying(leading ? Scintilla::EndOfLine::Lf : Scintilla::EndOfLine::Cr));
            editor->Send(SetText, 0, reinterpret_cast<intptr_t>(source));
            editor->Send(EmptyUndoBuffer);
            editor->Send(SetSavePoint);
            editor->Send(SetSel, leading ? 2 : 0, leading ? 5 : 3);
            NativePaint::Complete(editor);
            Drag(frame, At(editor, leading ? 4 : 1), At(editor, leading ? 6 : 7), copy ? "ctrl" : "");
            const auto check = [&] {
                if (Text(editor) != expected) PrintBytes("drop next to line ending", Text(editor));
                Require(Text(editor) == expected, "self-drop converts just the selected line ending");
                Require(editor->Send(GetAnchor) == start && editor->Send(GetCurrentPos) == start + 2,
                        "the dropped selection excludes both halves of a newly joined CRLF");
            };
            check();
            editor->Send(Undo);
            Require(Text(editor) == source && !editor->Send(GetModify) && !editor->Send(CanUndo),
                    "one Undo restores the source and its line endings");
            editor->Send(Redo);
            check();
        }
    }
    editor->Send(SetEOLMode, mode);
}
void NativeByteDrags(wxFrame* frame, EditorControl* editor) {
    using Scintilla::Message;
    const NativeByteRanges before{{2, 4}};
    EditorCoreObservation::SetNativeText(*editor, "abé more", before);
    editor->Send(Message::EmptyUndoBuffer);
    editor->Send(Message::SetSavePoint);
    for (const bool copy : {false, true}) {
        editor->Send(Message::SetSel, 0, 4);
        NativePaint::Complete(editor);
        Drag(frame, At(editor, 1), At(editor, 9), copy ? "ctrl" : "");
        const auto after = copy ? NativeByteRanges{{2, 4}, {11, 13}} : NativeByteRanges{{7, 9}};
        Require(Text(editor) == (copy ? "abé moreabé" : " moreabé") && *editor->RawNativeBytes() == after,
                "native self-drag preserves the byte identity of moved or copied text");
        editor->Send(Message::Undo);
        Require(Text(editor) == "abé more" && *editor->RawNativeBytes() == before && !editor->Send(Message::CanUndo),
                "one Undo restores the native drag source");
        editor->Send(Message::Redo);
        Require(*editor->RawNativeBytes() == after, "Redo restores native drag ranges");
        editor->Send(Message::Undo);
    }

    const auto eol = editor->Send(Message::GetEOLMode);
    editor->Send(Message::SetEOLMode, static_cast<uintptr_t>(Scintilla::EndOfLine::CrLf));
    EditorCoreObservation::SetNativeText(*editor, "ab\nq\x{81}Z more", {{4, 5}});
    editor->Send(Message::EmptyUndoBuffer);
    editor->Send(Message::SetSel, 0, 6);
    NativePaint::Complete(editor);
    Drag(frame, At(editor, 1), At(editor, 11));
    Require(Text(editor) == " moreab\r\nq\x{81}Z" && *editor->RawNativeBytes() == NativeByteRanges{{10, 11}},
            "a self-drop keeps malformed bytes and adjusts their offsets for converted line endings");
    editor->Send(Message::Undo);
    Require(Text(editor) == "ab\nq\x{81}Z more" && *editor->RawNativeBytes() == NativeByteRanges{{4, 5}},
            "Undo restores the original line ending and malformed byte");
    // The native plain-text offer substitutes spaces for NULs. A drop
    // in the source editor must transfer the original bytes instead.
    using namespace std::string_view_literals;
    constexpr auto source = "ab\0c\nx\x{81}z tail"sv;
    constexpr auto inserted = "ab\0c\r\nx\x{81}z"sv;
    const NativeByteRanges original{{6, 7}};
    EditorCoreObservation::SetNativeText(*editor, source, original);
    editor->Send(Message::EmptyUndoBuffer);
    editor->Send(Message::SetSavePoint);
    bool retained = true;
    for (const bool copy : {false, true}) {
        editor->Send(Message::SetSel, 0, 8);
        NativePaint::Complete(editor);
        Drag(frame, At(editor, 1), At(editor, source.size()), copy ? "ctrl" : "");
        const auto expected = std::string(copy ? source : source.substr(8)).append(inserted);
        const auto ranges = copy ? NativeByteRanges{{6, 7}, {20, 21}} : NativeByteRanges{{12, 13}};
        if (Text(editor) != expected || *editor->RawNativeBytes() != ranges) {
            PrintBytes(copy ? "copied NUL" : "moved NUL", Text(editor));
            retained = false;
        }
        editor->Send(Message::Undo);
        Require(Text(editor) == source && *editor->RawNativeBytes() == original && !editor->Send(Message::GetModify),
                "Undo restores embedded NULs and native bytes after a self-drop");
    }
    Require(retained, "self-drop preserves embedded NULs through line-ending conversion");
    editor->Send(Message::SetEOLMode, eol);
}
void DropInsideCharacter(wxFrame* frame, EditorControl* editor, const std::string& character) {
    using enum Scintilla::Message;
    const auto width = static_cast<intptr_t>(character.size());
    const NativeByteRanges raw{{8, 8 + width}};
    const auto source = "ab more " + character + "!";
    EditorCoreObservation::SetNativeText(*editor, source, raw);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    for (const bool copy : {false, true}) {
        editor->Send(SetSel, 0, 2);
        NativePaint::Complete(editor);
        Drag(frame, At(editor, 1), At(editor, 9), copy ? "ctrl" : "");
        const auto expected = (copy ? "ab more " : " more ") + character + "ab!";
        const auto ranges = copy ? raw : NativeByteRanges{{6, 6 + width}};
        if (Text(editor) != expected) PrintBytes("native drop", Text(editor));
        Require(Text(editor) == expected && *editor->RawNativeBytes() == ranges,
                "drop inside a native character inserts after the entire character");
        editor->Send(Undo);
        Require(Text(editor) == source && *editor->RawNativeBytes() == raw && !editor->Send(CanUndo),
                "one Undo restores the source and native drop target");
        editor->Send(Redo);
        Require(Text(editor) == expected && *editor->RawNativeBytes() == ranges, "Redo preserves the native character");
        editor->Send(Undo);
    }
}
void NativeDropBoundary(wxFrame* frame, EditorControl* editor) {
    using enum Scintilla::Message;
    const TestFiles::TemporaryRoot directory;
    const auto path = directory.Path() / "drop.txt";
    TestFiles::WriteBytes(path, "seed");
    DocumentSession document(*editor);
    const EncodingChoice gb18030(FileEncoding::Gb18030, false, true);
    Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path), gb18030}).status == OpenStatus::Opened,
            "open GB18030 drag target");
    DropInsideCharacter(frame, editor, "\x94\x39\xfc\x36");
    const EncodingChoice gbk(FileEncoding::Gbk, false, true);
    Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path), gbk}).status == OpenStatus::Opened,
            "open GBK drag target");
    DropInsideCharacter(frame, editor, "\x81]");
    const std::string join = "ab\x81 more ]!";
    const NativeByteRanges marked{{2, 3}, {9, 10}};
    EditorCoreObservation::SetNativeText(*editor, join, marked);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    editor->Send(SetSel, 0, 3);
    NativePaint::Complete(editor);
    Drag(frame, At(editor, 1), At(editor, 9));
    const auto check = [&] {
        Require(Text(editor) == " more ab\x81]!" && *editor->RawNativeBytes() == NativeByteRanges{{8, 10}},
                "moving a lone lead byte next to a marked trail creates one GBK pair");
        Require(editor->Send(GetAnchor) == 6 && editor->Send(GetCurrentPos) == 8,
                "the new selection omits the unselected half of the joined GBK pair");
    };
    check();
    editor->Send(Undo);
    Require(Text(editor) == join && *editor->RawNativeBytes() == marked && !editor->Send(GetModify),
            "Undo restores the separate native bytes");
    editor->Send(Redo);
    check();
    editor->Send(Undo);
    Require(document.New().status == OpenStatus::Opened, "reset drag document");
}
void IncomingPeerDrags(wxFrame* frame, EditorControl* editor, NativePeer* peer) {
    using Scintilla::Message;
    peer->Assign(wxString::FromUTF8("中😀\nline"));
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("left right"));
    editor->Send(Message::EmptyUndoBuffer);
    editor->Send(Message::SetSavePoint);
    editor->Send(Message::SetReadOnly, 1);
    Drag(frame, wxPoint(810, 10), At(editor, 5), {}, false, 200, {}, true);
    peer->WaitForSource();
    peer->PrintSourceState();
    Require(Text(editor) == "left right" && peer->value == wxString::FromUTF8("中😀\nline") &&
                !editor->Send(Message::GetModify),
            "read-only drop must reject transfer and preserve native peer source");
    editor->Send(Message::SetReadOnly, 0);
    peer->Assign(wxString::FromUTF8("中😀\nline"));
#ifdef __WXGTK__
    // Process the threshold motion after the old driver's fixed
    // release window, before GTK initializes this native source.
    bool delayed = false;
    const auto delayHandler =
        g_signal_connect(peer->GetConnectWidget(), "motion-notify-event",
                         G_CALLBACK(+[](GtkWidget*, GdkEventMotion* event, gpointer value) -> gboolean {
                             auto& delayed = *static_cast<bool*>(value);
                             if (!delayed && (event->state & GDK_BUTTON1_MASK)) {
                                 delayed = true;
                                 g_usleep(600000);
                             }
                             return FALSE;
                         }),
                         &delayed);
#endif
    // Start at a distinct point within the selected text so two successive
    // presses cannot turn into a double-click on the source widget.
    Drag(frame, wxPoint(820, 10), At(editor, 5));
#ifdef __WXGTK__
    g_signal_handler_disconnect(peer->GetConnectWidget(), delayHandler);
    Require(delayed, "incoming native move must exercise slow source initialization");
#endif
    peer->WaitForSource();
    peer->PrintSourceState();
    if (Text(editor) != "left 中😀\r\nlineright" || !peer->value.empty()) {
        peer->PrintSourceState();
        PrintBytes("Incoming peer target", Text(editor));
        PrintBytes("Incoming peer recorded source", peer->value.ToStdString(wxConvUTF8));
        PrintBytes("Incoming peer native source", peer->CurrentValue().ToStdString(wxConvUTF8));
    }
    Require(Text(editor) == "left 中😀\r\nlineright" && peer->value.empty(),
            "native peer move must transfer Unicode and normalize multiline text");
    editor->Send(Message::Undo);
    Require(Text(editor) == "left right" && !editor->Send(Message::CanUndo) && !editor->Send(Message::GetModify),
            "native peer insertion must undo once to the save point");
    std::puts("PASS: read-only rejection and incoming Unicode/multiline native peer move");
}
#ifdef __WXGTK__
void DeferredPeerDrags(wxFrame* frame, EditorControl* editor, NativePeer* peer) {
    using enum Scintilla::Message;
    bool retained = true;
    for (const bool protect : {false, true}) {
        editor->Send(SetText, 0, reinterpret_cast<intptr_t>("left right"));
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        peer->Assign("source");
        bool rendered = false;
        peer->renderText = [&] {
            if (rendered) return;
            rendered = true;
            if (protect) {
                editor->Send(SetReadOnly, 1);
            } else {
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("next draft"));
                editor->Send(EmptyUndoBuffer);
                editor->Send(SetSavePoint);
            }
        };
        NativePaint::Complete(editor);
        Drag(frame, wxPoint(protect ? 820 : 810, 10), At(editor, 5));
        peer->WaitForSource();
        peer->renderText = {};
        Require(rendered, "peer rendered delayed text for the drop");
        if (Text(editor) != (protect ? "left right" : "next draft") || editor->Send(CanUndo) ||
            editor->Send(GetModify) || peer->CurrentValue() != "source") {
            peer->PrintSourceState();
            std::println(stderr, "drop on {} target: <{}> source: <{}>", protect ? "protected" : "replaced",
                         Text(editor), peer->CurrentValue().utf8_string());
            retained = false;
        }
        editor->Send(SetReadOnly, 0);
    }
    std::string contents = "left right";
    for (int i = 0; i < 100; ++i)
        contents.append("\nlower line");
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(contents.c_str()));
    editor->Send(SetFirstVisibleLine, 0);
    peer->Assign("source");
    bool scrolled = false;
    peer->renderText = [&] {
        editor->Send(SetFirstVisibleLine, 10);
        scrolled = editor->Send(GetFirstVisibleLine) == 10;
    };
    NativePaint::Complete(editor);
    Drag(frame, wxPoint(810, 10), At(editor, 5));
    peer->WaitForSource();
    peer->renderText = {};
    Require(scrolled && peer->CurrentValue().empty(), "GTK move completes after the viewport scrolls");
    const auto offset = Text(editor).find("source");
    if (offset != 5) std::println(stderr, "GTK dropped at byte {} instead of 5", offset);
    contents.insert(5, "source");
    Require(Text(editor) == contents, "scrolling during GTK transfer keeps the drop at the original byte position");

    // Exercise the editor as the source too. The selected action is still
    // Move after the receiver rejects the delayed text.
    peer->Hide();
    EditorControl receiver(frame);
    receiver.SetSize(800, 0, 600, 700);
    receiver.Send(SetText, 0, reinterpret_cast<intptr_t>("receiver"));
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>("one two"));
    editor->Send(SetSel, 0, 3);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    const auto protectReceiver =
        g_signal_connect(editor->GetConnectWidget(), "drag-data-get",
                         G_CALLBACK(+[](GtkWidget*, GdkDragContext*, GtkSelectionData*, guint, guint, gpointer value) {
                             static_cast<EditorControl*>(value)->Send(Scintilla::Message::SetReadOnly, 1);
                         }),
                         &receiver);
    NativePaint::Complete(&receiver);
    Drag(frame, At(editor, 1), wxPoint(850, 40));
    g_signal_handler_disconnect(editor->GetConnectWidget(), protectReceiver);
    Require(receiver.Send(GetReadOnly) && Text(&receiver) == "receiver", "receiver rejected delayed editor data");
    if (Text(editor) != "one two" || editor->Send(CanUndo) || editor->Send(GetModify)) {
        std::println(stderr, "editor deleted rejected text: <{}>", Text(editor));
        retained = false;
    }
    receiver.Hide();
    peer->Show();
    NativePaint::Complete(editor);
    Require(retained, "a stale or protected drop rejects the move and preserves the peer's text");
}
#endif

void OutgoingPeerDrags(wxFrame* frame, EditorControl* editor, NativePeer* peer) {
    using enum Scintilla::Message;
    peer->Assign({});
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>("中😀\r\nline tail"));
    editor->Send(SetSel, 0, 13);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    Drag(frame, At(editor, 3), wxPoint(850, 40));
    auto received = peer->value;
    received.Replace("\r\n", "\n");
    Require(Text(editor) == " tail" && received == wxString::FromUTF8("中😀\nline"),
            "completed native peer move must remove only the selected Unicode stream");
    editor->Send(Undo);
    Require(Text(editor) == "中😀\r\nline tail" && !editor->Send(GetModify),
            "external move deletion must undo once to the save point");
    editor->Send(SetSel, 0, 13);
    peer->Assign({});
    Drag(frame, At(editor, 3), wxPoint(850, 40), "ctrl");
    Require(Text(editor) == "中😀\r\nline tail" && !peer->value.empty() && !editor->Send(CanUndo),
            "completed native peer copy must preserve the source and its undo history");
    std::puts("PASS: outgoing native peer move/copy and source undo");
    editor->Send(SetReadOnly, 1);
    editor->Send(SetSel, 0, 13);
    peer->Assign({});
    Drag(frame, At(editor, 3), wxPoint(850, 40));
    Require(Text(editor) == "中😀\r\nline tail" && !peer->value.empty() && !editor->Send(CanUndo) &&
                !editor->Send(GetModify),
            "read-only source must retain its text and history after a completed native transfer");
    editor->Send(SetReadOnly, 0);
    std::puts("PASS: original read-only source retention");

    constexpr auto split = "a\r中xyz😀\nb";
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(split));
    editor->Send(SetSel, 10, 3);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    peer->Assign({});
    NativePaint::Complete(editor);
    Drag(frame, At(editor, 6), wxPoint(850, 40));
    Require(peer->value == wxString::FromUTF8("中xyz😀") && Text(editor) == "a\r\nb",
            "an external move transfers and deletes the same complete characters");
    Require(editor->Send(GetAnchor) == 3 && editor->Send(GetCurrentPos) == 3,
            "the outgoing move leaves the source caret after the joined CRLF");
    editor->Send(Undo);
    Require(Text(editor) == split && !editor->Send(CanUndo) && editor->Send(GetAnchor) == 10 &&
                editor->Send(GetCurrentPos) == 3,
            "Undo restores the exact partial drag selection");
    editor->Send(Redo);
    Require(Text(editor) == "a\r\nb" && editor->Send(GetCurrentPos) == 3,
            "Redo restores the corrected outgoing move caret");

    // Both OLE and GTK can dispatch other edits before a successful Move
    // returns. The current selection may no longer be the offered text.
    bool retained = true;
    for (const bool replaceDocument : {false, true}) {
        editor->Send(SetText, 0, reinterpret_cast<intptr_t>("one two"));
        editor->Send(SetSel, 0, 3);
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        peer->Assign({});
        bool changed = false;
        peer->changed = [&] {
            if (changed || peer->value.empty()) return;
            changed = true;
            if (replaceDocument) {
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("new doc"));
                editor->Send(SetSel, 0, 3);
                editor->Send(EmptyUndoBuffer);
                editor->Send(SetSavePoint);
            } else {
                editor->Send(SetSel, 4, 7);
            }
        };
        NativePaint::Complete(editor);
        Drag(frame, At(editor, 1), wxPoint(850, 40));
        peer->changed = {};
        Require(changed && peer->value == "one", "peer received the original selection during the nested edit");
        if (Text(editor) != (replaceDocument ? "new doc" : "one two") || editor->Send(CanUndo) ||
            editor->Send(GetModify) || editor->Send(GetSelectionStart) != (replaceDocument ? 0 : 4) ||
            editor->Send(GetSelectionEnd) != (replaceDocument ? 3 : 7)) {
            std::println(stderr, "move deleted a changed {}: {}", replaceDocument ? "document" : "selection",
                         Text(editor));
            retained = false;
        }
    }
    Require(retained, "an outgoing move cannot delete a new selection or a replacement document");
}
void DragScrollCancellation(wxFrame* frame, EditorControl* editor) {
    using enum Scintilla::Message;
    std::string lines;
    for (int index = 0; index < 120; ++index)
        lines += "line\r\n";
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(lines.c_str()));
    editor->Send(SetSel, 0, 4);
    Drag(frame, At(editor, 1), wxPoint(100, 690), {}, true, 1200);
    Require(editor->Send(GetFirstVisibleLine) > 0 && Text(editor) == lines,
            "native insertion feedback must scroll the viewport while cancellation preserves text");
    std::puts("PASS: insertion feedback scrolling and cancellation");
}
void IndependentOutgoingDrags(wxFrame* frame, EditorControl* editor, PeerProcess& independent, wxPoint editorOrigin,
                              wxPoint peerOrigin, bool wayland) {
    using enum Scintilla::Message;
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>("中😀\r\nline tail"));
    editor->Send(GotoPos, 0);
    editor->Send(SetSel, 0, 13);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    Drag(frame, At(editor, 3) + editorOrigin, peerOrigin + wxPoint(100, 100), {}, false, 300, wayland ? "" : "peer");
    auto transferred = independent.Value();
    transferred.Replace("\r\n", "\n");
    Require(Text(editor) == " tail" && transferred == wxString::FromUTF8("中😀\nline"),
            "separate native application must receive Unicode stream move before source deletion");
    if (!wayland) Front("main");
    editor->Send(Undo);
    Require(Text(editor) == "中😀\r\nline tail" && !editor->Send(GetModify),
            "inter-application move must undo source deletion once");
    independent.Seed({});
    editor->Send(SetSel, 0, 13);
    Drag(frame, At(editor, 3) + editorOrigin, peerOrigin + wxPoint(100, 100), "ctrl", false, 300,
         wayland ? "" : "peer");
    transferred = independent.Value();
    transferred.Replace("\r\n", "\n");
    Require(Text(editor) == "中😀\r\nline tail" && transferred == wxString::FromUTF8("中😀\nline") &&
                !editor->Send(CanUndo) && !editor->Send(GetModify),
            "separate native application's copy must preserve the editor source and history");
    if (!wayland) Front("main");
    independent.Seed({});
    editor->Send(SetSel, 0, 13);
    Drag(frame, At(editor, 3) + editorOrigin, peerOrigin + wxPoint(100, 100), {}, true, 300, wayland ? "" : "peer");
    const auto cancelledPeer = independent.Value();
    if (Text(editor) != "中😀\r\nline tail" || !cancelledPeer.empty() || editor->Send(CanUndo) ||
        editor->Send(GetModify) || editor->Send(GetSelectionStart) != 0 || editor->Send(GetSelectionEnd) != 13) {
        PrintBytes("Cancelled external drag source", Text(editor));
        PrintBytes("Cancelled external drag target", cancelledPeer.ToStdString(wxConvUTF8));
        std::println(stderr, "Cancelled source undo={:d} modified={:d} selection={:d},{:d}",
                     static_cast<long long>(editor->Send(CanUndo)), static_cast<long long>(editor->Send(GetModify)),
                     static_cast<long long>(editor->Send(GetSelectionStart)),
                     static_cast<long long>(editor->Send(GetSelectionEnd)));
    }
    Require(Text(editor) == "中😀\r\nline tail" && cancelledPeer.empty() && !editor->Send(CanUndo) &&
                !editor->Send(GetModify) && editor->Send(GetSelectionStart) == 0 && editor->Send(GetSelectionEnd) == 13,
            "cancelled inter-application drag must preserve source and leave the peer unchanged");
    std::puts("PASS: inter-application native copy and cancellation");
}
void IndependentIncomingDrag(wxFrame* frame, EditorControl* editor, PeerProcess& independent, wxPoint editorOrigin,
                             wxPoint peerOrigin, bool wayland) {
    using Scintilla::Message;
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("left right"));
    editor->Send(Message::GotoPos, 0);
    independent.Seed();
    if (!wayland) Front("peer");
    Drag(frame, peerOrigin + wxPoint(10, 10), At(editor, 5) + editorOrigin, {}, false, 300, wayland ? "" : "main");
    // The injected button release does not establish the other
    // process's native drag completion. Observe its acknowledgement first.
    const auto remainingSource = independent.Value();
    if (Text(editor) != "left 中😀\r\nlineright" || !remainingSource.empty()) {
        independent.PrintSourceState();
        PrintBytes("External peer move target", Text(editor));
        PrintBytes("External peer remaining source", remainingSource.ToStdString(wxConvUTF8));
    }
    Require(Text(editor) == "left 中😀\r\nlineright" && remainingSource.empty(),
            "separate native application's completed move must insert Unicode and remove its source");
    std::puts("PASS: inter-application Unicode/multiline native moves in both directions");
}
void IndependentProcessDrags(wxFrame* frame, EditorControl* editor) {
    using Scintilla::Message;
    wxString backend;
    const bool wayland = wxGetEnv("GDK_BACKEND", &backend) && backend == "wayland";
    if (wayland) {
        frame->ShowFullScreen(false);
        frame->SetClientSize(760, 700);
        editor->SetSize(0, 0, 760, 700);
        Wait(300);
    }
    PeerProcess independent;
    wxPoint editorOrigin;
    wxPoint peerOrigin;
    if (wayland) {
        auto origins = WaylandOrigins(editor, independent.directory);
        MoveNativeWindow(origins.second + NativeWindowGrabOffset, NativePeerGrabDestination);
        origins = WaylandOrigins(editor, independent.directory);
        editorOrigin = origins.first;
        peerOrigin = origins.second;
        Require(peerOrigin.x >= editorOrigin.x + editor->GetSize().x,
                "native compositor must leave both owned transfer clients visible");
        std::println(stderr, "Native client origins: editor={:d},{:d} peer={:d},{:d}", editorOrigin.x, editorOrigin.y,
                     peerOrigin.x, peerOrigin.y);
    } else
        Front("main");
    IndependentOutgoingDrags(frame, editor, independent, editorOrigin, peerOrigin, wayland);
    IndependentIncomingDrag(frame, editor, independent, editorOrigin, peerOrigin, wayland);
}
std::pair<wxPoint, wxPoint> ArrangeFileDropWindows(EditorFrame* frame, const PeerProcess& peer) {
    auto* editor = frame->Editor();
    auto origins = WaylandOrigins(editor, peer.directory);
    MoveNativeWindow(origins.second + NativeWindowGrabOffset, NativePeerGrabDestination);
    origins = WaylandOrigins(editor, peer.directory);
#ifdef __WXGTK__
    wxString overlap;
    if (wxGetEnv("WXNOTEPAD_FILE_DROP_OVERLAP", &overlap) && overlap == "1") {
        wxString control;
        NativeKeys::FocusEditor(frame, frame->GetTitle(), control);
        origins = WaylandOrigins(editor, peer.directory);
        // Recreate the CI failure: the editor's first drop point sits one pixel
        // outside the peer widget, covered by its native window decoration.
        const wxPoint coveredPoint{origins.second.x - 1, origins.second.y + NativeWindowGrabOffset.y};
        const auto dropPoint = At(editor, 0) + origins.first - editor->GetPosition();
        const auto grab = origins.first + NativeWindowGrabOffset;
        MoveNativeWindow(grab, grab + coveredPoint - dropPoint);
        Front("peer");
        origins = WaylandOrigins(editor, peer.directory);
        Require(At(editor, 0) + origins.first - editor->GetPosition() == coveredPoint,
                "overlap regression must place the drop point under the peer decoration");
    }
    // A compositor may initially place Main under the peer's decoration. Give
    // both native clients visible input areas before publishing any file drag.
    wxString control;
    NativeKeys::FocusEditor(frame, frame->GetTitle(), control);
    origins = WaylandOrigins(editor, peer.directory);
    const wxPoint mainSurfaceOrigin{20, 20};
    MoveNativeWindow(origins.first + NativeWindowGrabOffset,
                     mainSurfaceOrigin + ClientOffset(editor) + NativeWindowGrabOffset);
    Front("peer");
    origins = WaylandOrigins(editor, peer.directory);
    MoveNativeWindow(origins.second + NativeWindowGrabOffset, NativePeerGrabDestination);
    origins = WaylandOrigins(editor, peer.directory);
    Require(origins.second.x >= origins.first.x + editor->GetSize().x,
            "native file-drop windows must leave the editor and peer client visible");
#endif
    return origins;
}
void NativeFileDrop(EditorFrame* frame, PeerDelay delay = PeerDelay::None) {
    auto* editor = frame->Editor();
    const auto directory = TestFiles::TemporaryDirectory("wxnotepad-native-file-drop");
    std::filesystem::create_directory(directory);
#ifdef __WXMSW__
    const auto first = directory / std::filesystem::path(u8"native 中 %20.txt");
#else
    const auto first = directory / std::filesystem::path(u8"native 中 %20|keep.txt");
#endif
    const auto second = directory / "ignored.txt";
    TestFiles::WriteBytes(first, "native first file\n");
    TestFiles::WriteBytes(second, "ignored file\n");
    PeerProcess peer(delay);
    wxString backend;
    const bool wayland = wxGetEnv("GDK_BACKEND", &backend) && backend == "wayland";
    wxPoint editorOrigin;
    wxPoint peerOrigin;
    if (wayland) {
        const auto origins = ArrangeFileDropWindows(frame, peer);
        editorOrigin = origins.first - editor->GetPosition();
        peerOrigin = origins.second;
    }
    const auto drop = [&](const wxArrayString& files) {
        peer.OfferFiles(files);
        if (!wayland) Front("peer");
        Drag(frame, peerOrigin + wxPoint(10, 10), At(editor, 0) + editorOrigin, "ctrl", false, 300,
             wayland ? "" : "main", false, peer.process);
        peer.Value();
        peer.PrintSourceState();
    };
    editor->Send(Scintilla::Message::SetReadOnly, 1);
    drop({TestFiles::Filename(first), TestFiles::Filename(second)});
    Require(frame->DocumentPath() == TestFiles::Filename(first) && Text(editor) == "native first file\n" &&
                !editor->Send(Scintilla::Message::CanUndo) && TestFiles::Bytes(first) == "native first file\n" &&
                TestFiles::Bytes(second) == "ignored file\n",
            "native file-list offer must open exactly the first document instead of inserting fallback text");
    std::puts("PASS: independent native file-list plus text offer opens only the first Unicode/percent path");
    editor->Send(Scintilla::Message::SetReadOnly, 0);
    editor->Send(Scintilla::Message::AppendText, 7, reinterpret_cast<intptr_t>("pending"));
    NativeDialogs::FileCommandDriver cancelDirectory(NativeDialogs::FileDialogProfile::Open, wxID_CANCEL);
    drop({TestFiles::Filename(directory)});
    cancelDirectory.Stop();
    Require(cancelDirectory.choosers == 1 && cancelDirectory.prompts == 0 &&
                Text(editor) == "native first file\npending" && frame->DocumentPath() == TestFiles::Filename(first),
            "actual native directory offer must show its chooser before a dirty-document decision");
    NativeDialogs::FileCommandDriver cancelFile(NativeDialogs::FileDialogProfile::Open, wxID_CANCEL);
    drop({TestFiles::Filename(second)});
    cancelFile.Stop();
    Require(cancelFile.prompts == 1 && Text(editor) == "native first file\npending" &&
                TestFiles::Bytes(first) == "native first file\n",
            "actual native file offer Cancel must retain the live document and independent disk bytes");
    NativeDialogs::FileCommandDriver saveFile(NativeDialogs::FileDialogProfile::Open, wxID_YES);
    drop({TestFiles::Filename(second)});
    saveFile.Stop();
    Require(saveFile.prompts == 1 && Text(editor) == "ignored file\n" &&
                TestFiles::Bytes(first) == "native first file\npending" &&
                frame->DocumentPath() == TestFiles::Filename(second),
            "actual native file offer Save must write the original document before opening the next");
    std::puts("PASS: native directory chooser ordering and file Cancel/Save retain document and disk semantics");
    // Peer teardown pumps events; stop observing the fixture before deleting it.
    frame->SetFileWatchingOptions({FileWatchingMode::None});
    std::filesystem::remove_all(directory);
}
class DragApp final : public wxApp {
public:
    bool OnInit() override {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        {
            const std::unique_ptr<wxLog> previousLog(wxLog::SetActiveTarget(new wxLogStderr));
        }
#ifdef __WXGTK__
        if (wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &privateControl_)) ObserveNativeDrags(&privateControl_);
#endif
        if (argc == 2 && argv[1] == "--input-state-probe") return InitInputStateProbe();
        if (argc == 2 && (argv[1] == "--file-drop" || argv[1] == "--file-drop-delayed-source")) {
            const auto peerDelay = argv[1] == "--file-drop-delayed-source" ? PeerDelay::SourcePress : PeerDelay::None;
            return InitFileDrop(peerDelay);
        }
        if (argc == 2 && argv[1] == "--geometry-probe") {
            wxString backend;
            if (!wxGetEnv("GDK_BACKEND", &backend) || backend != "wayland") {
                std::puts("SKIP: peer geometry readiness requires the private Wayland driver");
                result_ = 77;
                CallAfter([this] { ExitMainLoop(); });
                return true;
            }
            return InitGeometryProbe();
        }
        const bool delayOffset = argc == 3 && argv[1] == "--peer-delayed-offset";
        const bool delayPress = argc == 3 && argv[1] == "--peer-delayed-press";
        if (argc == 3 && (argv[1] == "--peer" || delayOffset || delayPress)) {
            return InitPeer(argv[2], delayOffset, delayPress);
        }
        return InitMainDrags();
    }
    int OnExit() override { return result_; }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }

private:
    bool InitFileDrop(PeerDelay peerDelay) {
        auto* frame = new EditorFrame;
        frame->SetTitle("wxnotepad stream drag main");
        frame->Bind(wxEVT_IDLE, [frame](wxIdleEvent& event) {
            frame->SetTitle("wxnotepad stream drag main");
            event.Skip();
        });
        wxString backend;
        if (wxGetEnv("GDK_BACKEND", &backend) && backend == "wayland") {
            frame->SetClientSize(760, 700);
            frame->Show();
        } else
            frame->ShowFullScreen(true);
        CallAfter([this, frame, peerDelay] {
            try {
                NativeFileDrop(frame, peerDelay);
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
            }
            frame->Destroy();
            ExitMainLoop();
        });
        return true;
    }

    bool InitMainDrags() {
        auto* frame = new wxFrame(nullptr, wxID_ANY, "wxnotepad stream drag main");
        auto* editor = new EditorControl(frame);
        auto* peer = new NativePeer(frame);
        editor->SetLineNumbersVisible(false);
        frame->ShowFullScreen(true);
        editor->SetSize(0, 0, 760, 700);
        peer->SetSize(800, 0, 600, 700);
        auto run = [this, frame, editor, peer](bool ready) {
            try {
                Require(ready, "owned drag surface must be ready for native input");
                // Keep the cancelled self-drag immediately before the peer's
                // read-only drop. On Wayland a preceding successful move can
                // still report its action during the rejection handshake.
                SelfDrags(frame, editor);
                IncomingPeerDrags(frame, editor, peer);
#ifdef __WXGTK__
                DeferredPeerDrags(frame, editor, peer);
#endif
                OutgoingPeerDrags(frame, editor, peer);
                JoinedDropSelections(frame, editor);
                NativeByteDrags(frame, editor);
                NativeDropBoundary(frame, editor);
                DragScrollCancellation(frame, editor);
                IndependentProcessDrags(frame, editor);
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
            }
            frame->Destroy();
            ExitMainLoop();
        };
#ifdef __WXGTK__
        NativeKeys::AfterPresentation(frame, std::move(run));
#else
        CallAfter([run = std::move(run)] { run(true); });
#endif
        return true;
    }

    bool InitPeer(const wxString& directory, bool delayOffset, bool delayPress) {
        auto* frame = new wxFrame(nullptr, wxID_ANY, "wxnotepad stream drag peer");
        auto* peer = new NativePeer(frame);
        peer->delayFirstPress = delayPress;
        peer->changed = [peer, directory] {
            wxFFile value(directory + "/value", "wb");
            value.Write(peer->CurrentValue(), wxConvUTF8);
        };
        wxString backend;
        if (wxGetEnv("GDK_BACKEND", &backend) && backend == "wayland") {
            frame->SetClientSize(600, 700);
            frame->Show();
        } else
            frame->ShowFullScreen(true);
        timer_.SetOwner(this);
        offsetDelay_.Start();
        Bind(wxEVT_TIMER, [this, frame, peer, directory, delayOffset](wxTimerEvent&) {
            UpdatePeer(frame, peer, directory, delayOffset);
        });
        timer_.Start(30);
        CallAfter([frame, peer, directory] {
            frame->Raise();
            peer->SetFocus();
            peer->changed();
            wxFFile ready(directory + "/ready", "wb");
        });
        return true;
    }

    bool InitInputStateProbe() {
        auto* frame = new wxFrame(nullptr, wxID_ANY, "wxnotepad stream drag main");
        frame->Show();
        CallAfter([this, frame] {
            try {
                wxString control;
                Require(wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &control),
                        "native request snapshot requires the private driver");
                const wxString command = "front:wxnotepad stream drag main";
                const wxString prepared = control + ".snapshot.tmp";
                {
                    wxFFile request(prepared, "wb");
                    Require(request.Write(command) && request.Close(), "prepare native request snapshot probe");
                }
                wxFFile snapshot(prepared, "rb");
                Require(snapshot.IsOpened(), "open pending native request snapshot");
                Require(wxRenameFile(prepared, control, true), "publish native request snapshot probe");
                WaitForDriver(control);
                wxString observed;
                Require(snapshot.ReadAll(&observed) && observed == command,
                        "driver acknowledgement must preserve an already opened request snapshot");
                std::puts("PASS: native input acknowledgement preserves an open request snapshot");
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
            }
            frame->Destroy();
            ExitMainLoop();
        });
        return true;
    }

    void UpdatePeer(wxFrame* frame, NativePeer* peer, const wxString& directory, bool delayOffset) {
#ifdef __WXGTK__
        if (!delayOffset || offsetDelay_.Time() >= 1500) {
            const auto origin = ClientOffset(peer);
            wxFFile offset(directory + "/offset.tmp", "wb");
            Require(offset.IsOpened() && offset.Write(wxString::Format("%d,%d", origin.x, origin.y)),
                    "write native peer widget coordinates");
            Require(offset.Close() && wxRenameFile(directory + "/offset.tmp", directory + "/offset", true),
                    "publish complete native peer widget coordinates");
        }
#endif
        if (wxFileExists(directory + "/quit")) {
            timer_.Stop();
#ifdef __WXMSW__
            {
                wxFFile state(directory + "/source-state", "wb");
                if (state.IsOpened()) peer->PrintSourceState(state.fp());
            }
#endif
            wxFFile done(directory + "/done", "wb");
            frame->Destroy();
            ExitMainLoop();
        } else if (wxFileExists(directory + "/files") && !peer->IsDragging()) {
            wxFFile source(directory + "/files", "rb");
            wxString paths;
            Require(source.ReadAll(&paths, wxConvUTF8), "read peer's native file offer");
            source.Close();
            peer->OfferFiles(wxSplit(paths, '\n'));
            wxRemoveFile(directory + "/files");
        } else if (wxFileExists(directory + "/seed") && !peer->IsDragging()) {
            wxFFile source(directory + "/seed", "rb");
            wxString text;
            Require(source.ReadAll(&text, wxConvUTF8), "read peer's requested source text");
            source.Close();
            peer->Assign(text);
            peer->changed();
            wxRemoveFile(directory + "/seed");
        } else if (wxFileExists(directory + "/read") && !peer->IsDragging()) {
            peer->changed();
            {
                wxFFile state(directory + "/source-state", "wb");
                Require(state.IsOpened(), "open native peer source diagnostics");
                peer->PrintSourceState(state.fp());
            }
            wxRemoveFile(directory + "/read");
        }
    }

    bool InitGeometryProbe() {
        auto* frame = new wxFrame(nullptr, wxID_ANY, "wxnotepad stream drag main");
        auto* editor = new EditorControl(frame);
        frame->SetClientSize(760, 700);
        frame->Show();
        CallAfter([this, frame, editor] {
            try {
                PeerProcess peer(PeerDelay::Coordinates);
                WaylandOrigins(editor, peer.directory);
                std::puts("PASS: native peer geometry waits for delayed coordinate publication");
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
            }
            frame->Destroy();
            ExitMainLoop();
        });
        return true;
    }

    wxTimer timer_;
    wxString privateControl_;
    TestClock::StopWatch offsetDelay_;
    int result_ = 0;
};
} // namespace
wxIMPLEMENT_APP(DragApp);
