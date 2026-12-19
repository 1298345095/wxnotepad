#pragma once

#include "settings/original_settings_constants.h"
#include "editor/align_lines.h"
#include "editor/completion_styles.h"
#include "editor/color_calltip_mode.h"
#include "editor/typing_assistance.h"
#include "editor/sort_lines.h"
#include "editor/date_time.h"
#include "editor/caret_appearance.h"
#include "editor/special_insert.h"
#include "editor/url_conversion.h"
#include "editor/base64_conversion.h"
#include "editor/native_byte_ranges.h"
#include "editor/occurrence_marking.h"
#include <ScintillaMessages.h>
#include <ScintillaTypes.h>
#include <wx/control.h>
#include <wx/timer.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

wxDECLARE_EVENT(wxEVT_EDITOR_STATE_CHANGED, wxCommandEvent);
enum class EditorStateChange : uint8_t { Selection, Text, SavePoint, Zoom, Matches, Font, LineSettings };
enum class SelectionFormat { Text, Binary };
enum class SyntaxLanguage : uint8_t;
struct SyntaxDefinition;
struct SyntaxOriginalMetadata;
namespace Scintilla {
struct CharacterRangeFull;
struct Rectangle;
namespace Internal {
struct PrintSurface;
}
} // namespace Scintilla

// Original Edit.h::LineSelectionMode, including its built-in Visual Studio default.
enum class LineSelectionMode { None, VisualStudio, Normal, OldVisualStudio };
enum class StartupClipboardResult { Skipped, Imported, Failed, EditFailed, Deferred };
// Original Styles.h::LineHighlightMode.
enum class LineHighlightMode { None, BackgroundColor, OutlineFrame };
enum class BlockNavigation { Start, End, Previous, Next, PreviousSibling, NextSibling };
enum class FoldCommand { DefaultLevels, AllLevels, CurrentBlock, CurrentLevel, NumericLevel };
enum class CodeFormatting { Compress, Pretty };

// A wx window backed by exactly one original Notepad4 Scintilla document.
// Commands use the pinned core's public message API; no mirrored wx text exists.
struct FontSettings;

