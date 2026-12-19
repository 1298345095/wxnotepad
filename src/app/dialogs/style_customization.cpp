#include "app/dialogs/scheme_groups.h"
#include "app/dialogs/style_customization.h"
#include "syntax/scheme_favorites.h"
#include "app/dialogs/dialog_layout.h"
#include "app/dialogs/scheme_tree_images.h"
#include "app/localization.h"
#include "settings/settings_store.h"
#include "text/utf16_prefix.h"
#include <wx/colordlg.h>
#include <wx/fontdlg.h>
#include <wx/filedlg.h>
#include <wx/msgdlg.h>
#include <wx/settings.h>
#include <wx/stattext.h>
#include <wx/statbmp.h>
#include <wx/statbox.h>
#include <wx/dcmemory.h>
#include <wx/textctrl.h>
#include <wx/treectrl.h>
#include <wx/tokenzr.h>
#include <algorithm>
#include <utility>
#include <limits>
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#include <commdlg.h>
#elif defined(__WXGTK__)
#include <wx/fontutil.h>
#include <gtk/gtk.h>
#endif

namespace {
constexpr int ColourSwatchWidthDip = 16;
constexpr int ColourSwatchHeightDip = 10;
constexpr float InformationTitleScale = 1.2F;
class StyleData final : public wxTreeItemData {
public:
    StyleData(bool global, SyntaxLanguage language, const StyleDefinition* style = nullptr)
        : global(global), language(language), style(style) {}
    bool global;
    SyntaxLanguage language;
    const StyleDefinition* style;
};
class StyleDialog final : public wxDialog {
public:
    StyleDialog(wxWindow* parent, SyntaxLanguage current, OriginalSettings& settings, SettingsStore* store,
                const std::function<void()>& preview)
        : wxDialog(parent, wxID_ANY,
                   settings.fonts.theme == StyleTheme::Dark ? _("Customize Schemes - Dark Theme")
                                                            : _("Customize Schemes - Default Theme"),
                   wxDefaultPosition, wxDefaultSize, DialogLayout::Style(DialogLayout::Resize::Both)),
          settings_(settings), store_(store), preview_(preview), current_(current) {
        auto layout = std::make_unique<wxBoxSizer>(wxHORIZONTAL);
        tree_ = new wxTreeCtrl(this, wxID_ANY, wxDefaultPosition, ConvertDialogToPixels(wxSize(164, 224)),
                               wxTR_HIDE_ROOT | wxTR_HAS_BUTTONS | wxTR_TWIST_BUTTONS | wxTR_LINES_AT_ROOT |
                                   wxTR_SINGLE | wxTR_NO_LINES | wxTR_FULL_ROW_HIGHLIGHT);
        tree_->SetLayoutDirection(settings.windowLayoutRTL ? wxLayout_RightToLeft : wxLayout_LeftToRight);
        tree_->SetName("Scheme styles");
        AppLocalization::SetAccessibleName(*tree_, _("Scheme styles"));
        layout->Add(tree_, 0, wxEXPAND | wxALL, FromDIP(DialogLayout::MarginDip));
        auto fields = std::make_unique<wxBoxSizer>(wxVERTICAL);
        AddInformation(*fields);
        label_ = new wxStaticText(this, wxID_ANY, _("Style &settings:"));
        fields->Add(label_, 0, wxBOTTOM, FromDIP(DialogLayout::GapDip));
        edit_ = new wxTextCtrl(this, wxID_ANY, {}, wxDefaultPosition, ConvertDialogToPixels(wxSize(280, 18)),
                               wxTE_MULTILINE);
        edit_->SetName("Style settings");
        edit_->SetMaxLength(StyleProfileLimits::ExtensionCharacters);
        AppLocalization::SetAccessibleName(*edit_, _("Style settings"));
        fields->Add(edit_, 1, wxEXPAND | wxBOTTOM, FromDIP(DialogLayout::GapDip));
        fields->Add(new wxStaticText(this, wxID_ANY, _("Built-in default value:")), 0, wxBOTTOM,
                    FromDIP(DialogLayout::GapDip));
        defaults_ = new wxTextCtrl(this, wxID_ANY, {}, wxDefaultPosition, ConvertDialogToPixels(wxSize(280, 18)),
                                   wxTE_MULTILINE | wxTE_READONLY);
        defaults_->SetName("Built-in default value");
        fields->Add(defaults_, 1, wxEXPAND | wxBOTTOM, FromDIP(DialogLayout::GapDip));
        auto tools = std::make_unique<wxBoxSizer>(wxHORIZONTAL);
        const auto button = [this, tools = tools.get()](int id, const wxString& caption, const wxString& name) {
            auto* control = new wxButton(this, id, caption);
            control->SetName(name);
            tools->Add(control, 0, wxEXPAND | wxRIGHT, FromDIP(DialogLayout::GapDip));
            tools->AddStretchSpacer();
            return control;
        };
        fore_ = button(wxID_ANY, _("For&e..."), "Style foreground");
        back_ = button(wxID_ANY, _("&Back..."), "Style background");
        fore_->SetMinSize(FromDIP(wxSize(90, -1)));
        back_->SetMinSize(FromDIP(wxSize(90, -1)));
        font_ = button(wxID_ANY, _("&Font..."), "Style font");
        button(wxID_APPLY, _("&Preview"), "Preview");
        reset_ = button(wxID_RESET, _("&Reset"), "Reset style");
        auto* previous = new wxButton(this, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
        auto* next = new wxButton(this, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
        previous->SetName("Previous style");
        next->SetName("Next style");
        previous->SetBitmap(StyleNavigationIcon(false));
        next->SetBitmap(StyleNavigationIcon(true));
        previous->SetMinSize(ConvertDialogToPixels(wxSize(15, 14)));
        next->SetMinSize(ConvertDialogToPixels(wxSize(15, 14)));
        previous->SetToolTip(_("Previous style"));
        next->SetToolTip(_("Next style"));
        AppLocalization::SetAccessibleName(*previous, _("Previous style"));
        AppLocalization::SetAccessibleName(*next, _("Next style"));
        tools->Add(previous, 0, wxEXPAND | wxRIGHT, FromDIP(DialogLayout::GapDip));
        tools->AddStretchSpacer();
        tools->Add(next, 0, wxEXPAND);
        fields->Add(tools.get(), 0, wxEXPAND | wxBOTTOM, FromDIP(DialogLayout::MarginDip));
        tools.release();
        auto footer = std::make_unique<wxBoxSizer>(wxHORIZONTAL);
        auto* importStyles = new wxButton(this, wxID_OPEN, _("&Import..."));
        importStyles->SetName("Import schemes");
        auto* exportStyles = new wxButton(this, wxID_SAVEAS, _("E&xport..."));
        exportStyles->SetName("Export schemes");
        importStyles->Enable(store_ != nullptr);
        exportStyles->Enable(store_ != nullptr);
        footer->Add(importStyles, 0, wxEXPAND | wxRIGHT, FromDIP(DialogLayout::GapDip));
        footer->Add(exportStyles, 0, wxEXPAND | wxRIGHT, FromDIP(DialogLayout::GapDip));
        auto* resetAll = new wxButton(this, wxID_ANY, _("Reset All"));
        resetAll->SetName("Reset all styles");
        footer->Add(resetAll, 0, wxEXPAND | wxRIGHT, FromDIP(DialogLayout::GapDip));
        footer->AddStretchSpacer();
        // Retain wx's native button order and default/keyboard setup while
        // sharing the footer's spacing instead of nesting its outer margins.
        auto standard = std::unique_ptr<wxSizer>(CreateButtonSizer(wxOK | wxCANCEL));
        std::vector<wxWindow*> acceptance;
        for (const auto* item : standard->GetChildren())
            if (auto* control = item->GetWindow()) acceptance.push_back(control);
        standard->Clear(false);
        for (auto* control : acceptance)
            footer->Add(control, 0, wxEXPAND | wxLEFT, FromDIP(DialogLayout::GapDip));
        fields->Add(footer.get(), 0, wxEXPAND);
        footer.release();
        layout->Add(fields.get(), 1, wxEXPAND | wxTOP | wxRIGHT | wxBOTTOM, FromDIP(DialogLayout::MarginDip));
        fields.release();
        tree_->Bind(wxEVT_TREE_SEL_CHANGING, [this](wxTreeEvent&) { CommitEdit(); });
        tree_->Bind(wxEVT_TREE_SEL_CHANGED, [this](wxTreeEvent&) { ShowSelection(); });
        tree_->Bind(wxEVT_TREE_BEGIN_DRAG, &StyleDialog::BeginCopy, this);
        tree_->Bind(wxEVT_TREE_END_DRAG, &StyleDialog::EndCopy, this);
        edit_->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { UpdateColours(); });
        Bind(
            wxEVT_BUTTON,
            [this](wxCommandEvent&) {
                CommitEdit();
                previewed_ = true;
                preview_();
            },
            wxID_APPLY);
        Bind(
            wxEVT_BUTTON,
            [this](wxCommandEvent&) {
                CommitEdit();
                EndModal(wxID_OK);
            },
            wxID_OK);
        reset_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (const auto* data = Selected()) {
                if (data->style) {
                    const auto defaults = store_ ? store_->ResetStyles() : FontSettings{};
                    Value(*data) = data->global ? defaults.GlobalStyle(wxString::FromUTF8(data->style->key))
                                                : defaults.TokenStyle(data->language, *data->style);
                    ShowSelection();
                } else if (!data->global) {
                    settings_.schemeExtensions.erase(data->language);
                    ShowSelection();
                }
            }
            edit_->SetFocus();
        });
        resetAll->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            settings_.fonts = store_ ? store_->ResetStyles() : FontSettings{};
            for (const auto& scheme : SyntaxCatalog())
                settings_.fonts.Scheme(scheme.language).useCode =
                    SyntaxSettingsLanguage(scheme.language) == SyntaxLanguage::PlainText;
            settings_.schemeExtensions.clear();
            ShowSelection();
            edit_->SetFocus();
        });
        font_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ChooseFont(); });
        fore_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ChooseColour(true); });
        back_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ChooseColour(false); });
        previous->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Navigate(false); });
        next->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Navigate(true); });
        importStyles->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { SchemeFile(true); });
        exportStyles->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { SchemeFile(false); });
        AlignButtonHeights();
        Populate(current);
        DialogLayout::Fit(*this, std::move(layout), DialogLayout::Resize::Both);
        CentreOnParent();
        tree_->SetFocus();
    }

    bool Previewed() const { return previewed_; }

