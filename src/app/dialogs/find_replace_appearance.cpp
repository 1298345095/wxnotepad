#include "app/dialogs/find_replace_dialog.h"
#include "app/dialogs/dialog_layout.h"
#include "editor/editor_control.h"
#include "settings/original_settings.h"
#include "app/window_transparency.h"
#include <wx/checkbox.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>
#include <wx/translation.h>
#include <wx/stattext.h>

namespace {
// Notepad4 89b8b36 Edit.h, low FindReplaceOption bits.
constexpr int TransparentOnBlurOption = 2;
constexpr int MonospacedFontOption = 4;
} // namespace

void FindReplaceDialog::InitializeAppearance(wxSizer& fields) {
    transparentOnBlur_ = new wxCheckBox(this, wxID_ANY, _("Transparent on losing focus"));
    transparentOnBlur_->SetName("Transparent on losing focus");
    monospacedFont_ = new wxCheckBox(this, wxID_ANY, _("Use monospaced font"));
    monospacedFont_->SetName("Use monospaced font");
    for (auto* option : {transparentOnBlur_, monospacedFont_})
        fields.Add(option, 0, wxTOP, FromDIP(DialogLayout::GapDip));
    appearanceCapability_ = new wxStaticText(this, wxID_ANY, "");
    appearanceCapability_->SetName("Dialog appearance availability");
    fields.Add(appearanceCapability_, 0, wxTOP, FromDIP(DialogLayout::GapDip));
    transparentOnBlur_->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
        if (!appearanceSettings_) return;
        auto& options = appearanceSettings_->findReplaceOption;
        options = (options & ~TransparentOnBlurOption) | (transparentOnBlur_->GetValue() ? TransparentOnBlurOption : 0);
        ApplyAppearanceTransparency(IsActive());
    });
    monospacedFont_->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
        if (!appearanceSettings_) return;
        auto& options = appearanceSettings_->findReplaceOption;
        options = (options & ~MonospacedFontOption) | (monospacedFont_->GetValue() ? MonospacedFontOption : 0);
        ApplyAppearanceFont();
    });
    Bind(wxEVT_DPI_CHANGED, [this](wxDPIChangedEvent& event) {
        event.Skip();
        CallAfter([this] { ApplyAppearanceFont(); });
    });
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& event) {
        event.Skip();
        CallAfter([this] { ApplyAppearanceFont(); });
    });
    Bind(wxEVT_ACTIVATE, [this](wxActivateEvent& event) {
        ApplyAppearanceTransparency(event.GetActive());
        if (event.GetActive()) ApplyAppearanceFont();
        event.Skip();
    });
    Bind(wxEVT_SHOW, [this](wxShowEvent& event) {
        if (event.IsShown()) ApplyAppearanceTransparency(true);
        event.Skip();
    });
}

void FindReplaceDialog::ConfigureAppearance(SettingsStore* store, OriginalSettings& settings, bool useCodeStyle) {
    appearanceStore_ = store;
    appearanceSettings_ = &settings;
    appearanceUseCodeStyle_ = useCodeStyle;
    transparentOnBlur_->SetValue((settings.findReplaceOption & TransparentOnBlurOption) != 0);
    monospacedFont_->SetValue((settings.findReplaceOption & MonospacedFontOption) != 0);
    const bool available = !appearanceTransparencyFailed_ && SupportsNativeWindowTransparency(*this);
    transparentOnBlur_->Enable(available);
    const auto unavailable = available ? wxString{} : _("Window transparency is unavailable on this desktop.");
    transparentOnBlur_->SetToolTip(unavailable);
    appearanceCapability_->SetLabel(unavailable);
    appearanceCapability_->Show(!unavailable.empty());
    ApplyAppearanceFont();
}

void FindReplaceDialog::ApplyAppearanceTransparency(bool active) {
    if (!appearanceSettings_ || appearanceTransparencyFailed_ || !SupportsNativeWindowTransparency(*this)) return;
    const bool transparent = !active && (appearanceSettings_->findReplaceOption & TransparentOnBlurOption) != 0;
    if (!ApplyNativeWindowTransparency(*this, transparent, appearanceSettings_->findReplaceOpacityLevel)) {
        appearanceTransparencyFailed_ = true;
        ConfigureAppearance(appearanceStore_, *appearanceSettings_, appearanceUseCodeStyle_);
        DialogLayout::Fit(*this, GetSizer(), DialogLayout::Resize::Horizontal, true);
    }
}

void FindReplaceDialog::ApplyAppearanceFont() {
    if (!appearanceSettings_) return;
    auto font = GetFont();
    if (monospacedFont_->GetValue()) {
        // Original Style_CreateCodeFont: global code face, active global Code/Text
        // base size, normal attributes. Lexer overrides and editor zoom don't apply.
        const auto& fonts = editor_.Fonts();
        font = DefaultStyleFont(fonts, true);
        font.SetFractionalPointSize(DefaultStyleFont(fonts, appearanceUseCodeStyle_).GetFractionalPointSize());
        font.SetWeight(wxFONTWEIGHT_NORMAL);
        font.SetStyle(wxFONTSTYLE_NORMAL);
        font.SetUnderlined(false);
        font.SetStrikethrough(false);
    }
    if (query_->GetFont() == font && replacement_->GetFont() == font) return;
    for (auto* control : {query_, replacement_}) {
        control->SetFont(font);
        control->SetMinSize(wxSize(FromDIP(320), control->GetCharHeight() + FromDIP(12)));
        control->InvalidateBestSize();
    }
    DialogLayout::Fit(*this, GetSizer(), DialogLayout::Resize::Horizontal, true);
}
