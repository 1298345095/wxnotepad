#pragma once

#include <wx/event.h>
#include <memory>

class ApplicationTrayIcon;
class EditorFrame;

// Coordinates native minimization with publication of this frame's tray icon.
class WindowTray final : public wxEvtHandler {
public:
    explicit WindowTray(EditorFrame& frame) : frame_(frame) {}
    void BindEvents(bool startInTray);
    void Iconize(bool iconize);
    void Minimize();
    void Restore(bool activate);
    void RestoreIfPublished();
    void Withdraw();
    void UpdateTitle(const wxString& title);

private:
    bool UseTrayOnMinimize() const;
    void OnIconize(wxIconizeEvent& event);
    void CompletePublication(std::weak_ptr<ApplicationTrayIcon> requested, bool published);
#ifdef __WXGTK__
    void OnStartupPaint(wxPaintEvent& event);
    void MinimizeAfterPaint();
    bool firstPaintPending_ = false;
    bool minimizePending_ = false;
#endif
    EditorFrame& frame_;
    std::shared_ptr<ApplicationTrayIcon> icon_;
    bool nativeFallback_ = false;
};
