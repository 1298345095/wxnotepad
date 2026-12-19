#include "editor/editor_core.h"
#include "native_completion_helpers.h"
#include "encoded_file_helpers.h"
#include "file_helpers.h"
#include "settings/settings_store.h"
#include <cstdio>
#include <exception>
#include <memory>

struct EditorCoreObservation {
    static std::string DragText(EditorControl& editor) {
        auto& core = *editor.core_;
        // Match the native drag threshold path, stopping before the platform drag loop.
        core.CopySelectionRange(core.drag);
        std::string repaired;
        std::string text(core.DragOffer(repaired));
        core.drag.Clear();
        return text;
    }
    static void SetBytes(EditorControl& editor, std::string_view bytes, NativeByteRanges raw) {
        editor.Send(Scintilla::Message::TargetWholeDocument);
        editor.ReplaceTargetWithNativeBytes(bytes, std::move(raw));
    }
};

namespace {
using enum Scintilla::Message;
constexpr int SkipUnavailableNativeAnsi = 77;

void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}

void Menu(EditorFrame* frame, const char* label) {
    const auto id = frame->GetMenuBar()->FindMenuItem("Tools", label);
    Require(id != wxNOT_FOUND, "the native Base64 menu command exists");
    NativeSearch::Command(frame, id);
}

void CheckReload(EditorFrame* frame, const char* encoded, const std::string& original) {
    auto* editor = frame->Editor();
    const auto directory = TestFiles::TemporaryDirectory("native-byte-load");
    std::filesystem::create_directory(directory);
    const auto path = directory / "ansi.txt";
    TestFiles::WriteBytes(path, "");
    Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
            "open the named native ANSI lifecycle fixture");
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("File", "ANSI"));
    editor->Send(SetSavePoint);
    TestEditor::ResetStream(editor, encoded, 0, 4);
    Menu(frame, "Decode");
    Require(frame->Save([] { return EncodingLossChoice::Cancel; }).status == SaveStatus::Saved &&
                TestFiles::Bytes(path) == original,
            "native Decode saves its original arbitrary byte");
    const auto result = frame->ReloadCurrentFile();
    if (result.status != OpenStatus::Opened) std::fprintf(stderr, "Reload: %s\n", result.error.utf8_str().data());
    Require(result.status == OpenStatus::Opened, "reload accepts the bytes produced by native ANSI Decode");
    Require(frame->GetMenuBar()->IsChecked(frame->GetMenuBar()->FindMenuItem("File", "ANSI")),
            "reload retains actual native ANSI format identity");
    Require(!editor->Send(CanUndo) && !editor->Send(CanRedo) && !editor->Send(GetModify),
            "reload establishes a clean document and history");
    editor->Send(SelectAll);
    Require(editor->NativeSelectedBytes() == original, "reload seeds the original selected native byte identity");
    Menu(frame, "Standard Encode");
    Require(TestEditor::Text(editor) == encoded, "reloaded native ANSI selection encodes its original bytes");
    editor->Send(Undo);
    Require(frame->Save([] { return EncodingLossChoice::Cancel; }).status == SaveStatus::Saved &&
                TestFiles::Bytes(path) == original,
            "Undo of re-encoding retains the loaded native byte origins on Save");
    editor->Send(InsertText, 0, reinterpret_cast<intptr_t>("A"));
    Require(frame->Save([] { return EncodingLossChoice::Cancel; }).status == SaveStatus::Saved &&
                TestFiles::Bytes(path) == "A" + original,
            "ordinary insertion shifts loaded origins and saves original native bytes");
    editor->Send(Undo);
    Require(frame->Save([] { return EncodingLossChoice::Cancel; }).status == SaveStatus::Saved &&
                TestFiles::Bytes(path) == original,
            "Undo restores loaded native origins after an ordinary edit");
    Require(frame->NewDocument() && editor->RawNativeBytes()->empty(), "New clears the old document's origins");
    Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened,
            "a fresh native ANSI Open accepts the saved decoded bytes");
    Require(frame->GetMenuBar()->IsChecked(frame->GetMenuBar()->FindMenuItem("File", "ANSI")),
            "fresh Open selects actual native ANSI identity with promotion disabled");
    editor->Send(SelectAll);
    Menu(frame, "Standard Encode");
    Require(TestEditor::Text(editor) == encoded, "fresh Open retains the original selected native bytes");
    editor->Send(Undo);
    editor->Send(SetSavePoint);
    const auto before = TestEditor::Text(editor);
    const auto raw = editor->RawNativeBytes();
    if (original == std::string(1, '\x81')) {
        Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Failed,
                "explicit UTF-8 loading continues to reject invalid bytes");
        if (GetACP() == 936)
            Require(frame->Open(TestFiles::Filename(path), FileEncoding::Gbk).status == OpenStatus::Failed,
                    "explicit GBK loading continues to reject incomplete native input");
        Require(TestEditor::Text(editor) == before && *editor->RawNativeBytes() == *raw,
                "failed explicit-codec load preserves the native document and its origins");
    } else {
        Require(frame->Open(TestFiles::Filename(path), FileEncoding::Gbk).status == OpenStatus::Opened,
                "explicit GBK still accepts its original valid alias input");
        Require(editor->RawNativeBytes()->empty(), "explicit-codec replacement clears native byte origins");
    }
    std::printf("PASS: native Decode/Save/Reload/Open/Encode, ordinary edit history and explicit-codec policy (%s)\n",
                encoded);
    std::filesystem::remove_all(directory);
}

