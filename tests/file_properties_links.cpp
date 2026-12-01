#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include "editor_test_helpers.h"
#include "file_helpers.h"
#include "settings/settings_store.h"
#include "app/desktop_launch.h"
#include <array>
#include <chrono>
#include <fstream>
#ifdef __WXGTK__
#include <gio/gio.h>
#endif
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
    Require(properties != wxNOT_FOUND && link != wxNOT_FOUND,
            "File menu exposes original properties and desktop link commands");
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
using Scintilla::Message;
struct State {
    explicit State(EditorFrame& frame)
        : path(frame.DocumentPath()), text(TestEditor::Text(&frame)), modified(frame.DocumentIsModified()),
          encoding(frame.DocumentEncoding()), bom(frame.DocumentHasBom()) {
        for (size_t index = 0; index < messages.size(); ++index)
            values[index] = frame.Editor()->Send(messages[index]);
    }
    void Check(EditorFrame& frame) const {
        State after(frame);
        Require(
            path == after.path && text == after.text && modified == after.modified && encoding == after.encoding &&
                bom == after.bom && values == after.values,
            "shell actions preserve document identity, bytes, encoding, savepoint, selections, read-only and history");
    }
    static constexpr std::array messages{Message::GetModify,
                                         Message::CanUndo,
                                         Message::CanRedo,
                                         Message::GetAnchor,
                                         Message::GetCurrentPos,
                                         Message::GetSelections,
                                         Message::GetMainSelection,
                                         Message::GetSelectionMode,
                                         Message::GetReadOnly,
                                         Message::GetEOLMode,
                                         Message::GetSelectionNAnchor,
                                         Message::GetSelectionNCaret};
    wxString path;
    std::string text;
    bool modified;
    FileEncoding encoding;
    bool bom;
    std::array<intptr_t, messages.size()> values{};
};
void NativeActions(EditorFrame& frame, const std::filesystem::path& root, const wxString& mode) {
    wxString error;
    State unnamed(frame);
    Require(!frame.ShowFileProperties(error) && !error.empty(), "unnamed Properties reports an error");
    Require(!frame.CreateDesktopLink(error) && !error.empty(), "unnamed desktop link reports an error");
    unnamed.Check(frame);
    const auto source = root / TestFiles::Utf8Path("wxnotepad331 current 中文 space.txt");
    TestFiles::WriteBytes(source, "disk source bytes\r\n");
    Require(frame.Open(TestFiles::Filename(source)).status == OpenStatus::Opened, "open named shell-action document");
    frame.Editor()->Send(Message::BeginUndoAction);
    TestEditor::Append(&frame, "unsaved!");
    frame.Editor()->Send(Message::EndUndoAction);
    frame.Editor()->Send(Message::BeginUndoAction);
    TestEditor::Append(&frame, "redo");
    frame.Editor()->Send(Message::EndUndoAction);
    frame.Editor()->Send(Message::Undo);
    frame.Editor()->Send(Message::SetMultipleSelection, 1);
    frame.Editor()->Send(Message::SetSelection, 5, 1);
    frame.Editor()->Send(Message::AddSelection, 12, 9);
    frame.Editor()->Send(Message::SetReadOnly, 1);
    const State named(frame);
    auto* file = frame.GetMenuBar()->GetMenu(0);
    frame.UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(file->IsEnabled(file->FindItem("Properties...")) && file->IsEnabled(file->FindItem("Create Desktop Link")),
            "named document enables shell actions even in read-only editing mode");
    if (mode == "missing-desktop" || mode == "disabled-desktop-slash") {
        Require(!frame.CreateDesktopLink(error) && !error.empty(),
                "missing/disabled desktop reports localized failure");
    } else {
        Require(frame.CreateDesktopLink(error), "create actual native desktop link");
#ifdef __WXGTK__
        const auto link = TestFiles::Utf8Path(g_get_user_special_dir(G_USER_DIRECTORY_DESKTOP)) / source.filename();
        Require(std::filesystem::is_symlink(link) && std::filesystem::read_symlink(link) == source,
                "desktop symbolic link targets the current Unicode/space disk file");
        Require(!frame.CreateDesktopLink(error) && !error.empty(),
                "existing desktop file is retained and creation fails");
        Require(std::filesystem::read_symlink(link) == source,
                "creation failure leaves the existing desktop link intact");
        Require(LaunchDesktopTarget(frame, TestFiles::Filename(link), {}, error),
                "native association opens actual desktop link");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!std::filesystem::exists(root / "opened.json") && std::chrono::steady_clock::now() < deadline) {
            wxYield();
            wxMilliSleep(10);
        }
        Require(std::filesystem::exists(root / "opened.json"), "actual desktop-link handler publishes opened file");
#endif
    }
    named.Check(frame);
    if (mode == "properties") {
        Require(frame.ShowFileProperties(error), "actual file manager accepts native Properties request");
        TestFiles::WriteBytes(root / "properties-accepted", "accepted");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while (!std::filesystem::exists(root / "properties-observed") && std::chrono::steady_clock::now() < deadline) {
            wxYield();
            wxMilliSleep(10);
        }
        Require(std::filesystem::exists(root / "properties-observed"),
                "external native observer sees Properties window");
    } else {
        Require(!frame.ShowFileProperties(error) && !error.empty(),
                "absent file-manager Properties capability reports failure");
    }
    named.Check(frame);
    frame.Editor()->Send(Message::SetReadOnly, 0);
    frame.Editor()->Send(Message::Redo);
    Require(TestEditor::Text(&frame).ends_with("unsaved!redo"), "shell actions retain usable pending redo");
    frame.Editor()->Send(Message::Undo);
    const State deleted(frame);
    std::filesystem::remove(source);
    Require(!frame.ShowFileProperties(error) && !error.empty(), "deleted file Properties reports failure");
    Require(!frame.CreateDesktopLink(error) && !error.empty(), "deleted file link reports failure");
    deleted.Check(frame);
    // Keep disk source available to the independent link/open observer after app exit.
    TestFiles::WriteBytes(source, "disk source bytes\r\n");
    std::puts("PASS: native file properties, desktop link and retained document state");
}
class FileActionsApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame();
        CallAfter([this, frame] {
            try {
                Menu(*frame);
                if (argc >= 4 && wxString(argv[1]) == "--native")
                    NativeActions(*frame, TestFiles::Utf8Path(wxString(argv[2]).utf8_string()), wxString(argv[3]));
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
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }

private:
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(FileActionsApp);
