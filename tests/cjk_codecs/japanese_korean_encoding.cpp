#include "app/editor_frame.h"
#include "app/localization.h"
#include "diagnostics/print.h"
#include "editor_test_helpers.h"
#include "file_helpers.h"
#include "multibyte_encoding_workflow_helpers.h"
#include "native_key_helpers.h"
#include "settings/settings_store.h"
#include <wx/wx.h>
#include <array>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace {
using MultibyteWorkflow::Codec;
using MultibyteWorkflow::Require;
const std::array<Codec, 2> codecs = {{
    {FileEncoding::Windows932, 932, "Japanese (Shift-JIS)", "Shift-JIS (CP932)", "Shift-JIS", "\xb6\xfb\xfc", "ｶ髙"},
    {FileEncoding::Windows949, 949, "Korean (Unified Hangul Code)", "Windows-949 (UHC)", "Windows-949",
     "\xb0\xa1\x81\x41", "가갂"},
}};
void Fixtures(EditorFrame* frame) {
    using Scintilla::Message;
    const auto references = std::filesystem::path(JAPANESE_KOREAN_FIXTURES);
    const auto complete = TestFiles::TemporaryDirectory("japanese-korean-complete.bin");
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
    const std::array<Fixture, 8> fixtures = {{
        {FileEncoding::Windows932, "\xb6\xfb\xfc\x5c\x7e\x81\x60\xfa\x40", "ｶ髙\\~～ⅰ",
         "\xb6\xfb\xfc\x5c\x7e\x81\x60\xfa\x40"},
        {FileEncoding::Windows932, "A\x81\x20\x81\x7f\x81", "A・・・", "A\x81\x45\x81\x45\x81\x45"},
        {FileEncoding::Windows932, std::string("A\x81\0B", 4), std::string("A・\0B", 6),
         std::string("A\x81\x45\0B", 5)},
        {FileEncoding::Windows932, "\x80\xa0\xfd\xfe\xff\xf0\x40", "\u0080\uf8f0\uf8f1\uf8f2\uf8f3\ue000",
         "\x80\xa0\xfd\xfe\xff\xf0\x40"},
        {FileEncoding::Windows949, "\xb0\xa1\x81\x41\x80\xc9\xa1\xfe\xfe\xff", "가갂\u0080\ue000\ue0bb\uf8f7",
         "\xb0\xa1\x81\x41\x80\xc9\xa1\xfe\xfe\xff"},
        {FileEncoding::Windows949, "A\x81\x20\x81\x7f\x81", "A???", "A???"},
        {FileEncoding::Windows949, std::string("A\x81\0B", 4), std::string("A?\0B", 4), std::string("A?\0B", 4)},
        {FileEncoding::Windows932, "\x87\x90\x81\xe0", "≒≒", "\x81\xe0\x81\xe0"},
    }};
    const auto path = TestFiles::TemporaryDirectory("japanese-korean-literals.bin");
    for (const auto& fixture : fixtures) {
        TestFiles::WriteBytes(path, fixture.input);
        Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened &&
                    TestEditor::Text(frame) == fixture.text && frame->DocumentEncoding() == fixture.encoding &&
                    !frame->DocumentHasBom() && !frame->DocumentIsModified() &&
                    !frame->Editor()->Send(Message::CanUndo),
                "explicit Japanese/Korean file reads independent original Unicode and source identity");
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == fixture.saved,
                "Japanese/Korean Save writes independently observed replacement/duplicate bytes");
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
                    "explicit Japanese/Korean ASCII, empty, NUL and mixed-EOL files roundtrip exactly");
        }
    }
}
void Detection(EditorFrame* frame) {
    const auto path = TestFiles::TemporaryDirectory("japanese-korean-detection.txt");
    for (const auto& codec : codecs) {
        const std::vector<const char*> aliases =
            codec.page == 932
                ? std::vector<const char*>{"Shift-JIS", "shiftjis", "csshiftjis", "cswindows31j", "mskanji",
                                           "xmscp932",  "xsjis",    "cp932",      "sjis",         "ms932"}
                : std::vector<const char*>{"Windows-949", "windows949", "ksx1001", "ksc56011987",
                                           "csksc5601",   "isoir149",   "korean",  "ksc56011989",
                                           "cp949",       "ms949",      "uhc"};
        for (const auto* alias : aliases) {
            const std::string prefix = std::string("# coding: ") + alias + "\n";
            TestFiles::WriteBytes(path, prefix + codec.bytes);
            Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                        frame->DocumentEncoding() == codec.encoding && TestEditor::Text(frame) == prefix + codec.text,
                    "original aliases select real CP932/949 decoding");
            TestFiles::WriteBytes(path, prefix + codec.text);
            Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                        frame->DocumentEncoding() == FileEncoding::Utf8,
                    "valid UTF-8 retains declaration precedence");
        }
        TestFiles::WriteBytes(path, codec.bytes);
        const auto opened = frame->Open(TestFiles::Filename(path));
        Require(opened.status != OpenStatus::Opened || (frame->DocumentEncoding() != FileEncoding::Windows932 &&
                                                        frame->DocumentEncoding() != FileEncoding::Windows949),
                "no Japanese/Korean decodability guess is introduced");
        SettingsStore settings;
        settings.values.warnLineEndings = false;
        settings.values.fileWatching.mode = FileWatchingMode::None;
        settings.values.encoding.defaultEncoding = codec.page;
        auto* configured = new EditorFrame(&settings);
        Require(configured->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                    configured->DocumentEncoding() == codec.encoding && TestEditor::Text(configured) == codec.text,
                "numeric original default selects CP932/949");
        configured->Destroy();
    }
}
void RequireLocalizedLabel(const wxString& label, const Codec& codec) {
    Require(label != codec.label, "release Chinese catalog translates the new original encoding choice");
}
class JapaneseKoreanApp final : public wxApp {
public:
    bool OnInit() override {
        wxString language;
        const bool localized = wxGetEnv("WXNOTEPAD_JAPANESE_KOREAN_LANGUAGE", &language);
        if (localized) AppLocalization::Initialize(static_cast<uint16_t>(wxAtoi(language)));
        settings_.values.warnLineEndings = false;
        settings_.values.fileWatching.mode = FileWatchingMode::None;
        auto* frame = new EditorFrame(&settings_);
        frame->Show();
        wxString mode;
        const bool native = wxGetEnv("WXNOTEPAD_JAPANESE_KOREAN_NATIVE_KEYS", &mode) && mode == "1";
        auto run = [this, frame, native, localized](bool ready) {
            try {
                Require(ready, "Japanese/Korean fixture presents on its owned display");
                if (localized)
                    MultibyteWorkflow::LocalizedPickers(frame, codecs, "localized-japanese-korean.txt",
                                                        RequireLocalizedLabel);
                else {
                    Fixtures(frame);
                    MultibyteWorkflow::DestinationAndReload(frame, native, codecs, "japanese-korean-picker.bin");
                    MultibyteWorkflow::Saves(frame, codecs, "japanese-korean");
                    Detection(frame);
                    MultibyteWorkflow::Backups(codecs, "-japanese-korean-backup",
                                               "backup loads explicit Japanese/Korean source");
                }
                std::puts("PASS: original Japanese/Korean file workflows");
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
wxIMPLEMENT_APP(JapaneseKoreanApp);
