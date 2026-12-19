#include "document_load.h"
#include "completion_allocation_fault.h"
#include "document/document_session.h"
#include "document/file_blocks.h"
#include "editor/editor_control.h"
#include "file_helpers.h"
#include <wx/utils.h>
#include <wx/filefn.h>
#include <wx/scopeguard.h>
#include <array>
#include <cstdio>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#ifndef __WXMSW__
#include <sys/stat.h>
#endif

namespace {
using Scintilla::Message;

class LoadContractFailure final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

void Require(bool condition, const char* message) {
    if (!condition) throw LoadContractFailure(message);
}

std::string Text(EditorControl& editor) {
    std::string text(static_cast<size_t>(editor.Send(Message::GetLength)) + 1, '\0');
    editor.Send(Message::GetText, text.size(), reinterpret_cast<intptr_t>(text.data()));
    text.pop_back();
    return text;
}

void Append(EditorControl& editor, std::string_view text) {
    editor.Send(Message::AppendText, text.size(), reinterpret_cast<intptr_t>(text.data()));
}

void OpenFixture(DocumentSession& document, const std::filesystem::path& path, std::string_view text) {
    TestFiles::WriteBytes(path, text);
    Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path), FileEncoding::Utf8}).status ==
                OpenStatus::Opened,
            "the independent file fixture must open");
}

struct State {
    std::string text;
    wxString path;
    EncodingChoice encoding;
    SyntaxLanguage language;
    intptr_t anchor;
    intptr_t caret;
    intptr_t readOnly;
    intptr_t undoActions;
    bool modified;

    State(const DocumentSession& document, EditorControl& editor)
        : text(Text(editor)), path(document.Path()), encoding(document.CurrentEncoding()),
          language(document.Language()), anchor(editor.Send(Message::GetAnchor)),
          caret(editor.Send(Message::GetCurrentPos)), readOnly(editor.Send(Message::GetReadOnly)),
          undoActions(editor.Send(Message::GetUndoActions)), modified(document.IsModified()) {}
    bool operator==(const State&) const = default;
};

#ifndef __WXMSW__
void PrivateDocumentCopies(EditorControl& editor) {
    TestFiles::TemporaryRoot root;
    const auto source = root.Path() / "private.txt";
    const auto copy = root.Path() / "copy.txt";
    const auto shared = root.Path() / "shared.txt";
    DocumentSession document(editor);
    OpenFixture(document, source, "private");
    TestFiles::WriteBytes(shared, "replace");
    Require(::chmod(source.c_str(), 0600) == 0 && ::chmod(shared.c_str(), 0640) == 0, "set known document modes");
    const auto mask = ::umask(0);
    wxON_BLOCK_EXIT1(umask, mask);
    Require(document.SaveCopy(TestFiles::Filename(copy)).status == SaveStatus::Saved &&
                document.SaveCopy(TestFiles::Filename(shared)).status == SaveStatus::Saved,
            "save a new copy and overwrite an existing copy");
    const auto mode = [](const std::filesystem::path& path) {
        struct stat info{};
        Require(::stat(path.c_str(), &info) == 0, "read document permissions");
        return info.st_mode & 0777;
    };
    Require(mode(shared) == 0640, "Save Copy retains an existing destination's access permissions");
    Require(mode(copy) == 0600, "a new copy keeps private document contents accessible only to the owner");
    for (const bool automatic : {false, true}) {
        const auto backup = DocumentBackups::Write(TestFiles::Filename(source), "draft", automatic, Scintilla::CpUtf8,
                                                   Scintilla::EndOfLine::Lf);
        Require(backup.has_value(), "create a backup of the private document");
        Require(mode(TestFiles::Utf8Path(backup->path.utf8_string())) == 0600,
                "new manual and automatic backups are accessible only to the owner");
    }
    const auto saved = root.Path() / "saved.txt";
    Require(document.SaveAs(TestFiles::Filename(saved)).status == SaveStatus::Saved && mode(saved) == 0600,
            "ordinary Save As uses the same owner-only permissions");
}