void CheckCopiedBytes(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const auto directory = TestFiles::TemporaryDirectory("native-byte-copies");
    std::filesystem::create_directory(directory);
    const auto path = directory / "copies.txt";
    TestFiles::WriteBytes(path, "");
    Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
            "open the named copy fixture");
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("File", "ANSI"));
    TestEditor::ResetStream(editor, "A\nww==qQ==\nB\nC", 6, 10, Scintilla::EndOfLine::Lf);
    // Each byte is an incomplete CP936 lead byte. Together they also spell UTF-8 é.
    Menu(frame, "Decode");
    editor->Send(SetSel, 2, 6);
    Menu(frame, "Decode");
    const std::string raw = "\xc3\xa9";
    // Insert the same editor bytes as ordinary Unicode. Only this copy should be transcoded on save.
    editor->Send(InsertText, 4, reinterpret_cast<intptr_t>(raw.c_str()));
    const std::string lineOnDisk = raw + "\xa8\xa6";
    const std::string before = "A\n" + lineOnDisk + "\nB\nC";
    const auto saved = [&](const std::string& expected) {
        return frame->Save([] { return EncodingLossChoice::Cancel; }).status == SaveStatus::Saved &&
               TestFiles::Bytes(path) == expected;
    };
    Require(saved(before), "independently decoded bytes keep their identity on disk");
    editor->Send(EmptyUndoBuffer);
    struct Fixture {
        const char* menu;
        intptr_t anchor, caret;
        std::string after;
        bool wholeLines = false;
    };
    const Fixture fixtures[] = {
        {"Duplicate", 2, 4, "A\n" + raw + lineOnDisk + "\nB\nC"},
        {"Duplicate Line", 4, 4, "A\n" + lineOnDisk + "\n" + lineOnDisk + "\nB\nC"},
        {"Transpose", 4, 4, lineOnDisk + "\nA\nB\nC"},
        {"Move Up", 9, 2, lineOnDisk + "\nB\nA\nC"},
        {"Move Down", 2, 9, "A\nC\n" + lineOnDisk + "\nB"},
        {nullptr, 0, 10, "C\nB\n" + lineOnDisk + "\nA"},
        {"Duplicate", 7, 2, "A\n" + lineOnDisk + "\nB\n" + lineOnDisk + "\nB\nC", true},
    };
    for (const auto& fixture : fixtures) {
        editor->Send(SetSel, fixture.anchor, fixture.caret);
        if (fixture.wholeLines) editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
        if (fixture.menu)
            NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", fixture.menu));
        else
            editor->Send(LineReverse);
        Require(saved(fixture.after), fixture.menu ? fixture.menu : "reverse lines");
        editor->Send(Undo);
        Require(saved(before), "undo restores both the original order and native bytes");
        editor->Send(Redo);
        Require(saved(fixture.after), "redo preserves copied native bytes on disk");
        editor->Send(Undo);
    }
    Require(saved(before), "final undo restores the file");
    std::filesystem::remove_all(directory);
}

