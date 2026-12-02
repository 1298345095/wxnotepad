#include "diagnostics/print.h"
#include "iso2022_expected.h"
#include "app/localization.h"
#include "multibyte_encoding_workflow_helpers.h"
#include <array>
#include <fstream>
#include <sstream>

namespace {
using MultibyteWorkflow::Codec;
using MultibyteWorkflow::Require;
const std::array<Codec, 3> codecs = {{
    {FileEncoding::Iso2022Jp, 50220, "ISO 2022 (no halfwidth Katakana)", "ISO-2022-JP", "ISO-2022-JP",
     TestFiles::Unhex("1b2442467c4b5c252b1b2842"), "日本カ"},
    {FileEncoding::CsIso2022Jp, 50221, "ISO 2022 (allow 1 byte Kana)", "CS ISO-2022-JP", "csISO2022JP",
     TestFiles::Unhex("1b2442467c4b5c1b2849361b2842"), "日本ｶ"},
    {FileEncoding::Iso2022JpSosi, 50222, "ISO 2022 (allow 1 byte Kana - SO/SI)", "ISO-2022-JP SO/SI",
     "_iso-2022-jp$SIO", TestFiles::Unhex("1b2442467c4b5c1b284a0e361b2842"), "日本ｶ"},
}};
const std::filesystem::path fixtures(ISO2022_JP_FIXTURES);

void Fixtures(EditorFrame* frame) {
    const auto path = TestFiles::TemporaryDirectory("iso2022-jp-cases.txt");
    for (const auto& codec : codecs) {
#ifdef __WXMSW__
        constexpr auto explicitCases = ".explicit.txt";
#else
        constexpr auto explicitCases = ".linux-explicit.txt";
#endif
        for (const auto* suffix : {".cases.txt", explicitCases}) {
            std::ifstream input(fixtures / ("cp" + std::to_string(codec.page) + suffix));
            Require(input.good(), "independent original case capture exists");
            for (std::string row; std::getline(input, row);) {
                if (!row.empty() && row.back() == '\r') row.pop_back();
                const auto first = row.find('\t');
                const auto second = row.find('\t', first + 1);
                const auto bytes = TestFiles::Unhex(row.substr(0, first));
                // Approved seven-bit explicit-source correction: the original
                // .cases capture fell back to native ANSI for high-bit input.
                // Keep that evidence intact; .explicit has independent numeric
                // NLS expectations for the retained selected source identity.
                if (std::string_view(suffix) == ".cases.txt" &&
                    std::ranges::any_of(bytes, [](unsigned char ch) { return ch >= 128; }))
                    continue;
                const auto expected = Iso2022Fixtures::ForHost(
                    codec.page, bytes, TestFiles::Unhex(row.substr(first + 1, second - first - 1)),
                    TestFiles::Unhex(row.substr(second + 1)));
                const auto& text = expected.text;
                const auto& saved = expected.saved;
                TestFiles::WriteBytes(path, bytes);
                const auto opened = frame->Open(TestFiles::Filename(path), codec.encoding);
                if (opened.status != OpenStatus::Opened || TestEditor::Text(frame) != text)
                    DiagnosticPrint::Print(stderr, "CP{} input {} Open {}: {}\n", codec.page, row.substr(0, first),
                                           std::to_underlying(opened.status), opened.error.utf8_string());
                Require(opened.status == OpenStatus::Opened && TestEditor::Text(frame) == text &&
                            frame->DocumentEncoding() == codec.encoding,
                        "explicit original ESC/SO/SI, malformed, NUL and cross-line Open bytes");
#ifndef __WXMSW__
                if (std::string_view(suffix) == ".linux-explicit.txt") {
                    using enum Scintilla::Message;
                    TestEditor::Append(frame, "x");
                    frame->Editor()->Send(Undo);
                    frame->Editor()->Send(SetSel, 0, std::min<size_t>(2, text.size()));
                    const auto history = frame->Editor()->Send(GetUndoActions);
                    frame->Editor()->Send(SetReadOnly, 1);
                    Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == saved &&
                                TestEditor::Text(frame) == text && frame->Editor()->Send(GetReadOnly) &&
                                frame->Editor()->Send(GetUndoActions) == history,
                            "approved Linux literal raw spans survive edit/Undo, read-only Save and byte provenance");
                    TestEditor::RequireSelection(frame->Editor(), 0,
                                                 static_cast<intptr_t>(std::min<size_t>(2, text.size())),
                                                 "raw Save preserves selection");
                    frame->Editor()->Send(SetReadOnly, 0);
                }
#endif
                Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == saved &&
                            !frame->DocumentIsModified(),
                        "ordinary Save writes independently captured canonical bytes and establishes save point");
            }
        }
    }
}