void ParentAfterLink(EditorControl& editor) {
    TestFiles::TemporaryRoot root;
    const auto directory = root.Path() / "real";
    const auto entry = root.Path() / "alias";
    std::filesystem::create_directories(directory / "child");
    std::filesystem::create_directory_symlink(directory / "child", entry);
    const auto selected = directory / "same.txt";
    const auto unrelated = root.Path() / "same.txt";
    const auto throughLink = TestFiles::Filename(entry / ".." / "same.txt");
    TestFiles::WriteBytes(selected, "selected");
    TestFiles::WriteBytes(unrelated, "unrelated");
    DocumentSession document(editor);
    const bool opened =
        document.Load(DocumentLoad::Open{throughLink}).status == OpenStatus::Opened && Text(editor) == "selected";
    Append(editor, "!");
    const bool saved = document.Save().status == SaveStatus::Saved && TestFiles::Bytes(selected) == "selected!" &&
                       TestFiles::Bytes(unrelated) == "unrelated";
    const bool reloaded =
        document.Load(DocumentLoad::Reload{}).status == OpenStatus::Opened && Text(editor) == "selected!";
    const auto doubled = TestFiles::Filename(entry) + "/..//same.txt";
    Require(DocumentFiles::AbsoluteDocumentPath(doubled) == TestFiles::Filename(selected),
            "repeated separators after a parent traversal retain its directory");
    TestFiles::WriteBytes(unrelated, "unrelated");
    const auto missing = TestFiles::Filename(root.Path() / "missing" / ".." / "same.txt");
    const bool rejected =
        document.SaveAs(missing).status == SaveStatus::Failed && TestFiles::Bytes(unrelated) == "unrelated";
    if (!opened || !saved || !reloaded || !rejected)
        std::fprintf(stderr, "parent traversal: open=%d save=%d reload=%d rejected=%d\n", opened, saved, reloaded,
                     rejected);
    Require(opened && saved && reloaded && rejected, "resolve a parent only after traversing the preceding directory");
}
#endif

void LargeFileTransfers(EditorControl& editor) {
    constexpr size_t block = DocumentFiles::FileBlockBytes;
    if constexpr (sizeof(size_t) > 4) {
        // Exercise transfer accounting past the 32-bit limit without a multi-GB fixture.
        constexpr auto length = (uint64_t{1} << 32) + 17;
        size_t next = 0;
        const auto complete = DocumentFiles::TransferFileBlocks(length, [&](size_t offset, size_t count) {
            if (offset != next || !count || count > block) return false;
            next += count;
            return true;
        });
        Require(complete && next == length, "all transfer offsets and the final partial block fit a large file");
    }
    TestFiles::TemporaryRoot root;
    const auto path = root.Path() / "blocks.txt";
    std::string text(block * 2 + 17, 'x');
    for (size_t index = 79; index < text.size(); index += 80)
        text[index] = '\n';
    text.replace(block - 1, 3, "文");
    text.replace(block * 2 - 1, 2, "\r\n");
    DocumentSession document(editor);
    OpenFixture(document, path, text);
    Require(Text(editor) == text, "read through UTF-8 and CRLF block boundaries and the last partial block");
    Append(editor, "!");
    Require(document.Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == text + "!",
            "save every byte across multiple blocks");
}

