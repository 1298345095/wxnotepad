#pragma once

#include <wx/string.h>
#include <memory>

class EditorFrame;
struct WindowRequest;

// One receiver per editor process, scoped to its user's native desktop session.
class WindowRouting final {
public:
    enum class Result { NewWindow, Handled, Failed };
    static Result Route(const WindowRequest& request, bool reuseWindow, bool singleFileInstance);
    static void SetStartupId(const wxString& id);
    static wxString StartupId(const wxString& desktopId, const wxString& waylandToken);
    explicit WindowRouting(EditorFrame& frame);
    ~WindowRouting();
    bool IsOk() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
