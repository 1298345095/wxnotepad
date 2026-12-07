#include "app/windows_elevation.h"
#ifdef __WXMSW__
#include <wx/app.h>
#include <wx/window.h>
#include <wx/utils.h>
#include <windows.h>
#include <shellapi.h>
#include <objbase.h>
#include <sddl.h>
#include <chrono>
#include <memory>

namespace {
struct CloseNativeHandle {
    void operator()(void* handle) const { CloseHandle(handle); }
};
using NativeHandle = std::unique_ptr<void, CloseNativeHandle>;
struct FreeLocalMemory {
    void operator()(void* memory) const { LocalFree(memory); }
};

bool IsProcessElevated(HANDLE process) {
    HANDLE rawToken = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &rawToken)) return false;
    const NativeHandle token(rawToken);
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    return GetTokenInformation(token.get(), TokenElevation, &elevation, sizeof(elevation), &size) &&
           elevation.TokenIsElevated;
}

wxString Quote(const wxString& value) {
    // Windows argv quoting: double backslashes before a quote or closing quote.
    wxString result = "\"";
    size_t backslashes = 0;
    for (const auto character : value) {
        if (character == '\\') {
            ++backslashes;
            continue;
        }
        result += wxString('\\', backslashes * (character == '"' ? 2 : 1));
        backslashes = 0;
        if (character == '"') result += '\\';
        result += character;
    }
    result += wxString('\\', backslashes * 2);
    return result + '"';
}
} // namespace

bool WindowsElevation::IsElevated() {
    return IsProcessElevated(GetCurrentProcess());
}

bool WindowsElevation::AcknowledgeReady(const wxString& eventName) {
    if (eventName.empty()) return true;
    if (!IsElevated()) return false;
    const NativeHandle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, eventName.wc_str()));
    return ready && SetEvent(ready.get());
}

WindowsElevation::Result WindowsElevation::Launch(wxWindow& owner, std::vector<wxString> arguments,
                                                  const wxString& directory, wxString& error) {
    if (arguments.empty()) return Result::Failed;
    GUID identity{};
    if (FAILED(CoCreateGuid(&identity))) return Result::Failed;
    wchar_t guid[40]{};
    if (!StringFromGUID2(identity, guid, static_cast<int>(std::size(guid)))) return Result::Failed;
    const wxString eventName = "Local\\wxnotepad-elevation-" + wxString(guid);
    // UAC may use another administrator's credentials. That elevated token
    // needs only permission to signal; the creating owner keeps full access.
    PSECURITY_DESCRIPTOR rawSecurity = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;OW)(A;;0x2;;;BA)", SDDL_REVISION_1,
                                                              &rawSecurity, nullptr))
        return Result::Failed;
    const std::unique_ptr<void, FreeLocalMemory> security(rawSecurity);
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), security.get(), FALSE};
    const NativeHandle ready(CreateEventW(&attributes, TRUE, FALSE, eventName.wc_str()));
    if (!ready) {
        error = wxSysErrorMsg();
        return Result::Failed;
    }
    arguments.emplace_back("--elevation-ready");
    arguments.push_back(eventName);
    wxString parameters;
    for (size_t index = 1; index < arguments.size(); ++index) {
        if (index != 1) parameters += ' ';
        parameters += Quote(arguments[index]);
    }
    SHELLEXECUTEINFOW launch{};
    launch.cbSize = sizeof(launch);
    launch.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC | SEE_MASK_NOZONECHECKS;
    launch.hwnd = static_cast<HWND>(owner.GetHandle());
    launch.lpVerb = L"runas";
    launch.lpFile = arguments.front().wc_str();
    launch.lpParameters = parameters.wc_str();
    launch.lpDirectory = directory.empty() ? nullptr : directory.wc_str();
    launch.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&launch)) {
        const auto failure = GetLastError();
        if (failure == ERROR_CANCELLED) return Result::Cancelled;
        error = wxSysErrorMsg(failure);
        return Result::Failed;
    }
    const NativeHandle child(launch.hProcess);
    if (!child) return Result::Failed;
    // Keep the original alive and responsive while the independent child loads.
    // Disabling owned top-level windows prevents another menu command closing it.
    const wxWindowDisabler disabled;
    constexpr auto ChildStartupBudget = std::chrono::seconds(30);
    const auto deadline = std::chrono::steady_clock::now() + ChildStartupBudget;
    HANDLE handles[]{ready.get(), child.get()};
    while (std::chrono::steady_clock::now() < deadline) {
        constexpr DWORD NativeMessagePollMilliseconds = 50;
        const DWORD status = MsgWaitForMultipleObjects(2, handles, FALSE, NativeMessagePollMilliseconds, QS_ALLINPUT);
        if (status == WAIT_OBJECT_0)
            // AcknowledgeReady checks the child's actual TokenElevation before
            // signalling. A medium parent cannot query another account's token.
            return WaitForSingleObject(child.get(), 0) == WAIT_TIMEOUT ? Result::Ready : Result::Failed;
        if (status == WAIT_OBJECT_0 + 1 || status == WAIT_FAILED) return Result::Failed;
        if (status == WAIT_OBJECT_0 + 2) wxTheApp->Yield(true);
    }
    return Result::Failed;
}
#endif