void DocumentBufferFailures(EditorControl& editor) {
    using enum Scintilla::Message;
    constexpr auto ok = std::to_underlying(Scintilla::Status::Ok);
    constexpr auto badAlloc = std::to_underlying(Scintilla::Status::BadAlloc);
    TestFiles::TemporaryRoot root;
    const auto current = root.Path() / "current.txt";
    const auto incoming = root.Path() / "incoming.txt";
    const auto destination = root.Path() / "existing.txt";
    const auto target = TestFiles::Filename(destination);
    DocumentSession document(editor);
    OpenFixture(document, current, "seed");
    const std::string payload(2081, 'x');
    TestFiles::WriteBytes(incoming, payload);
    TestFiles::WriteBytes(destination, "retain");
    Append(editor, payload);
    editor.Send(SetSel, 17, 4);
    const State before(document, editor);
    bool safe = true;
    const auto reject = [&](const char* name, size_t length, const auto& operation) {
        const auto storage = std::string(length, ' ').capacity() + 1;
        const auto allocation = CompletionAllocationFault::ByteVectorAllocationSize(storage);
        editor.Send(SetStatus, ok);
        bool rejected = false;
        bool injected = false;
        {
            const CompletionAllocationFault::ScopedFailure failure(allocation);
            try {
                rejected = operation();
            } catch (const std::bad_alloc&) {
                std::fprintf(stderr, "Uncaught document allocation in %s\n", name);
            }
            injected = failure.Injected();
        }
        if (!injected || !rejected || editor.Send(GetStatus) != badAlloc || State(document, editor) != before ||
            TestFiles::Bytes(current) != "seed" || TestFiles::Bytes(destination) != "retain") {
            std::fprintf(stderr, "Rejected %s: injected=%d handled=%d\n", name, injected, rejected);
            safe = false;
        }
    };
    reject("open", payload.size(), [&] {
        const auto result = document.Load(DocumentLoad::Open{TestFiles::Filename(incoming)});
        return result.status == OpenStatus::Failed && !result.error.empty();
    });
    const auto buffer = before.text.size() + 1;
    for (const std::string_view command : {"save", "save as", "copy"}) {
        reject(command.data(), buffer, [&] {
            const auto result = command == "save"   ? document.Save()
                                : command == "copy" ? document.SaveCopy(target)
                                                    : document.SaveAs(target);
            return result.status == SaveStatus::Failed && !result.error.empty();
        });
    }
    reject("backup", buffer, [&] {
        document.SaveBackup();
        return true;
    });
    reject("large file", buffer, [&] { return !document.ConvertToLargeFileMode(); });
    reject("encoding", buffer,
           [&] { return !document.SelectEncoding(EncodingChoice(FileEncoding::Windows1252, false, true)); });
    editor.Send(SetStatus, ok);
    Require(safe && document.Save().status == SaveStatus::Saved && TestFiles::Bytes(current) == before.text,
            "whole-document buffer failures preserve live state and disk contents for retry");
}

void RelativeSaveDestinations(EditorControl& editor) {
    const auto first = TestFiles::TemporaryDirectory("save-origin");
    const auto second = TestFiles::TemporaryDirectory("save-other");
    std::filesystem::create_directory(first);
    std::filesystem::create_directory(second);
    const auto cwd = wxGetCwd();
    wxON_BLOCK_EXIT1(wxSetWorkingDirectory, cwd);
    const auto enter = [](const auto& directory) {
        Require(wxSetWorkingDirectory(TestFiles::Filename(directory)), "enter owned save directory");
    };
    DocumentSession document(editor);
    document.New();
    enter(first);
    Append(editor, "original");
    Require(document.SaveFirst("relative.txt").status == SaveStatus::Saved, "first save accepts a relative name");
    enter(second);
    TestFiles::WriteBytes(second / "relative.txt", "unrelated");
    Append(editor, "!");
    const bool retained = document.Save().status == SaveStatus::Saved &&
                          TestFiles::Bytes(first / "relative.txt") == "original!" &&
                          TestFiles::Bytes(second / "relative.txt") == "unrelated";
    const auto changeDirectory = [&] {
        enter(second);
        return EncodingLossChoice::Replace;
    };
    document.SelectEncoding(EncodingChoice(FileEncoding::Gbk));
    Append(editor, "😀");
    enter(first);
    const auto saved = document.SaveAs("loss.txt", changeDirectory);
    const bool saveAs =
        saved.status == SaveStatus::Saved && document.Path() == TestFiles::Filename(first / "loss.txt") &&
        !std::filesystem::exists(second / "loss.txt") && TestFiles::Bytes(first / "loss.txt") == "original!??";
    enter(first);
    const auto copied = document.SaveCopy("copy.txt", changeDirectory);
    const bool copy =
        copied.status == SaveStatus::Saved && copied.savedPath == TestFiles::Filename(first / "copy.txt") &&
        copied.savedVersion == DocumentFiles::ReadVersion(copied.savedPath) &&
        saved.savedVersion == DocumentFiles::ReadVersion(saved.savedPath) && document.Path() == saved.savedPath &&
        !std::filesystem::exists(second / "copy.txt") && TestFiles::Bytes(first / "copy.txt") == "original!??";
    if (!retained || !saveAs || !copy)
        std::fprintf(stderr, "relative targets: save=%d saveAs=%d copy=%d\n", retained, saveAs, copy);
    Require(retained && saveAs && copy, "a working directory change must not redirect a save");
}

