#include "app/tray_icon.h"
#include "app/app_icon.h"
#include "app/window_routing.h"
#include <wx/bmpbndl.h>
#include <wx/bitmap.h>
#include <wx/image.h>
#include <wx/menu.h>
#include <wx/translation.h>
#include <utility>
#include <vector>
#include <string_view>
#ifdef __WXMSW__
#include <wx/taskbar.h>
#else
#include <gio/gio.h>
#endif

#ifdef __WXMSW__
struct ApplicationTrayIcon::Impl final : wxTaskBarIcon {
    std::function<void()> restore;
    std::function<void()> exit;
    std::unique_ptr<wxMenu> menu = std::make_unique<wxMenu>();
    const wxBitmapBundle artwork = wxBitmapBundle::FromIconBundle(ApplicationIcons());
    Impl(std::function<void()> action, std::function<void()> close)
        : restore(std::move(action)), exit(std::move(close)) {
        // TRANSLATORS: Original IDM_TRAY_RESTORE; the tray's first action.
        menu->Append(wxID_OPEN, _("&Open wxnotepad"));
        menu->AppendSeparator();
        menu->Append(wxID_EXIT, _("E&xit wxnotepad"));
        Bind(wxEVT_TASKBAR_LEFT_UP, [this](wxTaskBarIconEvent&) { restore(); });
        Bind(wxEVT_MENU, [this](wxCommandEvent&) { restore(); }, wxID_OPEN);
        Bind(wxEVT_MENU, [this](wxCommandEvent&) { exit(); }, wxID_EXIT);
    }
    wxMenu* GetPopupMenu() override { return menu.get(); }
    void Publish(const wxString& title, std::function<void(bool)> completed) {
        completed(artwork.IsOk() && SetIcon(artwork, title));
    }
    void UpdateTitle(const wxString& title) { SetIcon(artwork, title); }
};
#else
namespace {
constexpr auto Watcher = "org.kde.StatusNotifierWatcher";
constexpr auto WatcherPath = "/StatusNotifierWatcher";
constexpr std::string_view HostNamePrefix = "org.kde.StatusNotifierHost";
constexpr auto ItemPath = "/StatusNotifierItem";
constexpr auto ItemInterface = "org.kde.StatusNotifierItem";
constexpr auto MenuPath = "/MenuBar";
constexpr auto MenuInterface = "com.canonical.dbusmenu";
enum class TrayAction { Root, Restore, Separator, Exit };
constexpr int WatcherTimeoutMilliseconds = 1000;
using Variant = std::unique_ptr<GVariant, decltype(&g_variant_unref)>;
constexpr auto ItemXml = R"xml(<node><interface name="org.kde.StatusNotifierItem">
<property name="Category" type="s" access="read"/>
<property name="Id" type="s" access="read"/>
<property name="Title" type="s" access="read"/>
<property name="Status" type="s" access="read"/>
<property name="WindowId" type="u" access="read"/>
<property name="IconName" type="s" access="read"/>
<property name="IconPixmap" type="a(iiay)" access="read"/>
<property name="ItemIsMenu" type="b" access="read"/>
<property name="Menu" type="o" access="read"/>
<property name="ToolTip" type="(sa(iiay)ss)" access="read"/>
<method name="Activate"><arg type="i" direction="in"/><arg type="i" direction="in"/></method>
<method name="SecondaryActivate"><arg type="i" direction="in"/><arg type="i" direction="in"/></method>
<method name="ProvideXdgActivationToken"><arg type="s" direction="in"/></method>
<signal name="NewTitle"/><signal name="NewToolTip"/>
</interface></node>)xml";
constexpr auto MenuXml = R"xml(<node><interface name="com.canonical.dbusmenu">
<property name="Version" type="u" access="read"/>
<property name="Status" type="s" access="read"/>
<property name="TextDirection" type="s" access="read"/>
<property name="IconThemePath" type="as" access="read"/>
<method name="GetLayout"><arg type="i" direction="in"/><arg type="i" direction="in"/><arg type="as" direction="in"/>
<arg type="u" direction="out"/><arg type="(ia{sv}av)" direction="out"/></method>
<method name="GetGroupProperties"><arg type="ai" direction="in"/><arg type="as" direction="in"/>
<arg type="a(ia{sv})" direction="out"/></method>
<method name="GetProperty"><arg type="i" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="out"/></method>
<method name="Event"><arg type="i" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="in"/><arg type="u" direction="in"/></method>
<method name="AboutToShow"><arg type="i" direction="in"/><arg type="b" direction="out"/></method>
<signal name="LayoutUpdated"><arg type="u"/><arg type="i"/></signal>
</interface></node>)xml";

