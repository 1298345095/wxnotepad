#include "diagnostics/print.h"
#include "editor_test_helpers.h"
#include "native_key_helpers.h"
#include "native_search_helpers.h"
#include "settings/settings_store.h"
#include "encoded_file_helpers.h"
#include <wx/wx.h>
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <array>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>
#include <vector>
#ifdef __WXMSW__
#include <windows.h>
#endif

namespace {
using enum Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}
void Progress(std::string_view phase) {
    DiagnosticPrint::Print(stderr, "Chinese phase: {}\n", phase);
    std::fflush(stderr);
}

using TestFiles::Unhex;

#ifdef __WXMSW__
// Fail only the real OS boundary inside this owned fixture process. No
// application hook or alternate conversion implementation enters production.
class UnavailableApi {
public:
    UnavailableApi(HMODULE module, const char* name, DWORD result)
        : address_(reinterpret_cast<void*>(GetProcAddress(module, name))) {
        Require(address_ != nullptr, "system API failure fixture resolves the actual export");
        std::memcpy(saved_.data(), address_, saved_.size());
        const std::array<unsigned char, 6> stub{0xb8,
                                                static_cast<unsigned char>(result),
                                                static_cast<unsigned char>(result >> 8),
                                                static_cast<unsigned char>(result >> 16),
                                                static_cast<unsigned char>(result >> 24),
                                                0xc3};
        Replace(stub.data());
    }
    ~UnavailableApi() { Replace(saved_.data()); }
    UnavailableApi(const UnavailableApi&) = delete;
    UnavailableApi& operator=(const UnavailableApi&) = delete;

private:
    void Replace(const unsigned char* bytes) const {
        DWORD protection = 0;
        if (!VirtualProtect(address_, saved_.size(), PAGE_EXECUTE_READWRITE, &protection)) std::abort();
        std::memcpy(address_, bytes, saved_.size());
        FlushInstructionCache(GetCurrentProcess(), address_, saved_.size());
        DWORD discarded = 0;
        if (!VirtualProtect(address_, saved_.size(), protection, &discarded)) std::abort();
    }
    void* address_;
    std::array<unsigned char, 6> saved_{};
};
#endif

void CompareState(EditorControl* editor, const std::vector<std::string>& fields, size_t offset,
                  std::string_view description) {
    const std::array messages{GetAnchor,        GetCurrentPos,    GetModify,   CanUndo,    CanRedo,    GetSelections,
                              GetMainSelection, GetSelectionMode, GetCodePage, GetEOLMode, GetReadOnly};
    if (TestEditor::Text(editor) != Unhex(fields.at(offset))) {
        DiagnosticPrint::Print(stderr, "{}: document bytes differ\n", description);
        throw TestEditor::Failure("Chinese body matches frozen original bytes");
    }
    for (size_t index = 0; index < messages.size(); ++index) {
        const auto actual = editor->Send(messages[index]);
        const auto expected = std::stoll(fields.at(offset + 1 + index));
        if (actual != expected) {
            DiagnosticPrint::Print(stderr, "{}: state {} actual={} expected={}\n", description, index,
                                   static_cast<long long>(actual), expected);
            throw TestEditor::Failure("Chinese selection/history state matches frozen original");
        }
    }
}

