#include "diagnostics/print.h"
#include "native_search_appearance_helpers.h"
#include "native_key_helpers.h"
#include "settings/settings_store.h"
#include <wx/textctrl.h>
#include <wx/button.h>
#include <memory>
#include <optional>

namespace {
using namespace SearchAppearanceTest;
bool GeometrySettled([[maybe_unused]] wxDialog* dialog,
                     [[maybe_unused]] std::optional<int> expectedWidth = std::nullopt) {
#ifdef __WXGTK__
    if (Coordinates()) {
        auto* widget = GTK_WIDGET(dialog->GetHandle());
        auto* window = gtk_widget_get_window(widget);
        XWindowAttributes attributes{};
        if (!window || !gtk_widget_get_mapped(widget) ||
            !XGetWindowAttributes(GDK_WINDOW_XDISPLAY(window), GDK_WINDOW_XID(window), &attributes) ||
            attributes.map_state != IsViewable)
            return false;
        GdkRectangle native{};
        gdk_window_get_frame_extents(window, &native);
        return dialog->GetScreenRect() == wxRect(native.x, native.y, native.width, native.height) &&
               (!expectedWidth || native.width == *expectedWidth);
    }
#endif
    return true;
}
bool CaptureGeometrySettled(wxDialog* dialog, int widenedWidth, bool coordinates, const wxPoint& target) {
    if (!GeometrySettled(dialog, widenedWidth)) return false;
    if (!coordinates) return dialog->GetSize().x > dialog->GetMinSize().x;
    return dialog->GetPosition() == target &&
           dialog->GetScreenRect().Contains(dialog->ClientToScreen(wxPoint(dialog->GetClientSize().x - 2, 2)));
}
void ResetPosition(EditorFrame* frame, wxDialog* dialog, wxButton* reset, const wxString& path, const wxString& section,
                   int saveSettings, bool coordinates) {
    if (coordinates) NativeSearch::Click(dialog, reset->GetId());
    NativeSearch::Command(frame, saveSettings);
    IniDocument ini(path);
    ini.Load();
    Require(!ini.FindValue("FindReplaceDlgPosX", section) && !ini.FindValue("FindReplaceDlgPosY", section) &&
                ini.ReadInt("FindReplaceDlgSizeX", 0, section) > 0,
            "Reset Position removes saved offsets while retaining horizontal size");
    const int clear = frame->GetMenuBar()->FindMenuItem("Settings", "Clear Position History");
    NativeSearch::Command(frame, clear);
    ini.Load();
    Require(!ini.FindValue("FindReplaceDlgSizeX", section) &&
                !ini.FindValue("FindReplaceDlgPosX", "Window Position 1x1"),
            "Clear Position History removes all shared dialog position and width records");
}
void Run(EditorFrame* frame, const wxString& path, const wxString& mode, int expectedWidth) {
    NativeSearch::Command(frame, wxID_FIND);
    auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame), wxTextCtrl);
    auto* dialog = wxDynamicCast(query->GetParent(), wxDialog);
    auto* save = wxDynamicCast(wxWindow::FindWindowByName("Save dialog position", frame), wxButton);
    auto* reset = wxDynamicCast(wxWindow::FindWindowByName("Reset dialog position", frame), wxButton);
    Require(save && reset, "native Find has explicit Save Position and Reset Position controls");
    const auto screen = wxDisplay(frame).GetGeometry().GetSize();
    const auto section = wxString::Format("Window Position %dx%d", screen.x, screen.y);
    const int saveSettings = frame->GetMenuBar()->FindMenuItem("Settings", "Save Settings Now");
    const bool coordinates = Coordinates();
#ifdef __WXGTK__
    if (coordinates)
        Await([dialog] { return GeometrySettled(dialog); }, "native query dialog is mapped with its observed geometry");
