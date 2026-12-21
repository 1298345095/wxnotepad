#include "document_files.h"
#include "document/document_file.h"
#include "file_helpers.h"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <set>
#include <stdexcept>
#include <string>
#ifdef __WXMSW__
#include <windows.h>
#include <future>
#include <memory>
#include <thread>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

std::set<std::filesystem::path> DirectoryEntries(const std::filesystem::path& directory) {
    std::set<std::filesystem::path> entries;
    for (const auto& entry : std::filesystem::directory_iterator(directory))
        entries.insert(entry.path().filename());
    return entries;
}

void CancelPreparedSave(const std::filesystem::path& root) {
    const auto existing = root / "cancel-existing.txt";
    TestFiles::WriteBytes(existing, "original bytes");
    const auto before = DirectoryEntries(root);
    {
        DocumentFiles::SaveTransaction save;
        Require(save.Prepare(TestFiles::Filename(existing)).empty() &&
                    save.Prepare(TestFiles::Filename(existing)).empty(),
                "preparing a save is repeatable");
        Require(TestFiles::Bytes(existing) == "original bytes" && DirectoryEntries(root).size() == before.size() + 1,
                "preparation reserves one sibling and preserves the destination");
    }
    Require(TestFiles::Bytes(existing) == "original bytes" && DirectoryEntries(root) == before,
            "cancellation removes only the pending sibling");

    const auto unnamed = root / "cancel-new.txt";
    {
        DocumentFiles::SaveTransaction save;
        Require(save.Prepare(TestFiles::Filename(unnamed)).empty(), "a new destination can be prepared");
    }
    Require(!std::filesystem::exists(unnamed) && DirectoryEntries(root) == before,
            "a cancelled ordinary save leaves no new destination or pending sibling");
    std::puts("PASS: prepared saves preserve destinations and clean up on cancellation");
}

void CommitSavedBytes(const std::filesystem::path& root) {
    const auto destination = root / "commit.bin";
    TestFiles::WriteBytes(destination, "longer original contents");
#ifdef __WXMSW__
    const auto stream = std::filesystem::path(destination.native() + L":review-note");
    TestFiles::WriteBytes(stream, "annotation");
#endif
    const auto before = DirectoryEntries(root);
    const std::string bytes("x\0y", 3);
    DocumentFiles::SaveTransaction save;
    Require(save.Commit(TestFiles::Filename(destination), bytes).empty() && TestFiles::Bytes(destination) == bytes &&
                save.CommittedVersion() == DocumentFiles::ReadVersion(TestFiles::Filename(destination)) &&
                DirectoryEntries(root) == before,
            "implicit preparation commits complete binary bytes without an old tail or pending sibling");
#ifdef __WXMSW__
    Require(TestFiles::Bytes(stream) == "annotation", "saving existing NTFS content preserves its named streams");
    const auto time = std::filesystem::last_write_time(destination);
    DocumentFiles::SaveTransaction preserve(true);
    Require(preserve.Commit(TestFiles::Filename(destination), "new").empty() &&
                std::filesystem::last_write_time(destination) == time &&
                preserve.CommittedVersion() == DocumentFiles::ReadVersion(TestFiles::Filename(destination)) &&
                TestFiles::Bytes(stream) == "annotation",
            "restoring the original timestamp accounts for merging named streams");
#endif
    std::puts("PASS: safe file commit replaces complete binary content");
}

void ExclusiveRecreation(const std::filesystem::path& root) {
    const auto path = root / "recreate.txt";
    const auto destination = TestFiles::Filename(path);
    const auto before = DirectoryEntries(root);
    using DocumentFiles::SaveDisposition;
    {
        DocumentFiles::SaveTransaction save;
        Require(save.Prepare(destination).empty(), "prepare creation while the file is absent");
        TestFiles::WriteBytes(path, "external");
        Require(!save.Commit(destination, "live", SaveDisposition::CreateNew).empty(),
                "creation fails when another writer wins the race");
    }
    Require(TestFiles::Bytes(path) == "external" && DirectoryEntries(root).size() == before.size() + 1,
            "the external file survives and no pending sibling remains");
    std::filesystem::remove(path);
    DocumentFiles::SaveTransaction save;
    Require(save.Commit(destination, "live", SaveDisposition::CreateNew).empty() && TestFiles::Bytes(path) == "live" &&
                save.CommittedVersion() == DocumentFiles::ReadVersion(destination) &&
                DirectoryEntries(root).size() == before.size() + 1,
            "exclusive recreation publishes the complete file without leaving a sibling");
    Require(!save.Commit(destination, "again", SaveDisposition::CreateNew).empty() && !save.CommittedVersion().exists,
            "a failed retry does not report a previous commit");
}