void ReferenceFixtures(EditorFrame* frame, std::string_view capability) {
    Progress(std::string(capability) + " frozen states");
    std::ifstream stream{std::filesystem::path(CHINESE_STATE_REFERENCE)};
    Require(stream.good(), "independent Chinese state reference is available");
    auto* editor = frame->Editor();
#ifdef __WXGTK__
    // Keep the frozen rectangle's Latin/CJK column grid independent of GTK's
    // proportional default font and separately selected CJK fallback face.
    auto fonts = editor->Fonts();
    fonts.codeStyle = fonts.textStyle = "font:Noto Sans Mono CJK SC; size:12";
    editor->SetFontSettings(fonts);
    ApplyFontSettings(*editor, SyntaxLanguage::PlainText);
    editor->Send(StyleClearAll);
#endif
    int count = 0;
    for (std::string line; std::getline(stream, line);) {
        if (line.empty() || line.starts_with('#')) continue;
        std::istringstream row(line);
        std::vector<std::string> fields;
        for (std::string field; std::getline(row, field, '\t');)
            fields.push_back(field);
        if (fields[0] != capability) continue;
        const auto before = Unhex(fields.at(4));
        const int command = std::stoi(fields.at(1));
        const auto& shape = fields.at(3);
        TestEditor::ResetStream(editor, "", 0, 0, Scintilla::EndOfLine::CrLf);
        editor->Send(AddText, before.size(), reinterpret_cast<intptr_t>(before.data()));
        editor->Send(SetSel, shape == "reverse" ? before.size() : 0,
                     shape == "reverse" || shape == "empty" ? 0 : static_cast<intptr_t>(before.size()));
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        if (shape == "multiple") {
            const auto decoded = wxString::FromUTF8(before.data(), before.size());
            const auto first = wxString(decoded[0]).utf8_string().size();
            const auto last = before.size() - wxString(decoded.Last()).utf8_string().size();
            editor->Send(SetMultipleSelection, 1);
            editor->Send(SetSelection, first, 0);
            editor->Send(AddSelection, last, before.size());
        } else if (shape == "rectangle") {
            editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Rectangle));
            editor->Send(SetRectangularSelectionAnchor, 0);
            editor->Send(SetRectangularSelectionCaret, before.size());
        }
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        NativeSearch::DispatchEvents(frame);
        editor->Send(Undo);
        NativeSearch::DispatchEvents(frame);
        if (shape == "readonly") editor->Send(SetReadOnly, 1);
        const int id = frame->GetMenuBar()->FindMenuItem(
            "Tools", command == 40213 ? "Chinese Traditional to Simplified" : "Chinese Simplified to Traditional");
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(frame->GetMenuBar()->IsEnabled(id) == !editor->Send(GetSelectionEmpty),
                "Chinese menu enablement matches original selection rule including read-only");
        NativeSearch::Command(frame, id);
        const auto description = std::format("{} command {} sample {} {}", capability, command, fields[2], shape);
        CompareState(editor, fields, 5, description + " after");
        for (intptr_t index = 0; index < editor->Send(GetSelections); ++index) {
            Require(editor->Send(GetSelectionNAnchor, index) == std::stoll(fields.at(41 + index * 2)) &&
                        editor->Send(GetSelectionNCaret, index) == std::stoll(fields.at(42 + index * 2)),
                    "Chinese conversion preserves every original selected range and direction");
        }
        editor->Send(SetReadOnly, 0);
        if (std::stoll(fields.at(9))) editor->Send(Undo);
        CompareState(editor, fields, 17, description + " undo");
        if (std::stoll(fields.at(22))) editor->Send(Redo);
        CompareState(editor, fields, 29, description + " redo");
        ++count;
    }
    Require(count == 216, "all frozen original Chinese cases for this capability were exercised");
    DiagnosticPrint::Print(stdout, "PASS: {} independent original Chinese {} selection/history states\n", count,
                           capability);
}

FileEncoding Encoding(std::string_view name) {
    for (const auto& [label, encoding] :
         {std::pair{"Utf8", FileEncoding::Utf8}, std::pair{"Utf16Le", FileEncoding::Utf16Le},
          std::pair{"Utf16Be", FileEncoding::Utf16Be}, std::pair{"Gbk", FileEncoding::Gbk},
          std::pair{"Gb18030", FileEncoding::Gb18030}, std::pair{"Big5", FileEncoding::Big5}})
        if (name == label) return encoding;
    throw TestEditor::Failure("known independently encoded Chinese fixture");
}

std::vector<std::vector<std::string>> FileFixtures(std::string_view capability) {
    std::ifstream stream{std::filesystem::path(CHINESE_FILE_REFERENCE)};
    Require(stream.good(), "independent original Chinese mapped bodies and encoded bytes are available");
    std::vector<std::vector<std::string>> rows;
    for (std::string line; std::getline(stream, line);) {
        if (line.empty() || line.starts_with('#')) continue;
        std::istringstream row(line);
        std::vector<std::string> fields;
        for (std::string field; std::getline(row, field, '\t');)
            fields.push_back(field);
        if (fields[0] == capability) rows.push_back(std::move(fields));
    }
    Require(rows.size() == 19, "every independent encoded Chinese case is present");
    return rows;
}

int Menu(EditorFrame* frame, int command) {
    return frame->GetMenuBar()->FindMenuItem("Tools", command == 40213 ? "Chinese Traditional to Simplified"
                                                                       : "Chinese Simplified to Traditional");
}

