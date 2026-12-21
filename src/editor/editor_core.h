#pragma once

#include "editor/editor_control.h"
#include "editor/native_byte_history.h"
#include "editor/platform/core_headers.h"
#include "editor/platform/text_drop_position.h"
#ifdef __WXMSW__
#include "PerLine.h"
#include "UndoHistory.h"
#endif
#include <span>
#include <utility>
#include <vector>
struct LineChange;
namespace EditorClipboard {
struct ReadResult;
}
#ifdef __WXGTK__
class GtkTextDragDrop;
#endif

class EditorControl::Core final : public Scintilla::Internal::ScintillaBase {
    friend struct EditorCoreObservation;
    friend class TargetEditGroup;

public:
    Core(EditorControl& window, int selectionOptions);
    ~Core() override;
    intptr_t WndProc(Scintilla::Message message, uintptr_t wParam, intptr_t lParam) override;
    void RecoverFromResourceFailure(Scintilla::Status status) noexcept;
    template <typename Action> bool RunNativeOperation(Action&& action) {
        try {
            std::forward<Action>(action)();
            return true;
        } catch (const std::bad_alloc&) {
            RecoverFromResourceFailure(Scintilla::Status::BadAlloc);
        } catch (const Scintilla::Internal::Failure& failure) {
            RecoverFromResourceFailure(failure.status);
        } catch (const std::runtime_error&) {
            RecoverFromResourceFailure(Scintilla::Status::Failure);
        }
        return false;
    }

    uint64_t SelectionRevision() const noexcept;
    uint64_t SelectionByteCount() const noexcept;
    intptr_t SelectionCharacterCount();
    bool CanPasteText(bool clipboardHasText) const noexcept;
    using Scintilla::Internal::Editor::RangeContainsProtected;
    void SetInitialNativeBytes(NativeByteSnapshot ranges) { nativeBytes_.Reset(std::move(ranges)); }
    NativeByteSnapshot RawNativeBytes() const { return nativeBytes_.Snapshot(); }
    bool IsNativeTrailByte(intptr_t position);
    bool IsNativeContinuation(Sci::Position position) override { return window_.IsNativeTrailByte(position); }
    intptr_t Gb18030Boundary(intptr_t position, int direction);
    bool IsNativeWordRange(intptr_t start, std::optional<intptr_t> end);
    std::pair<intptr_t, intptr_t> BlockCommentRange(intptr_t position, int commentStyleLast);
    std::string SelectedBytes(std::optional<unsigned> nativeCodePage, SelectionFormat format);
    std::string NativeSelectedBytes(bool binary, std::optional<unsigned> codePage);
    // Collect all selected input but replace only the main range. Keep the
    // live selection unchanged until the command has produced a result.
    struct ConversionSelection {
        NativeTextCopy text;
        Sci::Position start = 0;
        Sci::Position end = 0;
    };
    enum class ConversionInput { Text, Binary, PreserveNative, ScanAscii };
    ConversionSelection ReadConversionSelection(ConversionInput input, std::optional<unsigned> page = {});
    void ApplyLineChanges(intptr_t start, std::string_view output, const NativeByteRanges& ranges,
                          std::span<LineChange> changes);
    bool ReplaceLineChanges(intptr_t start, std::string_view output, const NativeByteRanges& ranges,
                            std::span<LineChange> changes);
    bool HeaderFollowedByLF();
    std::string ClipboardRange(Sci::Position start, Sci::Position end) const;
    void ClipboardSelection(Scintilla::Internal::SelectionText& text, bool wholeCharacters = false) const;
    std::string NativeBytesAfter(intptr_t position, std::optional<unsigned> codePage) const;
    Scintilla::Internal::SelectionSegment ReplacementTarget() const noexcept;
    intptr_t ReplaceTargetWithNativeBytes(std::string_view text, NativeByteRanges ranges);

