#pragma once

#include "document/document_file.h"
#include <optional>
#include <cstdint>
#include <string_view>
#include <wx/string.h>
#include "ScintillaTypes.h"

namespace DocumentBackups {
// Returns an empty path if the recovery directory cannot be created.
wxString EnsureDirectory();
struct CreatedBackup {
    wxString path;
    DocumentFiles::FileVersion version;
};

// Returns the file and its version, or empty on failure. A failed sibling write never
// falls back: only failure to create it permits the shared backup directory.
std::optional<CreatedBackup> Write(const wxString& source, std::string_view bytes, bool automatic,
                                   unsigned bufferCodePage, Scintilla::EndOfLine lineEnding);
} // namespace DocumentBackups
