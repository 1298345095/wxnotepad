#include "app/new_window.h"
#include <utility>
#include "app/editor_frame.h"
#include "app/dialogs/document_dialogs.h"
#include "app/native_launch.h"
#include "app/windows_elevation.h"
#include "app/window_request.h"
#include "editor/editor_control.h"
#include "editor/title_excerpt.h"
#include "settings/settings_store.h"
#include <wx/stdpaths.h>
#include <wx/toplevel.h>
#include <wx/msgdlg.h>
#include <wx/translation.h>
#include <wx/filename.h>
#include <limits>
#include <cstdint>
#include <array>
#include <vector>
#ifdef __WXMSW__
#include <windows.h>
#endif

std::optional<WindowPosition> ParseWindowPosition(const wxString& argument) {
    const auto parts = wxSplit(argument, ',');
    std::array<int, 5> values{};
    if (parts.size() != values.size()) return std::nullopt;
    for (size_t i = 0; i < parts.size(); ++i) {
        long value = 0;
        if (!parts[i].ToLong(&value) || value < std::numeric_limits<int>::min() ||
            value > std::numeric_limits<int>::max())
            return std::nullopt;
        values[i] = static_cast<int>(value);
    }
    const auto [x, y, width, height, maximized] = values;
    if (width <= 0 || height <= 0 || (maximized != 0 && maximized != 1)) return std::nullopt;
    if (static_cast<int64_t>(x) + width > std::numeric_limits<int>::max() ||
        static_cast<int64_t>(y) + height > std::numeric_limits<int>::max())
        return std::nullopt;
    return WindowPosition{{x, y, width, height}, maximized != 0};
}

bool ApplyInitialWindowPosition(EditorFrame& window, const wxString& argument) {
    const auto position = ParseWindowPosition(argument);
    if (!position) return false;
    const auto& normal = position->normal;
#ifdef __WXMSW__
    SetInitialWindowRectangle(window, normal, wxSIZE_AUTO);
#else
    window.SetSize(normal.GetSize());
#endif
    window.SendSizeEvent();
    window.RememberInitialWindowPosition(position->maximized);
    window.Maximize(position->maximized);
    return true;
}

bool EditorFrame::NewWindow() {
    return LaunchWindow(false);
}

void EditorFrame::ApplyStartupSearch(const StartupSearch& request, bool jumped) {
    using Scintilla::Message;
    if (request.query.empty() || editor_->Send(Message::GetLength) == 0) return;
    auto options = search_.Request().options;
    options.regularExpression = request.regularExpression;
    if (request.regularExpression) {
        // Like checking Regular expression in Find, -mr passes the
        // pattern directly to the selected engine.
        options.wildcardSearch = false;
        options.transformBackslashes = false;
        options.boostRegex = search_.Request().preferBoostRegex;
    } else {
        options.dotAll = false;
        if (request.transformBackslashes) options.transformBackslashes = true;
    }
    search_.SeedFindText(request.query, options);
    if (!jumped) editor_->Send(Message::GotoPos, request.backward ? editor_->Send(Message::GetLength) : 0);
    auto result = search_.Find(request.backward ? SearchDirection::Backward : SearchDirection::Forward);
    // Original startup EditFindNext/Prev reports an invalid expression through
    // its ordinary NotFound dialog. Keep manual search feedback independent.
    if (result.status == FindStatus::InvalidPattern) result.status = FindStatus::NotFound;
    if (result.status == FindStatus::Found) {
        // Match selection survives the initial native size/font changes just
        // like a startup position jump; restore its anchor after centering.
        editor_->JumpToInitialPosition(result.end);
        editor_->Send(Message::SetSel, result.start, result.end);
    }
    ReportFind(result);
}