void Saves(EditorFrame* frame) {
    using enum Scintilla::Message;
    const auto path = TestFiles::TemporaryDirectory("iso2022-jp-save.txt");
    const auto copy = TestFiles::TemporaryDirectory("iso2022-jp-copy.txt");
    const auto target = TestFiles::TemporaryDirectory("iso2022-jp-as.txt");
    for (const auto& codec : codecs) {
        const auto stem = "cp" + std::to_string(codec.page) + ".loss";
        const auto sample = TestFiles::Bytes(fixtures / (stem + ".utf8"));
        const auto expected = TestFiles::Bytes(fixtures / (stem + ".bin"));
        TestFiles::WriteBytes(path, "unchanged");
        Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
                "silent-substitution save begins with UTF-8 source");
        frame->Editor()->Send(SelectAll);
        frame->Editor()->Send(BeginUndoAction);
        frame->Editor()->Send(ReplaceSel, 0, reinterpret_cast<intptr_t>(""));
        TestEditor::Append(frame, sample);
        frame->Editor()->Send(EndUndoAction);
        frame->Editor()->Send(SetSel, 1, 4);
        frame->SelectEncoding(EncodingChoice(codec.encoding));
        frame->Editor()->Send(SetReadOnly, 1);
        const auto undoActions = frame->Editor()->Send(GetUndoActions);
        int prompts = 0;
        const auto decline = [&] {
            ++prompts;
            return EncodingLossChoice::Cancel;
        };
        const auto copied = frame->SaveCopy(TestFiles::Filename(copy), decline);
        if (copied.status != SaveStatus::Saved || prompts || TestFiles::Bytes(copy) != expected ||
            TestFiles::Bytes(path) != "unchanged" || frame->DocumentPath() != TestFiles::Filename(path) ||
            !frame->DocumentIsModified() || !frame->Editor()->Send(GetReadOnly) ||
            frame->Editor()->Send(GetUndoActions) != undoActions)
            DiagnosticPrint::Print(stderr,
                                   "CP{} Copy status={} error={} prompts={} bytes={}/{} source={} path={} dirty={} "
                                   "readonly={} undo={} text={}/{}\n",
                                   codec.page, std::to_underlying(copied.status), copied.error.utf8_string(), prompts,
                                   TestFiles::Bytes(copy).size(), expected.size(), TestFiles::Bytes(path),
                                   frame->DocumentPath().utf8_string(), frame->DocumentIsModified(),
                                   frame->Editor()->Send(GetReadOnly), frame->Editor()->Send(GetUndoActions),
                                   TestEditor::Text(frame).size(), sample.size());
        Require(copied.status == SaveStatus::Saved && prompts == 0 && TestFiles::Bytes(copy) == expected &&
                    TestFiles::Bytes(path) == "unchanged" && frame->DocumentPath() == TestFiles::Filename(path) &&
                    frame->DocumentIsModified() && frame->Editor()->Send(GetReadOnly) && undoActions &&
                    frame->Editor()->Send(GetUndoActions) == undoActions && !frame->Editor()->Send(CanUndo),
                "original zero-flags Save Copy silently substitutes and retains source identity/read-only/history");
        Require(frame->SaveAs(TestFiles::Filename(TestFiles::TemporaryDirectory()), decline).status ==
                        SaveStatus::Failed &&
                    TestFiles::Bytes(path) == "unchanged" && frame->DocumentIsModified(),
                "failed Save As retains source disk and modified buffer");
        Require(frame->SaveAs(TestFiles::Filename(target), decline).status == SaveStatus::Saved && prompts == 0 &&
                    TestFiles::Bytes(target) == expected && TestEditor::Text(frame) == sample &&
                    !frame->DocumentIsModified() && frame->DocumentEncoding() == codec.encoding &&
                    frame->Editor()->Send(GetReadOnly),
                "original silent-loss Save As keeps rich buffer and current variant at save point");
        TestEditor::RequireSelection(frame->Editor(), 1, 4, "silent-loss saves retain selection");
        frame->Editor()->Send(SetReadOnly, 0);
        frame->Editor()->Send(Undo);
        Require(TestEditor::Text(frame) == "unchanged" && frame->DocumentIsModified(),
                "Undo retains prior edit boundary");
        frame->Editor()->Send(Redo);
        Require(TestEditor::Text(frame) == sample && !frame->DocumentIsModified(), "Redo restores rich save point");
        Require(frame->Save(decline, SaveTimeMode::Original).status == SaveStatus::Saved && prompts == 0 &&
                    TestFiles::Bytes(target) == expected,
                "Save with original time retains exact stateful variant bytes");
        Require(frame->NewDocument(), "saved document becomes Untitled");
        frame->SelectEncoding(EncodingChoice(codec.encoding));
        TestEditor::Append(frame, codec.text);
        Require(frame->SaveFirst(TestFiles::Filename(target)).status == SaveStatus::Saved &&
                    TestFiles::Bytes(target) == codec.bytes,
                "first Save uses independently captured exact variant bytes");
    }
}

