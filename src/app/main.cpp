#include "app/startup_options.h"
#include "text/ascii_case.h"
#ifdef __WXMSW__
#include "app/windows_system_integration.h"
#endif
#include "app/editor_frame.h"
#include "app/status_fields.h"
#include "app/editor_printing.h"
#include "app/dialogs/document_dialogs.h"
#include <utility>
#include "app/localization.h"
#include "editor/editor_control.h"
#include "document/document_file.h"
#include "editor/title_excerpt.h"
#include "editor/go_to_location.h"
#include "app/process_observer.h"
#include "app/new_window.h"
#include "app/native_launch.h"
#include "app/windows_elevation.h"
#include "app/window_routing.h"
#include "settings/settings_store.h"
#include "diagnostics/trace.h"
#include <wx/wx.h>
#include <wx/filename.h>
#include <wx/stdpaths.h>
#include <memory>
#include <limits>
#include <array>
#include <cwchar>
#include <algorithm>
#include <vector>
#ifdef __WXGTK__
#include <gtk/gtk.h>
#include <gdk/gdkwayland.h>
#endif

namespace {
std::optional<SyntaxLanguage> StartupScheme(const wxString& name, const SyntaxExtensions& extensions) {
    // Original Style_SetLexerFromName: extension first, then a scheme-name
    // prefix of at least three characters. An unmatched name keeps detection.
    const auto lowerName = LowerAscii(name);
    for (const auto& definition : SyntaxCatalog()) {
        if (definition.language != SyntaxSettingsLanguage(definition.language)) continue;
        for (const auto& extension : SyntaxExtensionList(definition.language, extensions)) {
            if (LowerAscii(extension).CmpNoCase(lowerName) == 0) return definition.language;
        }
    }
    if (name.length() >= 3) {
        for (const auto& definition : SyntaxCatalog()) {
            if (LowerAscii(wxString::FromUTF8(SyntaxSettingsSection(definition.language))).StartsWith(lowerName))
                return SyntaxSettingsLanguage(definition.language);
        }
    }
    return std::nullopt;
}

wxString StartupHelp() {
    // TRANSLATORS: New wxnotepad command-line help. Keep literal switches -e, -s, -g, -G, -ro, -? and
    // encoding aliases ANSI/OEM unchanged; bracketed operands describe user-supplied values.
    wxString text = _("Usage: wxnotepad [options] [file]\n\n"
                      "-e encoding  Source encoding (original aliases, including ANSI and OEM).\n"
                      "-s scheme  Syntax scheme extension or name.\n"
                      "-g line[,character[,bytes]]  Character position; an odd third value counts bytes.\n"
                      "-G line[,column[,tab-width]]  Display column; optional tab width (maximum 256).\n"
                      "-ro  Read-only editing mode; disk permissions stay unchanged.\n"
                      "-?  Show this help.\n\n"
                      "Positions are one-based. A negative line jumps to the end; a negative column counts characters "
                      "without expanding tabs.");
    // TRANSLATORS: Startup title and syntax aliases. Keep -t, -d, -h and -x unchanged.
    text += "\n\n" + _("-t excerpt  Temporary window title excerpt (up to 127 UTF-16 units).\n"
                       "-d  Text File scheme.\n-h  HTML scheme.\n-x  XML scheme.");
    // TRANSLATORS: Public current-format flags, applied after source decoding. Keep switches and suffixes literal.
    text += "\n\n" + _("-a, -ansi, -mbcs  Set current ANSI encoding.\n"
                       "-w, -unicode, -utf16  Set current UTF-16LE encoding with BOM.\n"
                       "Unicode/UTF16 accept LE or BE and BOM, SIG or SIGNATURE suffixes, with optional hyphens.\n"
                       "-utf8  Set current UTF-8; append BOM, SIG or SIGNATURE to include a BOM.\n"
                       "UTF spellings accept optional hyphens, for example -utf-16-be-signature.\n"
                       "-cr, -lf, -crlf, -cr-lf  Convert line endings.");
    // TRANSLATORS: New wxnotepad help for original LoadFlags; keep -n, -ns, -r and -rs unchanged.
    text += "\n\n" + _("-n  Always open a new window.\n"
                       "-ns  Match an existing window only for the same file.\n"
                       "-r  Reuse an available window.\n"
                       "-rs  Reuse without a file; otherwise match only the same file.");
    // TRANSLATORS: Original one-shot clipboard startup; keep -c unchanged.
    text += "\n\n" + _("-c  Import clipboard text once after opening the optional file, in a new window.");
    // TRANSLATORS: Original continuous clipboard mode; keep -b and Wayland unchanged.
    text += "\n" + _("-b  Capture subsequent clipboard text in a new Paste Board window (Windows and X11).\n"
                     "Continuous capture is unavailable on Wayland; ordinary Paste remains available.");
    // TRANSLATORS: Original startup search options; keep all literal switches unchanged.
    text += "\n\n" + _("-m text  Find text after loading and any position jump.\n"
                       "-mr pattern  Find a regular expression.\n"
                       "-mb text  Find text with backslash escapes.\n"
                       "-m-, -mr-, -mb-  Search upward; without a position jump, start at the end.");
    // TRANSLATORS: Public five-field position argument. Keep -pos and field punctuation unchanged.
    text += "\n" + _("-pos x,y,width,height,maximized  Normal outer window rectangle and maximized state (0 or 1).");
    // TRANSLATORS: Advanced startup placement grammar; keep switches and single-letter suffixes literal.
    text += "\n" + _("-p0, -po  System default window placement.\n"
                     "-pd, -ps  Default right layout; append l for the left layout.\n"
                     "-pf  Fill the work area. -pl, -pr, -pt, -pb  Align to a half of the work area.\n"
                     "Append m for fixed margins. Combine f/l/r/t/b/m from left to right; later alignment wins.\n"
                     "Suffixes accept -p or -pos and an optional colon. Numeric arguments accept -pos, -pos: or -p:.");
#ifdef __WXGTK__
    // TRANSLATORS: Wayland cannot export or apply global window coordinates.
    text += "\n" + _("Wayland applies size and maximized state; coordinates and default positioning are unavailable.");
#endif
    // TRANSLATORS: Original temporary start-in-tray switch; keep -i unchanged.
    text += "\n" + _("-i  Start a separate instance in the tray when available; keep the saved tray preference.");
    // TRANSLATORS: Original temporary topmost switches; keep -o, -o0, -o- and -oo unchanged.
    text += "\n\n" + _("-o  Always On Top for this launch.\n-o0, -o-, -oo  Disable Always On Top for this launch.");
    // TRANSLATORS: Original quiet-create and file-monitoring switches; keep -q, -l, -l0, -l- and -lo unchanged.
    text += "\n\n" + _("-q  Create a missing file without asking.\n"
                       "-l  Enable automatic file reloading.\n"
                       "-l0, -l-, -lo  Disable file change notifications.");
#ifdef __WXMSW__
    // TRANSLATORS: New wxnotepad help; /option, -option and --option show literal option-prefix spellings.
    text += "\n\n" + _("Windows: /option, -option and --option.");
    // TRANSLATORS: Windows replacement printing; preserve /z, /p, /pt and the executable name.
    text += "\n\n" + _("Windows Notepad replacement:\n"
                       "/z <notepad.exe> /p <file>\n"
                       "/z <notepad.exe> /pt <file> <printer> [<metadata1> <metadata2>]\n"
                       "Prints an existing readable file in a separate window. /pt accepts two or four arguments; "
                       "in the four-argument form the final two are ignored and may be empty.");
#else
    // TRANSLATORS: New wxnotepad help; -option and --option are option spellings, / is the literal path prefix.
    text += "\n\n" + _("Linux: -option and --option; / starts an absolute file path.");
#endif
    // TRANSLATORS: New wxnotepad help; preserve the literal option terminators - and --.
    text += "\n" + _("Use - or -- to end options and open the remaining single file path.");
    // TRANSLATORS: Multi-file help; keep + file1 file2 ..., [Settings2] MultiFileArg=1, - and -- literal.
    text += "\n\n" + _("+ file1 file2 ...  Open up to 32 files (additional paths are ignored).\n"
                       "[Settings2] MultiFileArg=1 uses this mode by default; - or -- forces one path.\n"
                       "Multiple files always open in separate new windows; preceding options apply to every file.");
    return text;
}
} // namespace