void CopySourceEncoding(EditorControl& editor) {
    const TestFiles::TemporaryRoot root;
    const auto source = root.Path() / "source.txt";
    const auto copy = root.Path() / "copy.txt";
    const auto path = TestFiles::Filename(source);
    const EncodingChoice utf7(FileEncoding::Utf7);
    DocumentSession document(editor);
    OpenFixture(document, source, "中文");
    Append(editor, "!");
    Require(document.SelectEncoding(utf7), "select a seven-bit Save format");
    const State before(document, editor);
#ifndef __WXMSW__
    std::filesystem::create_hard_link(source, copy);
#endif
    Require(document.SaveCopy(TestFiles::Filename(copy)).status == SaveStatus::Saved &&
                document.DiskSourceEncoding() == EncodingChoice(FileEncoding::Utf8) &&
                TestFiles::Bytes(source) == "中文" && State(document, editor) == before,
            "a separate copy leaves the relaunch source and live document unchanged");
    Require(document.SaveCopy(path).status == SaveStatus::Saved && State(document, editor) == before &&
                TestFiles::Bytes(source) == TestFiles::Bytes(copy),
            "copy over the source writes the selected format without changing the save point");
    const auto disk = document.DiskSourceEncoding();
    Require(disk && document.Load(DocumentLoad::Open{path, *disk}).status == OpenStatus::Opened &&
                Text(editor) == "中文!" && *disk == utf7,
            "a relaunch after copying over the source must decode the bytes just written");
#ifndef __WXMSW__
    const auto link = root.Path() / "alias.txt";
    std::filesystem::create_symlink(source, link);
    const EncodingChoice utf8(FileEncoding::Utf8);
    Require(document.SelectEncoding(utf8) && document.SaveCopy(TestFiles::Filename(link)).status == SaveStatus::Saved &&
                document.DiskSourceEncoding() == utf8 && TestFiles::Bytes(source) == "中文!",
            "copying through a symbolic link also changes the source format");
#endif
}

void PathlessIntents(EditorControl& editor) {
    DocumentSession document(editor);
    document.New();
    Append(editor, "edited unnamed");
    document.SelectLanguage(SyntaxLanguage::Python);
    editor.Send(Message::SetSel, 1, 6);
    editor.Send(Message::SetReadOnly, 1);
    const State before(document, editor);
    int decisions = 0;
    int configurations = 0;
    const auto decide = [&decisions] {
        ++decisions;
        return true;
    };
    const std::array<DocumentLoad::Intent, 4> intents = {
        DocumentLoad::Open{std::nullopt, {}, decide}, DocumentLoad::Reload{},
        DocumentLoad::ReloadWithEncoding{FileEncoding::Utf8}, DocumentLoad::ReloadAsUtf8{decide}};
    for (const auto& intent : intents) {
        const auto result = document.Load(intent, [&configurations] { ++configurations; });
        Require(result.status == OpenStatus::Cancelled && result.error.empty() && decisions == 0 &&
                    configurations == 0 && State(document, editor) == before,
                "pathless load intents cancel without callbacks or changes to the edited unnamed document");
    }
    std::puts("PASS: document-load pathless intents cancel without callbacks or live-state changes");
}

void SourceIdentity(EditorControl& editor) {
    const auto native = NativeOemEncodingChoice();
    Require(native.has_value(), "the host-native OEM source must have a delivered codec");
    DocumentSession document(editor);
    const auto source = TestFiles::TemporaryDirectory("load-source-identity.txt");
    const auto path = TestFiles::Filename(source);
    const std::string bytes = "native OEM\r\n";
    TestFiles::WriteBytes(source, bytes);
    Require(document.Load(DocumentLoad::Open{path, native->encoding}).status == OpenStatus::Opened &&
                document.CurrentEncoding() == EncodingChoice(native->encoding) && !document.IsOemEncoding() &&
                Text(editor) == bytes && document.Save().status == SaveStatus::Saved &&
                TestFiles::Bytes(source) == bytes,
            "an explicit source codec loads and saves the file without adopting native OEM identity");
    Require(document.Load(DocumentLoad::Open{path, *native}).status == OpenStatus::Opened &&
                document.CurrentEncoding() == *native && document.IsOemEncoding() && !document.HasBom() &&
                Text(editor) == bytes && document.Save().status == SaveStatus::Saved &&
                TestFiles::Bytes(source) == bytes,
            "the full native OEM source retains its identity and exact saved bytes");
    const std::string signedUtf8 = "\x{ef}\x{bb}\x{bf}" + bytes;
    TestFiles::WriteBytes(source, signedUtf8);
    Require(document.Load(DocumentLoad::Open{path, EncodingChoice(FileEncoding::Utf8)}).status == OpenStatus::Opened &&
                document.CurrentEncoding() == EncodingChoice(FileEncoding::Utf8, true) && Text(editor) == bytes &&
                document.Save().status == SaveStatus::Saved && TestFiles::Bytes(source) == signedUtf8,
            "a full source choice obtains its actual BOM from disk and preserves it on Save");
    std::puts("PASS: document-load source codecs and native OEM identities retain disk-derived BOM and saved bytes");
}

