#include "native_search_helpers.h"
#include "native_key_helpers.h"
#include "app/localization.h"
#include "settings/settings_store.h"
#include "file_helpers.h"
#include <wx/textctrl.h>
#include <wx/treectrl.h>
#include <wx/timer.h>
#include <array>
#include <print>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}
wxWindow& Find(const wxDialog& dialog, const wxString& name) {
    auto* control = wxWindow::FindWindowByName(name, &dialog);
    Require(control && control->IsShown(), "real customization control must be visible");
    return *control;
}
void CheckRows(wxDialog& dialog) {
    const std::array tools{"Style foreground", "Style background", "Style font", "Preview",
                           "Reset style",      "Previous style",   "Next style"};
    const std::array footer{"Import schemes", "Export schemes", "Reset all styles"};
    const auto field = Find(dialog, "Style settings").GetRect();
    const auto first = Find(dialog, tools.front()).GetRect();
    const auto bottom = Find(dialog, footer.front()).GetRect();
    std::println("buttons: field x={} right={}, tools x={} height={}, footer height={}", field.x, field.GetRight(),
                 first.x, first.height, bottom.height);
    for (const auto* name : tools) {
        const auto bounds = Find(dialog, name).GetRect();
        std::println("  {}: x={} y={} width={} height={}", name, bounds.x, bounds.y, bounds.width, bounds.height);
        Require(bounds.y == first.y && bounds.height == first.height,
                "text and navigation buttons must share their top edge and height");
    }
    Require(first.x == field.x && Find(dialog, tools.back()).GetRect().GetRight() == field.GetRight(),
            "tool buttons must align with both edges of the style fields");
    for (const auto* name : footer) {
        const auto bounds = Find(dialog, name).GetRect();
        Require(bounds.y == bottom.y && bounds.height == first.height,
                "footer and tool buttons must use one native minimum height");
    }
    for (const int id : {wxID_OK, wxID_CANCEL}) {
        const auto bounds = dialog.FindWindow(id)->GetRect();
        Require(bounds.y == bottom.y && bounds.height == first.height,
                "native acceptance buttons must align with the footer buttons");
    }
    Require(bottom.x == field.x, "footer begins at the style fields' left edge");
    const int right = std::max(dialog.FindWindow(wxID_OK)->GetRect().GetRight(),
                               dialog.FindWindow(wxID_CANCEL)->GetRect().GetRight());
    Require(right == field.GetRight(), "native acceptance buttons end at the style fields' right edge");
}
class ButtonsDriver final : public wxTimer {
public:
    std::string error;
    bool shown = false;
    ButtonsDriver() { Start(30); }
    void Notify() override {
        for (auto* window : wxTopLevelWindows) {
            auto* dialog = wxDynamicCast(window, wxDialog);
            if (!dialog || !dialog->IsModal()) continue;
            Stop();
            shown = true;
            try {
                CheckRows(*dialog);
                auto& tree = static_cast<wxTreeCtrl&>(Find(*dialog, "Scheme styles"));
                Require(NativeDialogs::SelectTreeLabel(tree, wxGetTranslation("Default Code Style")),
                        "global style can show both button swatches");
                auto& edit = static_cast<wxTextCtrl&>(Find(*dialog, "Style settings"));
                edit.SetValue("fore:#1265AB; back:#EEDDC0");
                dialog->Layout();
                CheckRows(*dialog);
                dialog->SetClientSize(dialog->GetClientSize() + dialog->FromDIP(wxSize(120, 100)));
                dialog->Layout();
                CheckRows(*dialog);
            } catch (const std::exception& failure) {
                error = failure.what();
            }
            dialog->EndModal(wxID_CANCEL);
            break;
        }
    }
};
class ButtonsApp final : public wxApp {
public:
    bool OnInit() override {
        wxString language;
        wxGetEnv("WXNOTEPAD_DIALOG_LANGUAGE", &language);
        AppLocalization::Initialize(static_cast<uint16_t>(wxAtoi(language)));
        path_ = TestFiles::TemporaryDirectory("syntax-dialog-buttons.ini");
        TestFiles::WriteBytes(path_, "[Settings]\nSaveSettings=0\n");
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(path_));
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool ready) {
            try {
                Require(ready, "owned editor must be presented");
                const auto before = settings_->values.fonts;
                ButtonsDriver driver;
                NativeSearch::Command(
                    frame, frame->GetMenuBar()->FindMenuItem(wxGetTranslation("Sche&me"),
                                                             wxGetTranslation("&Customize Schemes...\tCtrl+F12")));
                Require(driver.shown && driver.error.empty(),
                        driver.error.empty() ? "actual dialog must open" : driver.error.c_str());
                Require(settings_->values.fonts == before, "layout interactions cancel without saving styles");
                result_ = 0;
            } catch (const std::exception& error) {
                std::println(stderr, "syntax dialog buttons: {}", error.what());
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
wxIMPLEMENT_APP(ButtonsApp);
