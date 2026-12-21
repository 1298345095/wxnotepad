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

bool SetFileTarget(IShellLinkW& link, const wxString& target) {
    // SetPath expands %NAME% even when it is part of a literal filename.
    if (target.Freq('%') < 2) return SUCCEEDED(link.SetPath(target.wc_str()));
    auto* item = ILCreateFromPathW(target.wc_str());
    if (!item) return false;
    const auto result = link.SetIDList(item);
    CoTaskMemFree(item);
    return SUCCEEDED(result);
}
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
    return Save(path, target, {}, {});
}

bool ShellLinks::Save(const wxString& path, const wxString& target, const wxString& arguments,
                      const wxString& description) {
    const ShellLinkFile shell;
    return shell.file && SetFileTarget(*shell.link.Get(), target) &&
           (arguments.empty() || SUCCEEDED(shell.link->SetArguments(arguments.wc_str()))) &&
           (description.empty() || SUCCEEDED(shell.link->SetDescription(description.wc_str()))) &&
           SUCCEEDED(shell.file->Save(path.wc_str(), TRUE));
}