void SavedBytes(EditorFrame* frame, std::string_view capability) {
    Progress(std::string(capability) + " encoded files");
    auto* editor = frame->Editor();
    const auto directory = TestFiles::TemporaryDirectory(std::string("chinese-files-") + std::string(capability));
    std::filesystem::create_directory(directory);
    for (const auto& fields : FileFixtures(capability)) {
        const int command = std::stoi(fields[1]);
        const auto path = directory / (fields[2] + std::to_string(command));
        const TestFiles::EncodedFixture fixture{fields[2].c_str(), Encoding(fields[3]), Unhex(fields[4]),
                                                Unhex(fields[5])};
        TestFiles::WriteBytes(path, fixture.before);
        editor->Send(SetSavePoint);
        Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened,
                "open Chinese fixture through the application file boundary");
        Require(TestEditor::Text(editor) == Unhex(fields[6]), "independent source bytes decode to original body");
        const auto identity = frame->DocumentPath();
        const auto bom = frame->DocumentHasBom();
        const auto eol = editor->Send(GetEOLMode);
        editor->Send(SelectAll);
        NativeSearch::Command(frame, Menu(frame, command));
        Require(TestEditor::Text(editor) == Unhex(fields[7]) && TestFiles::Bytes(path) == fixture.before,
                "Chinese conversion matches original body without automatically saving");
        if (fields[8] == "True") {
            bool asked = false;
            Require(frame->Save([&asked] {
                             asked = true;
                             return EncodingLossChoice::Cancel;
                         }).status == SaveStatus::Cancelled &&
                        asked && TestFiles::Bytes(path) == fixture.before && editor->Send(GetModify),
                    "Chinese Big5 loss cancellation keeps original disk and unsaved converted body");
            Require(frame->Save([] { return EncodingLossChoice::Replace; }).status == SaveStatus::Saved &&
                        TestFiles::Bytes(path) == fixture.after && TestEditor::Text(editor) == Unhex(fields[7]),
                    "explicit replacement saves known Big5 loss bytes while keeping converted Unicode body");
            editor->Send(Undo);
            Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == fixture.before,
                    "Undo saves original independently encoded Big5 bytes");
            editor->Send(Redo);
            Require(frame->Save([] { return EncodingLossChoice::Replace; }).status == SaveStatus::Saved &&
                        TestFiles::Bytes(path) == fixture.after,
                    "Redo retains the existing explicit loss decision");
        } else if (fields[6] != fields[7]) {
            TestFiles::RequireSavedUndoRedo(frame, path, fixture,
                                            {"Chinese conversion saves independently encoded bytes",
                                             "Chinese Undo saves original bytes", "Chinese Redo saves mapped bytes"});
        } else {
            Require(!editor->Send(GetModify) && !editor->Send(CanUndo) && frame->Save().status == SaveStatus::Saved &&
                        TestFiles::Bytes(path) == fixture.after,
                    "unchanged Chinese output retains save point history and exact disk bytes");
        }
        Require(frame->DocumentPath() == identity && frame->DocumentEncoding() == fixture.encoding &&
                    frame->DocumentHasBom() == bom && editor->Send(GetEOLMode) == eol && !editor->Send(GetModify),
                "Chinese conversion and saves preserve file identity encoding BOM EOL and save point");
    }
    // The frame still watches the last file. TemporaryRoot removes these
    // owned files after frame teardown, without provoking a deletion prompt.
    DiagnosticPrint::Print(stdout, "PASS: {} UTF-8/UTF-16/GBK/GB18030/Big5 bytes, identity and loss decisions\n",
                           capability);
}