#endif
    if (!coordinates) {
        Require(!save->IsEnabled() && !reset->IsEnabled(), "Wayland does not offer unsupported absolute positioning");
    }
    if (mode == "capture") {
        const auto target = frame->GetPosition() + wxPoint(31, 53);
        const int widenedWidth = dialog->GetSize().x + dialog->FromDIP(80);
        dialog->SetSize(wxSize(widenedWidth, dialog->GetSize().y));
        if (coordinates) dialog->Move(target);
        Await([&] { return CaptureGeometrySettled(dialog, widenedWidth, coordinates, target); },
              "actual native dialog move and horizontal resize settle");
        query->SetValue("unsubmitted draft 中文");
        if (coordinates) NativeSearch::Click(dialog, save->GetId());
        const auto position = dialog->GetPosition();
        NativeSearch::Command(frame, wxID_REPLACE);
        Require((!coordinates || dialog->GetPosition() == position) && query->GetValue() == "unsubmitted draft 中文",
                "Find/Replace switch preserves current position, width and draft");
        NativeSearch::Click(dialog, wxID_CANCEL);
        NativeSearch::Command(frame, saveSettings);
        IniDocument ini(path);
        ini.Load();
        Require(!coordinates || (ini.ReadInt("FindReplaceDlgPosX", 0, section) == 31 &&
                                 ini.ReadInt("FindReplaceDlgPosY", 0, section) == 53),
                "Save Position writes original parent-relative offsets into the shared resolution group");
        Require(ini.ReadInt("FindReplaceDlgSizeX", 0, section) > 0,
                "closing remembers widened client size in original dialog units");
        Require(ini.ReadInt("FindReplaceDlgPosX", 0, "Window Position 1x1") == 10000 &&
                    ini.ReadInt("FindReplaceDlgPosY", 0, "Window Position 1x1") == -10000,
                "saving current size preserves migratable coordinates from an absent original display");
        std::printf("CLIENT_WIDTH=%d\n", dialog->GetClientSize().x);
        std::printf("POSITION_SECTION=%s\n", section.utf8_str().data());
        std::printf("COORDINATES=%d\n", coordinates);
    } else if (mode == "shared-width") {
        const int initialWidth = dialog->GetSize().x;
        const int wider = dialog->ConvertPixelsToDialog(wxSize(initialWidth + dialog->FromDIP(110), 0)).x;
        SettingsStore peer(path);
        peer.CaptureFindReplaceWidth(screen, wider);
        Require(peer.Save(true), "a peer widens Find while it is open");
        NativeSearch::Command(frame, saveSettings);
        NativeSearch::Click(dialog, wxID_CANCEL);
        NativeSearch::Command(frame, saveSettings);
        Require(SettingsStore(path).LoadFindReplacePosition(screen).clientWidthDialogUnits == wider,
                "closing an unchanged Find after an intervening save preserves the peer's width");

        NativeSearch::Command(frame, wxID_FIND);
        Await([&] { return GeometrySettled(dialog) && dialog->GetSize().x > initialWidth; },
              "reopening Find uses the peer's wider size");
        NativeSearch::Click(dialog, wxID_CANCEL);
        peer.CaptureFindReplaceWidth(screen, 0);
        Require(peer.Save(true), "a peer resets the saved width");
        NativeSearch::Command(frame, saveSettings);
        NativeSearch::Command(frame, wxID_FIND);
        Await([&] { return GeometrySettled(dialog) && dialog->GetSize().x == initialWidth; },
              "reopening after a reset releases the cached wider dialog size");
    } else if (mode == "width-only") {
        const int widenedWidth = dialog->GetSize().x + dialog->FromDIP(80);
        dialog->SetSize(wxSize(widenedWidth, dialog->GetSize().y));
        Await([&] { return GeometrySettled(dialog, widenedWidth) && dialog->GetSize().x > dialog->GetMinSize().x; },
              "the width-only resize settles before closing Find");
        NativeSearch::Click(dialog, wxID_CANCEL);
        SettingsStore peer(path);
        peer.SetFindReplaceOffset(screen, {31, 53});
        Require(peer.Save(true), "a peer saves new coordinates after this dialog closes");
        NativeSearch::Command(frame, saveSettings);
        const auto saved = SettingsStore(path).LoadFindReplacePosition(screen);
        Require(saved.offset == wxPoint(31, 53) && saved.clientWidthDialogUnits > 0,
                "saving the closed dialog's width retains the peer's coordinates");
    } else if (mode == "restore" || mode == "reset") {
        Await([&] { return !coordinates || dialog->GetPosition() == frame->GetPosition() + wxPoint(31, 53); },
              "a fresh native process restores explicitly saved parent-relative dialog position");
        Require(std::abs(dialog->GetClientSize().x - expectedWidth) <= 2,
                "fresh process restores the observed client width from native dialog units");
        if (mode == "reset") {
            ResetPosition(frame, dialog, reset, path, section, saveSettings, coordinates);
        }
    } else if (mode == "offscreen") {
        const auto work = wxDisplay(frame).GetClientArea();
        Await([&] { return work.Contains(dialog->GetScreenRect()); },
              "removed-display and out-of-range saved offsets restore the real dialog inside current work area");
    }
    Require(NativeSearch::Text(frame->Editor()).empty() && !frame->Editor()->Send(Scintilla::Message::CanUndo),
            "dialog geometry actions preserve document and undo state");
}
class PositionApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>(wxString(argv[1]));
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        const auto run = [this, frame](bool presented) {
            try {
                Require(presented, "native main window is presented before observing parent-relative dialog geometry");
                Run(frame, wxString(argv[1]), wxString(argv[2]), argc > 3 ? wxAtoi(wxString(argv[3])) : 0);
                result_ = 0;
                frame->Destroy();
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                frame->Destroy();
            }
            ExitMainLoop();
        };
#ifdef __WXGTK__
        if (Coordinates())
            NativeKeys::AfterPresentation(frame, run);
        else
#endif
            CallAfter([run] { run(true); });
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
wxIMPLEMENT_APP(PositionApp);
