#include "diagnostics/print.h"
#include "native_search_helpers.h"
#include "settings/settings_store.h"
#include "file_helpers.h"
#include <wx/display.h>
#include <wx/ffile.h>
#include <memory>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
class AppearanceApp final : public wxApp {
public:
    bool OnInit() override {
        CallAfter([this] {
            EditorFrame* frame = nullptr;
            try {
                TestFiles::TemporaryRoot cleanup;
                const auto path = TestFiles::Filename(cleanup.Path() / "Notepad4.ini");
                {
                    wxFFile file(path, "wb");
                    file.Write("[Settings]\nSelectOption=0\nFindReplaceOption=66\nTransparentMode=0\n"
                               "[Settings2]\nFindReplaceOpacityLevel=101\n");
                }
                SettingsStore settings(path);
                frame = new EditorFrame(&settings);
                frame->Show();
                NativeSearch::Command(frame, wxID_FIND);
                auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame), wxTextCtrl);
                auto* dialog = wxDynamicCast(query->GetParent(), wxDialog);
                auto* mono = wxDynamicCast(wxWindow::FindWindowByName("Use monospaced font", frame), wxCheckBox);
                auto* transparency = wxDynamicCast(
                    wxWindow::FindWindowByName("Transparent on losing focus", frame), wxCheckBox);
                Require(mono && transparency, "Find has its own native font and blur-transparency controls");
                Require(transparency->GetValue() && !mono->GetValue(), "original independent option bits load");
                const auto nativeFont = query->GetFont();
                query->SetValue("draft 中文 \\1");
                NativeSearch::Toggle(mono, true);
                const auto codeFont = DefaultStyleFont(settings.values.fonts, true);
                Require(query->GetFont().GetFaceName() == codeFont.GetFaceName(), "Find uses the global code font");
                NativeSearch::Command(frame, wxID_REPLACE);
                auto* replacement = wxDynamicCast(wxWindow::FindWindowByName("Replacement text", frame), wxTextCtrl);
                Require(query->GetValue() == "draft 中文 \\1" && replacement->GetFont() == query->GetFont(),
                        "Find/Replace switch retains draft and both edit fonts");
                NativeSearch::Toggle(mono, false);
                Require(query->GetFont() == nativeFont && replacement->GetFont() == nativeFont,
                        "disabling monospaced restores the native dialog font");
                NativeSearch::Toggle(mono, true);
                NativeSearch::Toggle(transparency, false);
                const int save = frame->GetMenuBar()->FindMenuItem("Settings", "Save Settings Now");
                NativeSearch::Command(frame, save);
                SettingsStore restored(path);
                Require(restored.values.findReplaceOption == 68,
                        "appearance writes only its original bits and preserves the no-wrap option");
                Require(restored.values.transparentMode == TransparentMode::Off,
                        "dialog transparency never changes the main-window preference");
                Require(NativeSearch::Text(frame->Editor()).empty() &&
                            !frame->Editor()->Send(Scintilla::Message::CanUndo),
                        "appearance changes and mode switch leave document and undo untouched");
                frame->Destroy();
                wxYield();
                frame = nullptr;
                result_ = 0;
                std::puts("PASS: Find/Replace independent appearance and original settings bits");
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                if (frame) frame->Destroy();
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
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(AppearanceApp);
