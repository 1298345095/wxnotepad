#include "app/dialogs/win_edit_input.h"
#include "app/localization.h"
#include <wx/dialog.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textbuf.h>
#include <wx/textctrl.h>

wxTextCtrl* AddWinEditInput(wxDialog& dialog, wxSizer& contents, const wxString& label, const wxString& name,
                            const wxString& value) {
    contents.Add(new wxStaticText(&dialog, wxID_ANY, label), 0, wxLEFT | wxRIGHT | wxTOP, dialog.FromDIP(10));
    auto display = value;
    display.Replace("\r\n", "\n");
    auto* input = new wxTextCtrl(&dialog, wxID_ANY, display, wxDefaultPosition,
                                 wxSize(dialog.FromDIP(400), dialog.GetCharHeight() + dialog.FromDIP(12)),
                                 wxTE_MULTILINE | wxTE_PROCESS_ENTER);
    input->SetName(name);
    AppLocalization::SetAccessibleName(*input, wxControl::GetLabelText(label));
    contents.Add(input, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dialog.FromDIP(10));
    return input;
}

wxString ReadWinEditInput(const wxTextCtrl& input) {
    // GTK can retain pasted CRLF alongside typed LF. Convert each line
    // break once before the editor applies the document's EOL mode.
    return wxTextBuffer::Translate(input.GetValue(), wxTextFileType_Dos);
}
