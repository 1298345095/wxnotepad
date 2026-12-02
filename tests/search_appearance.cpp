#include "diagnostics/print.h"
#include "native_search_helpers.h"
#include "settings/settings_store.h"
#include "file_helpers.h"
#include "native_search_appearance_helpers.h"
#include "native_paint_helpers.h"
#include <wx/display.h>
#include <wx/ffile.h>
#include <memory>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void CheckTransparency(EditorFrame* frame, wxDialog* dialog, wxCheckBox* option, int expectedAlpha) {
    using namespace SearchAppearanceTest;
    if (!Coordinates()) {
        Require(!option->IsEnabled() && !option->GetToolTipText().empty(),
                "Wayland reports unavailable whole-dialog opacity and preserves its portable preference");
        return;
    }
    NativeSearch::Toggle(option, false);
    const auto work = wxDisplay(frame).GetClientArea();
    frame->Move(work.x + work.width - 80, work.y + 20);
    auto backdrop = std::make_unique<wxFrame>(nullptr, wxID_ANY, "Owned dialog contrast backdrop", work.GetPosition(), work.GetSize());
    backdrop->SetBackgroundColour(wxColour(9, 63, 231));
    backdrop->Show();
    Activate(backdrop.get());
    dialog->Move(work.x + 30, work.y + 80);
    Await([&] {
        return dialog->GetScreenRect().Contains(dialog->ClientToScreen(wxPoint(dialog->GetClientSize().x - 12, 12)));
    }, "actual native dialog coordinates settle after moving inside the owned backdrop");
    const auto bounds = dialog->GetScreenRect();
    const std::array points{dialog->ClientToScreen(wxPoint(dialog->GetClientSize().x - 12, 12)),
                            wxPoint(bounds.x + bounds.width * 3 / 4, bounds.y + 12)};
    dialog->Hide();
    Activate(backdrop.get());
    std::printf("frame=%d,%d %dx%d dialog=%d,%d %dx%d points=%d,%d;%d,%d\n",
                frame->GetRect().x, frame->GetRect().y, frame->GetSize().x, frame->GetSize().y,
                bounds.x, bounds.y, bounds.width, bounds.height, points[0].x, points[0].y, points[1].x, points[1].y);
    std::array<wxColour, 2> behind;
    for (size_t index = 0; index < points.size(); ++index) {
        Await([&] { return DesktopPixel(backdrop.get(), points[index]) == wxColour(9, 63, 231); },
              "owned contrast backdrop is painted beneath dialog body and caption");
        behind[index] = DesktopPixel(backdrop.get(), points[index]);
    }
    dialog->Show();
    Activate(dialog);
    Activate(frame);
    std::array<wxColour, 2> opaque;
    for (size_t index = 0; index < points.size(); ++index) {
        Await([&] { return DesktopPixel(dialog, points[index]) != behind[index]; },
              "opaque inactive dialog reaches desktop composition before sampling");
        opaque[index] = DesktopPixel(dialog, points[index]);
    }
    Activate(dialog);
    NativeSearch::Toggle(option, true);
    Await([&] { return Alpha(dialog) == -1; }, "focused dialog remains opaque");
    Activate(frame);
    Await([&] { return Alpha(dialog) == expectedAlpha; }, "blur applies original independent dialog opacity");
    Require(Alpha(frame) == -1, "dialog blur leaves the main window's native opacity unchanged");
    for (size_t index = 0; index < points.size(); ++index) {
        const auto blend = [&](unsigned front, unsigned back) {
            return (front * expectedAlpha + back * (255 - expectedAlpha)) / 255;
        };
        const wxColour expected(blend(opaque[index].Red(), behind[index].Red()),
                                blend(opaque[index].Green(), behind[index].Green()),
                                blend(opaque[index].Blue(), behind[index].Blue()));
        Await([&] {
            const auto actual = DesktopPixel(dialog, points[index]);
            return std::abs(int(actual.Red()) - int(expected.Red())) <= 5 &&
                   std::abs(int(actual.Green()) - int(expected.Green())) <= 5 &&
                   std::abs(int(actual.Blue()) - int(expected.Blue())) <= 5;
        }, "actual dialog body and native caption pixels blend at original opacity");
    }
    Activate(dialog);
    Await([&] { return Alpha(dialog) == -1; }, "activation restores an opaque usable query dialog");
    NativeSearch::Toggle(option, false);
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
                if (argc > 1 && wxString(argv[1]) == "transparency") CheckTransparency(frame, dialog, transparency, 191);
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
                if (transparency->IsEnabled()) NativeSearch::Toggle(transparency, false);
                const int save = frame->GetMenuBar()->FindMenuItem("Settings", "Save Settings Now");
                NativeSearch::Command(frame, save);
                SettingsStore restored(path);
                Require(restored.values.findReplaceOption == (transparency->IsEnabled() ? 68 : 70),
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
