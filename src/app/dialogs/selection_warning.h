#pragma once
#include <wx/msgdlg.h>
#include <wx/translation.h>

inline void ShowRectangularSelectionWarning(wxWindow* parent) {
    wxMessageBox(_("This operation can't be performed within a rectangular selection."), "wxnotepad",
                 wxOK | wxICON_WARNING, parent);
}

inline void ShowReplaceSelectionWarning(wxWindow* parent) {
    // TRANSLATORS: Original Notepad4 89b8b36 IDS_SELRECT; keep the original English spelling.
    wxMessageBox(_("This operation can't be perfomed within a rectangular selection."), "wxnotepad",
                 wxOK | wxICON_WARNING, parent);
}
