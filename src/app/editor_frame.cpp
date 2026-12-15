#ifdef __WXMSW__
#include "app/windows_system_integration.h"
#endif
#include "app/editor_frame.h"
#include "app/dialogs/message_layout.h"
#include "app/dialogs/selection_warning.h"
#include "app/paste_board.h"
#include <wx/app.h>
#include <wx/settings.h>
#include "app/new_window.h"
#ifdef __WXMSW__
#include "app/explorer_selections.h"
#endif
#include "app/app_icon.h"
#include <utility>
#include "syntax/syntax_scheme.h"
#include "editor/editor_control.h"
#include "app/dialogs/document_dialogs.h"
#include "app/dialogs/scheme_chooser.h"
#include "app/dialogs/csv_options_dialog.h"
#include "app/dialogs/style_customization.h"
#include "app/dialogs/find_replace_dialog.h"
#include "app/dialogs/feedback_dialog.h"
#include "app/dialogs/recent_files_dialog.h"
#include "settings/settings_store.h"
#include "settings/search_settings.h"
#include "settings/recent_files.h"
#include "settings/environment_expansion.h"
#include <wx/stdpaths.h>
#include "diagnostics/trace.h"
#include <wx/menu.h>
#include <wx/toolbar.h>
#include "app/status_fields.h"
#include <wx/fontdlg.h>
#ifdef __WXGTK__
#include <wx/display.h>
#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#include <X11/Xatom.h>
#undef None
#undef Status
#endif
#include <wx/msgdlg.h>
#include <wx/statusbr.h>
#include <wx/filename.h>
#include <wx/translation.h>
#include <array>
#include <algorithm>
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

namespace {
SyntaxDetectionOptions DetectionOptions(const OriginalSettings& settings) {
    return {.autoSelect = settings.autoSelect,
            .noCgiGuess = settings.noCgiGuess,
            .noHtmlGuess = settings.noHtmlGuess,
            .defaultLanguage = SyntaxFromOriginalSchemeId(settings.defaultScheme).value_or(SyntaxLanguage::PlainText),
            .extensions = settings.schemeExtensions,
            .favoriteSchemes = settings.favoriteSchemes,
            .noAutoDetection = settings.noAutoDetection};
}

wxString DocumentEncodingLabel(const DocumentSession& document) {
    const auto encoding = document.Encoding();
    const auto& info = FindFileEncodingInfo(encoding);
    const wxString name = info.displayName;
    if (document.IsDefaultEncoding()) {
        switch (encoding) {
            using enum FileEncoding;
        case Gbk:
        case Gb18030:
        case Big5:
        case Windows932:
        case Windows949:
        case EucKr:
        case Johab:
            return wxString::Format("ANSI (CP%u)", info.codePage);
        default:
            return "ANSI (" + name + ")";
        }
    }
    if (document.IsOemEncoding()) return "OEM (" + name + ")";
    return name;
}
} // namespace

#ifdef __WXMSW__
struct EditorFrame::FullScreenPlacement {
    WINDOWPLACEMENT position{sizeof(WINDOWPLACEMENT)};
    HMONITOR monitor = nullptr;
    LONG style = 0;
};
#endif

EditorFrame::EditorFrame(SettingsStore* settings, std::optional<bool> alwaysOnTopOverride, bool startInTray,
                         InitialWindowPlacement placement)
    : systemDefaultPosition_(placement == InitialWindowPlacement::SystemDefault), settings_(settings),
      memoryPreferences_(settings ? nullptr : std::make_unique<OriginalSettings>()),
      preferences_(settings ? settings->values : *memoryPreferences_), editor_(CreateInitialEditor()),
      alwaysOnTopOverride_(alwaysOnTopOverride), indentation_(Preferences().indentation), wordWrap_(*editor_),
      document_(*editor_, Preferences().encoding, DetectionOptions(Preferences()), Preferences().autoSave),
      fileWatchingOptions_(Preferences().fileWatching),
      fileChangeMonitor_(*this, [this] { return HandleFileChange(); }), search_(*editor_, [this] {
          if (findDialog_) findDialog_->ClearSearchResults();
      }) {
#ifdef __WXGTK__
    creatingNativeFrame_ = false;
    InitializeInitialWindowPosition();
#endif
    // Establish the single editor child before preferences calculate wrapped geometry.
    Layout();
    const auto& preferences = Preferences();
    messageLayout_ = std::make_unique<MessageLayout>(*this, preferences.windowLayoutRTL);
#ifdef __WXMSW__
    editor_->Send(Scintilla::Message::SetTechnology, preferences.renderingTechnology);
    editor_->SetEditLayoutRTL(preferences.editLayoutRTL);
    editor_->Send(Scintilla::Message::SetFontQuality, preferences.fontQuality);
    editor_->Send(Scintilla::Message::SetIMEInteraction,
                  std::to_underlying(preferences.useInlineIME ? Scintilla::IMEInteraction::Inline
                                                              : Scintilla::IMEInteraction::Windowed));
#endif
    editor_->Send(Scintilla::Message::SetBidirectional, std::to_underlying(preferences.bidirectional));
    BindInitialWindowEvents(startInTray);
    InitializeColorMode(preferences);
    RestoreEditorPreferences(preferences);
    document_.New();
    indentation_.Apply(*editor_, document_.Language());
    CreateMenus();
    ApplyAlwaysOnTop();
    CreateDefaultToolbar();
    SetIcons(ApplicationIcons());
    CreatePositionStatus();
    ApplyBarVisibility();
    search_.SetWrapConfirmation([this](SearchDirection direction) { return SearchMessage(direction); });
    BindDocumentEvents();
    if (placement == InitialWindowPlacement::Saved)
        RestoreWindowPosition();
    else
        // Original LoadSettings ignores the saved rectangle for every advanced placement.
        CaptureNormalWindowPosition();
    UpdateDocumentState();
    editor_->SetFocus();
}

EditorControl* EditorFrame::CreateInitialEditor() {
    // Two-phase creation lets the system-default override participate in the
    // native CreateWindow call, before a native window or its editor exists.
    Create(nullptr, wxID_ANY, wxString::Format(_("%s - wxnotepad"), _("Untitled")), wxDefaultPosition,
           wxSize(900, 600));
    return new EditorControl(this, Preferences().selectOption);
}

#ifdef __WXMSW__
void EditorFrame::MSWGetCreateWindowCoords(const wxPoint& position, const wxSize& size, int& x, int& y, int& width,
                                           int& height) const {
    wxFrame::MSWGetCreateWindowCoords(position, size, x, y, width, height);
    // wxTopLevelWindow deliberately substitutes its own size for wxDefaultSize.
    // Original /p0 and /po pass CW_USEDEFAULT for all four creation coordinates.
    if (systemDefaultPosition_) x = y = width = height = CW_USEDEFAULT;
}
#endif

void EditorFrame::BindInitialWindowEvents(bool startInTray) {
    tray_.BindEvents(startInTray);
    BindInitialShowEvent(startInTray);
    Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
#ifdef __WXGTK__
        if (initialWindowRectangle_ && initialWindowRectangle_->requested) ApplyInitialWindowRectangle(false);
#endif
        CaptureNormalWindowPosition();
        ApplyPendingWindowPosition();
        event.Skip();
    });
    Bind(wxEVT_MOVE, [this](wxMoveEvent& event) {
        CaptureNormalWindowPosition();
        event.Skip();
    });
}

void EditorFrame::BindInitialShowEvent(bool startInTray) {
    // Pinned InitInstance skips startup fullscreen for /i without changing its saved policy.
    Bind(wxEVT_SHOW, [this, firstShow = !startInTray](wxShowEvent& event) mutable {
        if (event.IsShown()) {
            if (Preferences().transparentMode != TransparentMode::Off) ApplyWindowTransparency(IsActive());
#ifdef __WXMSW__
            // Recalculate native bar metrics on the shown window before laying out
            // the editor; Layout alone retains the pre-show non-client geometry.
            CallAfter([this] { ApplyBarVisibility(); });
#endif
            const auto fullScreenMode = Preferences().fullScreenMode;
            if (std::exchange(firstShow, false) && (fullScreenMode & FullScreenMode_OnStartup))
                CallAfter([this] { SetFullScreen(true); });
        }
        event.Skip();
    });
}