void NativeAnsi(EditorFrame* frame, std::string_view capability) {
    Progress(std::string(capability) + " native ANSI open");
    auto* editor = frame->Editor();
    const auto directory = TestFiles::TemporaryDirectory(std::string("chinese-ansi-") + std::string(capability));
    std::filesystem::create_directory(directory);
    const auto path = directory / "ansi.txt";
    TestFiles::WriteBytes(path, "");
    editor->Send(SetSavePoint);
    Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
            "open empty named native ANSI fixture");
    const int ansi = frame->GetMenuBar()->FindMenuItem("File", "ANSI");
    Require(ansi != wxNOT_FOUND, "native ANSI encoding command is available");
    NativeSearch::Command(frame, ansi);
    Progress(std::string(capability) + " native ANSI selected");
    const auto encoding = frame->DocumentEncoding();
    const auto identity = frame->DocumentPath();
    if (encoding == FileEncoding::Gbk || encoding == FileEncoding::Gb18030 || encoding == FileEncoding::Utf8) {
        for (const auto& fields : FileFixtures(capability)) {
            const auto format = encoding == FileEncoding::Utf8      ? "utf8-nobom"
                                : encoding == FileEncoding::Gb18030 ? "gb18030"
                                                                    : "gbk";
            if (fields[2] != format) continue;
            const auto before = Unhex(fields[6]);
            Progress(std::format("{} native ANSI {} baseline", capability, fields[1]));
            TestEditor::ResetStream(editor, "", 0, 0, Scintilla::EndOfLine::CrLf);
            editor->Send(AddText, before.size(), reinterpret_cast<intptr_t>(before.data()));
            Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == Unhex(fields[4]),
                    "native ANSI saves independently encoded original Chinese bytes");
            editor->Send(EmptyUndoBuffer);
            editor->Send(SetSavePoint);
            editor->Send(SelectAll);
            NativeSearch::Command(frame, Menu(frame, std::stoi(fields[1])));
            Progress(std::format("{} native ANSI {} save/undo/redo", capability, fields[1]));
            const TestFiles::EncodedFixture fixture{"ansi", encoding, Unhex(fields[4]), Unhex(fields[5])};
            TestFiles::RequireSavedUndoRedo(frame, path, fixture,
                                            {"native ANSI Chinese saves mapped bytes",
                                             "native ANSI Undo saves original",
                                             "native ANSI Redo saves original mapped bytes"});
        }
    } else {
        // Independent standard-codec literals for the two original mapped
        // glyphs: CP932 漢=8abf, CP949 漢=f9d3, Big5 漢=ba7e. The other
        // delivered native ANSI codecs cannot represent either Chinese glyph.
        const auto expectedBytes = [encoding](bool traditional) -> std::pair<std::string, bool> {
            switch (encoding) {
            case FileEncoding::Windows932:
                return traditional ? std::pair{Unhex("8abf"), false} : std::pair{std::string("?"), true};
            case FileEncoding::Windows949:
                return traditional ? std::pair{Unhex("f9d3"), false} : std::pair{std::string("?"), true};
            case FileEncoding::Big5:
                return traditional ? std::pair{Unhex("ba7e"), false} : std::pair{std::string("?"), true};
            case FileEncoding::Windows1252:
            case FileEncoding::Dos437:
            case FileEncoding::Windows1250:
            case FileEncoding::Windows1251:
            case FileEncoding::Iso8859_1:
            case FileEncoding::Iso8859_15:
                return {"?", true};
            default:
                throw TestEditor::Failure("native ANSI codec has independent Chinese byte expectations");
            }
        };
        const auto save = [&](bool traditional) {
            const auto [expected, loss] = expectedBytes(traditional);
            if (loss) {
                const auto disk = TestFiles::Bytes(path);
                bool asked = false;
                Require(frame->Save([&asked] {
                                 asked = true;
                                 return EncodingLossChoice::Cancel;
                             }).status == SaveStatus::Cancelled &&
                            asked && TestFiles::Bytes(path) == disk && editor->Send(GetModify),
                        "unrepresentable native ANSI conversion retains loss cancellation");
            }
            bool asked = false;
            Require(frame->Save([&asked] {
                             asked = true;
                             return EncodingLossChoice::Replace;
                         }).status == SaveStatus::Saved &&
                        asked == loss && TestFiles::Bytes(path) == expected,
                    "native ANSI saves independent mapped bytes with the existing loss decision");
        };
        for (const int command : {40213, 40214}) {
            const char* before = command == 40213 ? "漢" : "汉";
            const char* after = command == 40213 ? "汉" : "漢";
            TestEditor::ResetStream(editor, before, 0, 3);
            NativeSearch::Command(frame, Menu(frame, command));
            Require(TestEditor::Text(editor) == after, "native ANSI conversion retains the original Unicode result");
            save(command == 40214);
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before, "native ANSI Undo restores original Chinese glyph");
            save(command == 40213);
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == after, "native ANSI Redo restores converted Chinese glyph");
            save(command == 40214);
        }
    }
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame->GetMenuBar()->IsChecked(ansi) && frame->DocumentEncoding() == encoding &&
                frame->DocumentPath() == identity && !frame->DocumentHasBom(),
            "Chinese commands retain logical native ANSI identity and filename");
    std::puts("PASS: native ANSI identity, Chinese byte saves or existing Western ANSI loss decisions");
}

void Clipboard(bool seed) {
    wxTheClipboard->UsePrimarySelection(false);
    wxClipboardLocker lock;
    Require(!!lock, "open owned Chinese-conversion clipboard fixture");
    const wxString text = wxString::FromUTF8("chinese-conversion-owned 中文😀");
    const wxDataFormat format("application/x-wxnotepad-chinese302");
    const std::string opaque("\0\1\x7f\xff", 4);
    if (seed) {
        auto* composite = new wxDataObjectComposite;
        composite->Add(new wxTextDataObject(text), true);
        auto* custom = new wxCustomDataObject(format);
        custom->SetData(opaque.size(), opaque.data());
        composite->Add(custom);
        Require(wxTheClipboard->SetData(composite), "seed independent fixed clipboard text and opaque bytes");
    } else {
        wxTextDataObject observed;
        wxCustomDataObject custom(format);
        Require(wxTheClipboard->GetData(observed) && observed.GetText() == text && wxTheClipboard->GetData(custom) &&
                    std::string(static_cast<const char*>(custom.GetData()), custom.GetSize()) == opaque,
                "Chinese commands preserve clipboard text and opaque bytes");
    }
}

