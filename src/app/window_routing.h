#pragma once

#include <wx/string.h>
#include <memory>
#include "document/document_session.h"
#include "editor/go_to_location.h"

class EditorFrame;

struct StartupSearch {
    wxString query;
    bool regularExpression = false;
    bool transformBackslashes = false;
    bool backward = false;
};

struct WindowRequest {
    wxString startup;
    // Internal relaunch format; keep its source-decoding handoff independent.
    std::optional<EncodingChoice> encoding;
    // Original public format switches are applied after loading/jumping.
    std::optional<EncodingChoice> currentEncoding;
    std::optional<Scintilla::EndOfLine> eol;
    std::optional<SyntaxLanguage> scheme;
    std::optional<wxString> titleExcerpt;
    DocumentLoad::SourceDecoding source;
    std::optional<InitialLocation> initialLocation;
    bool readOnly = false;
    bool ordinaryFile = false;
    bool quietCreate = false;
    std::optional<bool> changeNotify;
    Scintilla::Position line = 0;
    Scintilla::Position column = 0;
    wxString startupId;
    std::optional<StartupSearch> search;
};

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