void EditorFrame::InitializeColorMode(const OriginalSettings& preferences) {
    appliedNativeColorMode_ = SystemHighContrast() ? ColorMode::System : preferences.colorMode;
    const bool appearanceApplied =
        wxTheApp->SetAppearance(NativeAppearance(appliedNativeColorMode_)) == wxApp::AppearanceResult::Ok;
    const bool nativeDark = wxSystemSettings::GetAppearance().IsDark();
    colorModeUnavailable_ =
        !appearanceApplied && !SystemHighContrast() &&
        (preferences.colorMode == ColorMode::System || (preferences.colorMode == ColorMode::Dark) != nativeDark);
    if (colorModeUnavailable_) {
        // Keep the saved preference, but render the actual native-compatible
        // profile when the desktop cannot apply it. Report only after showing.
        appliedNativeColorMode_ = nativeDark ? ColorMode::Dark : ColorMode::Light;
        Bind(wxEVT_SHOW, [this, pending = true](wxShowEvent& event) mutable {
            if (event.IsShown() && std::exchange(pending, false))
                CallAfter([this] {
                    if (colorModeUnavailable_) ReportColorModeFailure();
                });
            event.Skip();
        });
    }
    RefreshColorMode();
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& event) {
        if (!colorModeRefreshPending_) {
            colorModeRefreshPending_ = true;
            CallAfter([this] {
                colorModeRefreshPending_ = false;
                RefreshColorMode();
            });
        }
        event.Skip();
    });
}

void EditorFrame::RestoreEditorPreferences(const OriginalSettings& preferences) {
    editor_->SetFontSettings(preferences.fonts);
    editor_->SetAutoInsertMask(preferences.autoInsertMask);
    editor_->SetCompletionSettings(preferences.completion);
    editor_->SetColorCallTipMode(preferences.showCallTip);
    editor_->SetAutoShrinkScrollWidth(preferences.autoShrinkScrollWidth);
    editor_->Send(Scintilla::Message::SetEndAtLastLine, preferences.endAtLastLine);
    editor_->Occurrences().SetOptions(preferences.markOccurrences);
    editor_->SetCodeFoldingVisible(preferences.showCodeFolding);
    editor_->SetCurrentBlockHighlighted(preferences.highlightCurrentBlock);
    ApplyIndentationGuides(*editor_, document_.Language(), preferences.showIndentGuides,
                           preferences.simpleIndentGuides);
    editor_->Send(Scintilla::Message::SetEdgeColumn, preferences.longLinesLimit);
    if (preferences.markLongLines) {
        editor_->Send(Scintilla::Message::SetEdgeMode, preferences.longLineMode);
        ApplyLongLineColour(*editor_);
    }
    indentation_.Apply(*editor_, document_.Language());
    if (settings_) {
        document_.SetSaveCleanup({settings_->values.fixLineEndings, settings_->values.fixTrailingBlanks});
        defaultEolMode_ = settings_->values.defaultEOLMode;
        RestoreSearchSettings(search_, settings_->values);
        editor_->SetLineSelectionMode(static_cast<LineSelectionMode>(settings_->values.lineSelection));
        const auto mode = settings_->values.defaultEOLMode == 0   ? Scintilla::EndOfLine::CrLf
                          : settings_->values.defaultEOLMode == 1 ? Scintilla::EndOfLine::Lf
                                                                  : Scintilla::EndOfLine::Cr;
        document_.SetDefaultEolMode(mode);
        editor_->Send(Scintilla::Message::SetEOLMode, static_cast<uintptr_t>(std::to_underlying(mode)));
        warnLineEndings_ = settings_->values.warnLineEndings;
        editor_->Send(Scintilla::Message::SetZoom, settings_->values.zoomLevel);
        editor_->SetCaretAppearance(settings_->values.caret);
        editor_->SetCurrentLineHighlightMode(
            static_cast<LineHighlightMode>(settings_->values.highlightCurrentLine % 10));
        editor_->Send(Scintilla::Message::SetCaretLineHighlightSubLine, settings_->values.highlightCurrentLine >= 10);
        editor_->SetLineNumbersVisible(settings_->values.showLineNumbers);
        editor_->SetBookmarkMarginVisible(settings_->values.showBookmarkMargin);
        editor_->SetChangeHistoryOptions(settings_->values.changeHistoryMarker);
        editor_->SetVisualBraceMatching(settings_->values.matchBraces);
        editor_->Send(Scintilla::Message::SetViewEOL, settings_->values.viewEOLs);
        wordWrap_.Restore(settings_->values);
        editor_->Send(Scintilla::Message::SetViewWS,
                      static_cast<uintptr_t>(std::to_underlying(settings_->values.viewWhiteSpace
                                                                    ? Scintilla::WhiteSpace::VisibleAlways
                                                                    : Scintilla::WhiteSpace::Invisible)));
    }
}

void EditorFrame::BindDocumentEvents() {
    Bind(wxEVT_ACTIVATE, [this](wxActivateEvent& event) {
        if (Preferences().transparentMode == TransparentMode::Inactive) ApplyWindowTransparency(event.GetActive());
        event.Skip();
    });
    Bind(wxEVT_DPI_CHANGED, [this](wxDPIChangedEvent& event) {
        UpdatePositionStatus();
        CallAfter([this] { RebuildToolbar(); });
#ifdef __WXMSW__
        if (FullScreenActive()) CallAfter([this] { RefreshFullScreen(); });
#endif
        event.Skip();
    });
#ifdef __WXMSW__
    Bind(wxEVT_MOVE, [this](wxMoveEvent& event) {
        const auto window = static_cast<HWND>(GetHandle());
        if (fullScreenPlacement_ &&
            fullScreenPlacement_->monitor != ::MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST))
            CallAfter([this] { RefreshFullScreen(); });
        event.Skip();
    });
#endif
    Bind(wxEVT_EDITOR_STATE_CHANGED, [this](wxCommandEvent& event) {
        const auto change = static_cast<EditorStateChange>(event.GetInt());
        // A save-point notification can arrive before a hidden editor paints its first text update.
        if (change == EditorStateChange::Text || change == EditorStateChange::SavePoint) document_.DocumentChanged();
        if (change == EditorStateChange::SavePoint) {
            UpdateDocumentTitle();
            return;
        }
        if (change == EditorStateChange::Font) {
            if (findDialog_) findDialog_->UpdateEditorFont(Preferences().fonts.Scheme(document_.Language()).useCode);
            return;
        }
        if (findDialog_ && (change == EditorStateChange::Text || change == EditorStateChange::Matches))
            findDialog_->UpdateSearchResults();
        UpdatePositionStatus(change);
    });
    editor_->Bind(wxEVT_DROP_FILES, &EditorFrame::OnDropFiles, this);
    Bind(wxEVT_DROP_FILES, &EditorFrame::OnDropFiles, this);
    DragAcceptFiles(true);
    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& event) {
        WXNOTE_TRACE("close.request", "\ttarget=%p\tcan_veto=%d\tdirty=%d", static_cast<void*>(this), event.CanVeto(),
                     document_.IsModified());
        // Original WM_CLOSE minimizes; File/Tray Exit and Escape Exit bypass it.
        if (event.CanVeto() && !explicitExit_ && Preferences().minimizeToTray) {
            Iconize();
            event.Veto();
            return;
        }
        if (event.CanVeto() && !ConfirmDiscardChanges(_("Save changes to %s before closing?"))) {
            event.Veto();
            WXNOTE_TRACE("close.veto", "\ttarget=%p", static_cast<void*>(this));
            return;
        }
        SaveSettings(false);
        fileChangeMonitor_.Stop();
        tray_.Withdraw();
        WXNOTE_TRACE("close.destroy-deferred", "\ttarget=%p", static_cast<void*>(this));
        Destroy();
    });
#ifdef WXNOTEPAD_DIAGNOSTICS
    Bind(wxEVT_DESTROY, [this](wxWindowDestroyEvent& event) {
        if (event.GetEventObject() == this) WXNOTE_TRACE("frame.destroy", "\ttarget=%p", static_cast<void*>(this));
        event.Skip();
    });
#endif
}

EditorFrame::~EditorFrame() {
    pasteBoard_.reset();
    tray_.Withdraw();
#ifdef __WXGTK__
    FinishInitialWindowPosition();
#endif
#ifdef __WXMSW__
    // wxMSW leaves attached HMENUs for DestroyWindow to free. Restore native
    // ownership even when we hid the bar without detaching wx's accelerators.
    const auto window = static_cast<HWND>(GetHandle());
    if (!::GetMenu(window)) ::SetMenu(window, static_cast<HMENU>(GetMenuBar()->GetHMenu()));
#endif
}