void Defaults(EditorFrame* frame) {
    const auto path = TestFiles::TemporaryDirectory("iso2022-jp-default.txt");
    for (const auto& codec : codecs) {
        TestFiles::WriteBytes(path, codec.bytes);
        Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                    frame->DocumentEncoding() == FileEncoding::Utf8 && TestEditor::Text(frame) == codec.bytes,
                "unselected all-ASCII ISO stream remains ASCII without a new detection heuristic");
        for (const bool asciiAsUtf8 : {false, true}) {
            SettingsStore settings;
            settings.values.warnLineEndings = false;
            settings.values.fileWatching.mode = FileWatchingMode::None;
            settings.values.encoding.defaultEncoding = codec.page;
            settings.values.encoding.loadASCIIasUTF8 = asciiAsUtf8;
            wxWindowPtr<EditorFrame> configured(new EditorFrame(&settings));
            Require(configured->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                        configured->DocumentEncoding() == (asciiAsUtf8 ? FileEncoding::Utf8 : codec.encoding) &&
                        TestEditor::Text(configured.get()) == (asciiAsUtf8 ? codec.bytes : codec.text),
                    "numeric stateful default follows independent original ASCII-as-UTF8 precedence");
            configured.reset();
        }
    }
}
void LocalizedLabel(const wxString& label, const Codec& codec) {
    Require(label != codec.label, "existing Chinese language catalogs translate original variant choice");
}
class Iso2022JpApp final : public wxApp {
public:
    bool OnInit() override {
        wxString language;
        const bool localized = wxGetEnv("WXNOTEPAD_ISO2022_JP_LANGUAGE", &language);
        if (localized) AppLocalization::Initialize(static_cast<uint16_t>(wxAtoi(language)));
        settings_.values.warnLineEndings = false;
        settings_.values.fileWatching.mode = FileWatchingMode::None;
        auto* frame = new EditorFrame(&settings_);
        frame->Show();
        wxString mode;
        const bool native = wxGetEnv("WXNOTEPAD_ISO2022_JP_NATIVE_KEYS", &mode) && mode == "1";
        NativeKeys::AfterPresentation(frame, [this, frame, native, localized](bool ready) {
            try {
                Require(ready, "ISO-2022-JP workflow presents on its owned display");
                if (localized)
                    MultibyteWorkflow::LocalizedPickers(frame, codecs, "iso2022-jp-localized.txt", LocalizedLabel);
                else {
                    Fixtures(frame);
                    MultibyteWorkflow::DestinationAndReload(frame, native, codecs, "iso2022-jp-picker.txt");
                    Saves(frame);
                    Defaults(frame);
                    MultibyteWorkflow::Backups(codecs, "-iso2022-jp-backup", "backup opens exact ISO variant");
                }
                std::puts("PASS: original three ISO-2022-JP variant file workflows");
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
wxIMPLEMENT_APP(Iso2022JpApp);
