#include "app/editor_frame.h"
#include "app/command_ids.h"
#include "app/toolbar_art.h"
#include "app/dialogs/toolbar_customization_dialog.h"
#include "settings/settings_store.h"
#include "settings/environment_expansion.h"
#include "editor/editor_control.h"
#include <utility>
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <wx/menu.h>
#include <wx/imagpng.h>
#include <wx/imagbmp.h>
#include <wx/filename.h>
#include <wx/log.h>
#include <wx/ffile.h>
#include <wx/toolbar.h>
#include <wx/translation.h>
#include <wx/settings.h>
#ifdef __WXGTK__
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <gtk/gtk.h>
#endif
#ifdef __WXMSW__
#include <commctrl.h>
#endif

namespace {
// Notepad4 89b8b36 tbbMainWnd identities. Artwork index is identity minus one.
// Resolve this single catalog against actual menu commands; unavailable actions
// cannot appear in either the toolbar or its customization choices.
struct ToolbarCommand {
    int identity;
    wxMenuItem* menu;
};
constexpr int ToolbarSeparator = 0;
constexpr int LastToolbarIdentity = 27;
constexpr size_t MaximumSavedToolbarButtons = 64;
constexpr size_t ToolbarConfigBufferCharacters = 160;

class OriginalToolbar final : public wxToolBar {
public:
    OriginalToolbar(wxWindow* parent, wxWindowID id, long style, const wxString& name)
        : wxToolBar(parent, id, wxDefaultPosition, wxDefaultSize, style, name) {}
    void UpdateWindowUI(long flags = wxUPDATE_UI_NONE) override {
        wxToolBar::UpdateWindowUI(flags);
        // Original INI layouts may repeat a command. wx updates by ID and finds
        // only the first tool; synchronize the remaining native instances.
        for (size_t index = 0; index < GetToolsCount(); ++index) {
            auto* tool = GetToolByPos(static_cast<int>(index));
            if (tool->IsSeparator()) continue;
            const auto* first = FindById(tool->GetId());
            if (first == tool) continue;
            tool->Enable(first->IsEnabled());
            if (tool->CanBeToggled()) tool->Toggle(first->IsToggled());
#ifdef __WXMSW__
            TBBUTTONINFOW info{};
            info.cbSize = sizeof(info);
            info.dwMask = TBIF_BYINDEX | TBIF_STATE;
            const auto window = static_cast<HWND>(GetHandle());
            if (::SendMessageW(window, TB_GETBUTTONINFOW, index, reinterpret_cast<LPARAM>(&info)) < 0) continue;
            info.fsState &= ~(TBSTATE_ENABLED | TBSTATE_CHECKED);
            if (tool->IsEnabled()) info.fsState |= TBSTATE_ENABLED;
            if (tool->IsToggled()) info.fsState |= TBSTATE_CHECKED;
            ::SendMessageW(window, TB_SETBUTTONINFOW, index, reinterpret_cast<LPARAM>(&info));
#else
            DoEnableTool(tool, tool->IsEnabled());
            if (tool->CanBeToggled()) DoToggleTool(tool, tool->IsToggled());
#endif
        }
    }
};

// wxGTK uses the bundle's default size and wxMSW its preferred physical size.
// Both must use the same original pixel size, including at fractional DPI.
class SizedToolbarArtwork final : public wxBitmapBundleImpl {
public:
    SizedToolbarArtwork(const wxBitmapBundle& source, int pixels, double contentScale)
        : source_(source), physical_(pixels, pixels) {
        const int logicalPixels = static_cast<int>(std::lround(pixels / contentScale));
        logical_ = wxSize(logicalPixels, logicalPixels);
    }
    wxSize GetDefaultSize() const override { return logical_; }
    wxSize GetPreferredBitmapSizeAtScale(double) const override { return physical_; }
    wxBitmap GetBitmap(const wxSize& size) override { return source_.GetBitmap(size); }

private:
    wxBitmapBundle source_;
    wxSize logical_;
    wxSize physical_;
};

int ToolbarPixels(int dpi, int scale) {
    // Notepad4 CreateBars, Helpers.h::GetBitmapResourceIdForDPI and
    // Helpers.cpp::ResizeImageForDPI, pinned 89b8b36.
    constexpr int BasePixels = 16;
    const auto effectiveDpi =
        static_cast<int64_t>(dpi) + std::max<int64_t>(0, static_cast<int64_t>(scale) - DisplayUnits::DefaultDpi);
    if (scale == 0) {
        const auto resource = std::clamp(
            (effectiveDpi + DisplayUnits::DefaultDpi / 4 - 1) / (DisplayUnits::DefaultDpi / 2), int64_t{2}, int64_t{6});
        return static_cast<int>(resource * BasePixels / 2);
    }
    // Keep imported scales intact for the menu and INI. Limit each scaled
    // RGBA bitmap to 256 KiB before either native backend allocates it.
    constexpr int MaximumScaledPixels = 256;
    const auto scaledPixels = [](int64_t density) {
        const auto pixels = density * BasePixels / DisplayUnits::DefaultDpi;
        return static_cast<int>(pixels + (pixels & 1));
    };
    const int requested = scaledPixels(effectiveDpi);
    if (requested > 0 && requested <= MaximumScaledPixels) return requested;
    const int display = scaledPixels(dpi);
    return display > 0 && display <= MaximumScaledPixels ? display : BasePixels;
}

wxBitmapBundle DisabledArtwork(const wxBitmapBundle& normal, const wxColour& background) {
    // Notepad4 CreateBars/BitmapAlphaBlend, 89b8b36, for light chrome. Its dark
    // strokes disappear on dark chrome. Map source luminance between native
    // disabled text and background to retain interior detail as well as alpha.
    constexpr unsigned OriginalDisabledOpacity = 0x60;
    constexpr unsigned ChannelMaximum = 255;
    const bool dark = wxSystemSettings::GetAppearance().IsDark();
    const auto disabled = wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT);
    const std::array<unsigned, 3> foreground{disabled.Red(), disabled.Green(), disabled.Blue()};
    const std::array<unsigned, 3> backdrop{background.Red(), background.Green(), background.Blue()};
    wxVector<wxBitmap> images;
    for (const int size : {16, 24, 32, 40, 48}) {
        auto image = normal.GetBitmap(wxSize(size, size)).ConvertToImage();
        if (dark) image = image.ConvertToGreyscale();
        auto* data = image.GetData();
        for (int byte = 0; byte < image.GetWidth() * image.GetHeight() * 3; ++byte)
            data[byte] = static_cast<unsigned char>(
                dark ? (foreground[byte % 3] * (ChannelMaximum - data[byte]) + backdrop[byte % 3] * data[byte]) /
                           ChannelMaximum
                     : (data[byte] * OriginalDisabledOpacity +
                        backdrop[byte % 3] * (ChannelMaximum - OriginalDisabledOpacity)) /
                           ChannelMaximum);
        images.emplace_back(image);
    }
    return wxBitmapBundle::FromBitmaps(images);
}