void EditorFrame::StartPasteBoard() {
    pasteBoard_ = std::make_unique<PasteBoard>(*this);
    UpdateDocumentState();
    if (const auto error = pasteBoard_->Error(); !error.empty()) SetStatusText(error);
}

void EditorFrame::Iconize(bool iconize) {
    tray_.Iconize(iconize);
}

void EditorFrame::MinimizeToTray() {
    tray_.Minimize();
}

void EditorFrame::RestoreFromTray(bool activate) {
    tray_.Restore(activate);
}

void EditorFrame::ExitApplication() {
    tray_.RestoreIfPublished();
    const bool previous = std::exchange(explicitExit_, true);
    Close();
    explicitExit_ = previous;
}

#ifdef __WXMSW__
bool EditorFrame::Destroy() {
    if (explorerSelections_) explorerSelections_->Close();
    return wxFrame::Destroy();
}

WXLRESULT EditorFrame::MSWWindowProc(WXUINT message, WXWPARAM wParam, WXLPARAM lParam) {
    if (message == WM_CLIPBOARDUPDATE && pasteBoard_) {
        pasteBoard_->Changed();
        return 0;
    }
    return wxFrame::MSWWindowProc(message, wParam, lParam);
}

bool EditorFrame::MSWTranslateMessage(WXMSG* message) {
    const bool keyDown = message->message == WM_KEYDOWN || message->message == WM_SYSKEYDOWN;
    const auto handle = static_cast<HWND>(GetHandle());
    const bool interceptedKey = message->wParam == VK_F11 || message->wParam == VK_ESCAPE || message->wParam == VK_F9 ||
                                message->wParam == 'P' || message->wParam == 'K' || message->wParam == VK_OEM_PLUS ||
                                message->wParam == VK_OEM_MINUS || message->wParam == VK_ADD ||
                                message->wParam == VK_SUBTRACT;
    if (keyDown && interceptedKey && (message->hwnd == handle || ::IsChild(handle, message->hwnd))) {
        const int modifiers = (::GetKeyState(VK_CONTROL) < 0 ? wxMOD_CONTROL : 0) |
                              (::GetKeyState(VK_MENU) < 0 ? wxMOD_ALT : 0) |
                              (::GetKeyState(VK_SHIFT) < 0 ? wxMOD_SHIFT : 0) |
                              ((::GetKeyState(VK_LWIN) < 0 || ::GetKeyState(VK_RWIN) < 0) ? wxMOD_META : 0);
        if (modifiers == wxMOD_ALT && (message->wParam == VK_ADD || message->wParam == VK_SUBTRACT)) {
            AdjustLongLineBoundary(message->wParam == VK_ADD);
            return true;
        }
        if (modifiers == (wxMOD_CONTROL | wxMOD_ALT)) {
            if (message->wParam == VK_OEM_PLUS || message->wParam == VK_ADD) {
                ModifyNumber(true);
                return true;
            }
            if (message->wParam == VK_OEM_MINUS || message->wParam == VK_SUBTRACT) {
                ModifyNumber(false);
                return true;
            }
        }
        if (modifiers == (wxMOD_CONTROL | wxMOD_SHIFT)) {
            if (message->wParam == 'P') {
                DefaultWindowPosition();
                return true;
            }
            if (message->wParam == 'K') {
                CopyWindowPosition();
                return true;
            }
        }
        if (message->wParam == VK_F11) {
            HandleFullScreenKey(modifiers);
            return true;
        }
        if (message->wParam == VK_ESCAPE && HandleEscapeKey(modifiers)) return true;
        if (message->wParam == VK_F9 && modifiers == wxMOD_ALT) {
            // Run after native message retrieval, not in WH_KEYBOARD: shell
            // dispatch pumps messages and could otherwise replay this as F9.
            ManageFileFavorites();
            return true;
        }
    }
    // A hidden native menu receives no WM_INITMENU to refresh command state.
    // Refresh command gestures, leaving ordinary character input alone.
    if (!Preferences().showMenu && keyDown) {
        const bool functionKey = message->wParam >= VK_F1 && message->wParam <= VK_F24;
        const bool modifiedCommand = ::GetKeyState(VK_CONTROL) < 0 || ::GetKeyState(VK_MENU) < 0;
        const bool shiftedEdit =
            (message->wParam == VK_INSERT || message->wParam == VK_DELETE) && ::GetKeyState(VK_SHIFT) < 0;
        if (functionKey || modifiedCommand || shiftedEdit) UpdateWindowUI(wxUPDATE_UI_RECURSE);
    }
    return wxFrame::MSWTranslateMessage(message);
}
#endif

bool EditorFrame::SupportsAlwaysOnTop() const {
#ifdef __WXGTK__
    auto* widget = GTK_WIDGET(GetHandle());
    return GDK_IS_X11_DISPLAY(gtk_widget_get_display(widget)) &&
           gdk_x11_screen_supports_net_wm_hint(gtk_widget_get_screen(widget),
                                               gdk_atom_intern_static_string("_NET_WM_STATE_ABOVE"));
#else
    return true;
#endif
}

