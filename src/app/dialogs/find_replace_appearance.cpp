#include "app/dialogs/find_replace_dialog.h"
#include "app/dialogs/dialog_layout.h"
#include "editor/editor_control.h"
#include "settings/original_settings.h"
#include "app/window_transparency.h"
#include "app/new_window.h"
#include "settings/settings_store.h"
#include <wx/checkbox.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>
#include <wx/translation.h>
#include <wx/stattext.h>
#include <wx/button.h>
#include <wx/display.h>
#include <wx/choice.h>
#include <algorithm>
#include <limits>
#ifdef __WXGTK__
#include <gtk/gtk.h>
#endif

namespace {
// Notepad4 89b8b36 Edit.h, low FindReplaceOption bits.
constexpr int TransparentOnBlurOption = 2;
constexpr int MonospacedFontOption = 4;
} // namespace

void FindReplaceDialog::InitializeAppearance(wxSizer& fields) {
    // TRANSLATORS: Find/Replace opacity checkbox; original IDD_FIND/IDD_REPLACE IDC_TRANSPARENT.
    transparentOnBlur_ = new wxCheckBox(this, wxID_ANY, _("Transparent on losing focus"));
    transparentOnBlur_->SetName("Transparent on losing focus");
    // TRANSLATORS: Find/Replace edit/history font checkbox; original IDC_USEMONOSPACEDFONT.
    monospacedFont_ = new wxCheckBox(this, wxID_ANY, _("Use monospaced font"));
    monospacedFont_->SetName("Use monospaced font");
    for (auto* option : {transparentOnBlur_, monospacedFont_})
        fields.Add(option, 0, wxTOP, FromDIP(DialogLayout::GapDip));
    appearanceCapability_ = new wxStaticText(this, wxID_ANY, "");
    appearanceCapability_->SetName("Dialog appearance availability");
    fields.Add(appearanceCapability_, 0, wxTOP, FromDIP(DialogLayout::GapDip));
    auto* positionButtons = new wxBoxSizer(wxHORIZONTAL);
    // TRANSLATORS: Save Find/Replace dialog position relative to its parent; original IDC_SAVEPOSITION.
    saveDialogPosition_ = new wxButton(this, wxID_ANY, _("Save Position"));
    saveDialogPosition_->SetName("Save dialog position");
    // TRANSLATORS: Clear saved Find/Replace offsets and centre the dialog; original IDC_RESETPOSITION.
    resetDialogPosition_ = new wxButton(this, wxID_ANY, _("Reset Position"));
    resetDialogPosition_->SetName("Reset dialog position");
    positionButtons->Add(saveDialogPosition_, 0, wxRIGHT, FromDIP(DialogLayout::GapDip));
    positionButtons->Add(resetDialogPosition_);
    fields.Add(positionButtons, 0, wxTOP, FromDIP(DialogLayout::GapDip));
    saveDialogPosition_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (HasGlobalWindowCoordinates()) SetAppearanceOffset(GetPosition() - GetParent()->GetScreenPosition());
    });
    resetDialogPosition_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (!HasGlobalWindowCoordinates()) return;
        SetAppearanceOffset({0, 0});
        CentreOnParent();
        ConstrainAppearancePosition(GetPosition());
    });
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
        CallAfter([this] {
            ApplyAppearanceFont(true);
            ConstrainAppearancePosition(GetPosition());
        });
    });
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& event) {
        event.Skip();
        CallAfter([this] { ApplyAppearanceFont(true); });
    });
    Bind(wxEVT_ACTIVATE, [this](wxActivateEvent& event) {
        ApplyAppearanceTransparency(event.GetActive());
        if (event.GetActive()) ApplyAppearanceFont();
        event.Skip();
    });
    Bind(wxEVT_SHOW, [this](wxShowEvent& event) {
#ifdef __WXGTK__
        // A queued map event can arrive after Close. wxGTK's
        // GTKHandleMapped then sets IsShown even though GTK kept the
        // dialog hidden. Present must open a new draft on the next Find.
        if (event.IsShown() && event.GetEventObject() == this && !gtk_widget_get_visible(GTK_WIDGET(GetHandle()))) {
            Hide();
            return;
        }
#endif
        if (event.IsShown()) ApplyAppearanceTransparency(true);
        event.Skip();
    });
