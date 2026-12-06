#pragma once

#include <wx/event.h>
#include <wx/string.h>
#include <wx/timer.h>
#include <chrono>
#include <cstdint>

class EditorFrame;

// Pinned Notepad4 PasteBoardTimer: observe publications, then paste the latest
// offer after it has settled. The session follows the frame's current document.
class PasteBoard final : public wxEvtHandler {
public:
    explicit PasteBoard(EditorFrame& frame);
    ~PasteBoard() override;
    void Changed();
    wxString Label() const;
    wxString Error() const;

private:
    void Capture();
    EditorFrame& frame_;
    wxTimer timer_;
    std::chrono::steady_clock::time_point changedAt_;
    bool pending_ = false;
    bool capturing_ = false;
    bool active_ = false;
    bool wayland_ = false;
    uint64_t sequence_ = 0;
#ifdef __WXGTK__
    unsigned long ownerChanged_ = 0;
#endif
};
