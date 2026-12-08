#include "file_helpers.h"
#include "native_tree_input.h"
#include "settings/settings_store.h"
#include <wx/menu.h>
#include <memory>

namespace {
void Require(bool value, const char* message) {
    if (!value) throw TestEditor::Failure(message);
}
wxMenuItem* Find(wxMenu& menu, const char* label) {
    for (auto* item : menu.GetMenuItems())
        if (item->GetItemLabelText() == label) return item;
    return nullptr;
}
// GTK runs native menus in a nested event loop. Continue real keyboard input
// from the timer while the opening shortcut waits for its native release.
class DirectionMenu final : public wxTimer {
public:
    explicit DirectionMenu(wxMenu& settings) : settings_(settings) {
        advanced_ = Find(settings_, "Advanced Settings");
        Require(advanced_ && advanced_->GetSubMenu(), "native Settings retains Advanced Settings");
        Require(wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &driver_), "native menu requires private display driver");
        deadline_ = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        Start(10);
    }
    void Notify() override {
        wxString pending;
        wxFFile file(driver_, "rb");
        if (!file.IsOpened() || !file.ReadAll(&pending) || !pending.empty()) return;
        if (std::chrono::steady_clock::now() >= deadline_ && phase_ < 3) {
            failure = "real keyboard must open the native Advanced Settings submenu";
            std::fprintf(stderr, "menu timeout: phase=%d settings=%d advanced=%d selected=%p expected=%p\n", phase_, gtk_widget_get_mapped(settings_.m_menu), gtk_widget_get_mapped(advanced_->GetSubMenu()->m_menu), static_cast<void*>(gtk_menu_shell_get_selected_item(GTK_MENU_SHELL(settings_.m_menu))), static_cast<void*>(advanced_->GetMenuItem()));
            phase_ = 3;
        }
        if (phase_ == 0 && gtk_widget_get_mapped(settings_.m_menu)) {
            std::puts("native Settings mapped; selecting Advanced Settings");
            phase_ = 2;
            auto* item = advanced_->GetMenuItem();
            auto* popup = gtk_widget_get_toplevel(item);
            int x = 0, y = 0, rootX = 0, rootY = 0;
            Require(gtk_widget_translate_coordinates(item, popup, gtk_widget_get_allocated_width(item) / 2,
                                                    gtk_widget_get_allocated_height(item) / 2, &x, &y),
                    "mapped native Advanced Settings item has pointer coordinates");
            gdk_window_get_origin(gtk_widget_get_window(popup), &rootX, &rootY);
            const int scale = gtk_widget_get_scale_factor(item);
            Send(wxString::Format("click:%d,%d,1", (rootX + x) * scale, (rootY + y) * scale));
        } else if (phase_ == 2 && gtk_widget_get_mapped(advanced_->GetSubMenu()->m_menu)) {
            std::puts("native Advanced Settings mapped; inspecting direction entry");
            const auto* direction = Find(*advanced_->GetSubMenu(), "Bidirectional");
            if (!direction || !direction->GetSubMenu())
                failure = "public Advanced Settings offers Pango None/LTR/RTL direction choices";
            phase_ = 3;
            Send("key:Escape");
        } else if (phase_ == 3) {
            phase_ = 4;
            Send("key:Escape");
        } else if (phase_ == 4 && !gtk_widget_get_mapped(settings_.m_menu)) {
            Stop();
            complete = true;
        }
    }
    bool complete = false;
    std::string failure;

private:
    void Send(const wxString& request) {
        wxFFile output(driver_ + ".tmp", "wb");
        Require(output.IsOpened() && output.Write(request), "write owned native menu gesture");
        output.Close();
        Require(wxRenameFile(driver_ + ".tmp", driver_, true), "publish owned native menu gesture");
    }
    wxMenu& settings_;
    wxMenuItem* advanced_ = nullptr;
    wxString driver_;
    std::chrono::steady_clock::time_point deadline_;
    int phase_ = 0;
};
class EditorRtlPangoApp final : public wxApp {
public:
    bool OnInit() override {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        const auto ini = TestFiles::TemporaryDirectory() / "Notepad4.ini";
        TestFiles::WriteBytes(ini, "[Settings]\nSaveSettings=0\n[Settings2]\nUILanguage=1033\n");
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(ini));
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        if (GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(GTK_WIDGET(frame->GetHandle()))))
            frame->ShowFullScreen(true, wxFULLSCREEN_NOBORDER | wxFULLSCREEN_NOCAPTION);
        NativeKeys::AfterPresentation(frame, [this, frame](bool ready) {
            try {
                Require(ready, "editor direction fixture is natively presented");
                auto* settings = frame->GetMenuBar()->GetMenu(5);
                auto* owner = settings->m_owner;
                int x = 0, y = 0;
                Require(gtk_widget_translate_coordinates(owner, GTK_WIDGET(frame->GetHandle()),
                                                        gtk_widget_get_allocated_width(owner) / 2,
                                                        gtk_widget_get_allocated_height(owner) / 2, &x, &y),
                        "native Settings label has real pointer coordinates");
                int rootX = 0, rootY = 0;
                gdk_window_get_origin(gtk_widget_get_window(GTK_WIDGET(frame->GetHandle())), &rootX, &rootY);
                const auto point = wxPoint(rootX + x, rootY + y);
                const int scale = gtk_widget_get_scale_factor(owner);
                DirectionMenu direction(*settings);
                NativeTreeInput::Request(wxString::Format("click:%d,%d,1", point.x * scale, point.y * scale));
                NativeTreeInput::Wait([&direction] { return direction.complete; }, "native direction menu closes");
                Require(direction.failure.empty(), direction.failure.c_str());
                std::puts("PASS: native Pango direction entry is available");
                result_ = 0;
            } catch (const std::exception& error) {
                std::fprintf(stderr, "FAIL: %s\n", error.what());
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

private:
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(EditorRtlPangoApp);
