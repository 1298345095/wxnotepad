#include "app/file_change_monitor.h"
#include "document/document_file.h"
#include "diagnostics/print.h"
#include "file_helpers.h"
#include <wx/wx.h>
#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
namespace fs = std::filesystem;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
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
    for (const auto& directory : {targets, links})
        for (const auto& entry : fs::directory_iterator(directory))
            Require(entry.path().filename().string().find(".wxnotepad-") == std::string::npos,
                    "successful and superseded saves leave no temporary siblings");
}
void Permissions(const fs::path& root) {
    for (const auto mode : {fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                                fs::perms::others_read | fs::perms::others_exec,
                            fs::perms::owner_read | fs::perms::owner_write | fs::perms::group_read}) {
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
    FileChangeMonitor monitor(owner, [&] {
        ++decisions;
        return true;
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
class FileBugApp final : public wxApp {
public:
    bool OnInit() override {
        CallAfter([this] {
            auto* owner = new wxFrame(nullptr, wxID_ANY, "Owned file regressions");
            try {
                TestFiles::TemporaryRoot root;
                const auto mode = argc > 1 ? wxString(argv[1]).utf8_string() : std::string("links");
                if (mode == "links")
                    SymbolicLinks(root.Path());
                else if (mode == "permissions")
                    Permissions(root.Path());
                else if (mode == "watch")
                    WatchTarget(*owner, root.Path());
                else
                    throw std::runtime_error("unknown file regression");
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            }
            owner->Destroy();
            ExitMainLoop();
        });
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }

private:
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(FileBugApp);
