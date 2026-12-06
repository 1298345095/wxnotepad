#include "diagnostics/print.h"
#include "editor_test_helpers.h"
#include "settings/settings_store.h"
#include "file_helpers.h"
#include "file_command_driver.h"
#include "app/localization.h"
#include "native_key_helpers.h"
#include <wx/ffile.h>
#include <wx/apptrait.h>
#include <wx/log.h>
#include <wx/menu.h>
#include <cstdio>
#include <array>
#include <stdexcept>
#include <future>
#include <set>
#include <wx/weakref.h>
#ifdef __WXGTK__
#include <gio/gio.h>
#include <gdk/gdkwayland.h>
#include <wayland-client-core.h>
#include <X11/Xatom.h>
#include <signal.h>
#else
#include <shellapi.h>
#include <objbase.h>
#include <uiautomationclient.h>
#endif

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
int TraySetting(EditorFrame* frame) {
    return frame->GetMenuBar()->FindMenuItem(wxGetTranslation("Sett&ings"), wxGetTranslation("Minimi&ze to Tray"));
}
void Command(EditorFrame* frame, int id) {
    wxCommandEvent event(wxEVT_MENU, id);
    frame->GetEventHandler()->ProcessEvent(event);
    wxYield();
}
template <class Predicate> void Await(Predicate ready, const char* message) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    do {
        wxYield();
        if (ready()) return;
        wxMilliSleep(10);
    } while (std::chrono::steady_clock::now() < deadline);
    Require(false, message);
}
void WindowKey(EditorFrame* frame, int key) {
#ifdef __WXGTK__
    wxString focus;
    NativeKeys::FocusEditor(frame, "wxnotepad", focus);
    {
        wxFFile request(focus, "wb");
        Require(request.IsOpened() && request.Write(key == WXK_F11 ? "key:F11" : "key:Escape") && request.Close(),
                "send actual Escape through the owned native input driver");
    }
    Await(
        [&] {
            wxFFile request(focus, "rb");
            wxString pending;
            return request.IsOpened() && request.ReadAll(&pending) && pending.empty();
        },
        "native input driver acknowledges Escape minimize");
#else
    NativeKeys::Shortcut(frame, key, false);
#endif
}
void AwaitPresentation(EditorFrame* frame) {
    bool presented = false;
    NativeKeys::AfterPresentation(frame, [&presented](bool ready) {
        Require(ready, "native tray lifecycle frame finishes presentation before keyboard input");
        presented = true;
    });
    Await([&] { return presented; }, "owned tray lifecycle frame is actually presented");
}
void CheckRetainedTopmost(EditorFrame* frame);
void CheckEscapeAndFullScreen(EditorFrame* frame) {
    AwaitPresentation(frame);
    const int action = frame->GetMenuBar()->FindMenuItem("Settings", "Minimize wxnotepad");
    Require(action != wxNOT_FOUND, "original Extra Esc Minimize command remains available");
    Command(frame, action);
    const auto normal = frame->GetSize();
    WindowKey(frame, WXK_F11);
    Await([&] { return frame->GetSize() != normal; }, "tray-enabled native F11 enters fullscreen");
    WindowKey(frame, WXK_ESCAPE);
    Await([&] { return frame->GetSize() == normal; }, "one Escape leaves fullscreen before minimizing to tray");
    Require(frame->IsShown() && !frame->IsIconized(), "fullscreen Escape does not also hide the tray-enabled editor");
    const int top = frame->GetMenuBar()->FindMenuItem("Settings", "Always On &Top\tAlt+Shift+T");
    Require(top != wxNOT_FOUND, "tray lifecycle uses the actual Always On Top menu command");
    wxUpdateUIEvent supported(top);
    frame->GetEventHandler()->ProcessEvent(supported);
    if (supported.GetEnabled()) {
        Command(frame, top);
        CheckRetainedTopmost(frame);
    }
}
void CheckRetainedTopmost(EditorFrame* frame) {
#ifdef __WXMSW__
    Require((GetWindowLongPtrW(static_cast<HWND>(frame->GetHandle()), GWL_EXSTYLE) & WS_EX_TOPMOST) != 0,
            "tray restoration preserves the actual native always-on-top style");
#else
    auto* widget = GTK_WIDGET(frame->GetHandle());
    if (!GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(widget))) {
        const auto above = [&] {
            auto* window = gtk_widget_get_window(widget);
            auto* display = GDK_WINDOW_XDISPLAY(window);
            Atom type = 0;
            int format = 0;
            unsigned long count = 0, remaining = 0;
            unsigned char* bytes = nullptr;
            const auto state = XInternAtom(display, "_NET_WM_STATE", False);
            const auto top = XInternAtom(display, "_NET_WM_STATE_ABOVE", False);
            constexpr long MaximumStateAtoms = 64;
            const auto status = XGetWindowProperty(display, GDK_WINDOW_XID(window), state, 0, MaximumStateAtoms, False,
                                                   XA_ATOM, &type, &format, &count, &remaining, &bytes);
            const auto* atoms = reinterpret_cast<const Atom*>(bytes);
            const bool active = status == Success && type == XA_ATOM && format == 32 && bytes &&
                                std::find(atoms, atoms + count, top) != atoms + count;
            if (bytes) XFree(bytes);
            return active;
        };
        Await(above, "tray restoration preserves actual native X11 always-on-top state");
    }