private:
    void AlignButtonHeights() {
        int height = ConvertDialogToPixels(wxSize(0, 14)).y;
        for (const auto* child : GetChildren())
            if (const auto* button = wxDynamicCast(child, wxButton)) height = std::max(height, button->GetBestSize().y);
        for (auto* child : GetChildren()) {
            if (auto* button = wxDynamicCast(child, wxButton))
                button->SetMinSize(wxSize(button->GetMinSize().x, height));
        }
    }
    void AddInformation(wxSizer& fields) {
        auto info = std::make_unique<wxStaticBoxSizer>(wxVERTICAL, this, _("Info"));
        info->GetStaticBox()->SetName("Style information");
        auto heading = std::make_unique<wxBoxSizer>(wxHORIZONTAL);
        auto bitmap = StyleInformationIcon().GetBitmap(FromDIP(wxSize(32, 32)));
        bitmap.SetScaleFactor(GetDPIScaleFactor());
        auto* icon = new wxStaticBitmap(this, wxID_ANY, bitmap);
        icon->SetName("Style information icon");
        heading->Add(icon, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(DialogLayout::MarginDip));
        auto* title = new wxStaticText(this, wxID_ANY, _("Customize Schemes"));
        title->SetName("Style information title");
        title->SetFont(title->GetFont().Bold().Scaled(InformationTitleScale));
        heading->Add(title, 1, wxALIGN_CENTER_VERTICAL);
        info->Add(heading.release(), 0, wxEXPAND | wxALL, FromDIP(DialogLayout::GapDip));
        auto* help = new wxTextCtrl(
            this, wxID_ANY,
            _("Filename extensions must be separated by semicolon (;)\n\n"
              "Style format:\n"
              "    font:Name; size:[+|-]nn.mm; weight:nnn; bold; italic;\n"
              "    underline; strike; overline; charset:dd; locale:Name;\n"
              "    fore:#RRGGBB; back:#RRGGBB; alpha:aa; outline:aa; eolfilled;\n\n"
              "Style properties can be copied using copy and paste or drag and drop.\n\n"
              "Preview applies the settings to the document. Cancel restores the original styles."),
            wxDefaultPosition, ConvertDialogToPixels(wxSize(272, 86)), wxTE_MULTILINE | wxTE_READONLY | wxBORDER_NONE);
        help->SetName("Style format help");
        help->SetBackgroundColour(GetBackgroundColour());
        help->DisableFocusFromKeyboard();
        info->Add(help, 0, wxEXPAND | wxALL, FromDIP(DialogLayout::GapDip));
        fields.Add(info.release(), 0, wxEXPAND | wxBOTTOM, FromDIP(DialogLayout::GapDip));
    }
    const StyleData* Selected() const {
        const auto item = tree_->GetSelection();
        return item.IsOk() ? static_cast<StyleData*>(tree_->GetItemData(item)) : nullptr;
    }
    wxString& Value(const StyleData& data) {
        const auto key = wxString::FromUTF8(data.style->key);
        if (data.global) {
            if (key == "Default Code Style") return settings_.fonts.codeStyle;
            if (key == "Default Text Style") return settings_.fonts.textStyle;
            return settings_.fonts.globalStyles.try_emplace(key, settings_.fonts.GlobalStyle(key)).first->second;
        }
        auto& scheme = settings_.fonts.Scheme(data.language);
        if (key == "Default") return scheme.defaultStyle;
        return scheme.tokenStyles.try_emplace(key, settings_.fonts.TokenStyle(data.language, *data.style))
            .first->second;
    }
    wxString EditedValue(size_t limit) const {
        // The control accepts multiple lines, but each INI value occupies one.
        auto value = edit_->GetValue();
        value.Replace("\r\n", " ");
        value.Replace("\r", " ");
        value.Replace("\n", " ");
        return Utf16::Prefix(value, limit);
    }
    void CommitEdit() {
        const auto* data = Selected();
        if (!data) return;
        if (data->style)
            Value(*data) = EditedValue(StyleProfileLimits::StyleCharacters);
        else if (!data->global) {
            const auto value = EditedValue(StyleProfileLimits::ExtensionCharacters);
            settings_.schemeExtensions[data->language] = value.empty() ? SyntaxExtensionsFor(data->language) : value;
        }
    }
    void ShowSelection() {
        const auto* data = Selected();
        const bool style = data && data->style;
        wxString label;
        if (style)
            label = _("Style &settings:");
        else if (data && !data->global)
            label = _("Associated file&name extensions:");
        label_->SetLabel(label);
        edit_->ChangeValue(style                   ? Value(*data)
                           : data && !data->global ? SyntaxExtensionsFor(data->language, settings_.schemeExtensions)
                                                   : wxString{});
        defaults_->ChangeValue(style                   ? wxString::FromUTF8(data->style->defaultValue)
                               : data && !data->global ? SyntaxExtensionsFor(data->language)
                                                       : wxString{});
        edit_->Enable(data && !data->global || style);
        reset_->Enable(data != nullptr);
        bool font = style, fore = style, back = style;
        if (style && data->global) {
            const wxString key = wxString::FromUTF8(data->style->key);
            if (key == "Extra Line Spacing")
                font = fore = back = false;
            else if (key == "Matching Brace" || key == "Matching Brace Error" || key == "IME Indicator" ||
                     key == "Mark Occurrences") {
                font = back = false;
            } else if (key == "Indentation Guide" || key == "Whitespace" || key == "Current Line" || key == "Caret" ||
                       key == "Long Line Marker" || key == "Code Folding" || key == "Folding Marker" ||
                       key == "Bookmark" || key == "Selected Text")
                font = false;
        }
        if (style && data->language == SyntaxLanguage::AnsiArt &&
            wxString::FromUTF8(data->style->key) == "Extra Line Spacing") {
            font = false;
            fore = false;
            back = false;
        }
        font_->Enable(font);
        fore_->Enable(fore);
        back_->Enable(back);
        UpdateColours();
    }
    void UpdateColours() {
        const auto* data = Selected();
        for (const bool fore : {true, false}) {
            auto* button = fore ? fore_ : back_;
            constexpr unsigned UnspecifiedColour = std::numeric_limits<unsigned>::max();
            const auto property = fore ? "fore" : "back";
            const unsigned rgb =
                data && data->style ? StyleColour(edit_->GetValue(), property, UnspecifiedColour) : UnspecifiedColour;
            if (rgb == UnspecifiedColour || !button->IsEnabled()) {
                button->SetBitmap(wxBitmapBundle{});
                continue;
            }
            wxColour colour;
            colour.SetRGB(rgb);
            wxVector<wxBitmap> bitmaps;
            for (const int scale : {1, 2}) {
                wxBitmap bitmap(ColourSwatchWidthDip * scale, ColourSwatchHeightDip * scale);
                bitmap.SetScaleFactor(scale);
                wxMemoryDC dc(bitmap);
                dc.SetBackground(wxBrush(colour));
                dc.Clear();
                dc.SetPen(wxPen(StyleSystemColour(wxSYS_COLOUR_BTNSHADOW)));
                dc.SetBrush(*wxTRANSPARENT_BRUSH);
                dc.DrawRectangle(0, 0, ColourSwatchWidthDip, ColourSwatchHeightDip);
                dc.SelectObject(wxNullBitmap);
                bitmaps.push_back(bitmap);
            }
            button->SetBitmap(wxBitmapBundle::FromBitmaps(bitmaps), wxRIGHT);
        }
    }
    void BeginCopy(wxTreeEvent& event) {
        copiedStyle_.reset();
        if (const auto* source = static_cast<StyleData*>(tree_->GetItemData(event.GetItem()));
            !source || !source->style)
            return;
        tree_->SelectItem(event.GetItem());
        copiedStyle_ = EditedValue(StyleProfileLimits::StyleCharacters);
        event.Allow();
    }
    void EndCopy(wxTreeEvent& event) {
        const auto value = std::exchange(copiedStyle_, std::nullopt);
        if (!value || !event.GetItem().IsOk()) return;
        if (const auto* destination = static_cast<StyleData*>(tree_->GetItemData(event.GetItem()));
            !destination || !destination->style)
            return;
        tree_->SelectItem(event.GetItem());
        edit_->SetValue(*value);
        CommitEdit();
    }
    void Populate(SyntaxLanguage current) {
        SchemeTreeImages images(settings_);
        const auto root = tree_->AddRoot({});
        const int globalImage = images.Scheme(SyntaxLanguage::PlainText);
        const auto globals = tree_->AppendItem(root, _("Global Styles"), globalImage, globalImage,
                                               new StyleData(true, SyntaxLanguage::PlainText));
        for (const auto& style : GlobalStyleDefinitions())
            tree_->AppendItem(globals, wxGetTranslation(style.key), globalImage, globalImage,
                              new StyleData(true, SyntaxLanguage::PlainText, &style));
        wxTreeItemId selection;
        const auto add = [this, current, &selection, &images](wxTreeItemId group, SyntaxLanguage language) {
            const int image = images.Scheme(language);
            const auto item = tree_->AppendItem(group, wxGetTranslation(SyntaxFor(language).chooserCaption), image,
                                                image, new StyleData(false, language));
            for (const auto& style : SyntaxStyleDefinitions(language))
                tree_->AppendItem(item, wxGetTranslation(style.key), image, image,
                                  new StyleData(false, language, &style));
            if (!selection.IsOk() && language == SyntaxSettingsLanguage(current)) selection = item;
            return item;
        };
        add(root, SyntaxLanguage::PlainText);
        add(root, SyntaxLanguage::SecondText);
        const auto favorites = tree_->AppendItem(root, _("Favorite Schemes"), images.Folder(), images.Folder());
        for (const auto language : FavoriteSyntaxSchemes(settings_.favoriteSchemes))
            add(favorites, language);
        for (const auto& [initial, languages] : AlphabeticalSchemeGroups()) {
            const auto group = tree_->AppendItem(root, initial, images.Folder(), images.Folder());
            for (const auto language : languages)
                add(group, language);
        }
        images.Install(*tree_);
        tree_->Expand(favorites);
        wxTreeItemIdValue cookie;
        for (auto item = tree_->GetFirstChild(root, cookie); item.IsOk(); item = tree_->GetNextChild(root, cookie))
            if (!tree_->GetItemData(item)) tree_->Expand(item);
        tree_->SelectItem(selection);
        tree_->Expand(selection);
        tree_->EnsureVisible(selection);
        // MSW can scroll the selected text scheme to the first row. Retain the
        // original leading Global Styles entry when the current scheme is here.
        if (current == SyntaxLanguage::PlainText || current == SyntaxLanguage::SecondText)
            tree_->EnsureVisible(globals);
    }
    void Navigate(bool next) {
        const auto item =
            next ? tree_->GetNextVisible(tree_->GetSelection()) : tree_->GetPrevVisible(tree_->GetSelection());
        if (item.IsOk()) {
            tree_->SelectItem(item);
            tree_->EnsureVisible(item);
        }
        edit_->SetFocus();
    }
    void ChooseFont() {
        const auto* selected = Selected();
        if (!selected || !selected->style) return;
        const auto key = wxString::FromUTF8(selected->style->key);
        const bool globalBase = selected->global && (key == "Default Code Style" || key == "Default Text Style");
        const bool useCode = globalBase
                                 ? key == "Default Code Style"
                                 : settings_.fonts.Scheme(selected->global ? current_ : selected->language).useCode;
        const auto initial = StyleFont(settings_.fonts, edit_->GetValue(), useCode, globalBase);
        wxFontData data;
        data.SetInitialFont(FontChooserInitialFont(*this, initial));
        auto foreground = DefaultStyleForeground(settings_.fonts, useCode);
        foreground.SetRGB(StyleColour(edit_->GetValue(), "fore", foreground.GetRGB()));
        data.SetColour(foreground);
        data.EnableEffects(true);
        wxFontDialog dialog(this, data);
        if (dialog.ShowModal() == wxID_OK) {
            auto chosen = dialog.GetFontData().GetChosenFont();
#ifdef __WXGTK__
            chosen.SetUnderlined(initial.GetUnderlined());
            chosen.SetStrikethrough(initial.GetStrikethrough());
#endif
            edit_->SetValue(MergeChosenFont(edit_->GetValue(), chosen));
        }
        edit_->SetFocus();
    }
    void ChooseColour(bool fore) {
        const wxString key = fore ? "fore" : "back";
        wxColourData data;
        auto initial = StyleSystemColour(fore ? wxSYS_COLOUR_WINDOWTEXT : wxSYS_COLOUR_WINDOW);
        initial.SetRGB(StyleColour(edit_->GetValue(), key, initial.GetRGB()));
        data.SetColour(initial);
        data.SetChooseFull(true);
        for (size_t index = 0; index < settings_.fonts.customColours.size(); ++index)
            data.SetCustomColour(static_cast<int>(index),
                                 wxColour(wxString::Format("#%06X", settings_.fonts.customColours[index])));
        wxColour chosen;
#ifdef __WXMSW__
        // wxMSW copies custom colors out only on OK. The original retains edits
        // on chooser Cancel, and restores them at the outer dialog boundary.
        std::array<COLORREF, DefaultCustomColours.size()> palette;
        for (size_t index = 0; index < palette.size(); ++index)
            palette[index] = data.GetCustomColour(static_cast<int>(index)).GetRGB();
        CHOOSECOLORW chooser{};
        chooser.lStructSize = sizeof(chooser);
        chooser.hwndOwner = static_cast<HWND>(GetHandle());
        chooser.rgbResult = data.GetColour().GetRGB();
        chooser.lpCustColors = palette.data();
        chooser.Flags = CC_FULLOPEN | CC_RGBINIT | CC_SOLIDCOLOR;
        const bool accepted = ::ChooseColorW(&chooser) != 0;
        chosen.SetRGB(chooser.rgbResult);
        for (size_t index = 0; index < palette.size(); ++index) {
            wxColour colour;
            colour.SetRGB(palette[index]);
            settings_.fonts.customColours[index] = (colour.Red() << 16U) | (colour.Green() << 8U) | colour.Blue();
        }
#else
        wxColourDialog dialog(this, &data);
        const bool accepted = dialog.ShowModal() == wxID_OK;
        chosen = dialog.GetColourData().GetColour();
        for (size_t index = 0; index < settings_.fonts.customColours.size(); ++index) {
            const auto colour = dialog.GetColourData().GetCustomColour(static_cast<int>(index));
            if (colour.IsOk())
                settings_.fonts.customColours[index] = (colour.Red() << 16U) | (colour.Green() << 8U) | colour.Blue();
        }
#endif
        if (accepted) {
            wxString result;
            wxStringTokenizer tokens(edit_->GetValue(), ";");
            while (tokens.HasMoreTokens()) {
                const auto token = tokens.GetNextToken().Trim().Trim(false);
                if (token.empty() || token.BeforeFirst(':') == key) continue;
                if (!result.empty()) result += "; ";
                result += token;
            }
            if (!result.empty()) result += "; ";
            edit_->SetValue(result + key + ":" + chosen.GetAsString(wxC2S_HTML_SYNTAX));
        }
        edit_->SetFocus();
    }
    void SchemeFile(bool importStyles) {
        CommitEdit();
        wxFileDialog dialog(this, importStyles ? _("Import Schemes") : _("Export Schemes"), {}, {},
                            _("INI Files (*.ini)|*.ini|All Files (*)|*"),
                            importStyles ? wxFD_OPEN | wxFD_FILE_MUST_EXIST : wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
        if (dialog.ShowModal() == wxID_OK) {
            const bool success =
                importStyles ? store_->ImportStyles(dialog.GetPath()) : store_->ExportStyles(dialog.GetPath());
            if (!success)
                wxMessageBox(wxString::Format(_("Could not access %s"), dialog.GetPath()),
                             importStyles ? _("Could not import schemes") : _("Could not export schemes"),
                             wxOK | wxICON_ERROR, this);
            if (importStyles && success) {
                ShowSelection();
                wxTreeItemIdValue cookie;
                tree_->SelectItem(tree_->GetFirstChild(tree_->GetRootItem(), cookie));
            }
        }
        edit_->SetFocus();
    }
    OriginalSettings& settings_;
    SettingsStore* store_;
    std::function<void()> preview_;
    SyntaxLanguage current_;
    bool previewed_ = false;
    std::optional<wxString> copiedStyle_;
    wxTreeCtrl* tree_;
    wxStaticText* label_;
    wxTextCtrl *edit_, *defaults_;
    wxButton *font_, *fore_, *back_, *reset_;
};
} // namespace

