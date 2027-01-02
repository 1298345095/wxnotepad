#include "native_key_helpers.h"
#include "app/localization.h"
#include "settings/settings_store.h"
#include "file_helpers.h"
#include <wx/menu.h>

namespace {
using Scintilla::Message;
constexpr size_t InlineImeMenuPosition = 4;
void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}
class ImeSettingsApp final : public wxApp {
public:
    bool OnInit() override {
        const int language = argc > 4 ? wxAtoi(argv[4]) : 1033;
        AppLocalization::Initialize(static_cast<uint16_t>(language));
        settings_ =
            std::make_unique<SettingsStore>(TestFiles::Filename(TestFiles::TemporaryDirectory() / "wxnotepad.ini"));
        auto* frame = new EditorFrame(settings_.get());
        frame->ShowWithoutActivating();
        NativeKeys::AfterPresentation(frame, [this, frame, language](bool ready) {
            try {
                Require(ready, "IME settings frame is natively presented");
                auto* bar = frame->GetMenuBar();
                const int advancedId =
                    bar->FindMenuItem(wxGetTranslation("Sett&ings"), wxGetTranslation("A&dvanced Settings"));
                Require(advancedId != wxNOT_FOUND, "Settings contains Advanced Settings");
                auto* advanced = bar->FindItem(advancedId)->GetSubMenu();
                const char* label = language == 2052   ? "使用内嵌模式输入法(&I)"
                                    : language == 1028 ? "使用內嵌模式輸入法(&I)"
                                                       : "Use &Inline Mode IME";
                const int command = advanced->FindItem(wxString::FromUTF8(label));
#ifdef __WXMSW__
                Require(command != wxNOT_FOUND, "Advanced Settings exposes original Use Inline Mode IME");
                auto* item = advanced->FindItem(command);
                Require(item->GetItemLabel() == wxString::FromUTF8(label) && item->IsCheckable(),
                        "original localized IME caption and checkbox are retained");
                Require(advanced->FindItemByPosition(InlineImeMenuPosition) == item &&
                            advanced->FindItemByPosition(InlineImeMenuPosition + 1)->IsSeparator(),
                        "IME follows delivered rendering, font, RTL and bidirectional choices before integration "
                        "separator");
                const bool expected = argc > 1 ? wxAtoi(argv[1]) != 0 : true;
                Check(*frame, command, expected);
                if (argc > 2 && argv[2] == "toggle") {
                    NativeSearch::Command(frame, command);
                    Check(*frame, command, !expected);
                }
#else
                Require(command == wxNOT_FOUND, "Linux omits the Windows IME mode command");
#endif
                if (argc > 3 && argv[3] == "explicit")
                    NativeSearch::Command(frame, bar->FindMenuItem(wxGetTranslation("Sett&ings"),
                                                                   wxGetTranslation("Save Settings &Now")));
                result_ = 0;
                frame->Close();
            } catch (const std::exception& error) {
                std::fprintf(stderr, "FAIL: %s\n", error.what());
                frame->Destroy();
                ExitMainLoop();
            }
        });
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }

private:
    static void Check(EditorFrame& frame, int command, bool inlineMode) {
        frame.UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(frame.Editor()->Send(Message::GetIMEInteraction) ==
                        static_cast<intptr_t>(inlineMode ? Scintilla::IMEInteraction::Inline
                                                         : Scintilla::IMEInteraction::Windowed) &&
                    frame.GetMenuBar()->IsChecked(command) == inlineMode,
                "INI import, actual editor IME interaction and native menu check agree");
    }
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(ImeSettingsApp);