#endif
}
#ifdef __WXGTK__
using Variant = std::unique_ptr<GVariant, decltype(&g_variant_unref)>;
bool NativeWindowVisible(EditorFrame* frame) {
    auto* widget = GTK_WIDGET(frame->GetHandle());
    if (!GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(widget))) return !frame->IsIconized();
    auto* surface = gdk_wayland_window_get_wl_surface(gtk_widget_get_window(widget));
    const auto id = wl_proxy_get_id(reinterpret_cast<wl_proxy*>(surface));
    const auto identity = wxString::Format("role xdg_toplevel, PID %lu, surface ID %u,", wxGetProcessId(), id);
    wxArrayString scene;
    Require(wxExecute("weston-debug scene-graph", scene, wxEXEC_SYNC | wxEXEC_NODISABLE) == 0,
            "observe the actual private Wayland compositor scene");
    for (const auto& line : scene)
        if (line.Contains(identity)) return true;
    return false;
}
Variant Call(const char* destination, const char* path, const char* interface, const char* method,
             GVariant* parameters) {
    g_variant_ref_sink(parameters);
    auto request = std::async(std::launch::async, [destination, path, interface, method, parameters] {
        GError* error = nullptr;
        auto* connection = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
        GVariant* result =
            connection ? g_dbus_connection_call_sync(connection, destination, path, interface, method, parameters,
                                                     nullptr, G_DBUS_CALL_FLAGS_NONE, 2000, nullptr, &error)
                       : nullptr;
        if (connection) g_object_unref(connection);
        g_variant_unref(parameters);
        if (error) {
            const std::string message = error->message;
            g_error_free(error);
            throw std::runtime_error(message);
        }
        return result;
    });
    Await([&] { return request.wait_for(std::chrono::seconds(0)) == std::future_status::ready; },
          "real D-Bus peer replies within the native observation budget");
    return Variant(request.get(), g_variant_unref);
}
std::set<std::string> TrayItems() {
    auto reply = Call("org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher", "org.freedesktop.DBus.Properties",
                      "Get", g_variant_new("(ss)", "org.kde.StatusNotifierWatcher", "RegisteredStatusNotifierItems"));
    Variant boxed(g_variant_get_child_value(reply.get(), 0), g_variant_unref);
    Variant items(g_variant_get_variant(boxed.get()), g_variant_unref);
    GVariantIter iterator;
    g_variant_iter_init(&iterator, items.get());
    const char* item = nullptr;
    std::set<std::string> result;
    while (g_variant_iter_next(&iterator, "&s", &item))
        result.insert(item);
    return result;
}
const char* MenuEntryLabel(size_t index, int uiLanguage) {
    return index == 0 ? (uiLanguage == 2052   ? "打开 wxnotepad"
                         : uiLanguage == 1028 ? "開啟 wxnotepad"
                                              : "Open wxnotepad")
                      : (uiLanguage == 2052   ? "退出 wxnotepad"
                         : uiLanguage == 1028 ? "離開 wxnotepad"
                                              : "Exit wxnotepad");
}
int RestoreMenuId(GVariant* children, int uiLanguage) {
    int restore = 0;
    for (size_t index = 0; index < 3; ++index) {
        Variant child(g_variant_get_child_value(children, index), g_variant_unref);
        Variant node(g_variant_get_variant(child.get()), g_variant_unref);
        Variant properties(g_variant_get_child_value(node.get(), 1), g_variant_unref);
        const char* label = nullptr;
        if (index == 1) {
            const char* type = nullptr;
            Require(g_variant_lookup(properties.get(), "type", "&s", &type) && std::string_view(type) == "separator",
                    "original tray menu separates restoration from exit");
        } else {
            const char* expected = MenuEntryLabel(index, uiLanguage);
            const bool hasLabel = g_variant_lookup(properties.get(), "label", "&s", &label);
            if (!hasLabel || std::string_view(label) != expected)
                std::fprintf(stderr, "Actual native tray label=%s expected=%s language=%d\n",
                             label ? label : "(absent)", expected, uiLanguage);
            Require(hasLabel && std::string_view(label) == expected,
                    "original tray menu exposes the delivered restoration and exit labels");
            if (index == 0) {
                Variant id(g_variant_get_child_value(node.get(), 0), g_variant_unref);
                restore = g_variant_get_int32(id.get());
            }
        }
    }
    return restore;
}
void RestoreFromMenu(const std::string& destination, const std::string& path, int uiLanguage) {
    auto location = Call(destination.c_str(), path.c_str(), "org.freedesktop.DBus.Properties", "Get",
                         g_variant_new("(ss)", "org.kde.StatusNotifierItem", "Menu"));
    Variant boxed(g_variant_get_child_value(location.get(), 0), g_variant_unref);
    Variant value(g_variant_get_variant(boxed.get()), g_variant_unref);
    const std::string menuPath = g_variant_get_string(value.get(), nullptr);
    auto layout = Call(destination.c_str(), menuPath.c_str(), "com.canonical.dbusmenu", "GetLayout",
                       g_variant_new("(ii@as)", 0, -1, g_variant_new_strv(nullptr, 0)));
    Variant root(g_variant_get_child_value(layout.get(), 1), g_variant_unref);
    Variant children(g_variant_get_child_value(root.get(), 2), g_variant_unref);
    Require(g_variant_n_children(children.get()) == 3, "actual tray menu contains Open, separator and Exit");
    const int restore = RestoreMenuId(children.get(), uiLanguage);
    Call(destination.c_str(), menuPath.c_str(), "com.canonical.dbusmenu", "Event",
         g_variant_new("(isvu)", restore, "clicked", g_variant_new_int32(0), 0U));
}
void CheckHost(bool menu, bool native, int uiLanguage) {
    const auto before = TrayItems();
    auto* frame = new EditorFrame;
    frame->Show();
    wxYield();
    Command(frame, TraySetting(frame));
    frame->Iconize();
    Await([&] { return !frame->IsShown(); }, "a real tray publication hides the editor window");
    auto published = TrayItems();
    for (const auto& item : before)
        published.erase(item);
    Require(published.size() == 1, "actual KDE watcher independently publishes exactly one application icon");
    const auto item = *published.begin();
    const auto split = item.find('/');
    Require(split != std::string::npos, "KDE watcher publishes the real item service and object path");
    const auto destination = item.substr(0, split);
    const auto path = item.substr(split);
    if (menu)
        RestoreFromMenu(destination, path, uiLanguage);
    else if (native) {
        wxString ready;
        Require(wxGetEnv("WXNOTEPAD_KDE_NATIVE_READY", &ready), "actual KDE input driver owns its readiness mailbox");
        wxFFile request(ready, "wb");
        Require(request.IsOpened() && request.Write("activate") && request.Close(),
                "request the real KDE host accessibility activation after publication is observed");
    } else
        Call(destination.c_str(), path.c_str(), "org.kde.StatusNotifierItem", "Activate", g_variant_new("(ii)", 0, 0));
    Await([&] { return frame->IsShown() && !frame->IsIconized(); }, "actual tray activation restores the editor");
    Await([&] { return TrayItems() == before; }, "restoration removes the published icon from the real watcher");
    frame->Destroy();
    wxYield();
    std::puts("PASS: actual KDE tray registration, window hiding, native activation and icon removal");
}