wxFont FontChooserInitialFont([[maybe_unused]] wxWindow& parent, const wxFont& requested) {
#ifdef __WXGTK__
    // GTK can render an alias or synthetic weight without a matching chooser
    // entry. Select Pango's actual face, retaining the requested point size.
    auto* context = gtk_widget_get_pango_context(GTK_WIDGET(parent.GetHandle()));
    if (auto* loaded = pango_context_load_font(context, requested.GetNativeFontInfo()->description)) {
        wxNativeFontInfo native;
        native.description = pango_font_describe(loaded);
        g_object_unref(loaded);
        wxFont effective(native);
        effective.SetFractionalPointSize(requested.GetFractionalPointSize());
        return effective;
    }
#endif
    return requested;
}

void CustomizeSyntaxStyles(wxWindow* parent, SyntaxLanguage current, OriginalSettings& settings, SettingsStore* store,
                           const std::function<void()>& preview) {
    const auto backup = settings.fonts;
    const auto extensions = settings.schemeExtensions;
    StyleDialog dialog(parent, current, settings, store, preview);
    if (dialog.ShowModal() == wxID_CANCEL) {
        auto restored = backup;
        for (const auto& scheme : SyntaxCatalog())
            restored.Scheme(scheme.language).useCode = settings.fonts.Scheme(scheme.language).useCode;
        settings.fonts = std::move(restored);
        settings.schemeExtensions = extensions;
    }
    const auto& previous = backup.Scheme(current);
    const auto& updated = settings.fonts.Scheme(current);
    const bool changed = backup.codeStyle != settings.fonts.codeStyle || backup.textStyle != settings.fonts.textStyle ||
                         backup.globalStyles != settings.fonts.globalStyles ||
                         previous.defaultStyle != updated.defaultStyle || previous.tokenStyles != updated.tokenStyles;
    // Style_ConfigDlg reapplies only after Preview or accepted current/global
    // style-string changes. Unbacked inheritance alone leaves old rendering.
    if (dialog.Previewed() || changed) preview();
}