#ifdef __WXGTK__
    auto* screen = gtk_widget_get_screen(GTK_WIDGET(GetHandle()));
    const auto handler = g_signal_connect(screen, "composited-changed", G_CALLBACK(+[](GdkScreen*, gpointer data) {
                                              static_cast<FindReplaceDialog*>(data)->UpdateAppearanceCapabilities();
                                          }),
                                          this);
    Bind(wxEVT_DESTROY, [this, screen, handler](wxWindowDestroyEvent& event) {
        if (event.GetEventObject() == this) g_signal_handler_disconnect(screen, handler);
        event.Skip();
    });
#endif
}

void FindReplaceDialog::ConfigureAppearance(SettingsStore* store, OriginalSettings& settings, bool useCodeStyle) {
    appearanceStore_ = store;
    appearanceSettings_ = &settings;
    transparentOnBlur_->SetValue((settings.findReplaceOption & TransparentOnBlurOption) != 0);
    monospacedFont_->SetValue((settings.findReplaceOption & MonospacedFontOption) != 0);
    UpdateAppearanceCapabilities();
    UpdateEditorFont(useCodeStyle);
}

void FindReplaceDialog::UpdateAppearanceCapabilities() {
    const bool available = !appearanceTransparencyFailed_ && SupportsNativeWindowTransparency(*this);
    transparentOnBlur_->Enable(available);
    // TRANSLATORS: Find/Replace capability notice and tooltip for disabled IDC_TRANSPARENT; no original message.
    const auto opacityUnavailable = available ? wxString{} : _("Window transparency is unavailable on this desktop.");
    transparentOnBlur_->SetToolTip(opacityUnavailable);
    const bool coordinates = HasGlobalWindowCoordinates();
    // TRANSLATORS: Capability notice/tooltip for disabled IDC_SAVEPOSITION/IDC_RESETPOSITION; no original message.
    const auto positionUnavailable =
        coordinates ? wxString{} : _("Positioning is managed by this desktop. Saved positions are retained.");
    saveDialogPosition_->Enable(coordinates);
    resetDialogPosition_->Enable(coordinates);
    saveDialogPosition_->SetToolTip(positionUnavailable);
    resetDialogPosition_->SetToolTip(positionUnavailable);
    auto unavailable = opacityUnavailable;
    if (!positionUnavailable.empty()) unavailable += (unavailable.empty() ? "" : "\n") + positionUnavailable;
    const bool capabilityChanged = appearanceCapability_->GetLabel() != unavailable;
    appearanceCapability_->SetLabel(unavailable);
    appearanceCapability_->Show(!unavailable.empty());
    if (capabilityChanged) DialogLayout::Fit(*this, GetSizer(), DialogLayout::Resize::Horizontal, true);
}

void FindReplaceDialog::UpdateEditorFont(bool useCodeStyle) {
    appearanceUseCodeStyle_ = useCodeStyle;
    ApplyAppearanceFont();
}

void FindReplaceDialog::ApplyAppearanceTransparency(bool active) {
    if (!appearanceSettings_ || appearanceTransparencyFailed_ || !SupportsNativeWindowTransparency(*this)) return;
    const bool transparent = !active && (appearanceSettings_->findReplaceOption & TransparentOnBlurOption) != 0;
    if (!ApplyNativeWindowTransparency(*this, transparent, appearanceSettings_->findReplaceOpacityLevel)) {
        appearanceTransparencyFailed_ = true;
        UpdateAppearanceCapabilities();
    }
}

void FindReplaceDialog::ApplyAppearanceFont(bool force) {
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
    if (!force && query_->GetFont() == font && replacement_->GetFont() == font && findHistory_->GetFont() == font &&
        replaceHistory_->GetFont() == font)
        return;
    for (auto* control : {query_, replacement_}) {
#ifdef __WXGTK__
        long from, to;
        control->GetSelection(&from, &to);
        // GTK's multiline SetFont rebuilds the text buffer. Its SetSelection
        // places the caret at the first argument, so retain the active end too.
        if (control->GetInsertionPoint() == to) std::swap(from, to);
#endif
        control->SetFont(font);
#ifdef __WXGTK__
        control->SetSelection(from, to);
#endif
        control->SetMinSize(wxSize(FromDIP(320), control->GetCharHeight() + FromDIP(12)));
        control->InvalidateBestSize();
    }
    // The original combo box also applies its edit font to the history list.
    for (auto* history : {findHistory_, replaceHistory_}) {
        history->SetFont(font);
        history->InvalidateBestSize();
    }
    DialogLayout::Fit(*this, GetSizer(), DialogLayout::Resize::Horizontal, true);
}

