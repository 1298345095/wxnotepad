#include "editor/platform/gtk_drag_drop.h"

#ifdef __WXGTK__
#include <wx/window.h>
#include <wx/utils.h>
#include <gtk/gtk.h>
#include <gdk/gdkwayland.h>
#include <new>
#include <array>
#include <string>
#include <utility>

namespace {
constexpr auto DropPositionKey = "wxnotepad-drop-position";

GdkAtom FileTarget() {
    return gdk_atom_intern_static_string("text/uri-list");
}
bool OffersFiles(GdkDragContext* context) {
    return g_list_find(gdk_drag_context_list_targets(context), FileTarget()) != nullptr;
}
GdkAtom Target(GtkWidget* widget, GdkDragContext* context) {
    return OffersFiles(context) ? FileTarget() : gtk_drag_dest_find_target(widget, context, nullptr);
}
GdkDragAction DragAction(GdkDragContext* context, bool readOnly) {
    const auto allowed = gdk_drag_context_get_actions(context);
    if (OffersFiles(context)) return static_cast<GdkDragAction>(allowed & GDK_ACTION_COPY);
    if (readOnly) return static_cast<GdkDragAction>(0);
    if (wxGetKeyState(WXK_CONTROL) && (allowed & GDK_ACTION_COPY)) return GDK_ACTION_COPY;
    if (allowed & GDK_ACTION_MOVE) return GDK_ACTION_MOVE;
    return static_cast<GdkDragAction>(allowed & GDK_ACTION_COPY);
}
} // namespace

struct GtkTextDragDrop::Transfer {
    std::string text;
    bool finished = false;
    bool failed = false;
    GdkDragAction operation = static_cast<GdkDragAction>(0);
    wxDragResult result = wxDragNone;
    GdkDragContext* context = nullptr;
    void Cancel() {
        failed = true;
        finished = true;
        if (context) gtk_drag_cancel(context);
    }
};

GtkTextDragDrop::GtkTextDragDrop(wxWindow& window, Callbacks callbacks)
    : window_(window), callbacks_(std::move(callbacks)) {
    auto* widget = window_.GetConnectWidget();
    gtk_drag_dest_set(widget, static_cast<GtkDestDefaults>(0), nullptr, 0,
                      static_cast<GdkDragAction>(GDK_ACTION_COPY | GDK_ACTION_MOVE));
    auto* targets = gtk_target_list_new(nullptr, 0);
    gtk_target_list_add_uri_targets(targets, 1);
    gtk_target_list_add_text_targets(targets, 0);
    gtk_drag_dest_set_target_list(widget, targets);
    gtk_target_list_unref(targets);
    g_signal_connect(widget, "drag-motion",
                     G_CALLBACK(+[](GtkWidget* widget, GdkDragContext* context, gint x, gint y, guint time,
                                    gpointer value) -> gboolean {
                         auto& editor = *static_cast<GtkTextDragDrop*>(value);
                         auto action = DragAction(context, editor.callbacks_.readOnly());
                         if (Target(widget, context) == GDK_NONE) action = static_cast<GdkDragAction>(0);
                         if (action && !OffersFiles(context)) {
                             if (!editor.callbacks_.showFeedback(x, y)) {
                                 action = static_cast<GdkDragAction>(0);
                                 editor.callbacks_.clearFeedback();
                             }
                         } else {
                             editor.callbacks_.clearFeedback();
                         }
                         gdk_drag_status(context, action, time);
                         return TRUE;
                     }),
                     this);
    g_signal_connect(widget, "drag-leave", G_CALLBACK(+[](GtkWidget*, GdkDragContext*, guint, gpointer value) {
                         static_cast<GtkTextDragDrop*>(value)->callbacks_.clearFeedback();
                     }),
                     this);
    g_signal_connect(widget, "drag-drop",
                     G_CALLBACK(+[](GtkWidget* widget, GdkDragContext* context, gint x, gint y, guint time,
                                    gpointer value) -> gboolean {
                         auto& editor = *static_cast<GtkTextDragDrop*>(value);
                         const auto target = Target(widget, context);
                         if (!DragAction(context, editor.callbacks_.readOnly()) || target == GDK_NONE) {
                             editor.callbacks_.clearFeedback();
                             gtk_drag_finish(context, FALSE, FALSE, time);
                             return TRUE;
                         }
                         // Keep the release position with its own transfer, even if
                         // another drop starts before delivery.
                         if (target != FileTarget()) {
                             const auto position = editor.callbacks_.captureDrop(x, y);
                             auto* saved = position ? new (std::nothrow) TextDropPosition(*position) : nullptr;
                             if (!saved) {
                                 editor.callbacks_.clearFeedback();
                                 gtk_drag_finish(context, FALSE, FALSE, time);
                                 return TRUE;
                             }
                             g_object_set_data_full(
                                 G_OBJECT(context), DropPositionKey, saved,
                                 +[](gpointer value) { delete static_cast<TextDropPosition*>(value); });
                         }
                         gtk_drag_get_data(widget, context, target, time);
                         return TRUE;
                     }),
                     this);
    g_signal_connect(
        widget, "drag-data-received",
        G_CALLBACK(+[](GtkWidget*, GdkDragContext* context, gint, gint, GtkSelectionData* data, guint, guint time,
                       gpointer value) {
            auto& editor = *static_cast<GtkTextDragDrop*>(value);
            editor.callbacks_.clearFeedback();
            if (gtk_selection_data_get_target(data) == FileTarget()) {
                auto** uris = gtk_selection_data_get_uris(data);
                auto* filename = uris && uris[0] ? g_filename_from_uri(uris[0], nullptr, nullptr) : nullptr;
                const bool accepted = filename != nullptr;
                if (accepted) editor.callbacks_.dropFile(wxConvFileName->cMB2WX(filename));
                g_free(filename);
                g_strfreev(uris);
                gtk_drag_finish(context, accepted, FALSE, time);
                return;
            }
            auto* text = gtk_selection_data_get_text(data);
            const auto action = gdk_drag_context_get_selected_action(context);
            const auto* position =
                static_cast<const TextDropPosition*>(g_object_get_data(G_OBJECT(context), DropPositionKey));
            bool accepted = text && *text && position && (action == GDK_ACTION_COPY || action == GDK_ACTION_MOVE);
            if (accepted) {
                accepted = editor.callbacks_.dropText(*position, reinterpret_cast<const char*>(text),
                                                      action == GDK_ACTION_MOVE);
            }
            g_free(text);
            // Native GTK peers rely on the delete request after a successful
            // move; the original core handles deletion for our own source.
            gtk_drag_finish(context, accepted, accepted && action == GDK_ACTION_MOVE, time);
        }),
        this);
}

