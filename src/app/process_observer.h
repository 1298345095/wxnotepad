#pragma once

#include <wx/event.h>
#include <wx/gdicmn.h>
#include <wx/timer.h>
#include <cstdint>
#include <optional>

class EditorFrame;
class wxWindowDestroyEvent;

// Opt-in observation of the actual application; owns no alternate editor.
class ProcessObserver final : public wxEvtHandler {
public:
    ProcessObserver(EditorFrame& frame, wxString directory);
    ~ProcessObserver() override;

private:
    struct Command {
        wxString sequence;
        wxString operation;
        wxString source;
    };
    EditorFrame* frame_;
    wxString observation_;
    wxString sequence_ = "0";
    wxString result_ = "ok";
    wxTimer observer_;
    wxTimer modalPublisher_;
    bool lastDirty_ = false;
    bool lastActive_ = false;
    bool lastShown_ = false;
    uint64_t lastDocumentRevision_ = 0;
    uint64_t lastSelectionRevision_ = 0;
    bool lastReadOnly_ = false;
    wxString lastPositionStatus_;
    wxSize lastFrameSize_;
    bool lastInitialWindowPositionPending_ = false;
    bool publishPending_ = false;
    bool publicationQueued_ = false;
    bool closePending_ = false;
    bool commandPending_ = false;
    bool dispatching_ = false;
    bool capturing_ = false;
#ifdef __WXGTK__
    bool initialFramePainted_ = false;
#endif
    void Publish();
    void PublishNow();
    void CommandFailure(const char* stage, unsigned long error);
    std::optional<Command> ConsumeCommand(const wxString& path);
    void Observe();
    void OnFrameDestroyed(wxWindowDestroyEvent& event);
};