class NotepadApp final : public wxApp {
    std::unique_ptr<SettingsStore> settings_;
    std::unique_ptr<ProcessObserver> observer_;
    std::unique_ptr<WindowRouting> routing_;
    NativeLaunch::StartupClipboardCapture startupClipboardCapture_;
    std::optional<int> startupExitCode_;
    wxString desktopStartupId_;
    wxString waylandActivationToken_;

    bool ShowStartupMessage(const StartupOptions& options) {
#ifdef __WXMSW__
        if (options.invalidPrintArguments) {
            // TRANSLATORS: Windows replacement print syntax; preserve /pt and both placeholder arguments.
            wxMessageBox(_("Use /pt <file> <printer> with two or four arguments."), _("Command Line Error"),
                         wxOK | wxICON_ERROR);
            startupExitCode_ = 2;
            return true;
        }
        if (!options.startupPrinter.empty() && !EditorPrinting::IsPrinterAvailable(options.startupPrinter)) {
            // TRANSLATORS: Windows startup printing error; %s is the exact requested print queue name.
            wxMessageBox(wxString::Format(_("The printer \"%s\" is not available."), options.startupPrinter),
                         _("Print"), wxOK | wxICON_ERROR);
            startupExitCode_ = 2;
            return true;
        }
#endif
        if (!options.missingParameter.empty()) {
            // TRANSLATORS: New wxnotepad missing-operand error; %s is the literal option token, such as /s or -e.
            wxMessageBox(wxString::Format(_("Option \"%s\" requires a parameter."), options.missingParameter),
                         // TRANSLATORS: New wxnotepad title for an invalid command-line option operand.
                         _("Command Line Error"), wxOK | wxICON_ERROR);
            startupExitCode_ = 2;
            return true;
        }
        if (options.unsupportedSourceCodePage.has_value()) {
            wxMessageBox(
                wxString::Format(
                    // TRANSLATORS: New wxnotepad unsupported-source-encoding error; %u is its numeric code page.
                    _("The selected encoding (code page %u) is not migrated. The document was not changed."),
                    *options.unsupportedSourceCodePage),
                // TRANSLATORS: wxnotepad title for failure to load the requested file.
                _("Could not open file"), wxOK | wxICON_ERROR);
            startupExitCode_ = 2;
            return true;
        }
        if (options.help) {
            // TRANSLATORS: New wxnotepad title for the delivered command-line help.
            wxMessageBox(StartupHelp(), _("Command Line Help"), wxOK | wxICON_INFORMATION);
            startupExitCode_ = 0;
            return true;
        }
        return false;
    }

