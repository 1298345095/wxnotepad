#pragma once

#include "document/document_file.h"
#include <map>
#include <wx/string.h>

class IniDocument;

// Serialize writers in the file's directory. Its identity survives replacement
// of the INI and also covers the dark profile saved alongside the main file.
class IniDirectoryUpdate final {
public:
    explicit IniDirectoryUpdate(const wxString& file);
    ~IniDirectoryUpdate();
    IniDirectoryUpdate(const IniDirectoryUpdate&) = delete;
    IniDirectoryUpdate& operator=(const IniDirectoryUpdate&) = delete;
    explicit operator bool() const;
    bool Load(IniDocument& document, const wxString& defaultText = {});
    bool Commit(const IniDocument& document) const;

private:
    // Main settings and the dark profile can both be loaded before either commit.
    std::map<wxString, DocumentFiles::FileVersion> versions_;
#ifdef __WXMSW__
    void* mutex_ = nullptr;
#else
    int directory_ = -1;
#endif
};