OpenStatus EditorFrame::ReceiveWindowRequest(const WindowRequest& request) {
    OpenStatus status = request.startup.empty() ? OpenStatus::Opened : OpenStatus::Cancelled;
    wxString path = request.startup;
    if (request.ordinaryFile && wxDirExists(path)) {
        // Pinned WM_COPYDATA chooses a file before FileLoad asks whether to
        // save the current document. Cancelling the chooser leaves it intact.
        const auto& preferences = Preferences();
        OpenFileDialog dialog(this, request.scheme.value_or(document_.EffectiveLanguage()), {},
                              preferences.favoriteSchemes, preferences.schemeExtensions);
        dialog.SetDirectory(path);
        path = dialog.Choose().value_or(wxString{});
    }
    // Forwarded requests ask before Load, so the source needs protection here too.
    const auto sourceGuard = document_.ProtectLoadSource(path);
    // TRANSLATORS: wxnotepad save/discard confirmation for original WM_COPYDATA replacement; %s is the document name.
    if (!path.empty() && ConfirmDiscardChanges(_("Save changes to %s before opening another file?")))
        status = OpenWindowRequest(request, path);
    // Original WM_COPYDATA jumps even when Save/Discard/Open was cancelled.
    if (request.initialLocation) GoToInitialLocation(*editor_, *request.initialLocation);
    if (status == OpenStatus::Opened && request.search)
        ApplyStartupSearch(*request.search, request.initialLocation.has_value());
    // Original WM_COPYDATA consumes Current even when its requested load fails
    // or is cancelled. The persistent Settings2 default remains independent.
    document_.SetReadOnlyOnNextLoad(false);
    return status;
}

OpenStatus EditorFrame::OpenWindowRequest(const WindowRequest& request, const wxString& path) {
    bool newlyCreated = false;
    if (request.ordinaryFile && !wxFileExists(path) && !wxDirExists(path)) {
        const auto target = document_.CapturePromptTarget();
        const auto creation = ConfirmCreateMissingFile(this, path, request.quietCreate);
        if (creation != MissingFileResult::Created)
            return creation == MissingFileResult::Failed ? OpenStatus::Failed : OpenStatus::Cancelled;
        // The earlier discard decision cannot cover edits made in the create dialog.
        if (target != document_.CapturePromptTarget()) return OpenStatus::Cancelled;
        newlyCreated = true;
    }
    auto result = OpenRequestedDocument(request, path, newlyCreated);
    if (result.status == OpenStatus::Opened) {
        result.error = ApplyStartupFormat(request);
        if (!result.error.empty())
            result.status = OpenStatus::Failed;
        else if (request.titleExcerpt && !request.titleExcerpt->empty())
            SetStartupTitleExcerpt(*request.titleExcerpt);
    }
    if (result.status == OpenStatus::Failed)
        // TRANSLATORS: wxnotepad title for failure to load the requested file received by IPC.
        wxMessageBox(result.error, _("Could not open file"), wxOK | wxICON_ERROR, this);
    return result.status;
}

namespace {
wxString ApplyRequestedEncoding(DocumentSession& document, EncodingChoice encoding) {
    // Startup uses no confirmation callback. SelectEncoding also returns
    // false when the requested format is already active.
    if (document.CurrentEncoding() == encoding || document.SelectEncoding(encoding)) return {};
    // TRANSLATORS: The file or clipboard text was loaded but the requested output encoding could not be applied.
    return _("Could not apply the requested document encoding.");
}
} // namespace

wxString EditorFrame::ApplyStartupFormat(const WindowRequest& request) {
    wxString error;
    if (request.currentEncoding) error = ApplyRequestedEncoding(document_, *request.currentEncoding);
    if (error.empty() && request.eol && !ConvertLineEndings(*request.eol))
        // TRANSLATORS: A startup or forwarded request failed to change the document line endings.
        error = _("Could not convert the line endings.");
    UpdateDocumentState();
    UpdateWindowUI(wxUPDATE_UI_RECURSE);
    return error;
}

bool EditorFrame::OpenInNewWindow() {
    const auto& preferences = Preferences();
    if (preferences.saveBeforeRunningTools && !ConfirmDiscardChanges(_("Save changes to %s before running tools?")))
        return false;
    if (LaunchWindow(true)) return true;
    wxMessageBox(_("Could not open the document in a new window."), _("Open in New Window failed"), wxOK | wxICON_ERROR,
                 this);
    return false;
}

bool EditorFrame::Restart() {
    const auto& preferences = Preferences();
    if (preferences.saveBeforeRunningTools && !ConfirmDiscardChanges(_("Save changes to %s before restarting?")))
        return false;
    // Finish all parent settings writes before the child reads its startup INI.
    SaveSettings(false);
    if (!LaunchWindow(true)) {
        wxMessageBox(_("Could not restart wxnotepad."), _("Restart failed"), wxOK | wxICON_ERROR, this);
        return false;
    }
    fileChangeMonitor_.Stop();
    Destroy();
    return true;
}