void MenuExit(const std::string& identity) {
    const auto split = identity.find('/');
    const auto destination = identity.substr(0, split);
    const auto path = identity.substr(split);
    auto location = Call(destination.c_str(), path.c_str(), "org.freedesktop.DBus.Properties", "Get",
                         g_variant_new("(ss)", "org.kde.StatusNotifierItem", "Menu"));
    Variant boxed(g_variant_get_child_value(location.get(), 0), g_variant_unref);
    Variant value(g_variant_get_variant(boxed.get()), g_variant_unref);
    const std::string menuPath = g_variant_get_string(value.get(), nullptr);
    auto layout = Call(destination.c_str(), menuPath.c_str(), "com.canonical.dbusmenu", "GetLayout",
                       g_variant_new("(ii@as)", 0, -1, g_variant_new_strv(nullptr, 0)));
    Variant root(g_variant_get_child_value(layout.get(), 1), g_variant_unref);
    Variant children(g_variant_get_child_value(root.get(), 2), g_variant_unref);
    Variant child(g_variant_get_child_value(children.get(), 2), g_variant_unref);
    Variant node(g_variant_get_variant(child.get()), g_variant_unref);
    Variant id(g_variant_get_child_value(node.get(), 0), g_variant_unref);
    Call(destination.c_str(), menuPath.c_str(), "com.canonical.dbusmenu", "Event",
         g_variant_new("(isvu)", g_variant_get_int32(id.get()), "clicked", g_variant_new_int32(0), 0U));
}

