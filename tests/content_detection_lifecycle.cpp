#include "native_fixture.h"
#include "app/editor_frame.h"
#include "diagnostics/print.h"
#include "editor/editor_control.h"
#include "file_command_driver.h"
#include "file_helpers.h"
#include "settings/settings_store.h"
#include "status_helpers.h"
#include "syntax_menu_helpers.h"
#include "syntax_test_helpers.h"
#include <SciLexer.h>
#include <wx/menu.h>
#include <wx/wx.h>
#include <array>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <vector>

namespace {
using Scintilla::Message;
void Require(bool value, const char* message) {
    if (!value) throw TestEditor::Failure(message);
}

void ReferenceStyles(EditorFrame* frame, const std::filesystem::path& directory, bool disabled) {
    DiagnosticPrint::Print(stderr, "content-detection phase=reference disabled={}\n", static_cast<int>(disabled));
    std::ifstream stream{std::filesystem::path(CONTENT_DETECTION_REFERENCE)};
    Require(stream.good(), "independently captured original style fixtures must exist");
    std::string line;
    unsigned samples = 0;
    while (std::getline(stream, line)) {
        if (line.empty() || line.front() == '#' || line.starts_with("no_auto")) continue;
        std::array<std::string, 7> fields;
        std::istringstream row(line);
        for (auto& field : fields)
            Require(static_cast<bool>(std::getline(row, field, '\t')), "original fixture has all fields");
        if ((fields[0] == "1") != disabled) continue;
        DiagnosticPrint::Print(stderr, "content-detection sample_index={}\n", samples + 1);
        const auto path = directory / fields[1];
        const auto bytes = TestFiles::Unhex(fields[2]);
        const auto styles = TestFiles::Unhex(fields[4]);
        TestFiles::WriteBytes(path, bytes);
        Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened, "captured file opens");
        TestSyntax::Paint(frame);
        auto* editor = frame->Editor();
        Require(editor->Send(Message::GetLexer) == std::stoi(fields[3]), "actual selected lexer matches original");
        Require(StatusMetadata(frame).Contains(" | " + wxString::FromUTF8(fields[6]) + " | "),
                "actual selected scheme matches the captured original identity");
        Require(styles.size() == bytes.size(), "captured styles cover every original byte");
        for (size_t position = 0; position < styles.size(); ++position)
            TestSyntax::Style(editor, position, static_cast<unsigned char>(styles[position]));
        Require(TestEditor::Text(frame) == bytes && !frame->DocumentIsModified() && !editor->Send(Message::CanUndo) &&
                    !editor->Send(Message::CanRedo),
                "automatic detection preserves document content and clean history");
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == bytes,
                "selected syntax never changes decoded text or saved bytes");
        ++samples;
    }
    Require(samples == 16, "both preference states retain every captured sample");
}