GVariant* MenuProperties(int id, GVariant* requested) {
    GVariantBuilder properties;
    g_variant_builder_init(&properties, G_VARIANT_TYPE("a{sv}"));
    const auto append = [&](const char* name, GVariant* value) {
        bool include = !requested || !g_variant_n_children(requested);
        if (!include) {
            GVariantIter names;
            g_variant_iter_init(&names, requested);
            const char* wanted = nullptr;
            while (g_variant_iter_next(&names, "&s", &wanted))
                include |= std::string_view(wanted) == name;
        }
        if (include)
            g_variant_builder_add(&properties, "{sv}", name, value);
        else {
            g_variant_ref_sink(value);
            g_variant_unref(value);
        }
    };
    const auto action = static_cast<TrayAction>(id);
    if (action == TrayAction::Root)
        append("children-display", g_variant_new_string("submenu"));
    else if (action == TrayAction::Separator)
        append("type", g_variant_new_string("separator"));
    else {
        const auto caption = action == TrayAction::Restore ? _("&Open wxnotepad") : _("E&xit wxnotepad");
        append("label", g_variant_new_string(wxMenuItem::GetLabelText(caption).utf8_str()));
        append("enabled", g_variant_new_boolean(TRUE));
        append("visible", g_variant_new_boolean(TRUE));
    }
    return g_variant_builder_end(&properties);
}
GVariant* MenuLayout(int id, int depth, GVariant* requested) {
    GVariantBuilder children;
    g_variant_builder_init(&children, G_VARIANT_TYPE("av"));
    if (id == std::to_underlying(TrayAction::Root) && depth != 0)
        for (const auto action : {TrayAction::Restore, TrayAction::Separator, TrayAction::Exit})
            g_variant_builder_add(&children, "v", MenuLayout(std::to_underlying(action), 0, requested));
    return g_variant_new("(i@a{sv}@av)", id, MenuProperties(id, requested), g_variant_builder_end(&children));
}

bool HasHost(GVariant* reply) {
    if (!reply) return false;
    Variant properties(g_variant_get_child_value(reply, 0), g_variant_unref);
    gboolean host = FALSE;
    return g_variant_lookup(properties.get(), "IsStatusNotifierHostRegistered", "b", &host) && host;
}
bool HasNativeHost(GDBusConnection* connection) {
    // KDE's watcher can report true even after its last panel has exited.
    // The actual KDE host owns this protocol service for its lifetime.
    Variant reply(g_dbus_connection_call_sync(connection, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                              "org.freedesktop.DBus", "ListNames", nullptr, G_VARIANT_TYPE("(as)"),
                                              G_DBUS_CALL_FLAGS_NONE, WatcherTimeoutMilliseconds, nullptr, nullptr),
                  g_variant_unref);
    if (!reply) return false;
    Variant names(g_variant_get_child_value(reply.get(), 0), g_variant_unref);
    GVariantIter iterator;
    g_variant_iter_init(&iterator, names.get());
    const char* name = nullptr;
    while (g_variant_iter_next(&iterator, "&s", &name))
        if (std::string_view(name).starts_with(HostNamePrefix)) return true;
    return false;
}
} // namespace

struct ApplicationTrayIcon::Impl final : std::enable_shared_from_this<Impl> {
    std::function<void()> restore;
    std::function<void()> exit;
    std::function<void(bool)> completed;
    GDBusConnection* connection = nullptr;
    GCancellable* cancellable = g_cancellable_new();
    guint object = 0;
    guint menuObject = 0;
    guint ownerSignal = 0;
    guint hostSignal = 0;
    gulong closedSignal = 0;
    bool published = false;
    wxString title;
    wxString activationToken;
    Variant pixmaps{nullptr, g_variant_unref};

