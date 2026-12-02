#include "app/localization.h"
#include "diagnostics/print.h"
#include "iso2022_expected.h"
#include "multibyte_encoding_workflow_helpers.h"
#include <array>
#include <fstream>
#include <sstream>

namespace {
#ifdef __WXMSW__
constexpr auto PlatformCases = ".converter-cases.txt";
#else
constexpr auto PlatformCases = ".linux-cases.txt";
#endif
using MultibyteWorkflow::Codec;
using MultibyteWorkflow::Require;
const std::array<Codec, 3> codecs = {{
    {FileEncoding::Iso2022Kr, 50225, "ISO 2022 Korean", "ISO-2022-KR", "ISO-2022-KR",
     TestFiles::Unhex("1b2429430e3021332a0f41"), "가나A"},
    {FileEncoding::Iso2022CnSimplified, 50227, "Simplified Chinese (ISO 2022)", "ISO-2022-CN(S)", "x-cp50227",
     TestFiles::Unhex("1b2429410e56504e440f41"), "中文A"},
    {FileEncoding::Iso2022CnTraditional, 50229, "Traditional Chinese (ISO 2022)", "ISO-2022-CN(T)", "ISO-2022-CN",
     TestFiles::Unhex("1b2429470e44211b242a4821260f41"), "一万A"},
}};
void Fixtures(EditorFrame* frame) {
    const auto path = TestFiles::TemporaryDirectory("iso2022-kr-cn-fixture.bin");
    const std::filesystem::path fixtures(ISO2022_KR_CN_FIXTURES);
    for (const auto& codec : codecs) {
        std::ifstream cases(fixtures / ("cp" + std::to_string(codec.page) + PlatformCases));
        Require(cases.good(), "independent original fixture is available");
        std::string line;
        while (std::getline(cases, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const auto first = line.find('\t');
            const auto second = line.find('\t', first + 1);
            Require(first != std::string::npos && second != std::string::npos, "original case has three byte fields");
            const auto input = TestFiles::Unhex(line.substr(0, first));
            const auto expected = Iso2022Fixtures::ForHost(codec.page, input,
                                                           TestFiles::Unhex(line.substr(first + 1, second - first - 1)),
                                                           TestFiles::Unhex(line.substr(second + 1)));
            const auto& text = expected.text;
            const auto& saved = expected.saved;
            TestFiles::WriteBytes(path, input);
            Require(frame->Open(TestFiles::Filename(path), codec.encoding).status == OpenStatus::Opened &&
                        frame->DocumentEncoding() == codec.encoding && TestEditor::Text(frame) == text &&
                        !frame->DocumentIsModified() && !frame->Editor()->Send(Scintilla::Message::CanUndo),
                    "original designation, shift, NUL and malformed bytes load through the public file workflow");
            Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == saved &&
                        !frame->DocumentIsModified(),
                    "ordinary Save writes the independent original canonical file bytes");
        }
        SettingsStore defaults;
        defaults.values.encoding.defaultEncoding = static_cast<int>(codec.page);
        defaults.values.encoding.loadASCIIasUTF8 = false;
        defaults.values.warnLineEndings = false;
        defaults.values.fileWatching.mode = FileWatchingMode::None;
        wxWindowPtr<EditorFrame> configured(new EditorFrame(&defaults));
        TestFiles::WriteBytes(path, codec.bytes);
        Require(configured->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                    configured->DocumentEncoding() == codec.encoding &&
                    TestEditor::Text(configured.get()) == codec.text,
                "original numeric default decodes seven-bit ISO-2022 when ASCII preference is disabled");
    }
}
void SilentSaves(EditorFrame* frame) {
    using enum Scintilla::Message;
    const std::filesystem::path fixtures(ISO2022_KR_CN_FIXTURES);
    const auto source = TestFiles::TemporaryDirectory("iso2022-silent-source.txt");
    const auto copy = TestFiles::TemporaryDirectory("iso2022-silent-copy.txt");
    const auto target = TestFiles::TemporaryDirectory("iso2022-silent-as.txt");
    for (const auto& codec : codecs) {
        const auto prefix = "cp" + std::to_string(codec.page);
        const auto text = TestFiles::Bytes(fixtures / (prefix + ".loss.utf8"));
        const auto saved = TestFiles::Bytes(fixtures / (prefix + ".loss.bin"));
        TestFiles::WriteBytes(source, text);
        Require(frame->Open(TestFiles::Filename(source), FileEncoding::Utf8).status == OpenStatus::Opened,
                "silent replacement begins with an independent Unicode source");
        frame->Editor()->Send(SetSel, 1, 4);
        frame->SelectEncoding(EncodingChoice(codec.encoding));
        int decisions = 0;
        const auto cancel = [&] {
            ++decisions;
            return EncodingLossChoice::Cancel;
        };
        Require(frame->SaveCopy(TestFiles::Filename(copy), cancel).status == SaveStatus::Saved && decisions == 0 &&
                    TestFiles::Bytes(copy) == saved && TestFiles::Bytes(source) == text &&
                    frame->DocumentIsModified() && frame->Editor()->Send(GetAnchor) == 1 &&
                    frame->Editor()->Send(GetCurrentPos) == 4,
                "original zero-flags Save Copy substitutes without consulting a loss decision or changing selection");
        Require(frame->SaveAs(TestFiles::Filename(target), cancel).status == SaveStatus::Saved && decisions == 0 &&
                    TestFiles::Bytes(target) == saved && TestEditor::Text(frame) == text &&
                    !frame->DocumentIsModified(),
                "Save As silently substitutes exactly like original and retains the rich Unicode save point");
        frame->Editor()->Send(SetReadOnly, true);
        Require(frame->Save(cancel).status == SaveStatus::Saved && TestFiles::Bytes(target) == saved &&
                    frame->Editor()->Send(GetReadOnly),
                "read-only editor state is preserved while Save writes original bytes");
        frame->Editor()->Send(SetReadOnly, false);
    }
}
void RawFragments(EditorFrame* frame) {
#ifndef __WXMSW__
    using enum Scintilla::Message;
    const auto source = TestFiles::TemporaryDirectory("iso2022-raw-source.bin");
    const auto copy = TestFiles::TemporaryDirectory("iso2022-raw-copy.bin");
    const auto target = TestFiles::TemporaryDirectory("iso2022-raw-as.bin");
    // Both invalid UTF-8 and a valid-looking UTF-8 sequence are raw ISO input.
    const auto raw = TestFiles::Unhex("80c2a3ff");
    for (const auto& codec : codecs) {
        const auto input = codec.bytes + raw + "Z";
        TestFiles::WriteBytes(source, input);
        Require(frame->Open(TestFiles::Filename(source), codec.encoding).status == OpenStatus::Opened &&
                    TestEditor::Text(frame) == codec.text + raw + "Z",
                "Linux keeps high-bit fragments literal within an explicit ISO-2022 file");
        frame->Editor()->Send(SetSel, 1, 3);
        TestEditor::Append(frame, "!");
        frame->Editor()->Send(Undo);
        Require(TestEditor::Text(frame) == codec.text + raw + "Z" && !frame->DocumentIsModified(),
                "Undo retains raw provenance and the original save point");
        frame->Editor()->Send(Redo);
        Require(TestEditor::Text(frame) == codec.text + raw + "Z!" && frame->DocumentIsModified(),
                "Redo restores raw bytes beside edited Unicode");
        frame->Editor()->Send(InsertText, 0, reinterpret_cast<intptr_t>("X"));
        const auto rawStart = static_cast<intptr_t>(codec.text.size()) + 1;
        frame->Editor()->Send(SetSel, rawStart, rawStart + static_cast<intptr_t>(raw.size()));
        frame->Editor()->Send(ReplaceSel, 0, reinterpret_cast<intptr_t>(""));
        Require(frame->SaveCopy(TestFiles::Filename(copy)).status == SaveStatus::Saved &&
                    TestFiles::Bytes(copy) == "X" + codec.bytes + "Z!",
                "insertion before and deletion within loaded raw spans update actual saved provenance");
        frame->Editor()->Send(Undo);
        frame->Editor()->Send(Undo);
        Require(frame->SaveCopy(TestFiles::Filename(copy)).status == SaveStatus::Saved &&
                    TestFiles::Bytes(copy) == input + "!",
                "Undo restores the removed loaded raw span at its original byte offset");
        frame->Editor()->Send(Redo);
        frame->Editor()->Send(Redo);
        Require(frame->SaveCopy(TestFiles::Filename(copy)).status == SaveStatus::Saved &&
                    TestFiles::Bytes(copy) == "X" + codec.bytes + "Z!",
                "Redo removes the loaded raw provenance again and saves only the surviving text");
        frame->Editor()->Send(Undo);
        frame->Editor()->Send(Undo);
        Require(frame->SaveCopy(TestFiles::Filename(copy)).status == SaveStatus::Saved &&
                    TestFiles::Bytes(copy) == input + "!" && TestFiles::Bytes(source) == input &&
                    frame->DocumentIsModified() && frame->Editor()->Send(CanUndo),
                "Save Copy preserves invalid and valid-looking raw spans without changing source or Undo");
        Require(frame->SaveAs(TestFiles::Filename(target)).status == SaveStatus::Saved &&
                    TestFiles::Bytes(target) == input + "!" && !frame->DocumentIsModified(),
                "Save As preserves actual raw bytes without Unicode encoding them");
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(target) == input + "!",
                "ordinary Save repeats the literal raw-byte file");
    }
    std::vector<Codec> rawCodecs;
    for (const auto& codec : codecs) {
        auto item = codec;
        item.bytes += raw;
        item.text += raw;
        rawCodecs.push_back(std::move(item));
    }
    MultibyteWorkflow::Backups(rawCodecs, "-iso2022-raw-backup", "raw ISO-2022 backup source opens");
#else
    (void)frame;
#endif
}
void LocalizedLabel(const wxString& label, const Codec& codec) {
    Require(label != codec.label, "Chinese release catalogs translate each distinct original ISO-2022 label");
}
class Iso2022KrCnApp final : public wxApp {
public:
    bool OnInit() override {
        wxString language;
        const bool localized = wxGetEnv("WXNOTEPAD_ISO2022_KR_CN_LANGUAGE", &language);
        if (localized) AppLocalization::Initialize(static_cast<uint16_t>(wxAtoi(language)));
        settings_.values.warnLineEndings = false;
        settings_.values.fileWatching.mode = FileWatchingMode::None;
        auto* frame = new EditorFrame(&settings_);
        frame->Show();
        wxString mode;
        const bool native = wxGetEnv("WXNOTEPAD_ISO2022_KR_CN_NATIVE_KEYS", &mode) && mode == "1";
        NativeKeys::AfterPresentation(frame, [this, frame, native, localized](bool ready) {
            try {
                Require(ready, "ISO-2022 fixture presents on its native display");
                if (localized)
                    MultibyteWorkflow::LocalizedPickers(frame, codecs, "iso2022-localized.txt", LocalizedLabel);
                else {
                    Fixtures(frame);
                    MultibyteWorkflow::DestinationAndReload(frame, native, codecs, "iso2022-picker.bin");
                    SilentSaves(frame);
                    RawFragments(frame);
                    MultibyteWorkflow::Backups(codecs, "-iso2022-backup", "backup opens exact ISO-2022 source");
                }
                std::puts("PASS: original Korean and Chinese ISO-2022 file workflows");
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
            }
            frame->Destroy();
            ExitMainLoop();
        });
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
wxIMPLEMENT_APP(Iso2022KrCnApp);
