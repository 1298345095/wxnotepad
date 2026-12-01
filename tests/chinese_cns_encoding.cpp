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
const std::array<Codec, 1> codecs = {{{FileEncoding::ChineseCns, 20000, "Traditional Chinese (CNS)", "CNS (CP20000)",
                                       "x-Chinese-CNS", TestFiles::Unhex("c4a1c4a3a121"), "一丁乂"}}};
void Fixtures(EditorFrame* frame) {
    const auto path = TestFiles::TemporaryDirectory("chinese-cns.txt");
    TestFiles::WriteBytes(path, codecs[0].bytes);
    Require(frame->Open(TestFiles::Filename(path), FileEncoding::ChineseCns).status == OpenStatus::Opened &&
                TestEditor::Text(frame) == codecs[0].text && frame->DocumentEncoding() == FileEncoding::ChineseCns,
            "explicit CNS source retains original plane 1 and low-trail plane 2 mappings");
    const std::filesystem::path fixtures(CHINESE_CNS_FIXTURES);
    TestFiles::WriteBytes(path, TestFiles::Bytes(fixtures / "all-sequences.bin"));
    Require(frame->Open(TestFiles::Filename(path), FileEncoding::ChineseCns).status == OpenStatus::Opened &&
                TestEditor::Text(frame) == TestFiles::Bytes(fixtures / "cp20000.utf8"),
            "complete file Open matches independent original byte framing and malformed replacement");
    Require(frame->Save([] { return EncodingLossChoice::Replace; }).status == SaveStatus::Saved &&
                TestFiles::Bytes(path) == TestFiles::Bytes(fixtures / "cp20000.saved.bin"),
            "complete file Save writes independent original canonical and substitution bytes");
    for (const auto& bytes : {std::string{}, std::string("ASCII"),
                              codecs[0].bytes + "\r\n" + codecs[0].bytes + "\n" + std::string("\0\r", 2)}) {
        const auto text = bytes.empty() || bytes == "ASCII"
                              ? bytes
                              : codecs[0].text + "\r\n" + codecs[0].text + "\n" + std::string("\0\r", 2);
        TestFiles::WriteBytes(path, bytes);
        Require(frame->Open(TestFiles::Filename(path), FileEncoding::ChineseCns).status == OpenStatus::Opened &&
                    TestEditor::Text(frame) == text && frame->Save().status == SaveStatus::Saved &&
                    TestFiles::Bytes(path) == bytes,
                "CP20000 empty, ASCII, NUL and mixed newlines retain exact file bytes");
    }
}
void Detection(EditorFrame* frame) {
    const auto path = TestFiles::TemporaryDirectory("chinese-cns-detection.txt");
    for (const auto& codec : codecs) {
        const std::vector<const char*> aliases = {"x-Chinese-CNS", "xchinesecns"};
        for (const auto* alias : aliases) {
            const std::string prefix = std::string("# coding: ") + alias + "\n";
            TestFiles::WriteBytes(path, prefix + codec.bytes);
            Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                        frame->DocumentEncoding() == codec.encoding && TestEditor::Text(frame) == prefix + codec.text,
                    "original aliases select real CP20000 decoding");
            TestFiles::WriteBytes(path, prefix + codec.text);
            Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                        frame->DocumentEncoding() == FileEncoding::Utf8,
                    "valid UTF-8 retains declaration precedence");
        }
        TestFiles::WriteBytes(path, codec.bytes);
        const auto opened = frame->Open(TestFiles::Filename(path));
        Require(opened.status != OpenStatus::Opened || frame->DocumentEncoding() != FileEncoding::ChineseCns,
                "no CP20000 decodability guess is introduced");
        SettingsStore settings;
        settings.values.warnLineEndings = false;
        settings.values.fileWatching.mode = FileWatchingMode::None;
        settings.values.encoding.defaultEncoding = codec.page;
        wxWindowPtr<EditorFrame> configured(new EditorFrame(&settings));
        Require(configured->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                    configured->DocumentEncoding() == codec.encoding &&
                    TestEditor::Text(configured.get()) == codec.text,
                "numeric original default selects CP20000");
        configured.reset();
    }
}
void RequireLocalizedLabel(const wxString& label, const Codec& codec) {
    Require(label != codec.label, "release Chinese catalog translates the new original encoding choice");
}
void SelectionDiagnostic(EditorFrame* frame, const MultibyteWorkflow::EncodingPicker& driver) {
    using enum Scintilla::Message;
    std::println(stderr, "CP20000 F9 shown={} found={} initial={} encoding={} metadata={} redo={} caret={} dirty={}",
                 driver.shown, driver.found, driver.initial.utf8_string(),
                 std::to_underlying(frame->DocumentEncoding()), StatusMetadata(frame).utf8_string(),
                 frame->Editor()->Send(CanRedo), frame->Editor()->Send(GetCurrentPos), frame->DocumentIsModified());
}
class ChineseCnsApp final : public wxApp {
public:
    bool OnInit() override {
        wxString language;
        const bool localized = wxGetEnv("WXNOTEPAD_CHINESE_CNS_LANGUAGE", &language);
        if (localized) AppLocalization::Initialize(static_cast<uint16_t>(wxAtoi(language)));
        settings_.values.warnLineEndings = false;
        settings_.values.fileWatching.mode = FileWatchingMode::None;
        auto* frame = new EditorFrame(&settings_);
        frame->Show();
        wxString mode;
        const bool native = wxGetEnv("WXNOTEPAD_CHINESE_CNS_NATIVE_KEYS", &mode) && mode == "1";
        auto run = [this, frame, native, localized](bool ready) {
            try {
                Require(ready, "CP20000 fixture presents on its owned display");
                if (localized)
                    MultibyteWorkflow::LocalizedPickers(frame, codecs, "localized-chinese-cns.txt",
                                                        RequireLocalizedLabel);
                else {
                    Fixtures(frame);
                    MultibyteWorkflow::DestinationAndReload(frame, native, codecs, "chinese-cns-picker.bin",
                                                            SelectionDiagnostic);
                    MultibyteWorkflow::Saves(frame, codecs, "chinese-cns");
                    Detection(frame);
                    MultibyteWorkflow::Backups(codecs, "-chinese-cns-backup", "backup loads explicit CP20000 source");
                }
                std::puts("PASS: original CP20000 file workflows");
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
wxIMPLEMENT_APP(ChineseCnsApp);