void FailedReplacement(const std::filesystem::path& root) {
    const auto destination = root / "changed-destination";
    TestFiles::WriteBytes(destination, "old destination");
    const auto before = DirectoryEntries(root);
    {
        DocumentFiles::SaveTransaction save;
        Require(save.Prepare(TestFiles::Filename(destination)).empty(), "replacement fixture can reserve its sibling");
        Require(std::filesystem::remove(destination) && std::filesystem::create_directory(destination),
                "the destination changes after preparation");
        TestFiles::WriteBytes(destination / "sentinel", "retain this directory");
        Require(!save.Commit(TestFiles::Filename(destination), "new contents").empty(),
                "a replacement race reports a failed commit");
    }
    Require(TestFiles::Bytes(destination / "sentinel") == "retain this directory" && DirectoryEntries(root) == before,
            "a failed replacement retains the new destination and removes the pending sibling");
    std::puts("PASS: failed replacement retains the destination and cleans its sibling");
}

#ifndef __WXMSW__
void DisplacedSibling(const std::filesystem::path& root) {
    const auto directory = root / "pending";
    std::filesystem::create_directory(directory);
    const auto destination = directory / "document.txt";
    const auto filename = TestFiles::Filename(destination);
    const auto moved = directory / "moved";
    TestFiles::WriteBytes(destination, "original");
    auto displace = [&](DocumentFiles::SaveTransaction& save) {
        Require(save.Prepare(filename).empty(), "prepare an isolated save sibling");
        for (const auto& entry : std::filesystem::directory_iterator(directory)) {
            if (entry.path() == destination) continue;
            std::filesystem::rename(entry.path(), moved);
            return entry.path();
        }
        throw std::runtime_error("missing pending sibling");
    };
    std::filesystem::path sibling;
    bool rejected = false;
    {
        DocumentFiles::SaveTransaction save;
        sibling = displace(save);
        TestFiles::WriteBytes(sibling, "unrelated");
        rejected = !save.Commit(filename, "edited").empty();
        Require(rejected && TestFiles::Bytes(destination) == "original" && TestFiles::Bytes(sibling) == "unrelated" &&
                    TestFiles::Bytes(moved).empty(),
                "commit must neither write through a displaced handle nor publish or delete an unrelated sibling");
        Require(save.Commit(filename, "retry").empty() && TestFiles::Bytes(destination) == "retry",
                "retry after a failed write reserves a fresh sibling");
        TestFiles::WriteBytes(destination, "original");
    }
    std::filesystem::remove(sibling);
    std::filesystem::remove(moved);
    {
        DocumentFiles::SaveTransaction save;
        sibling = displace(save);
        TestFiles::WriteBytes(sibling, "other file");
    }
    Require(std::filesystem::exists(sibling) && TestFiles::Bytes(sibling) == "other file",
            "cancellation preserves a reused sibling name");
    std::filesystem::remove(sibling);
    std::filesystem::remove(moved);
    {
        DocumentFiles::SaveTransaction save;
        sibling = displace(save);
        std::filesystem::rename(moved, sibling);
        TestFiles::WriteBytes(sibling, "unexpected longer contents");
        rejected = !save.Commit(filename, "short").empty();
    }
    Require(rejected && TestFiles::Bytes(destination) == "original" &&
                TestFiles::Bytes(sibling) == "unexpected longer contents",
            "an externally filled sibling must not supply an old tail or be deleted");
    std::filesystem::remove(sibling);
    {
        DocumentFiles::SaveTransaction save;
        sibling = displace(save);
        std::filesystem::create_symlink(moved, sibling);
        rejected = !save.Commit(filename, "edited").empty();
    }
    Require(rejected && std::filesystem::is_symlink(sibling) && !std::filesystem::is_symlink(destination) &&
                TestFiles::Bytes(destination) == "original",
            "a link to the displaced inode must not be published or removed");
}