void BackendFailures(EditorFrame* frame) {
#ifdef __WXMSW__
    UnavailableApi noEls(GetModuleHandleW(L"elscore.dll"), "MappingGetServices", static_cast<DWORD>(E_FAIL));
    ReferenceFixtures(frame, "nls-fallback");
    SavedBytes(frame, "nls-fallback");
    NativeAnsi(frame, "nls-fallback");
    auto* editor = frame->Editor();
    for (const int command : {40213, 40214}) {
        TestEditor::ResetStream(editor, "汉漢", 6, 0);
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        {
            UnavailableApi noNls(GetModuleHandleW(L"kernel32.dll"), "LCMapStringEx", 0);
            editor->Send(CustomCaseMapping, command);
        }
        Require(TestEditor::Text(editor) == "汉漢" && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                    editor->Send(CanRedo),
                "failed ELS and NLS retain body save point and pending history");
        TestEditor::RequireSelection(editor, 6, 0, "failed conversion retains reversed selection");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == "汉漢!", "pending Redo remains executable after both backends fail");
    }
    std::puts("PASS: failed ELS and NLS preserve selected document and history");
#else
    ReferenceFixtures(frame, "nls-fallback");
    SavedBytes(frame, "nls-fallback");
    NativeAnsi(frame, "nls-fallback");
#endif
}
class ChineseConversionApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ =
            std::make_unique<SettingsStore>(TestFiles::Filename(TestFiles::TemporaryDirectory() / "chinese.ini"));
        settings_->values.warnLineEndings = false;
#ifdef __WXMSW__
        std::unique_ptr<wxLog> previousLog{wxLog::SetActiveTarget(new wxLogStderr)};
        previousLog.reset();
#endif
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "owned conversion editor must be presented");
                Progress("clipboard seed");
                Clipboard(true);
                auto* editor = frame->Editor();
                TestEditor::ResetStream(editor, "汉", 0, 3);
                editor->Send(CustomCaseMapping, 40214);
                Require(TestEditor::Text(editor) == "漢", "Simplified to Traditional matches original Chinese text");
                TestEditor::RequireSelection(editor, 0, 3, "Chinese conversion keeps selected result");
                Require(editor->Send(GetModify) && editor->Send(CanUndo), "Chinese conversion creates one edit");
                editor->Send(Undo);
                Require(TestEditor::Text(editor) == "汉" && !editor->Send(GetModify),
                        "Chinese conversion Undo restores original and save point");
                editor->Send(Redo);
                Require(TestEditor::Text(editor) == "漢", "Chinese conversion Redo restores result");
                TestEditor::ResetStream(editor, "头发", 0, 6);
                editor->Send(CustomCaseMapping, 40214);
#ifdef __WXMSW__
                Require(TestEditor::Text(editor) == "頭髮", "Windows prefers original contextual ELS conversion");
#else
                Require(TestEditor::Text(editor) == "頭發", "Linux follows approved original NLS fallback conversion");
#endif
                const int simplified = frame->GetMenuBar()->FindMenuItem("Tools", "Chinese Traditional to Simplified");
                const int traditional = frame->GetMenuBar()->FindMenuItem("Tools", "Chinese Simplified to Traditional");
                Require(simplified != wxNOT_FOUND && traditional != wxNOT_FOUND,
                        "Tools exposes both original Chinese conversion commands");
                TestEditor::ResetStream(editor, "漢", 0, 3);
                NativeSearch::Command(frame, simplified);
                Require(TestEditor::Text(editor) == "汉", "Traditional to Simplified menu converts selected Chinese");
                TestEditor::ResetStream(editor, "汉", 0, 3);
                NativeSearch::Command(frame, traditional);
                Require(TestEditor::Text(editor) == "漢", "Simplified to Traditional menu converts selected Chinese");
#ifdef __WXMSW__
                ReferenceFixtures(frame, "els");
                SavedBytes(frame, "els");
                NativeAnsi(frame, "els");
#endif
                BackendFailures(frame);
                Progress("clipboard preservation");
                Clipboard(false);
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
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
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(ChineseConversionApp);
