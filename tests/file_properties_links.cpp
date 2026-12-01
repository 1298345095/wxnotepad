#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include "editor_test_helpers.h"
#include "file_helpers.h"
#include "settings/settings_store.h"
#include "app/desktop_launch.h"
#include "app/localization.h"
#include <array>
#include <chrono>
#include <fstream>
#include <memory>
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
constexpr int DefaultLanguage = 1033;
int FindItem(wxMenu& menu, const char* label) {
    return menu.FindItem(wxMenuItem::GetLabelText(wxGetTranslation(label)));
}
void Menu(EditorFrame& frame, int language) {
    auto* file = frame.GetMenuBar()->GetMenu(0);
    const int properties = FindItem(*file, "Propert&ies...");
    const int containing = FindItem(*file, "Open Containing &Folder");
    const int link = FindItem(*file, "Create Desktop Lin&k");
    const int time = FindItem(*file, "Update File Time");
    Require(properties != wxNOT_FOUND && link != wxNOT_FOUND,
            "File menu exposes original properties and desktop link commands");
    if (language == 2052)
        Require(file->FindItem(properties)->GetItemLabel() == wxString::FromUTF8("属性(&I)...") &&
                    file->FindItem(link)->GetItemLabel() == wxString::FromUTF8("创建桌面链接(&K)"),
                "Simplified Chinese shell menu captions use deployed catalog");
    if (language == 1028)
        Require(file->FindItem(properties)->GetItemLabel() == wxString::FromUTF8("內容(&I)...") &&
                    file->FindItem(link)->GetItemLabel() == wxString::FromUTF8("建立桌面連結(&K)"),
                "Traditional Chinese shell menu captions use deployed catalog");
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
void DesktopLink(EditorFrame& frame, [[maybe_unused]] const std::filesystem::path& root,
                 [[maybe_unused]] const std::filesystem::path& source, const wxString& mode, wxString& error) {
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
}
void Properties(EditorFrame& frame, const std::filesystem::path& root, const wxString& mode, int language,
                wxString& error) {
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
        const wxString capabilityFailure =
            wxString::FromUTF8(language == 2052   ? "桌面文件管理器无法显示文件属性。"
                               : language == 1028 ? "桌面檔案管理員無法顯示檔案內容。"
                                                  : "The desktop file manager could not show file properties.");
        Require(error.StartsWith(capabilityFailure), "missing Properties capability uses deployed localized feedback");
    }
}
void NativeActions(EditorFrame& frame, SettingsStore& settings, const std::filesystem::path& root, const wxString& mode,
                   int language) {
    wxString error;
    const State unnamed(frame);
    Require(!frame.ShowFileProperties(error) && !error.empty(), "unnamed Properties reports an error");
    Require(!frame.CreateDesktopLink(error) && !error.empty(), "unnamed desktop link reports an error");
    const wxString missing = wxString::FromUTF8(language == 2052   ? "当前文件在磁盘上不存在。"
                                                : language == 1028 ? "目前檔案不存在於磁碟上。"
                                                                   : "The current file does not exist on disk.");
    Require(error == missing, "missing-file failure is localized through actual catalog");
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
    Require(frame.DocumentIsModified() && frame.Editor()->Send(Message::CanRedo),
            "named fixture contains a dirty buffer and pending redo before read-only mode suppresses CanRedo");
    frame.Editor()->Send(Message::SetMultipleSelection, 1);
    frame.Editor()->Send(Message::SetSelection, 5, 1);
    frame.Editor()->Send(Message::AddSelection, 12, 9);
    frame.Editor()->Send(Message::SetReadOnly, 1);
    const State named(frame);
    Require(frame.DocumentIsModified() && frame.Editor()->Send(Message::GetReadOnly) &&
                frame.Editor()->Send(Message::GetSelections) == 2,
            "named fixture contains dirty text and read-only multiple selection");
    const auto recentFiles = settings.values.recentFiles;
    auto* file = frame.GetMenuBar()->GetMenu(0);
    frame.UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(file->IsEnabled(FindItem(*file, "Propert&ies...")) &&
                file->IsEnabled(FindItem(*file, "Create Desktop Lin&k")),
            "named document enables shell actions even in read-only editing mode");
    DesktopLink(frame, root, source, mode, error);
    Require(settings.values.recentFiles == recentFiles && settings.values.saveBeforeRunningTools,
            "shell actions retain recent-file history and Save Before Running Tools preference");
    named.Check(frame);
    Properties(frame, root, mode, language, error);
    Require(settings.values.recentFiles == recentFiles && settings.values.saveBeforeRunningTools,
            "shell actions retain recent-file history and Save Before Running Tools preference");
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
        wxString configuredLanguage;
        const int language = wxGetEnv("WXNOTEPAD_FILE_ACTION_LANGUAGE", &configuredLanguage)
                                 ? wxAtoi(configuredLanguage)
                                 : DefaultLanguage;
        AppLocalization::Initialize(static_cast<uint16_t>(language));
        if (argc >= 4) {
            settings_ = std::make_unique<SettingsStore>(wxFileName(wxString(argv[2]), "owned.ini").GetFullPath());
            settings_->values.saveBeforeRunningTools = true;
            settings_->values.recentFiles = {"prior history.txt"};
        }
        auto frame = std::make_unique<EditorFrame>(settings_.get());
        CallAfter([this, frame = frame.get(), language] {
            try {
                Menu(*frame, language);
                if (argc >= 4 && wxString(argv[1]) == "--native")
                    NativeActions(*frame, *settings_, TestFiles::Utf8Path(wxString(argv[2]).utf8_string()),
                                  wxString(argv[3]), language);
                std::puts("PASS: file properties and desktop link menu");
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            }
            frame->Destroy();
            ExitMainLoop();
        });
        // wxWidgets owns top-level windows and performs deferred deletion via Destroy().
        SetTopWindow(frame.release());
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }

private:
    int result_ = 1;
    std::unique_ptr<SettingsStore> settings_;
};
} // namespace
wxIMPLEMENT_APP(FileActionsApp);