class EditorControl final : public wxControl {
public:
    explicit EditorControl(wxWindow* parent, int selectionOptions = SelectOption_Default);
    ~EditorControl() override;
    void Refresh(bool eraseBackground = true, const wxRect* rect = nullptr) override;
    intptr_t Send(Scintilla::Message message, uintptr_t wParam = 0, intptr_t lParam = 0);
    // GDI reports an effective None without erasing the DirectWrite preference.
    Scintilla::Bidirectional PreferredBidirectional() const { return bidirectional_; }
#ifdef __WXMSW__
    void SetEditLayoutRTL(bool enabled);
    bool PreferredEditLayoutRTL() const { return editLayoutRTL_; }
#endif
    // Use an already obtained clipboard offer without dispatching native events.
    bool CanPasteText(bool clipboardHasText) const noexcept;
    bool InputMethodComposing() const noexcept;
    Scintilla::Position FormatPrintRange(const Scintilla::Internal::PrintSurface& printer, bool draw,
                                         Scintilla::CharacterRangeFull range, Scintilla::Rectangle area);
    void SetColorCallTipMode(ColorCallTipMode mode);
    uint64_t DocumentRevision() const { return documentRevision_; }
    // Recheck the document, access mode and all selections after a modal event loop.
    // The returned predicate is valid only during this control's lifetime.
    [[nodiscard]] std::function<bool()> CaptureEditTargetCheck() const;
    void QueueStateChange(EditorStateChange change);
    uint64_t SelectionRevision() const;
    uint64_t SelectionByteCount() const;
    intptr_t SelectionCharacterCount();
    void ToggleWordWrap();
    void SetWordWrapMode(Scintilla::Wrap mode);
    Scintilla::Wrap PreferredWordWrapMode() const { return wordWrapMode_; }
    void SetWordWrapIndent(WrapContinuationIndent indent);
    WrapContinuationIndent WordWrapIndent() const { return wordWrapIndent_; }
    bool AutoShrinkScrollWidth() const { return autoShrinkScrollWidth_; }
    void SetAutoShrinkScrollWidth(bool enabled);
    void IndentLines(bool forwards);
    // False reports the original unsupported rectangular-selection operation.
    bool SpacesToTabs(bool onlyIndent = false);
    bool TabsToSpaces(bool onlyIndent = false);
    // Original EditConvertNumRadix main-selection operation; false reports a rectangle.
    bool ConvertNumberRadix(unsigned radix);
    // Original EditModifyNumber; false reports an unsupported rectangle.
    bool ModifyNumber(bool increase);
    // False reports the original unsupported rectangular-selection operation.
    bool ToggleLineComments(const char* prefix, bool spaceAfterComment);
    bool ToggleBlockComments(std::string_view open, std::string_view close, int commentStyleLast, bool newLine = false,
                             bool alternative = false);
    bool EncloseSelection(const wxString& before, const wxString& after);
    bool ConvertUrl(UrlConversion command);
#ifdef __WXMSW__
    // Original main-range Korean dictionary conversion; false reports an unavailable service.
    bool ConvertHanja();
#endif
    // Original EditURLEncodeSelection(false), without changing any selection or document state.
    std::string UrlEncodedSelection();
    bool ConvertBase64(Base64Conversion command, const wxString& path = {},
                       std::optional<unsigned> nativeCodePage = {});
    void CopyAsRtf(std::optional<unsigned> nativeCodePage);
    bool CanFormatCode(const SyntaxDefinition& syntax);
    void FormatCode(CodeFormatting command, const SyntaxDefinition& syntax);
    NativeByteSnapshot RawNativeBytes() const;
    bool IsNativeTrailByte(intptr_t position);
    bool UsesNativeCharacterBoundaries() const;
    intptr_t NativeCharacterBoundary(intptr_t position, int direction);
    bool IsNativePair(std::string_view bytes) const;
    bool UsesDbcsCodePage() const;
    bool IsNativeWordStart(intptr_t position);
    // Decode only literal native spans. Offsets remain core byte positions.
    std::string RangeUtf8(intptr_t start, intptr_t end);
    // Check any size limit in the original document's buffer encoding.
    std::string SelectionUtf8(size_t maxBufferBytes = std::string::npos);
    std::string SelectedBytes(std::optional<unsigned> nativeCodePage, SelectionFormat format);
    std::string NativeSelectedBytes(bool binary = true);
    std::string NativeBytesAfter(intptr_t position, std::optional<unsigned> codePage);
    wxString CaptureTitleExcerpt(std::optional<unsigned> nativeCodePage);
    // False if formatting failed before any edit was attempted.
    bool InsertDateTime(DateTimeInsertion command, const wxString& format = {});
    void InsertGuid();
    void InsertEncodingIdentifier(std::string_view name, const SyntaxDefinition& syntax);
    void InsertScriptShebangLine(const SyntaxDefinition& syntax);
    void InsertUnicodeControlCharacter(UnicodeControlCharacter character, bool defaultEncoding);
    AlignmentResult AlignLines(AlignmentMode mode);
    bool ModifyLines(const wxString& prefix, const wxString& suffix, bool skipEmpty = false);
    bool CompressWhitespace();
    bool RemoveBlankLines(bool merge);
    void MoveLines(bool upwards);
    void StripLeadingBlanks();
    void StripTrailingBlanks(bool wholeDocument = false);
    // False reports the original unsupported rectangular-selection operation.
    bool StripFirstCharacter();
    bool StripLastCharacter();
    // The original duplicate-line caller uses (true, true) inside its own undo action.
    bool PadWithSpaces(bool skipEmpty = false, bool noUndoGroup = false);
    void JoinLines();
    void SplitLines();
    bool WrapToColumn(int column);
    // False reports the original unsupported rectangular-selection operation.
    bool JoinParagraphs();
    void MergeDuplicateLines();
    void RemoveDuplicateLines();
    void SortLines(unsigned options = SortOption::Ascending);
    void SetIndentationWidths(int tabWidth, int indentWidth);
    void SetCompletionSettings(const WordCompletionSettings& settings) { typing_.SetCompletionSettings(settings); }
    const WordCompletionSettings& GetCompletionSettings() const { return typing_.CompletionSettings(); }
    WordCompletionState& CompletionState() { return typing_.CompletionState(); }
    void SetWordCompletionHandler(std::function<void(WordCompletionCondition)> handler) {
        typing_.SetCompletionHandler(std::move(handler));
    }
    void SetAutoInsertMask(int mask) { typing_.SetAutoInsertMask(mask); }
    bool IsOpenBraceMatched(intptr_t position, intptr_t startPosition);
    void SetFontSettings(const FontSettings& settings);
    const FontSettings& Fonts() const;
    void SetCompletionStyles(CompletionStyles styles) { typing_.SetStyles(std::move(styles)); }
    bool AutoIndentEnabled() const { return typing_.AutoIndentEnabled(); }
    void SetAutoIndent(bool enabled) { typing_.SetAutoIndent(enabled); }
    void Copy();
    // Original EditCopyAppend; false reports a nonempty rectangular selection.
    bool CopyAdd();
    void SwapClipboard(std::optional<unsigned> nativeCodePage = std::nullopt);
    StartupClipboardResult ImportStartupClipboard();
    StartupClipboardResult CapturePasteBoardClipboard();
    void Cut();
    void CopyLine();
    void CutLine();
    void DeleteLine();
    void DeleteWord(bool left);
    void JumpToPosition(intptr_t position);
    void JumpToInitialPosition(intptr_t position);
    void GoToBlock(BlockNavigation command);
    void SelectWord();
    void SelectLines(bool currentBlock = false);
    void SelectCurrentBlockLines();
    void FocusSelectionBoundary(bool start);
    void MatchBrace(bool select = false);
    bool VisualBraceMatching() const { return matchBraces_; }
    void SetVisualBraceMatching(bool enabled);
    void ToggleBookmark();
    void GoToBookmark(bool forwards);
    void SelectAllBookmarks();
    LineSelectionMode GetLineSelectionMode() const { return lineSelectionMode_; }
    void SetLineSelectionMode(LineSelectionMode mode);
    bool LineNumbersVisible() const { return lineNumbersVisible_; }
    void SetLineNumbersVisible(bool visible);
    bool BookmarkMarginVisible() const { return bookmarkMarginVisible_; }
    void SetBookmarkMarginVisible(bool visible);
    int ChangeHistoryOptions() const { return changeHistoryOptions_; }
    void SetChangeHistoryOptions(int options);
    void ToggleChangeHistory();
    bool CodeFoldingVisible() const { return codeFoldingVisible_; }
    void SetCodeFoldingVisible(bool visible);
    void ToggleFolds(FoldCommand command, const SyntaxOriginalMetadata& syntax, int level = 0);
    bool CurrentBlockHighlighted() const { return highlightCurrentBlock_; }
    void SetCurrentBlockHighlighted(bool enabled);
    LineHighlightMode GetCurrentLineHighlightMode() const { return lineHighlightMode_; }
    void SetCurrentLineHighlightMode(LineHighlightMode mode);
    void ApplyStylePixelSettings(std::optional<SyntaxLanguage> language = std::nullopt);
    const CaretAppearance& GetCaretAppearance() const { return caretAppearance_; }
    void SetCaretAppearance(CaretAppearance appearance);
    OccurrenceMarking& Occurrences() { return occurrences_; }
    bool SelectSearchMatches(std::span<const OccurrenceRange> matches, bool firstBatch);
    void FlushPendingUIUpdate();
    bool RangeContainsProtected(intptr_t start, intptr_t end) const;
    // Retain only native bytes and their DBCS trail bytes from hex escape spans.
    void PrepareHexReplacement(NativeTextCopy& replacement) const;
    // Requires a freshly revalidated match. Keep native bytes from both
    // captured text and high-byte hex escapes in the replacement.
    std::optional<NativeTextCopy> ExpandRegexReplacement(const NativeTextCopy& replacement);
    struct TargetEdit {
        intptr_t removed;
        intptr_t inserted;
    };
    intptr_t ReplaceTargetPreservingLines(std::string_view text, NativeByteRanges ranges,
                                          std::span<const TargetEdit> edits = {});
    intptr_t ReplaceTargetWithNativeBytes(std::string_view text, NativeByteRanges ranges);
    void RepairReplacementSelections(uint64_t previousRevision);

private:
    friend struct EditorCoreObservation;
    friend class TargetEditGroup;
    friend class DocumentSession;
    void SetInitialNativeBytes(NativeByteSnapshot ranges);
    // Interpret marked byte runs using the document's current ANSI page.
    std::optional<unsigned> nativeBufferCodePage_;
    friend void ApplySyntaxStyles(EditorControl& editor, SyntaxLanguage language);
    friend void RepairJoinedCharacters(EditorControl& editor);
    friend bool InsertSingleCompletion(EditorControl&, const char*, std::string_view);
    friend void AcceptWordCompletion(EditorControl&, const WordCompletionSettings&, const Scintilla::NotificationData&);
    friend bool ShowHexCode(EditorControl& editor, std::optional<unsigned> nativeCodePage);
    class Core;
    template <typename Action> bool RunNativeEvent(Action&& action);
    template <typename Event, typename Handler>
    void BindCoreEvent(const wxEventTypeTag<Event>& type, Handler handler, int id = wxID_ANY);
    wxTimer caretTimer_;
#ifdef __WXGTK__
    bool inputMethodComposing_ = false;
    unsigned long commitHandler_ = 0;
    unsigned long preeditStartHandler_ = 0;
    unsigned long preeditEndHandler_ = 0;
    void GTKHandleRealized() override;
#endif
    wxTimer scrollTimer_;
    wxTimer widenTimer_;
    wxTimer dwellTimer_;
    ColorCallTipMode colorCallTipMode_ = ColorCallTipMode::Off;
    Scintilla::Bidirectional bidirectional_ = Scintilla::Bidirectional::Disabled;
#ifdef __WXMSW__
    bool editLayoutRTL_ = false;
    void ApplyEditLayoutDirection();
#endif
    struct ColorCallTipRange {
        intptr_t start;
        intptr_t end;
        uint64_t revision;
        uint32_t color;
        ColorCallTipMode mode;
    };
    std::optional<ColorCallTipRange> colorCallTip_;
    void ShowColorCallTip(intptr_t position);
    void QueueColorCallTipEdit();
    void EditColorCallTip(ColorCallTipRange range);
    // Keep automatic-typing and occurrence-marking state alive until the notifying core has shut down.
    TypingAssistance typing_{*this};
    OccurrenceMarking occurrences_{*this};
    std::unique_ptr<Core> core_;
    bool initialPositionPending_ = false;
    class WhitespaceEdit;
    // Select the replacement using the main selection's original direction.
    void ReplaceRangeAndSelect(intptr_t start, intptr_t end, std::string_view replacement,
                               NativeByteRanges ranges = {});
    uint64_t documentRevision_ = 0;
    bool lineNumbersVisible_ = true;
    bool deferStyleMetrics_ = false;
    bool lineNumberWidthDirty_ = true;
    bool bookmarkMarginVisible_ = false;
    bool bookmarkMarginWidthDirty_ = true;
    int changeHistoryOptions_ = 0;
    bool codeFoldingVisible_ = true;
    bool foldMarginWidthDirty_ = true;
    bool highlightCurrentBlock_ = true;
    std::shared_ptr<const FontSettings> fontSettings_;
    std::optional<SyntaxLanguage> styleLanguage_;
    bool autoShrinkScrollWidth_ = false;
    Scintilla::Wrap wordWrapMode_ = Scintilla::Wrap::Auto;
    WrapContinuationIndent wordWrapIndent_ = WrapContinuationIndent::None;
    void ApplyWrapIndent();
    bool matchBraces_ = true;
    LineSelectionMode lineSelectionMode_ = LineSelectionMode::VisualStudio;
    LineHighlightMode lineHighlightMode_ = LineHighlightMode::OutlineFrame;
    CaretAppearance caretAppearance_;
    void ApplyCaretAppearance();
    void UpdateLineNumberMargin();
    void UpdateBookmarkMargin();
    void UpdateFoldMargin();
    void ToggleAllFolds();
    void FinishBatchFold();
    void OnPaint(wxPaintEvent& event);
    void OnKeyDown(wxKeyEvent& event);
    void OnSize(wxSizeEvent& event);
#ifdef __WXMSW__
    void OnHostMove(wxMoveEvent& event);
    WXLRESULT MSWWindowProc(WXUINT message, WXWPARAM wParam, WXLPARAM lParam) override;
#endif
};
