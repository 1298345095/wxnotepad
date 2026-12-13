#pragma once
#include <wx/msgdlg.h>
#include <wx/translation.h>

inline void ShowRectangularSelectionWarning(wxWindow* parent) {
    wxMessageBox(_("This operation can't be performed within a rectangular selection."), "wxnotepad",
                 wxOK | wxICON_WARNING, parent);
}

inline void ShowReplacementFailure(wxWindow* parent) {
    // TRANSLATORS: The editor stopped during replacement. Earlier matches may already have changed.
    wxMessageBox(_("Could not finish replacing text. Check the document before continuing."), "wxnotepad",
                 wxOK | wxICON_ERROR, parent);
}

inline void ShowReplaceSelectionWarning(wxWindow* parent) {
    // TRANSLATORS: Original Notepad4 89b8b36 IDS_SELRECT; keep the original English spelling.
    wxMessageBox(_("This operation can't be perfomed within a rectangular selection."), "wxnotepad",
                 wxOK | wxICON_WARNING, parent);
}