    void LaunchStartupFiles(const StartupOptions& options) {
        // Original RelaunchMultiInst preserves preceding options, then
        // appends /n - for each target, overriding even explicit /rs.
        // argv spawning preserves the caller's cwd and never adds a shell.
        std::vector<wxString> arguments{wxStandardPaths::Get().GetExecutablePath()};
        for (int i = 1; i < options.fileArgumentsBegin; ++i) {
            // A title or search operand can itself be the literal "--observe".
            if (std::ranges::contains(options.observationSwitches, i)) {
                ++i; // Each child uses the inherited observation root.
                continue;
            }
            arguments.emplace_back(argv[i]);
        }
        arguments.emplace_back("-n");
        arguments.emplace_back("-");
        startupExitCode_ = 0;
#ifdef __WXGTK__
        if (options.clipboardImport && GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default()) &&
            !startupClipboardCapture_.CreateGroup()) {
            wxMessageBox(startupClipboardCapture_.Error(), _("Clipboard Error"), wxOK | wxICON_ERROR);
            startupExitCode_ = 2;
            return;
        }
#endif
        for (const auto& file : options.files) {
            auto childArguments = arguments;
            childArguments.push_back(file);
            wxString error;
            if (!NativeLaunch::SpawnArguments(childArguments, wxGetCwd(), error,
                                              startupClipboardCapture_.Descriptor())) {
                wxMessageBox(error, _("Could not open file"), wxOK | wxICON_ERROR);
                startupExitCode_ = 2;
            }
        }
    }

    bool CheckStartupClipboardCapture(EditorFrame* frame) {
        if (startupClipboardCapture_.Error().empty()) return true;
        startupClipboardCapture_.Complete();
        wxMessageBox(startupClipboardCapture_.Error(), _("Clipboard Error"), wxOK | wxICON_ERROR, frame);
        startupExitCode_ = 2;
        return false;
    }

    bool AcquireStartupClipboardCapture(EditorFrame* frame) {
        return startupClipboardCapture_.Acquire() || CheckStartupClipboardCapture(frame);
    }

    enum class StartupLoad { Load, Created, Skip, Cancelled, Failed };
    StartupLoad PrepareMissingStartupFile(EditorFrame& frame, const StartupOptions& options, const wxString& path) {
        const auto result = ConfirmCreateMissingFile(&frame, path, options.request.quietCreate);
        if (result == MissingFileResult::Cancelled) {
            frame.Destroy();
            startupExitCode_ = 0;
            return StartupLoad::Cancelled;
        }
        if (result == MissingFileResult::Failed) return StartupLoad::Failed;
        return result == MissingFileResult::Created ? StartupLoad::Created : StartupLoad::Skip;
    }

    StartupLoad PrepareStartupFile(EditorFrame& frame, StartupOptions& options) {
#ifdef __WXMSW__
        // Printing reads its exact existing target; it never offers file creation or a chooser.
        if (options.startupPrint) return StartupLoad::Load;
#endif
        bool skipLoad = options.request.startup.empty();
        if (!options.request.ordinaryFile || options.request.startup.empty())
            return skipLoad ? StartupLoad::Skip : StartupLoad::Load;
        const bool groupedClipboard = startupClipboardCapture_.Descriptor() >= 0;
        // As in the original, present the owned editor before a startup
        // file confirmation. Internal relaunch failures keep their contract.
        if (!groupedClipboard) {
            if (options.startInTray)
                frame.ShowWithoutActivating();
            else
                frame.Show();
        }
        const wxFileName path(options.request.startup);
        const bool directory = wxFileName::DirExists(path.GetFullPath());
        const bool missing = !directory && !path.FileExists();
        // Only grouped Wayland clipboard children defer ordinary file
        // presentation so their actual file loads can run independently.
        if (groupedClipboard && (directory || missing)) {
            if (!AcquireStartupClipboardCapture(&frame)) return StartupLoad::Failed;
            if (options.startInTray)
                frame.ShowWithoutActivating();
            else
                frame.Show();
        }
        if (directory) {
            // Original startup opens its file chooser in a directory target.
            OpenFileDialog dialog(&frame, options.request.scheme.value_or(SyntaxLanguage::PlainText), {},
                                  settings_->values.favoriteSchemes, settings_->values.schemeExtensions);
            dialog.SetDirectory(path.GetFullPath());
            if (const auto chosen = dialog.Choose())
                options.request.startup = *chosen;
            else
                skipLoad = true;
        } else if (missing)
            return PrepareMissingStartupFile(frame, options, path.GetFullPath());
        return skipLoad ? StartupLoad::Skip : StartupLoad::Load;
    }

    bool OpenInitialFrame(StartupOptions& options) {
        const auto placement = !options.advancedWindowPosition ? InitialWindowPlacement::Saved
                               : IsSystemDefaultWindowPosition(*options.advancedWindowPosition)
                                   ? InitialWindowPlacement::SystemDefault
                                   : InitialWindowPlacement::Advanced;
        auto* frame = new EditorFrame(settings_.get(), options.alwaysOnTop, options.startInTray, placement);
        if (options.advancedWindowPosition && !ApplyAdvancedWindowPosition(*frame, *options.advancedWindowPosition))
            return false;
        if (options.windowPosition &&
            !(options.publicWindowPosition ? ApplyPublicWindowPosition(*frame, *options.windowPosition)
                                           : ApplyInitialWindowPosition(*frame, *options.windowPosition)))
            return false;
        const auto startupFeedback =
            frame->GetStatusBar() ? frame->GetStatusBar()->GetStatusText(StatusField::Feedback) : wxString{};
        const auto load = PrepareStartupFile(*frame, options);
        if (!CheckStartupClipboardCapture(frame)) return false;
        if (load == StartupLoad::Cancelled) return true;
        bool opened = false;
        if (load == StartupLoad::Load || load == StartupLoad::Created) {
            const auto result = frame->OpenRequestedDocument(options.request, options.request.startup,
                                                             load == StartupLoad::Created, options.schemeAlias);
            if (!CheckStartupClipboardCapture(frame)) return false;
            opened = result.status == OpenStatus::Opened;
            if (!opened) {
                if (!options.request.ordinaryFile) return false;
                if (result.status == OpenStatus::Failed)
                    // TRANSLATORS: wxnotepad title for failure to load the requested file.
                    wxMessageBox(result.error, _("Could not open file"), wxOK | wxICON_ERROR, frame);
#ifdef __WXMSW__
                if (options.startupPrint) {
                    frame->Destroy();
                    startupExitCode_ = 2;
                    return true;
                }
#endif
            }
        }
        // Opening the initial startup document clears stale document feedback;
        // retain startup placement feedback until a later search or user load.
        if (opened && !startupFeedback.empty() && frame->GetStatusBar() &&
            frame->GetStatusBar()->GetStatusText(StatusField::Feedback).empty())
            frame->SetStatusText(startupFeedback, StatusField::Feedback);
        if (!opened && options.request.scheme)
            frame->OpenRestartDocument({}, std::nullopt, options.request.scheme, false, 0, 0);
        if (options.request.titleExcerpt) frame->SetStartupTitleExcerpt(*options.request.titleExcerpt);
        // Explicit No/fileless startup imports into the blank document. A
        // failed target load keeps the existing clean fallback instead.
        bool importClipboard = options.clipboardImport && (opened || load == StartupLoad::Skip);
#ifdef __WXMSW__
        importClipboard = importClipboard && !options.startupPrint;
#endif
#ifdef __WXGTK__
        if (startupClipboardCapture_.DeferredForDialog()) {
            frame->Hide();
            gdk_display_flush(gdk_display_get_default());
        }
        if (importClipboard && GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default()))
            return CompleteInitialFrameOnActivation(frame, options, opened, importClipboard);
