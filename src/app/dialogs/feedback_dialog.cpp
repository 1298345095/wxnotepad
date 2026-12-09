#include "app/dialogs/feedback_dialog.h"
#include "app/dialogs/dialog_layout.h"
#include <wx/translation.h>
#include <wx/artprov.h>
#include <wx/checkbox.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/stattext.h>
#include <utility>

namespace {
struct Appearance {
    wxString title;
    wxArtID icon;
    int buttons;
};

Appearance AppearanceFor(Feedback::Style style) {
    using enum Feedback::Style;
    switch (style) {
    case SearchNotice:
        return {"wxnotepad", wxART_WARNING, wxOK};
    case SearchConfirmation:
        return {"wxnotepad", wxART_INFORMATION, wxOK | wxCANCEL};
    case EncodingConversion:
        return {_("Encoding Conversion"), wxART_WARNING, wxYES | wxNO};
    case EncodingLoss:
        return {_("Encoding character loss"), wxART_WARNING, wxOK | wxCANCEL};
    }
    std::unreachable();
}
} // namespace

FeedbackDialog::FeedbackDialog(wxWindow* parent, Feedback::Message type, const wxString& message,
                               bool allowSuppression) {
    const auto appearance = AppearanceFor(type.style);
    Create(parent, wxID_ANY, appearance.title);
    SetName(type.IsSearch() ? "Search feedback" : "Encoding warning");
    auto* layout = new wxBoxSizer(wxVERTICAL);
    auto* contents = new wxBoxSizer(wxHORIZONTAL);
    contents->Add(
        new wxStaticBitmap(this, wxID_ANY, wxArtProvider::GetBitmapBundle(appearance.icon, wxART_MESSAGE_BOX)), 0,
        wxALL, FromDIP(16));
    auto* text = new wxStaticText(this, wxID_ANY, message);
    text->SetName(type.key);
    contents->Add(text, 0, wxALL | wxALIGN_CENTER_VERTICAL, FromDIP(16));
    layout->Add(contents);
    suppress_ = new wxCheckBox(this, wxID_ANY, _("&Don't show this message again."));
    suppress_->SetName(type.IsSearch() ? "Suppress search message" : "Suppress message");
    suppress_->Enable(allowSuppression);
    auto footer = std::make_unique<wxBoxSizer>(wxHORIZONTAL);
    footer->Add(suppress_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(16));
    footer->AddStretchSpacer();
    footer->Add(CreateStdDialogButtonSizer(appearance.buttons), 0, wxALIGN_CENTER_VERTICAL);
    layout->Add(footer.release(), 0, wxEXPAND | wxALL, FromDIP(DialogLayout::MarginDip));
    if (type.style == Feedback::Style::EncodingConversion) {
        Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_YES); }, wxID_YES);
        Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_NO); }, wxID_NO);
    }
    DialogLayout::Fit(*this, layout);
    CentreOnParent();
}

FeedbackChoice FeedbackDialog::Choose() {
    const int response = ShowModal();
    return {response == wxID_OK || response == wxID_YES, suppress_->GetValue()};
}