    Impl(std::function<void()> action, std::function<void()> close)
        : restore(std::move(action)), exit(std::move(close)) {
        GVariantBuilder icons;
        g_variant_builder_init(&icons, G_VARIANT_TYPE("a(iiay)"));
        const auto artwork = ApplicationIcons();
        for (size_t index = 0; index < artwork.GetIconCount(); ++index) {
            const auto image = wxBitmap(artwork.GetIconByIndex(index)).ConvertToImage();
            if (!image.IsOk()) continue;
            const auto pixels = static_cast<size_t>(image.GetWidth()) * image.GetHeight();
            std::vector<guchar> argb(pixels * 4);
            for (size_t pixel = 0; pixel < pixels; ++pixel) {
                argb[pixel * 4] = image.HasAlpha() ? image.GetAlpha()[pixel] : 255;
                for (size_t colour = 0; colour < 3; ++colour)
                    argb[pixel * 4 + colour + 1] = image.GetData()[pixel * 3 + colour];
            }
            auto* bytes = g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, argb.data(), argb.size(), 1);
            g_variant_builder_add(&icons, "(ii@ay)", image.GetWidth(), image.GetHeight(), bytes);
        }
        pixmaps.reset(g_variant_ref_sink(g_variant_builder_end(&icons)));
    }
    ~Impl() {
        g_cancellable_cancel(cancellable);
        if (connection) {
            if (closedSignal) g_signal_handler_disconnect(connection, closedSignal);
            if (ownerSignal) g_dbus_connection_signal_unsubscribe(connection, ownerSignal);
            if (hostSignal) g_dbus_connection_signal_unsubscribe(connection, hostSignal);
            if (object) g_dbus_connection_unregister_object(connection, object);
            if (menuObject) g_dbus_connection_unregister_object(connection, menuObject);
            // A dedicated connection makes withdrawal visible to the watcher,
            // including when other editor windows remain in this process.
            // Send the activation/menu reply before withdrawing its connection.
            g_dbus_connection_flush_sync(connection, nullptr, nullptr);
            g_dbus_connection_close_sync(connection, nullptr, nullptr);
            g_object_unref(connection);
        }
        g_object_unref(cancellable);
    }
    static GVariant* Property(GDBusConnection*, const char*, const char*, const char* interface, const char* property,
                              GError**, void* data) {
        const auto& self = *static_cast<Impl*>(data);
        const std::string_view name(property);
        if (std::string_view(interface) == MenuInterface) {
            if (name == "Version") return g_variant_new_uint32(4);
            if (name == "Status") return g_variant_new_string("normal");
            if (name == "TextDirection") return g_variant_new_string("ltr");
            if (name == "IconThemePath") return g_variant_new_strv(nullptr, 0);
            return nullptr;
        }
        if (name == "Category") return g_variant_new_string("ApplicationStatus");
        if (name == "Id") return g_variant_new_string("wxnotepad");
        if (name == "Title") return g_variant_new_string(self.title.utf8_str());
        if (name == "Status") return g_variant_new_string("Active");
        if (name == "WindowId") return g_variant_new_uint32(0);
        if (name == "IconName") return g_variant_new_string("");
        if (name == "ItemIsMenu") return g_variant_new_boolean(FALSE);
        if (name == "Menu") return g_variant_new_object_path(MenuPath);
        if (name == "IconPixmap") return g_variant_ref(self.pixmaps.get());
        if (name == "ToolTip")
            return g_variant_new("(s@a(iiay)ss)", "", g_variant_ref(self.pixmaps.get()), "wxnotepad",
                                 self.title.utf8_str().data());
        return nullptr;
    }
    static void Method(GDBusConnection*, const char*, const char*, const char* interface, const char* method,
                       GVariant* parameters, GDBusMethodInvocation* invocation, void* data) {
        auto& self = *static_cast<Impl*>(data);
        if (std::string_view(interface) == MenuInterface) {
            self.MenuMethod(method, parameters, invocation);
            return;
        }
        if (std::string_view(method) == "ProvideXdgActivationToken") {
            const char* token = nullptr;
            g_variant_get(parameters, "(&s)", &token);
            self.activationToken = wxString::FromUTF8(token);
        }
        g_dbus_method_invocation_return_value(invocation, nullptr);
        if (std::string_view(method) == "Activate" || std::string_view(method) == "SecondaryActivate") {
            WindowRouting::SetStartupId(std::exchange(self.activationToken, {}));
            self.restore();
        }
    }
    void MenuMethod(std::string_view method, GVariant* parameters, GDBusMethodInvocation* invocation) {
        if (method == "AboutToShow")
            g_dbus_method_invocation_return_value(invocation, g_variant_new("(b)", FALSE));
        else if (method == "GetLayout") {
            gint id = 0, depth = 0;
            GVariant* requested = nullptr;
            g_variant_get(parameters, "(ii@as)", &id, &depth, &requested);
            g_dbus_method_invocation_return_value(
                invocation, g_variant_new("(u@(ia{sv}av))", 1U, MenuLayout(id, depth, requested)));
            g_variant_unref(requested);
        } else if (method == "GetGroupProperties") {
            GVariant* ids = nullptr;
            GVariant* requested = nullptr;
            g_variant_get(parameters, "(@ai@as)", &ids, &requested);
            GVariantBuilder result;
            g_variant_builder_init(&result, G_VARIANT_TYPE("a(ia{sv})"));
            GVariantIter iterator;
            g_variant_iter_init(&iterator, ids);
            gint id = 0;
            while (g_variant_iter_next(&iterator, "i", &id))
                g_variant_builder_add(&result, "(i@a{sv})", id, MenuProperties(id, requested));
            g_dbus_method_invocation_return_value(invocation,
                                                  g_variant_new("(@a(ia{sv}))", g_variant_builder_end(&result)));
            g_variant_unref(ids);
            g_variant_unref(requested);
        } else if (method == "GetProperty") {
            gint id = 0;
            const char* name = nullptr;
            g_variant_get(parameters, "(i&s)", &id, &name);
            Variant properties(g_variant_ref_sink(MenuProperties(id, nullptr)), g_variant_unref);
            auto* value = g_variant_lookup_value(properties.get(), name, nullptr);
            if (value) {
                g_dbus_method_invocation_return_value(invocation, g_variant_new("(v)", value));
                g_variant_unref(value);
            } else
                g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS,
                                                      "Unknown menu property");
        } else if (method == "Event") {
            Variant id(g_variant_get_child_value(parameters, 0), g_variant_unref);
            Variant event(g_variant_get_child_value(parameters, 1), g_variant_unref);
            const auto action = static_cast<TrayAction>(g_variant_get_int32(id.get()));
            const bool clicked = std::string_view(g_variant_get_string(event.get(), nullptr)) == "clicked";
            g_dbus_method_invocation_return_value(invocation, nullptr);
            if (clicked && action == TrayAction::Restore) {
                WindowRouting::SetStartupId(std::exchange(activationToken, {}));
                restore();
            } else if (clicked && action == TrayAction::Exit)
                exit();
        }
    }
    void Finish(bool success) {
        published = success;
        if (auto callback = std::exchange(completed, {}))
            callback(success);
        else if (!success)
            restore();
    }
    void Verify() {
        g_dbus_connection_call(
            connection, Watcher, WatcherPath, "org.freedesktop.DBus.Properties", "GetAll",
            g_variant_new("(s)", Watcher), G_VARIANT_TYPE("(a{sv})"), G_DBUS_CALL_FLAGS_NONE,
            WatcherTimeoutMilliseconds, cancellable,
            [](GObject* source, GAsyncResult* result, void* data) {
                std::unique_ptr<std::weak_ptr<Impl>> weak(static_cast<std::weak_ptr<Impl>*>(data));
                Variant reply(g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, nullptr),
                              g_variant_unref);
                if (auto self = weak->lock()) {
                    bool registered = false;
                    if (HasHost(reply.get()) && HasNativeHost(self->connection)) {
                        Variant properties(g_variant_get_child_value(reply.get(), 0), g_variant_unref);
                        gchar** items = nullptr;
                        if (g_variant_lookup(properties.get(), "RegisteredStatusNotifierItems", "^as", &items)) {
                            const std::string identity =
                                std::string(g_dbus_connection_get_unique_name(self->connection)) + ItemPath;
                            for (size_t index = 0; items[index]; ++index)
                                registered |= identity == items[index];
                            g_strfreev(items);
                        }
                    }
                    self->Finish(registered);
                }
            },
            new std::weak_ptr<Impl>(weak_from_this()));
    }
    void Publish(const wxString& caption, std::function<void(bool)> callback) {
        title = caption;
        completed = std::move(callback);
        char* address = g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
        if (address) {
            connection = g_dbus_connection_new_for_address_sync(
                address,
                static_cast<GDBusConnectionFlags>(G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                                                  G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION),
                nullptr, nullptr, nullptr);
            g_free(address);
        }
        if (!connection) return Finish(false);
        g_dbus_connection_set_exit_on_close(connection, FALSE);
        closedSignal =
            g_signal_connect(connection, "closed", G_CALLBACK(+[](GDBusConnection*, gboolean, GError*, void* data) {
                                 static_cast<Impl*>(data)->Finish(false);
                             }),
                             this);
        Variant host(g_dbus_connection_call_sync(connection, Watcher, WatcherPath, "org.freedesktop.DBus.Properties",
                                                 "GetAll", g_variant_new("(s)", Watcher), G_VARIANT_TYPE("(a{sv})"),
                                                 G_DBUS_CALL_FLAGS_NONE, WatcherTimeoutMilliseconds, nullptr, nullptr),
                     g_variant_unref);
        if (!HasHost(host.get()) || !HasNativeHost(connection) || !g_variant_n_children(pixmaps.get()))
            return Finish(false);
        auto* description = g_dbus_node_info_new_for_xml(ItemXml, nullptr);
        static const GDBusInterfaceVTable table{Method, Property, nullptr, {}};
        object = g_dbus_connection_register_object(connection, ItemPath, description->interfaces[0], &table, this,
                                                   nullptr, nullptr);
        g_dbus_node_info_unref(description);
        if (!object) return Finish(false);
        description = g_dbus_node_info_new_for_xml(MenuXml, nullptr);
        menuObject = g_dbus_connection_register_object(connection, MenuPath, description->interfaces[0], &table, this,
                                                       nullptr, nullptr);
        g_dbus_node_info_unref(description);
        if (!menuObject) return Finish(false);
        ownerSignal = g_dbus_connection_signal_subscribe(
            connection, "org.freedesktop.DBus", "org.freedesktop.DBus", "NameOwnerChanged", "/org/freedesktop/DBus",
            nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
            [](GDBusConnection*, const char*, const char*, const char*, const char*, GVariant* parameters, void* data) {
                const char* name = nullptr;
                const char* previous = nullptr;
                const char* current = nullptr;
                g_variant_get(parameters, "(&s&s&s)", &name, &previous, &current);
                if (std::string_view(name) == Watcher)
                    static_cast<Impl*>(data)->Finish(false);
                else if (std::string_view(name).starts_with(HostNamePrefix) && !*current)
                    static_cast<Impl*>(data)->Verify();
            },
            this, nullptr);
        hostSignal = g_dbus_connection_signal_subscribe(
            connection, Watcher, Watcher, "StatusNotifierHostUnregistered", WatcherPath, nullptr,
            G_DBUS_SIGNAL_FLAGS_NONE,
            [](GDBusConnection*, const char*, const char*, const char*, const char*, GVariant*, void* data) {
                static_cast<Impl*>(data)->Verify();
            },
            this, nullptr);
        g_dbus_connection_call(
            connection, Watcher, WatcherPath, Watcher, "RegisterStatusNotifierItem", g_variant_new("(s)", ItemPath),
            nullptr, G_DBUS_CALL_FLAGS_NONE, WatcherTimeoutMilliseconds, cancellable,
            [](GObject* source, GAsyncResult* result, void* data) {
                std::unique_ptr<std::weak_ptr<Impl>> weak(static_cast<std::weak_ptr<Impl>*>(data));
                Variant reply(g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, nullptr),
                              g_variant_unref);
                if (auto self = weak->lock()) {
                    if (reply)
                        self->Verify();
                    else
                        self->Finish(false);
                }
            },
            new std::weak_ptr<Impl>(weak_from_this()));
    }
    void UpdateTitle(const wxString& caption) {
        title = caption;
        if (published) {
            g_dbus_connection_emit_signal(connection, nullptr, ItemPath, ItemInterface, "NewTitle", nullptr, nullptr);
            g_dbus_connection_emit_signal(connection, nullptr, ItemPath, ItemInterface, "NewToolTip", nullptr, nullptr);
        }
    }
};
#endif

ApplicationTrayIcon::ApplicationTrayIcon(std::function<void()> restore, std::function<void()> exit)
    : impl_(std::make_shared<Impl>(std::move(restore), std::move(exit))) {
}
ApplicationTrayIcon::~ApplicationTrayIcon() = default;
void ApplicationTrayIcon::Publish(const wxString& title, std::function<void(bool)> completed) {
    impl_->Publish(title, std::move(completed));
}
void ApplicationTrayIcon::UpdateTitle(const wxString& title) {
    impl_->UpdateTitle(title);
}
