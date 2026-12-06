#include "diagnostics/print.h"
#include "status_helpers.h"
#include "app/editor_frame.h"
#include "app/localization.h"
#include <array>
#include "editor_test_helpers.h"
#include "file_helpers.h"
#include "settings/settings_store.h"
#include "native_key_helpers.h"
#include "native_dialog_helpers.h"
#include "multibyte_encoding_workflow_helpers.h"
#include <wx/wx.h>
#include <wx/windowptr.h>
#include <wx/menu.h>
#include <wx/treectrl.h>
#include <wx/timer.h>
#include <wx/listbox.h>
#include <wx/statusbr.h>
#include <cstdio>
#include <fstream>
#include <string_view>
#include <print>
#include <stdexcept>
#include <vector>
#include <utility>
#include <filesystem>

namespace {
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
using MultibyteWorkflow::Codec;
const std::array<Codec, 2> codecs = {
    {{FileEncoding::Utf7, 65000, "UTF-7", "UTF-7", "UTF-7", "+Ti1lhw-A", "中文A"},
     {FileEncoding::Hz, 52936, "Simplified Chinese (HZ-GB2312)", "HZ-GB2312", "HZ-GB-2312", "~{VPND~}A", "中文A"}}};
void Fixtures(EditorFrame* frame) {
    const auto path = TestFiles::TemporaryDirectory("utf7-hz.txt");
    for (const auto& codec : codecs) {
        const std::filesystem::path fixtures(UTF7_HZ_FIXTURES);
        std::ifstream stream(fixtures / ("cp" + std::to_string(codec.page) + ".files.tsv"));
        Require(bool(stream), "independent original/native file samples open");
        std::string row;
        while (std::getline(stream, row)) {
            const auto first = row.find('\t');
            const auto second = row.find('\t', first + 1);
            const auto input = TestFiles::Unhex(std::string_view(row).substr(0, first));
            const auto text = TestFiles::Unhex(std::string_view(row).substr(first + 1, second - first - 1));
            const auto saved = TestFiles::Unhex(std::string_view(row).substr(second + 1));
            TestFiles::WriteBytes(path, input);
            Require(frame->Open(TestFiles::Filename(path), codec.encoding).status == OpenStatus::Opened &&
                        frame->DocumentEncoding() == codec.encoding && TestEditor::Text(frame) == text,
                    "explicit UTF7/HZ native state, NUL, malformed and high-bit decoding retains source identity");
            Require(frame->Save([] { return EncodingLossChoice::Replace; }).status == SaveStatus::Saved &&
                        TestFiles::Bytes(path) == saved && TestEditor::Text(frame) == text &&
                        !frame->DocumentIsModified(),
                    "stateful Save writes independently captured canonical bytes and retains rich editor text");
        }
    }
}
void Detection(EditorFrame*) {
    const auto path = TestFiles::TemporaryDirectory("utf7-hz-default.txt");
    for (const auto& codec : codecs) {
        for (const bool asciiUtf8 : {false, true}) {
            SettingsStore settings;
            settings.values.warnLineEndings = false;
            settings.values.fileWatching.mode = FileWatchingMode::None;
            settings.values.encoding.defaultEncoding = codec.page == 65000 ? 8 : codec.page;
            settings.values.encoding.loadASCIIasUTF8 = asciiUtf8;
            wxWindowPtr<EditorFrame> configured(new EditorFrame(&settings));
            TestFiles::WriteBytes(path, codec.bytes + "\r\n");
            Require(configured->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                        configured->DocumentEncoding() == (asciiUtf8 ? FileEncoding::Utf8 : codec.encoding) &&
                        TestEditor::Text(configured.get()) == (asciiUtf8 ? codec.bytes : codec.text) + "\r\n",
                    "fixed-original seven-bit default preference controls conversion without new detection guesses");
            configured.reset();
        }
    }
}
void Utf7Saves(EditorFrame* frame) {
    using enum Scintilla::Message;
    const auto source = TestFiles::TemporaryDirectory("utf7-save-source.txt");
    const auto target = TestFiles::TemporaryDirectory("utf7-save-as.txt");
    const auto copy = TestFiles::TemporaryDirectory("utf7-save-copy.txt");
    // Independently captured fixed-original Save of this exact rich Unicode buffer.
    const auto saved = TestFiles::Unhex("412b2d2b4148354f4c6467393367412d0d0a4100420a430d");
    TestFiles::WriteBytes(source, "old");
    Require(frame->Open(TestFiles::Filename(source), FileEncoding::Utf8).status == OpenStatus::Opened,
            "UTF7 Save starts with a UTF8 source");
    frame->Editor()->Send(SelectAll);
    frame->Editor()->Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("A+~中😀\r\n"));
    frame->Editor()->Send(AppendText, 6, reinterpret_cast<intptr_t>("A\0B\nC\r"));
    const auto text = TestEditor::Text(frame);
    frame->SelectEncoding(EncodingChoice(FileEncoding::Utf7));
    // Snapshot the live path: Save Copy must leave the original identity unchanged.
    const auto before = frame->DocumentPath();
    Require(frame->SaveCopy(TestFiles::Filename(copy)).status == SaveStatus::Saved && TestFiles::Bytes(copy) == saved &&
                frame->DocumentPath() == before && frame->DocumentIsModified(),
            "UTF7 Save Copy retains current/source difference and real bytes");
    Require(frame->SaveAs(TestFiles::Filename(target)).status == SaveStatus::Saved &&
                TestFiles::Bytes(target) == saved && TestEditor::Text(frame) == text && !frame->DocumentIsModified(),
            "UTF7 Save As retains every Unicode scalar, NUL and mixed newline");
    frame->Editor()->Send(Undo);
    Require(frame->DocumentIsModified(), "UTF7 save point retains Undo");
    frame->Editor()->Send(Redo);
    Require(!frame->DocumentIsModified() && TestEditor::Text(frame) == text, "UTF7 Redo restores saved rich text");
    Require(TestFiles::Bytes(source) == "old", "UTF7 exports retain source disk bytes");
}
void RequireLocalizedLabel(const wxString& label, const Codec& codec) {
    Require(codec.encoding == FileEncoding::Utf7 || label != codec.label,
            "release Chinese catalog translates the new original encoding choice");
}
void SelectionDiagnostic(EditorFrame* frame, const MultibyteWorkflow::EncodingPicker& driver) {
    using enum Scintilla::Message;
    std::println(stderr, "UTF7/HZ F9 shown={} found={} initial={} encoding={} metadata={} redo={} caret={} dirty={}",
                 driver.shown, driver.found, driver.initial.utf8_string(),
                 std::to_underlying(frame->DocumentEncoding()), StatusMetadata(frame).utf8_string(),
                 frame->Editor()->Send(CanRedo), frame->Editor()->Send(GetCurrentPos), frame->DocumentIsModified());
}
class Utf7HzApp final : public wxApp {
public:
    bool OnInit() override {
        wxString language;
        const bool localized = wxGetEnv("WXNOTEPAD_UTF7_HZ_LANGUAGE", &language);
        if (localized) AppLocalization::Initialize(static_cast<uint16_t>(wxAtoi(language)));
        settings_.values.warnLineEndings = false;
        settings_.values.fileWatching.mode = FileWatchingMode::None;
        auto* frame = new EditorFrame(&settings_);
        frame->Show();
        wxString mode;
        const bool native = wxGetEnv("WXNOTEPAD_UTF7_HZ_NATIVE_KEYS", &mode) && mode == "1";
        auto run = [this, frame, native, localized](bool ready) {
            try {
                Require(ready, "UTF7/HZ fixture presents on its owned display");
                if (localized)
                    MultibyteWorkflow::LocalizedPickers(frame, codecs, "localized-utf7-hz.txt", RequireLocalizedLabel);
                else {
                    Fixtures(frame);
                    MultibyteWorkflow::DestinationAndReload(frame, native, codecs, "utf7-hz-picker.bin",
                                                            SelectionDiagnostic);
                    Utf7Saves(frame);
                    MultibyteWorkflow::Saves(frame, std::span(codecs).subspan(1), "hz");
                    Detection(frame);
                    MultibyteWorkflow::Backups(codecs, "-utf7-hz-backup", "backup loads explicit UTF7/HZ source");
                }
                std::puts("PASS: original UTF7/HZ file workflows");
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
            }
            frame->Destroy();
            ExitMainLoop();
        };
        NativeKeys::AfterPresentation(frame, std::move(run));
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }

private:
    SettingsStore settings_;
    int result_ = 0;
};
} // namespace
wxIMPLEMENT_APP(Utf7HzApp);