FindReplacePosition FindReplaceDialog::AppearancePosition() const {
    return appearanceStore_ ? appearanceStore_->LoadFindReplacePosition(wxDisplay(GetParent()).GetGeometry().GetSize())
                            : localAppearancePosition_;
}

void FindReplaceDialog::SetAppearanceOffset(wxPoint offset) {
    if (appearanceStore_)
        appearanceStore_->SetFindReplaceOffset(wxDisplay(GetParent()).GetGeometry().GetSize(), offset);
    else
        localAppearancePosition_.offset = offset;
}

void FindReplaceDialog::CaptureAppearanceWidth() {
    if (!IsShown()) return;
    const int width = ConvertPixelsToDialog(wxSize(GetClientSize().x, 0)).x;
    const int minimum = ConvertPixelsToDialog(wxSize(GetMinSize().x - (GetSize().x - GetClientSize().x), 0)).x;
    const int savedWidth = width > minimum ? width : 0;
    // An intervening settings save can import a peer's width while this
    // dialog is open. Only a local resize should supersede it.
    if (savedWidth == lastWidthDialogUnits_) return;
    lastWidthDialogUnits_ = savedWidth;
    if (appearanceStore_)
        appearanceStore_->CaptureFindReplaceWidth(wxDisplay(GetParent()).GetGeometry().GetSize(), savedWidth);
    else
        localAppearancePosition_.clientWidthDialogUnits = savedWidth;
}

void FindReplaceDialog::ConstrainAppearancePosition(wxPoint position) {
    if (!HasGlobalWindowCoordinates()) return;
    // Original SetDlgPos uses the parent's nearest surviving monitor work area.
    const auto work = wxDisplay(GetParent()).GetClientArea();
    const auto size = GetSize();
    const auto x = std::clamp<int64_t>(position.x, work.x, std::max(work.x, work.GetRight() + 1 - size.x));
    const auto y = std::clamp<int64_t>(position.y, work.y, std::max(work.y, work.GetBottom() + 1 - size.y));
    Move(static_cast<int>(x), static_cast<int>(y));
}

void FindReplaceDialog::RestoreAppearancePosition() {
    const auto saved = AppearancePosition();
    lastWidthDialogUnits_ = saved.clientWidthDialogUnits;
    const auto work = wxDisplay(GetParent()).GetClientArea();
    if (saved.clientWidthDialogUnits > 0) {
        // Clamp before conversion so malformed imported widths cannot overflow
        // wx's native dialog-unit arithmetic or escape the current work area.
        const int maximumUnits = std::max(1, ConvertPixelsToDialog(wxSize(work.width, 0)).x);
        const int units = std::min(saved.clientWidthDialogUnits, maximumUnits);
        const int clientWidth = ConvertDialogToPixels(wxSize(units, 0)).x;
        const int decoration = GetSize().x - GetClientSize().x;
        SetSize(wxSize(std::max(GetMinSize().x, std::min(work.width, clientWidth + decoration)), GetSize().y));
    }
    if (!HasGlobalWindowCoordinates()) return;
    if (saved.offset.x == 0 || saved.offset.y == 0) {
        CentreOnParent();
        ConstrainAppearancePosition(GetPosition());
    } else {
        // Add in wide arithmetic before clamping hostile/outdated INI offsets.
        const auto parent = GetParent()->GetScreenPosition();
        const auto add = [](int left, int right) {
            return static_cast<int>(std::clamp<int64_t>(int64_t{left} + right, std::numeric_limits<int>::min(),
                                                        std::numeric_limits<int>::max()));
        };
        ConstrainAppearancePosition({add(parent.x, saved.offset.x), add(parent.y, saved.offset.y)});
    }
}