void CheckDragOffers(EditorFrame* frame) {
    auto& editor = *frame->Editor();
    const auto path = TestFiles::TemporaryDirectory("native-drag-offer.txt");
    bool correct = true;
    for (const auto page : {FileEncoding::Windows1252, FileEncoding::Gbk}) {
        TestFiles::OpenEmptyAnsi(frame, path, page);
        const auto check = [&](std::string_view bytes, std::string_view expected) {
            const auto end = static_cast<intptr_t>(1 + bytes.size());
            const auto text = std::string("A").append(bytes).append("éZ");
            EditorCoreObservation::SetBytes(editor, text, {{1, end}});
            editor.Send(SetSel, end + 2, 1);
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSavePoint);
            const auto offer = EditorCoreObservation::DragText(editor);
            if (offer != expected) {
                std::fprintf(stderr, "Wrong drag text for %s, raw length %zu\n",
                             page == FileEncoding::Gbk ? "GBK" : "CP1252", bytes.size());
                correct = false;
            }
            Require(TestEditor::Text(&editor) == text && *editor.RawNativeBytes() == NativeByteRanges{{1, end}} &&
                        !editor.Send(GetModify) && !editor.Send(CanUndo),
                    "creating a Unicode offer leaves the source bytes and history intact");
        };
        check("\xc2\xa0", page == FileEncoding::Gbk ? "\u807dé" : "Â\u00a0é");
        if (page == FileEncoding::Windows1252) check("\x80", "€é");
        if (page == FileEncoding::Gbk) {
            editor.Send(SetSel, 2, 1);
            Require(EditorCoreObservation::DragText(editor) == "\u807d",
                    "a partial GBK drag offers the whole character");
            TestEditor::RequireSelection(&editor, 2, 1, "building an offer keeps the byte selection");
        }
    }
    std::filesystem::remove(path);
    Require(correct, "external drags decode native bytes separately from adjacent UTF-8");
}

class NativeByteLoadApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>(
            TestFiles::Filename(TestFiles::TemporaryDirectory() / "native-byte-load.ini"));
        // Exercise Open's native ANSI source identity. The default true options
        // intentionally promote valid ANSI input to its explicit Unicode codec.
        settings_->values.encoding.loadANSIasUTF8 = false;
        settings_->values.encoding.loadASCIIasUTF8 = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "native compositor presents the byte load fixture");
                CheckDragOffers(frame);
                const auto native = NativeEncodingChoice();
                if (native && native->encoding != FileEncoding::Utf8) {
                    CheckReload(frame, "gQ==", std::string(1, '\x81'));
                    if (GetACP() == 936) {
                        CheckReload(frame, "ouM=", std::string("\xa2\xe3", 2));
                        CheckCopiedBytes(frame);
                    }
                    result_ = 0;
                } else {
                    std::printf("SKIP: native legacy ANSI lifecycle is unavailable for ACP %u\n", GetACP());
                    result_ = SkipUnavailableNativeAnsi;
                }
            } catch (const std::exception& error) {
                std::fprintf(stderr, "FAIL: %s\n", error.what());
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
wxIMPLEMENT_APP(NativeByteLoadApp);