void DecisionOrder(EditorControl& editor) {
    DocumentSession document(editor);
    const auto source = TestFiles::TemporaryDirectory("load-decision.txt");
    OpenFixture(document, source, "live");
    Append(editor, " edit");
    document.SelectLanguage(SyntaxLanguage::Python);
    editor.Send(Message::SetSel, 1, 4);
    const State before(document, editor);
    int decisions = 0;
    int configurations = 0;
    const auto decide = [&decisions] {
        ++decisions;
        return true;
    };
    const auto configure = [&configurations] { ++configurations; };
    const auto missing = TestFiles::TemporaryDirectory("load-missing.txt");
    const auto unreadable = document.Load(DocumentLoad::Open{TestFiles::Filename(missing), {}, decide}, configure);
    Require(unreadable.status == OpenStatus::Failed && !unreadable.error.empty() && decisions == 0 &&
                configurations == 0 && State(document, editor) == before,
            "Open read failure precedes its decision and retains live state");
    const auto invalid = TestFiles::TemporaryDirectory("load-invalid.txt");
    TestFiles::WriteBytes(invalid, "\x{ff}");
    const auto undecodable =
        document.Load(DocumentLoad::Open{TestFiles::Filename(invalid), FileEncoding::Utf8, decide}, configure);
    Require(undecodable.status == OpenStatus::Failed && !undecodable.error.empty() && decisions == 0 &&
                configurations == 0 && State(document, editor) == before,
            "Open decode failure precedes its decision and retains live state");
    Require(std::filesystem::remove(source), "the named reload source must be removed");
    const auto cancelled = document.Load(DocumentLoad::ReloadAsUtf8{[&decisions] {
                                             ++decisions;
                                             return false;
                                         }},
                                         configure);
    Require(cancelled.status == OpenStatus::Cancelled && cancelled.error.empty() && decisions == 1 &&
                configurations == 0 && State(document, editor) == before,
            "UTF-8 reload cancellation precedes a missing-file read and retains live state");
    std::puts("PASS: document-load Open errors precede decisions; UTF-8 cancellation precedes disk reads");
}

void RetainCandidate(EditorControl& editor) {
    DocumentSession document(editor);
    const auto source = TestFiles::TemporaryDirectory("load-candidate.txt");
    OpenFixture(document, source, "live");
    Append(editor, " edit");
    TestFiles::WriteBytes(source, "pre-decision candidate");
    int decisions = 0;
    const auto result = document.Load(
        DocumentLoad::Open{TestFiles::Filename(source), FileEncoding::Utf8, [&document, &editor, &source, &decisions] {
                               ++decisions;
                               TestFiles::WriteBytes(source, "written during decision");
                               Append(editor, " callback");
                               Require(document.IsModified(), "the callback must leave the live document modified");
                               return true;
                           }});
    Require(result.status == OpenStatus::Opened && decisions == 1 && Text(editor) == "pre-decision candidate" &&
                TestFiles::Bytes(source) == "written during decision" && !document.IsModified() &&
                !editor.Send(Message::GetUndoActions),
            "an accepted dirty document uses the candidate decoded before its decision");
    std::puts("PASS: document-load dirty confirmation retains the pre-read candidate and independent disk bytes");
}

void RereadWithLiveOptions(EditorControl& editor) {
    DocumentSession document(editor);
    const auto source = TestFiles::TemporaryDirectory("load-live-options.txt");
    OpenFixture(document, source, "# coding: gbk\nsaved");
    Append(editor, " edit");
    TestFiles::WriteBytes(source, "# coding: gbk\nstale");
    int decisions = 0;
    const auto result = document.Load(DocumentLoad::Open{TestFiles::Filename(source), {}, [&document, &decisions] {
                                                             ++decisions;
                                                             Require(document.Save().status == SaveStatus::Saved,
                                                                     "the decision must save the live UTF-8 text");
                                                             document.SetEncodingOptions({.noEncodingTags = true});
                                                             return true;
                                                         }});
    Require(result.status == OpenStatus::Opened && decisions == 1 && Text(editor) == "# coding: gbk\nsaved edit" &&
                TestFiles::Bytes(source) == Text(editor) &&
                document.CurrentEncoding() == EncodingChoice(FileEncoding::Utf8) && !document.IsModified() &&
                !editor.Send(Message::GetUndoActions),
            "dirty-to-clean Open re-reads saved bytes using the callback's live encoding options");
    std::puts("PASS: document-load Save re-reads disk bytes with live encoding options");
}

