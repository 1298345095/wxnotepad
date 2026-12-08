#include "app/localization.h"
#include "file_helpers.h"
#include "native_tree_input.h"
#include "native_search_helpers.h"
#include "settings/settings_store.h"
#include <wx/menu.h>
#include <wx/statusbr.h>
#include <wx/listctrl.h>
#include <algorithm>
#include <memory>

namespace {
void Require(bool value, const char* message) {
    if (!value) throw TestEditor::Failure(message);
}
wxTreeItemId Find(wxTreeCtrl& tree, wxTreeItemId parent, const wxString& label) {
    wxTreeItemIdValue cookie;
    for (auto item = tree.GetFirstChild(parent, cookie); item.IsOk(); item = tree.GetNextChild(parent, cookie)) {
        if (tree.GetItemText(item) == label) return item;
        if (const auto child = Find(tree, item, label); child.IsOk()) return child;
    }
    return {};
}
wxRect TextBounds(wxTreeCtrl& tree, wxTreeItemId item) {
    wxRect bounds;
    Require(tree.GetBoundingRect(item, bounds, true), "visible native encoding label has real bounds");
    const auto first = tree.ClientToScreen(bounds.GetTopLeft());
    const auto last = tree.ClientToScreen(bounds.GetBottomRight());
    return wxRect(wxPoint(std::min(first.x, last.x), std::min(first.y, last.y)),
                  wxPoint(std::max(first.x, last.x), std::max(first.y, last.y)));
}
void ClickLabel(wxTreeCtrl& tree, wxTreeItemId item) {
    tree.EnsureVisible(item);
    wxYield();
    const auto bounds = TextBounds(tree, item);
    const auto point = wxPoint(bounds.x + bounds.width / 2, bounds.y + bounds.height / 2);
    std::printf("Pointer target: %s at %d,%d selected=%s\n", tree.GetItemText(item).utf8_str().data(), point.x, point.y,
                tree.GetItemText(tree.GetSelection()).utf8_str().data());
#ifdef __WXGTK__
    NativeTreeInput::Request(wxString::Format("click:%d,%d,1", point.x, point.y));
#else
    NativeTreeInput::SendGesture(tree, [point](HWND target) {
        NativeTreeInput::Move(target, point);
        NativeTreeInput::Mouse(MOUSEEVENTF_LEFTDOWN);
        NativeTreeInput::Mouse(MOUSEEVENTF_LEFTUP);
    });
#endif
    NativeTreeInput::Wait([&] { return tree.GetSelection() == item; },
                          "real pointer selects the visible mirrored encoding item");
}
class EncodingDialog final : public wxModalDialogHook {
public:
    explicit EncodingDialog(bool rtl = true, wxString title = _("Select Encoding"), wxString name = "Current encoding",
                            wxString group = _("Unicode"), wxString item = "UTF-8")
        : rtl_(rtl), title_(std::move(title)), name_(std::move(name)), group_(std::move(group)),
          item_(std::move(item)) {
        Register();
    }
    ~EncodingDialog() override { Unregister(); }
    std::string failure;
    bool visited = false;
    int Enter(wxDialog* dialog) override {
        if (dialog->GetTitle() != title_) return wxID_NONE;
        wxTheApp->CallAfter([this, dialog] {
            try {
                visited = true;
                auto* tree = wxDynamicCast(wxWindow::FindWindowByName(name_, dialog), wxTreeCtrl);
                Require(tree, "public Encoding More opens its production native tree");
                NativeTreeInput::Present(*dialog);
                const auto unicode = Find(*tree, tree->GetRootItem(), group_);
                const auto utf8 = Find(*tree, tree->GetRootItem(), item_);
                Require(unicode.IsOk() && utf8.IsOk(), "native tree retains Unicode hierarchy and UTF-8 choice");
                tree->Expand(unicode);
                tree->EnsureVisible(utf8);
                wxYield();
                const auto group = TextBounds(*tree, unicode);
                const auto item = TextBounds(*tree, utf8);
                const auto area = tree->GetScreenRect();
                std::printf("Encoding tree: area=%d,%d,%d,%d group=%d..%d item=%d..%d\n", area.x, area.y, area.width,
                            area.height, group.x, group.GetRight(), item.x, item.GetRight());
                if (rtl_)
                    Require(group.x > area.x + area.width / 2 && item.GetRight() < group.GetRight(),
                            "imported Other Window RTL mirrors native hierarchy and text at the right edge");
                else
                    Require(group.GetRight() < area.x + area.width / 2 && item.x > group.x,
                            "disabled Other Window RTL restores native left hierarchy indentation");
                Require(dialog->GetLayoutDirection() == wxLayout_LeftToRight,
                        "Other Window RTL leaves the surrounding dialog LTR as in the original");
                const auto ok = dialog->FindWindow(wxID_OK)->GetScreenRect();
                const auto cancel = dialog->FindWindow(wxID_CANCEL)->GetScreenRect();
#ifdef __WXMSW__
                Require(ok.x < cancel.x, "original Windows OK then Cancel button order remains LTR");
#else
                Require(cancel.x < ok.x, "native GTK Cancel then OK button order remains unchanged");
#endif
                // Separate item gestures by visiting its parent; repeated opens
                // must not become the native double-click acceptance gesture.
                ClickLabel(*tree, unicode);
                ClickLabel(*tree, utf8);
            } catch (const std::exception& error) {
                failure = error.what();
            }
            NativeSearch::Click(dialog, wxID_CANCEL);
        });
        return wxID_NONE;
    }

private:
    bool rtl_;
    wxString title_;
    wxString name_;
    wxString group_;
    wxString item_;
};
class RecentDialog final : public wxModalDialogHook {
public:
    RecentDialog() { Register(); }
    ~RecentDialog() override { Unregister(); }
    std::string failure;
    bool visited = false;
    int Enter(wxDialog* dialog) override {
        if (dialog->GetTitle() != _("Recent Files")) return wxID_NONE;
        wxTheApp->CallAfter([this, dialog] {
            try {
                visited = true;
                auto* files = wxDynamicCast(wxWindow::FindWindowByName("Recent files", dialog), wxListCtrl);
                Require(files && files->GetItemCount() == 1,
                        "public Recent Files loads the independent original INI item");
                NativeTreeInput::Present(*dialog);
                wxRect label;
                Require(files->GetItemRect(0, label, wxLIST_RECT_LABEL),
                        "native file row exposes its visible label bounds");
                const auto first = files->ClientToScreen(label.GetTopLeft());
                const auto last = files->ClientToScreen(label.GetBottomRight());
                const auto area = files->GetScreenRect();
                std::printf("Recent file label: %d..%d inside %d..%d\n", first.x, last.x, area.x, area.GetRight());
                Require(std::min(first.x, last.x) > area.x + area.width / 2,
                        "Other Window RTL places the actual native file label at the right edge");
                Require(dialog->GetLayoutDirection() == wxLayout_LeftToRight,
                        "the Recent Files container and its controls retain native LTR order");
                const auto point = wxPoint((first.x + last.x) / 2, (first.y + last.y) / 2);
#ifdef __WXGTK__
                NativeTreeInput::Request(wxString::Format("click:%d,%d,1", point.x, point.y));
#else
                NativeFocus::Activate(static_cast<HWND>(dialog->GetHandle()), static_cast<HWND>(files->GetHandle()));
                auto input = std::async(std::launch::async, [files, point] {
                    NativeTreeInput::Move(static_cast<HWND>(files->GetHandle()), point);
                    NativeTreeInput::Mouse(MOUSEEVENTF_LEFTDOWN);
                    NativeTreeInput::Mouse(MOUSEEVENTF_LEFTUP);
                });
                while (input.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
                    wxYield();
                    wxMilliSleep(10);
                }
                input.get();
#endif
                NativeTreeInput::Wait([files] { return files->GetSelectedItemCount() == 1; },
                                      "real pointer selects the mirrored file row");
            } catch (const std::exception& error) {
                failure = error.what();
            }
            NativeSearch::Click(dialog, wxID_CANCEL);
        });
        return wxID_NONE;
    }
};
class OtherWindowRtlApp final : public wxApp {
public:
    bool OnInit() override {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        AppLocalization::Initialize(1033);
        const auto ini = TestFiles::TemporaryDirectory() / "Notepad4.ini";
        TestFiles::WriteBytes(ini, "[Settings]\nSaveSettings=0\nWindowLayoutRTL=1\nSaveRecentFiles=33\n"
                                   "[Settings2]\nUILanguage=1033\n[Recent Files]\n01=/rtl327.txt\n");
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(ini));
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool ready) {
            try {
                Require(ready, "Other Window RTL fixture is natively presented");
                {
                    RecentDialog recent;
                    const int history = frame->GetMenuBar()->FindMenuItem("File", "Recent (History)...");
                    Require(history != wxNOT_FOUND, "public File Recent History command exists");
                    NativeSearch::Command(frame, history);
                    Require(recent.visited && recent.failure.empty(),
                            recent.failure.empty() ? "shows the actual recent files list" : recent.failure.c_str());
                }
                TestEditor::Append(frame, "Latin UTF-8 sample\n");
                frame->Editor()->Send(Scintilla::Message::SetSel, 2, 7);
                const auto undo = frame->Editor()->Send(Scintilla::Message::GetUndoActions);
                const auto encoding = frame->DocumentEncoding();
                const int command = frame->GetMenuBar()->FindMenuItem("File", "More...");
                Require(command != wxNOT_FOUND, "public File Encoding More command exists");
                {
                    EncodingDialog dialog;
                    NativeSearch::Command(frame, command);
                    Require(dialog.visited, "public command shows the actual native encoding dialog");
                    Require(dialog.failure.empty(), dialog.failure.c_str());
                }
                auto* menus = frame->GetMenuBar();
                const int other = menus->FindMenuItem("Settings", "Other Window");
                Require(other != wxNOT_FOUND, "Advanced Settings exposes the original Other Window checkbox");
                frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
                Require(menus->IsChecked(other), "Other Window menu reflects the imported preference");
                NativeSearch::Command(frame, other);
                {
                    EncodingDialog ltr(false);
                    NativeSearch::Command(frame, command);
                    Require(ltr.visited && ltr.failure.empty(),
                            ltr.failure.empty() ? "reopens encoding tree" : ltr.failure.c_str());
                }
                frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
                Require(!menus->IsChecked(other),
                        "Other Window toggles independently for subsequently created controls");
                const int save = menus->FindMenuItem("Settings", "Save Settings Now");
                Require(save != wxNOT_FOUND, "the public explicit settings save command exists");
                NativeSearch::Command(frame, save);
                const auto saved = TestFiles::Bytes(TestFiles::Utf8Path(settings_->Path().utf8_string()));
                const wxString ini(saved.data(), wxMBConvUTF16LE(), saved.size());
                Require(!ini.Contains("WindowLayoutRTL="),
                        "Save Settings Now removes the original false-default field even with exit saving disabled");
                NativeSearch::Command(frame, other);
                {
                    EncodingDialog scheme(true, _("Select Scheme"), "Syntax schemes", "P", _("Python Script"));
                    const int syntax = menus->FindMenuItem("Scheme", "Syntax Scheme...");
                    Require(syntax != wxNOT_FOUND, "public Syntax Scheme chooser exists");
                    NativeSearch::Command(frame, syntax);
                    Require(scheme.visited && scheme.failure.empty(),
                            scheme.failure.empty() ? "shows the actual scheme tree" : scheme.failure.c_str());
                }
                {
                    EncodingDialog styles(true, _("Customize Schemes - Default Theme"), "Scheme styles",
                                          _("Global Styles"), _("Default Code Style"));
                    const int customize = menus->FindMenuItem("Scheme", "Customize Schemes...");
                    Require(customize != wxNOT_FOUND, "public Customize Schemes chooser exists");
                    NativeSearch::Command(frame, customize);
                    Require(styles.visited && styles.failure.empty(),
                            styles.failure.empty() ? "shows the actual styles tree" : styles.failure.c_str());
                }
                std::printf("Document after browsing: length=%zu anchor=%lld caret=%lld undo=%lld before=%lld "
                            "encoding=%d before=%d language=%u\n",
                            TestEditor::Text(frame->Editor()).size(),
                            static_cast<long long>(frame->Editor()->Send(Scintilla::Message::GetAnchor)),
                            static_cast<long long>(frame->Editor()->Send(Scintilla::Message::GetCurrentPos)),
                            static_cast<long long>(frame->Editor()->Send(Scintilla::Message::GetUndoActions)),
                            static_cast<long long>(undo), static_cast<int>(frame->DocumentEncoding()),
                            static_cast<int>(encoding), settings_->values.uiLanguage);
                Require(frame->GetLayoutDirection() == wxLayout_LeftToRight &&
                            frame->Editor()->GetLayoutDirection() == wxLayout_LeftToRight &&
                            frame->GetStatusBar()->GetLayoutDirection() == wxLayout_LeftToRight,
                        "Other Window RTL leaves main window, editor and status layout LTR");
                Require(
                    TestEditor::Text(frame->Editor()) == "Latin UTF-8 sample\n" &&
                        frame->Editor()->Send(Scintilla::Message::GetAnchor) == 2 &&
                        frame->Editor()->Send(Scintilla::Message::GetCurrentPos) == 7 &&
                        frame->Editor()->Send(Scintilla::Message::GetUndoActions) == undo &&
                        frame->DocumentEncoding() == encoding && settings_->values.uiLanguage == 1033,
                    "RTL encoding browsing preserves document text, logical selection, history, encoding and language");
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
wxIMPLEMENT_APP(OtherWindowRtlApp);