#ifdef __WXMSW__
bool EditorFrame::RunAsAdministrator() {
    if (WindowsElevation::IsElevated()) return false;
    // Original manual RelaunchElevated always uses FileSave(Ask), independent
    // of SaveBeforeRunningTools. Discard leaves the dirty original alive.
    if (!ConfirmDiscardChanges(_("Save changes to %s before restarting?"))) return false;
    SaveSettings(false);
    // Approved #332 correction: after Save As, hand off the successfully saved
    // current path. The pinned original snapshots the old path before asking.
    if (!LaunchWindow(true, true)) return false;
    if (!document_.IsModified()) {
        fileChangeMonitor_.Stop();
        Destroy();
    }
    return true;
}
#endif

OpenResult EditorFrame::OpenRequestedDocument(const WindowRequest& request, const wxString& path, bool newlyCreated,
                                              std::optional<SyntaxLanguage> schemeAlias) {
    return OpenRestartDocument(path, request.encoding, request.scheme, request.readOnly, request.line, request.column,
                               {request.LoadSource(newlyCreated), request.changeNotify, schemeAlias});
}

OpenResult EditorFrame::OpenRestartDocument(const wxString& path, std::optional<EncodingChoice> encoding,
                                            std::optional<SyntaxLanguage> language, bool readOnly,
                                            Scintilla::Position line, Scintilla::Position column,
                                            const RestartDocumentOptions& options) {
    if (readOnly) document_.SetReadOnlyOnNextLoad(true);
    const auto previousLanguage = document_.EffectiveLanguage();
    // Original Unicode/ANSI switches apply after automatic loading. Legacy -e
    // selects source decoding, including the native OEM encoding identity.
    const bool explicitSource = !std::holds_alternative<std::monostate>(options.source);
    const bool selectAfterLoad =
        encoding && (explicitSource ||
                     (!encoding->systemOem &&
                      (encoding->systemDefault || encoding->encoding == FileEncoding::Utf8 ||
                       encoding->encoding == FileEncoding::Utf16Le || encoding->encoding == FileEncoding::Utf16Be)));
    const DocumentLoad::SourceDecoding decoding = explicitSource ? options.source
                                                  : !selectAfterLoad && encoding
                                                      ? DocumentLoad::SourceDecoding(*encoding)
                                                      : DocumentLoad::SourceDecoding{};
    const auto result = path.empty() ? OpenResult{OpenStatus::Opened, {}}
                                     : LoadFile(DocumentLoad::Open{path, decoding}, options.changeNotify);
    if (result.status != OpenStatus::Opened) return result;
    // Original GetRelaunchParameters also emits -s for CSV, so public named
    // selection, IPC replacement and internal restart all use named sniffing.
    const auto restoreScheme = [&] {
        if (options.schemeAlias && previousLanguage == *options.schemeAlias)
            ChooseLanguage(*options.schemeAlias);
        else if (language)
            ChooseLanguage(*language, true);
    };
    // An empty file's scheme can set a default encoding. Apply that default
    // before restoring a Save format passed separately from the disk source.
    const bool schemeFirst = explicitSource && encoding && !editor_->Send(Scintilla::Message::GetLength);
    if (schemeFirst) restoreScheme();
    if (selectAfterLoad) {
        const auto error = ApplyRequestedEncoding(document_, *encoding);
        if (!error.empty()) return {OpenStatus::Failed, error};
    }
    if (!schemeFirst) restoreScheme();
    if (line > 0 && column > 0) {
        const auto position =
            editor_->Send(Scintilla::Message::FindColumn, static_cast<uintptr_t>(line - 1), column - 1);
        editor_->Send(Scintilla::Message::GotoPos, static_cast<uintptr_t>(position));
        editor_->Send(Scintilla::Message::ScrollCaret);
    }
    if (readOnly && !path.empty()) editor_->Send(Scintilla::Message::SetReadOnly, 1);
    UpdateDocumentState();
    UpdateWindowUI(wxUPDATE_UI_RECURSE);
    return result;
}

void EditorFrame::SetStartupTitleExcerpt(const wxString& excerpt) {
    titleExcerpt_ = BoundStartupTitleExcerpt(excerpt);
    UpdateDocumentState();
    UpdateWindowUI(wxUPDATE_UI_RECURSE);
}