void RestoreOriginalBitmapAlpha(wxImage& image, const wxString& path) {
    // wx's BMP handler intentionally ignores BI_RGB alpha. The original native
    // image list uses those bytes when any alpha is nonzero (Toolbar*.bmp too).
    if (image.HasAlpha()) return;
    constexpr size_t BitmapHeaderBytes = 54;
    constexpr unsigned BitmapInfoHeaderBytes = 40;
    constexpr size_t PixelOffsetField = 10;
    constexpr size_t DibHeaderSizeField = 14;
    constexpr size_t HeightField = 22;
    constexpr size_t BitsPerPixelField = 28;
    constexpr size_t CompressionField = 30;
    constexpr unsigned RgbCompression = 0;
    constexpr unsigned AlphaBitmapDepth = 32;
    std::array<unsigned char, BitmapHeaderBytes> header{};
    wxFFile file(path, "rb");
    if (!file.IsOpened() || file.Read(header.data(), header.size()) != header.size()) return;
    const auto field = [&header](size_t offset, size_t count) {
        uint32_t value = 0;
        for (size_t byte = 0; byte < count; ++byte)
            value |= uint32_t{header[offset + byte]} << (8 * byte);
        return value;
    };
    if (field(DibHeaderSizeField, 4) < BitmapInfoHeaderBytes || field(BitsPerPixelField, 2) != AlphaBitmapDepth ||
        field(CompressionField, 4) != RgbCompression)
        return;
    if (!file.Seek(field(PixelOffsetField, 4))) return;
    const bool bottomUp = static_cast<int32_t>(field(HeightField, 4)) > 0;
    std::vector<unsigned char> row(static_cast<size_t>(image.GetWidth()) * 4);
    image.InitAlpha();
    bool hasAlpha = false;
    for (int line = 0; line < image.GetHeight(); ++line) {
        if (file.Read(row.data(), row.size()) != row.size()) {
            image.ClearAlpha();
            return;
        }
        const int y = bottomUp ? image.GetHeight() - line - 1 : line;
        for (int x = 0; x < image.GetWidth(); ++x) {
            const auto alpha = row[static_cast<size_t>(x) * 4 + 3];
            image.SetAlpha(x, y, alpha);
            hasAlpha = hasAlpha || alpha != 0;
        }
    }
    if (!hasAlpha) image.ClearAlpha();
}

