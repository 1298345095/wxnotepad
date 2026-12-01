#include "diagnostics/print.h"
#include "editor_test_helpers.h"
#include "settings/settings_store.h"
#include "file_helpers.h"
#include "file_command_driver.h"
#include "app/localization.h"
#include <wx/ffile.h>
#include <wx/log.h>
#include <wx/menu.h>
#include <cstdio>
#include <stdexcept>
#include <future>
#include <set>
#include <wx/weakref.h>
#ifdef __WXGTK__
#include <gio/gio.h>
#include <gdk/gdkwayland.h>
#include <wayland-client-core.h>
#else
#include <shellapi.h>
#include <objbase.h>
#include <uiautomationclient.h>
#endif

namespace {
int uiLanguage = 1033;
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
    auto request = std::async(std::launch::async, [=] {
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
void CheckHost(bool menu, bool native = false) {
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
    if (menu) {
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
        int restore = 0;
        for (size_t index = 0; index < 3; ++index) {
            Variant child(g_variant_get_child_value(children.get(), index), g_variant_unref);
            Variant node(g_variant_get_variant(child.get()), g_variant_unref);
            Variant properties(g_variant_get_child_value(node.get(), 1), g_variant_unref);
            const char* label = nullptr;
            if (index == 1) {
                const char* type = nullptr;
                Require(g_variant_lookup(properties.get(), "type", "&s", &type) &&
                            std::string_view(type) == "separator",
                        "original tray menu separates restoration from exit");
            } else {
                const char* expected = index == 0 ? (uiLanguage == 2052   ? "打开 wxnotepad"
                                                     : uiLanguage == 1028 ? "開啟 wxnotepad"
                                                                          : "Open wxnotepad")
                                                  : (uiLanguage == 2052   ? "退出 wxnotepad"
                                                     : uiLanguage == 1028 ? "離開 wxnotepad"
                                                                          : "Exit wxnotepad");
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
        Call(destination.c_str(), menuPath.c_str(), "com.canonical.dbusmenu", "Event",
             g_variant_new("(isvu)", restore, "clicked", g_variant_new_int32(0), 0U));
    } else if (native) {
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
void CheckNoHost(bool rejected) {
    const auto before = rejected ? TrayItems() : std::set<std::string>{};
    auto* frame = new EditorFrame;
    frame->Show();
    wxYield();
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
    if (GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(GTK_WIDGET(frame->GetHandle()))))
        Require(wxExecute("xdotool key --clearmodifiers super+Tab", wxEXEC_SYNC | wxEXEC_NODISABLE) == 0,
                "ordinary taskbar fallback remains reachable through the real private compositor switcher");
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
class ShellMessages final {
public:
    ShellMessages() { hook_ = SetWindowsHookExW(WH_CALLWNDPROC, Observe, nullptr, GetCurrentThreadId()); }
    ~ShellMessages() {
        if (hook_) UnhookWindowsHookEx(hook_);
    }

private:
    HHOOK hook_ = nullptr;
    static LRESULT CALLBACK Observe(int code, WPARAM removed, LPARAM data) {
        if (code >= 0) {
            const auto* message = reinterpret_cast<CWPSTRUCT*>(data);
            if (message->message == RegisterWindowMessageW(L"wxTaskBarIconMessage")) {
                std::printf("Native Shell callback hwnd=%p notification=%lld\n", static_cast<void*>(message->hwnd),
                            static_cast<long long>(message->lParam));
                std::fflush(stdout);
            }
            if (message->message == WM_MENUSELECT || message->message == WM_COMMAND ||
                message->message == WM_ENTERMENULOOP || message->message == WM_EXITMENULOOP) {
                std::printf("Native menu message hwnd=%p message=%u command=%llu detail=%lld\n",
                            static_cast<void*>(message->hwnd), message->message,
                            static_cast<unsigned long long>(message->wParam), static_cast<long long>(message->lParam));
                std::fflush(stdout);
            }
        }
        return CallNextHookEx(nullptr, code, removed, data);
    }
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
            // Pinned wxWidgets 3.3.4 src/msw/taskbar.cpp NotifyIconData uses uID 99.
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
void ClickTray(const NativeTrayEntry& entry, bool right = false) {
    const auto& rectangle = entry.rectangle;
    std::printf("Native Shell icon hwnd=%p rect=%ld,%ld,%ld,%ld\n", static_cast<void*>(entry.window), rectangle.left,
                rectangle.top, rectangle.right, rectangle.bottom);
    Require(SetCursorPos((rectangle.left + rectangle.right) / 2, (rectangle.top + rectangle.bottom) / 2),
            "move the actual pointer onto the owned native Shell icon");
    POINT cursor{};
    GetCursorPos(&cursor);
    const auto target = WindowFromPoint(cursor);
    wchar_t targetClass[128]{};
    GetClassNameW(target, targetClass, 128);
    DWORD targetProcess = 0;
    GetWindowThreadProcessId(target, &targetProcess);
    IUIAutomation* automation = nullptr;
    bool overflowProxy = false;
    const HRESULT created =
        CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation));
    if (SUCCEEDED(created)) {
        IUIAutomationElement* element = nullptr;
        if (SUCCEEDED(automation->ElementFromPoint(cursor, &element))) {
            BSTR name = nullptr, identity = nullptr;
            BOOL offscreen = FALSE;
            element->get_CurrentName(&name);
            element->get_CurrentAutomationId(&identity);
            element->get_CurrentIsOffscreen(&offscreen);
            const wxString caption(name ? name : L"");
            overflowProxy = wxString(targetClass) == "TrayNotifyWnd" &&
                            (caption == "Show hidden icons" || caption == wxString::FromUTF8("显示隐藏的图标") ||
                             caption == wxString::FromUTF8("顯示隱藏的圖示"));
            std::printf("Native UIA pointer name=%s automationId=%s offscreen=%d\n",
                        wxString(name ? name : L"").utf8_str().data(),
                        wxString(identity ? identity : L"").utf8_str().data(), offscreen);
            SysFreeString(name);
            SysFreeString(identity);
            element->Release();
        }
        automation->Release();
    } else
        std::printf("Native UIA creation HRESULT=%ld\n", created);
    std::printf(
        "Pointer before click=%ld,%ld target=%p class=%s pid=%lu foreground=%p screen=%d,%d,%d,%d dpiContext=%p\n",
        cursor.x, cursor.y, static_cast<void*>(target), wxString(targetClass).utf8_str().data(), targetProcess,
        static_cast<void*>(GetForegroundWindow()), GetSystemMetrics(SM_XVIRTUALSCREEN),
        GetSystemMetrics(SM_YVIRTUALSCREEN), GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN),
        static_cast<void*>(GetThreadDpiAwarenessContext()));
    if (overflowProxy) {
        INPUT open[2]{};
        for (auto& event : open)
            event.type = INPUT_MOUSE;
        open[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
        open[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
        Require(SendInput(2, open, sizeof(INPUT)) == 2,
                "open the actual Shell overflow button before clicking its owned icon");
        Await(
            [] {
                const auto icon = NativeTray();
                if (!icon) return false;
                POINT point{(icon->rectangle.left + icon->rectangle.right) / 2,
                            (icon->rectangle.top + icon->rectangle.bottom) / 2};
                wchar_t name[128]{};
                GetClassNameW(WindowFromPoint(point), name, 128);
                return wxString(name) == "TopLevelWindowForOverflowXamlIsland";
            },
            "the owned icon becomes accessible in the real Shell overflow panel");
        ClickTray(*NativeTray(), right);
        return;
    }
    INPUT input[2]{};
    for (auto& event : input)
        event.type = INPUT_MOUSE;
    input[0].mi.dwFlags = right ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN;
    input[1].mi.dwFlags = right ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP;
    Require(SendInput(2, input, sizeof(INPUT)) == 2, "click the actual native Shell icon");
    GetCursorPos(&cursor);
    std::printf("Pointer after SendInput=%ld,%ld\n", cursor.x, cursor.y);
}
class TrayMenuDriver final : public wxTimer {
public:
    explicit TrayMenuDriver(bool exit) : exit_(exit) { Start(50); }
    ~TrayMenuDriver() { std::printf("Actual menu driver seen=%d attempts=%d\n", seen, attempts_); }
    bool seen = false;
    void Notify() override {
        if (std::chrono::steady_clock::now() >= deadline_) {
            Stop();
            EndMenu();
            return;
        }
        GUITHREADINFO info{};
        info.cbSize = sizeof(info);
        ++attempts_;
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
        bool selected = false;
        for (int index = 0; index < GetMenuItemCount(menu); ++index) {
            wchar_t label[128]{};
            MENUITEMINFOW item{};
            item.cbSize = sizeof(item);
            item.fMask = MIIM_STATE | MIIM_ID | MIIM_STRING;
            item.dwTypeData = label;
            item.cch = 128;
            Require(GetMenuItemInfoW(menu, index, TRUE, &item), "observe the actual native tray popup item state");
            std::printf("Actual menu item index=%d id=%u state=%u text=%s stage=%d\n", index, item.wID, item.fState,
                        wxString(label).utf8_str().data(), stage_);
            selected |= item.wID == static_cast<UINT>(exit_ ? wxID_EXIT : wxID_OPEN) && (item.fState & MFS_HILITE);
        }
        if (stage_ && !selected) return;
        seen = true;
        INPUT input[2]{};
        for (auto& event : input)
            event.type = INPUT_KEYBOARD;
        input[0].ki.wVk = input[1].ki.wVk = stage_ ? VK_RETURN : exit_ ? VK_END : VK_HOME;
        input[1].ki.dwFlags = KEYEVENTF_KEYUP;
        Require(SendInput(2, input, sizeof(INPUT)) == 2, "choose the observed native tray popup menu item");
        if (stage_++) Stop();
    }

private:
    bool exit_;
    int attempts_ = 0;
    int stage_ = 0;
    const std::chrono::steady_clock::time_point deadline_ = std::chrono::steady_clock::now() + std::chrono::seconds(4);
};
void CheckWindowsTray() {
    ShellMessages messages;
    auto* frame = new EditorFrame;
    const wxWeakRef<EditorFrame> reachable(frame);
    frame->Show();
    wxYield();
    Command(frame, TraySetting(frame));
    TestEditor::ResetStream(frame->Editor(), "Windows tray state");
    TestEditor::Append(frame, "!");
    frame->Editor()->Send(Scintilla::Message::SetSel, 12, 3);
    wxYield();
    const auto undo = frame->Editor()->Send(Scintilla::Message::GetUndoActions);
    frame->Iconize();
    Await([&] { return !frame->IsShown() && NativeTray().has_value(); },
          "actual Windows Shell publication precedes hiding the editor");
    ClickTray(*NativeTray());
    Await([&] { return frame->IsShown() && !frame->IsIconized(); }, "actual Shell icon click restores the editor");
    Require(!NativeTray(), "restoring removes the real Shell icon");
    frame->Iconize();
    Await([&] { return !frame->IsShown() && NativeTray().has_value(); }, "minimize publishes the second actual icon");
    {
        TrayMenuDriver restore(false);
        ClickTray(*NativeTray(), true);
        Await([&] { return restore.seen && frame->IsShown(); }, "actual native tray popup Open restores the editor");
    }
    frame->Close();
    Await([&] { return !frame->IsShown() && NativeTray().has_value(); },
          "original title-bar Close publishes the tray icon");
    {
        NativeDialogs::FileCommandDriver cancel(NativeDialogs::FileDialogProfile::Save, wxID_CANCEL);
        TrayMenuDriver exit(true);
        ClickTray(*NativeTray(), true);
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
void CheckPreference() {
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

class TrayTest final : public wxApp {
public:
    bool OnInit() override {
        SetExitOnFrameDelete(false);
        wxLog::SetActiveTarget(new wxLogStderr);
        if (argc > 2) {
            long language = 0;
            Require(wxString(argv[2]).ToLong(&language), "tray UI language uses the original LANGID");
            uiLanguage = static_cast<int>(language);
            AppLocalization::Initialize(static_cast<uint16_t>(language));
        }
        CallAfter([this] {
            try {
                if (argc > 1 && wxString(argv[1]) != "preference") {
#ifdef __WXGTK__
                    if (wxString(argv[1]) == "nohost" || wxString(argv[1]) == "rejected")
                        CheckNoHost(wxString(argv[1]) == "rejected");
                    else if (wxString(argv[1]) == "lifecycle")
                        CheckCloseAndExit();
                    else
                        CheckHost(wxString(argv[1]) == "menu",
                                  wxString(argv[1]) == "native" || wxString(argv[1]) == "nativemenu");
#else
                    CheckWindowsTray();
#endif
                } else
                    CheckPreference();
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