#endif
        return CompleteInitialFrame(frame, options, opened, importClipboard);
    }

#ifdef __WXGTK__
    bool CompleteInitialFrameOnActivation(EditorFrame* frame, const StartupOptions& options, bool opened,
                                          bool importClipboard) {
        if (!AcquireStartupClipboardCapture(frame)) return false;
        // Wayland delivers the clipboard offer only after this surface
        // receives keyboard focus. Start capturing that offer in the
        // activation callback, before another window can take focus.
        auto complete = [this, frame, options = options, opened, importClipboard]() mutable {
            if (!CompleteInitialFrame(frame, options, opened, importClipboard)) {
                startupExitCode_ = 2;
                frame->Destroy();
                ExitMainLoop();
            }
        };
        // A deferred dialog requires a fresh focused offer after answering;
        // its previously shown frame was hidden before acquiring the lock.
        if (!startupClipboardCapture_.DeferredForDialog() && frame->IsActive()) {
            complete();
            return true;
        }
        frame->Bind(wxEVT_ACTIVATE, [complete = std::move(complete), pending = true](wxActivateEvent& event) mutable {
            event.Skip();
            if (event.GetActive() && pending) {
                pending = false;
                complete();
            }
        });
        frame->Show();
        frame->Editor()->SetFocus();
        return true;
    }