wxImage ExternalToolbarImage(const wxString& configured, const wxFileName& iniFile) {
    if (configured.empty()) return {};
    auto filename = ExpandWindowsEnvironment(configured);
#ifndef __WXMSW__
    // Original INI paths use Windows separators; adapt them on GTK.
    filename.Replace("\\", "/");
#endif
    wxFileName path(filename);
    if (path.IsRelative()) {
#ifdef __WXMSW__
        if (!path.MakeAbsolute(iniFile.GetPath())) return {};
#else
        // Let the filesystem resolve ".." after directory links and reject
        // missing components, including when reopening the BMP for alpha.
        if (!path.Normalize(wxPATH_NORM_TILDE | wxPATH_NORM_ABSOLUTE, iniFile.GetPath())) return {};
#endif
    }
    const wxLogNull noGuiLog;
    wxImage image;
    if (!image.LoadFile(path.GetFullPath(), wxBITMAP_TYPE_BMP)) return {};
    RestoreOriginalBitmapAlpha(image, path.GetFullPath());
    // A nonzero 32-bit alpha channel overrides ImageList_AddMasked masking.
    // The BMP handler discards all-zero alpha, matching native RGB fallback.
    if (image.HasAlpha()) return image;
    // CLR_DEFAULT uses the upper-left pixel for RGB and palette BMP strips.
    const auto red = image.GetRed(0, 0), green = image.GetGreen(0, 0), blue = image.GetBlue(0, 0);
    image.InitAlpha();
    for (int y = 0; y < image.GetHeight(); ++y)
        for (int x = 0; x < image.GetWidth(); ++x)
            if (image.GetRed(x, y) == red && image.GetGreen(x, y) == green && image.GetBlue(x, y) == blue)
                image.SetAlpha(x, y, 0);
    return image;
}

std::vector<ToolbarCommand> ToolbarCommands(wxMenuBar* menuBar) {
    using enum AppCommand;
    static constexpr auto specifications =
        std::to_array<std::pair<int, int>>({{1, wxID_NEW},
                                            {2, wxID_OPEN},
                                            {4, wxID_SAVE},
                                            {5, wxID_UNDO},
                                            {6, wxID_REDO},
                                            {7, wxID_CUT},
                                            {8, wxID_COPY},
                                            {9, wxID_PASTE},
                                            {10, wxID_FIND},
                                            {11, wxID_REPLACE},
                                            {12, std::to_underlying(WordWrap)},
                                            {13, std::to_underlying(ZoomIn)},
                                            {14, std::to_underlying(ZoomOut)},
                                            {15, std::to_underlying(SyntaxScheme)},
                                            {16, std::to_underlying(CustomizeSchemes)},
                                            {17, wxID_EXIT},
                                            {18, wxID_SAVEAS},
                                            {19, std::to_underlying(SaveCopy)},
                                            {20, wxID_DELETE},
                                            {21, wxID_PRINT},
                                            {24, std::to_underlying(FoldDefaultLevels)},
                                            {25, std::to_underlying(ExecuteDocument)},
                                            {26, std::to_underlying(AlwaysOnTop)},
                                            {27, std::to_underlying(NewWindow)}});
    std::vector<ToolbarCommand> commands;
    for (const auto& [identity, id] : specifications)
        if (auto* menu = menuBar->FindItem(id)) commands.push_back({identity, menu});
    return commands;
}