void RereadFailureRetainsSaveAs(EditorControl& editor) {
    DocumentSession document(editor);
    const auto source = TestFiles::TemporaryDirectory("load-reread-source.txt");
    const auto destination = TestFiles::TemporaryDirectory("load-saved-as.py");
    OpenFixture(document, source, "live");
    Append(editor, " edit");
    TestFiles::WriteBytes(source, "candidate");
    int decisions = 0;
    int configurations = 0;
    std::optional<State> saved;
    const auto result = document.Load(
        DocumentLoad::Open{
            TestFiles::Filename(source),
            {},
            [&document, &editor, &source, &destination, &decisions, &saved] {
                ++decisions;
                Require(document.SaveAs(TestFiles::Filename(destination), {}, SyntaxLanguage::Python).status ==
                            SaveStatus::Saved,
                        "the decision's Save As must succeed");
                editor.Send(Message::SetSel, 2, 6);
                editor.Send(Message::SetReadOnly, 1);
                saved.emplace(document, editor);
                Require(std::filesystem::remove(source), "the selected source must disappear after Save As");
                return true;
            }},
        [&configurations] { ++configurations; });
    Require(result.status == OpenStatus::Failed && !result.error.empty() && decisions == 1 && configurations == 0 &&
                saved && State(document, editor) == *saved && document.Path() == TestFiles::Filename(destination) &&
                TestFiles::Bytes(destination) == "live edit" && !std::filesystem::exists(source),
            "second-read failure retains the callback's Save As, selection, protection, history and save point");
    std::puts("PASS: document-load second-read failure retains completed Save As and skips loaded configuration");
}

void Utf8CapturesBeforeDecision(EditorControl& editor) {
    DocumentSession document(editor);
    const auto source = TestFiles::TemporaryDirectory("load-utf8-source.cpp");
    const auto destination = TestFiles::TemporaryDirectory("load-utf8-saved.json");
    OpenFixture(document, source, "original live\n");
    Append(editor, "edit");
    document.SelectLanguage(SyntaxLanguage::Python);
    editor.Send(Message::SetSel, 2, 8);
    editor.Send(Message::SetReadOnly, 1);
    int decisions = 0;
    const auto result = document.Load(DocumentLoad::ReloadAsUtf8{[&document, &editor, &source, &destination,
                                                                  &decisions] {
        ++decisions;
        editor.Send(Message::SetReadOnly, 0);
        editor.Send(Message::SetSel, 0, 1);
        Require(document.SaveAs(TestFiles::Filename(destination), {}, SyntaxLanguage::Json).status == SaveStatus::Saved,
                "UTF-8 confirmation must be able to save under another path and scheme");
        TestFiles::WriteBytes(source, "fresh source\n");
        return true;
    }});
    Require(result.status == OpenStatus::Opened && decisions == 1 && document.Path() == TestFiles::Filename(source) &&
                Text(editor) == "fresh source\n" && TestFiles::Bytes(destination) == "original live\nedit" &&
                editor.Send(Message::GetAnchor) == 2 && editor.Send(Message::GetCurrentPos) == 8 &&
                editor.Send(Message::GetReadOnly) && document.LanguageOverride() == SyntaxLanguage::Json &&
                !document.IsModified() && !editor.Send(Message::GetUndoActions),
            "UTF-8 reload freezes path, view and protection before confirmation while retaining the live scheme");
    std::puts(
        "PASS: document-load UTF-8 confirmation freezes path, view and read-only state while language stays live");
}

