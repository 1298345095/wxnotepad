#include "app/shell_link.h"
#include <iterator>
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

namespace {
struct ShellLinkFile final {
    ShellLinkFile() {
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))))
            link.As(&file);
    }
    Microsoft::WRL::ComPtr<IShellLinkW> link;
    Microsoft::WRL::ComPtr<IPersistFile> file;
};
} // namespace

std::optional<wxString> ShellLinks::ReadTarget(const wxString& path, unsigned flags) {
    const ShellLinkFile shell;
    if (!shell.file || FAILED(shell.file->Load(path.wc_str(), STGM_READ))) return {};
    constexpr size_t WindowsPathCapacity = 32768;
    wchar_t target[WindowsPathCapacity]{};
    if (FAILED(shell.link->GetPath(target, static_cast<int>(std::size(target)), nullptr, flags)) || !*target) return {};
    return wxString(target);
}

bool ShellLinks::Save(const wxString& path, const wxString& target) {
    const ShellLinkFile shell;
    return shell.file && SUCCEEDED(shell.link->SetPath(target.wc_str())) &&
           SUCCEEDED(shell.file->Save(path.wc_str(), TRUE));
}