#endif

    bool CompleteInitialFrame(EditorFrame* frame, StartupOptions& options, bool opened, bool importClipboard) {
        if (!AcquireStartupClipboardCapture(frame)) return false;
        const auto clipboard =
            importClipboard ? frame->Editor()->ImportStartupClipboard() : StartupClipboardResult::Skipped;
        if (clipboard == StartupClipboardResult::Failed || clipboard == StartupClipboardResult::EditFailed) {
            const auto message = clipboard == StartupClipboardResult::EditFailed
                                     ? _("Could not finish inserting clipboard text.")
                                     : _("Could not read clipboard text. The document was not changed.");
            wxMessageBox(message,
                         // TRANSLATORS: Title for a failed one-shot startup clipboard import.
                         _("Clipboard Error"), wxOK | wxICON_ERROR, frame);
            startupExitCode_ = 2;
            return false;
        }
        const bool imported = clipboard == StartupClipboardResult::Imported;
        if (options.request.initialLocation && (opened || imported))
            GoToInitialLocation(*frame->Editor(), *options.request.initialLocation);
        if (const auto error = frame->ApplyStartupFormat(options.request); !error.empty()) {
            wxMessageBox(error, _("Command Line Error"), wxOK | wxICON_ERROR, frame);
#ifdef __WXMSW__
            // Never print or acknowledge an elevated handoff with the wrong format.
            if (options.startupPrint || !options.elevationReady.empty()) return false;
#endif
        }
        if (options.startInTray)
            frame->ShowWithoutActivating();
        else {
            frame->Show();
            frame->Editor()->SetFocus();
        }
        bool startPasteBoard = options.pasteBoard;
#ifdef __WXMSW__
        startPasteBoard = startPasteBoard && !options.startupPrint;
#endif
        if (startPasteBoard) frame->StartPasteBoard();
        // The pinned original uses a separate "B" window class for /b:
        // ordinary reuse requests must not replace its current document.
        bool receiveOpenRequests = !options.pasteBoard;
#ifdef __WXMSW__
        receiveOpenRequests = receiveOpenRequests && !options.startupPrint;
#endif
        if (receiveOpenRequests) {
            routing_ = std::make_unique<WindowRouting>(*frame);
            if (!routing_->IsOk()) return false;
        }
        if (options.request.search)
            frame->ApplyStartupSearch(*options.request.search, options.request.initialLocation.has_value());
        // An external acceptance fixture can observe independently relaunched
        // processes through the same opt-in shown-application seam.
        if (wxString observationRoot; options.observation.empty() &&
                                      wxGetEnv("WXNOTEPAD_OBSERVE_ROOT", &observationRoot) &&
                                      !observationRoot.empty()) {
            options.observation = wxFileName(observationRoot, wxString::Format("%lu", wxGetProcessId())).GetFullPath();
            if (!wxFileName::Mkdir(options.observation, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL)) return false;
        }
        if (!options.observation.empty()) observer_ = std::make_unique<ProcessObserver>(*frame, options.observation);
        if (options.startInTray) frame->MinimizeToTray();
        startupClipboardCapture_.Complete();
#ifdef __WXMSW__
        if (!WindowsElevation::AcknowledgeReady(options.elevationReady)) return false;
        if (options.startupPrint && opened) {
            frame->CallAfter([this, frame, printer = options.startupPrinter] {
                const auto title = wxFileName(frame->DocumentPath()).GetFullName();
                if (EditorPrinting::PrintStartup(*frame, *frame->Editor(), title, settings_->values.printing, printer))
                    frame->Close();
            });
        }
#endif
        return true;
    }