const ToolbarCommand* ToolbarCommandFor(const std::vector<ToolbarCommand>& commands, int identity) {
    const auto found = std::ranges::find(commands, identity, &ToolbarCommand::identity);
    return found == commands.end() ? nullptr : &*found;
}

std::vector<int> ParseToolbarButtons(const wxString& value, const std::vector<ToolbarCommand>& commands) {
    // Helpers.cpp::Toolbar_SetButtons: bounded INI buffer, wcstol prefix parse,
    // clamp to the original table, stop at the first malformed token.
    const auto text = value.Left(ToolbarConfigBufferCharacters - 1).ToStdWstring();
    const wchar_t* cursor = text.c_str();
    std::vector<int> result;
    while (*cursor) {
        wchar_t* end = nullptr;
        const long number = std::wcstol(cursor, &end, 10);
        if (end == cursor) break;
        const int identity = static_cast<int>(std::clamp(number, 0L, static_cast<long>(LastToolbarIdentity)));
        if (identity == ToolbarSeparator || ToolbarCommandFor(commands, identity)) result.push_back(identity);
        cursor = end;
    }
    return result;
}

std::vector<int> DefaultToolbarLayout(const std::vector<ToolbarCommand>& commands) {
    const auto original = ParseToolbarButtons(OriginalSettings::DefaultToolbarButtons, commands);
    std::vector<int> result;
    for (const int identity : original)
        if (identity != ToolbarSeparator || (!result.empty() && result.back() != ToolbarSeparator))
            result.push_back(identity);
    if (!result.empty() && result.back() == ToolbarSeparator) result.pop_back();
    return result;
}

wxString EncodeToolbarButtons(const std::vector<int>& buttons) {
    wxString result;
    for (size_t index = 0; index < std::min(buttons.size(), MaximumSavedToolbarButtons); ++index) {
        // Toolbar_GetButtons counts the trailing space before testing room for
        // the next original two-digit identity and its terminator.
        const size_t originalLength = result.length() + (result.empty() ? 0 : 1);
        if (originalLength >= ToolbarConfigBufferCharacters - 3) break;
        if (!result.empty()) result += ' ';
        result += wxString::Format("%d", buttons[index]);
    }
    return result;
}
} // namespace

void EditorFrame::AppendToolbarCommands(wxMenu* appearance) {
    const int customize = wxWindow::NewControlId();
    appearance->Append(customize, _("Customi&ze Toolbar..."));
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { CustomizeToolbar(); }, customize);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& event) { event.Enable(Preferences().showToolbar); }, customize);
    const int automatic = wxWindow::NewControlId();
    appearance->AppendCheckItem(automatic, _("&Auto Scale Toolbar"));
    Bind(
        wxEVT_MENU,
        [this](wxCommandEvent&) {
            auto& scale = Preferences().autoScaleToolbar;
            scale = scale ? 0 : DisplayUnits::DefaultDpi;
            RebuildToolbar();
        },
        automatic);
    Bind(
        wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& event) { event.Check(Preferences().autoScaleToolbar != 0); },
        automatic);
    const int large = wxWindow::NewControlId();
    appearance->AppendCheckItem(large, _("Use Lar&ge Toolbar"));
    Bind(
        wxEVT_MENU,
        [this](wxCommandEvent&) {
            auto& scale = Preferences().autoScaleToolbar;
            scale = scale >= DisplayUnits::DefaultDpi && scale < DisplayUnits::DefaultDpi * 2
                        ? scale + DisplayUnits::DefaultDpi / 2
                        : DisplayUnits::DefaultDpi;
            RebuildToolbar();
        },
        large);
    Bind(
        wxEVT_UPDATE_UI,
        [this](wxUpdateUIEvent& event) { event.Check(Preferences().autoScaleToolbar > DisplayUnits::DefaultDpi); },
        large);
}

