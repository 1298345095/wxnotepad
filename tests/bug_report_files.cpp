#include "app/file_change_monitor.h"
#include "document/document_file.h"
#include "diagnostics/print.h"
#include "file_helpers.h"
#include "native_fixture.h"
#include <wx/wx.h>
#include <chrono>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
namespace fs = std::filesystem;
void Require(bool condition, const char* message) {
    if (!condition) throw NativeFixture::Failure(message);
}
void Save(const fs::path& path, std::string_view bytes) {
    DocumentFiles::SaveTransaction save;
    Require(save.Commit(TestFiles::Filename(path), bytes).empty(), "complete safe save succeeds");
}
void SymbolicLinks(const fs::path& root) {
    const auto targets = root / "targets";
    const auto links = root / "links";
    fs::create_directory(targets);
    fs::create_directory(links);
    const auto target = targets / "document.txt";
    const auto link = links / "document.txt";
    const auto chain = links / "chain.txt";
    TestFiles::WriteBytes(target, "original");
    fs::create_symlink(fs::path("../targets/document.txt"), link);
    fs::create_symlink("document.txt", chain);
    Save(chain, "updated through two relative links");
    Require(fs::is_symlink(link) && fs::is_symlink(chain) &&
                TestFiles::Bytes(target) == "updated through two relative links",
            "safe save updates the real target and preserves each symbolic link");
    const auto moved = targets / "retargeted.txt";
    TestFiles::WriteBytes(moved, "other target");
    {
        DocumentFiles::SaveTransaction save;
        Require(save.Prepare(TestFiles::Filename(link)).empty(), "prepare before a modal destination change");
        fs::remove(link);
        fs::create_symlink("../targets/retargeted.txt", link);
        Require(save.Commit(TestFiles::Filename(link), "new live target").empty(), "commit follows the live target");
    }
    Require(fs::is_symlink(link) && TestFiles::Bytes(moved) == "new live target" &&
                TestFiles::Bytes(target) == "updated through two relative links",
            "retargeting between prepare and commit does not overwrite the stale target or the link");
    const auto missing = links / "dangling.txt";
    fs::create_symlink("../targets/created.txt", missing);
    Save(missing, "created target");
    Require(fs::is_symlink(missing) && TestFiles::Bytes(targets / "created.txt") == "created target",
            "saving a dangling symbolic link creates its target without replacing the link");
    const auto copy = links / "copy.txt";
    fs::create_symlink("../targets/copy-target.txt", copy);
    Require(DocumentFiles::PrepareSaveCopy(TestFiles::Filename(copy)).empty() && fs::is_symlink(copy) &&
                fs::is_regular_file(targets / "copy-target.txt") && fs::file_size(targets / "copy-target.txt") == 0,
            "Save Copy creates a missing target through a relative symbolic link without replacing the link");
    Save(copy, "copy bytes");
    Require(fs::is_symlink(copy) && TestFiles::Bytes(targets / "copy-target.txt") == "copy bytes",
            "Save Copy commits through the original symbolic link");
    for (const auto& directory : {targets, links})
        for (const auto& entry : fs::directory_iterator(directory))
            Require(!entry.path().filename().string().contains(".wxnotepad-"),
                    "successful and superseded saves leave no temporary siblings");
}
void Permissions(const fs::path& root) {
    using enum fs::perms;
    for (const auto mode :
         {owner_all | group_read | group_exec | others_read | others_exec, owner_read | owner_write | group_read}) {
        const auto target = root / "script.sh";
        TestFiles::WriteBytes(target, "original");
        fs::permissions(target, mode);
        Save(target, "new script");
        Require((fs::status(target).permissions() & fs::perms::mask) == mode &&
                    TestFiles::Bytes(target) == "new script",
                "atomic replacement preserves existing executable and group-access permissions");
    }
}
void WatchTarget(wxFrame& owner, const fs::path& root) {
    const auto links = root / "links";
    const auto targets = root / "targets";
    fs::create_directory(links);
    fs::create_directory(targets);
    const auto target = targets / "document.txt";
    const auto link = links / "document.txt";
    TestFiles::WriteBytes(target, "initial");
    fs::create_symlink(target, link);
    int decisions = 0;
    FileChangeMonitor monitor(owner, [&decisions] {
        ++decisions;
        return FileChangeMonitor::Decision::Reloaded;
    });
    constexpr int PollMilliseconds = 20;
    monitor.Refresh(TestFiles::Filename(link), {FileWatchingMode::AutoReload, PollMilliseconds, PollMilliseconds});
    const auto settle = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    while (std::chrono::steady_clock::now() < settle) {
        wxYield();
        wxMilliSleep(PollMilliseconds);
    }
    TestFiles::WriteBytes(target, "changed independently in the other directory");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (decisions == 0 && std::chrono::steady_clock::now() < deadline) {
        wxYield();
        wxMilliSleep(PollMilliseconds);
    }
    Require(decisions == 1, "external target edits are detected without an unrelated event in the link directory");
    monitor.Stop();
    Require(fs::is_symlink(link) && TestFiles::Bytes(target) == "changed independently in the other directory",
            "monitoring does not change the link or the external bytes");
}
class FileBugFixture {
public:
    bool Start() {
        wxTheApp->CallAfter([this] { Execute(); });
        return true;
    }
    int Run() {
        wxTheApp->OnRun();
        return result_;
    }

private:
    void Execute() noexcept {
        auto* owner = std::make_unique<wxFrame>(nullptr, wxID_ANY, "Owned file regressions").release();
        try {
            TestFiles::TemporaryRoot root;
            if (const auto mode = wxTheApp->argc > 1 ? wxString(wxTheApp->argv[1]).utf8_string() : std::string("links");
                mode == "links")
                SymbolicLinks(root.Path());
            else if (mode == "permissions")
                Permissions(root.Path());
            else if (mode == "watch")
                WatchTarget(*owner, root.Path());
            else
                throw NativeFixture::Failure("unknown file regression");
            result_ = 0;
        } catch (const std::exception& error) {
            DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
        }
        owner->Destroy();
        wxTheApp->ExitMainLoop();
    }
    int result_ = 1;
};
} // namespace
WXNOTEPAD_NATIVE_FIXTURE(FileBugFixture);