    void RequestDamage(const wxRect* rect) noexcept;
    void Draw(wxDC& dc);
    Scintilla::Position FormatPrintRange(const Scintilla::Internal::PrintSurface& printer, bool draw,
                                         Scintilla::CharacterRangeFull range, Scintilla::Rectangle area);
    void RequestScrollWidthUpdate() noexcept { scrollWidthDirty_ = true; }
    void Resize();
    void UpdateWrapLayout();
    void RestoreNativeRectangleRanges(bool refreshStyles = false);
    void FlushPendingUIUpdate() { NotifyUpdateUI(); }
    void DpiChanged();
    bool CommitImeText(std::string_view encoded);
    void Character(std::string_view text, Scintilla::CharacterSource source = Scintilla::CharacterSource::DirectInput);
#ifdef __WXMSW__
    // Original main-range Korean dictionary conversion; false reports an unavailable service.
    bool ConvertHanja();
#endif
    bool EditingKey(const wxKeyEvent& event);
    bool Navigation(const wxKeyEvent& event);
    struct EditTarget {
        uint64_t revision;
        bool readOnly;
        bool additionalTyping;
        Scintilla::Internal::Selection selection;
    };
    EditTarget CaptureEditTarget() const;
    bool IsCurrent(const EditTarget& target) const;
    // A stale Swap must not clear the clipboard when its Paste was abandoned.
    bool PasteWithEncoding(std::optional<unsigned> nativeCodePage, std::optional<intptr_t> selectFrom = std::nullopt);
    void CutLines(bool lineCopy, std::optional<intptr_t> column = std::nullopt);
    void StripBlanks(bool leading, bool wholeDocument = false);
    bool MoveStreamBlock(bool upwards);
    enum class SelectionCommit { OnSuccess, OnTextChange };
    template <typename Action>
    bool RunSelectionEdit(Action&& edit, SelectionCommit commit = SelectionCommit::OnSuccess) {
        bool completed = false;
        RunNativeOperation([&] { completed = RunSelectionEdit(sel, std::forward<Action>(edit), commit); });
        return completed;
    }
    template <typename Action>
    bool RunSelectionEdit(Scintilla::Internal::Selection original, Action&& edit,
                          SelectionCommit commit = SelectionCommit::OnSuccess) {
        const auto revision = window_.DocumentRevision();
        errorStatus = Scintilla::Status::Ok;
        RunNativeOperation(std::forward<Action>(edit));
        const bool completed = errorStatus == Scintilla::Status::Ok;
        if (completed && commit == SelectionCommit::OnSuccess) return true;
        // Old offsets are safe only if no edit ran.
        if (window_.DocumentRevision() == revision) {
            InvalidateWholeSelection();
            sel = std::move(original);
            ContainerNeedsUpdate(Scintilla::Update::Selection);
            InvalidateWholeSelection();
            SetLastXChosen();
            EnsureCaretVisible();
        }
        return completed;
    }
    bool DeleteAtCarets(Scintilla::Message message, bool wordShortcut = false);
    void SwapSelection(const std::string& text, intptr_t replacementLength);
    StartupClipboardResult ImportStartupClipboard(bool pasteBoard = false);
    void TickCaret();
    void TickScroll();
    void TickWiden();
    void TickDwell();
    void Scroll(const wxScrollWinEvent& event);
    void Wheel(wxMouseEvent& event);
    void Mouse(const wxMouseEvent& event);
    void MouseDeparted();
    void CaptureLost();
    void SyncSystemCaret();
#ifdef __WXMSW__
    void RenderingSettingsChanged(bool force);
    bool InputMethodComposing() const noexcept { return imeComposing_ || pdoc->TentativeActive(); }
    std::optional<intptr_t> ImeMessage(unsigned message, uintptr_t wParam, intptr_t& lParam);
#endif
    void RepairFoldSelection();
    void RepairLineEditSelections(uint64_t previousRevision, bool mayJoinLines);
    void SyncEditedColumn();
    bool RealizeCompletionCaret();
    enum class CompletionSource { List, Word };
    intptr_t ShowCompletion(uintptr_t entered, intptr_t listParam, CompletionSource source = CompletionSource::List);
    void MergeStreamCaretsAfterEdit();
    void UpdateVisualBraceMatching();

private:
    void StripSelectedBlanks(bool leading);
    void JoinTargetLines();
    void RecordIdenticalConversion();
    bool DeleteFollowingRows(Sci::Position start, Sci::Position end);
    bool NormalizeParagraphBreak(intptr_t start, intptr_t end, std::string_view replacement);
    bool ConvertLineEnding(Sci::Line line, Scintilla::EndOfLine mode);
    void ConvertLineEndings(uintptr_t mode);
    bool ConvertEditableLineEndings(Scintilla::EndOfLine mode);
    void SyncColumnCarets();
    void SyncColumnRanges(Scintilla::Internal::Selection::SelTypes mode);
    bool TransposeAcrossMixedEndings();
    void ReverseSelectedLines();
    void DuplicateSelectedLines();
    std::vector<Sci::Line> DistinctCaretLines() const;
    bool DuplicateCaretLines();
    bool InsertLineCopy(Sci::Position start, Sci::Position end, std::string_view separator);
    bool DeleteSelectedCaretLine();
    bool DeleteColumn(Scintilla::Message message);
    decltype(auto) WithSelectionDeletion(const auto& erase);
    bool DeletingAtCarets() const noexcept {
        // Decide between selected text and adjacent characters using only
        // the ranges that survive filtering for Delete and Backspace.
        return !additionalSelectionTyping && !sel.IsRectangular() ? sel.RangeMain().Empty() : sel.Empty();
    }
    int ApplyBackspace(Scintilla::Message message);
    void FollowWidenedLineStarts();
    bool DeletionMayJoinCharacters(Scintilla::Message message);
    void RepairAfterDeletion(Sci::Line previousLineCount);
    bool DeleteNativeWordOrLine(Scintilla::Message message);
    void DeleteCaretRanges(Scintilla::Message message, bool wordShortcut);
    bool MoveNativeCharacter(Scintilla::Message message);
    int TabAtCarets(Scintilla::Message message);
    enum class ReplacementRange { Target, Selection };
    bool PrepareVirtualInsertions(bool multiple);
    void ReserveInsertionHistory(std::span<Scintilla::Internal::SelectionRange* const> ranges, bool overtype);
    bool PrepareVirtualIndentation(Scintilla::Internal::SelectionPosition pos,
                                   ReplacementRange source = ReplacementRange::Selection);
    void PadSharedIndentation(const std::vector<Scintilla::Internal::SelectionRange*>& ranges,
                              bool singleLineOnly = false);
    int EnterAtStreamRanges(std::span<const size_t> order);
    std::vector<Sci::Line> SelectedRowsBetweenCRAndLF(bool overtype = false) const;
    void WithTrackedSeparators(std::span<Scintilla::Internal::SelectionPosition> positions, char separator,
                               const auto& edit);
    // Keep rows addressable through temporary deletions. The caller groups
    // the edits and must leave line numbers stable throughout the operation.
    template <typename Action> void WithSeparateRowEndings(std::span<const Sci::Line> rows, Action&& edit) {
        if (rows.empty()) return edit();
        size_t widened = 0;
        RunNativeOperation([&] {
            for (const auto line : rows) {
                if (!pdoc->InsertString(pdoc->LineEnd(line), "\r")) return;
                ++widened;
            }
            edit();
        });
        // An empty replacement still needs two distinct line endings.
        while (widened) {
            const auto line = rows[--widened];
            const auto end = pdoc->LineEnd(line);
            if (end > pdoc->LineStart(line) && pdoc->IsCrLf(end)) pdoc->DeleteChars(end, 1);
        }
    }
    void RestoreRowEndings(const std::vector<Sci::Line>& rows);
    int TabAtStreamRanges(Scintilla::Message message);
    Sci::Position CharacterBoundary(Sci::Position position, int direction, bool checkLineEnd = true) const;
    void AlignCharacterRange(Scintilla::Internal::SelectionRange& range, bool checkLineEnd = true) const;
    void CompleteEachCall(size_t entered, std::string_view label);
    Sci::Position CompletionPrefixStart(Sci::Position end, uintptr_t entered) const;
    bool PlanSingleCompletion(uintptr_t entered, std::string_view label,
                              std::vector<Scintilla::Internal::SelectionPosition>& separators) const;
    enum class StreamEdit {
        Selection,
        SelectionEach,
        CutLines,
        InsertFiltered, // Drop secondary rows before replacing the main one.
        InsertMain,     // Insert once, but clear the participating ranges first.
        InsertEach,
        MapText,
        MapUnion,
        Backspace,
        Overtype
    };
    static constexpr bool IsTextMapping(StreamEdit edit) noexcept {
        return edit == StreamEdit::MapText || edit == StreamEdit::MapUnion;
    }
    bool HasStreamRanges() const noexcept {
        // Switching to line mode expands only the main range. Secondary
        // ranges still have arbitrary byte endpoints.
        using SelTypes = Scintilla::Internal::Selection::SelTypes;
        return sel.selType == SelTypes::stream || (sel.selType == SelTypes::lines && sel.Count() > 1);
    }
    bool FiltersStreamRanges(StreamEdit edit) const noexcept {
        if (edit == StreamEdit::InsertFiltered) return true;
        return !additionalSelectionTyping &&
               (edit == StreamEdit::Selection || edit == StreamEdit::CutLines || edit == StreamEdit::InsertMain ||
                edit == StreamEdit::Backspace || edit == StreamEdit::Overtype);
    }
    struct AdjustedRanges {
        std::vector<Scintilla::Internal::SelectionRange> ranges;
        size_t main = 0;
        bool removeDuplicates = false;
        bool hasVirtualSelection = false;
    };
    bool CollectStreamRanges(StreamEdit edit, AdjustedRanges& adjusted) const;
    void ApplyStreamRanges(const AdjustedRanges& adjusted);
    void RunStreamEdit(StreamEdit mode, const auto& edit);
    void RunPreparedStreamEdit(StreamEdit mode, const AdjustedRanges& adjusted, const auto& edit);
    void AlignStreamRanges(bool ensureVisible);
    bool ExtendNativeRectangle(bool right);
    bool MoveNativeWord(Scintilla::Message message);
    intptr_t NativeWordPosition(intptr_t position, bool left, bool onlyWord);
    void RepairNativeMouseWord(Scintilla::Internal::Point point, bool initial);
    const Scintilla::Internal::DBCSCharClassify& NativeWordClasses(int page);
    std::unique_ptr<Scintilla::Internal::DBCSCharClassify> nativeWordClasses_;
    int nativeWordPage_ = 0;
    intptr_t NativeColumn(Scintilla::Message message, uintptr_t wParam, intptr_t lParam);
    Sci::Position PositionFromLineX(Sci::Line line, int x) override;
    void SplitNativeLines(int pixelWidth);
    intptr_t MatchNativeBrace(intptr_t position, intptr_t start);
    std::string_view SelectionSeparator() const noexcept;
    void ForEachSelectedRange(const auto& append, bool wholeCharacters = false) const;
    void CopyConversionMarks(NativeTextCopy& text, ConversionInput input, intptr_t start, intptr_t end,
                             intptr_t offset);
    void ReserveSelectionReplacement(bool dropAdditional = false);
    void ApplySwap(const std::string& text, intptr_t replacementLength);
    enum class PastePlacement { Selection, SelectInserted, AppendWithNewlines, PasteBoard };
    bool PasteShapeProtected(const EditorClipboard::ReadResult& text, const AdjustedRanges& adjusted);
    bool RectangularPasteProtected(std::string_view rows, bool dropAdditional, const AdjustedRanges& adjusted);
    void PasteAtRanges(std::string_view text);
    void PasteText(EditorClipboard::ReadResult& text, std::optional<unsigned> nativeCodePage, PastePlacement placement);
    class TextDropTarget;
    class CallTipPopup;
    void DestroyCallTipWindow() noexcept;
    bool insertingImePhrase_ = false;
    bool ImeEditProtected(size_t characters) const;
    bool InsertImeCharacters(std::string_view encoded, Scintilla::CharacterSource source,
                             std::span<const unsigned char> indicators);
    Scintilla::Internal::SelectionPosition DropPositionAt(int x, int y);
    void ShowDropFeedback(int x, int y);
    void ClearDropFeedback();
#ifdef __WXMSW__
    void DestroySystemCaret();
    bool UsesInlineIme() const noexcept;
    intptr_t InlineComposition(uintptr_t flags);
    void UndoImePreedit();
    struct ImePreedit {
        Scintilla::Internal::Selection selection;
        std::vector<Scintilla::Internal::LineMarkers::SavedLine> markers;
        std::unique_ptr<Scintilla::Internal::UndoHistory> history =
            std::make_unique<Scintilla::Internal::UndoHistory>();
        std::optional<uintptr_t> changeHistory;
        NativeByteHistory nativeBytes;
    };
    std::unique_ptr<ImePreedit> preedit_;
    bool PositionImeCarets(std::wstring_view text, intptr_t cursor);
    bool InsertImeText(std::wstring_view text, Scintilla::CharacterSource source,
                       std::span<const unsigned char> indicators = {});
    bool imeComposing_ = false;
    void* systemCaretBitmap_ = nullptr;
    int systemCaretWidth_ = 0;
    int systemCaretHeight_ = 0;
#endif
#ifdef __WXGTK__
    std::unique_ptr<GtkTextDragDrop> gtkDragDrop_;
#endif
    bool HandleApplicationKey(const wxKeyEvent& event);
    void StyleBeforeInput(int ch);
    int KeyCommand(Scintilla::Message message) override;
    int ApplyKeyCommand(Scintilla::Message message);
    int RunPreparedKeyCommand(Scintilla::Message message);
    struct TypedEnclosure {
        NativeByteRanges shifted;
        Sci::Position start = Sci::invalidPosition;
        NativeTextCopy prepared;
    };
    void TypeCharacter(std::string_view text, Scintilla::CharacterSource source, TypedEnclosure* prepared = nullptr);
    void CancelStaleCompletion();
    void InsertCharacter(std::string_view text, Scintilla::CharacterSource source) override;
    void ReplaceSelection(Scintilla::Message message, uintptr_t wParam, intptr_t lParam);
    bool TryReplaceColumnRow(std::string_view rows);
    void ReserveMultipleReplacements(size_t insertions,
                                     std::optional<Scintilla::Internal::SelectionSegment> first = {});
    void ReserveClearSelection(bool keepAdditional, std::optional<std::string_view> columnRows = {},
                               size_t separators = 0);
    bool ReplaceMainText(std::string_view text, PasteShape shape = PasteShape::stream);
    Sci::Position InsertBeforeRemoving(Sci::Position start, Sci::Position end, std::string_view text,
                                       ReplacementRange source = ReplacementRange::Selection);
    std::optional<Sci::Position> TryInsertBeforeRemoval(ReplacementRange source, std::string_view text);
    Scintilla::Internal::SelectionSegment StreamReplacementRange(bool keepAdditional) const;
    int IndentCaretLines(Scintilla::Message message);
    bool IndentTouchesProtected(Scintilla::Message message) const noexcept;
    int ApplyTab();
    void ReserveIndentEdits(Scintilla::Message message);
    int ApplyIndent(Scintilla::Message message);

