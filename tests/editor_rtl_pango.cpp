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
class EditorRtlPangoApp final : public wxApp {
public:
    bool OnInit() override {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        const auto ini = TestFiles::TemporaryDirectory() / "Notepad4.ini";
        TestFiles::WriteBytes(ini, "[Settings]\nSaveSettings=0\n[Settings2]\nUILanguage=1033\n");
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(ini));
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool ready) {
            try {
                Require(ready, "editor direction fixture is natively presented");
                NativeKeys::Shortcut(frame, 'I', false, true);
                NativeTreeInput::Request("key:d");
                auto* settings = frame->GetMenuBar()->GetMenu(5);
                auto* advanced = Find(*settings, "Advanced Settings");
                Require(advanced && advanced->GetSubMenu(), "native Settings retains Advanced Settings");
                NativeTreeInput::Wait(
                    [advanced] { return gtk_widget_get_mapped(advanced->GetSubMenu()->m_menu); },
                    "real keyboard opens the native Advanced Settings submenu");
                auto* direction = Find(*advanced->GetSubMenu(), "Bidirectional");
                Require(direction && direction->GetSubMenu(),
                        "public Advanced Settings offers Pango None/LTR/RTL direction choices");
                NativeTreeInput::Request("key:Escape");
                NativeTreeInput::Request("key:Escape");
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