void NonRegularDestination(const std::filesystem::path& root) {
    const auto path = root / "pipe";
    const auto filename = TestFiles::Filename(path);
    const auto before = DirectoryEntries(root);
    {
        DocumentFiles::SaveTransaction prepared;
        Require(prepared.Prepare(filename).empty(), "prepare a new regular destination");
        Require(::mkfifo(path.c_str(), S_IRUSR | S_IWUSR) == 0, "create a named pipe in the test directory");
        Require(!DocumentFiles::PrepareSaveCopy(filename).empty(), "Save Copy rejects a named pipe");
        DocumentFiles::SaveTransaction direct;
        Require(!direct.Prepare(filename).empty(), "ordinary save rejects a named pipe before cleanup");
        Require(!prepared.Commit(filename, "new text").empty() && std::filesystem::is_fifo(path),
                "a named pipe appearing after preparation must survive the commit");
    }
    Require(DirectoryEntries(root).size() == before.size() + 1, "failed saves leave only the named pipe");
}

void LongDestinationName(const std::filesystem::path& root) {
    const long limit = ::pathconf(root.c_str(), _PC_NAME_MAX);
    constexpr size_t TypicalNameLimit = 255;
    const auto destination = root / std::string(limit > 0 ? static_cast<size_t>(limit) : TypicalNameLimit, 'a');
    TestFiles::WriteBytes(destination, "original");
    Require(TestFiles::Bytes(destination) == "original", "create a file at the Linux filename limit");
    const auto before = DirectoryEntries(root);
    DocumentFiles::SaveTransaction save;
    Require(save.Commit(TestFiles::Filename(destination), "edited").empty() &&
                TestFiles::Bytes(destination) == "edited" && DirectoryEntries(root) == before,
            "save a valid long filename without requiring a longer sibling name");
}
#endif

#ifdef __WXMSW__
using ReadHandle = std::unique_ptr<void, decltype(&CloseHandle)>;
ReadHandle ReadWithoutDeleteSharing(const std::filesystem::path& path) {
    const auto handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Require(handle != INVALID_HANDLE_VALUE, "a real native reader permits writes but denies replacement");
    return ReadHandle(handle, &CloseHandle);
}

void WindowsReplacementSharing(const std::filesystem::path& root) {
    const auto destination = root / "shared-replacement.txt";
    TestFiles::WriteBytes(destination, "original shared bytes");
    const auto before = DirectoryEntries(root);
    {
        auto reader = ReadWithoutDeleteSharing(destination);
        DocumentFiles::SaveTransaction save;
        Require(save.Prepare(TestFiles::Filename(destination)).empty(), "a shared reader permits save preparation");
        auto release = std::async(std::launch::async, [reader = std::move(reader)]() mutable {
            constexpr auto TemporaryReadDuration = std::chrono::milliseconds(100);
            std::this_thread::sleep_for(TemporaryReadDuration);
            reader.reset();
        });
        const auto error = save.Commit(TestFiles::Filename(destination), "saved after temporary reader");
        release.get();
        Require(error.empty() && TestFiles::Bytes(destination) == "saved after temporary reader",
                "safe save waits for a real short-lived Windows reader before replacing complete bytes");
    }
    Require(DirectoryEntries(root) == before, "successful delayed replacement leaves no pending sibling");
    {
        auto reader = ReadWithoutDeleteSharing(destination);
        DocumentFiles::SaveTransaction save;
        Require(!save.Commit(TestFiles::Filename(destination), "must not replace locked bytes").empty(),
                "a Windows reader that remains open still rejects replacement");
    }
    Require(TestFiles::Bytes(destination) == "saved after temporary reader" && DirectoryEntries(root) == before,
            "persistent sharing failure retains destination bytes and removes the pending sibling");
    // Repeated publication can encounter a transient failure to remove
    // the previous entry even without a deliberately held reader.
    constexpr int Replacements = 64;
    const auto name = TestFiles::Filename(destination);
    for (int index = 0; index < Replacements; ++index) {
        const auto bytes = "replacement " + std::to_string(index);
        DocumentFiles::SaveTransaction save;
        const auto error = save.Commit(name, bytes);
        if (!error.empty()) throw std::runtime_error(error.utf8_string());
        Require(TestFiles::Bytes(destination) == bytes && save.CommittedVersion() == DocumentFiles::ReadVersion(name),
                "each rapid replacement publishes its own complete bytes and version");
    }
    Require(DirectoryEntries(root) == before, "rapid replacements leave no pending siblings");
    std::puts("PASS: native Windows readers recover on release and preserve bytes on persistent sharing failure");
}
#endif