void ReloadCharacterBoundaries(EditorControl& editor) {
    using enum Scintilla::Message;
    DocumentSession document(editor);
    const auto path = TestFiles::TemporaryDirectory("reload-boundaries.txt");
    OpenFixture(document, path, "abcdefghij");
    editor.Send(SetSel, 6, 2);
    TestFiles::WriteBytes(path, "a中😀b");
    Require(document.Load(DocumentLoad::ReloadAsUtf8{}).status == OpenStatus::Opened && editor.Send(GetAnchor) == 8 &&
                editor.Send(GetCurrentPos) == 4,
            "reloading retains a reversed selection on complete UTF-8 boundaries");
    editor.Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("X"));
    Require(Text(editor) == "a中Xb", "editing the restored selection cannot split UTF-8 characters");
    editor.Send(Undo);
    Require(Text(editor) == "a中😀b" && !document.IsModified(), "undo restores the clean reloaded text");
    editor.Send(SetSel, 1, 1);
    TestFiles::WriteBytes(path, "\r\nnext");
    Require(document.Load(DocumentLoad::Reload{}).status == OpenStatus::Opened && editor.Send(GetAnchor) == 2 &&
                editor.Send(GetCurrentPos) == 2,
            "a reloaded caret cannot land inside CRLF");
    editor.Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("X"));
    Require(Text(editor) == "\r\nXnext", "typing after reload preserves the complete line ending");
}

void ConfigureBeforeRestore(EditorControl& editor) {
    using enum Scintilla::Message;
    DocumentSession document(editor);
    const auto source = TestFiles::TemporaryDirectory("load-configure.txt");
    OpenFixture(document, source, "# tab-width: 8; indent-tabs-mode: true\nold\n");
    editor.Send(SetSel, 2, 7);
    editor.Send(SetReadOnly, 1);
    const std::string replacement = "# tab-width: 3; indent-tabs-mode: false\nloaded\n";
    TestFiles::WriteBytes(source, replacement);
    int configurations = 0;
    const auto result = document.Load(DocumentLoad::Reload{}, [&document, &editor, &replacement, &configurations] {
        ++configurations;
        Require(document.FileVariables().tabWidth == 3 && document.FileVariables().tabsAsSpaces == true &&
                    Text(editor) == replacement && editor.Send(GetAnchor) == 0 && editor.Send(GetCurrentPos) == 0 &&
                    !editor.Send(GetReadOnly),
                "loaded configuration observes committed file variables and text before view/protection restore");
        editor.Send(SetTabWidth, static_cast<uintptr_t>(*document.FileVariables().tabWidth));
    });
    Require(result.status == OpenStatus::Opened && configurations == 1 && editor.Send(GetTabWidth) == 3 &&
                editor.Send(GetAnchor) == 2 && editor.Send(GetCurrentPos) == 7 && editor.Send(GetReadOnly) &&
                !document.IsModified(),
            "successful reload configures once before restoring the captured view and protection");
    std::puts("PASS: document-load configuration runs once after file variables and before view/read-only restore");
}

} // namespace

void CheckDocumentLoadIntents(EditorControl& editor) {
    {
        DocumentSession document(editor);
        // This process owns the fixture variable for its lifetime.
        Require(wxSetEnv("WXNOTEPAD_LITERAL_PATH_TEST", "expanded"), "set literal-path fixture variable");
        const auto literal = TestFiles::TemporaryDirectory("prefix-$WXNOTEPAD_LITERAL_PATH_TEST.txt");
        const auto other = TestFiles::TemporaryDirectory("prefix-expanded.txt");
        TestFiles::WriteBytes(literal, "literal");
        TestFiles::WriteBytes(other, "other");
        Require(document.Load(DocumentLoad::Open{TestFiles::Filename(literal)}).status == OpenStatus::Opened &&
                    Text(editor) == "literal",
                "open the selected literal filename");
        Append(editor, "!");
        Require(document.Save().status == SaveStatus::Saved && TestFiles::Bytes(literal) == "literal!" &&
                    TestFiles::Bytes(other) == "other",
                "save edits only to the selected file");
    }
#ifndef __WXMSW__
    ParentAfterLink(editor);
    PrivateDocumentCopies(editor);
#endif
    LargeFileTransfers(editor);
    DocumentBufferFailures(editor);
    RelativeSaveDestinations(editor);
    CopySourceEncoding(editor);
    PathlessIntents(editor);
    SourceIdentity(editor);
    DecisionOrder(editor);
    RetainCandidate(editor);
    RereadWithLiveOptions(editor);
    RereadFailureRetainsSaveAs(editor);
    Utf8CapturesBeforeDecision(editor);
    ReloadCharacterBoundaries(editor);
    ConfigureBeforeRestore(editor);
}
