#pragma once
#include <wx/app.h>
#include <wx/cmndata.h>
#include <wx/filefn.h>

#include <wx/frame.h>
#include <array>
#include <memory>
#include <set>
#include <vector>
#include "document/document_session.h"
#include "search/search_session.h"
#include "editor/indentation_settings.h"
#include "settings/original_settings.h"
#include "editor/align_lines.h"
#include "app/file_change_monitor.h"
#include "app/window_tray.h"
#include "app/word_wrap_state.h"
#include "app/status_fields.h"
#include "settings/window_position.h"

class EditorControl;
enum class EditorStateChange : uint8_t;
class FindReplaceDialog;
namespace Feedback {
struct Message;
}
class SettingsStore;
class MessageLayout;
class PasteBoard;
enum class ExpressionScope;
class wxMenu;
struct WindowRequest;
struct StartupSearch;
struct RestartDocumentOptions {
    DocumentLoad::SourceDecoding source;
    std::optional<bool> changeNotify;
    std::optional<SyntaxLanguage> schemeAlias;
};
#ifdef __WXMSW__
class ExplorerSelections;
#endif

enum class InitialWindowPlacement { Saved, SystemDefault, Advanced };

class EditorFrame final : public wxFrame {
public:
    explicit EditorFrame(SettingsStore* settings = nullptr, std::optional<bool> alwaysOnTopOverride = std::nullopt,
                         bool startInTray = false, InitialWindowPlacement placement = InitialWindowPlacement::Saved);
    ~EditorFrame() override;
    void StartPasteBoard();
    void Iconize(bool iconize = true) override;
    void RestoreFromTray(bool activate = true);
    void MinimizeToTray();
#ifdef __WXMSW__
    bool MSWTranslateMessage(WXMSG* message) override;
    WXLRESULT MSWWindowProc(WXUINT message, WXWPARAM wParam, WXLPARAM lParam) override;
    bool Destroy() override;
#endif
    EditorControl* Editor() const { return editor_; }
    const wxString& DocumentPath() const { return document_.Path(); }
    SaveResult Save(const EncodingLossDecision& decideLoss = {}, SaveTimeMode timeMode = SaveTimeMode::Current);
    SaveResult SaveAs(const std::optional<wxString>& destination, const EncodingLossDecision& decideLoss = {},
                      SaveFileType fileType = SaveType::CurrentScheme, SaveTimeMode timeMode = SaveTimeMode::Current);
    SaveResult SaveAs();
    SaveResult SaveCopy(const std::optional<wxString>& destination, const EncodingLossDecision& decideLoss = {});
    SaveResult SaveCopy();
    SaveResult SaveFirst(const std::optional<wxString>& destination, const EncodingLossDecision& decideLoss = {},
                         SaveFileType fileType = SaveType::CurrentScheme,
                         SaveTimeMode timeMode = SaveTimeMode::Current);
    bool UpdateFileTime();
    OpenResult Open(const std::optional<wxString>& source, std::optional<FileEncoding> encoding = std::nullopt);
    OpenResult Open();
    OpenResult OpenAs(FileEncoding encoding);
    OpenResult Revert();
    OpenResult ReloadWithEncoding();
    OpenResult ReloadWithFileVariables();
    OpenResult ReloadAsUtf8();
    OpenResult ReloadCurrentFile(bool followEnd = false);
    bool DocumentHasUtf8Bom() const { return document_.HasUtf8Bom(); }
    FileEncoding DocumentEncoding() const { return document_.Encoding(); }
    bool DocumentHasBom() const { return document_.HasBom(); }
    bool DocumentIsModified() const { return document_.IsModified(); }
    std::optional<SyntaxLanguage> DocumentLanguageOverride() const { return document_.LanguageOverride(); }
    bool SelectEncoding(EncodingChoice choice);
    wxString ApplyStartupFormat(const WindowRequest& request);
    bool NewDocument();
    void ShowRecentFiles();
    void SetFileWatchingOptions(const FileWatchingOptions& options);
    const FileWatchingOptions& FileWatching() const { return fileWatchingOptions_; }
    bool NewWindow();
    bool OpenInNewWindow();
    bool OpenSelection(bool containingFolder = false);
    bool OpenContainingFolder();
    bool ShowFileProperties(wxString& error);
    bool CreateDesktopLink(wxString& error);

