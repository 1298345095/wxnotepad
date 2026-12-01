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
const std::array<Codec, 2> codecs = {{
    {FileEncoding::EucKr, 51949, "EUC Korean", "EUC-KR", "euc-kr", "\xb0\xa1\xf9\xd3", "가漢"},
    {FileEncoding::Johab, 1361, "Johab", "Johab", "Johab", "\x88\x61\xf7\xd3", "가漢"},
}};
void Fixtures(EditorFrame* frame) {
    using Scintilla::Message;
    const auto references = std::filesystem::path(KOREAN_MULTIBYTE_FIXTURES);
    const auto complete = TestFiles::TemporaryDirectory("korean-multibyte-complete.bin");
    for (const auto& codec : codecs) {
        TestFiles::WriteBytes(complete, TestFiles::Bytes(references / "all-single-pairs.bin"));
        Require(frame->Open(TestFiles::Filename(complete), codec.encoding).status == OpenStatus::Opened &&
                    TestEditor::Text(frame) ==
                        TestFiles::Bytes(references / ("cp" + std::to_string(codec.page) + ".utf8")),
                "every original single-byte and two-byte input produces the captured original application Unicode");
        Require(frame->Save().status == SaveStatus::Saved &&
                    TestFiles::Bytes(complete) ==
                        TestFiles::Bytes(references / ("cp" + std::to_string(codec.page) + ".saved.bin")),
                "complete original byte repertoire saves exactly the original application's canonical bytes");
    }
    struct Fixture {
        FileEncoding encoding;
        std::string input, text, saved;
    };
    // Independent Windows conversion observations, not values made by this codec.
    // Original-app captures and API exhaustive comparison: docs/encoding.md.
    const std::array<Fixture, 6> fixtures = {{
        {FileEncoding::EucKr, "\xb0\xa1\xf9\xd3\x81\x41", "가漢\u0081A", "\xb0\xa1\xf9\xd3\x81\x41"},
        {FileEncoding::Johab, "\x88\x61\xf7\xd3\x88\x63", "가漢갂", "\x88\x61\xf7\xd3\x88\x63"},
        {FileEncoding::EucKr, "A\xa1\x20\xa1\x7f\xa1", "A???", "A???"},
        {FileEncoding::Johab, "A\x88\x20\x88\x7f\x88", "A???", "A???"},
        {FileEncoding::EucKr, std::string("A\xa1\0B", 4), std::string("A?\0B", 4), std::string("A?\0B", 4)},
        {FileEncoding::Johab, std::string("A\x88\0B", 4), std::string("A?\0B", 4), std::string("A?\0B", 4)},
    }};
    const auto path = TestFiles::TemporaryDirectory("korean-multibyte-literals.bin");
    for (const auto& fixture : fixtures) {
        TestFiles::WriteBytes(path, fixture.input);
        Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened &&
                    TestEditor::Text(frame) == fixture.text && frame->DocumentEncoding() == fixture.encoding &&
                    !frame->DocumentHasBom() && !frame->DocumentIsModified() &&
                    !frame->Editor()->Send(Message::CanUndo),
                "explicit Korean multibyte file reads independent original Unicode and source identity");
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == fixture.saved,
                "Korean multibyte Save writes independently observed replacement/duplicate bytes");
    }
    for (const auto& codec : codecs) {
        for (const auto& suffix : {std::string{}, std::string("ASCII"),
                                   codec.bytes + "\r\n" + codec.bytes + "\n" + codec.bytes + std::string("\r\0", 2)}) {
            const auto expected = suffix.empty() || suffix == "ASCII"
                                      ? suffix
                                      : codec.text + "\r\n" + codec.text + "\n" + codec.text + std::string("\r\0", 2);
            TestFiles::WriteBytes(path, suffix);
            Require(frame->Open(TestFiles::Filename(path), codec.encoding).status == OpenStatus::Opened &&
                        TestEditor::Text(frame) == expected && frame->Save().status == SaveStatus::Saved &&
                        TestFiles::Bytes(path) == suffix,
                    "explicit Korean multibyte ASCII, empty, NUL and mixed-EOL files roundtrip exactly");
        }
    }
}
void Detection(EditorFrame* frame) {
    const auto path = TestFiles::TemporaryDirectory("korean-multibyte-detection.txt");
    for (const auto& codec : codecs) {
        const std::vector<const char*> aliases = codec.page == 51949
                                                     ? std::vector<const char*>{"euc-kr", "euckr", "cseuckr"}
                                                     : std::vector<const char*>{"Johab", "johab", "cp1361", "ms1361"};
        for (const auto* alias : aliases) {
            const std::string prefix = std::string("# coding: ") + alias + "\n";
            TestFiles::WriteBytes(path, prefix + codec.bytes);
            Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                        frame->DocumentEncoding() == codec.encoding && TestEditor::Text(frame) == prefix + codec.text,
                    "original aliases select real CP51949/1361 decoding");
            TestFiles::WriteBytes(path, prefix + codec.text);
            Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                        frame->DocumentEncoding() == FileEncoding::Utf8,
                    "valid UTF-8 retains declaration precedence");
        }
        TestFiles::WriteBytes(path, codec.bytes);
        const auto opened = frame->Open(TestFiles::Filename(path));
        Require(opened.status != OpenStatus::Opened || (frame->DocumentEncoding() != FileEncoding::EucKr &&
                                                        frame->DocumentEncoding() != FileEncoding::Johab),
                "no Korean multibyte decodability guess is introduced");
        SettingsStore settings;
        settings.values.warnLineEndings = false;
        settings.values.fileWatching.mode = FileWatchingMode::None;
        settings.values.encoding.defaultEncoding = codec.page;
        wxWindowPtr<EditorFrame> configured(new EditorFrame(&settings));
        Require(configured->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                    configured->DocumentEncoding() == codec.encoding &&
                    TestEditor::Text(configured.get()) == codec.text,
                "numeric original default selects CP51949/1361");
        configured.reset();
    }
}
void RequireLocalizedLabel(const wxString& label, const Codec& codec) {
    Require(label == "Johab" || label != codec.label,
            "release Chinese catalog retains original Johab name and translates EUC Korean");
}
class KoreanMultibyteApp final : public wxApp {
public:
    bool OnInit() override {
        wxString language;
        const bool localized = wxGetEnv("WXNOTEPAD_KOREAN_MULTIBYTE_LANGUAGE", &language);
        if (localized) AppLocalization::Initialize(static_cast<uint16_t>(wxAtoi(language)));
        settings_.values.warnLineEndings = false;
        settings_.values.fileWatching.mode = FileWatchingMode::None;
        auto* frame = new EditorFrame(&settings_);
        frame->Show();
        wxString mode;
        const bool native = wxGetEnv("WXNOTEPAD_KOREAN_MULTIBYTE_NATIVE_KEYS", &mode) && mode == "1";
        auto run = [this, frame, native, localized](bool ready) {
            try {
                Require(ready, "Korean multibyte fixture presents on its owned display");
                if (localized)
                    MultibyteWorkflow::LocalizedPickers(frame, codecs, "localized-korean-multibyte.txt",
                                                        RequireLocalizedLabel);
                else {
                    Fixtures(frame);
                    MultibyteWorkflow::DestinationAndReload(frame, native, codecs, "korean-multibyte-picker.bin");
                    MultibyteWorkflow::Saves(frame, codecs, "korean-multibyte");
                    Detection(frame);
                    MultibyteWorkflow::Backups(codecs, "-korean-multibyte-backup",
                                               "backup loads explicit Korean multibyte source");
                }
                std::puts("PASS: original Korean multibyte file workflows");
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
            }
            frame->Destroy();
            ExitMainLoop();
        };
        if (native)
            NativeKeys::AfterPresentation(frame, std::move(run));
        else
            CallAfter([run = std::move(run)] { run(true); });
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
wxIMPLEMENT_APP(KoreanMultibyteApp);