GtkTextDragDrop::~GtkTextDragDrop() {
    g_signal_handlers_disconnect_by_data(window_.GetConnectWidget(), this);
    if (const auto transfer = transfer_.lock()) transfer->Cancel();
    gtk_drag_dest_unset(window_.GetConnectWidget());
}

wxDragResult GtkTextDragDrop::Start(std::string_view text) {
    // Native dispatch can destroy the source control. Keep the transfer and
    // its payload independent of that control until this nested call returns.
    const auto transfer = std::make_shared<Transfer>(std::string(text));
    transfer_ = transfer;
    auto* widget = window_.GetConnectWidget();
    g_object_ref(widget);
    const auto dataHandler = g_signal_connect(
        widget, "drag-data-get",
        G_CALLBACK(+[](GtkWidget*, GdkDragContext*, GtkSelectionData* data, guint, guint, gpointer value) {
            const auto& transfer = *static_cast<Transfer*>(value);
            gtk_selection_data_set_text(data, transfer.text.data(), static_cast<gint>(transfer.text.size()));
        }),
        transfer.get());
    const auto endHandler =
        g_signal_connect(widget, "drag-end", G_CALLBACK(+[](GtkWidget*, GdkDragContext* context, gpointer value) {
                             auto& transfer = *static_cast<Transfer*>(value);
                             // X11 can finish a rejected Move without drag-failed.
                             // Wayland reports rejection via drag-failed and does not
                             // set the X11 drop-success flag even for successful moves.
                             if (!transfer.failed && (GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default()) ||
                                                      gdk_drag_drop_succeeded(context))) {
                                 const auto action = transfer.operation ? transfer.operation
                                                                        : gdk_drag_context_get_selected_action(context);
                                 if (action == GDK_ACTION_MOVE)
                                     transfer.result = wxDragMove;
                                 else if (action == GDK_ACTION_COPY)
                                     transfer.result = wxDragCopy;
                             }
                             transfer.finished = true;
                         }),
                         transfer.get());
    const auto failedHandler = g_signal_connect(
        widget, "drag-failed", G_CALLBACK(+[](GtkWidget*, GdkDragContext*, GtkDragResult, gpointer value) -> gboolean {
            static_cast<Transfer*>(value)->failed = true;
            return FALSE;
        }),
        transfer.get());
    auto* targets = gtk_target_list_new(nullptr, 0);
    gtk_target_list_add_text_targets(targets, 0);
    auto* event = gtk_get_current_event();
    const auto context = gtk_drag_begin_with_coordinates(
        widget, targets, static_cast<GdkDragAction>(GDK_ACTION_COPY | GDK_ACTION_MOVE), 1, event, -1, -1);
    if (event) gdk_event_free(event);
    gtk_target_list_unref(targets);
    if (context) {
        g_object_ref(context);
        transfer->context = context;
        if (transfer->failed) gtk_drag_cancel(context);
        const auto dropHandler =
            g_signal_connect(context, "drop-performed", G_CALLBACK(+[](GdkDragContext* context, guint, gpointer value) {
                                 static_cast<Transfer*>(value)->operation =
                                     gdk_drag_context_get_selected_action(context);
                             }),
                             transfer.get());
        while (!transfer->finished)
            gtk_main_iteration();
        g_signal_handler_disconnect(context, dropHandler);
        transfer->context = nullptr;
        g_object_unref(context);
    }
    // gtk_widget_destroy can already have removed the source handlers while
    // the retained native object is still alive for this call's cleanup.
    for (const auto handler : std::array{dataHandler, endHandler, failedHandler})
        if (g_signal_handler_is_connected(widget, handler)) g_signal_handler_disconnect(widget, handler);
    g_object_unref(widget);
    return transfer->result;
}
#endif