    bool Restart();
#ifdef __WXMSW__
    bool RunAsAdministrator();
#endif
    void RememberInitialWindowPosition(bool maximized);
    bool InitialWindowPositionPending() const;
    OpenStatus ReceiveWindowRequest(const WindowRequest& request);
    bool ExecuteDocument();
    bool OpenDocumentWith();
    void ApplyStartupSearch(const StartupSearch& request, bool jumped);
    OpenResult OpenRequestedDocument(const WindowRequest& request, const wxString& path, bool newlyCreated,
                                     std::optional<SyntaxLanguage> schemeAlias = std::nullopt);
    OpenResult OpenRestartDocument(const wxString& path, std::optional<EncodingChoice> encoding,
                                   std::optional<SyntaxLanguage> language, bool readOnly, Scintilla::Position line,
                                   Scintilla::Position column, const RestartDocumentOptions& options = {});
    void SetStartupTitleExcerpt(const wxString& excerpt);

private:
    enum class SaveAction { Current, First, As, Copy };
    SaveResult FinishSave(SaveResult result, SaveAction action);
    OriginalSettings& Preferences() { return preferences_; }
    const OriginalSettings& Preferences() const { return preferences_; }
    EditorControl* CreateInitialEditor();
#ifdef __WXMSW__
    void MSWGetCreateWindowCoords(const wxPoint& position, const wxSize& size, int& x, int& y, int& width,
                                  int& height) const override;
#endif
    OpenStatus OpenWindowRequest(const WindowRequest& request, const wxString& path);
    void AppendRoutingOption(wxMenu* menu, const wxString& label, bool reuse);
    void AppendWindowOptions(wxMenu* view);
    void AppendEscapeFunctionOptions(wxMenu* view);
    int AppendFileModeCommands(wxMenu* file);
    void BindFileCommands(int readOnly);
    bool HandleEditingCommandKey(const wxKeyEvent& event);
    void BindInitialWindowEvents(bool startInTray);
    void BindInitialShowEvent(bool startInTray);
    void InitializeColorMode(const OriginalSettings& preferences);
    void RestoreEditorPreferences(const OriginalSettings& preferences);
    void BindDocumentEvents();
    bool systemDefaultPosition_;
#ifdef __WXGTK__
    bool creatingNativeFrame_ = true;
#endif
    SettingsStore* settings_;
    std::unique_ptr<OriginalSettings> memoryPreferences_;
    OriginalSettings& preferences_;
    EditorControl* editor_;
    const wxString launchWorkingDirectory_ = wxGetCwd();
    WindowPosition normalWindowPosition_{GetRect()};
    bool pendingMaximize_ = false;
    std::optional<wxRect> pendingDefaultPosition_;
#ifdef __WXGTK__
    struct InitialWindowRectangle {
        wxRect rectangle;
        int sizeFlags;
        bool requested = false;
    };
    std::optional<InitialWindowRectangle> initialWindowRectangle_;
    unsigned long initialWindowPositionHandler_ = 0;
    void InitializeInitialWindowPosition();
    void ApplyInitialWindowRectangle(bool configured);
    void FinishInitialWindowPosition();
    void DoSetSize(int x, int y, int width, int height, int sizeFlags = wxSIZE_AUTO) override;
#endif
    void ApplyPendingWindowPosition();
    enum class PositionCapture { Requested, Native };
    WindowPosition CaptureNormalWindowPosition(PositionCapture capture = PositionCapture::Requested);
    void RestoreWindowPosition();
    void DefaultWindowPosition();
    void CopyWindowPosition();
    void AppendWindowPositionCommands(wxMenu* menu);
    void AppendCopyWindowPosition(wxMenu* menu);
    std::optional<bool> alwaysOnTopOverride_;
    bool FullScreenActive() const;
    void SetFullScreen(bool active);
    void HandleFullScreenKey(int modifiers);
    bool SupportsAlwaysOnTop() const;
    bool AlwaysOnTopActive() const;
    void ApplyAlwaysOnTop();
    void ToggleAlwaysOnTop();
    bool SupportsWindowTransparency() const;
    void ApplyWindowTransparency(bool active);
    void ToggleWindowTransparency(TransparentMode mode);
    bool transparencyFailed_ = false;
    bool HandleEscapeKey(int modifiers);
    void ExitApplication();
    std::unique_ptr<PasteBoard> pasteBoard_;
    friend class WindowTray;
    WindowTray tray_{*this};
    bool explicitExit_ = false;
#ifdef __WXMSW__
    struct FullScreenPlacement;
    std::unique_ptr<FullScreenPlacement> fullScreenPlacement_;
    void RefreshFullScreen();
#endif
    std::unique_ptr<MessageLayout> messageLayout_;
    wxPrintData printerData_;
    IndentationSettings indentation_;
    WordWrapState wordWrap_;
    DocumentSession document_;
    FileWatchingOptions fileWatchingOptions_;
    FileChangeMonitor fileChangeMonitor_;
    int automaticLanguageId_;
    OpenResult ReloadQuickEncoding(QuickReloadEncoding encoding);
    int recentFilesId_;
    int openSelectionId_ = wxID_NONE;
    void AppendOpenTargetCommands(wxMenu* menu);
    bool ShowContainingFolder(const wxString& path);
#ifdef __WXMSW__
    std::unique_ptr<ExplorerSelections> explorerSelections_;
#endif
    int currentBlockFoldId_ = wxID_NONE;
    void AppendRecentFilesCommand(wxMenu* file);
    void RecordRecentFile();
    wxString InitialFileDialogDirectory() const;
    int revertId_;
    wxString lastSaveCopyDirectory_;
    wxString titleExcerpt_;
    SearchSession search_;
    FindReplaceDialog* findDialog_ = nullptr;
    wxString enclosureBefore_;
    wxString enclosureAfter_;
    AlignmentMode alignmentMode_ = AlignmentMode::Left;
    unsigned sortOptions_ = 0;
    wxString linePrefix_;
    wxString lineSuffix_;
    bool skipEmptyLines_ = false;
    int wrapColumn_ = 0;
    int defaultEolMode_ = 0;
    bool warnLineEndings_ = true;
    bool unicodeControlCharactersVisible_ = false;
    void ApplyUnicodeControlCharacter();
    void ShowWordWrapSettings();
    void CreateMenus();
    void CreateDefaultToolbar();
    wxToolBar* OnCreateToolBar(long style, wxWindowID id, const wxString& name) override;
    void AppendToolbarCommands(wxMenu* appearance);
    void AppendColorModeCommands(wxMenu* appearance);
    static wxApp::Appearance NativeAppearance(ColorMode mode);
    void ChooseColorMode(ColorMode mode);
    void RefreshColorMode();
    void ReportColorModeFailure();
    bool colorModeRefreshPending_ = false;
    bool styleDialogOpen_ = false;
    bool colorModeUnavailable_ = false;
    ColorMode appliedNativeColorMode_ = ColorMode::System;
    void RebuildToolbar();
    void CustomizeToolbar();
    std::vector<int> toolbarButtons_;
    void CreatePositionStatus();
    void HandleStatusDoubleClick(const wxStatusBar& status, const wxPoint& position);
    void ShowEditorContextMenu(wxContextMenuEvent& event);
    void ApplyBarVisibility();
    std::unique_ptr<wxMenu> CreateFileMenu();
    void AppendFileFavorites(wxMenu* file);
    void AddFileFavorite();
    void OpenFileFavorites();
    void ManageFileFavorites();
    void AppendReloadEncodingCommands(wxMenu* reload);
    void AppendLargeFileModeCommand(wxMenu* menu, bool reload = false);
    void AppendEncodingCommands(wxMenu* file);
    std::unique_ptr<wxMenu> CreateEditMenu();
    std::unique_ptr<wxMenu> CreateLanguageMenu();
    std::unique_ptr<wxMenu> CreateViewMenu();
    std::unique_ptr<wxMenu> CreateSearchMenu();
    std::unique_ptr<wxMenu> CreateSettingsMenu();
    std::unique_ptr<wxMenu> CreateToolsMenu();
    void AppendTransliterationCommands(wxMenu* tools);
    void AppendCodeFormatting(wxMenu* web);
    void AppendDocumentTools(wxMenu* tools);
    void AppendRunCommand(wxMenu* tools);
    void ShowRunCommand();
    void RunSelectionAction(SelectionAction action);
    void CalculateExpression(ExpressionScope scope);
    bool HandleSelectionActionKey(const wxKeyEvent& event);
    bool LaunchSelectionCommand(const wxString& command, const wxString& directory, wxString& error);
    void AppendEditingCommands(wxMenu* edit);
    void AppendConversionCommands(wxMenu* edit);
    void AppendWebConversionCommands(wxMenu* web);
    void AppendEnclosureCommands(wxMenu* edit);
    void AppendCommentCommands(wxMenu* edit);
    void AppendSelectionCommands(wxMenu* edit);
    void AppendLineCommands(wxMenu* edit);
    void AppendLineWrappingCommands(wxMenu* edit);
    void AppendSpecialCommands(wxMenu* edit);
    void AppendDateTimeCommands(wxMenu* edit);
    void InsertDateTime(bool shortDate);
    void UpdateTimestamps();
    void InsertEncodingIdentifier();
    void InsertFileName(FileNamePart part);
    void CopyFileName(FileNamePart part);
    void AppendFileNameCopyCommands(wxMenu* copy);
    void AppendSearchCommands(wxMenu* edit);
    void AppendNavigationCommands(wxMenu* edit);
    void AppendLineEndingCommands(wxMenu* edit);
    void AppendLineSelectionCommands(wxMenu* edit);
    void AppendIndentationOptions(wxMenu* view);
    void AppendCompletionOptions(wxMenu* view);
    void AppendSelectionOptions(wxMenu* view);
    void AppendAppearanceOptions(wxMenu* view);
    void AppendWindowTitleOptions(wxMenu* settings);
    void AppendZoomCommands(wxMenu* view);
    void AppendDisplayCommands(wxMenu* view);
    void AppendCallTipCommands(wxMenu* view);
    void AppendMarginCommands(wxMenu* view);
    void ToggleIndentationGuides();
    void ToggleLongLineMarker();
    void AdjustLongLineBoundary(bool increase);
    void AppendCurrentLineCommands(wxMenu* view);
    void AppendCaretCommands(wxMenu* view);
    void AppendFoldCommands(wxMenu* view);
    void AppendSettingsCommands(wxMenu* view);
    void AppendUILanguageCommands(wxMenu* settings);
    void ChooseUILanguage(uint16_t language);
    bool LaunchWindow(bool currentFile, bool elevated = false);
    bool HandleCommandKey(const wxKeyEvent& event);
    bool HandlePositionKey(const wxKeyEvent& event);
    void ModifyNumber(bool increase);
    bool HandleInsertionKey(const wxKeyEvent& event);
    bool HandleDateTimeKey(const wxKeyEvent& event);
    bool HandleCaseConversionKey(const wxKeyEvent& event);
    bool HandleTabConversionKey(const wxKeyEvent& event);
    void ConvertTabs(bool toTabs, bool onlyIndent);
    bool HandleSearchKey(const wxKeyEvent& event);
    bool HandleNavigationKey(const wxKeyEvent& event);
    bool HandleBlockNavigationKey(const wxKeyEvent& event);
    void HandleAltBlockNavigationKey(const wxKeyEvent& event, int key);
    bool HandleViewKey(const wxKeyEvent& event);
    bool HandleDisplayKey(const wxKeyEvent& event, int whitespace, int eol, int symbols);
    bool HandleDocumentKey(const wxKeyEvent& event);
    void ToggleReadOnlyMode();
    void ShowLineEndingOptions();
    void ShowFileChangeNotificationOptions();
    void RefreshFileWatching();
    FileChangeMonitor::Decision HandleFileChange();
    void ReportFind(const FindResult& result);
    bool SearchMessage(SearchDirection direction);
    bool ShowFeedbackMessage(Feedback::Message type, const wxString& message);
    std::set<wxString> suppressedMessages_;
    void ShowFind(bool replace = false);
    void FindNext();
    void FindPrevious();
    void FindSelection(SearchDirection direction);
    void ReplaceNext();
    void Search(bool forward, bool extendSelection = false);
    void OnSearchKey(wxKeyEvent& event);
    void UpdateDocumentState();
    void UpdateDocumentTitle();
    void UpdatePositionStatus(std::optional<EditorStateChange> change = std::nullopt);
    void UpdateCaretStatus();
    void UpdateStatusWidths();
    intptr_t statusLine_ = -1;
    uint64_t statusRevision_ = 0;
    intptr_t statusTabWidth_ = 0;
    intptr_t statusLineCharacters_ = 0;
    intptr_t statusLineColumns_ = 0;
    struct StatusTextWidths {
        wxFont font;
        wxSize dpi;
        std::array<wxString, StatusField::Count> labels;
        std::array<int, StatusField::Count> pixels{};
        void Measure(const wxStatusBar& status);
    } statusTextWidths_;
    std::array<int, StatusField::Count> statusPreferredWidths_{};
    wxSize statusMeasuredSize_;
    int statusFeedbackWidth_ = 0;
    void ApplyFontProfile(const FontSettings& fonts);
    void ChooseDefaultFont(bool code);
    void ChooseLanguage(std::optional<SyntaxLanguage> language, bool namedScheme = false);
    void ChooseCsvLanguage();
    void ShowSyntaxScheme(bool favorite = false);
    void CustomizeStyles();
    bool ConfirmDiscardChanges(const wxString& action);
    void OnDropFiles(wxDropFilesEvent& event);
    OpenResult LoadFile(const DocumentLoad::Intent& intent, std::optional<bool> changeNotify = std::nullopt);
    OpenResult Open(const std::optional<wxString>& source, std::optional<FileEncoding> encoding,
                    DocumentLoad::PathOrigin origin);
    bool CanDiscardUntitledWhitespace() const;
    EncodingLossChoice ConfirmEncodingLoss();
    bool ConvertLineEndings(Scintilla::EndOfLine mode);
    void ConfirmLineEndingConversion(const LineEndingCounts& counts, bool defaultNo);
    bool SaveSettings(bool explicitSave);
};