void CheckCloseAndExit() {
    const auto before = TrayItems();
    auto* frame = new EditorFrame;
    const wxWeakRef<EditorFrame> reachable(frame);
    frame->Show();
    wxYield();
    Command(frame, TraySetting(frame));
    CheckEscapeAndFullScreen(frame);
    WindowKey(frame, WXK_ESCAPE);
    Await([&] { return !frame->IsShown(); }, "native Extra Esc Minimize publishes and hides the tray-enabled editor");
    auto escaped = TrayItems();
    for (const auto& item : before)
        escaped.erase(item);
    Require(escaped.size() == 1, "native Escape publishes exactly one real tray item");
    const auto split = escaped.begin()->find('/');
    Call(escaped.begin()->substr(0, split).c_str(), escaped.begin()->substr(split).c_str(),
         "org.kde.StatusNotifierItem", "Activate", g_variant_new("(ii)", 0, 0));
    Await([&] { return frame->IsShown() && !frame->IsIconized(); }, "restore after native Extra Esc Minimize");
    CheckRetainedTopmost(frame);
    TestEditor::ResetStream(frame->Editor(), "tray state\n");
    TestEditor::Append(frame, "dirty");
    frame->Editor()->Send(Scintilla::Message::SetSel, 8, 2);
    wxYield();
    const auto caret = frame->Editor()->Send(Scintilla::Message::GetCurrentPos);
    const auto anchor = frame->Editor()->Send(Scintilla::Message::GetAnchor);
    const auto undo = frame->Editor()->Send(Scintilla::Message::GetUndoActions);
    NativeDialogs::FileCommandDriver cancel(NativeDialogs::FileDialogProfile::Save, wxID_CANCEL);
    frame->Close();
    wxYield();
    Require(reachable && cancel.prompts == 0, "title-bar Close minimizes to tray without asking to discard text");
    Await([&] { return !frame->IsShown(); }, "Close uses the same confirmed tray publication as minimize");
    auto published = TrayItems();
    for (const auto& item : before)
        published.erase(item);
    Require(published.size() == 1, "Close publishes one actual KDE icon");
    MenuExit(*published.begin());
    Await([&] { return cancel.prompts == 1; }, "tray Exit uses the existing real native save confirmation");
    Require(reachable && frame->IsShown() && !frame->IsIconized() && frame->DocumentIsModified() &&
                TestEditor::Text(frame) == "tray state\ndirty" &&
                frame->Editor()->Send(Scintilla::Message::GetCurrentPos) == caret &&
                frame->Editor()->Send(Scintilla::Message::GetAnchor) == anchor &&
                frame->Editor()->Send(Scintilla::Message::GetUndoActions) == undo,
            "cancelled tray Exit leaves the editor reachable with exact text, selection and undo history");
    cancel.Stop();
    NativeDialogs::FileCommandDriver discard(NativeDialogs::FileDialogProfile::Save, wxID_NO);
    Command(frame, wxID_EXIT);
    Await([&] { return !reachable; }, "File Exit exits explicitly even while Minimize to Tray is enabled");
    Require(discard.prompts == 1, "explicit File Exit retains the original save confirmation");
    Await([&] { return TrayItems() == before; }, "exiting removes every application tray publication");
    std::puts("PASS: Close/tray Exit/File Exit, native Cancel/Discard and retained text, selection and history");
}
void CheckHostLoss() {
    const auto before = TrayItems();
    auto* frame = new EditorFrame;
    frame->Show();
    wxYield();
    Command(frame, TraySetting(frame));
    TestEditor::ResetStream(frame->Editor(), "host loss");
    TestEditor::Append(frame, "!");
    frame->Editor()->Send(Scintilla::Message::SetSel, 7, 2);
    const auto undo = frame->Editor()->Send(Scintilla::Message::GetUndoActions);
    frame->Iconize();
    Await([&] { return !frame->IsShown() && TrayItems().size() == before.size() + 1; },
          "owned real KDE host publishes before the editor hides");
    wxString owned;
    long process = 0;
    Require(wxGetEnv("WXNOTEPAD_KDE_HOST_PID", &owned) && owned.ToLong(&process) && process > 0,
            "fixture identifies only its owned KDE tray host");
    Require(kill(static_cast<pid_t>(process), SIGTERM) == 0, "terminate only the fixture-owned native tray host");
    Await([&] { return frame->IsShown() && !frame->IsIconized(); },
          "loss of the actual native tray host restores the hidden editor");
    Await([&] { return TrayItems() == before; }, "host loss withdraws the unreachable native publication");
    Require(TestEditor::Text(frame) == "host loss!" && frame->DocumentIsModified() &&
                frame->Editor()->Send(Scintilla::Message::GetCurrentPos) == 2 &&
                frame->Editor()->Send(Scintilla::Message::GetAnchor) == 7 &&
                frame->Editor()->Send(Scintilla::Message::GetUndoActions) == undo,
            "native host loss retains text, reversed selection and undo history");
    frame->Destroy();
    wxYield();
    std::puts("PASS: actual KDE host loss restores the editor and preserves document state");
}
void CheckNoHost(bool rejected) {
    const auto before = rejected ? TrayItems() : std::set<std::string>{};
    auto* frame = new EditorFrame;
    frame->Show();
    wxYield();
    AwaitPresentation(frame);
    wxString focus;
    NativeKeys::FocusEditor(frame, "wxnotepad", focus);
    Await([&] { return NativeWindowVisible(frame); }, "fallback begins from a genuinely mapped native editor");
    Command(frame, TraySetting(frame));
    TestEditor::ResetStream(frame->Editor(), "reachable tray fallback");
    TestEditor::Append(frame, "!");
    frame->Editor()->Send(Scintilla::Message::SetSel, 17, 3);
    wxYield();
    const auto undo = frame->Editor()->Send(Scintilla::Message::GetUndoActions);
    frame->Iconize();
    Await([&] { return !NativeWindowVisible(frame); },
          "missing host or rejected publication falls back to ordinary native minimize");
    Require(frame->IsShown() && gtk_widget_get_visible(GTK_WIDGET(frame->GetHandle())) &&
                !gtk_window_get_skip_taskbar_hint(GTK_WINDOW(frame->GetHandle())),
            "a failed publication preserves the native window and its taskbar entry");
    frame->Iconize(false);
    frame->Raise();
    if (GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(GTK_WIDGET(frame->GetHandle())))) {
        auto* widget = GTK_WIDGET(frame->GetHandle());
        auto* surface = gdk_wayland_window_get_wl_surface(gtk_widget_get_window(widget));
        const auto command = wxString::Format("\"%s\" \"%s\" %lu restore %u", TRAY_PYTHON, TRAY_NATIVE_DRIVER,
                                              wxGetProcessId(), wl_proxy_get_id(reinterpret_cast<wl_proxy*>(surface)));
        Require(wxExecute(command, wxEXEC_SYNC | wxEXEC_NODISABLE) == 0,
                "select the actual owned editor in the real private compositor switcher");
    }
    Await([&] { return NativeWindowVisible(frame); }, "ordinary restoration remains available after tray failure");
    Require(TestEditor::Text(frame) == "reachable tray fallback!" && frame->DocumentIsModified() &&
                frame->Editor()->Send(Scintilla::Message::GetCurrentPos) == 3 &&
                frame->Editor()->Send(Scintilla::Message::GetAnchor) == 17 &&
                frame->Editor()->Send(Scintilla::Message::GetUndoActions) == undo,
            "failed publication and normal restoration preserve text, reversed selection and undo history");
    if (rejected) Require(TrayItems() == before, "real registration denial never produces a successful tray item");
    frame->Destroy();
    wxYield();
    std::puts("PASS: actual no-host/publication rejection retains native taskbar reachability and document state");
}
#else
struct NativeTrayEntry {
    HWND window = nullptr;
    RECT rectangle{};
};
std::optional<NativeTrayEntry> NativeTray() {
    std::optional<NativeTrayEntry> found;
    EnumWindows(
        [](HWND window, LPARAM data) -> BOOL {
            DWORD process = 0;
            GetWindowThreadProcessId(window, &process);
            if (process != GetCurrentProcessId()) return TRUE;
            NOTIFYICONIDENTIFIER icon{};
            icon.cbSize = sizeof(icon);
            icon.hWnd = window;
            // Pinned wxWidgets 3.3.4 src/msw/taskbar.cpp NotifyIconData uses
            // uID 99.
            constexpr UINT WxTaskBarIconIdentity = 99;
            icon.uID = WxTaskBarIconIdentity;
            RECT rectangle{};
            if (SUCCEEDED(Shell_NotifyIconGetRect(&icon, &rectangle)) && rectangle.right > rectangle.left &&
                rectangle.bottom > rectangle.top) {
                *reinterpret_cast<std::optional<NativeTrayEntry>*>(data) = NativeTrayEntry{window, rectangle};
                return FALSE;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&found));
    return found;
}
bool NativeElementShown(IUIAutomation* automation, IUIAutomationElement* element) {
    IUIAutomationTreeWalker* walker = nullptr;
    if (FAILED(automation->get_RawViewWalker(&walker))) return false;
    element->AddRef();
    bool shown = true;
    while (element) {
        UIA_HWND handle{};
        element->get_CurrentNativeWindowHandle(&handle);
        if (handle) {
            shown = IsWindowVisible(reinterpret_cast<HWND>(handle));
            element->Release();
            break;
        }
        IUIAutomationElement* parent = nullptr;
        walker->GetParentElement(element, &parent);
        element->Release();
        element = parent;
    }
    walker->Release();
    return shown;
}
bool ShellTargetAtPointer(const wxString& title) {
    IUIAutomation* automation = nullptr;
    if (FAILED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation))))
        return false;
    POINT cursor{};
    GetCursorPos(&cursor);
    IUIAutomationElement* element = nullptr;
    IUIAutomationTreeWalker* walker = nullptr;
    automation->ElementFromPoint(cursor, &element);
    automation->get_RawViewWalker(&walker);
    DWORD shellProcess = 0;
    GetWindowThreadProcessId(FindWindowW(L"Shell_TrayWnd", nullptr), &shellProcess);
    bool matches = false;
    while (element) {
        BSTR name = nullptr;
        int process = 0;
        element->get_CurrentName(&name);
        element->get_CurrentProcessId(&process);
        matches |= static_cast<DWORD>(process) == shellProcess && title == wxString(name ? name : L"");
        SysFreeString(name);
        IUIAutomationElement* parent = nullptr;
        if (walker && !matches) walker->GetParentElement(element, &parent);
        element->Release();
        element = parent;
    }
    if (walker) walker->Release();
    automation->Release();
    return matches;
}
std::optional<RECT> VisibleTrayBounds(const wxString& title) {
    IUIAutomation* automation = nullptr;
    if (FAILED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation))))
        return std::nullopt;
    IUIAutomationElement* root = nullptr;
    IUIAutomationCondition* condition = nullptr;
    IUIAutomationElementArray* elements = nullptr;
    VARIANT name{};
    name.vt = VT_BSTR;
    name.bstrVal = SysAllocString(title.wc_str());
    automation->CreatePropertyCondition(UIA_NamePropertyId, name, &condition);
    VariantClear(&name);
    automation->GetRootElement(&root);
    if (root && condition) root->FindAll(TreeScope_Subtree, condition, &elements);
    DWORD shellProcess = 0;
    GetWindowThreadProcessId(FindWindowW(L"Shell_TrayWnd", nullptr), &shellProcess);
    std::optional<RECT> bounds;
    int count = 0;
    if (elements) elements->get_Length(&count);
    for (int index = 0; index < count; ++index) {
        IUIAutomationElement* element = nullptr;
        if (FAILED(elements->GetElement(index, &element))) continue;
        int process = 0;
        BOOL offscreen = TRUE;
        RECT rectangle{};
        element->get_CurrentProcessId(&process);
        element->get_CurrentIsOffscreen(&offscreen);
        element->get_CurrentBoundingRectangle(&rectangle);
        if (static_cast<DWORD>(process) == shellProcess && !offscreen && rectangle.right > rectangle.left &&
            rectangle.bottom > rectangle.top && NativeElementShown(automation, element))
            bounds = rectangle;
        element->Release();
        if (bounds) break;
    }
    if (elements) elements->Release();
    if (root) root->Release();
    if (condition) condition->Release();
    automation->Release();
    return bounds;
}
void ClickTray(const NativeTrayEntry& entry, const wxString& title, bool right = false, bool prepareOnly = false) {
    const auto visible = VisibleTrayBounds(title);
    auto rectangle = visible.value_or(entry.rectangle);
    wxString overflowCaption;
    if (!visible) {
        for (const auto& caption :
             std::array<wxString, 4>{"Show Hidden Icons", "Show hidden icons", wxString::FromUTF8("显示隐藏的图标"),
                                     wxString::FromUTF8("顯示隱藏的圖示")}) {
            if (const auto overflow = VisibleTrayBounds(caption)) {
                rectangle = *overflow;
                overflowCaption = caption;
                break;
            }
        }
    }
    Require(SetCursorPos((rectangle.left + rectangle.right) / 2, (rectangle.top + rectangle.bottom) / 2),
            "move the actual pointer onto the owned native Shell icon");
    POINT cursor{};
    GetCursorPos(&cursor);
    DWORD shellProcess = 0;
    GetWindowThreadProcessId(FindWindowW(L"Shell_TrayWnd", nullptr), &shellProcess);
    IUIAutomation* automation = nullptr;
    bool overflowProxy = !overflowCaption.empty() && ShellTargetAtPointer(overflowCaption);
    const HRESULT created =
        CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation));
    if (SUCCEEDED(created)) {
        IUIAutomationElement* element = nullptr;
        if (SUCCEEDED(automation->ElementFromPoint(cursor, &element))) {
            BSTR name = nullptr;
            int process = 0;
            element->get_CurrentName(&name);
            element->get_CurrentProcessId(&process);
            const wxString caption(name ? name : L"");
            overflowProxy = overflowProxy || (static_cast<DWORD>(process) == shellProcess &&
                                              (caption.CmpNoCase("Show hidden icons") == 0 ||
                                               caption == wxString::FromUTF8("显示隐藏的图标") ||
                                               caption == wxString::FromUTF8("顯示隱藏的圖示")));
            if (!visible)
                std::printf("Native Shell publication proxy name=%s owned=%d\n", caption.utf8_str().data(),
                            static_cast<DWORD>(process) == shellProcess);
            SysFreeString(name);
            element->Release();
        }
        automation->Release();
    }
    if (overflowProxy) {
        INPUT open[2]{};
        for (auto& event : open)
            event.type = INPUT_MOUSE;
        open[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
        open[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
        Require(SendInput(2, open, sizeof(INPUT)) == 2,
                "open the actual Shell overflow button before clicking its owned icon");
        Await([&] { return VisibleTrayBounds(title).has_value(); },
              "the owned icon becomes accessible in the real Shell overflow panel");
        ClickTray(*NativeTray(), title, right, prepareOnly);
        return;
    }
    if (!visible) {
        Await([&] { return VisibleTrayBounds(title).has_value(); },
              "the actual owned Shell icon finishes its native placement");
        ClickTray(*NativeTray(), title, right, prepareOnly);
        return;
    }
    bool reopened = false;
    Await(
        [&] {
            const auto current = VisibleTrayBounds(title);
            if (!current && !reopened) {
                for (const auto& caption : std::array<wxString, 4>{"Show Hidden Icons", "Show hidden icons",
                                                                   wxString::FromUTF8("显示隐藏的图标"),
                                                                   wxString::FromUTF8("顯示隱藏的圖示")}) {
                    const auto overflow = VisibleTrayBounds(caption);
                    if (!overflow ||
                        !SetCursorPos((overflow->left + overflow->right) / 2, (overflow->top + overflow->bottom) / 2) ||
                        !ShellTargetAtPointer(caption))
                        continue;
                    INPUT open[2]{};
                    for (auto& event : open)
                        event.type = INPUT_MOUSE;
                    open[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
                    open[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
                    Require(SendInput(2, open, sizeof(INPUT)) == 2,
                            "reopen the actual Shell overflow panel after its prior dismissal completes");
                    reopened = true;
                    break;
                }
            }
            return current &&
                   SetCursorPos((current->left + current->right) / 2, (current->top + current->bottom) / 2) &&
                   ShellTargetAtPointer(title);
        },
        "the actual pointer hits the owned native Shell icon before sending "
        "input");
    if (prepareOnly) return;
    INPUT input[2]{};
    for (auto& event : input)
        event.type = INPUT_MOUSE;
    input[0].mi.dwFlags = right ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN;
    input[1].mi.dwFlags = right ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP;
    Require(SendInput(2, input, sizeof(INPUT)) == 2, "click the actual native Shell icon");
}
class TrayMenuDriver final : public wxTimer {
public:
    explicit TrayMenuDriver(bool exit) : exit_(exit) { Start(50); }
    bool seen = false;
    void Notify() override {
        if (std::chrono::steady_clock::now() >= deadline_) {
            Stop();
            EndMenu();
            return;
        }
        GUITHREADINFO info{};
        info.cbSize = sizeof(info);
        if (!GetGUIThreadInfo(GetCurrentThreadId(), &info) || !(info.flags & GUI_INMENUMODE)) return;
        HMENU menu = nullptr;
        EnumThreadWindows(
            GetCurrentThreadId(),
            [](HWND window, LPARAM data) -> BOOL {
                wchar_t name[64]{};
                GetClassNameW(window, name, 64);
                if (IsWindowVisible(window) && wxString(name) == "#32768") {
                    *reinterpret_cast<HMENU*>(data) = reinterpret_cast<HMENU>(SendMessageW(window, MN_GETHMENU, 0, 0));
                    return FALSE;
                }
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&menu));
        if (!menu) return;
        int desired = -1;
        for (int index = 0; index < GetMenuItemCount(menu); ++index) {
            wchar_t label[128]{};
            MENUITEMINFOW item{};
            item.cbSize = sizeof(item);
            item.fMask = MIIM_STATE | MIIM_ID | MIIM_STRING;
            item.dwTypeData = label;
            item.cch = 128;
            Require(GetMenuItemInfoW(menu, index, TRUE, &item), "observe the actual native tray popup item state");
            if (item.wID == static_cast<UINT>(exit_ ? wxID_EXIT : wxID_OPEN)) desired = index;
        }
        if (desired < 0) return;
        RECT row{};
        Require(GetMenuItemRect(nullptr, menu, desired, &row),
                "actual native tray menu exposes the desired row rectangle");
        std::printf("Native tray popup action=%s row=%ld,%ld,%ld,%ld\n", exit_ ? "Exit" : "Open", row.left, row.top,
                    row.right, row.bottom);
        seen = true;
        Stop();
        Require(SetCursorPos((row.left + row.right) / 2, (row.top + row.bottom) / 2),
                "target the actual owned native popup row");
        INPUT input[2]{};
        for (auto& event : input)
            event.type = INPUT_MOUSE;
        input[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
        input[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
        Require(SendInput(2, input, sizeof(INPUT)) == 2, "choose the observed native tray popup menu item");
    }

private:
    bool exit_;
    const std::chrono::steady_clock::time_point deadline_ = std::chrono::steady_clock::now() + std::chrono::seconds(4);
};
void CheckWindowsTray() {
    auto* frame = new EditorFrame;
    const wxWeakRef<EditorFrame> reachable(frame);
    frame->Show();
    wxYield();
    std::printf("Native Windows tray validation DPI=%u\n", GetDpiForWindow(static_cast<HWND>(frame->GetHandle())));
    Command(frame, TraySetting(frame));
    TestEditor::ResetStream(frame->Editor(), "Windows tray state");
    TestEditor::Append(frame, "!");
    frame->Editor()->Send(Scintilla::Message::SetSel, 12, 3);
    wxYield();
    const auto undo = frame->Editor()->Send(Scintilla::Message::GetUndoActions);
    CheckEscapeAndFullScreen(frame);
    WindowKey(frame, WXK_ESCAPE);
    Await([&] { return !frame->IsShown() && NativeTray().has_value(); },
          "actual Windows Shell publication precedes hiding the editor");
    ClickTray(*NativeTray(), frame->GetTitle());
    Await([&] { return frame->IsShown() && !frame->IsIconized(); }, "actual Shell icon click restores the editor");
    Require(!NativeTray(), "restoring removes the real Shell icon");
    Await([&] { return !VisibleTrayBounds(frame->GetTitle()); },
          "the actual Shell icon completes withdrawal before the next publication");
    CheckRetainedTopmost(frame);
    frame->Iconize();
    Await([&] { return !frame->IsShown() && NativeTray().has_value(); }, "minimize publishes the second actual icon");
    {
        ClickTray(*NativeTray(), frame->GetTitle(), false, true);
        TrayMenuDriver restore(false);
        ClickTray(*NativeTray(), frame->GetTitle(), true);
        Await([&] { return restore.seen && frame->IsShown(); }, "actual native tray popup Open restores the editor");
    }
    Await([&] { return !VisibleTrayBounds(frame->GetTitle()); },
          "the rendered Shell icon withdraws after actual popup Open");
    frame->Close();
    Await([&] { return !frame->IsShown() && NativeTray().has_value(); },
          "original title-bar Close publishes the tray icon");
    {
        ClickTray(*NativeTray(), frame->GetTitle(), false, true);
        NativeDialogs::FileCommandDriver cancel(NativeDialogs::FileDialogProfile::Save, wxID_CANCEL);
        TrayMenuDriver exit(true);
        ClickTray(*NativeTray(), frame->GetTitle(), true);
        Await([&] { return exit.seen && cancel.prompts == 1 && frame->IsShown(); },
              "actual tray Exit reaches the native Cancel save path");
    }
    Require(reachable && frame->DocumentIsModified() && TestEditor::Text(frame) == "Windows tray state!" &&
                frame->Editor()->Send(Scintilla::Message::GetCurrentPos) == 3 &&
                frame->Editor()->Send(Scintilla::Message::GetAnchor) == 12 &&
                frame->Editor()->Send(Scintilla::Message::GetUndoActions) == undo,
            "cancelled native tray exit retains text, selection and undo history in a reachable window");
    {
        NativeDialogs::FileCommandDriver discard(NativeDialogs::FileDialogProfile::Save, wxID_NO);
        Command(frame, wxID_EXIT);
        Await([&] { return !reachable; }, "explicit File Exit completes with Minimize to Tray enabled");
        Require(discard.prompts == 1 && !NativeTray(), "native Discard exits and removes the actual Shell icon");
    }
    std::puts("PASS: actual Windows Shell icon, pointer activation, native popup Restore/Exit and save Cancel/Discard");
}
#endif
void CheckPreference(int uiLanguage) {
    const auto path = TestFiles::Filename(TestFiles::TemporaryDirectory("tray.ini"));
    {
        wxFFile file(path, "wb");
        Require(file.IsOpened() &&
                    file.Write(wxString(wxUniChar(0xfeff)) + "[Settings]\nMinimizeToTray=1\n", wxMBConvUTF16LE()) &&
                    file.Close(),
                "write original UTF-16 tray preference");
    }
    SettingsStore settings(path);
    auto* frame = new EditorFrame(&settings);
    frame->Show();
    wxYield();
    const int id = TraySetting(frame);
    Require(id != wxNOT_FOUND, "Window Options exposes the original Minimize to Tray command");
    auto* item = frame->GetMenuBar()->FindItem(id);
    const auto expected = uiLanguage == 2052   ? wxString::FromUTF8("最小化到托盘(&Z)")
                          : uiLanguage == 1028 ? wxString::FromUTF8("最小化到狀態列(&Z)")
                                               : wxString("Minimi&ze to Tray");
    Require(item->GetItemLabel() == expected,
            "native tray preference uses the pinned English/Simplified/Traditional caption");
    auto* windowOptions = item->GetMenu();
    const auto trayPosition =
        windowOptions->GetMenuItemCount() > 2 && windowOptions->FindItemByPosition(1) == item ? 1U : 2U;
    Require(windowOptions->GetParent() && windowOptions->FindItemByPosition(trayPosition) == item,
            "Minimize to Tray follows Always On Top before the routing separator");
    wxUpdateUIEvent update(id);
    frame->GetEventHandler()->ProcessEvent(update);
    Require(update.GetChecked(), "original MinimizeToTray imports into the actual menu");
    Command(frame, id);
    Command(frame,
            frame->GetMenuBar()->FindMenuItem(wxGetTranslation("Sett&ings"), wxGetTranslation("Save Settings &Now")));
    frame->Destroy();
    wxYield();
    SettingsStore restarted(path);
    auto* next = new EditorFrame(&restarted);
    const int nextId = TraySetting(next);
    wxUpdateUIEvent restored(nextId);
    next->GetEventHandler()->ProcessEvent(restored);
    Require(!restored.GetChecked(), "menu toggle survives save and a freshly constructed settings store");
    next->Destroy();
    wxYield();
}
} // namespace

class TrayTestTraits final : public wxGUIAppTraits {
public:
    wxLog* CreateLogTarget() override { return std::make_unique<wxLogStderr>().release(); }
};
class TrayTest final : public wxApp {
public:
    wxAppTraits* CreateTraits() override { return std::make_unique<TrayTestTraits>().release(); }
    bool OnInit() override {
        SetExitOnFrameDelete(false);
        int uiLanguage = 1033;
        if (argc > 2) {
            long language = 0;
            Require(wxString(argv[2]).ToLong(&language), "tray UI language uses the original LANGID");
            uiLanguage = static_cast<int>(language);
            AppLocalization::Initialize(static_cast<uint16_t>(language));
        }
        CallAfter([this, uiLanguage] {
            try {
                if (argc > 1 && wxString(argv[1]) != "preference") {
#ifdef __WXGTK__
                    if (wxString(argv[1]) == "nohost" || wxString(argv[1]) == "rejected")
                        CheckNoHost(wxString(argv[1]) == "rejected");
                    else if (wxString(argv[1]) == "lifecycle")
                        CheckCloseAndExit();
                    else if (wxString(argv[1]) == "hostloss")
                        CheckHostLoss();
                    else
                        CheckHost(wxString(argv[1]) == "menu",
                                  wxString(argv[1]) == "native" || wxString(argv[1]) == "nativemenu", uiLanguage);
#else
                    CheckWindowsTray();
#endif
                } else
                    CheckPreference(uiLanguage);
                std::puts(
                    "PASS: original tray preference imports, toggles, saves and restores through public commands");
            } catch (const std::exception& error) {
                std::fprintf(stderr, "FAIL: %s\n", error.what());
                result_ = 1;
            }
            ExitMainLoop();
        });
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }

private:
    int result_ = 0;
};
wxIMPLEMENT_APP(TrayTest);