void EditorFrame::CreateDefaultToolbar() {
    if (!wxImage::FindHandler(wxBITMAP_TYPE_PNG)) wxImage::AddHandler(new wxPNGHandler);
    if (!wxImage::FindHandler(wxBITMAP_TYPE_BMP)) wxImage::AddHandler(new wxBMPHandler);
    auto* toolbar = CreateToolBar(wxTB_HORIZONTAL | wxTB_FLAT | wxTB_NODIVIDER);
    toolbar->SetName("Main toolbar");
    const auto commands = ToolbarCommands(GetMenuBar());
    const auto& configured = Preferences().toolbarButtons;
    toolbarButtons_ = ParseToolbarButtons(configured, commands);
    if (toolbarButtons_.empty() || configured == OriginalSettings::DefaultToolbarButtons)
        toolbarButtons_ = DefaultToolbarLayout(commands);
    RebuildToolbar();
#ifdef __WXGTK__
    // A synchronous clipboard query yields inside GTK frame-clock dispatch:
    // a pending Wayland configure can then be committed before GTK allocates
    // its new geometry. Idle toolbar updates consume the asynchronous offer.
    // Async replies wake wx idle. Cache external offers so a reply cannot
    // perpetually schedule another toolbar query.
    struct ClipboardAvailability {
        bool hasText = false;
        bool queryNeeded = true;
        bool queryPending = false;
    };
    auto availability = std::make_shared<ClipboardAvailability>();
    auto* clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    const auto ownerChanged =
        g_signal_connect(clipboard, "owner-change", G_CALLBACK(+[](GtkClipboard*, GdkEventOwnerChange*, gpointer data) {
                             static_cast<ClipboardAvailability*>(data)->queryNeeded = true;
                         }),
                         availability.get());
    toolbar->Bind(wxEVT_DESTROY, [toolbar, clipboard, ownerChanged, availability](wxWindowDestroyEvent& event) {
        if (event.GetEventObject() == toolbar) g_signal_handler_disconnect(clipboard, ownerChanged);
        event.Skip();
    });
    toolbar->Bind(wxEVT_CLIPBOARD_CHANGED, [availability](wxClipboardEvent& event) {
        availability->queryPending = false;
        availability->hasText = event.SupportsFormat(wxDF_UNICODETEXT) || event.SupportsFormat(wxDF_TEXT);
    });
    toolbar->Bind(
        wxEVT_UPDATE_UI,
        [this, toolbar, availability](wxUpdateUIEvent& event) {
            if (const auto* local = wxTheClipboard->GTKGetDataObject(GDK_SELECTION_CLIPBOARD)) {
                // wxGTK owns this object until selection_clear. Its formats can
                // change without a GtkClipboard owner-change on Wayland.
                availability->hasText = local->IsSupported(wxDF_UNICODETEXT) || local->IsSupported(wxDF_TEXT);
                // Refresh the external offer after this local object is cleared.
                availability->queryNeeded = true;
            } else if (availability->queryNeeded && !availability->queryPending && !wxTheClipboard->IsOpened()) {
                wxTheClipboard->UsePrimarySelection(false);
                // An ownership notification during the request must stay dirty.
                availability->queryNeeded = false;
                if (wxTheClipboard->IsSupportedAsync(toolbar)) {
                    availability->queryPending = true;
                } else {
                    availability->queryNeeded = true;
                }
            }
            event.Enable(editor_->CanPasteText(availability->hasText));
        },
        wxID_PASTE);
#endif
    toolbar->Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& event) {
        CallAfter([this] { RebuildToolbar(); });
        event.Skip();
    });
    // The shared IDs let wx's native toolbar route activation and UpdateUI to
    // the same command handlers as the menu. Return keyboard input to the editor.
    Bind(wxEVT_TOOL, [this, toolbar](wxCommandEvent& event) {
        // wxEVT_TOOL and wxEVT_MENU share an event type. Menu commands from a
        // modeless Find dialog must retain their existing focus/seeding rules.
        if (event.GetEventObject() == toolbar) editor_->SetFocus();
        event.Skip();
    });
}