void PreservePreparedTimestamp(const std::filesystem::path& root) {
    const auto destination = root / "preserved-time.txt";
    TestFiles::WriteBytes(destination, "old contents");
    const auto old = std::filesystem::file_time_type::clock::now() - std::chrono::hours(24);
    std::filesystem::last_write_time(destination, old);
    const auto captured = std::filesystem::last_write_time(destination);
    DocumentFiles::SaveTransaction save(true);
    Require(save.Prepare(TestFiles::Filename(destination)).empty(), "original-time save prepares before editing");
    std::filesystem::last_write_time(destination, captured + std::chrono::hours(1));
    Require(save.Prepare(TestFiles::Filename(destination)).empty() &&
                save.Commit(TestFiles::Filename(destination), "new contents").empty(),
            "prepared original-time save commits");
    Require(std::filesystem::last_write_time(destination) == captured &&
                save.CommittedVersion() == DocumentFiles::ReadVersion(TestFiles::Filename(destination)) &&
                TestFiles::Bytes(destination) == "new contents",
            "repeated preparation retains the first captured timestamp through replacement");
    std::puts("PASS: original-time saves restore the timestamp captured at preparation");
}

void DestinationAfterDecision(const std::filesystem::path& root) {
    const auto original = root / "before-decision.txt";
    const auto changed = root / "after-decision.txt";
    TestFiles::WriteBytes(original, "original destination");
    TestFiles::WriteBytes(changed, "changed destination");
    const auto before = DirectoryEntries(root);
    auto destination = TestFiles::Filename(original);
    DocumentFiles::SaveTransaction save;
    Require(save.Prepare(destination).empty(), "save cleanup reserves a sibling before the decision");
    destination = TestFiles::Filename(changed);
    Require(save.Commit(destination, "decided contents").empty() &&
                TestFiles::Bytes(original) == "original destination" &&
                TestFiles::Bytes(changed) == "decided contents" && DirectoryEntries(root) == before,
            "commit uses the destination supplied after a modal decision while retaining its prepared sibling");
    std::puts("PASS: save commit retains the destination read after a decision");
}

void PrepareCopyDestination(const std::filesystem::path& root) {
    const auto existing = root / "copy-existing.txt";
    const auto created = root / "copy-new.txt";
    TestFiles::WriteBytes(existing, "existing copy");
    Require(DocumentFiles::PrepareSaveCopy(TestFiles::Filename(existing)).empty() &&
                TestFiles::Bytes(existing) == "existing copy",
            "Save Copy preparation retains an existing destination's contents");
    Require(DocumentFiles::PrepareSaveCopy(TestFiles::Filename(created)).empty() && TestFiles::Bytes(created).empty(),
            "Save Copy preparation leaves a new empty destination before a later cancellation");
    Require(!DocumentFiles::PrepareSaveCopy(TestFiles::Filename(root)).empty(),
            "Save Copy preparation rejects a directory");
    std::puts("PASS: Save Copy preserves its early creation and cancellation behavior");
}
} // namespace

void CheckDocumentFileTransactions() {
    const TestFiles::TemporaryRoot root;
    CancelPreparedSave(root.Path());
    CommitSavedBytes(root.Path());
    ExclusiveRecreation(root.Path());
    FailedReplacement(root.Path());
#ifdef __WXMSW__
    WindowsReplacementSharing(root.Path());
#else
    DisplacedSibling(root.Path());
    LongDestinationName(root.Path());
    NonRegularDestination(root.Path());
#endif
    PreservePreparedTimestamp(root.Path());
    DestinationAfterDecision(root.Path());
    PrepareCopyDestination(root.Path());
}