public:
    bool Initialize(int& count, wxChar** arguments) override {
#ifdef __WXGTK__
        // GDK stashes DESKTOP_STARTUP_ID and unsets it during initialization.
        wxGetEnv("DESKTOP_STARTUP_ID", &desktopStartupId_);
        wxGetEnv("XDG_ACTIVATION_TOKEN", &waylandActivationToken_);
        wxUnsetEnv("XDG_ACTIVATION_TOKEN");
#endif
        return wxApp::Initialize(count, arguments);
    }
    bool OnInit() override {
        WXNOTE_TRACE("process.start");
        // Select this instance's configuration before reading MultiFileArg.
        // The first parse only locates options preceding the file arguments.
        // Reparse with the selected store's actual path-collection policy.
        auto options = ParseStartupOptions(argc, argv, false);
        if (options.configuration) {
            wxFileName configuration(*options.configuration);
#ifdef __WXMSW__
            configuration.MakeAbsolute();
#else
            configuration.Normalize(wxPATH_NORM_TILDE | wxPATH_NORM_ABSOLUTE);
            configuration.Assign(DocumentFiles::AbsoluteDocumentPath(configuration.GetFullPath()));
            if (!configuration.IsAbsolute()) return false;
#endif
            settings_ = std::make_unique<SettingsStore>(configuration.GetFullPath());
        } else
            settings_ = std::make_unique<SettingsStore>();
        options = ParseStartupOptions(argc, argv, settings_->values.multiFileArg);
#ifdef __WXMSW__
        if (options.startupPrint && options.request.startup.empty() && options.missingParameter.empty() &&
            !options.unsupportedSourceCodePage.has_value())
            options.missingParameter = "/p";
#endif
        bool parseFeedback = options.unsupportedSourceCodePage.has_value() || !options.missingParameter.empty();
#ifdef __WXMSW__
        parseFeedback = parseFeedback || options.invalidPrintArguments;
#endif
        if (!options.valid && !parseFeedback) return false;
#ifdef __WXMSW__
        WindowsSystemIntegration::Initialize(settings_->Path());
#endif
        AppLocalization::Initialize(settings_->values.uiLanguage);
        if (ShowStartupMessage(options)) return true;
        if (options.files.size() > 1) {
            LaunchStartupFiles(options);
            return true;
        }
        if (options.colorMode) settings_->values.colorMode = *options.colorMode;
        SetAppearance(Appearance::System);
        options.request.startupId = WindowRouting::StartupId(desktopStartupId_, waylandActivationToken_);
        WindowRouting::SetStartupId(options.request.startupId);
        desktopStartupId_.clear();
        waylandActivationToken_.clear();
        if (!options.request.startup.empty()) {
            const auto path = DocumentFiles::AbsoluteDocumentPath(options.request.startup);
            if (path.empty()) return false;
            options.request.startup = path;
        }
        if (!options.schemeName.empty())
            options.request.scheme = StartupScheme(options.schemeName, settings_->values.schemeExtensions);
        const auto [reuse, single] =
            options.routing.value_or(std::pair{settings_->values.reuseWindow, settings_->values.singleFileInstance});
        // Pinned ActivatePrevInst gives /c and /i independent editor processes.
        const auto routed =
#ifdef __WXMSW__
            !options.elevationReady.empty() || options.startupPrint ||
#endif
                    options.clipboardImport || options.pasteBoard || options.startInTray
                ? WindowRouting::Result::NewWindow
                : WindowRouting::Route(options.request, reuse, single);
        if (routed != WindowRouting::Result::NewWindow) {
            startupExitCode_ = routed == WindowRouting::Result::Handled ? 0 : 2;
            return true;
        }
        return OpenInitialFrame(options);
    }
    int OnRun() override {
        const int result = startupExitCode_.has_value() ? *startupExitCode_ : wxApp::OnRun();
        return startupExitCode_.value_or(result);
    }
#ifdef WXNOTEPAD_DIAGNOSTICS
    int OnExit() override {
        const int result = wxApp::OnExit();
        WXNOTE_TRACE("application.exit", "\tstatus=%d", result);
        return result;
    }
#endif
};

wxIMPLEMENT_APP(NotepadApp);