wxToolBar* EditorFrame::OnCreateToolBar(long style, wxWindowID id, const wxString& name) {
    return new OriginalToolbar(this, id, style, name);
}

void EditorFrame::RebuildToolbar() {
    auto* toolbar = GetToolBar();
    toolbar->ClearTools();
    const auto commands = ToolbarCommands(GetMenuBar());
    const auto& preferences = Preferences();
    auto external =
        ExternalToolbarImage(preferences.toolbarImage, wxFileName(settings_ ? settings_->Path() : wxString{}));
    // A strip must supply every cell used by this layout. Shorter custom strips
    // and harmless trailing pixels remain usable; missing cells use built-ins.
    int requiredCells = 0;
    for (const int identity : toolbarButtons_)
        if (ToolbarCommandFor(commands, identity)) requiredCells = std::max(requiredCells, identity);
    if (external.IsOk() && external.GetWidth() / external.GetHeight() < requiredCells) external = {};
    const int pixels = external.IsOk() && preferences.autoScaleToolbar == 0
                           ? external.GetHeight()
                           : ToolbarPixels(GetDPI().x, preferences.autoScaleToolbar);
    const double contentScale = toolbar->GetContentScaleFactor();
    for (const int identity : toolbarButtons_) {
        if (identity == ToolbarSeparator) {
            toolbar->AddSeparator();
        } else if (const auto* entry = ToolbarCommandFor(commands, identity)) {
            auto* menu = entry->menu;
            const auto source = external.IsOk()
                                    ? wxBitmapBundle::FromBitmap(
                                          wxBitmap(external
                                                       .GetSubImage(wxRect((identity - 1) * external.GetHeight(), 0,
                                                                           external.GetHeight(), external.GetHeight()))
                                                       .Rescale(pixels, pixels, wxIMAGE_QUALITY_NEAREST)))
                                    : ToolbarArt::Icon(identity - 1);
            const auto disabled = external.IsOk()
                                      ? wxBitmapBundle{}
                                      : DisabledArtwork(source, wxSystemSettings::GetColour(wxSYS_COLOUR_3DFACE));
            // FromImpl adopts each implementation into wx's reference-counted
            // bundle. AddTool copies these bundles into the owned native tool.
            const auto normalBundle = wxBitmapBundle::FromImpl(new SizedToolbarArtwork(source, pixels, contentScale));
            const auto disabledBundle =
                disabled.IsOk() ? wxBitmapBundle::FromImpl(new SizedToolbarArtwork(disabled, pixels, contentScale))
                                : wxBitmapBundle{};
            toolbar->AddTool(menu->GetId(), menu->GetItemLabelText(), normalBundle, disabledBundle,
                             menu->IsCheckable() ? wxITEM_CHECK : wxITEM_NORMAL,
                             wxStripMenuCodes(menu->GetItemLabel(), wxStrip_Mnemonics), menu->GetHelp());
            toolbar->EnableTool(menu->GetId(), menu->IsEnabled());
            if (menu->IsCheckable()) toolbar->ToggleTool(menu->GetId(), menu->IsChecked());
        }
    }
    Preferences().toolbarButtons = EncodeToolbarButtons(toolbarButtons_);
    toolbar->Realize();
    if (GetStatusBar()) ApplyBarVisibility();
    toolbar->UpdateWindowUI();
}

void EditorFrame::CustomizeToolbar() {
    if (!Preferences().showToolbar) return;
    const auto commands = ToolbarCommands(GetMenuBar());
    std::vector<ToolbarButtonChoice> choices{{ToolbarSeparator, _("Separator")}};
    for (const auto& command : commands)
        choices.push_back({command.identity, command.menu->GetItemLabelText()});
    const auto defaults = DefaultToolbarLayout(commands);
    ShowToolbarCustomizationDialog(this, choices, toolbarButtons_, defaults, [this] { RebuildToolbar(); });
    editor_->SetFocus();
}
