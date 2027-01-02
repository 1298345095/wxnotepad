#include "diagnostics/print.h"
#include "native_search_helpers.h"
#include "settings/settings_store.h"
#include "file_helpers.h"
#include "native_search_appearance_helpers.h"
#include "native_paint_helpers.h"
#include "app/localization.h"
#include <wx/display.h>
#include <wx/ffile.h>
#include <wx/choice.h>
#include <memory>

namespace {
constexpr long EnglishLanguageId = 1033;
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
    auto backdrop = std::make_unique<wxFrame>(nullptr, wxID_ANY, "Owned dialog contrast backdrop", work.GetPosition(),
                                              work.GetSize());
    backdrop->SetBackgroundColour(wxColour(9, 63, 231));
    backdrop->Show();
    Activate(backdrop.get());
    dialog->Move(work.x + 30, work.y + 80);
    Await(
        [&] {
            return dialog->GetScreenRect().Contains(
                dialog->ClientToScreen(wxPoint(dialog->GetClientSize().x - 12, 12)));
        },
        "actual native dialog coordinates settle after moving inside the owned backdrop");
    const auto bounds = dialog->GetScreenRect();
    const std::array points{dialog->ClientToScreen(wxPoint(dialog->GetClientSize().x - 12, 12)),
                            wxPoint(bounds.x + bounds.width * 3 / 4, bounds.y + 12)};
    dialog->Hide();
    Activate(backdrop.get());
    std::printf("frame=%d,%d %dx%d dialog=%d,%d %dx%d points=%d,%d;%d,%d\n", frame->GetRect().x, frame->GetRect().y,
                frame->GetSize().x, frame->GetSize().y, bounds.x, bounds.y, bounds.width, bounds.height, points[0].x,
                points[0].y, points[1].x, points[1].y);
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
        auto previous = DesktopPixel(dialog, points[index]);
        auto stableSince = std::chrono::steady_clock::now();
        Await(
            [&] {
                const auto actual = DesktopPixel(dialog, points[index]);
                if (actual != previous) {
                    previous = actual;
                    stableSince = std::chrono::steady_clock::now();
                }
                return std::chrono::steady_clock::now() - stableSince >= std::chrono::milliseconds(100);
            },
            "inactive native caption and body finish desktop composition before recording the opaque baseline");
        opaque[index] = previous;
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
        Await(
            [&] {
                const auto actual = DesktopPixel(dialog, points[index]);
                return std::abs(int(actual.Red()) - int(expected.Red())) <= 5 &&
                       std::abs(int(actual.Green()) - int(expected.Green())) <= 5 &&
                       std::abs(int(actual.Blue()) - int(expected.Blue())) <= 5;
            },
            "actual dialog body and native caption pixels blend at original opacity");
        const auto actual = DesktopPixel(dialog, points[index]);
        std::printf("composited dialog pixel%zu alpha%d: opaque=%u,%u,%u behind=%u,%u,%u actual=%u,%u,%u\n", index,
                    expectedAlpha, opaque[index].Red(), opaque[index].Green(), opaque[index].Blue(),
                    behind[index].Red(), behind[index].Green(), behind[index].Blue(), actual.Red(), actual.Green(),
                    actual.Blue());
    }
    Activate(dialog);
    Await([&] { return Alpha(dialog) == -1; }, "activation restores an opaque usable query dialog");
    wxDialog child(dialog, wxID_ANY, "Owned search modal child");
    child.SetSize(child.FromDIP(wxSize(240, 120)));
    std::exception_ptr modalFailure;
    child.CallAfter([&child, dialog, expectedAlpha, &modalFailure] {
        try {
            Activate(&child);
            Await([&] { return Alpha(dialog) == expectedAlpha; },
                  "a real modal child deactivates and fades the query dialog");
            Require(Alpha(&child) == -1, "the modal child remains opaque and usable");
        } catch (...) {
            modalFailure = std::current_exception();
        }
        child.EndModal(wxID_CANCEL);
    });
    child.ShowModal();
    if (modalFailure) std::rethrow_exception(modalFailure);
    Activate(dialog);
    Await([&] { return Alpha(dialog) == -1; }, "returning from the modal child restores the query dialog");
    NativeSearch::Toggle(option, false);
}
void CheckFonts(EditorFrame* frame, SettingsStore& settings, wxTextCtrl* query, wxCheckBox* mono) {
    const auto nativeFont = query->GetFont();
    query->SetValue("draft 中文 \\1");
    NativeSearch::Toggle(mono, true);
    const auto codeFont = DefaultStyleFont(settings.values.fonts, true);
    Require(query->GetFont().GetFaceName() == codeFont.GetFaceName(), "Find uses the global code font");
    auto* findHistory = wxDynamicCast(wxWindow::FindWindowByName("Find history", frame), wxChoice);
    auto* replaceHistory = wxDynamicCast(wxWindow::FindWindowByName("Replace history", frame), wxChoice);
    Require(findHistory && replaceHistory && findHistory->GetFont() == query->GetFont() &&
                replaceHistory->GetFont() == query->GetFont(),
            "native search history choices follow the same original monospaced combo font");
    Require(query->GetFont().GetFractionalPointSize() == 13 && query->GetFont().GetWeight() == wxFONTWEIGHT_NORMAL &&
                query->GetFont().GetStyle() == wxFONTSTYLE_NORMAL,
            "original mono uses global text base size with the code face and normal attributes, "
            "independent of zoom");
    const int useCode = frame->GetMenuBar()->FindMenuItem(_("Sche&me"), _("Use Default &Code Style\tShift+F12"));
    NativeSearch::Command(frame, useCode);
    Require(query->GetFont().GetFractionalPointSize() == 17 && findHistory->GetFont() == query->GetFont(),
            "an open Find dialog follows the scheme's code base size");
    NativeSearch::Command(frame, useCode);
    Require(query->GetFont().GetFractionalPointSize() == 13, "switching back restores the text base size");
    NativeSearch::Command(frame, wxID_REPLACE);
    auto* replacement = wxDynamicCast(wxWindow::FindWindowByName("Replacement text", frame), wxTextCtrl);
    Require(query->GetValue() == "draft 中文 \\1" && replacement->GetFont() == query->GetFont(),
            "Find/Replace switch retains draft and both edit fonts");
    NativeSearch::Toggle(mono, false);
    Require(query->GetFont() == nativeFont && replacement->GetFont() == nativeFont,
            "disabling monospaced restores the native dialog font");
    Require(findHistory->GetFont() == nativeFont && replaceHistory->GetFont() == nativeFont,
            "disabling monospaced restores native fonts in both history selectors");
    NativeSearch::Toggle(mono, true);
}
class AppearanceApp final : public wxApp {
public:
    bool OnInit() override {
        AppLocalization::Initialize(static_cast<uint16_t>(argc > 4 ? wxAtoi(wxString(argv[4])) : EnglishLanguageId));
        CallAfter([this] {
            EditorFrame* frame = nullptr;
            try {
                TestFiles::TemporaryRoot cleanup;
                const auto path = TestFiles::Filename(cleanup.Path() / "wxnotepad.ini");
                WriteSettings(path);
                SettingsStore settings(path);
                frame = new EditorFrame(&settings);
                frame->Show();
                auto* editor = frame->Editor();
                TestEditor::ResetStream(editor, "alpha beta\nsecond\n");
                editor->Send(Scintilla::Message::InsertText, 3, reinterpret_cast<intptr_t>("!"));
                editor->Send(Scintilla::Message::InsertText, 9, reinterpret_cast<intptr_t>("#"));
                editor->Send(Scintilla::Message::Undo);
                editor->Send(Scintilla::Message::SetSel, 9, 2);
                editor->Send(Scintilla::Message::SetZoom, 200);
                NativeSearch::Command(frame, wxID_FIND);
                auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame), wxTextCtrl);
                auto* dialog = wxDynamicCast(query->GetParent(), wxDialog);
                auto* mono = wxDynamicCast(wxWindow::FindWindowByName("Use monospaced font", frame), wxCheckBox);
                auto* transparency =
                    wxDynamicCast(wxWindow::FindWindowByName("Transparent on losing focus", frame), wxCheckBox);
                Require(mono && transparency, "Find has its own native font and blur-transparency controls");
                Require(mono->GetLabel() == _("Use monospaced font") &&
                            transparency->GetLabel() == _("Transparent on losing focus"),
                        "appearance captions use the active English or Chinese application catalog");
                Require(transparency->GetValue() && !mono->GetValue(), "original independent option bits load");
                if (argc > 1 && wxString(argv[1]) == "transparency")
                    CheckTransparency(frame, dialog, transparency, argc > 3 ? wxAtoi(wxString(argv[3])) : 191);
                if (argc > 1 && wxString(argv[1]) == "unavailable")
                    Require(!transparency->IsEnabled() && transparency->GetValue() &&
                                !transparency->GetToolTipText().empty(),
                            "unavailable backend retains the imported preference and explains its limitation");
                CheckFonts(frame, settings, query, mono);
                if (transparency->IsEnabled()) NativeSearch::Toggle(transparency, false);
                const int save = frame->GetMenuBar()->FindMenuItem(_("Sett&ings"), _("Save Settings &Now"));
                NativeSearch::Command(frame, save);
                CheckSavedAppearance(path, transparency);
                Require(NativeSearch::Text(editor) == "alp!ha beta\nsecond\n" &&
                            editor->Send(Scintilla::Message::GetAnchor) == 9 &&
                            editor->Send(Scintilla::Message::GetCurrentPos) == 2 &&
                            editor->Send(Scintilla::Message::CanUndo) && editor->Send(Scintilla::Message::CanRedo) &&
                            editor->Send(Scintilla::Message::GetModify),
                        "appearance, native focus, modal children and mode switch preserve document, reversed "
                        "selection and both undo directions");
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
    void WriteSettings(const wxString& path) {
        wxFFile file(path, "wb");
        const auto opacity =
            argc > 2 && wxString(argv[2]) == "default"
                ? wxString{}
                : wxString::Format("FindReplaceOpacityLevel=%d\n", argc > 2 ? wxAtoi(wxString(argv[2])) : 101);
        file.Write(wxString::Format("[Settings]\nSelectOption=0\nFindReplaceOption=66\nTransparentMode=0\n"
                                    "[Settings2]\nOpacityLevel=41\n%s"
                                    "[Global Styles]\nDefault Code Style=font:DejaVu Sans Mono; size:17; bold; italic\n"
                                    "Default Text Style=font:DejaVu Sans; size:13\n",
                                    opacity));
    }
    void CheckSavedAppearance(const wxString& path, wxCheckBox* transparency) {
        SettingsStore restored(path);
        Require(restored.values.findReplaceOption == (transparency->IsEnabled() ? 68 : 70),
                "appearance writes only its original bits and preserves the no-wrap option");
        Require(restored.values.transparentMode == TransparentMode::Off,
                "dialog transparency never changes the main-window preference");
        Require(restored.values.opacityLevel == 41,
                "dialog appearance retains the independent main-window opacity percentage");
        IniDocument saved(path);
        saved.Load();
        if (argc <= 2 || wxString(argv[2]) != "default")
            Require(saved.ReadInt("FindReplaceOpacityLevel", -999, "Settings2") ==
                        (argc > 2 ? wxAtoi(wxString(argv[2])) : 101),
                    "Save Settings Now preserves original load-only opacity configuration bytes");
    }
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(AppearanceApp);
