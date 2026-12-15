#include "app/dialogs/selection_warning.h"
#include "app/dialogs/insert_tag_dialog.h"
#include "app/dialogs/dialog_layout.h"
#include "app/dialogs/win_edit_input.h"
#include <wx/translation.h>
#include "editor/editor_control.h"
#include "editor/html_tag.h"
#include "syntax/syntax_catalog.h"
#include <wx/dialog.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
namespace {
wxString ClosingTag(const wxString& text, bool xml) {
    // Original EditInsertTagDlgProc scans the first '<' and first following '>'.
    if (text.length() < 3) return {};
    const auto start = text.find('<');
    if (start == wxString::npos) return {};
    auto current = start + 1;
    while (current < text.length() && HtmlTag::IsNameCharacter(text[current].GetValue()))
        ++current;
    const auto name = text.Mid(start + 1, current - start - 1);
    const auto end = text.find('>', current);
    if (name.empty() || end == wxString::npos || text[end - 1] == '/') return {};
    if (!xml && name.length() < 13 && HtmlTag::IsVoid(name.utf8_string())) return {};
    return "</" + name + ">";
}
} // namespace

void ShowInsertTagDialog(wxWindow* parent, EditorControl& editor, SyntaxLanguage language) {
    const auto targetIsCurrent = editor.CaptureEditTargetCheck();
    // Original Notepad4 89b8b36 Edit.cpp::EditInsertTagDlgProc and IDD_INSERTTAG.
    wxDialog dialog(parent, wxID_ANY, _("Insert HTML/XML Tag"), wxDefaultPosition, wxDefaultSize,
                    wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    auto* contents = new wxBoxSizer(wxVERTICAL);
    auto fields = std::make_unique<wxFlexGridSizer>(1);
    fields->AddGrowableCol(0);
    // Original ResizeDlg_InitY2 gives the opening tag 75% of added height.
    fields->AddGrowableRow(1, 3);
    fields->AddGrowableRow(3, 1);
    auto* opening = AddWinEditInput(dialog, *fields, _("&Opening tag (with attributes):"), "Opening tag", "<tag>");
    auto* closing = AddWinEditInput(dialog, *fields, _("&Closing tag (can be edited):"), "Closing tag", "</tag>");
    contents->Add(fields.release(), 1, wxEXPAND);
    const bool xml = SyntaxSettingsLanguage(language) == SyntaxLanguage::Xml;
    opening->Bind(wxEVT_TEXT, [opening, closing, xml](wxCommandEvent&) {
        // A new opening edit overwrites even an explicitly edited closing tag.
        closing->ChangeValue(ClosingTag(opening->GetValue(), xml));
    });
    contents->Add(dialog.CreateSeparatedButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxALL, dialog.FromDIP(10));
    DialogLayout::Fit(dialog, contents, DialogLayout::Resize::Both);
    const auto accept = [opening, closing, &editor, &dialog, &targetIsCurrent] {
        auto before = opening->GetValue();
        auto after = closing->GetValue();
        before.Replace("\n", "\r\n");
        after.Replace("\n", "\r\n");
        if (targetIsCurrent() && !editor.EncloseSelection(before, after)) ShowRectangularSelectionWarning(&dialog);
        dialog.EndModal(wxID_OK);
    };
    dialog.Bind(wxEVT_BUTTON, [accept](wxCommandEvent&) { accept(); }, wxID_OK);
    for (auto* input : {opening, closing}) {
        input->Bind(wxEVT_KEY_DOWN, [accept](wxKeyEvent& event) {
            // Original MultilineEditProc accepts Enter; Shift+Enter inserts a line break.
            if (event.GetKeyCode() == WXK_RETURN && !event.ShiftDown())
                accept();
            else
                event.Skip();
        });
    }
    opening->SetFocus();
    opening->SetSelection(1, 4);
    dialog.CentreOnParent();
    dialog.ShowModal();
    editor.SetFocus();
}