void Lifecycle(EditorFrame* frame, const std::filesystem::path& directory, bool disabled) {
    DiagnosticPrint::Print(stderr, "content-detection phase=lifecycle disabled={}\n", static_cast<int>(disabled));
    const std::string prefix = disabled ? "disabled-" : "enabled-";
    const std::string json = "{\n  \"key\": 1\n}\n";
    const auto source = directory / (prefix + "lifecycle.unknown");
    TestFiles::WriteBytes(source, json);
    Require(frame->Open(TestFiles::Filename(source)).status == OpenStatus::Opened, "lifecycle source opens");
    const auto automaticLexer = disabled ? SCLEX_NULL : SCLEX_JSON;
    TestSyntax::SelectScheme(frame, "Python");
    std::fputs("content-detection phase=manual-python\n", stderr);
    TestSyntax::Paint(frame);
    Require(frame->Editor()->Send(Message::GetLexer) == SCLEX_PYTHON, "manual scheme bypasses content preference");
    TestSyntax::Style(frame->Editor(), 0, SCE_PY_OPERATOR);
    const auto revert = frame->GetMenuBar()->FindMenuItem("File", "Revert");
    Require(revert != wxNOT_FOUND, "actual Revert menu is present");
    TestSyntax::Command(frame, revert);
    std::fputs("content-detection phase=revert\n", stderr);
    Require(frame->DocumentLanguageOverride() == SyntaxLanguage::Python &&
                frame->Editor()->Send(Message::GetLexer) == SCLEX_PYTHON,
            "same-path reload retains the manual scheme");
    const auto current = directory / (prefix + "current.unknown");
    {
        NativeDialogs::FileCommandDriver save(NativeDialogs::FileDialogProfile::Save, wxID_CANCEL,
                                              TestFiles::Filename(current));
        TestSyntax::Command(frame, wxID_SAVEAS);
        std::fputs("content-detection phase=save-current\n", stderr);
        save.Stop();
        Require(save.choosers == 1 && !save.errors && TestFiles::Bytes(current) == json,
                "native current-scheme Save As writes exact independent bytes");
    }
    Require(frame->DocumentLanguageOverride() == SyntaxLanguage::Python, "current filter retains explicit scheme");
    const auto automatic = directory / (prefix + "automatic.unknown");
    {
        NativeDialogs::FileCommandDriver save(NativeDialogs::FileDialogProfile::Save, wxID_CANCEL,
                                              TestFiles::Filename(automatic), {}, "All Files");
        TestSyntax::Command(frame, wxID_SAVEAS);
        std::fputs("content-detection phase=save-all-files\n", stderr);
        save.Stop();
        Require(save.choosers == 1 && !save.errors && TestFiles::Bytes(automatic) == json,
                "native All Files Save As writes exact independent bytes");
    }
    Require(!frame->DocumentLanguageOverride() && frame->Editor()->Send(Message::GetLexer) == automaticLexer,
            "All Files Save As applies the separate content preference");
    TestSyntax::SelectScheme(frame, "Automatic");
    Require(frame->Editor()->Send(Message::GetLexer) == automaticLexer, "Automatic rechecks with the imported flag");
    const auto known = directory / (prefix + "known.py");
    TestFiles::WriteBytes(known, json);
    Require(frame->Open(TestFiles::Filename(known)).status == OpenStatus::Opened &&
                frame->Editor()->Send(Message::GetLexer) == SCLEX_PYTHON && !frame->DocumentLanguageOverride(),
            "different-file Open resets manual choice and retains known extension selection");
    TestSyntax::Command(frame, wxID_NEW);
    Require(TestEditor::Text(frame).empty() && !frame->DocumentLanguageOverride() &&
                frame->Editor()->Send(Message::GetLexer) == SCLEX_NULL && !frame->DocumentIsModified(),
            "New resets file mode and scheme without changing the preference");
    Require(TestFiles::Bytes(source) == json && TestFiles::Bytes(known) == json,
            "reload and scheme changes preserve the independent source files");
}
} // namespace

class ContentDetectionLifecycleFixture {
public:
    bool Start() {
        directory_ = TestFiles::TemporaryDirectory("wxnotepad-content-detection-native");
        std::filesystem::create_directory(directory_);
        auto* initial = CreateFrame(false);
        wxTheApp->CallAfter([this, initial] { Execute(initial); });
        return true;
    }
    int Run() const {
        wxTheApp->OnRun();
        std::filesystem::remove_all(directory_);
        return result_;
    }

private:
    void Execute(EditorFrame* initial) noexcept {
        try {
            ReferenceStyles(initial, directory_, false);
            Lifecycle(initial, directory_, false);
            auto* disabled = CreateFrame(true);
            ReferenceStyles(disabled, directory_, true);
            Lifecycle(disabled, directory_, true);
            disabled->Destroy();
            std::puts("PASS: original complete style bytes, manual/Automatic/New/Open/Reload and native Save As");
            result_ = 0;
        } catch (const std::exception& error) {
            DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
        }
        initial->Destroy();
        wxTheApp->ExitMainLoop();
    }
    EditorFrame* CreateFrame(bool disabled) {
        const auto config = directory_ / (disabled ? "disabled.ini" : "enabled.ini");
        std::ofstream(config) << "[Settings]\nSaveSettings=0\nWarnLineEndings=0\nFileWatchingMode=0\n"
                                 "[Settings2]\nNoAutoDetection="
                              << disabled << "\n";
        settings_.push_back(std::make_unique<SettingsStore>(TestFiles::Filename(config)));
        auto* frame = std::make_unique<EditorFrame>(settings_.back().get()).release();
        frame->Show();
        return frame;
    }
    std::filesystem::path directory_;
    std::vector<std::unique_ptr<SettingsStore>> settings_;
    int result_ = 1;
};
WXNOTEPAD_NATIVE_FIXTURE(ContentDetectionLifecycleFixture);
