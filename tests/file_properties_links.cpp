#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include "editor_test_helpers.h"
#include <wx/wx.h>
#include <wx/menu.h>
#include <stdexcept>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void Menu(EditorFrame& frame) {
    auto* file = frame.GetMenuBar()->GetMenu(0);
    const int properties = file->FindItem("Properties...");
    const int containing = file->FindItem("Open Containing Folder");
    const int link = file->FindItem("Create Desktop Link");
    const int time = file->FindItem("Update File Time");
    Require(properties != wxNOT_FOUND && link != wxNOT_FOUND, "File menu exposes original properties and desktop link commands");
    size_t index = 0;
    size_t propertiesIndex = 0, containingIndex = 0, linkIndex = 0, timeIndex = 0;
    for (auto* item : file->GetMenuItems()) {
        if (item->GetId() == properties) propertiesIndex = index;
        if (item->GetId() == containing) containingIndex = index;
        if (item->GetId() == link) linkIndex = index;
        if (item->GetId() == time) timeIndex = index;
        ++index;
    }
    Require(propertiesIndex + 1 == containingIndex && containingIndex + 1 == linkIndex && linkIndex + 1 == timeIndex,
            "File shell commands retain Notepad4 resource order");
    frame.UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(!file->IsEnabled(properties) && !file->IsEnabled(link), "unnamed document disables both shell actions");
}
class FileActionsApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame();
        CallAfter([this, frame] {
            try {
                Menu(*frame);
                std::puts("PASS: file properties and desktop link menu");
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            }
            frame->Destroy();
            ExitMainLoop();
        });
        return true;
    }
    int OnRun() override { wxApp::OnRun(); return result_; }
private:
    int result_ = 1;
};
}
wxIMPLEMENT_APP(FileActionsApp);
