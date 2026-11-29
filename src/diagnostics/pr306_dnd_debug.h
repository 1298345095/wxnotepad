// Temporary PR 306 observation probe. Remove after diagnosis.
#pragma once

#ifdef __WXGTK__
#include <gtk/gtk.h>
#include <wx/utils.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace Pr306DndDebug {
inline bool Enabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("WXNOTEPAD_DEBUG_DND");
        return value && std::strcmp(value, "1") == 0;
    }();
    return enabled;
}

inline void Log(const char* event, GtkWidget* widget, GdkDragContext* context, const char* format, ...) {
    if (!Enabled()) return;
    char details[768];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(details, sizeof(details), format, arguments);
    va_end(arguments);
    auto* top = widget ? gtk_widget_get_toplevel(widget) : nullptr;
    const char* title = top && GTK_IS_WINDOW(top) ? gtk_window_get_title(GTK_WINDOW(top)) : "";
    std::fprintf(stderr,
                 "[DEBUG-pr306-dnd] mono_us=%lld pid=%ld event=%s widget=%p type=%s top=%p title=%s "
                 "context=%p source=%p dest=%p allowed=%u suggested=%u selected=%u %s\n",
                 static_cast<long long>(g_get_monotonic_time()), static_cast<long>(wxGetProcessId()), event,
                 static_cast<void*>(widget), widget ? G_OBJECT_TYPE_NAME(widget) : "-", static_cast<void*>(top),
                 title ? title : "", static_cast<void*>(context),
                 context ? static_cast<void*>(gdk_drag_context_get_source_window(context)) : nullptr,
                 context ? static_cast<void*>(gdk_drag_context_get_dest_window(context)) : nullptr,
                 context ? static_cast<unsigned int>(gdk_drag_context_get_actions(context)) : 0,
                 context ? static_cast<unsigned int>(gdk_drag_context_get_suggested_action(context)) : 0,
                 context ? static_cast<unsigned int>(gdk_drag_context_get_selected_action(context)) : 0, details);
}

inline void Data(const char* event, GtkWidget* widget, GdkDragContext* context, GtkSelectionData* data) {
    if (!Enabled()) return;
    auto* target = gdk_atom_name(gtk_selection_data_get_target(data));
    Log(event, widget, context, "mime=%s length=%d format=%d", target ? target : "<none>",
        gtk_selection_data_get_length(data), gtk_selection_data_get_format(data));
    g_free(target);
}
} // namespace Pr306DndDebug
#endif