bool EditorFrame::LaunchWindow(bool currentFile, bool elevated) {
    const auto& path = document_.Path();
    wxRect normal(wxPoint(0, 0), normalWindowPosition_.normal.GetSize());
#ifdef __WXMSW__
    // Original Notepad4::GetRelaunchParameters(NewWindow | EmptyWindow).
    const int cascadeOffsetPixels = elevated ? 0 : 10;
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    if (!GetWindowPlacement(static_cast<HWND>(GetHandle()), &placement)) return false;
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfo(MonitorFromRect(&placement.rcNormalPosition, MONITOR_DEFAULTTONEAREST), &monitor)) return false;
    const auto& rectangle = placement.rcNormalPosition;
    normal = wxRect(rectangle.left + cascadeOffsetPixels, rectangle.top + cascadeOffsetPixels,
                    rectangle.right - rectangle.left, rectangle.bottom - rectangle.top);
    if (normal.GetX() + normal.GetWidth() > monitor.rcWork.right ||
        normal.GetY() + normal.GetHeight() > monitor.rcWork.bottom)
        normal.SetPosition(wxPoint(monitor.rcMonitor.left, monitor.rcMonitor.top));
#endif
    const wxString executable = wxStandardPaths::Get().GetExecutablePath();
    const wxString position = wxString::Format("%d,%d,%d,%d,%d", normal.GetX(), normal.GetY(), normal.GetWidth(),
                                               normal.GetHeight(), IsMaximized());
    std::vector<wxString> arguments{executable,
                                    "-n",
                                    "--window-position",
                                    position,
                                    "--startup-color-mode",
                                    wxString::Format("%d", std::to_underlying(Preferences().colorMode))};
    if (settings_) {
        arguments.emplace_back("--config");
        arguments.push_back(settings_->Path());
    }
    if (currentFile && !path.empty()) {
        if (editor_->Send(Scintilla::Message::GetReadOnly)) arguments.emplace_back("--read-only");
        arguments.emplace_back("--startup-encoding");
        auto encoding = document_.CurrentEncoding();
        const auto source = document_.DiskSourceEncoding();
        const bool separateSource =
            source && (IsSevenBitFileEncoding(encoding.encoding) || IsSevenBitFileEncoding(source->encoding));
        // GetRelaunchParameters uses BOM-selecting -utf16le/-utf16be for either
        // UTF-16 form. Keep that original behavior outside the new seven-bit
        // handoff, which restores the exact current Save format after loading.
        if (!separateSource &&
            (encoding.encoding == FileEncoding::Utf16Le || encoding.encoding == FileEncoding::Utf16Be))
            encoding.bom = true;
        arguments.push_back(wxString::Format("%d", EncodingSetting(encoding)));
        if (separateSource) {
            // Internal seven-bit handoff keeps the last disk source separate
            // from the selected Save format. Reuse OpenRestartDocument's
            // explicit-source then current-format restoration path.
            arguments.emplace_back("--startup-source-encoding");
            arguments.push_back(wxString::Format("%d", EncodingSetting(*source)));
        }
        arguments.emplace_back("--startup-scheme");
        arguments.push_back(
            wxString::Format("%d", static_cast<int>(std::to_underlying(document_.EffectiveLanguage()))));
        const auto caret = editor_->Send(Scintilla::Message::GetCurrentPos);
        if (caret > 0) {
            const auto line = editor_->Send(Scintilla::Message::LineFromPosition, static_cast<uintptr_t>(caret));
            const auto column = editor_->Send(Scintilla::Message::GetColumn, static_cast<uintptr_t>(caret), line);
            arguments.emplace_back("--startup-caret");
            arguments.push_back(
                wxString::Format("%lld,%lld", static_cast<long long>(line + 1), static_cast<long long>(column + 1)));
        }
        arguments.emplace_back("--startup-file");
        arguments.push_back(path);
    }
    wxString error;
#ifdef __WXMSW__
    if (elevated) {
        const auto result = WindowsElevation::Launch(*this, arguments, launchWorkingDirectory_, error);
        if (result == WindowsElevation::Result::Failed)
            // TRANSLATORS: A UAC launch or elevated child startup failed; original window remains available.
            wxMessageBox(_("Could not restart wxnotepad as administrator. The original window remains open."),
                         // TRANSLATORS: Failure title for Tools / Run as Administrator.
                         _("Run as Administrator failed"), wxOK | wxICON_ERROR, this);
        return result == WindowsElevation::Result::Ready;
    }
#else
    (void)elevated;
#endif
    return NativeLaunch::SpawnArguments(arguments, launchWorkingDirectory_, error);
}
