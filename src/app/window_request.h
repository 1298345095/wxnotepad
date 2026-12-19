#pragma once

#include "document/document_session.h"
#include "editor/go_to_location.h"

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
    using SourceEncoding = std::variant<std::monostate, DocumentLoad::NativeAnsiSource, EncodingChoice>;
    SourceEncoding source;
    DocumentLoad::SourceDecoding LoadSource(bool newlyCreated = false) const;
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

namespace WindowRequestProtocol {
inline constexpr size_t MaximumPacketBytes = 1024 * 1024;
wxString Encode(const WindowRequest& request);
std::optional<wxString> DecodeText(const wxString& field);
std::optional<WindowRequest> Decode(const wxString& packet);
} // namespace WindowRequestProtocol