bool EditorFrame::AlwaysOnTopActive() const {
    if (!SupportsAlwaysOnTop()) return false;
#ifdef __WXMSW__
    return (::GetWindowLongPtrW(static_cast<HWND>(GetHandle()), GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
#elif defined(__WXGTK__)
    auto* window = gtk_widget_get_window(GTK_WIDGET(GetHandle()));
    if (!window) return false;
    // GDK's cached state can omit ABOVE even after the WM applies it. Read
    // the actual X11 property so the menu and toolbar reflect native state.
    auto* display = GDK_WINDOW_XDISPLAY(window);
    const auto state = XInternAtom(display, "_NET_WM_STATE", False);
    const auto above = XInternAtom(display, "_NET_WM_STATE_ABOVE", False);
    Atom type = 0;
    int format = 0;
    unsigned long count = 0, remaining = 0;
    unsigned char* bytes = nullptr;
    constexpr long MaximumStateAtoms = 64;
    const int status = XGetWindowProperty(display, GDK_WINDOW_XID(window), state, 0, MaximumStateAtoms, False,
                                          AnyPropertyType, &type, &format, &count, &remaining, &bytes);
    const auto* atoms = reinterpret_cast<const Atom*>(bytes);
    const bool active = status == Success && type == XA_ATOM && format == 32 && bytes &&
                        std::find(atoms, atoms + count, above) != atoms + count;
    if (bytes) XFree(bytes);
    return active;
#else
    return (GetWindowStyleFlag() & wxSTAY_ON_TOP) != 0;
#endif
}

void EditorFrame::ApplyAlwaysOnTop() {
    if (!SupportsAlwaysOnTop()) return;
    const auto& preferences = Preferences();
    SetWindowStyleFlag(alwaysOnTopOverride_.value_or(preferences.alwaysOnTop) ? GetWindowStyleFlag() | wxSTAY_ON_TOP
                                                                              : GetWindowStyleFlag() & ~wxSTAY_ON_TOP);
#ifdef __WXGTK__
    // Unmapping withdraws the X11 state. wxGTK only applies this hint when its
    // cached style changes, so restore the native request after a tray remap.
    gtk_window_set_keep_above(GTK_WINDOW(GetHandle()), alwaysOnTopOverride_.value_or(preferences.alwaysOnTop));
#endif
}

void EditorFrame::ToggleAlwaysOnTop() {
    if (!SupportsAlwaysOnTop()) return;
    Preferences().alwaysOnTop = !AlwaysOnTopActive();
    alwaysOnTopOverride_.reset();
    ApplyAlwaysOnTop();
}

bool EditorFrame::FullScreenActive() const {
#ifdef __WXMSW__
    return fullScreenPlacement_ != nullptr;
#else
    return IsFullScreen();
#endif
}

void EditorFrame::SetFullScreen(bool active) {
    if (active == FullScreenActive()) return;
    if (active) CaptureNormalWindowPosition();
#ifdef __WXMSW__
    const auto window = static_cast<HWND>(GetHandle());
    if (active) {
        auto placement = std::make_unique<FullScreenPlacement>();
        if (!::GetWindowPlacement(window, &placement->position)) return;
        placement->style = ::GetWindowLongW(window, GWL_STYLE);
        fullScreenPlacement_ = std::move(placement);
        if (::IsZoomed(window)) ::ShowWindow(window, SW_RESTORE);
        RefreshFullScreen();
    } else {
        ::SetWindowLongW(window, GWL_STYLE, fullScreenPlacement_->style);
        const auto& position = fullScreenPlacement_->position;
        if (position.showCmd == SW_SHOWMAXIMIZED) ::ShowWindow(window, SW_RESTORE);
        ::SetWindowPlacement(window, &position);
        ::SetWindowPos(window, nullptr, 0, 0, 0, 0,
                       SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        fullScreenPlacement_.reset();
    }
#else
#ifdef __WXGTK__
    // Leaving fullscreen can briefly report an ordinary window before the WM
    // restores its previous maximized state. Keep the saved normal rectangle.
    if (!active && normalWindowPosition_.maximized) pendingMaximize_ = true;
    if (active) {
        auto* screen = gtk_widget_get_screen(GTK_WIDGET(GetHandle()));
        if (GDK_IS_X11_DISPLAY(gdk_screen_get_display(screen)) &&
            !gdk_x11_screen_supports_net_wm_hint(screen, gdk_atom_intern_static_string("_NET_WM_STATE_FULLSCREEN"))) {
            const auto bounds = wxDisplay(this).GetGeometry();
            ShowFullScreen(true, 0);
            SetSize(bounds);
            return;
        }
    }
#endif
    ShowFullScreen(active, 0);
#endif
}

#ifdef __WXMSW__
void EditorFrame::RefreshFullScreen() {
    if (!fullScreenPlacement_) return;
    const auto window = static_cast<HWND>(GetHandle());
    MONITORINFO monitor{sizeof(MONITORINFO)};
    const auto currentMonitor = ::MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    if (!::GetMonitorInfoW(currentMonitor, &monitor)) return;
    fullScreenPlacement_->monitor = currentMonitor;
    const auto dpi = ::GetDpiForWindow(window);
    const int padding = ::GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
    const int frameWidth = ::GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + padding;
    const int frameHeight = ::GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + padding;
    const auto fullScreenMode = Preferences().fullScreenMode;
    const bool hideTitle = (fullScreenMode & FullScreenMode_HideTitle) != 0;
    const int topInset = frameHeight + (hideTitle ? ::GetSystemMetricsForDpi(SM_CYCAPTION, dpi) : 0);
    const auto& bounds = monitor.rcMonitor;
    ::SetWindowLongW(window, GWL_STYLE, fullScreenPlacement_->style & ~(WS_THICKFRAME | WS_MAXIMIZE));
    // The off-screen caption inset exceeds the default native tracking height.
    ::SetWindowPos(window, nullptr, bounds.left - frameWidth, bounds.top - topInset,
                   bounds.right - bounds.left + 2 * frameWidth, bounds.bottom - bounds.top + topInset + frameHeight,
                   SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSENDCHANGING);
}
#endif

bool EditorFrame::HandleEscapeKey(int modifiers) {
    using enum Scintilla::Message;
    if (wxWindow::FindFocus() != editor_ || editor_->InputMethodComposing()) return false;
    if (modifiers == wxMOD_SHIFT) {
        // Original CMD_SHIFTESC explicitly exits even with Minimize to Tray.
        ExitApplication();
        return true;
    }
    if (modifiers != wxMOD_NONE) return false;
    // Original CMD_ESCAPE: one press performs only the first eligible action.
    if (editor_->Send(AutoCActive))
        editor_->Send(AutoCCancel);
    else if (editor_->Send(CallTipActive))
        editor_->Send(CallTipCancel);
    else if (FullScreenActive())
        SetFullScreen(false);
    else if (const auto action = Preferences().escapeFunction; action == EscapeFunction::Minimize)
        Iconize();
    else if (action == EscapeFunction::Exit)
        ExitApplication();
    return true;
}

void EditorFrame::ApplyBarVisibility() {
    const auto& preferences = Preferences();
#ifdef __WXMSW__
    // Adapt Notepad4 89b8b36 IDM_VIEW_MENU: hide the native HMENU while
    // retaining wx's attached menu and its accelerator table.
    const auto window = static_cast<HWND>(GetHandle());
    ::SetMenu(window, preferences.showMenu ? static_cast<HMENU>(GetMenuBar()->GetHMenu()) : nullptr);
    ::DrawMenuBar(window);
#else
    // Keep the GTK menu's accelerator group attached when its widget is hidden.
    GetMenuBar()->Show(preferences.showMenu);
#endif
    GetToolBar()->Show(preferences.showToolbar);
    GetStatusBar()->Show(preferences.showStatusbar);
    SendSizeEvent();
    Layout();
    UpdateDocumentState();
}

bool EditorFrame::SaveSettings(bool explicitSave) {
    if (!settings_) return true;
    if (!explicitSave && findDialog_) findDialog_->CaptureAppearanceWidth();
    settings_->CaptureWindowPosition(CaptureNormalWindowPosition(PositionCapture::Native));
#ifdef __WXMSW__
    settings_->values.renderingTechnology = static_cast<int>(editor_->Send(Scintilla::Message::GetTechnology));
    settings_->values.editLayoutRTL = editor_->PreferredEditLayoutRTL();
    settings_->values.fontQuality = static_cast<int>(editor_->Send(Scintilla::Message::GetFontQuality));
    settings_->values.useInlineIME =
        editor_->Send(Scintilla::Message::GetIMEInteraction) == std::to_underlying(Scintilla::IMEInteraction::Inline);
#endif
    settings_->values.bidirectional = editor_->PreferredBidirectional();
    settings_->values.markLongLines = editor_->Send(Scintilla::Message::GetEdgeMode) != 0;
    settings_->values.showIndentGuides = editor_->Send(Scintilla::Message::GetIndentationGuides) != 0;
    wordWrap_.Capture(settings_->values, document_.FileVariables().wordWrap);
    settings_->values.endAtLastLine = static_cast<int>(editor_->Send(Scintilla::Message::GetEndAtLastLine));
    settings_->values.autoShrinkScrollWidth = editor_->AutoShrinkScrollWidth();
    settings_->values.showLineNumbers = editor_->LineNumbersVisible();
    settings_->values.showBookmarkMargin = editor_->BookmarkMarginVisible();
    settings_->values.changeHistoryMarker = editor_->ChangeHistoryOptions();
    settings_->values.matchBraces = editor_->VisualBraceMatching();
    settings_->values.showCodeFolding = editor_->CodeFoldingVisible();
    settings_->values.highlightCurrentBlock = editor_->CurrentBlockHighlighted();
    settings_->values.viewWhiteSpace = editor_->Send(Scintilla::Message::GetViewWS) != 0;
    settings_->values.viewEOLs = editor_->Send(Scintilla::Message::GetViewEOL) != 0;
    settings_->values.warnLineEndings = warnLineEndings_;
    settings_->values.defaultEOLMode = defaultEolMode_;
    settings_->values.fixLineEndings = document_.SaveCleanup().fixLineEndings;
    settings_->values.fixTrailingBlanks = document_.SaveCleanup().fixTrailingBlanks;
    settings_->values.fileWatching = fileWatchingOptions_;
    settings_->values.zoomLevel = static_cast<int>(editor_->Send(Scintilla::Message::GetZoom));
    settings_->values.caret = editor_->GetCaretAppearance();
    settings_->values.highlightCurrentLine =
        std::to_underlying(editor_->GetCurrentLineHighlightMode()) +
        10 * static_cast<int>(editor_->Send(Scintilla::Message::GetCaretLineHighlightSubLine));
    CaptureSearchSettings(search_, settings_->values);
    settings_->values.lineSelection = std::to_underlying(editor_->GetLineSelectionMode());
    settings_->values.markOccurrences = editor_->Occurrences().Options();
    const bool saved = settings_->Save(explicitSave, search_.HistoryEdits());
    if (saved && !explicitSave && settings_->values.saveFindReplace) search_.MarkHistorySaved();
    return saved;
}

void EditorFrame::ShowLineEndingOptions() {
    using enum Scintilla::EndOfLine;
    LineEndingOptionsDialog dialog(this, {defaultEolMode_, warnLineEndings_, document_.SaveCleanup()});
    const auto choice = dialog.Choose();
    if (!choice) return;
    defaultEolMode_ = choice->defaultMode;
    auto defaultMode = Cr;
    if (defaultEolMode_ == 0)
        defaultMode = CrLf;
    else if (defaultEolMode_ == 1)
        defaultMode = Lf;
    document_.SetDefaultEolMode(defaultMode);
    warnLineEndings_ = choice->warn;
    document_.SetSaveCleanup(choice->cleanup);
}

void EditorFrame::ShowFind(bool replace) {
    if (!findDialog_)
        findDialog_ = new FindReplaceDialog(
            this, *editor_, search_, [this](const FindResult& result) { ReportFind(result); },
            [this](wxKeyEvent& event) { OnSearchKey(event); },
            settings_ ? settings_->values.selectOption : SelectOption_Default,
            [this](bool replacement) {
                if (settings_) settings_->ClearSearchHistory(replacement);
            });
    auto& preferences = Preferences();
    findDialog_->ConfigureAppearance(settings_, preferences, preferences.fonts.Scheme(document_.Language()).useCode);
    findDialog_->Present(replace, settings_ ? settings_->values.selectOption : SelectOption_Default);
}

void EditorFrame::FindNext() {
    Search(true);
}

void EditorFrame::FindPrevious() {
    Search(false);
}

void EditorFrame::FindSelection(SearchDirection direction) {
    if (const auto result = search_.FindSelection(direction)) ReportFind(*result);
}

void EditorFrame::ReplaceNext() {
    if (editor_->Send(Scintilla::Message::GetLength) == 0) return;
    if (!search_.ReplacementInitialized()) {
        ShowFind(true);
        return;
    }
    const auto result = search_.ReplaceNext();
    if (result.editFailed)
        ShowReplacementFailure(this);
    else if (result.next)
        ReportFind(*result.next);
}

void EditorFrame::Search(bool forward, bool extendSelection) {
    if (editor_->Send(Scintilla::Message::GetLength) == 0) return;
    if (!search_.HasFindText()) {
        const auto options = settings_ ? settings_->values.selectOption : SelectOption_Default;
        if (!(options & SelectOption_CopySelectionAsFindText) || !search_.SaveSelectionAsFindText(false)) {
            ShowFind();
            return;
        }
    }
    ReportFind(search_.Find(forward ? SearchDirection::Forward : SearchDirection::Backward, extendSelection));
}

void EditorFrame::ReportFind(const FindResult& result) {
    switch (result.status) {
        using enum FindStatus;
    case Found:
        SetStatusText(result.wrapped ? _("Search wrapped") : _("Match found"), StatusField::Feedback);
        break;
    case NotFound:
        SetStatusText(_("No match found"), StatusField::Feedback);
        ShowFeedbackMessage(Feedback::NotFound, _("The specified text was not found."));
        break;
    case Failed:
        // TRANSLATORS: The search engine could not complete the requested search.
        SetStatusText(_("Search failed"), StatusField::Feedback);
        break;
    case InvalidPattern:
        SetStatusText(_("Invalid regular expression"), StatusField::Feedback);
        break;
    case EmptyQuery:
        ShowFeedbackMessage(Feedback::NotFound, _("The specified text was not found."));
        break;
    case Cancelled:
        break;
    }
    UpdateStatusWidths();
}

bool EditorFrame::SearchMessage(SearchDirection direction) {
    return direction == SearchDirection::Forward
               ? ShowFeedbackMessage(Feedback::WrapForward,
                                     _("Reached the end of the document, restarting search at the beginning."))
               : ShowFeedbackMessage(Feedback::WrapBackward,
                                     _("Reached the beginning of the document, restarting search at the end."));
}

bool EditorFrame::ShowFeedbackMessage(Feedback::Message type, const wxString& message) {
    // Original InfoBox modes in the INI. A checked box persists even on Cancel.
    constexpr int Suppressed = 1;
    constexpr int AlwaysShow = 2;
    const wxString key = type.key;
    const int mode = settings_ ? settings_->MessageSuppression(key) : 0;
    if (mode == Suppressed || (!settings_ && suppressedMessages_.contains(key))) return true;

    auto* focused = type.IsSearch() ? wxWindow::FindFocus() : nullptr;
    wxWindow* owner =
        type.IsSearch() && findDialog_ && findDialog_->IsShown() ? static_cast<wxWindow*>(findDialog_) : this;
    FeedbackDialog dialog(owner, type, message, mode != AlwaysShow);
    const auto choice = dialog.Choose();
    if (choice.suppress) {
        if (settings_)
            settings_->SuppressMessage(key);
        else
            suppressedMessages_.insert(key);
    }
    if (focused && focused->IsShownOnScreen()) focused->SetFocus();
    return choice.accepted;
}

void EditorFrame::UpdateDocumentState() {
    if (findDialog_) findDialog_->UpdateButtons();
    ApplyUnicodeControlCharacter();
    UpdateDocumentTitle();
    const wxString encoding = DocumentEncodingLabel(document_);
    SetStatusText(encoding + (document_.HasBom() ? " (BOM)" : ""), StatusField::Encoding);
    UpdatePositionStatus();
}

void EditorFrame::UpdateDocumentTitle() {
    const wxFileName path(document_.Path());
    const auto format = Preferences().pathNameFormat;
    wxString name = _("Untitled");
    if (!titleExcerpt_.empty()) {
        // TRANSLATORS: Original IDS_TITLEEXCERPT quotation marks around a captured selection.
        name = wxString::Format(_("\"%s\""), titleExcerpt_);
    } else if (!document_.Path().empty()) {
        name = format == TitlePathNameFormat::FullPath || path.GetFullName().empty() ? document_.Path()
                                                                                     : path.GetFullName();
        if (format == TitlePathNameFormat::NameFirst && !path.GetFullName().empty())
            name += " [" + path.GetPath() + "]";
    }
    const wxString protection = document_.IsReadOnlyFile()                       ? _(" (Read Only File)")
                                : editor_->Send(Scintilla::Message::GetReadOnly) ? _(" (Read Only Mode)")
                                                                                 : wxString{};
    // TRANSLATORS: Window title arguments: modified marker ("* " or empty), document name/path or untitled name,
    // and optional read-only file/mode annotation.
    wxString title = wxString::Format(_("%s%s%s - wxnotepad"), document_.IsModified() ? "* " : "", name, protection);
    if (pasteBoard_) title += " [" + pasteBoard_->Label() + "]";
    if (title != GetTitle()) {
        SetTitle(title);
        tray_.UpdateTitle(title);
    }
}

void EditorFrame::ShowSyntaxScheme(bool favorite) {
    auto& preferences = Preferences();
    const auto path = document_.Path();
    const auto language = ChooseSyntaxScheme(this, document_.Language(), preferences, favorite);
    document_.SetSyntaxDetectionOptions(DetectionOptions(preferences));
    if (path != document_.Path()) return;
    if (language == SyntaxLanguage::Csv) {
        if (document_.Language() != SyntaxLanguage::Csv) ChooseCsvLanguage();
    } else if (language)
        ChooseLanguage(*language);
}

void EditorFrame::CustomizeStyles() {
    auto& preferences = Preferences();
    styleDialogOpen_ = true;
    CustomizeSyntaxStyles(this, document_.Language(), preferences, settings_, [this] { RefreshColorMode(); });
    styleDialogOpen_ = false;
    if (editor_->Fonts().theme != preferences.fonts.theme)
        RefreshColorMode();
    else
        editor_->SetFontSettings(preferences.fonts);
    document_.SetSyntaxDetectionOptions(DetectionOptions(preferences));
    editor_->SetFocus();
}

void EditorFrame::ChooseCsvLanguage() {
    const auto path = document_.Path();
    auto options = document_.CsvOptions();
    const bool changed = ShowCsvOptionsDialog(this, options);
    if (path != document_.Path()) return;
    if (changed) document_.SetCsvOptions(options);
    // Original cancel/no-change still selects CSV when changing schemes, while
    // the active CSV scheme keeps its current selection/override state.
    if (document_.Language() != SyntaxLanguage::Csv)
        ChooseLanguage(SyntaxLanguage::Csv);
    else if (changed) {
        UpdateDocumentState();
        UpdateWindowUI(wxUPDATE_UI_RECURSE);
    }
    editor_->SetFocus();
}

void EditorFrame::ChooseLanguage(std::optional<SyntaxLanguage> language, bool namedScheme) {
    document_.SelectLanguage(language, namedScheme);
    indentation_.Apply(*editor_, document_.Language());
    UpdateDocumentState();
    UpdateWindowUI(wxUPDATE_UI_RECURSE);
}

SaveResult EditorFrame::SaveFirst(const std::optional<wxString>& destination, const EncodingLossDecision& decideLoss,
                                  SaveFileType fileType, SaveTimeMode timeMode) {
    const auto result = document_.SaveFirst(
        destination, decideLoss ? decideLoss : [this] { return ConfirmEncodingLoss(); }, fileType, timeMode);
    return FinishSave(result, SaveAction::First);
}

SaveResult EditorFrame::Save(const EncodingLossDecision& decideLoss, SaveTimeMode timeMode) {
    if (!document_.Path().empty()) {
        if (document_.RefreshReadOnlyFile()) {
            UpdateDocumentState();
            const auto target = document_.CapturePromptTarget();
            if (wxMessageBox(wxString::Format(_("\"%s\" is read only. Save to a different file?"), document_.Path()),
                             _("Read only file"), wxYES_NO | wxICON_WARNING, this) != wxYES ||
                target != document_.CapturePromptTarget())
                return {SaveStatus::Cancelled, {}};
            const auto chosen = ChooseSaveFile(this, _("Save As"), document_.Language(), document_.Path(),
                                               {InitialFileDialogDirectory(), {}}, Preferences().favoriteSchemes,
                                               Preferences().schemeExtensions);
            if (!chosen || target != document_.CapturePromptTarget())
                return SaveAs(std::nullopt, decideLoss, SaveType::CurrentScheme, timeMode);
            return SaveAs(chosen->path, decideLoss, chosen->type, timeMode);
        }
        const auto result =
            document_.Save(decideLoss ? decideLoss : [this] { return ConfirmEncodingLoss(); }, timeMode);
        return FinishSave(result, SaveAction::Current);
    }
    const auto target = document_.CapturePromptTarget();
    const auto chosen =
        ChooseSaveFile(this, _("Save file"), document_.Language(), document_.Path(), {InitialFileDialogDirectory(), {}},
                       Preferences().favoriteSchemes, Preferences().schemeExtensions);
    if (!chosen || target != document_.CapturePromptTarget())
        return SaveFirst(std::nullopt, decideLoss, SaveType::CurrentScheme, timeMode);
    return SaveFirst(chosen->path, decideLoss, chosen->type, timeMode);
}

SaveResult EditorFrame::SaveAs(const std::optional<wxString>& destination, const EncodingLossDecision& decideLoss,
                               SaveFileType fileType, SaveTimeMode timeMode) {
    const auto result = document_.SaveAs(
        destination, decideLoss ? decideLoss : [this] { return ConfirmEncodingLoss(); }, fileType, timeMode);
    return FinishSave(result, SaveAction::As);
}

SaveResult EditorFrame::FinishSave(SaveResult result, SaveAction action) {
    if (result.status == SaveStatus::Saved && action != SaveAction::Copy) {
        if (action != SaveAction::Current) titleExcerpt_.clear();
        RecordRecentFile();
        if (action != SaveAction::Current) indentation_.Apply(*editor_, document_.Language());
        if (action == SaveAction::As && fileWatchingOptions_.resetOnNewFile)
            fileWatchingOptions_.mode = FileWatchingMode::None;
        fileChangeMonitor_.Refresh(document_.Path(), fileWatchingOptions_, result.savedVersion);
    }
    if (action != SaveAction::Current) UpdateWindowUI(wxUPDATE_UI_RECURSE);
    UpdateDocumentState();
    return result;
}

bool EditorFrame::UpdateFileTime() {
    const auto update = document_.UpdateFileTime();
    if (update) fileChangeMonitor_.AcknowledgeWriteTime(*update);
    return update.has_value();
}

SaveResult EditorFrame::SaveAs() {
    const auto target = document_.CapturePromptTarget();
    const auto chosen =
        ChooseSaveFile(this, _("Save As"), document_.Language(), document_.Path(), {InitialFileDialogDirectory(), {}},
                       Preferences().favoriteSchemes, Preferences().schemeExtensions);
    if (!chosen || target != document_.CapturePromptTarget()) return SaveAs(std::nullopt);
    return SaveAs(chosen->path, {}, chosen->type);
}

SaveResult EditorFrame::SaveCopy(const std::optional<wxString>& destination, const EncodingLossDecision& decideLoss) {
    const auto result =
        document_.SaveCopy(destination, decideLoss ? decideLoss : [this] { return ConfirmEncodingLoss(); });
    if (result.status == SaveStatus::Saved) {
        lastSaveCopyDirectory_ = wxFileName(result.savedPath).GetPath();
        fileChangeMonitor_.AcknowledgeCopy(result.savedPath, result.savedVersion);
    }
    return FinishSave(result, SaveAction::Copy);
}

SaveResult EditorFrame::SaveCopy() {
    wxString directory = lastSaveCopyDirectory_;
    wxString filename;
    if (document_.Path().empty() && directory.empty())
        directory = InitialFileDialogDirectory();
    else if (document_.Path().empty()) {
        // Original FileSave combines an empty Untitled basename with the last
        // copy directory; FileDialog::Show then treats its last component as
        // the filename and adds the current scheme's default extension.
        wxFileName initial(directory);
        if (!initial.GetFullName().empty() && !initial.HasExt()) {
            const auto extensions = SyntaxExtensionList(document_.Language(), Preferences().schemeExtensions);
            if (!extensions.empty()) initial.SetExt(extensions.front());
        }
        directory = initial.GetPath();
        filename = initial.GetFullName();
    }
    const auto target = document_.CapturePromptTarget();
    const auto chosen =
        ChooseSaveFile(this, _("Save Copy"), document_.Language(), document_.Path(), {directory, filename},
                       Preferences().favoriteSchemes, Preferences().schemeExtensions);
    if (!chosen || target != document_.CapturePromptTarget()) return SaveCopy(std::nullopt);
    return SaveCopy(chosen->path);
}

OpenResult EditorFrame::Open(const std::optional<wxString>& source, std::optional<FileEncoding> encoding) {
    return Open(source, encoding, true);
}

OpenResult EditorFrame::Open(const std::optional<wxString>& source, std::optional<FileEncoding> encoding,
                             bool preserveReadOnly) {
    const DocumentLoad::SourceDecoding decoding =
        encoding ? DocumentLoad::SourceDecoding(*encoding) : DocumentLoad::SourceDecoding{};
    return LoadFile(DocumentLoad::Open{
        source, decoding,
        [this] { return ConfirmDiscardChanges(_("Save changes to %s before opening another file?")); },
        preserveReadOnly});
}

OpenResult EditorFrame::LoadFile(const DocumentLoad::Intent& intent, std::optional<bool> changeNotify) {
    const wxFileName previous(document_.Path());
    wordWrap_.RememberBeforeLoad(document_.FileVariables().wordWrap);
    const auto result = document_.Load(intent, [this] {
        indentation_.Load(*editor_, document_.Language(), document_.FileVariables());
        wordWrap_.ApplyFileOverride(document_.FileVariables().wordWrap);
        const auto& preferences = Preferences();
        editor_->Send(Scintilla::Message::SetEdgeColumn,
                      document_.FileVariables().longLinesLimit.value_or(preferences.longLinesLimit));
        // Original ReadOnlyMode_AllFile applies after successful file replacement;
        // New and cancelled/failed loads leave the current protection untouched.
        if (preferences.readOnlyMode) editor_->Send(Scintilla::Message::SetReadOnly, 1);
    });
    if (result.status == OpenStatus::Opened) {
        SetStatusText({}, StatusField::Feedback);
        if (!previous.SameAs(wxFileName(document_.Path()))) titleExcerpt_.clear();
        // Install startup and forwarded overrides against the version we read.
        // A later stat could acknowledge a write made during the Open UI update.
        if (changeNotify.has_value()) {
            fileWatchingOptions_.mode = *changeNotify ? FileWatchingMode::AutoReload : FileWatchingMode::None;
            fileWatchingOptions_.resetOnNewFile = true;
        } else if (std::holds_alternative<DocumentLoad::Open>(intent) && fileWatchingOptions_.resetOnNewFile) {
            fileWatchingOptions_.mode = FileWatchingMode::None;
        }
        fileChangeMonitor_.Refresh(document_.Path(), fileWatchingOptions_, result.sourceVersion);
        RecordRecentFile();
        wrapColumn_ = 0;
        if (result.lineEndings.Mixed() && warnLineEndings_)
            ConfirmLineEndingConversion(result.lineEndings,
                                        document_.Language() == SyntaxLanguage::Diff ||
                                            (result.unknownLanguage && document_.IsDefaultEncoding()));
        UpdateWindowUI(wxUPDATE_UI_RECURSE);
    }
    UpdateDocumentState();
    return result;
}

void EditorFrame::RecordRecentFile() {
#ifdef __WXMSW__
    WindowsSystemIntegration::RecordRecentFile(document_.Path());
#endif
    if (settings_)
        settings_->AddRecentFile(document_.Path());
    else
        RecentFiles::Add(Preferences().recentFiles, document_.Path(), RecentFiles::MinimumCapacity);
}

void EditorFrame::ShowRecentFiles() {
    auto& preferences = Preferences();
    if (preferences.recentFiles.empty() || !ConfirmDiscardChanges(_("Save changes to %s before opening recent files?")))
        return;
    const auto target = document_.CapturePromptTarget();
    RecentFilesDialog dialog(
        this, preferences,
        [this] {
            if (settings_)
                settings_->ClearRecentFiles(document_.Path());
            else
                RecentFiles::ClearKeepingCurrent(Preferences().recentFiles, document_.Path());
        },
        [this](size_t index) {
            if (settings_)
                settings_->RemoveRecentFile(index);
            else
                RecentFiles::RemoveAt(Preferences().recentFiles, index);
        });
    const auto selected = dialog.Choose();
    if (selected && target == document_.CapturePromptTarget()) {
        const auto result = LoadFile(DocumentLoad::Open{selected});
        if (result.status == OpenStatus::Failed)
            wxMessageBox(result.error, _("Could not open file"), wxOK | wxICON_ERROR, this);
    }
    UpdateWindowUI(wxUPDATE_UI_RECURSE);
}

OpenResult EditorFrame::ReloadCurrentFile(bool followEnd) {
    if (document_.Path().empty()) return {OpenStatus::Cancelled, {}};
    const auto result = LoadFile(DocumentLoad::Reload{});
    if (result.status == OpenStatus::Opened && followEnd) editor_->Send(Scintilla::Message::DocumentEnd);
    return result;
}

OpenResult EditorFrame::Revert() {
    if (document_.Path().empty()) return {OpenStatus::Cancelled, {}};
    const auto target = document_.CapturePromptTarget();
    if (document_.IsModified() && wxMessageBox(_("Revert file to last saved state? Your changes will be lost!"),
                                               _("Revert"), wxOK | wxCANCEL | wxICON_WARNING, this) != wxOK)
        return {OpenStatus::Cancelled, {}};
    if (target != document_.CapturePromptTarget()) return {OpenStatus::Cancelled, {}};
    return ReloadCurrentFile();
}

OpenResult EditorFrame::ReloadWithEncoding() {
    using enum OpenStatus;
    if (document_.Path().empty()) return {Cancelled, {}};
    const auto target = document_.CapturePromptTarget();
    // F8's original DontSave path confirms loss before showing the picker.
    if (document_.IsModified() &&
        wxMessageBox(_("Recoding requires reloading file from disk, unsaved changes will be lost!"),
                     _("Reload Encoding"), wxOK | wxCANCEL | wxICON_WARNING, this) != wxOK)
        return {Cancelled, {}};
    if (target != document_.CapturePromptTarget()) return {Cancelled, {}};
    // Original IDM_RECODE_SELECT maps the BOM variants to their source codec.
    // Native ANSI maps to CPI_NONE: the user must select an explicit source.
    const auto encoding = ChooseReloadEncoding(this, document_.IsDefaultEncoding() || document_.IsOemEncoding()
                                                         ? std::nullopt
                                                         : std::optional<FileEncoding>(document_.Encoding()));
    if (!encoding || target != document_.CapturePromptTarget()) return {Cancelled, {}};
    return LoadFile(DocumentLoad::ReloadWithEncoding{*encoding});
}

OpenResult EditorFrame::ReloadWithFileVariables() {
    return LoadFile(DocumentLoad::ReloadWithFileVariables{
        [this] { return ConfirmDiscardChanges(_("Save changes to %s before reloading?")); }});
}

OpenResult EditorFrame::ReloadAsUtf8() {
    if (document_.Path().empty()) return {OpenStatus::Cancelled, {}};
    // Original CMD_RELOADUTF8 uses FileLoad(Reload), including FileSave(Ask)
    // before file I/O, with the view captured before Save cleanup can move it.
    return LoadFile(DocumentLoad::ReloadAsUtf8{
        [this] { return ConfirmDiscardChanges(_("Save changes to %s before reloading?")); }});
}

OpenResult EditorFrame::ReloadQuickEncoding(QuickReloadEncoding encoding) {
    return LoadFile(DocumentLoad::ReloadQuickEncoding{
        encoding, [this] { return ConfirmDiscardChanges(_("Save changes to %s before reloading?")); }});
}

wxString EditorFrame::InitialFileDialogDirectory() const {
    const auto& preferences = Preferences();
    if (!document_.Path().empty()) return wxFileName(document_.Path()).GetPath();
    if (!preferences.defaultDirectory.empty()) {
        const auto base = wxFileName(wxStandardPaths::Get().GetExecutablePath()).GetPath();
#ifdef __WXMSW__
        wxFileName directory(ExpandWindowsEnvironment(preferences.defaultDirectory));
        directory.Normalize(wxPATH_NORM_DOTS | wxPATH_NORM_ABSOLUTE, base);
        return directory.GetFullPath();
#else
        const auto expanded = ExpandDirectoryEnvironment(preferences.defaultDirectory);
        // Imported Windows drives and backslash paths have no native Linux mapping.
        // Keep the load-only INI value and continue with the remaining priorities.
        const bool windowsDrive =
            expanded.length() >= 2 && expanded[1] == ':' &&
            ((expanded[0] >= 'A' && expanded[0] <= 'Z') || (expanded[0] >= 'a' && expanded[0] <= 'z'));
        const bool windowsPath =
            windowsDrive || expanded.StartsWith("//") || (!expanded.StartsWith("/") && expanded.Contains('\\'));
        if (!windowsPath) {
            wxFileName directory(expanded);
            directory.Normalize(wxPATH_NORM_ABSOLUTE | wxPATH_NORM_TILDE, base);
            return DocumentFiles::AbsoluteDocumentPath(directory.GetFullPath());
        }
#endif
    }
    if (!preferences.recentFiles.empty()) return wxFileName(preferences.recentFiles.front()).GetPath();
    return launchWorkingDirectory_;
}

OpenResult EditorFrame::Open() {
    OpenFileDialog dialog(this, document_.Language(), document_.Path(), Preferences().favoriteSchemes,
                          Preferences().schemeExtensions);
    dialog.SetDirectory(InitialFileDialogDirectory());
    const auto result = Open(dialog.Choose(), std::nullopt, false);
    // Original FileLoad determines excerpt retention before the chooser supplies
    // its path. A successful chooser clears it even for the current file.
    if (result.status == OpenStatus::Opened) {
        titleExcerpt_.clear();
        UpdateDocumentState();
    }
    return result;
}

void EditorFrame::OnDropFiles(wxDropFilesEvent& event) {
    if (event.GetNumberOfFiles() == 0) return;
    auto path = event.GetFiles()[0];
#ifdef __WXMSW__
    // Original MsgDropFiles: Visual Studio supplies {UUID}|project|path.
    const auto separator = path.find_last_of('|');
    if (separator != wxString::npos) path = path.Mid(separator + 1);
#endif
    if (IsIconized()) Iconize(false);
    std::optional<wxString> source = path;
    if (wxDirExists(path)) {
        OpenFileDialog dialog(this, document_.Language(), document_.Path(), Preferences().favoriteSchemes,
                              Preferences().schemeExtensions);
        dialog.SetDirectory(path);
        source = dialog.Choose();
    }
    const auto result = Open(source);
    if (result.status == OpenStatus::Failed)
        wxMessageBox(result.error, _("Could not open file"), wxOK | wxICON_ERROR, this);
}

OpenResult EditorFrame::OpenAs(FileEncoding encoding) {
    OpenFileDialog dialog(this, document_.Language(), document_.Path(), Preferences().favoriteSchemes,
                          Preferences().schemeExtensions);
    dialog.SetDirectory(InitialFileDialogDirectory());
    return Open(dialog.Choose(), encoding, false);
}

bool EditorFrame::NewDocument() {
    if (!ConfirmDiscardChanges(_("Save changes to %s before creating a new document?"))) return false;
    wordWrap_.RememberBeforeLoad(document_.FileVariables().wordWrap);
    const auto result = document_.New();
    if (result.status != OpenStatus::Opened) {
        wxMessageBox(result.error, GetTitle(), wxOK | wxICON_ERROR, this);
        return false;
    }
    SetStatusText({}, StatusField::Feedback);
    titleExcerpt_.clear();
    wordWrap_.ApplyFileOverride(std::nullopt);
    if (fileWatchingOptions_.resetOnNewFile) fileWatchingOptions_.mode = FileWatchingMode::None;
    RefreshFileWatching();
    editor_->Send(Scintilla::Message::SetEdgeColumn, Preferences().longLinesLimit);
    wrapColumn_ = 0;
    indentation_.Reset(*editor_, document_.Language());
    GetMenuBar()->Check(automaticLanguageId_, true);
    UpdateDocumentState();
    return true;
}

bool EditorFrame::ConfirmDiscardChanges(const wxString& prompt) {
    if (!document_.IsModified()) return true;
    if (CanDiscardUntitledWhitespace()) return true;
    const wxFileName path(document_.Path());
    const wxString name = document_.Path().empty() ? _("Untitled") : path.GetFullName() + " [" + path.GetPath() + "]";
    wxMessageDialog dialog(this, wxString::Format(prompt, name), _("Save changes?"),
                           wxYES_NO | wxCANCEL | wxICON_QUESTION);
    dialog.SetYesNoCancelLabels(_("&Save"), _("&Discard"), _("&Cancel"));
    WXNOTE_TRACE("close.confirm", "\ttarget=%p\tstage=show-request\tdirty=1\tlength=%lld", static_cast<void*>(this),
                 static_cast<long long>(editor_->Send(Scintilla::Message::GetLength)));
    const auto target = document_.CapturePromptTarget();
    const int choice = dialog.ShowModal();
    WXNOTE_TRACE("close.choice", "\ttarget=%p\tchoice=%s", static_cast<void*>(this),
                 choice == wxID_YES  ? "Save"
                 : choice == wxID_NO ? "Discard"
                                     : "Cancel");
    if (target != document_.CapturePromptTarget()) return false;
    if (choice == wxID_NO) {
        document_.DiscardBackups();
        return true;
    }
    if (choice != wxID_YES) return false;
    const auto result = Save();
    WXNOTE_TRACE("close.save-result", "\ttarget=%p\tsaved=%d", static_cast<void*>(this),
                 result.status == SaveStatus::Saved);
    if (result.status == SaveStatus::Failed)
        wxMessageBox(result.error, _("Could not save file"), wxOK | wxICON_ERROR, this);
    // Save can dispatch UI updates after committing the file and its save point.
    return result.status == SaveStatus::Saved && document_.Path() == result.savedPath && !document_.IsModified();
}

bool EditorFrame::SelectEncoding(EncodingChoice choice) {
    bool accepted = false;
    const bool changed = document_.SelectEncoding(choice, [this, &accepted](EncodingChangeWarning warning) {
        const bool empty = warning == EncodingChangeWarning::EmptyAnsiHistory;
        const wxString message =
            empty
                ? _("You are about to change the encoding of an empty file from ANSI to non-ANSI. Note that this will "
                    "clear the undo history, as it can't be synchronized with the new encoding. Continue?")
                : _("Switching the file encoding from ANSI to non-ANSI (and vice versa) may replace unsupported text "
                    "with default characters, and the undo history will be cleared. Continue?");
        // The conversion applies to live edits, but only for the file that prompted it.
        const auto path = document_.Path();
        accepted = ShowFeedbackMessage(empty ? Feedback::ConvertEmptyAnsi : Feedback::ConvertAnsi, message) &&
                   path == document_.Path();
        return accepted;
    });
    if (changed || accepted) {
        UpdateDocumentState();
        UpdateWindowUI(wxUPDATE_UI_RECURSE);
    }
    if (accepted && !changed && document_.CurrentEncoding() != choice)
        wxMessageBox(_("Could not apply the requested document encoding."), GetTitle(), wxOK | wxICON_ERROR, this);
    return changed;
}

bool EditorFrame::CanDiscardUntitledWhitespace() const {
    // Pinned Notepad4 FileSave/IsASpace: only short ASCII-whitespace Untitled
    // documents bypass the lifecycle prompt; explicit Save still writes them.
    constexpr intptr_t UntitledWhitespacePromptThresholdBytes = 2048;
    if (!document_.Path().empty()) return false;
    const auto length = editor_->Send(Scintilla::Message::GetLength);
    if (length == 0) return true;
    if (length >= UntitledWhitespacePromptThresholdBytes) return false;
    const auto* bytes = reinterpret_cast<const char*>(editor_->Send(Scintilla::Message::GetRangePointer, 0, length));
    for (intptr_t index = 0; index < length; ++index) {
        const char ch = bytes[index];
        if (!(ch == ' ' || (ch >= '\t' && ch <= '\r'))) return false;
    }
    return true;
}

EncodingLossChoice EditorFrame::ConfirmEncodingLoss() {
    return ShowFeedbackMessage(
               Feedback::DestinationLoss,
               _("Certain characters in the current text are not supported by the selected encoding, and may be "
                 "replaced "
                 "by default placeholders when saving. It's recommended to choose another file encoding. Continue?"))
               ? EncodingLossChoice::Replace
               : EncodingLossChoice::Cancel;
}

bool EditorFrame::ConvertLineEndings(Scintilla::EndOfLine mode) {
    using enum Scintilla::Message;
    const auto value = static_cast<uintptr_t>(std::to_underlying(mode));
    editor_->Send(SetStatus, std::to_underlying(Scintilla::Status::Ok));
    editor_->Send(ConvertEOLs, value);
    if (editor_->Send(GetStatus) != std::to_underlying(Scintilla::Status::Ok)) return false;
    editor_->Send(SetEOLMode, value);
    return true;
}

void EditorFrame::ConfirmLineEndingConversion(const LineEndingCounts& counts, bool defaultNo) {
    const auto target = document_.CapturePromptTarget();
    const auto current = static_cast<Scintilla::EndOfLine>(editor_->Send(Scintilla::Message::GetEOLMode));
    LineEndingConversionDialog dialog(this, counts, current, warnLineEndings_, defaultNo);
    const auto choice = dialog.Choose();
    warnLineEndings_ = choice.warn;
    if (choice.convert && target == document_.CapturePromptTarget()) ConvertLineEndings(choice.mode);
}

void EditorFrame::ApplyFontProfile(const FontSettings& fonts) {
    editor_->SetFontSettings(fonts);
    ApplySyntaxStyles(*editor_, document_.Language());
}

void EditorFrame::ChooseDefaultFont(bool code) {
    auto& fonts = Preferences().fonts;
    auto& style = code ? fonts.codeStyle : fonts.textStyle;
    const auto initial = DefaultStyleFont(fonts, code);
    wxFontData data;
    data.SetInitialFont(FontChooserInitialFont(*editor_, initial));
    data.SetColour(DefaultStyleForeground(fonts, code));
    data.EnableEffects(true);
    wxFontDialog dialog(this, data);
    dialog.SetTitle(code ? _("Default Code Font") : _("Default Text Font"));
    if (dialog.ShowModal() != wxID_OK) return;
    auto chosen = dialog.GetFontData().GetChosenFont();
    if (!chosen.IsOk()) return;
#ifdef __WXGTK__
    // GTK's native font chooser has no underline or strike controls.
    chosen.SetUnderlined(initial.GetUnderlined());
    chosen.SetStrikethrough(initial.GetStrikethrough());
#endif
    style = MergeChosenFont(style, chosen);
    ApplyFontProfile(fonts);
    UpdatePositionStatus();
}