    EditorControl& window_;
    NativeByteHistory nativeBytes_;
    struct PairChain {
        uint64_t revision;
        int page;
        intptr_t rangeStart;
        intptr_t first;
        intptr_t last;
    } pairChain_{};
    struct Gb18030Index {
        uint64_t revision;
        NativeByteRange range;
        std::vector<unsigned char> overlaps;
    } gb18030Index_{};
    enum class KeyInsertion { None, NewLine, DuplicateLine, TabSpaces, CompletionPrefix };
    KeyInsertion keyInsertion_ = KeyInsertion::None;
    std::span<Scintilla::Internal::SelectionPosition> trackedSeparators_;
    TypedEnclosure* typedEnclosure_ = nullptr;
    std::vector<NativeTextCopy>* rangeEnclosures_ = nullptr;
    std::optional<EditTarget> dragSource_;
    struct DropPreparation;
    const DropPreparation* pendingDrop_ = nullptr;
    bool DragSourceUnchanged() const;
    Scintilla::Internal::SelectionRange DragRange() const;
    bool CanReceiveText() const noexcept { return !pdoc->IsReadOnly() && !window_.InputMethodComposing(); }
    bool DropTextAt(TextDropPosition target, std::string_view text, bool move);
    int verticalWheel_ = 0;
    int horizontalWheel_ = 0;
    void NotifyCaretMove() const noexcept override;
    void UpdateSystemCaret() override;
    void SetHorizontalScrollPos() override;
    bool ModifyScrollBars(Sci::Line maximum, Sci::Line page) override;
    void SetVerticalScrollPos() override;
    enum class CutStatus { Ready, Blocked, Stale };
    enum class CutPurpose { Delete, ExpandedLines, Swap };
    std::optional<Scintilla::Internal::SelectionRange> SelectedClipboardRows(bool dropAdditional) const noexcept;
    std::optional<Scintilla::Internal::SelectionRange> ReplacementLineRange(bool mainOnly) const noexcept;
    bool WriteClipboardSelection(const std::optional<Scintilla::Internal::SelectionRange>& rows, bool lineTag) const;
    void ClearExactLineRange(Sci::Position start, Sci::Position end, bool keepAdditional);
    bool ReplacementProtected(bool mainOnly) const noexcept;
    bool PasteSelectionProtected() const noexcept;
    bool SelectionExpansionProtected() const noexcept;
    bool ClipboardRangeExpansionProtected(const Scintilla::Internal::SelectionRange& range) const noexcept;
    CutStatus PrepareCut(bool lineCopy, CutPurpose purpose = CutPurpose::Delete);
    void ClearCutSelection(bool expandedRows = false);
    void ClipboardAllowLine(bool cut);
    void Copy(bool) const override;
    NativeTextCopy PrepareDrop(std::string_view value, Scintilla::Internal::SelectionPosition& position) override;
    NativeTextCopy CopyDocumentRange(Sci::Position start, Sci::Position end) const override;
    Sci::Position InsertDocumentCopy(Sci::Position position, NativeTextCopy copy) override;
    Sci::Position DeleteCharacterAt(Sci::Position position, bool backspace) override;
    void CopyToClipboard(const Scintilla::Internal::SelectionText& text) const override;
    void Cut(bool, bool lineCopy = false) override;
    bool CanPaste() const noexcept override;
    void Paste(bool) override;
    void NotifyChange() const noexcept override;
    void ListNotify(Scintilla::Internal::ListBoxEvent* event) override;
    void NotifyParent(Scintilla::NotificationData& notification) const noexcept override;
    void NotifyModified(Scintilla::Internal::Document* document, Scintilla::Internal::DocModification modification,
                        void* userData) override;
    void RecordNotificationChanges(const Scintilla::NotificationData& notification) const noexcept;
    void UpdateNotificationState(const Scintilla::NotificationData& notification) const;
    std::unique_ptr<Scintilla::Internal::CaseFolder> CaseFolderForEncoding() const override;
    std::string CaseMapString(const std::string& value, CaseMapping mapping) const override;
    bool ReplaceMappedText(Sci::Position start, const NativeTextCopy& source, const NativeTextCopy& result);
    bool MapSelectionText(CaseMapping mapping, std::span<NativeTextCopy> prepared = {});
#ifdef __WXMSW__
    bool TransliterateSelections(int command);
#endif
    bool SCICALL DragThreshold(Scintilla::Internal::Point start,
                               Scintilla::Internal::Point now) const noexcept override;
    std::string_view DragOffer(std::string& repaired);
    void StartDrag() override;
    bool FineTickerRunning(TickReason reason) const noexcept override;
    void FineTickerStart(TickReason reason, int millis, int) noexcept override;
    void FineTickerCancel(TickReason reason) noexcept override;
    bool SetIdle(bool on) noexcept override;
    void QueueIdleWork(Scintilla::Internal::WorkItems items, Sci::Position upTo = 0) noexcept override;
    void IdleWork() override;
    enum class MouseTracking { None, Local, Captured };
    MouseTracking mouseTracking_ = MouseTracking::None;
    void SetMouseCapture(bool on) noexcept override;
    bool HaveMouseCapture() const noexcept override;
    void UpdateBaseElements() noexcept override;
    bool ValidCodePage(int codepage) const noexcept override;
    std::string UTF8FromEncoded(std::string_view text) const override;
    std::string EncodedFromUTF8(std::string_view text) const override;
    intptr_t DefWndProc(Scintilla::Message, uintptr_t, intptr_t) override;
    void SCICALL CreateCallTipWindow(Scintilla::Internal::PRectangle) noexcept override;
    struct ObservedSelection {
        Scintilla::Internal::SelectionRange range;
        Scintilla::Internal::SelectionRange rectangle;
        Scintilla::Internal::Selection::SelTypes mode;
        size_t main;
        size_t count;
        bool operator==(const ObservedSelection&) const = default;
    };
    mutable ObservedSelection observedSelection_{};
    mutable uint64_t selectionRevision_ = 0;
    intptr_t countedStart_ = -1;
    intptr_t countedEnd_ = -1;
    intptr_t selectedCharacters_ = 0;
    mutable bool selectionCountDirty_ = true;
    mutable bool braceStyleChanged_ = false;
    mutable bool scrollWidthDirty_ = true;
    std::optional<wxRect> requestedDamage_;
    wxEvtHandler workEvents_;
    wxTimer idleTimer_;
    bool workScheduled_ = false;
    bool workFinalising_ = false;
#ifdef __WXMSW__
    mutable std::span<const NativeTextCopy> preparedElsMappings_;
#endif
};
