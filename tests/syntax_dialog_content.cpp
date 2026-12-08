#include "native_search_helpers.h"
#include "native_tree_input.h"
#include "app/localization.h"
#include "settings/settings_store.h"
#include "file_helpers.h"
#include <wx/statbmp.h>
#include <wx/statbox.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/timer.h>
#include <print>

namespace {
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
template <class Control> Control& Find(wxDialog& dialog, const wxString& name) {
    auto* control = wxDynamicCast(wxWindow::FindWindowByName(name, &dialog), Control);
    Require(control && control->IsShown(), "original dialog content must exist and be visible");
    return *control;
}
size_t CheckTree(wxTreeCtrl& tree, wxTreeItemId parent) {
    size_t count = 0;
    wxTreeItemIdValue cookie;
    for (auto item = tree.GetFirstChild(parent, cookie); item.IsOk(); item = tree.GetNextChild(parent, cookie)) {
        const int image = tree.GetItemImage(item);
        Require(image >= 0 && image < tree.GetImageCount(),
                "every original scheme, group and style has a native tree icon");
        count += 1 + CheckTree(tree, item);
    }
    return count;
}
void Content(wxDialog& dialog, wxTreeCtrl& tree, bool customize) {
    // Independent counts from the pinned original's complete default trees.
    Require(CheckTree(tree, tree.GetRootItem()) == (customize ? 1518U : 114U),
            "all pinned original tree entries remain available");
    Require(tree.HasFlag(wxTR_NO_LINES), "original trees omit connecting lines");
    if (!customize) return;
    Require(tree.GetItemText(tree.GetFirstVisibleItem()) == wxGetTranslation("Global Styles"),
            "the original leading global styles remain visible for a new text document");
    Require(tree.HasFlag(wxTR_FULL_ROW_HIGHLIGHT), "customization retains full-row selection");
    auto& info = Find<wxStaticBox>(dialog, "Style information");
    Require(info.GetLabel() == wxGetTranslation("Info"), "original Info group is restored");
    auto& title = Find<wxStaticText>(dialog, "Style information title");
    Require(title.GetLabel() == wxGetTranslation("Customize Schemes") &&
                title.GetFont().GetWeight() == wxFONTWEIGHT_BOLD,
            "original customization title is visible and emphasized");
    Require(Find<wxStaticBitmap>(dialog, "Style information icon").GetBitmap().IsOk(), "original Styles icon is shown");
    const auto help = Find<wxTextCtrl>(dialog, "Style format help").GetValue();
    for (const auto* property : {"font:", "size:", "weight:", "bold", "italic", "underline", "strike", "overline",
                                 "charset:", "locale:", "fore:", "back:", "alpha:", "outline:", "eolfilled"})
        Require(help.Contains(property), "complete original style-format grammar is visible");
    Require(Find<wxButton>(dialog, "Previous style").GetBitmap().IsOk() &&
                Find<wxButton>(dialog, "Next style").GetBitmap().IsOk(),
            "previous and next style buttons have visible navigation icons");
}
wxTreeItemId Style(wxTreeCtrl& tree, const wxString& label) {
    Require(NativeDialogs::SelectTreeLabel(tree, wxGetTranslation(label)), "original style exists");
    return tree.GetSelection();
}
void Swatch(wxButton& button, const wxColour& expected) {
    const auto bitmap = button.GetBitmap();
    Require(bitmap.IsOk(), "raw style color is previewed on its chooser button");
    const auto pixels = bitmap.ConvertToImage();
    const int x = pixels.GetWidth() / 2, y = pixels.GetHeight() / 2;
    Require(wxColour(pixels.GetRed(x, y), pixels.GetGreen(x, y), pixels.GetBlue(x, y)) == expected,
            "button swatch follows the current raw style text immediately");
}
void Interaction(wxDialog& dialog, wxTreeCtrl& tree) {
    auto& edit = Find<wxTextCtrl>(dialog, "Style settings");
    Style(tree, "Default Code Style");
    const wxString value = "font:Consolas; size:13; fore:#1265AB; back:#EEDDC0; bold";
    edit.SetValue(value);
    Swatch(Find<wxButton>(dialog, "Style foreground"), wxColour("#1265AB"));
    Swatch(Find<wxButton>(dialog, "Style background"), wxColour("#EEDDC0"));
    const auto source = tree.GetSelection();
    const auto target = Style(tree, "Default Text Style");
    tree.SelectItem(source);
    NativeTreeInput::Present(dialog);
    NativeTreeInput::Drag(tree, source, target);
    NativeTreeInput::Wait([&] { return tree.GetSelection() == target && edit.GetValue() == value; },
                          "real style-to-style drag must copy the raw properties and select its destination");
    Swatch(Find<wxButton>(dialog, "Style foreground"), wxColour("#1265AB"));
    Require(NativeDialogs::SelectTreeLabel(tree, wxGetTranslation("ANSI Art")), "ANSI Art scheme exists");
    wxTreeItemIdValue cookie;
    const auto scheme = tree.GetSelection();
    for (auto item = tree.GetFirstChild(scheme, cookie); item.IsOk(); item = tree.GetNextChild(scheme, cookie)) {
        if (tree.GetItemText(item) != wxGetTranslation("Extra Line Spacing")) continue;
        tree.SelectItem(item);
        Require(!Find<wxButton>(dialog, "Style font").IsEnabled() &&
                    !Find<wxButton>(dialog, "Style foreground").IsEnabled() &&
                    !Find<wxButton>(dialog, "Style background").IsEnabled(),
                "ANSI Art spacing preserves the original style-control restrictions");
        return;
    }
    throw std::runtime_error("original ANSI Art spacing style exists");
}
class DialogDriver final : public wxTimer {
public:
    std::function<void(wxDialog&)> action;
    std::string failure;
    bool shown = false;
    DialogDriver() { Start(30); }
    void Notify() override {
        for (auto* window : wxTopLevelWindows) {
            auto* dialog = wxDynamicCast(window, wxDialog);
            if (!dialog || !dialog->IsModal()) continue;
            Stop();
            shown = true;
            try {
                action(*dialog);
            } catch (const std::exception& error) {
                failure = error.what();
            }
            dialog->EndModal(wxID_CANCEL);
            break;
        }
    }
};
class DialogContentApp final : public wxApp {
public:
    bool OnInit() override {
        wxString language, scene;
        wxGetEnv("WXNOTEPAD_DIALOG_LANGUAGE", &language);
        wxGetEnv("WXNOTEPAD_DIALOG_SCENE", &scene);
        AppLocalization::Initialize(static_cast<uint16_t>(wxAtoi(language)));
        path_ = TestFiles::TemporaryDirectory("syntax-dialog-content.ini");
        TestFiles::WriteBytes(path_, "[Settings]\nSaveSettings=0\n");
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(path_));
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame, scene](bool ready) {
            try {
                Require(ready, "owned editor must be presented");
                const auto before = settings_->values.fonts;
                const auto bytes = TestEditor::Text(frame->Editor());
                const bool chooser = scene == "chooser";
                DialogDriver driver;
                driver.action = [scene, chooser](wxDialog& dialog) {
                    auto& tree = Find<wxTreeCtrl>(dialog, chooser ? "Syntax schemes" : "Scheme styles");
                    if (scene == "interaction")
                        Interaction(dialog, tree);
                    else
                        Content(dialog, tree, !chooser);
                };
                NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem(
                                                 wxGetTranslation("Sche&me"),
                                                 wxGetTranslation(chooser ? "&Syntax Scheme...\tF12"
                                                                          : "&Customize Schemes...\tCtrl+F12")));
                Require(driver.shown && driver.failure.empty(),
                        driver.failure.empty() ? "native dialog opened" : driver.failure.c_str());
                Require(settings_->values.fonts == before && TestEditor::Text(frame->Editor()) == bytes &&
                            !frame->Editor()->Send(Scintilla::Message::CanUndo),
                        "Cancel rolls back copied styles without editing document or history");
                result_ = 0;
            } catch (const std::exception& error) {
                std::println(stderr, "syntax dialog content: {}", error.what());
            }
            frame->Close();
        });
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }

private:
    int result_ = 1;
    std::filesystem::path path_;
    std::unique_ptr<SettingsStore> settings_;
};
} // namespace
wxIMPLEMENT_APP(DialogContentApp);
