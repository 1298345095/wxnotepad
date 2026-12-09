#pragma once
#include "syntax/syntax_catalog.h"
#include <wx/bmpbndl.h>
#include <map>

class wxTreeCtrl;
struct OriginalSettings;

// One native file icon per distinct extension, shared by its scheme and styles.
// wx's bitmap bundles retain DPI variants for the dialog's lifetime.
class SchemeTreeImages {
public:
    explicit SchemeTreeImages(const OriginalSettings& settings);
    int Folder() const { return 0; }
    int Scheme(SyntaxLanguage language);
    void Install(wxTreeCtrl& tree) const;

private:
    const OriginalSettings& settings_;
    wxVector<wxBitmapBundle> images_;
    std::map<wxString, int> extensions_;
};

wxBitmapBundle StyleInformationIcon();
wxBitmapBundle StyleNavigationIcon(bool next);
