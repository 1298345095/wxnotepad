#include "editor/editor_core.h"
#include <utility>
#ifdef __WXMSW__
#include "editor/platform/directwrite_surface.h"
#include "editor/platform/windows_els.h"
#endif
#include "editor/display_units.h"
#include "editor/character_boundary.h"
#include "editor/command_undo_group.h"
#include "editor/selection_scope.h"
#include "editor/target_edit.h"
#include "editor/stream_carets.h"
#include "editor/bookmarks.h"
#include "editor/editor_ids.h"
#include "editor/fold_levels.h"
#include "editor/latex_input.h"
#include "editor/line_body_changes.h"
#include "editor/native_byte_runs.h"
#include "editor/platform/native_encoding.h"
#include "editor/platform/utf8_scalar.h"
#include "editor/platform/native_drawing_error.h"
#include "editor/platform/print_surface.h"
#include "editor/platform/clipboard.h"
#include "editor/platform/custom_case.h"
#include "editor/platform/gtk_drag_drop.h"
#include <wx/dcclient.h>
#include <wx/dataobj.h>
#include <wx/dnd.h>
#include <wx/scopeguard.h>
#include <wx/settings.h>
#include <wx/weakref.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <numeric>
#include <tuple>

using Scintilla::Message;
namespace core = Scintilla::Internal;

namespace {
constexpr uint8_t backspaceUnindent = 1;
unsigned MouseTime() {
    return static_cast<unsigned>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}
Scintilla::KeyMod KeyModifiers(const wxKeyboardState& event) {
    return static_cast<Scintilla::KeyMod>((event.ShiftDown() ? 1 : 0) | (event.ControlDown() ? 2 : 0) |
                                          (event.AltDown() ? 4 : 0));
}
std::optional<Scintilla::Keys> CoreKeyCode(int code) {
    using enum Scintilla::Keys;
    switch (code) {
    case WXK_RETURN:
    case WXK_NUMPAD_ENTER:
        return Return;
    case WXK_TAB:
        return Tab;
    case WXK_BACK:
        return Back;
    case WXK_DELETE:
        return Delete;
    case WXK_INSERT:
        return Insert;
    case WXK_ESCAPE:
        return Escape;
    case 'A':
    case 'C':
    case 'V':
    case 'X':
    case 'Y':
    case 'Z':
    case '[':
    case ']':
        return static_cast<Scintilla::Keys>(code);
    default:
        return std::nullopt;
    }
}

// Only the main range is expanded in line mode. Its stored length
// excludes the final EOL, so even a zero-length range can select a row.
bool MainSelectsWholeRows(const core::Selection& selection, bool dropAdditional = false) noexcept {
    if (selection.selType != core::Selection::SelTypes::lines) return false;
    return selection.Count() == 1 || dropAdditional || selection.Length() == selection.RangeMain().Length();
}

// Empty carets and virtual-only ranges have no bytes for RangeContainsProtected.
// Enter and ReplaceSel use the main row, while Paste Once uses the top corner.
enum class ColumnInsertion { Main, Each, Start };
bool ColumnInsertionProtected(EditorControl& window, const core::Selection& selection, ColumnInsertion where) {
    if (!selection.IsRectangular()) return false;
    if (where == ColumnInsertion::Start) {
        const auto pos = selection.Start().Position();
        return IsProtectedEdit(window, pos, pos);
    }
    for (size_t i = 0; i < selection.Count(); ++i) {
        if (where == ColumnInsertion::Main && i != selection.Main()) continue;
        const auto& range = selection.Range(i);
        if (range.Length()) continue;
        const auto pos = range.caret.Position();
        if (IsProtectedEdit(window, pos, pos)) return true;
    }
    return false;
}

bool HandleClipboardKey(EditorControl& window, const wxKeyEvent& event) {
    if (event.AltDown()) return false;
    switch (event.GetKeyCode()) {
    case WXK_INSERT:
        if (!event.ControlDown() || event.ShiftDown()) return false;
        window.Copy();
        return true;
    case WXK_DELETE:
        if (!event.ShiftDown() || event.ControlDown()) return false;
        window.Cut();
        return true;
    case 'C':
        if (!event.ControlDown()) return false;
        if (event.ShiftDown())
            window.CopyLine();
        else
            window.Copy();
        return true;
    case 'X':
        if (!event.ControlDown()) return false;
        if (event.ShiftDown())
            window.CutLine();
        else
            window.Cut();
        return true;
    default:
        return false;
    }
}

bool HandleControlKey(EditorControl& window, const wxKeyEvent& event) {
    switch (event.GetKeyCode()) {
        using enum Scintilla::Message;
    case '\\':
        if (event.ShiftDown()) return false;
        window.Send(SetZoom, DisplayUnits::ZoomPercentScale);
        return true;
    case WXK_TAB: {
        if (event.ShiftDown()) return false;
        const auto useTabs = window.Send(GetUseTabs);
        const auto tabIndents = window.Send(GetTabIndents);
        window.Send(SetTabIndents, 0);
        window.Send(SetUseTabs, 1);
        window.Send(Tab);
        window.Send(SetUseTabs, useTabs);
        window.Send(SetTabIndents, tabIndents);
        return true;
    }
    default:
        return false;
    }
}

bool HasVirtualStart(const core::Selection& selection) noexcept {
    for (size_t i = 0; i < selection.Count(); ++i)
        if (selection.Range(i).Start().VirtualSpace()) return true;
    return false;
}

bool BetweenCRAndLF(const core::Document& document, core::SelectionSegment range) {
    const auto start = range.start.Position();
    const auto end = range.end.Position();
    return start > 0 && end > start && !range.start.VirtualSpace() && document.CharAt(start - 1) == '\r' &&
           document.CharAt(end) == '\n';
}

constexpr intptr_t EnclosureDelimiterBytes = 2;

NativeByteRanges EnclosedNativeRanges(NativeByteRanges ranges) {
    for (auto& span : ranges) {
        ++span.start;
        ++span.end;
    }
    return ranges;
}

bool CoversOnlyRow(const core::Document& document, core::SelectionSegment range) {
    return range.start.Position() == 0 && !range.start.VirtualSpace() && range.end.Position() > 0 &&
           range.end.Position() == document.LengthNoExcept() && document.LinesTotal() == 1;
}

Message ApplicationKeyCommand(const wxKeyEvent& event) {
    using enum Scintilla::Message;
    if (event.AltDown() && !event.ControlDown() && !event.ShiftDown()) {
        if (event.GetKeyCode() == 'D') return SelectionDuplicate;
        if (event.GetKeyCode() == 'S') return LineTranspose;
    }
    if (!event.ControlDown() || event.AltDown()) return Message{};
    switch (event.GetKeyCode()) {
    case '+':
    case '=':
    case WXK_NUMPAD_ADD:
        return event.ShiftDown() ? Message{} : ZoomIn;
    case '-':
    case WXK_NUMPAD_SUBTRACT:
        return event.ShiftDown() ? Message{} : ZoomOut;
    case 'D':
        return event.ShiftDown() ? LineDelete : LineDuplicate;
    case 'Y':
        return event.ShiftDown() ? Undo : Redo;
    case 'Z':
        return event.ShiftDown() ? Redo : Undo;
    default:
        return Message{};
    }
}
} // namespace

class EditorControl::Core::TextDropTarget final : public wxDropTarget {
public:
    explicit TextDropTarget(Core& editor) : editor_(editor) {
        auto* data = new wxDataObjectComposite;
        data->Add(new wxFileDataObject, true);
        data->Add(new wxTextDataObject);
        SetDataObject(data);
        SetDefaultAction(wxDragMove);
    }
    wxDragResult OnDragOver(wxCoord x, wxCoord y, wxDragResult result) override {
        if (FilesOffered()) {
            editor_.ClearDropFeedback();
            return wxDragCopy;
        }
        if (!editor_.CanReceiveText() || (result != wxDragCopy && result != wxDragMove)) {
            editor_.ClearDropFeedback();
            return wxDragNone;
        }
#ifdef __WXGTK__
        // wxGTK's DefaultMove preference suppresses GTK's Ctrl suggestion.
        // The original host uses Ctrl for copy, including Ctrl+Shift.
        if (wxGetKeyState(WXK_CONTROL)) result = wxDragCopy;
#endif
        if (!editor_.RunNativeOperation([&] { editor_.ShowDropFeedback(x, y); })) return wxDragNone;
        return result;
    }
    void OnLeave() override { editor_.ClearDropFeedback(); }
    bool OnDrop(wxCoord, wxCoord) override { return FilesOffered() || editor_.CanReceiveText(); }
    wxDragResult OnData(wxCoord x, wxCoord y, wxDragResult result) override {
        const auto action = OnDragOver(x, y, result);
        // OnDragOver resolved the drop caret before any scroll or delayed rendering.
        const TextDropPosition target{editor_.window_.DocumentRevision(), editor_.posDrop.Position(),
                                      editor_.posDrop.VirtualSpace()};
        editor_.ClearDropFeedback();
        if (action == wxDragNone || !GetData()) return wxDragNone;
        const auto* data = static_cast<wxDataObjectComposite*>(GetDataObject());
        if (data->GetReceivedFormat().GetType() == wxDF_FILENAME) {
            const auto& files = static_cast<wxFileDataObject*>(data->GetObject(wxDF_FILENAME))->GetFilenames();
            if (files.empty()) return wxDragNone;
            auto* event = new wxDropFilesEvent(wxEVT_DROP_FILES, 1, new wxString[1]{files[0]});
            event->SetEventObject(&editor_.window_);
            wxQueueEvent(editor_.window_.GetEventHandler(), event);
            return wxDragCopy;
        }
        const auto& value = static_cast<wxTextDataObject*>(data->GetObject(data->GetReceivedFormat()))->GetText();
        const auto utf8 = value.ToUTF8();
        if (utf8.length() == 0) return wxDragNone;
        return editor_.DropTextAt(target, std::string_view(utf8.data(), utf8.length()), action == wxDragMove)
                   ? action
                   : wxDragNone;
    }

private:
    bool FilesOffered() {
#ifdef __WXMSW__
        return GetMatchingPair().GetType() == wxDF_FILENAME;
#else
        return false;
#endif
    }
    Core& editor_;
};

decltype(auto) EditorControl::Core::WithSelectionDeletion(const auto& erase) {
    // Rectangular Backspace redispatches as a stream command after widening
    // mixed rows. Keep the original batch alive through that inner command.
    if (!additionalSelectionTyping || sel.Count() < 2 || sel.Empty() || pdoc->IsReadOnly() ||
        nativeBytes_.RangeEditsActive() || nativeBytes_.Snapshot()->empty())
        return erase();
    wxON_BLOCK_EXIT_OBJ0(nativeBytes_, NativeByteHistory::FinishRangeEdits);
    ReserveMultipleReplacements(0);
    return erase();
}

void EditorControl::Core::RunStreamEdit(StreamEdit mode, const auto& edit) {
    // Case mapping replaces each range directly, bypassing ClearSelection.
    // Check all original rows before changing even the first one.
    if (IsTextMapping(mode) && vs.ProtectionActive() && SelectionContainsProtected()) return;
    AdjustedRanges adjusted;
    if (!CollectStreamRanges(mode, adjusted)) return;
    RunPreparedStreamEdit(mode, adjusted, edit);
}

void EditorControl::Core::RunPreparedStreamEdit(StreamEdit mode, const AdjustedRanges& adjusted, const auto& edit) {
    // A rejected Duplicate must leave the original byte ranges untouched.
    // Its destinations can change when two ranges share one character.
    if (mode == StreamEdit::SelectionEach && vs.ProtectionActive()) {
        for (const auto& range : adjusted.ranges) {
            const auto pos = range.End().Position();
            if (range.Length() && IsProtectedEdit(window_, pos, pos)) return;
        }
    }
    // Widening, merging and FilterSelections can all change the byte
    // selection before the first edit. Avoid copying ordinary carets.
    const bool filtered = FiltersStreamRanges(mode) && sel.Count() > 1;
    // ReplaceSel, ReplaceRectangular and Swap thin the column before
    // inserting when there are no physical bytes to delete.
    const bool column = mode == StreamEdit::InsertMain && sel.IsRectangular() && !pdoc->IsReadOnly() && !sel.Length();
    if (adjusted.ranges.empty() && !filtered && !adjusted.hasVirtualSelection && !column) {
        edit();
        return;
    }
    // Filtering a deletion is tentative, just like widening or merging ranges.
    // Only a wholly virtual selection or caret can move without deleting bytes.
    const auto& main = sel.RangeMain();
    const bool virtualOnly = !main.Length() && (main.caret.VirtualSpace() || main.anchor.VirtualSpace());
    const bool filteredDeletion = filtered && (mode == StreamEdit::Backspace || mode == StreamEdit::Selection);
    const bool needsChange = !adjusted.ranges.empty() || (filteredDeletion && !virtualOnly);
    const auto commit = needsChange ? SelectionCommit::OnTextChange : SelectionCommit::OnSuccess;
    RunSelectionEdit(
        [&] {
            std::optional<CommandUndoGroup> group;
            // Preserve the original selection before filtering, without
            // splitting a run of typing or Backspace into separate undo steps.
            const bool groupEdits = column || !adjusted.ranges.empty();
            if (groupEdits || adjusted.hasVirtualSelection || (filtered && !sel.IsRectangular()))
                group.emplace(*this, groupEdits);
            ApplyStreamRanges(adjusted);
            edit();
        },
        commit);
}

bool EditorControl::Core::RealizeCompletionCaret() {
    // Once and popup confirmation both insert at a physical byte position.
    // Realize the requested column first, including any tab compression.
    if (!PrepareVirtualIndentation(sel.RangeMain().caret)) return false;
    SetEmptySelection(RealizeVirtualSpace(sel.RangeMain().caret));
    return true;
}

Sci::Position EditorControl::Core::CompletionPrefixStart(Sci::Position end, uintptr_t entered) const {
    if (entered > static_cast<uintptr_t>(end - pdoc->LineStartPosition(end))) return Sci::invalidPosition;
    const auto start = end - static_cast<Sci::Position>(entered);
    if (CharacterBoundary(start, -1) != start || CharacterBoundary(end, 1) != end) return Sci::invalidPosition;
    return start;
}

bool EditorControl::Core::PlanSingleCompletion(uintptr_t entered, std::string_view label,
                                               std::vector<core::SelectionPosition>& separators) const {
    if (pdoc->IsReadOnly() || label.empty()) return false;
    // AutoCompleteStart skips AutoCSelection for a single choice. With
    // case-sensitive matching it appends only the suffix of the label.
    if (!ac.ignoreCase) {
        if (entered > label.size() ||
            (entered < label.size() && core::UTF8IsTrailByte(static_cast<unsigned char>(label[entered]))))
            return false;
    }
    // Replacing an exact prefix with itself would discard pending Redo.
    // In Each mode another prefix may still need a case change.
    bool changesText = entered != label.size();
    const auto valid = [&](Sci::Position end) {
        const auto start = CompletionPrefixStart(end, entered);
        if (start == Sci::invalidPosition) return false;
        if (!changesText && ac.ignoreCase) changesText = RangeText(start, end) != label;
        // Keep the row addressable while the core deletes its prefix.
        // Joining CR and LF or clearing the buffer would discard its markers.
        const core::SelectionSegment prefix(start, end);
        if (ac.ignoreCase && (BetweenCRAndLF(*pdoc, prefix) || CoversOnlyRow(*pdoc, prefix)))
            separators.emplace_back(end);
        return !IsProtectedEdit(window_, ac.ignoreCase ? start : end, end);
    };
    if (multiAutoCMode == Scintilla::MultiAutoComplete::Once) return valid(sel.MainCaret()) && changesText;
    // Each inserts at the range start but skips a range if any byte in
    // it is protected. Reject the entire command before the first write.
    if (vs.ProtectionActive() && SelectionContainsProtected()) return false;
    const bool replacing = ac.ignoreCase && entered && sel.Count() > 1;
    std::vector<Sci::Position> ends;
    if (replacing) ends.reserve(sel.Count());
    for (size_t i = 0; i < sel.Count(); ++i) {
        const auto& range = sel.Range(i);
        const auto destination = range.Start();
        if (entered && (destination.VirtualSpace() || range.caret.VirtualSpace())) return false;
        if (!valid(destination.Position())) return false;
        if (replacing) ends.push_back(destination.Position());
    }
    if (!changesText) return false;
    // A later deletion of the same byte count could cut into a previous
    // insertion or reach before both prefixes. Touching spans are safe,
    // and coincident destinations are merged before insertion.
    if (replacing) {
        std::ranges::sort(ends);
        for (size_t i = 1; i < ends.size(); ++i)
            if (ends[i] != ends[i - 1] && ends[i] - ends[i - 1] < static_cast<Sci::Position>(entered)) return false;
    }
    return true;
}

intptr_t EditorControl::Core::ShowCompletion(uintptr_t entered, intptr_t listParam, CompletionSource source) {
    const auto* list = reinterpret_cast<const char*>(listParam);
    const bool single = ac.chooseSingle && list && !std::strchr(list, ac.GetSeparator());
    const std::string_view item = single ? list : "";
    const auto label = core::AutoComplete::ItemLabel(item, ac.GetTypesep());
    std::vector<core::SelectionPosition> separators;
    // The popup reads its prefix as soon as it opens, before the later
    // confirmation checks. Each mode validates its own insertion points.
    if ((entered && sel.RangeMain().caret.VirtualSpace()) ||
        (!single && entered && CompletionPrefixStart(sel.MainCaret(), entered) == Sci::invalidPosition) ||
        (single && !PlanSingleCompletion(entered, label, separators))) {
        ac.Cancel();
        window_.typing_.ResetCompletionState();
        return 0;
    }
    window_.CompletionState().prefixEnd = sel.MainCaret();
    if (!single) return ScintillaBase::WndProc(Message::AutoCShow, entered, listParam);
    const bool each = multiAutoCMode == Scintilla::MultiAutoComplete::Each;
    const auto show = [&] {
        // A single case-insensitive choice deletes each prefix immediately
        // before inserting its replacement, without a popup callback.
        wxON_BLOCK_EXIT_SET(keyInsertion_, keyInsertion_);
        if (ac.ignoreCase && entered) keyInsertion_ = KeyInsertion::CompletionPrefix;
        if (each && source == CompletionSource::Word)
            CompleteEachCall(entered, label);
        else
            ScintillaBase::WndProc(Message::AutoCShow, entered, listParam);
    };
    const bool column = each && sel.IsRectangular();
    const auto complete = [&] {
        wxON_BLOCK_EXIT_OBJ0(nativeBytes_, NativeByteHistory::FinishSeparatedReplacement);
        const bool padding = !entered && (each ? HasVirtualStart(sel) : sel.RangeMain().caret.VirtualSpace() != 0);
        const core::UndoGroup group(pdoc, column || padding);
        if (padding && !(each ? PrepareVirtualInsertions(true) : RealizeCompletionCaret())) return;
        if (separators.empty()) {
            show();
        } else {
            std::ranges::sort(separators);
            separators.erase(std::ranges::unique(separators).begin(), separators.end());
            // With one destination the prefix is fixed. Prepare both edits
            // before the temporary CR can discard a pending Redo.
            if (!each || sel.Count() == 1) {
                const auto end = separators.front().Position();
                const auto start = end - static_cast<Sci::Position>(entered);
                nativeBytes_.ReserveSeparatedReplacement(start, end, pdoc->IsCollectingUndo());
            }
            WithTrackedSeparators(separators, '\r', show);
        }
        // AutoCompleteInsert moves each row independently. Rebuild the
        // corners from the actual insertion ends before recording Redo.
        if (column && sel.Empty()) SyncColumnCarets();
    };
    if (each && (sel.Count() > 1 || !sel.Empty())) {
        // Each inserts at the range start. Keep its virtual column and
        // coalesce identical destinations before padding or replacing text.
        RunSelectionEdit(
            [&] {
                const CommandUndoGroup group(*this);
                for (size_t i = 0; i < sel.Count(); ++i)
                    sel.Range(i) = core::SelectionRange(sel.Range(i).Start());
                RemoveDuplicateCarets(sel);
                complete();
            },
            SelectionCommit::OnTextChange);
    } else {
        complete();
    }
    return 0;
}

intptr_t EditorControl::Core::WndProc(Message message, uintptr_t wParam, intptr_t lParam) {
    if (message == Message::SetLexer || message == Message::ClearDocumentStyle || message == Message::Colourise)
        braceStyleChanged_ = true;
    // Original ScintillaWin::WndProc reports message failures through GetStatus.
    // Read-only enclosure can intentionally attempt a target beyond EOF after
    // the preceding insertion was rejected, then continue selection repair.
    try {
        if (message == Message::AutoCShow) return ShowCompletion(wParam, lParam);
#ifdef __WXGTK__
        if (message == Message::SetBidirectional) {
            // WxSurface now owns a complete Pango screen-line layout; only
            // accept the documented paragraph modes after that adapter exists.
            if (wParam <= std::to_underlying(Scintilla::Bidirectional::R2L))
                SetAppearance(bidirectional, static_cast<Scintilla::Bidirectional>(wParam));
            return 0;
        }
#endif
#ifdef __WXMSW__
        if (preedit_) {
            // Commands operate on the committed history after cancelling the preview.
            if (message == Message::CanUndo) return !pdoc->IsReadOnly() && preedit_->history->CanUndo();
            if (message == Message::CanRedo) return !pdoc->IsReadOnly() && preedit_->history->CanRedo();
            // The core can only start tracking changes on a document with no
            // undoable edits. Apply the request once the preview is rolled back.
            if (message == Message::SetChangeHistory) {
                preedit_->changeHistory = wParam;
                return 0;
            }
            if (message == Message::GetChangeHistory && preedit_->changeHistory) return *preedit_->changeHistory;
        }
        // Finish the preview while its original document is still writable
        // and before a command can replace or consume its temporary history.
        if (preedit_ &&
            (message == Message::SetDocPointer || message == Message::SetText || message == Message::ClearAll ||
             message == Message::EmptyUndoBuffer || message == Message::SetUndoCollection ||
             message == Message::SetSavePoint || message == Message::Undo || message == Message::Redo ||
             (message == Message::SetReadOnly && wParam)))
            UndoImePreedit();
        if (message == Message::CustomCaseMapping && IsElsTransliteration(static_cast<int>(wParam)))
            return TransliterateSelections(static_cast<int>(wParam));
        if (message == Message::SetTechnology) {
            const auto requested = static_cast<Scintilla::Technology>(wParam);
            if ((requested == Scintilla::Technology::Default || requested == Scintilla::Technology::DirectWrite) &&
                technology != requested &&
                (requested == Scintilla::Technology::Default || core::DirectWriteAvailable())) {
                // Original ScintillaWin technology switch: native target buffering,
                // graphics, fonts and layouts change as one operation.
                DropGraphics();
                core::DropDirectWriteTarget(window_);
                if (requested == Scintilla::Technology::Default) bidirectional = Scintilla::Bidirectional::Disabled;
                view.bufferedDraw = requested == Scintilla::Technology::Default;
                technology = requested;
                if (technology == Scintilla::Technology::DirectWrite)
                    core::RefreshDirectWriteRenderingParams(window_, true);
                vs.fontsValid = false;
                InvalidateStyleRedraw();
            }
            return 0;
        }
        if (message == Message::SetBidirectional) {
            // The pinned Windows host accepts bidi only on DirectWrite. Keep
            // the retained preference in EditorControl separate from this value.
            if (technology == Scintilla::Technology::Default)
                SetAppearance(bidirectional, Scintilla::Bidirectional::Disabled);
            else if (wParam <= std::to_underlying(Scintilla::Bidirectional::R2L))
                SetAppearance(bidirectional, static_cast<Scintilla::Bidirectional>(wParam));
            return 0;
        }
#endif
        if (message == Message::BraceMatch && !nativeBytes_.Snapshot()->empty())
            return MatchNativeBrace(static_cast<intptr_t>(wParam), lParam);
        if ((message == Message::PositionFromPoint || message == Message::PositionFromPointClose ||
             message == Message::CharPositionFromPoint || message == Message::CharPositionFromPointClose) &&
            window_.UsesNativeCharacterBoundaries()) {
            const auto hit = ScintillaBase::WndProc(message, wParam, lParam);
            if (hit < 0) return hit;
            // Character queries name the lead byte. Insertion queries use
            // the same boundary as a click at this pixel.
            const bool character =
                message == Message::CharPositionFromPoint || message == Message::CharPositionFromPointClose;
            return window_.NativeCharacterBoundary(hit, character ? -1 : 1);
        }
        if ((message == Message::WordStartPosition || message == Message::WordEndPosition ||
             message == Message::IsRangeWord) &&
            window_.UsesNativeCharacterBoundaries()) {
            if (message == Message::IsRangeWord) return IsNativeWordRange(static_cast<intptr_t>(wParam), lParam);
            return NativeWordPosition(static_cast<intptr_t>(wParam), message == Message::WordStartPosition,
                                      lParam != 0);
        }
        if ((message == Message::PositionBefore || message == Message::PositionAfter ||
             message == Message::PositionRelative || message == Message::PositionRelativeCodeUnits ||
             message == Message::CountCodeUnits || message == Message::FindColumn || message == Message::FindColumnEx ||
             message == Message::GetColumn || message == Message::CountCharactersAndColumns ||
             message == Message::CountCharacters) &&
            window_.nativeBufferCodePage_ && *window_.nativeBufferCodePage_ != Scintilla::CpUtf8 &&
            !nativeBytes_.Snapshot()->empty())
            return NativeColumn(message, wParam, lParam);
        // On a protected document conversion can retry forever, Join retries
        // the same separator for every remaining byte, and Split lays out
        // every target line for insertions that cannot succeed.
        if ((message == Message::ConvertEOLs || message == Message::LinesJoin || message == Message::LinesSplit) &&
            pdoc->IsReadOnly())
            return 0;
        if (message == Message::ConvertEOLs) {
            ConvertLineEndings(wParam);
            return 0;
        }
        if (message == Message::LinesJoin || message == Message::LinesSplit) {
            const bool join = message == Message::LinesJoin;
            // Targets survive unrelated deletions. Don't treat missing bytes
            // as separators or a deleted row as the current last line.
            const auto length = pdoc->LengthNoExcept();
            const auto start = targetRange.start.Position();
            const auto end = std::min(targetRange.end.Position(), length);
            if (start < 0 || start > end || (start == end && (join || targetRange.end.Position() > length))) return 0;
            if (end < targetRange.end.Position()) targetRange.end.SetPosition(end);
            if (join) {
                // LinesJoin starts at the first row's EOL and subtracts the
                // full CRLF width. Include both bytes when either is selected.
                const bool left = start > 0 && pdoc->IsCrLf(start - 1);
                const bool right = end > 0 && pdoc->IsCrLf(end - 1);
                if (left || right) {
                    if (vs.ProtectionActive() && RangeContainsProtected(start - left, end + right)) return 0;
                    if (left) targetRange.start.SetPosition(start - 1);
                    if (right) targetRange.end.SetPosition(end + 1);
                }
            } else if (vs.ProtectionActive()) {
                // Split lays out both boundary rows in full, including the
                // row starting at the target end.
                if (RangeContainsProtected(pdoc->LineStart(pdoc->SciLineFromPosition(start)), start) ||
                    RangeContainsProtected(end, pdoc->LineEnd(pdoc->SciLineFromPosition(end))))
                    return 0;
            }
            // A target can cover only part of a character or CRLF. Keep
            // selection repair inside the command's undo group for Redo.
            const core::UndoGroup group(pdoc);
            const auto revision = window_.DocumentRevision();
            if (join)
                JoinTargetLines();
            else if (window_.UsesNativeCharacterBoundaries())
                SplitNativeLines(static_cast<int>(wParam));
            else
                ScintillaBase::WndProc(message, wParam, lParam);
            window_.RepairReplacementSelections(revision);
            return 0;
        }
        if (message == Message::MoveSelectedLinesUp || message == Message::MoveSelectedLinesDown) {
            const bool upwards = message == Message::MoveSelectedLinesUp;
            // The core copies one block but clears every range. Let MoveLines
            // normalize shaped selections before rotating the block.
            if (sel.Count() > 1 || sel.selType != core::Selection::SelTypes::stream)
                window_.MoveLines(upwards);
            else {
                const CommandUndoGroup group(*this);
                RunSelectionEdit([&] { MoveStreamBlock(upwards); });
            }
            return 0;
        }
        if (message == Message::LineCut) {
            CutLines(wParam != 0);
            return 0;
        }
        if (message == Message::CutAllowLine || message == Message::CopyAllowLine) {
            ClipboardAllowLine(message == Message::CutAllowLine);
            return 0;
        }
        if ((message == Message::Clear || message == Message::DelLineLeft || message == Message::DelLineRight ||
             message == Message::DelWordLeft || message == Message::DelWordRight ||
             message == Message::DelWordRightEnd) &&
            DeleteAtCarets(message))
            return 0;
        if ((message == Message::Clear || message == Message::DeleteBack || message == Message::DeleteBackNotLine ||
             message == Message::DelLineLeft || message == Message::DelLineRight) &&
            DeleteColumn(message))
            return 0;
        if ((message == Message::Clear || message == Message::DeleteBack || message == Message::DeleteBackNotLine) &&
            MainSelectsWholeRows(sel, !additionalSelectionTyping)) {
            const auto& range = sel.RangeMain();
            const auto rows = LineSelectionRange(range.caret, range.anchor, true);
            if (rows.Empty() || RangeContainsProtected(rows)) return 0;
            const auto start = rows.Start().Position();
            const auto end = LineDeletionEnd(window_, start, rows.End().Position());
            // The core treats blank rows as carets and omits the final
            // terminator with multiple ranges. Resolve the exact bytes here.
            const bool blank = range.Empty() && start == pdoc->LineEnd(pdoc->SciLineFromPosition(start));
            if (blank || (!range.Empty() && (end != rows.End().Position() || sel.Count() > 1))) {
                if (pdoc->IsReadOnly()) {
                    pdoc->CheckReadOnly();
                    return 0;
                }
                ClearExactLineRange(start, end, additionalSelectionTyping);
                if (message == Message::Clear || caretSticky == Scintilla::CaretSticky::Off ||
                    caretSticky == Scintilla::CaretSticky::WhiteSpace)
                    SetLastXChosen();
                EnsureCaretVisible();
                return 0;
            }
        }
        if (message == Message::Clear && DeletionMayJoinCharacters(message)) {
            const auto lines = pdoc->LinesTotal();
            const core::UndoGroup group(pdoc);
            RunStreamEdit(StreamEdit::Selection, [&] {
                WithSelectionDeletion([&] { ScintillaBase::WndProc(message, wParam, lParam); });
                RepairAfterDeletion(lines);
            });
            return 0;
        }
        if ((message == Message::CopyRange || message == Message::LineCopy) && window_.nativeBufferCodePage_ &&
            !nativeBytes_.Snapshot()->empty()) {
            // Keep CopyText (caller-supplied UTF-8) separate from document ranges.
            const bool lines = message == Message::LineCopy;
            const auto start = lines ? pdoc->LineStart(pdoc->SciLineFromPosition(SelectionStart().Position()))
                                     : pdoc->ClampPositionIntoDocument(static_cast<Sci::Position>(wParam));
            const auto end = lines ? pdoc->LineStart(pdoc->SciLineFromPosition(SelectionEnd().Position()) + 1)
                                   : pdoc->ClampPositionIntoDocument(lParam);
            core::SelectionText text;
            text.Copy(ClipboardRange(start, end), pdoc->dbcsCodePage, false, lines && wParam != 0);
            CopyToClipboard(text);
            return 0;
        }
        if (message == Message::CustomCaseMapping) {
            // Resolve byte endpoints before either the native-span mapper or
            // the core UTF-8 converter reads the selection.
            // Reapplying an encoding, escape or inversion to the overlap
            // changes the result. Other mappings preserve independent ranges.
            const bool mapOnce = wParam >= CustomCaseCommand::CharacterToHex && wParam <= CustomCaseCommand::Invert;
            RunStreamEdit(mapOnce ? StreamEdit::MapUnion : StreamEdit::MapText, [&] {
                if (MapSelectionText(static_cast<CaseMapping>(wParam)))
                    RememberCurrentSelectionForRedoOntoStack();
                else
                    ScintillaBase::WndProc(message, wParam, lParam);
            });
            return 0;
        }
        if (message == Message::ReplaceTarget || message == Message::ReplaceTargetMinimal ||
            message == Message::ReplaceTargetRE) {
            // The core checks only the start. A stale end makes DeleteChars
            // fail, but the subsequent insertion at the valid start succeeds.
            const auto ordered = ReplacementTarget();
            const auto start = ordered.start.Position();
            const auto end = ordered.end.Position();
            const auto length = pdoc->LengthNoExcept();
            if (start < 0 || end > length) {
                errorStatus = Scintilla::Status::OutsideDocument;
                return 0;
            }
            if (pdoc->IsReadOnly()) return ScintillaBase::WndProc(message, wParam, lParam);
            // Ordering and trimming are tentative until the first write.
            // A retry must see the caller's full, directed target.
            const auto original = targetRange;
            const auto revision = window_.DocumentRevision();
            bool needsChange = start != end;
            wxON_BLOCK_EXIT0([&] {
                if (needsChange && window_.DocumentRevision() == revision) targetRange = original;
            });
            targetRange = ordered;
            if (message == Message::ReplaceTargetMinimal) {
                // Trimming may expose an entire row between CR and LF.
                // Plan the ordinary replacement on the actual byte span.
                auto text = ViewFromParams(lParam, wParam);
                core::Range range(start, end);
                pdoc->TrimReplacement(text, range);
                if (range.start != start) targetRange.start.SetPosition(range.start);
                targetRange.end.SetPosition(range.end);
                // Identical input successfully produces an empty target.
                needsChange = !range.Empty() || !text.empty();
                const core::UndoGroup group(pdoc);
                const auto inserted =
                    WndProc(Message::ReplaceTarget, text.size(), reinterpret_cast<intptr_t>(text.data()));
                // The minimal target can start inside a shared UTF-8 prefix.
                // Keep its byte result but repair the live selection before Redo.
                window_.RepairReplacementSelections(revision);
                return inserted;
            }
            const bool virtualTarget = start == end && targetRange.start.VirtualSpace() && pdoc->CharAt(start) == '\n';
            // Even an ordinary regex match can precede marked native bytes.
            // Reserve their new positions before deleting the old match.
            const bool replaceRange = wParam && start < end;
            if (!virtualTarget && !replaceRange) return ScintillaBase::WndProc(message, wParam, lParam);
            auto text = ViewFromParams(lParam, wParam);
            if (message == Message::ReplaceTargetRE) {
                Sci::Position expandedLength = text.size();
                const auto expanded = pdoc->SubstituteByPosition(text.data(), &expandedLength);
                if (!expanded) return 0;
                text = std::string_view(expanded, expandedLength);
                // The fallback must not interpret captured backslashes again.
                message = Message::ReplaceTarget;
                wParam = text.size();
                lParam = reinterpret_cast<intptr_t>(expanded);
            }
            wxON_BLOCK_EXIT_OBJ0(nativeBytes_, NativeByteHistory::FinishInsertion);
            if (virtualTarget) {
                const core::UndoGroup group(pdoc);
                if (!PrepareVirtualIndentation(targetRange.start, ReplacementRange::Target)) return 0;
                return ScintillaBase::WndProc(message, wParam, lParam);
            }
            if (const auto inserted = TryInsertBeforeRemoval(ReplacementRange::Target, text)) return *inserted;
            if (!text.empty()) nativeBytes_.ReserveReplacement(start, end, pdoc->IsCollectingUndo());
            return ScintillaBase::WndProc(message, wParam, lParam);
        }
        if ((message == Message::ReplaceSel || message == Message::ReplaceRectangular) && lParam &&
            !pdoc->IsReadOnly()) {
            RunStreamEdit(StreamEdit::InsertMain, [&] { ReplaceSelection(message, wParam, lParam); });
            return 0;
        }
        const bool addAtCaret = message == Message::AddText || message == Message::AddStyledText;
        if (addAtCaret || message == Message::InsertText || message == Message::AppendText ||
            message == Message::DeleteRange) {
            // AddText and AddStyledText use the current position again after insertion
            // for styling and caret placement. An empty physical caret stays
            // at the insertion point when the document moves its selections.
            if (addAtCaret && lParam && !pdoc->IsReadOnly() &&
                (sel.RangeMain().caret.VirtualSpace() || sel.MainCaret() < sel.MainAnchor())) {
                RunSelectionEdit([&] {
                    const CommandUndoGroup group(*this, false);
                    SetEmptySelection(sel.MainCaret());
                    ScintillaBase::WndProc(message, wParam, lParam);
                });
            } else {
                ScintillaBase::WndProc(message, wParam, lParam);
            }
            // Direct edits return before the core's final Redo snapshot.
            // Enter owns the snapshot for its nested indentation edits:
            // AddText can insert a closing line past the intended caret.
            if (keyInsertion_ != KeyInsertion::NewLine) RememberCurrentSelectionForRedoOntoStack();
            return 0;
        }
        switch (message) {
        case Message::ClearAll:
        case Message::SetText: {
            // ClearAll closes its deletion group before resetting the
            // selection. Record the final stream caret for Redo as well.
            const core::UndoGroup group(pdoc, message == Message::ClearAll && !pdoc->IsReadOnly());
            const auto result = ScintillaBase::WndProc(message, wParam, lParam);
            if (!pdoc->IsReadOnly()) ScintillaBase::WndProc(Message::SetScrollWidth, 1, 0);
            return result;
        }
        case Message::EnsureVisible:
        case Message::EnsureVisibleEnforcePolicy: {
            if (wParam >= static_cast<uintptr_t>(pdoc->LinesTotal())) return 0;
            const auto line = static_cast<Sci::Line>(wParam);
            if (!pcs->GetVisible(line)) {
                EnsureLineVisible(line, false);
                // HideLines can hide a row even without a collapsed fold parent.
                if (!pcs->GetVisible(line)) ScintillaBase::WndProc(Message::ShowLines, wParam, line);
                if (message == Message::EnsureVisible) return 0;
                // Apply the viewport policy with the restored display coordinates.
            }
            break;
        }
        case Message::SetTabWidth:
        case Message::SetEOLMode: {
            const auto tabs = pdoc->tabInChars;
            const auto eol = pdoc->eolMode;
            const auto result = ScintillaBase::WndProc(message, wParam, lParam);
            if (tabs != pdoc->tabInChars || eol != pdoc->eolMode)
                window_.QueueStateChange(EditorStateChange::LineSettings);
            if (eol != pdoc->eolMode && sel.Count() > 1 && copySeparator.empty() &&
                !window_.Occurrences().FindAllCount())
                ContainerNeedsUpdate(Scintilla::Update::Selection);
            return result;
        }
        case Message::SetCopySeparator: {
            // Automatic marking uses the combined selection bytes. Even
            // separators of equal length can change what should be marked.
            const auto before = SelectionSeparator();
            const auto separator = reinterpret_cast<const char*>(lParam);
            const bool changed = sel.Count() > 1 && sel.selType != core::Selection::SelTypes::rectangle &&
                                 before != (separator && *separator ? std::string_view(separator) : pdoc->EOLString());
            const auto size = before.size();
            const auto result = ScintillaBase::WndProc(message, wParam, lParam);
            if (changed && !window_.Occurrences().FindAllCount()) ContainerNeedsUpdate(Scintilla::Update::Selection);
            if (changed && size != SelectionSeparator().size()) window_.QueueStateChange(EditorStateChange::Selection);
            return result;
        }
        case Message::SetSelectionNCaret:
        case Message::SetSelectionNAnchor:
        case Message::SetSelectionNCaretVirtualSpace:
        case Message::SetSelectionNAnchorVirtualSpace:
        case Message::SetSelectionNStart:
        case Message::SetSelectionNEnd:
            // Track individual secondary edits without scanning all ranges on every Send.
            if (wParam < sel.Count() && wParam != sel.Main()) {
                const auto before = sel.Range(wParam);
                const auto result = ScintillaBase::WndProc(message, wParam, lParam);
                if (before != sel.Range(wParam)) ++selectionRevision_;
                return result;
            }
            break;
        case Message::SetCurrentPos:
        case Message::SetAnchor:
            if (!sel.IsRectangular()) break;
            [[fallthrough]];
        case Message::SetSelection:
        case Message::SetRectangularSelectionCaret:
        case Message::SetRectangularSelectionAnchor:
        case Message::SetRectangularSelectionCaretVirtualSpace:
        case Message::SetRectangularSelectionAnchorVirtualSpace: {
            // These setters redraw without notifying the container in the pinned core.
            const auto before = SelectionRevision();
            const auto result = ScintillaBase::WndProc(message, wParam, lParam);
            RestoreNativeRectangleRanges();
            if (before != SelectionRevision()) ContainerNeedsUpdate(Scintilla::Update::Selection);
            return result;
        }
        default:
            break;
        }
        const auto* previousDocument = pdoc;
        const auto result = ScintillaBase::WndProc(message, wParam, lParam);
        if (message == Message::MoveCaretInsideView) AlignStreamRanges(true);
        if (pdoc != previousDocument) {
            // Attaching an existing document emits no text or line changes.
            nativeBytes_.Reset();
            selectionCountDirty_ = true;
            window_.lineNumberWidthDirty_ = true;
        } else if (message == Message::EmptyUndoBuffer)
            nativeBytes_.ClearHistory();
        return result;
    } catch (const std::bad_alloc&) {
        RecoverFromResourceFailure(Scintilla::Status::BadAlloc);
    } catch (const core::Failure& failure) {
        errorStatus = failure.status;
    } catch (const std::runtime_error&) {
        RecoverFromResourceFailure(Scintilla::Status::Failure);
    }
    // Zero is a valid match at the start of the document. On failure the
    // untouched target still spans the entire search range.
    if (message == Message::SearchInTarget || message == Message::FindTextFull || message == Message::SearchNext ||
        message == Message::SearchPrev)
        return -1;
    return 0;
}

void EditorControl::Core::RecoverFromResourceFailure(Scintilla::Status status) noexcept {
    errorStatus = status;
    // AutoCompleteCompleted performs its own replacement if the list is
    // still active after notifying us. A failed callback must stop it.
    if (ac.Active()) {
        ac.Cancel();
        window_.typing_.ResetCompletionState();
    }
    paintState = PaintState::notPainting;
    paintingAllText = false;
    insideWrapScroll = false;
    // Style and font refresh mark their caches valid before allocating. A
    // failed pass must rebuild them, including any partially created pixmaps.
    vs.fontsValid = false;
    InvalidateStyleData();
    scrollWidthDirty_ = true;
    window_.lineNumberWidthDirty_ = true;
    window_.bookmarkMarginWidthDirty_ = true;
    window_.foldMarginWidthDirty_ = true;
}

EditorControl::Core::Core(EditorControl& window, int selectionOptions) : window_(window), idleTimer_(&workEvents_) {
    wMain = static_cast<wxWindow*>(&window_);
    Initialise();
    workEvents_.Bind(
        wxEVT_TIMER,
        [this](wxTimerEvent&) {
            RunNativeOperation([this] {
                IdleWork();
                if (!Idle()) SetIdle(false);
            });
        },
        idleTimer_.GetId());
    // Original Notepad4.cpp: wrapped Home/End visit visual then logical boundaries.
    WndProc(Message::AssignCmdKey, static_cast<uintptr_t>(std::to_underlying(Scintilla::Keys::Home)),
            static_cast<intptr_t>(std::to_underlying(Message::VCHomeWrap)));
    WndProc(Message::AssignCmdKey,
            static_cast<uintptr_t>(std::to_underlying(Scintilla::Keys::Home)) |
                (static_cast<uintptr_t>(std::to_underlying(Scintilla::KeyMod::Shift)) << 16),
            static_cast<intptr_t>(std::to_underlying(Message::VCHomeWrapExtend)));
    WndProc(Message::AssignCmdKey, static_cast<uintptr_t>(std::to_underlying(Scintilla::Keys::End)),
            static_cast<intptr_t>(std::to_underlying(Message::LineEndWrap)));
    WndProc(Message::AssignCmdKey,
            static_cast<uintptr_t>(std::to_underlying(Scintilla::Keys::End)) |
                (static_cast<uintptr_t>(std::to_underlying(Scintilla::KeyMod::Shift)) << 16),
            static_cast<intptr_t>(std::to_underlying(Message::LineEndWrapExtend)));
    // Original application overrides the core's Ctrl+Page scroll bindings.
    WndProc(Message::AssignCmdKey,
            static_cast<uintptr_t>(std::to_underlying(Scintilla::Keys::Prior)) |
                (static_cast<uintptr_t>(std::to_underlying(Scintilla::KeyMod::Ctrl)) << 16),
            static_cast<intptr_t>(std::to_underlying(Message::ParaUp)));
    WndProc(Message::AssignCmdKey,
            static_cast<uintptr_t>(std::to_underlying(Scintilla::Keys::Next)) |
                (static_cast<uintptr_t>(std::to_underlying(Scintilla::KeyMod::Ctrl)) << 16),
            static_cast<intptr_t>(std::to_underlying(Message::ParaDown)));
    WndProc(Message::AssignCmdKey,
            static_cast<uintptr_t>(std::to_underlying(Scintilla::Keys::Prior)) |
                ((static_cast<uintptr_t>(std::to_underlying(Scintilla::KeyMod::Ctrl)) |
                  static_cast<uintptr_t>(std::to_underlying(Scintilla::KeyMod::Shift)))
                 << 16),
            static_cast<intptr_t>(std::to_underlying(Message::ParaUpExtend)));
    WndProc(Message::AssignCmdKey,
            static_cast<uintptr_t>(std::to_underlying(Scintilla::Keys::Next)) |
                ((static_cast<uintptr_t>(std::to_underlying(Scintilla::KeyMod::Ctrl)) |
                  static_cast<uintptr_t>(std::to_underlying(Scintilla::KeyMod::Shift)))
                 << 16),
            static_cast<intptr_t>(std::to_underlying(Message::ParaDownExtend)));
    WndProc(Message::SetCodePage, Scintilla::CpUtf8, 0);
    // Notepad4 styles both before and after the viewport in its low-priority idler.
    WndProc(Message::SetIdleStyling, static_cast<uintptr_t>(Scintilla::IdleStyling::All), 0);
    // Match unconfigured Notepad4 on every host; saving preserves actual EOLs.
    WndProc(Message::SetEOLMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::EndOfLine::CrLf)), 0);
    const auto defaultStyle = static_cast<uintptr_t>(std::to_underlying(Scintilla::StylesCommon::Default));
    WndProc(Message::StyleSetFont, defaultStyle, reinterpret_cast<intptr_t>(core::Platform::DefaultFont()));
    WndProc(Message::StyleSetSize, defaultStyle, core::Platform::DefaultFontSize());
    WndProc(Message::StyleSetBack, defaultStyle, 0xFFFFFF);
    WndProc(Message::StyleClearAll, 0, 0);
    // Original Mark Occurrences indicator and default bookmark background.
    WndProc(Message::IndicSetStyle, EditorIndicator::Occurrence,
            static_cast<intptr_t>(std::to_underlying(Scintilla::IndicatorStyle::RoundBox)));
    WndProc(Message::IndicSetFore, EditorIndicator::Occurrence,
            wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHT).GetRGB());
    WndProc(Message::IndicSetAlpha, EditorIndicator::Occurrence, 25);
    WndProc(Message::MarkerDefine, EditorMarker::Bookmark,
            static_cast<intptr_t>(std::to_underlying(Scintilla::MarkerSymbol::Background)));
    WndProc(Message::MarkerSetBackTranslucent, EditorMarker::Bookmark, 0x2800FF00);
    WndProc(Message::MarkerSetLayer, EditorMarker::Bookmark,
            static_cast<intptr_t>(std::to_underlying(Scintilla::Layer::OverText)));
    WndProc(Message::SetCaretStyle, static_cast<uintptr_t>(std::to_underlying(Scintilla::CaretStyle::Line)), 0);
    WndProc(Message::SetMarginWidthN, EditorMargin::Bookmark, 0);
    WndProc(Message::SetScrollWidth, 1, 0);
    WndProc(Message::SetScrollWidthTracking, 1, 0);
#ifdef __WXMSW__
    WndProc(Message::SetIMEInteraction, static_cast<uintptr_t>(Scintilla::IMEInteraction::Inline), 0);
#endif
    WndProc(Message::SetMultipleSelection, selectionOptions & SelectOption_EnableMultipleSelection, 0);
    WndProc(Message::SetAdditionalSelectionTyping, 1, 0);
    WndProc(Message::SetMultiPaste, static_cast<uintptr_t>(std::to_underlying(Scintilla::MultiPaste::Each)), 0);
    WndProc(Message::SetVirtualSpaceOptions,
            static_cast<uintptr_t>(std::to_underlying(Scintilla::VirtualSpace::RectangularSelection)), 0);
    const auto history =
        (selectionOptions & SelectOption_UndoRedoRememberSelection)
            ? static_cast<uintptr_t>(std::to_underlying(Scintilla::UndoSelectionHistoryOption::Enabled)) |
                  static_cast<uintptr_t>(std::to_underlying(Scintilla::UndoSelectionHistoryOption::Scroll))
            : 0;
    WndProc(Message::SetUndoSelectionHistory, history, 0);
#ifdef __WXGTK__
    gtkDragDrop_ = std::make_unique<GtkTextDragDrop>(
        window_, GtkTextDragDrop::Callbacks{
                     [this] { return !CanReceiveText(); },
                     [this](int x, int y) {
                         std::optional<TextDropPosition> target;
                         RunNativeOperation([&] {
                             const auto pos = DropPositionAt(x, y);
                             target = TextDropPosition{window_.DocumentRevision(), pos.Position(), pos.VirtualSpace()};
                         });
                         return target;
                     },
                     [this](int x, int y) { return RunNativeOperation([&] { ShowDropFeedback(x, y); }); },
                     [this] { ClearDropFeedback(); },
                     [this](TextDropPosition target, std::string_view text, bool move) {
                         return DropTextAt(target, text, move);
                     },
                     [this](const wxString& path) {
                         auto* event = new wxDropFilesEvent(wxEVT_DROP_FILES, 1, new wxString[1]{path});
                         event->SetEventObject(&window_);
                         wxQueueEvent(window_.GetEventHandler(), event);
                     }});
#else
    window_.SetDropTarget(new TextDropTarget(*this));
#endif
    WndProc(Message::EmptyUndoBuffer, 0, 0);
    WndProc(Message::SetSavePoint, 0, 0);
}

EditorControl::Core::~Core() {
    workFinalising_ = true;
    workEvents_.DeletePendingEvents();
    workNeeded.Reset();
    SetIdle(false);
    DestroyCallTipWindow();
#ifdef __WXMSW__
    DestroySystemCaret();
#endif
#ifdef __WXGTK__
    gtkDragDrop_.reset();
#endif
    Finalise();
}

void EditorControl::Core::JoinTargetLines() {
    const auto start = targetRange.start.Position();
    const auto line = pdoc->SciLineFromPosition(start);
    if (start != pdoc->LineStart(line) || start != pdoc->LineEnd(line)) return LinesJoin();
    if (RangeContainsProtected(start, targetRange.end.Position())) return;

    // At an empty first row, deleting its break first can pair the adjacent
    // CR and LF. Undo would also reinsert the break at column zero and move
    // the row's markers down. Keep the joining space in place for both edits.
    const core::UndoGroup group(pdoc);
    const auto next = pdoc->LineStart(line + 1);
    const auto inserted = InsertBeforeRemoving(start, next, " ", ReplacementRange::Target);
    if (!inserted) return;
    targetRange.end.Add(inserted - (next - start));
    if (targetRange.end.Position() > start + inserted) LinesJoin();
}

// Callers choose the order so adjacent CR and LF cannot become a pair.
bool EditorControl::Core::ConvertLineEnding(Sci::Line line, Scintilla::EndOfLine mode) {
    using enum Scintilla::EndOfLine;
    const auto start = pdoc->LineEnd(line);
    const auto end = pdoc->LineStart(line + 1);
    const auto ch = pdoc->CharAt(start);
    // Change one byte at a time through CRLF so the line never disappears.
    if (end - start == 2) return mode == CrLf || pdoc->DeleteChars(mode == Cr ? start + 1 : start, 1);
    if (mode == CrLf) return pdoc->InsertString(ch == '\r' ? end : start, ch == '\r' ? "\n" : "\r") != 0;
    if (mode == Lf && ch == '\r') return pdoc->InsertString(end, "\n") && pdoc->DeleteChars(start, 1);
    if (mode == Cr && ch == '\n') return pdoc->InsertString(start, "\r") && pdoc->DeleteChars(start + 1, 1);
    return true;
}

bool EditorControl::Core::ConvertEditableLineEndings(Scintilla::EndOfLine mode) {
    using enum Scintilla::EndOfLine;
    BeginBatchUpdate();
    wxON_BLOCK_EXIT0([this] { EndBatchUpdate(); });
    // Visit the neighbour that could form a CRLF first. A locked CR before
    // a new LF (or a locked LF after a new CR) would swallow an empty row.
    const auto separators = pdoc->LinesTotal() - 1;
    for (Sci::Line index = 0; index < separators; ++index) {
        const auto line = mode == Cr ? separators - index - 1 : index;
        const auto start = pdoc->LineEnd(line);
        const auto end = pdoc->LineStart(line + 1);
        const auto ch = pdoc->CharAt(start);
        if ((ch != '\r' && ch != '\n') || RangeContainsProtected(start, end)) continue;
        if ((mode == Lf && start && pdoc->CharAt(start - 1) == '\r') || (mode == Cr && pdoc->CharAt(end) == '\n'))
            continue;

        if (!ConvertLineEnding(line, mode)) return false;
    }
    SetSelection(sel.MainCaret(), sel.MainAnchor());
    return true;
}

void EditorControl::Core::ConvertLineEndings(uintptr_t mode) {
    // Inserting at the start of a selection moves that endpoint past the
    // insertion. A selected newline must still start at the same line end.
    // Thin ranges move with each edit, but the core only tracks the two
    // outer corners for a full rectangle. Save both corners by row and byte.
    struct Endpoint {
        size_t index;
        bool caret;
        Sci::Line line;
        Sci::Position offset;
        Sci::Position virtualSpace;
    };
    std::vector<Endpoint> endpoints;
    const bool rectangle = sel.IsRectangular();
    // The core expands whole-line ranges again before boundary repair.
    // An empty row just after a lone CR can then select the preceding row.
    const bool preserveRows = rectangle || sel.selType == core::Selection::SelTypes::lines;
    const bool toLF = mode == std::to_underlying(Scintilla::EndOfLine::Lf);
    const size_t count = rectangle ? 1 : sel.Count();
    for (size_t i = 0; i < count; ++i) {
        const auto& range = rectangle ? sel.Rectangular() : sel.Range(i);
        if (!preserveRows && !toLF && range.Empty() && !range.caret.VirtualSpace()) continue;
        for (const bool caret : {false, true}) {
            const auto endpoint = caret ? range.caret : range.anchor;
            const auto position = endpoint.Position();
            const auto ch = pdoc->CharAt(position);
            // Decide which side of a partially selected CRLF to keep before
            // either byte disappears. Empty carets still follow the edit.
            if (!preserveRows && range.Length() && ch == '\n' && position > 0 && pdoc->CharAt(position - 1) == '\r') {
                const auto edge = endpoint == range.Start() ? position + 1 : position - 1;
                const auto line = pdoc->SciLineFromPosition(edge);
                endpoints.push_back({i, caret, line, edge - pdoc->LineStart(line), 0});
                continue;
            }
            // Replacing CR through CRLF inserts at the next line's start.
            // A caret there would otherwise move back when CR is removed.
            const bool afterCR = toLF && position > 0 && pdoc->CharAt(position - 1) == '\r' && ch != '\n';
            if (!preserveRows && !afterCR && !endpoint.VirtualSpace() && ch != '\r' && ch != '\n') continue;
            const auto line = pdoc->SciLineFromPosition(position);
            if (preserveRows || afterCR || position == pdoc->LineEnd(line))
                endpoints.push_back({i, caret, line, position - pdoc->LineStart(line), endpoint.VirtualSpace()});
        }
    }
    const core::UndoGroup group(pdoc);
    // Converting consecutive LFs forwards temporarily creates a CRLF,
    // merging the empty row's markers into the previous row. Convert to
    // CR from the end so each logical line survives both edits and Undo.
    // A previous command's sticky status must not skip selection repair
    // after a successful conversion. New failures still take precedence.
    const auto previousStatus = std::exchange(errorStatus, Scintilla::Status::Ok);
    if (vs.ProtectionActive() || mode != std::to_underlying(Scintilla::EndOfLine::CrLf)) {
        if (!ConvertEditableLineEndings(static_cast<Scintilla::EndOfLine>(mode)))
            errorStatus = Scintilla::Status::Failure;
    } else {
        ScintillaBase::WndProc(Message::ConvertEOLs, mode, 0);
    }
    if (errorStatus != Scintilla::Status::Ok) return;
    errorStatus = previousStatus;
    bool changed = false;
    for (const auto& end : endpoints) {
        auto& range = rectangle ? sel.Rectangular() : sel.Range(end.index);
        auto& endpoint = end.caret ? range.caret : range.anchor;
        const auto position = std::min(pdoc->LineStart(end.line) + end.offset, pdoc->LineEnd(end.line));
        const core::SelectionPosition restored(position, end.virtualSpace);
        if (endpoint == restored) continue;
        endpoint = restored;
        changed = true;
    }
    if (changed) {
        if (rectangle) SetRectangularRange();
        ContainerNeedsUpdate(Scintilla::Update::Selection);
    }
    // Inserting LF after a lone CR can leave line-start endpoints inside CRLF.
    FixSelectionBoundaries(window_);
    MergeStreamCaretsAfterEdit();
}

uint64_t EditorControl::Core::SelectionRevision() const noexcept {
    const ObservedSelection current{sel.RangeMain(),
                                    sel.IsRectangular() ? sel.RectangularCopy() : core::SelectionRange{}, sel.selType,
                                    sel.Main(), sel.Count()};
    if (current != observedSelection_) {
        observedSelection_ = current;
        ++selectionRevision_;
    }
    return selectionRevision_;
}

std::string_view EditorControl::Core::SelectionSeparator() const noexcept {
    // CopySelectionRange uses the configured separator even for thin selections.
    if (sel.selType == core::Selection::SelTypes::rectangle || copySeparator.empty()) return pdoc->EOLString();
    return copySeparator;
}

uint64_t EditorControl::Core::SelectionByteCount() const noexcept {
    if (sel.Empty()) return 0;
    return static_cast<uint64_t>(sel.Length()) + static_cast<uint64_t>(sel.Count() - 1) * SelectionSeparator().size();
}

intptr_t EditorControl::Core::SelectionCharacterCount() {
    if (sel.IsRectangular()) return 0;
    const auto start = WndProc(Message::GetSelectionStart, 0, 0);
    const auto end = WndProc(Message::GetSelectionEnd, 0, 0);
    if (start == end) return 0;
    if (selectionCountDirty_ || start != countedStart_ || end != countedEnd_) {
        countedStart_ = start;
        countedEnd_ = end;
        // Count each touched character once without moving byte endpoints or merging CR and LF.
        selectedCharacters_ =
            WndProc(Message::CountCharacters, CharacterBoundary(start, -1, false), CharacterBoundary(end, 1, false));
        selectionCountDirty_ = false;
    }
    return selectedCharacters_;
}

Scintilla::Position EditorControl::FormatPrintRange(const core::PrintSurface& printer, bool draw,
                                                    Scintilla::CharacterRangeFull range, Scintilla::Rectangle area) {
    return core_->FormatPrintRange(printer, draw, range, area);
}

Scintilla::Position EditorControl::Core::FormatPrintRange(const core::PrintSurface& printer, bool draw,
                                                          Scintilla::CharacterRangeFull range,
                                                          Scintilla::Rectangle area) {
    Scintilla::Position next = 0;
    RunNativeOperation([this, &printer, draw, range, area, &next] {
        const auto surface = core::AllocatePrintSurface(printer);
        const auto measure = core::AllocatePrintSurface(printer);
        if (!surface->Initialised() || !measure->Initialised()) return;
        surface->SetMode(CurrentSurfaceMode());
        measure->SetMode(CurrentSurfaceMode());
        next = view.FormatRange(draw, range, area, surface.get(), measure.get(), *this, vs);
    });
    return next;
}

void EditorControl::Core::RequestDamage(const wxRect* rect) noexcept {
    const auto requested = rect ? *rect : window_.GetClientRect();
    if (requestedDamage_)
        requestedDamage_->Union(requested);
    else
        requestedDamage_ = requested;
}

void EditorControl::Core::Draw(wxDC& dc) {
    // ScintillaWin dispatches SC_WORK_IDLE before WM_PAINT. Native paints can
    // arrive before wx's pending callbacks, so finish that same short work here.
    IdleWork();
    const auto requested = std::exchange(requestedDamage_, {});
    window_.UpdateLineNumberMargin();
#ifdef __WXMSW__
    if (technology == Scintilla::Technology::DirectWrite && core::RefreshDirectWriteRenderingParams(window_, false))
        DropGraphics();
#endif
    auto surface = core::Surface::Allocate(technology);
    surface->Init(&dc, &window_);
#ifdef __WXMSW__
    if (technology == Scintilla::Technology::DirectWrite && !surface->Initialised()) {
        if (!core::FinishDirectWriteDrawing(*surface)) {
            DropGraphics();
            window_.Refresh(false);
            return;
        }
        throw core::NativeDrawingError("Direct2D paint target initialization failed");
    }
#endif
    if (!surface->Initialised()) throw std::bad_alloc();
    surface->SetMode(CurrentSurfaceMode());
    const auto size = window_.GetClientSize();
    // GTK scrollbars can change the client width without a size event.
    // Reconcile wrapping with the viewport already read for this paint.
    if (Wrapping() && wrapWidth != size.x - vs.textStart - vs.rightMarginWidth) NeedWrapping();
    const auto damage = window_.GetUpdateRegion();
    const auto damagedBounds = damage.GetBox();
    rcPaint =
        core::PRectangle(damagedBounds.x, damagedBounds.y, damagedBounds.GetRight() + 1, damagedBounds.GetBottom() + 1);
    paintState = PaintState::painting;
    paintingAllText = damage.Contains(wxRect(size)) == wxInRegion;
    const bool shrinkPending = window_.AutoShrinkScrollWidth() && scrollWidthDirty_ && !Wrapping();
    const bool shrink = shrinkPending && paintingAllText;
    if (shrinkPending && !paintingAllText) window_.Refresh(false);
    if (shrink) {
        scrollWidthDirty_ = false;
        view.lineWidthMaxSeen = 0;
    }
    // GTK may broaden a requested row repaint to the whole widget. Preserve
    // the original incremental styling boundary while drawing every native
    // damaged pixel, including the broadened background/buffer area.
    if (requested) {
        RefreshStyleData();
        if (paintState != PaintState::abandoned)
            StyleAreaBounded(
                core::PRectangle(requested->x, requested->y, requested->GetRight() + 1, requested->GetBottom() + 1),
                false);
    }
    Paint(surface.get(), rcPaint);
    // Styling can invalidate pixels outside a partial native damage region.
    // The next full paint is the wx equivalent of ScintillaWin::FullPaint.
    if (paintState == PaintState::abandoned) window_.Refresh(false);
#ifdef __WXMSW__
    if (technology == Scintilla::Technology::DirectWrite && !core::FinishDirectWriteDrawing(*surface)) {
        DropGraphics();
        window_.Refresh(false);
    }
#endif
    paintState = PaintState::notPainting;
    if (shrink && view.lineWidthMaxSeen < scrollWidth) {
        // Reuse the core's normal visible-line measurements, avoiding a full
        // document scan on each edit. Offscreen lines grow the range when shown.
        scrollWidth = std::max(1, view.lineWidthMaxSeen);
        const int page = static_cast<int>(GetTextRectangle().Width());
        HorizontalScrollTo(std::min(xOffset, std::max(0, scrollWidth - page + 1)));
        SetScrollBars();
    }
    if (window_.AutoShrinkScrollWidth() && !Wrapping() && FineTickerRunning(TickReason::widen)) {
        // Shrinking can expose another row. Publish its measured width before
        // returning, so a delayed widen tick cannot change the viewport later.
        TickFor(TickReason::widen);
    }
    // Style-only notifications do not queue UpdateUI in the pinned core.
    // Refresh after its real styling/paint pass, then redraw changed overlays.
    if (braceStyleChanged_) {
        braceStyleChanged_ = false;
        UpdateVisualBraceMatching();
    }
    UpdateSystemCaret();
}

void EditorControl::Core::Resize() {
    ChangeSize();
    // Original ScintillaWin::SizeWindow leaves wrapping to paint for both
    // native technologies, preserving the physical viewport on resize.
#ifndef __WXMSW__
    // GTK can deliver a scrollbar allocation after an explicit scroll. Rewrap
    // without revealing the caret, preserving that requested viewport.
    if (Wrapping()) WrapLines(WrapScope::wsAll);
#endif
}

void EditorControl::Core::UpdateWrapLayout() {
    WrapLines(WrapScope::wsAll);
    EnsureCaretVisible();
}

#ifdef __WXMSW__
void EditorControl::Core::RenderingSettingsChanged(bool force) {
    if (technology == Scintilla::Technology::DirectWrite) {
        if (!force && !core::RefreshDirectWriteRenderingParams(window_, false)) return;
        // Cached pixmaps borrow the original rendering parameters. On a forced
        // settings refresh, release them before replacing those parameters.
        DropGraphics();
        if (force) core::RefreshDirectWriteRenderingParams(window_, true);
        InvalidateStyleRedraw();
    }
}
#endif

void EditorControl::Core::DpiChanged() {
    for (int marker = std::to_underlying(Scintilla::MarkerOutline::FolderEnd);
         marker <= std::to_underlying(Scintilla::MarkerOutline::FolderOpen); ++marker)
        WndProc(Message::MarkerSetStrokeWidth, marker, window_.FromDIP(100));
    // Match ScintillaWin's DPI transition: style invalidation alone retains
    // the native fonts realized at the previous monitor's resolution.
    vs.fontsValid = false;
    InvalidateStyleRedraw();
    window_.lineNumberWidthDirty_ = true;
    window_.foldMarginWidthDirty_ = true;
    window_.UpdateLineNumberMargin();
    ChangeSize();
}

void EditorControl::Core::StyleBeforeInput(int ch) {
    // A paste or rapid typing may leave the surrounding token unstyled.
    // CharAdded needs the styles from before this keystroke, just as it
    // would see them if a paint had already run.
    if ((ch == '\n' || sel.Count() == 1) && window_.typing_.NeedsStylesBeforeInput(ch) && !pdoc->IsReadOnly() &&
        !Scintilla::FlagSet(pdoc->Options(), Scintilla::DocumentOption::StylesNone)) {
        // Enter can indent every caret, including rows below the main one.
        const auto line = pdoc->SciLineFromPosition(sel.Limits().end.Position());
        // Keyword indentation also checks whether this line already has a folded body.
        const auto lastLine = ch == '\n' ? line + 1 : line;
        pdoc->EnsureStyledTo(pdoc->LineStart(lastLine + 1));
    }
}

Sci::Position EditorControl::Core::DeleteCharacterAt(Sci::Position position, bool backspace) {
    const auto byte = backspace ? position - 1 : position;
    const auto raw = nativeBytes_.Snapshot();
    if (window_.nativeBufferCodePage_ && *window_.nativeBufferCodePage_ != Scintilla::CpUtf8 && !raw->empty() &&
        (pdoc->UCharAt(byte) >= 0x80 || NativeByteRuns::Intersects(*raw, byte, byte + 1)) && byte >= 0 &&
        byte < pdoc->LengthNoExcept() && !pdoc->IsPositionInLineEnd(byte)) {
        // Native pairs may contain ASCII or form a valid UTF-8 sequence across
        // adjacent characters. Overtype must insert at the actual deletion start.
        const auto start = CharacterBoundary(byte, -1, false);
        const auto end = CharacterBoundary(byte + 1, 1, false);
        if (RangeContainsProtected(start, end)) return Sci::invalidPosition;
        pdoc->DeleteChars(start, end - start);
        return start;
    }
    // Clear and DelCharBack check only the byte next to the caret. Cover
    // the entire character or CRLF that Document will actually remove.
    if (vs.ProtectionActive()) {
        if (backspace) {
            const auto start = pdoc->IsCrLf(position - 2) ? position - 2 : pdoc->NextPosition(position, -1);
            if (RangeContainsProtected(start, position)) return position;
        } else if (RangeContainsProtected(position, position + pdoc->LenChar(position))) {
            return Sci::invalidPosition;
        }
    }
    if (backspace)
        pdoc->DelCharBack(position);
    else
        pdoc->DelChar(position);
    return position;
}

namespace {
bool PreserveMixedRow(const core::Document& document, core::SelectionSegment range, bool endsWithBreak) {
    if (!BetweenCRAndLF(document, range)) return false;
    // The LF after the range either terminates the only replaced row or
    // belongs to an untouched blank row after a block of complete lines.
    const auto end = range.end.Position();
    return end == document.LineEndPosition(range.start.Position()) ||
           (endsWithBreak && document.CharAt(end - 1) == '\n');
}

bool NeedsInsertionFirst(const core::Document& document, core::SelectionSegment range, std::string_view text) {
    if (text.empty() || document.IsReadOnly()) return false;
    // Deleting the whole buffer resets per-line data. Inserting first
    // lets the original row follow any new line breaks as it does elsewhere.
    return CoversOnlyRow(document, range) || PreserveMixedRow(document, range, text.back() == '\n');
}
} // namespace

Sci::Position EditorControl::Core::InsertBeforeRemoving(Sci::Position start, Sci::Position end, std::string_view text,
                                                        ReplacementRange source) {
    std::optional<core::Selection> ranges;
    if (source == ReplacementRange::Target) ranges.emplace(sel);
    // Deleting first would temporarily join CR and LF and transfer
    // the row's markers to the preceding line. A leading LF can extend
    // the preceding CR immediately. A trailing CR joins the following LF
    // only when the old text is removed, keeping the original row alive.
    nativeBytes_.ReserveDeferredDeletion(start, end, static_cast<intptr_t>(text.size()), pdoc->IsCollectingUndo());
    const auto inserted = pdoc->InsertString(start, text);
    if (!inserted || !pdoc->DeleteChars(start + inserted, end - start)) {
        errorStatus = Scintilla::Status::Failure;
        return 0;
    }
    if (ranges) {
        // Preserve ReplaceTarget's delete-then-insert selection semantics.
        ranges->MovePositions(false, start, end - start);
        ranges->MovePositions(true, start, inserted);
        sel = std::move(*ranges);
    }
    return inserted;
}

std::optional<Sci::Position> EditorControl::Core::TryInsertBeforeRemoval(ReplacementRange source,
                                                                         std::string_view text) {
    const bool target = source == ReplacementRange::Target;
    // A one-row rectangle has the same physical replacement span as a
    // stream. Only a multi-row column needs separate deletions.
    if (!target && sel.IsRectangular() && sel.Count() > 1) return std::nullopt;
    const bool multiple = !target && additionalSelectionTyping && sel.Count() > 1;
    const auto range = target ? targetRange : StreamReplacementRange(additionalSelectionTyping);
    if (!NeedsInsertionFirst(*pdoc, range, text)) return std::nullopt;
    const auto start = range.start.Position();
    const auto end = range.end.Position();
    if (multiple && !nativeBytes_.Snapshot()->empty()) ReserveMultipleReplacements(1, range);
    const core::UndoGroup group(pdoc);
    const auto inserted = InsertBeforeRemoving(start, end, text, source);
    if (!inserted) return 0;
    if (target) {
        targetRange = core::SelectionSegment(start, start + inserted);
    } else if (multiple) {
        // The contiguous ranges now collapse behind the inserted text.
        // Track that point while clearing disjoint ranges on either side.
        sel.RangeMain() = core::SelectionRange(start + inserted);
        ClearSelection(true);
        SetEmptySelection(sel.MainCaret());
    } else {
        SetEmptySelection(start + inserted);
    }
    return inserted;
}

namespace {
void NormalizeRectangleRows(std::string& rows) {
    // PasteRectangular advances one row for CRLF but calculates padding
    // on both bytes. Use one separator per row. Newly created document
    // lines still use the document EOL, and counted input can contain NUL.
    size_t out = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        const char ch = rows[i];
        if (ch == '\r' && i + 1 < rows.size() && rows[i + 1] == '\n') ++i;
        rows[out++] = ch == '\r' ? '\n' : ch;
    }
    rows.resize(out);
}
} // namespace

core::SelectionSegment EditorControl::Core::StreamReplacementRange(bool keepAdditional) const {
    // ClearSelection includes the last EOL only for a single retained line range.
    const auto range = ReplacementLineRange(!keepAdditional).value_or(sel.RangeMain()).AsSegment();
    auto start = range.start.Position();
    auto end = range.end.Position();
    if (!keepAdditional || sel.Count() == 1 || range.start.VirtualSpace()) return range;
    // Disjoint selections cannot affect the two separators around this
    // replacement. Avoid allocating and sorting for that common case.
    for (size_t i = 0; i < sel.Count(); ++i) {
        const auto& other = sel.Range(i);
        if (i == sel.Main() || !other.Length() || other.End().Position() < start || other.Start().Position() > end)
            continue;
        // Adjacent ranges can jointly clear the row or remove one of
        // its separators. Include an empty main caret at either edge.
        start = end = 0;
        for (const auto* part : OrderedSelectionRanges(sel, SelectionOrder::Start)) {
            if (part != &sel.RangeMain() && !part->Length()) continue;
            const auto first = part->Start().Position();
            if (first > end) {
                if (end >= range.end.Position()) break;
                start = first;
            }
            end = std::max(end, part->End().Position());
        }
        break;
    }
    return core::SelectionSegment(start, end);
}

void EditorControl::Core::ReplaceSelection(Message message, uintptr_t wParam, intptr_t lParam) {
    // ClearSelection can skip protected ranges after deleting writable rows.
    if (vs.ProtectionActive() && ReplacementProtected(!sel.IsRectangular() && !additionalSelectionTyping)) return;
    if (message == Message::ReplaceRectangular) {
        const std::string_view rows(reinterpret_cast<const char*>(lParam), wParam);
        if (vs.ProtectionActive() && !rows.empty() && RectangularPasteProtected(rows, !additionalSelectionTyping, {}))
            return;
        if (TryReplaceColumnRow(rows)) return;
        // PasteRectangular discards the column before inserting the first byte.
        std::optional<CommandUndoGroup> column;
        if (!sel.IsRectangular() && additionalSelectionTyping && sel.Count() > 1 && sel.Empty()) column.emplace(*this);
        bool preserveRow = false;
        if (!rows.empty() && !sel.IsRectangular() && !sel.Empty()) {
            const auto range = StreamReplacementRange(additionalSelectionTyping);
            preserveRow = BetweenCRAndLF(*pdoc, range) || CoversOnlyRow(*pdoc, range);
        }
        // A virtual selection also needs its left edge realized before
        // PasteRectangular saves the origin, even when it spans columns.
        if (sel.Start().VirtualSpace() || (!sel.Empty() && (sel.IsRectangular() || preserveRow))) {
            EditorClipboard::ReadResult text{std::string(rows), true};
            // Direct replacement uses ClearSelection's default filtering
            // even when the clipboard preference is Paste Each.
            if (!sel.IsRectangular() && !sel.Empty()) FilterSelections();
            PasteText(text, std::nullopt, PastePlacement::Selection);
        } else {
            std::string normalized;
            if (rows.find("\r\n") != rows.npos) {
                normalized.assign(rows);
                NormalizeRectangleRows(normalized);
                wParam = normalized.size();
                lParam = reinterpret_cast<intptr_t>(normalized.data());
            }
            wxON_BLOCK_EXIT_OBJ0(nativeBytes_, NativeByteHistory::FinishRangeEdits);
            ReserveClearSelection(additionalSelectionTyping, normalized.empty() ? rows : std::string_view(normalized));
            wxON_BLOCK_EXIT_SET(convertPastes, convertPastes);
            convertPastes = false;
            wxON_BLOCK_EXIT_SET(keyInsertion_, keyInsertion_);
            keyInsertion_ = KeyInsertion::NewLine;
            // PasteRectangular returns to the original start byte, which
            // can now lie inside a character completed by the replacement.
            const auto revision = window_.DocumentRevision();
            const core::UndoGroup group(pdoc);
            ScintillaBase::WndProc(message, wParam, lParam);
            if (window_.DocumentRevision() != revision) RepairJoinedCharacters(window_);
        }
        return;
    }
    // The core collapses to the inserted byte end. A trailing CR or an
    // empty replacement can put that caret before a joined LF.
    const bool inserting = *reinterpret_cast<const char*>(lParam) != 0;
    if (inserting && vs.ProtectionActive() && ColumnInsertionProtected(window_, sel, ColumnInsertion::Main)) return;
    const auto following = pdoc->UCharAt(SelectionEnd().Position());
    const bool mayJoin = sel.Count() > 1 || sel.selType == core::Selection::SelTypes::lines || following == '\n' ||
                         core::UTF8IsTrailByte(following) ||
                         (!inserting && !sel.Empty() && window_.UsesNativeCharacterBoundaries());
    const core::UndoGroup group(pdoc);
    if (ReplaceMainText(ConstCharPtrFromSPtr(lParam)) && mayJoin) RepairJoinedCharacters(window_);
}

void EditorControl::Core::ReserveClearSelection(bool keepAdditional, std::optional<std::string_view> columnRows,
                                                size_t separators) {
    const auto raw = nativeBytes_.Snapshot();
    if (raw->empty() || pdoc->IsReadOnly()) return;
    // ClearSelection filters stream ranges before expanding line mode.
    // Even a secondary range before the insertion can shift native bytes.
    const auto count = sel.IsRectangular() || keepAdditional ? sel.Count() : 1;
    if (!columnRows) {
        if (count == 1) return ReserveSelectionReplacement(!keepAdditional);
        if (sel.Empty()) return;
    }
    const auto main = ReplacementLineRange(!keepAdditional).value_or(sel.RangeMain());
    const auto rangeAt = [&](size_t i) -> const core::SelectionRange& { return count == 1 ? main : sel.Range(i); };
    auto start = main.Start().Position();
    for (size_t i = 0; i < count; ++i)
        start = std::min(start, rangeAt(i).Start().Position());
    if (start >= raw->back().end) return;
    size_t insertions = 1;
    if (columnRows) {
        auto rows = *columnRows;
        const auto last = rows.find_last_not_of("\r\n");
        if (last == rows.npos && count == 1 && !separators) return;
        rows = last == rows.npos ? std::string_view{} : rows.substr(0, last + 1);
        const auto breaks = std::ranges::count_if(rows, [](char ch) { return ch == '\r' || ch == '\n'; });
        if (!breaks && sel.Empty() && !sel.Start().VirtualSpace()) return;
        // Appended lines cannot split any existing native ranges.
        const auto lines = pdoc->SciLineFromPosition(raw->back().end - 1) - pdoc->SciLineFromPosition(start) + 1;
        insertions = std::min<size_t>(breaks + 1, lines) + separators;
    }
    if (count > 1) return ReserveMultipleReplacements(insertions);
    nativeBytes_.ReserveRangeEdits(insertions);
    if (pdoc->IsCollectingUndo()) nativeBytes_.ReserveRangeDeletion(main.Start().Position(), main.End().Position());
}

void EditorControl::Core::ReserveMultipleReplacements(size_t insertions, std::optional<core::SelectionSegment> first) {
    nativeBytes_.ReserveRangeEdits(insertions);
    if (!pdoc->IsCollectingUndo()) return;
    // ClearSelection and EnterAtStreamRanges visit ranges in selection
    // order. Stack their Undo nodes in reverse. An insert-first replacement
    // consumes all ranges touching the main span before the disjoint ones.
    for (size_t i = sel.Count(); i-- > 0;) {
        const auto part = sel.Range(i).AsSegment();
        if (!first || part.end.Position() <= first->start.Position() || part.start.Position() >= first->end.Position())
            nativeBytes_.ReserveRangeDeletion(part.start.Position(), part.end.Position());
    }
    if (first) nativeBytes_.ReserveRangeDeletion(first->start.Position(), first->end.Position());
}

bool EditorControl::Core::TryReplaceColumnRow(std::string_view rows) {
    if (sel.Count() != 1 || !sel.RangeMain().Length() || sel.selType == core::Selection::SelTypes::lines ||
        sel.RangeMain().Start().VirtualSpace() || pdoc->IsReadOnly())
        return false;
    const auto range = sel.RangeMain().AsSegment();
    if (range.end.Position() > pdoc->LineEndPosition(range.start.Position())) return false;
    // PasteRectangular ignores trailing line breaks. With one physical
    // destination and one row, insert the counted bytes in a single edit
    // so the native byte history can be reserved before deletion.
    const auto last = rows.find_last_not_of("\r\n");
    if (last == rows.npos || rows.find_first_of("\r\n") < last) return false;
    const core::UndoGroup group(pdoc);
    if (ReplaceMainText(rows.substr(0, last + 1), PasteShape::rectangular)) RepairJoinedCharacters(window_);
    return true;
}

bool EditorControl::Core::ReplaceMainText(std::string_view text, PasteShape shape) {
    wxON_BLOCK_EXIT_OBJ0(nativeBytes_, NativeByteHistory::FinishRangeEdits);
    if (const auto replaced = TryInsertBeforeRemoval(ReplacementRange::Selection, text)) {
        if (!*replaced) return false;
    } else {
        if (!text.empty() || sel.Count() > 1) ReserveClearSelection(additionalSelectionTyping);
        ClearSelection();
        // ReplaceSel inserts at the physical byte without padding. Insertion
        // notifications consume virtual space, so the live caret can already
        // be partway through the inserted text when InsertString returns.
        const auto start = sel.MainCaret();
        const auto inserted = pdoc->InsertString(start, text);
        if (!inserted && !text.empty()) return false;
        SetEmptySelection(start + inserted);
    }
    if (shape == PasteShape::rectangular) SetEmptySelection(sel.MainCaret() - static_cast<Sci::Position>(text.size()));
    SetLastXChosen();
    EnsureCaretVisible();
    return true;
}

bool EditorControl::Core::ImeEditProtected(size_t characters) const {
    if (!vs.ProtectionActive()) return false;
    // An IME result is one word. Check every destination before starting
    // tentative history or overwriting even the first character.
    for (size_t i = 0; i < sel.Count(); ++i) {
        if (!additionalSelectionTyping && i != sel.Main()) continue;
        auto range = sel.Range(i);
        if (inOverstrike && range.Empty())
            range = core::SelectionRange(CharacterBoundary(range.caret.Position(), -1));
        else
            AlignCharacterRange(range);
        const auto start = range.Start().Position();
        auto end = range.End().Position();
        if (inOverstrike) {
            // The first scalar replaces a selection. Subsequent scalars
            // overwrite whole characters only up to the end of the line.
            const auto lineEnd = pdoc->LineEndPosition(end);
            for (size_t index = range.Empty() ? 0 : 1; index < characters && end < lineEnd; ++index)
                end = CharacterBoundary(end + 1, 1);
        }
        if (IsProtectedEdit(window_, start, end)) return true;
    }
    return false;
}

bool EditorControl::Core::CommitImeText(std::string_view encoded) {
    if (encoded.empty() || pdoc->IsReadOnly()) return false;
    const auto characters = core::UTF32Length(encoded);
    if (ImeEditProtected(characters)) return false;
    // A result can arrive without a preedit. Its punctuation must never
    // accept an outstanding completion.
    if (ac.Active()) AutoCompleteCancel();
    wxON_BLOCK_EXIT_SET(insertingImePhrase_, insertingImePhrase_);
    insertingImePhrase_ = characters > 1;
    const core::UndoGroup group(pdoc);
    return InsertImeCharacters(encoded, Scintilla::CharacterSource::ImeResult, {});
}

bool EditorControl::Core::InsertImeCharacters(std::string_view encoded, Scintilla::CharacterSource source,
                                              std::span<const unsigned char> indicators) {
    size_t index = 0;
    for (std::string_view remaining = encoded; !remaining.empty();) {
        const int bytes = core::UTF8BytesOfLead(static_cast<unsigned char>(remaining.front()));
        const auto revision = window_.DocumentRevision();
        Character(remaining.substr(0, bytes), source);
        if (window_.DocumentRevision() == revision) return false;
        if (!indicators.empty()) DrawImeIndicator(indicators[index], bytes);
        remaining.remove_prefix(bytes);
        index += core::UTF16LengthFromUTF8ByteCount(bytes);
    }
    return true;
}

void EditorControl::Core::Character(std::string_view text, Scintilla::CharacterSource source) {
    const auto insertion = additionalSelectionTyping ? StreamEdit::InsertEach : StreamEdit::InsertFiltered;
    RunStreamEdit(inOverstrike ? StreamEdit::Overtype : insertion, [&] {
        const auto range = sel.RangeMain().AsSegment();
        const auto start = range.start.Position();
        auto end = range.end.Position();
        // InsertCharacter clears the stored range without expanding a line
        // selection through its EOL. It also filters rectangles to their
        // main row when additional typing is off.
        const bool followsCR = start && pdoc->CharAt(start - 1) == '\r';
        const bool mayClearBuffer = start == 0 && (end != 0 || inOverstrike);
        if ((additionalSelectionTyping && sel.Count() > 1) || pdoc->IsReadOnly() ||
            (!followsCR && !mayClearBuffer && !vs.ProtectionActive())) {
            TypeCharacter(text, source);
            return;
        }
        if (inOverstrike && range.Empty() && !pdoc->IsPositionInLineEnd(start))
            end = window_.Send(Message::PositionAfter, start);
        // InsertCharacter filters secondary selections before checking protection.
        // Reject the actual replacement before filtering or reporting CharAdded.
        if (RangeContainsProtected(start, end)) return;
        const bool onlyRow = CoversOnlyRow(*pdoc, {start, end});
        if (text.empty() || (!onlyRow && !BetweenCRAndLF(*pdoc, {start, end}))) {
            TypeCharacter(text, source);
            return;
        }
        // Even a temporary separator discards Redo. Prepare the deletion,
        // any enclosing copy and the separator removal before that write.
        wxON_BLOCK_EXIT_OBJ0(nativeBytes_, NativeByteHistory::FinishSeparatedReplacement);
        TypedEnclosure enclosure;
        if (source == Scintilla::CharacterSource::DirectInput && text.size() == 1 && !range.Empty() &&
            !sel.IsRectangular() && TypingAssistance::CanEncloseSelection(text.front(), autoInsertMask)) {
            enclosure.start = start;
            enclosure.prepared = CopyDocumentRange(start, end);
            const auto length = end - start + EnclosureDelimiterBytes;
            enclosure.prepared.bytes.reserve(length);
            nativeBytes_.ExpectInsertion(start, length, EnclosedNativeRanges(enclosure.prepared.raw));
        }
        nativeBytes_.ReserveSeparatedReplacement(start, end, pdoc->IsCollectingUndo());
        const auto type = [&] { TypeCharacter(text, source, &enclosure); };
        if (onlyRow) {
            core::SelectionPosition separator(end);
            return WithTrackedSeparators({&separator, 1}, '\r', type);
        }
        // The core deletes the selection before typing or enclosing it.
        // Temporarily widen the following LF to keep the row's markers
        // without shifting the selection or the completion prefix.
        const core::UndoGroup group(pdoc);
        const auto suffix = pdoc->LengthNoExcept() - end;
        if (!pdoc->InsertString(end, "\r")) return;
        RunNativeOperation(type);
        const auto separator = pdoc->LengthNoExcept() - suffix - 1;
        if (separator > 0 && pdoc->IsCrLf(separator) && pdoc->CharAt(separator - 1) != '\r')
            pdoc->DeleteChars(separator, 1);
    });
}

void EditorControl::Core::CancelStaleCompletion() {
    // CharAdded and AutoCCharDeleted advance the prefix end after the edit.
    // Only let them renew a list that was still valid before the keystroke.
    if (ac.Active() && (sel.MainCaret() != window_.CompletionState().prefixEnd ||
                        (sel.RangeMain().caret.VirtualSpace() && ac.posStart - ac.startLen < sel.MainCaret())))
        AutoCompleteCancel();
}

namespace {
std::string IndentationBytes(const core::Document& doc, Sci::Position columns) {
    std::string padding;
    if (doc.useTabs) {
        padding.assign(columns / doc.tabInChars, '\t');
        columns %= doc.tabInChars;
    }
    padding.append(columns, ' ');
    return padding;
}

} // namespace

bool EditorControl::Core::PrepareVirtualIndentation(core::SelectionPosition pos, ReplacementRange source) {
    // RealizeVirtualSpace rebuilds a blank prefix with SetLineIndentation.
    // Keep CR and LF apart during that rewrite. The deletion moves the
    // virtual caret to the end of the new prefix and consumes its padding.
    const auto end = pos.Position();
    if (!pos.VirtualSpace() || pdoc->CharAt(end) != '\n') return true;
    const auto line = pdoc->SciLineFromPosition(end);
    const auto start = pdoc->LineStart(line);
    if (!start || start == end || pdoc->CharAt(start - 1) != '\r' || pdoc->GetLineIndentPosition(line) != end ||
        RangeContainsProtected(start, end))
        return true;
    const auto padding = IndentationBytes(*pdoc, pdoc->GetLineIndentation(line) + pos.VirtualSpace());
    if (source == ReplacementRange::Target) {
        // Targets do not follow edit notifications. Move to the new end
        // without consuming the pending native bytes for the actual insert.
        const auto inserted = InsertBeforeRemoving(start, end, padding, source);
        if (!inserted) return false;
        targetRange = core::SelectionSegment(start + inserted, start + inserted);
        return true;
    }
    wxON_BLOCK_EXIT_OBJ0(nativeBytes_, NativeByteHistory::FinishInsertion);
    return InsertBeforeRemoving(start, end, padding) != 0;
}

void EditorControl::Core::PadSharedIndentation(const std::vector<core::SelectionRange*>& ranges, bool singleLineOnly) {
    // RealizeVirtualSpace can replace all indentation with tabs. When a
    // second range touches that prefix, append spaces so each intermediate
    // column remains addressable and the original indentation survives.
    for (size_t i = ranges.size(); i > 1; --i) {
        const auto start = ranges[i - 1]->Start();
        if (!start.VirtualSpace()) continue;
        const auto line = pdoc->SciLineFromPosition(start.Position());
        if (ranges[i - 2]->End().Position() < pdoc->LineStart(line) ||
            pdoc->GetLineIndentPosition(line) != start.Position() ||
            (singleLineOnly && ranges[i - 1]->End().Position() > pdoc->LineEnd(line)))
            continue;
        pdoc->InsertString(start.Position(), std::string(static_cast<size_t>(start.VirtualSpace()), ' '));
    }
}

// Positions are in document order. Follow each temporary byte when another
// selection or auto-indentation can change the line number during the edit.
void EditorControl::Core::WithTrackedSeparators(std::span<core::SelectionPosition> positions, char separator,
                                                const auto& edit) {
    const core::UndoGroup group(pdoc);
    size_t widened = 0;
    RunNativeOperation([&] {
        for (auto& pos : positions) {
            pos.Add(static_cast<Sci::Position>(widened));
            if (!pdoc->InsertString(pos.Position(), std::string_view(&separator, 1))) return;
            ++widened;
        }
        wxON_BLOCK_EXIT_SET(trackedSeparators_, trackedSeparators_);
        trackedSeparators_ = positions;
        edit();
    });
    while (widened) {
        const auto pos = positions[--widened].Position();
        if (pos >= 0 && pdoc->CharAt(pos) == separator) pdoc->DeleteChars(pos, 1);
    }
}

bool EditorControl::Core::DeleteFollowingRows(Sci::Position start, Sci::Position end) {
    if (start != pdoc->LineStart(pdoc->SciLineFromPosition(start))) return pdoc->DeleteChars(start, end - start);
    // The retained last row is empty. Undo inserts the deleted rows at
    // its end, but an insertion at column zero moves the row's markers
    // past all inserted lines. Give that row a body for the duration of
    // the deletion, so Undo also restores the suffix after the same row.
    core::SelectionPosition position(start);
    wxON_BLOCK_EXIT_OBJ0(nativeBytes_, NativeByteHistory::FinishInsertion);
    nativeBytes_.ReserveDeferredDeletion(start, end, 1, pdoc->IsCollectingUndo());
    bool deleted = false;
    WithTrackedSeparators({&position, 1}, ' ', [&] { deleted = pdoc->DeleteChars(start + 1, end - start); });
    return deleted;
}

bool EditorControl::Core::PrepareVirtualInsertions(bool multiple) {
    if (!multiple) {
        const auto& main = sel.RangeMain();
        return main.Length() || PrepareVirtualIndentation(main.Start());
    }
    if (sel.Count() > 1) PadSharedIndentation(sel.SortedRanges());
    for (size_t i = 0; i < sel.Count(); ++i) {
        const auto& range = sel.Range(i);
        if (!range.Length() && !PrepareVirtualIndentation(range.Start())) return false;
    }
    return true;
}

void EditorControl::Core::ReserveInsertionHistory(std::span<core::SelectionRange* const> ranges, bool overtype) {
    const bool collecting = pdoc->IsCollectingUndo();
    if (!collecting && !rangeEnclosures_) return;
    // Typing and Paste Each visit the rightmost destination first.
    // Stack deletion records in the opposite order, including blank
    // indentation rebuilt when realizing virtual space.
    for (const auto* range : ranges) {
        const auto start = range->Start();
        if (RangeContainsProtected(*range)) continue;
        if (rangeEnclosures_ && range->Length()) {
            auto& copy = rangeEnclosures_->emplace_back();
            copy.bytes.reserve(range->Length() + EnclosureDelimiterBytes);
            nativeBytes_.ReserveRangeCopy(copy.raw, start.Position(), range->End().Position(), collecting);
        }
        if (!collecting) continue;
        if (start.VirtualSpace()) {
            const auto line = pdoc->SciLineFromPosition(start.Position());
            if (pdoc->GetLineIndentPosition(line) == start.Position())
                nativeBytes_.ReserveRangeDeletion(pdoc->LineStart(line), start.Position());
        }
        auto end = range->End().Position();
        if (overtype && range->Empty() && end < pdoc->LengthNoExcept() && !pdoc->IsPositionInLineEnd(end))
            end = CharacterBoundary(end + 1, 1, false);
        nativeBytes_.ReserveRangeDeletion(start.Position(), end);
    }
}

void EditorControl::Core::InsertCharacter(std::string_view text, Scintilla::CharacterSource source) {
    CancelStaleCompletion();
    const auto insert = [&] { ScintillaBase::InsertCharacter(text, source); };
    if (pdoc->IsReadOnly() || text.empty()) return insert();
    const bool multiple = sel.Count() > 1 && additionalSelectionTyping;
    const bool padding = multiple ? HasVirtualStart(sel) : sel.RangeMain().Start().VirtualSpace() != 0;
    const bool replacing = multiple && (inOverstrike || !sel.Empty());
    const auto rows = replacing ? SelectedRowsBetweenCRAndLF(inOverstrike) : std::vector<Sci::Line>{};
    const bool prepare = multiple && !nativeBytes_.Snapshot()->empty();
    wxON_BLOCK_EXIT0([&] {
        if (prepare) nativeBytes_.FinishRangeEdits();
    });
    if (prepare) {
        // Each delimiter can split a native run at a selection boundary.
        const size_t splits = rangeEnclosures_ ? EnclosureDelimiterBytes : 1;
        nativeBytes_.ReserveRangeEdits(sel.Count() * splits + rows.size());
        if (padding || replacing) ReserveInsertionHistory(sel.SortedRanges(), inOverstrike);
    }
    // Both typing and IME input can materialize virtual space inside the core.
    // Keep that padding and any earlier host-side preparation in the same edit.
    const core::UndoGroup paddingGroup(pdoc, padding);
    if (padding && !PrepareVirtualInsertions(multiple)) return;
    if (rows.empty()) return insert();
    // Row numbers stay stable only when no range removes a separator.
    for (size_t i = 0; i < sel.Count(); ++i) {
        const auto range = sel.Range(i).AsSegment();
        if (range.end.Position() > pdoc->LineEndPosition(range.start.Position())) {
            std::vector<core::SelectionPosition> separators;
            separators.reserve(rows.size());
            for (const auto line : rows)
                separators.emplace_back(pdoc->LineEnd(line));
            std::sort(separators.begin(), separators.end());
            return WithTrackedSeparators(separators, '\r', insert);
        }
    }
    const core::UndoGroup group(pdoc);
    // Widen the following separator. Inserting at the row start instead
    // would leave an overtype caret inside the new CRLF.
    WithSeparateRowEndings(rows, insert);
}

void EditorControl::Core::TypeCharacter(std::string_view text, Scintilla::CharacterSource source,
                                        TypedEnclosure* prepared) {
    const bool direct = source == Scintilla::CharacterSource::DirectInput;
    if (direct && text.size() == 1) StyleBeforeInput(text.front());
    if (vs.ProtectionActive() && !pdoc->IsReadOnly() &&
        ColumnInsertionProtected(window_, sel,
                                 additionalSelectionTyping ? ColumnInsertion::Each : ColumnInsertion::Main))
        return;
    // Keep InsertCharacter's undo group open until the new carets have
    // replaced line mode in the selection saved for Redo.
    const core::UndoGroup lineEdit(pdoc, sel.selType == core::Selection::SelTypes::lines);
    const auto revision = window_.DocumentRevision();
    const bool multiple = sel.Count() > 1 && additionalSelectionTyping;
    const bool enclose = direct && text.size() == 1 && !sel.Empty() &&
                         TypingAssistance::CanEncloseSelection(text.front(), autoInsertMask);
    if (sel.IsRectangular() && multiple && !pdoc->IsReadOnly()) {
        const CommandUndoGroup group(*this);
        {
            // Let InsertCharacter edit each range without projecting the
            // results onto a single column. Rectangles replace selected text
            // even for punctuation that would enclose a stream selection.
            auto& mode = sel.selType;
            wxON_BLOCK_EXIT_SET(mode, mode);
            wxON_BLOCK_EXIT_SET(autoInsertMask, autoInsertMask);
            mode = core::Selection::SelTypes::stream;
            autoInsertMask = 0;
            InsertCharacter(text, source);
        }
        if (window_.DocumentRevision() != revision) SyncColumnCarets();
    } else if (multiple && enclose && !nativeBytes_.Snapshot()->empty()) {
        std::vector<NativeTextCopy> copies;
        wxON_BLOCK_EXIT_SET(rangeEnclosures_, rangeEnclosures_);
        rangeEnclosures_ = &copies;
        InsertCharacter(text, source);
    } else if (direct && !multiple && (prepared || !nativeBytes_.Snapshot()->empty()) &&
               (inOverstrike || !sel.Empty())) {
        TypedEnclosure enclosed;
        wxON_BLOCK_EXIT_SET(typedEnclosure_, typedEnclosure_);
        wxON_BLOCK_EXIT_OBJ0(nativeBytes_, NativeByteHistory::FinishInsertion);
        typedEnclosure_ = prepared ? prepared : &enclosed;
        InsertCharacter(text, source);
    } else {
        InsertCharacter(text, source);
    }
    // InsertCharacter clears ranges individually. Release line mode when
    // they all became carets, but leave an enclosed selection intact.
    if (window_.DocumentRevision() != revision) sel.Reset();
    // Character events bypass WndProc's end-of-message selection snapshot.
    RememberCurrentSelectionForRedoOntoStack();
}

bool EditorControl::Core::DeleteColumn(Message message) {
    if (!sel.IsRectangular() || pdoc->IsReadOnly()) return false;
    const bool carets = sel.Empty();
    if (message == Message::Cut && carets) return false;
    const bool lineFragment = message == Message::DelLineLeft || message == Message::DelLineRight;
    if (lineFragment && !additionalSelectionTyping) return false;
    // A byte caret can split a UTF-8 or native character. Use the whole
    // character for the deletion and for detecting a possible CR/LF join.
    const auto deletionEdge = [&](Sci::Position caret, bool left) {
        return CharacterBoundary(caret, left ? 1 : -1, false);
    };
    // The core thins a selected rectangle even if every row is protected.
    if (sel.Count() == 1 && (carets || !vs.ProtectionActive())) {
        auto range = sel.RangeMain();
        if (carets || lineFragment) {
            if (deletionEdge(range.caret.Position(), false) == range.caret.Position()) return false;
        } else {
            AlignCharacterRange(range);
            if (range == sel.RangeMain()) return false;
        }
    }
    const auto fragment = [&](Sci::Position caret) {
        caret = deletionEdge(caret, message == Message::DelLineLeft);
        return message == Message::DelLineLeft ? std::pair{pdoc->LineStartPosition(caret), caret}
                                               : std::pair{caret, pdoc->LineEndPosition(caret)};
    };
    const auto joinsRows = [&](Sci::Position start, Sci::Position end) {
        return start > 0 && end > start && pdoc->CharAt(start - 1) == '\r' && pdoc->CharAt(end) == '\n';
    };
    if (lineFragment && !carets) {
        // Keep the core's selection and Redo rules for ordinary rectangles.
        // DelLineRight also realizes virtual space before checking for
        // text to delete, padding rows that end before the column.
        bool needsColumnEdit = false;
        for (size_t i = 0; i < sel.Count(); ++i) {
            const auto caret = sel.Range(i).caret;
            const auto [start, end] = fragment(caret.Position());
            const auto edge = message == Message::DelLineLeft ? end : start;
            if (edge != caret.Position() || joinsRows(start, end) || RangeContainsProtected(start, end) ||
                (message == Message::DelLineRight && caret.VirtualSpace())) {
                needsColumnEdit = true;
                break;
            }
        }
        if (!needsColumnEdit) return false;
    }
    const bool forward = carets && message == Message::Clear;

    // Check the whole character on every row before widening any range.
    if (!carets && !lineFragment && SelectionExpansionProtected()) return true;
    const bool prepare = !carets && !lineFragment && sel.Count() > 1 && !nativeBytes_.Snapshot()->empty();
    wxON_BLOCK_EXIT0([&] {
        if (prepare) nativeBytes_.FinishRangeEdits();
    });
    if (prepare) {
        // At most one temporary LF per row. Plan aligned deletions before
        // changing the live corners or inserting the first separator.
        nativeBytes_.ReserveRangeEdits(sel.Count());
        if (pdoc->IsCollectingUndo()) {
            for (size_t i = sel.Count(); i-- > 0;) {
                auto range = sel.Range(i);
                if (!range.Length()) continue;
                AlignCharacterRange(range);
                if (!RangeContainsProtected(range))
                    nativeBytes_.ReserveRangeDeletion(range.Start().Position(), range.End().Position());
            }
        }
    }
    const CommandUndoGroup group(*this);
    for (size_t i = 0; i < sel.Count(); ++i) {
        if (!lineFragment && !carets && sel.Range(i).Length()) AlignCharacterRange(sel.Range(i));
        const auto range = sel.Range(i);
        auto start = range.Start().Position();
        if (carets && !lineFragment && range.caret.VirtualSpace()) continue;
        auto end = range.End().Position();
        if (lineFragment) {
            std::tie(start, end) = fragment(range.caret.Position());
        } else if (forward) {
            start = deletionEdge(start, false);
            if (pdoc->IsPositionInLineEnd(start)) continue;
            end = window_.Send(Message::PositionAfter, start);
        } else if (carets) {
            // Backspace still runs through the core for indentation and
            // virtual space. Only a caret before LF can join two rows.
            end = deletionEdge(end, true);
            if (end != range.caret.Position()) sel.Range(i) = core::SelectionRange(end);
            if (pdoc->CharAt(end) != '\n') continue;
            const auto line = pdoc->SciLineFromPosition(end);
            start = pdoc->LineStart(line);
            if (!start || start == end || pdoc->CharAt(start - 1) != '\r') continue;
            // Preserve the separator only if the core will erase the whole row.
            // A single tab may occupy more than one indentation step.
            const auto column = window_.Send(Message::GetColumn, end, line);
            const auto edit = pdoc->PlanBackSpace(end, line, column, false);
            using Kind = core::Document::BackSpaceEdit::Kind;
            const bool clearsRow =
                (edit.kind == Kind::Indent && edit.value == 0) || (edit.kind == Kind::Spaces && edit.value == start) ||
                (edit.kind == Kind::Character && window_.Send(Message::PositionBefore, end) == start);
            if (!clearsRow) continue;
        }
        if (RangeContainsProtected(start, end)) continue;
        // A writable short row still collapses to its virtual caret even
        // when there are no physical bytes to delete to the right.
        if (message == Message::DelLineLeft) sel.Range(i).ClearVirtualSpace();
        if (message == Message::DelLineRight) sel.Range(i) = core::SelectionRange(range.caret);
        if (end <= start) continue;
        // When clearing the entire row, finish the preceding CR first so
        // the retained LF cannot disappear into it. Nonempty ranges move
        // past the insertion automatically, empty carets stay before it.
        if (joinsRows(start, end)) {
            if (!pdoc->InsertString(start, "\n")) return true;
            if (forward || lineFragment) {
                ++start;
                ++end;
                sel.Range(i) = core::SelectionRange(start);
            }
        }
        if (lineFragment)
            pdoc->DeleteChars(start, end - start);
        else if (forward)
            DeleteCharacterAt(start, false);
    }
    if (!forward && !lineFragment) {
        // Keep the actual start of each cleared range until we can
        // check whether a single column still represents every caret.
        auto& mode = sel.selType;
        wxON_BLOCK_EXIT_SET(mode, mode);
        wxON_BLOCK_EXIT_SET(additionalSelectionTyping, additionalSelectionTyping);
        mode = core::Selection::SelTypes::stream;
        additionalSelectionTyping = true;
        if (message == Message::Cut) {
            // PrepareCut already published the original column.
            ClearSelection(true);
        } else {
            // Rectangular Backspace never crosses a line start.
            ScintillaBase::WndProc(carets ? Message::DeleteBackNotLine : message, 0, 0);
        }
    }
    // A protected row can still hold selected text. Project onto a
    // thin column only when every range really is a caret.
    const auto mode = sel.selType;
    SyncColumnRanges(sel.Empty() ? core::Selection::SelTypes::thin : mode);
    if (forward || lineFragment) {
        if (sel.IsRectangular()) sel.selType = mode;
        ShowCaretAtCurrentPosition();
        SetLastXChosen();
        EnsureCaretVisible();
    }
    return true;
}

bool EditorControl::Core::DeleteSelectedCaretLine() {
    const auto caretLine = pdoc->SciLineFromPosition(sel.MainCaret());
    const auto start = pdoc->LineStart(caretLine);
    const auto end = pdoc->LineStart(caretLine + 1);
    // Editor::LineDelete deletes the entire caret row without checking styles.
    if (RangeContainsProtected(start, end)) return true;
    const auto deleteEnd = LineDeletionEnd(window_, start, end);
    // Only a single stream range needs no shape or caret repair.
    if (sel.selType == core::Selection::SelTypes::stream && sel.Count() == 1 && deleteEnd == end) return false;
    if (start == end) return true;

    if (ac.Active()) AutoCompleteCancel();
    if (ct.inCallTipMode) ct.CallTipCancel();
    // Delete Line acts on the main caret regardless of secondary text
    // or typing preferences. Preserve the remaining main rows in line mode.
    const bool whole = sel.selType == core::Selection::SelTypes::lines;
    const auto anchorLine = pdoc->SciLineFromPosition(sel.RangeMain().anchor.Position());
    if (whole && caretLine == anchorLine) {
        // Delete Line always retains secondary ranges.
        ClearExactLineRange(start, deleteEnd, true);
        return true;
    }
    const core::UndoGroup group(pdoc);
    if (!pdoc->DeleteChars(start, deleteEnd - start)) return true;
    if (!whole) {
        // Losing the caret row can leave a collapsed range that the
        // original column corners can no longer reproduce on Redo.
        SyncEditedColumn();
        RepairJoinedCharacters(window_);
        return true;
    }
    // LineDelete removes just the caret row. The previous exclusive end
    // would otherwise select the following row on the next Delete.
    if (caretLine < anchorLine) {
        SetSelection(pdoc->LineStart(caretLine), pdoc->LineEnd(anchorLine - 1));
    } else {
        SetSelection(pdoc->LineEnd(caretLine - 1), pdoc->LineStart(anchorLine));
    }
    return true;
}

void EditorControl::Core::RepairAfterDeletion(Sci::Line previousLineCount) {
    if (pdoc->LinesTotal() < previousLineCount || window_.UsesNativeCharacterBoundaries()) {
        RepairJoinedCharacters(window_);
        return;
    }
    // Removing bytes between UTF-8 fragments can complete a character
    // without removing a line break or touching a native byte run.
    for (size_t i = 0; i < sel.Count(); ++i) {
        const auto& range = sel.Range(i);
        if (core::UTF8IsTrailByte(pdoc->UCharAt(range.caret.Position())) ||
            core::UTF8IsTrailByte(pdoc->UCharAt(range.anchor.Position()))) {
            RepairJoinedCharacters(window_);
            return;
        }
    }
}

bool EditorControl::Core::DeletionMayJoinCharacters(Message message) {
    using enum Scintilla::Message;
    auto caret = sel.MainCaret();
    // Deleting from a native trail consumes the whole pair. Check for a
    // possible join at the same edge used by DeleteCharacterAt and DeleteNativeWordOrLine.
    if (message == Clear || message == DelWordRight || message == DelWordRightEnd || message == DelLineRight) {
        caret = window_.NativeCharacterBoundary(caret, -1);
    } else if (message == DeleteBack || message == DeleteBackNotLine || message == DelWordLeft ||
               message == DelLineLeft) {
        caret = window_.NativeCharacterBoundary(caret, 1);
    }
    if (message == DeleteBack || message == DeleteBackNotLine || message == DelWordLeft) {
        if (core::UTF8IsTrailByte(pdoc->UCharAt(caret))) return true;
    } else if (message == Clear || message == DelWordRight || message == DelWordRightEnd) {
        // A complete multibyte character before the caret cannot join a suffix.
        if (caret > 0 && pdoc->UCharAt(caret - 1) >= 0x80 && pdoc->NextPosition(caret, -1) == caret - 1) return true;
    }
    switch (message) {
    case DelLineLeft:
    case DelWordLeft:
        return sel.Count() > 1 || pdoc->CharAt(caret) == '\n' || window_.UsesNativeCharacterBoundaries();
    case DelLineRight:
    case DelWordRight:
    case DelWordRightEnd:
        return sel.Count() > 1 || (caret > 0 && pdoc->CharAt(caret - 1) == '\r') ||
               window_.UsesNativeCharacterBoundaries();
    case Clear:
    case DeleteBack:
    case DeleteBackNotLine:
        // Preserve the core's coalescing of ordinary single-character edits.
        if (sel.Count() > 1 || !sel.Empty()) return true;
        // Smart backspace can remove up to an indent step of spaces or
        // tabs. Check the byte before that run as well as the last character.
        if (message != Clear && pdoc->backspaceUnindents && caret > 1) {
            const bool lf = pdoc->CharAt(caret) == '\n';
            const auto raw = RawNativeBytes();
            if (lf || (window_.UsesNativeCharacterBoundaries() && NativeByteRuns::Intersects(*raw, caret, caret + 1))) {
                const auto limit = std::max<Sci::Position>(0, caret - pdoc->IndentSize());
                auto start = caret;
                while (start > limit && (pdoc->CharAt(start - 1) == ' ' || pdoc->CharAt(start - 1) == '\t'))
                    --start;
                if (start > 0 && start < caret &&
                    (lf ? pdoc->CharAt(start - 1) == '\r' : NativeByteRuns::Intersects(*raw, start - 1, start)))
                    return true;
            }
        }
        if (window_.UsesNativeCharacterBoundaries()) {
            const auto raw = RawNativeBytes();
            const auto start = message == Clear ? caret : window_.Send(PositionBefore, caret);
            const auto end = message == Clear ? window_.Send(PositionAfter, caret) : caret;
            if (NativeByteRuns::Intersects(*raw, start - 1, start) && NativeByteRuns::Intersects(*raw, end, end + 1))
                return true;
        }
        if (message == Clear)
            return caret > 0 && pdoc->CharAt(caret - 1) == '\r' &&
                   pdoc->CharAt(SnapToCharacterBoundary(window_, caret + 1, BoundaryDirection::Forward)) == '\n';
        return caret > 1 && pdoc->CharAt(caret) == '\n' &&
               pdoc->CharAt(SnapToCharacterBoundary(window_, caret - 1, BoundaryDirection::Backward) - 1) == '\r';
    default:
        return false;
    }
}

int EditorControl::Core::ApplyBackspace(Message message) {
    const auto erase = [&] { return ScintillaBase::KeyCommand(message); };
    if (!DeletingAtCarets()) return WithSelectionDeletion(erase);
    if (!(pdoc->backspaceUnindents & backspaceUnindent) || pdoc->IsReadOnly()) return erase();
    std::vector<core::SelectionPosition> separators;
    for (size_t i = 0; i < sel.Count(); ++i) {
        if (!additionalSelectionTyping && i != sel.Main()) continue;
        const auto caret = sel.Range(i).caret;
        if (caret.VirtualSpace() || !caret.Position()) continue;
        const auto line = pdoc->SciLineFromPosition(caret.Position());
        const auto start = pdoc->LineStart(line);
        if (!start || start == caret.Position() || pdoc->CharAt(start - 1) != '\r') continue;
        const auto end = pdoc->LineEnd(line);
        if (pdoc->CharAt(end) != '\n' || pdoc->GetLineIndentPosition(line) != end || RangeContainsProtected(start, end))
            continue;
        // Rewriting indentation rebuilds the whole prefix even from an interior
        // caret. Only a final stop within one step clears it permanently.
        if (caret.Position() == end && pdoc->GetLineIndentation(line) <= pdoc->IndentSize()) continue;
        // Extend the preceding CR. Inserting at the end would consume a
        // virtual column before Backspace can distinguish it from real text.
        separators.emplace_back(start);
    }
    if (separators.empty()) return erase();
    std::sort(separators.begin(), separators.end());
    separators.erase(std::unique(separators.begin(), separators.end()), separators.end());
    int result = 0;
    WithTrackedSeparators(separators, '\n', [&] {
        FollowWidenedLineStarts();
        result = erase();
    });
    return result;
}

int EditorControl::Core::KeyCommand(Message message) {
    using enum Scintilla::Message;
    // CutAllowLine dispatches LineDelete here directly after publishing the line.
    if (message == LineDelete && DeleteSelectedCaretLine()) return 0;
    if (message == FormFeed) {
        // The core dispatches this key as AddChar. Keep its popup dismissal
        // and use the same overtype boundaries and column carets as typing.
        if (ac.Active()) AutoCompleteCancel();
        if (ct.inCallTipMode) ct.CallTipCancel();
        Character("\f");
        return 0;
    }
    StreamEdit mode;
    if (message == SelectionDuplicate)
        mode = StreamEdit::SelectionEach;
    else if (message == UpperCase || message == LowerCase)
        mode = StreamEdit::MapText;
    // Completion still calls DelCharBack. Align ranges and remember
    // filtered carets before the popup handles the deletion.
    else if (message == DeleteBack || message == DeleteBackNotLine) {
        CancelStaleCompletion();
        mode = StreamEdit::Backspace;
    } else if (ac.Active())
        return RunPreparedKeyCommand(message);
    else if (message == Tab)
        mode = StreamEdit::InsertEach;
    else if (message == NewLine)
        mode = sel.IsRectangular() || !additionalSelectionTyping ? StreamEdit::InsertFiltered : StreamEdit::InsertEach;
    else
        return RunPreparedKeyCommand(message);

    int result = 0;
    RunStreamEdit(mode, [&] { result = RunPreparedKeyCommand(message); });
    return result;
}

int EditorControl::Core::RunPreparedKeyCommand(Message message) {
    using enum Scintilla::Message;
    if ((message == Tab || message == BackTab || message == LineIndent || message == LineDedent ||
         message == NewLine) &&
        vs.ProtectionActive() && !pdoc->IsReadOnly() && !((message == Tab || message == NewLine) && ac.Active())) {
        if (message == NewLine) {
            // Enter inserts an EOL even if ClearSelection skips a protected
            // range. Check before dropping any secondary rows or corners.
            if (ReplacementProtected(sel.IsRectangular() || !additionalSelectionTyping) ||
                ColumnInsertionProtected(window_, sel, ColumnInsertion::Main))
                return 0;
        } else if (IndentTouchesProtected(message)) {
            return 0;
        }
    }
    if ((message == Tab || message == BackTab) && sel.Count() > 1 && sel.selType == core::Selection::SelTypes::stream &&
        !ac.Active()) {
        if (!pdoc->IsReadOnly()) return TabAtStreamRanges(message);
        // Even a rejected indent can move carets to the same stop. Do not
        // let the first edit after unlocking run twice at that position.
        const auto result = ApplyKeyCommand(message);
        RemoveDuplicateCarets(sel);
        return result;
    }
    // Save ranges only when the command can change them before its first
    // edit. Keep ordinary typing and single-caret deletion allocation-free here.
    switch (message) {
    case NewLine:
    case DelLineLeft:
    case DelWordLeft:
        // Enter and leftward deletion clear virtual space first.
        if (sel.Count() == 1 && !(message == NewLine && sel.IsRectangular()) && !sel.RangeMain().caret.VirtualSpace() &&
            !sel.RangeMain().anchor.VirtualSpace())
            return ApplyKeyCommand(message);
        break;
    case DelLineRight:
    case DelWordRight:
    case DelWordRightEnd:
        // Rightward deletion collapses each range to its caret.
        if (sel.Count() == 1 && sel.Empty()) return ApplyKeyCommand(message);
        break;
    default:
        return ApplyKeyCommand(message);
    }
    int result = 0;
    RunSelectionEdit([&] {
        // Enter and leftward deletion discard virtual columns before the
        // first edit. Preserve the original rightward deletion history.
        std::optional<CommandUndoGroup> selection;
        if (!sel.IsRectangular() && (message == NewLine || message == DelLineLeft || message == DelWordLeft)) {
            for (size_t i = 0; i < sel.Count(); ++i) {
                if (sel.Range(i).caret.VirtualSpace() || sel.Range(i).anchor.VirtualSpace()) {
                    selection.emplace(*this, false);
                    break;
                }
            }
        }
        result = ApplyKeyCommand(message);
    });
    return result;
}

int EditorControl::Core::EnterAtStreamRanges(std::span<const size_t> order) {
    // ClearSelection merges carets that meet after deleting adjacent
    // ranges. Clear them individually so NewLine still sees every site.
    std::vector<core::SelectionRange> inserted(order.size());
    const core::UndoGroup group(pdoc);
    for (size_t i = 0; i < sel.Count(); ++i)
        ClearSelectionRange(sel.Range(i));
    // Match ClearSelection's exit from line mode without merging the
    // temporarily coincident carets before their separate insertions.
    sel.Reset();
    const int result = ScintillaBase::KeyCommand(Message::NewLine);
    if (sel.Count() == order.size() && sel.Empty()) {
        // At the same byte each new line break precedes the previous one.
        // Map the final positions back to the original range owners.
        for (size_t i = 0; i < sel.Count(); ++i)
            inserted[i] = sel.Range(i);
        std::sort(inserted.begin(), inserted.end());
        for (size_t i = 0; i < sel.Count(); ++i)
            sel.Range(order[i]) = inserted[i];
        SetLastXChosen();
        EnsureCaretVisible();
    }
    return result;
}

int EditorControl::Core::ApplyTab() {
    const auto indent = [&] {
        const bool native = window_.nativeBufferCodePage_ && *window_.nativeBufferCodePage_ != Scintilla::CpUtf8;
        keyInsertion_ =
            !pdoc->useTabs && native && !RawNativeBytes()->empty() ? KeyInsertion::TabSpaces : KeyInsertion::None;
        return ApplyIndent(Message::Tab);
    };
    if (pdoc->IsReadOnly()) return indent();
    wxON_BLOCK_EXIT_OBJ0(nativeBytes_, NativeByteHistory::FinishSeparatedReplacement);
    // Inspect the actual ranges after TabAtStreamRanges has ordered
    // carets and combined blocks. One range can cover the whole row
    // even when another caret sits at its endpoint.
    const bool single = sel.Count() == 1;
    const bool empty = sel.Empty();
    if (!single || empty) ReserveIndentEdits(Message::Tab);
    if (empty || (!single && pdoc->LinesTotal() != 1)) return indent();
    for (size_t i = 0; i < sel.Count(); ++i) {
        const auto range = sel.Range(i).AsSegment();
        if (CoversOnlyRow(*pdoc, range) || (single && PreserveMixedRow(*pdoc, range, false))) {
            // Editor::Indent deletes the selection before measuring
            // the next tab stop. Keep the row alive through both edits.
            core::SelectionPosition separator(range.end.Position());
            if (single)
                nativeBytes_.ReserveSeparatedReplacement(range.start.Position(), range.end.Position(),
                                                         pdoc->IsCollectingUndo());
            int result = 0;
            WithTrackedSeparators({&separator, 1}, '\r', [&] { result = indent(); });
            return result;
        }
    }
    if (single) ReserveIndentEdits(Message::Tab);
    return indent();
}

int EditorControl::Core::ApplyKeyCommand(Message message) {
    wxON_BLOCK_EXIT_SET(keyInsertion_, keyInsertion_);
    // Lines selections omit the last EOL. Even a single row is a block,
    // otherwise Editor::Indent replaces its entire text with a tab.
    if (sel.selType == core::Selection::SelTypes::lines) {
        if (message == Message::Tab && !ac.Active()) message = Message::LineIndent;
        if (message == Message::BackTab) message = Message::LineDedent;
    }
    if (message == Message::NewLine) {
        std::optional<CommandUndoGroup> columnEnter;
        // Completion may reject Enter or redispatch it as a real newline.
        // Keep the column until that decision has been made.
        if (sel.IsRectangular() && !ac.Active()) {
            if (pdoc->IsReadOnly()) {
                pdoc->CheckReadOnly();
                return 0;
            }
            // NewLine keeps only the main row. Drop the rectangle's corners
            // too, so indentation and Redo see the new caret, not the old column.
            columnEnter.emplace(*this);
            const auto main = sel.RangeMain();
            InvalidateWholeSelection();
            sel.Clear();
            sel.SetSelection(main);
        }
        // Enter deletes the remaining selection before inserting its EOL.
        wxON_BLOCK_EXIT_OBJ0(nativeBytes_, NativeByteHistory::FinishSeparatedReplacement);
        // Multi-caret indentation uses the target for each insertion.
        wxON_BLOCK_EXIT_SET(targetRange, targetRange);
        window_.typing_.BeginNewLine();
        StyleBeforeInput('\n');
        // On the only row, appending a temporary separator would make it
        // part of a whole-line selection. Keep it before the row instead.
        const bool before = pdoc->LinesTotal() == 1 || pdoc->eolMode == Scintilla::EndOfLine::Cr;
        std::vector<core::SelectionPosition> separators;
        std::vector<size_t> order;
        bool adjoining = false;
        if (!ac.Active() && !pdoc->IsReadOnly() && !sel.IsRectangular() && !sel.Empty()) {
            const auto preserve = [&](core::SelectionSegment range) {
                if (CoversOnlyRow(*pdoc, range) || PreserveMixedRow(*pdoc, range, true))
                    separators.emplace_back(before ? range.start.Position() : range.end.Position());
            };
            if (!additionalSelectionTyping || sel.Count() == 1) {
                const auto range = ReplacementLineRange(true).value_or(sel.RangeMain()).AsSegment();
                preserve(range);
                if (!separators.empty())
                    nativeBytes_.ReserveSeparatedReplacement(range.start.Position(), range.end.Position(),
                                                             pdoc->IsCollectingUndo(), before);
            } else {
                order.resize(sel.Count());
                std::iota(order.begin(), order.end(), size_t{});
                std::ranges::sort(order, {}, [&](size_t i) { return sel.Range(i).Start(); });
                // Enter clears every selection before inserting any EOL.
                // Check the combined deletion, but keep one insertion per range.
                auto removed = sel.Range(order.front()).AsSegment();
                for (size_t i = 1; i < order.size(); ++i) {
                    const auto next = sel.Range(order[i]).AsSegment();
                    if (removed.end.Position() == next.start.Position()) {
                        adjoining = true;
                        removed.end = next.end;
                    } else {
                        preserve(removed);
                        removed = next;
                    }
                }
                preserve(removed);
            }
        }
        if (!ac.Active() && !pdoc->IsReadOnly() && additionalSelectionTyping && sel.Count() > 1 &&
            !nativeBytes_.Snapshot()->empty()) {
            // Prepare every EOL before widening any mixed rows.
            ReserveMultipleReplacements(sel.Count() + separators.size());
        }
        const auto enter = [&] {
            if (!ac.Active() && !nativeBytes_.Snapshot()->empty())
                ReserveSelectionReplacement(!additionalSelectionTyping);
            wxON_BLOCK_EXIT_SET(keyInsertion_, keyInsertion_);
            keyInsertion_ = KeyInsertion::NewLine;
            if (adjoining) return EnterAtStreamRanges(order);
            // NewLine skips ClearSelection when the retained rows are
            // empty. Finish line mode before the new carets reach Redo.
            const bool blank = sel.selType == core::Selection::SelTypes::lines && sel.RangeMain().Empty() &&
                               !ac.Active() && !pdoc->IsReadOnly();
            const core::UndoGroup group(pdoc, blank);
            const auto revision = window_.DocumentRevision();
            const auto result = ScintillaBase::KeyCommand(message);
            if (blank && window_.DocumentRevision() != revision) sel.Reset();
            return result;
        };
        int result = 0;
        if (!separators.empty()) {
            // Keep the selected line alive through ClearSelection. Leave
            // the side that would join the new EOL untouched so InsertCheck
            // still widens that EOL and the caret follows both bytes.
            WithTrackedSeparators(separators, before ? '\n' : '\r', [&] { result = enter(); });
        } else {
            result = enter();
        }
        RememberCurrentSelectionForRedoOntoStack();
        return result;
    }
    if (message == Message::Tab && !ac.Active()) return ApplyTab();
    if (message == Message::LineDuplicate || (message == Message::SelectionDuplicate && sel.Empty()))
        keyInsertion_ = KeyInsertion::DuplicateLine;
    else
        keyInsertion_ = KeyInsertion::None;
    if (message == Message::LineIndent || message == Message::LineDedent || message == Message::BackTab) {
        wxON_BLOCK_EXIT_OBJ0(nativeBytes_, NativeByteHistory::FinishRangeEdits);
        return message == Message::BackTab ? ApplyIndent(message) : IndentCaretLines(message);
    }
    const bool deleting = DeletionMayJoinCharacters(message);
    const auto lines = deleting ? pdoc->LinesTotal() : 0;
    const bool duplicate =
        (message == Message::LineDuplicate || message == Message::SelectionDuplicate) && !pdoc->IsReadOnly();
    const bool duplicateRows = duplicate && message == Message::SelectionDuplicate && MainSelectsWholeRows(sel);
    if (duplicate && vs.ProtectionActive()) {
        // Copying protected bytes is allowed. Check every destination
        // before either Duplicate or the native-byte path inserts a copy.
        const bool line = keyInsertion_ == KeyInsertion::DuplicateLine;
        for (size_t i = 0; i < sel.Count(); ++i) {
            if (duplicateRows && i != sel.Main()) continue;
            const auto& range = sel.Range(i);
            if (!line && !range.Length()) continue;
            const auto pos = line ? pdoc->LineEndPosition(range.caret.Position()) : range.End().Position();
            if (IsProtectedEdit(window_, pos, pos)) return 0;
        }
    }
    const bool duplicateColumn = duplicate && keyInsertion_ == KeyInsertion::DuplicateLine && sel.IsRectangular();
    const auto before = duplicateColumn ? pdoc->LengthNoExcept() : 0;
    auto corners = duplicateColumn ? sel.RectangularCopy() : core::SelectionRange{};
    const core::UndoGroup group(pdoc, deleting || duplicate);
    const bool reverse = message == Message::LineReverse && !pdoc->IsReadOnly();
    if (reverse) ReverseSelectedLines();
    if (duplicateRows) DuplicateSelectedLines();
    const bool handled = reverse || duplicateRows ||
                         (duplicate && keyInsertion_ == KeyInsertion::DuplicateLine && DuplicateCaretLines()) ||
                         (message == Message::LineTranspose && TransposeAcrossMixedEndings()) ||
                         (message == Message::UpperCase && MapSelectionText(CaseMapping::upper)) ||
                         (message == Message::LowerCase && MapSelectionText(CaseMapping::lower)) ||
                         DeleteNativeWordOrLine(message) || MoveNativeCharacter(message) || MoveNativeWord(message);
    int result = 0;
    if (message == Message::DeleteBack || message == Message::DeleteBackNotLine) {
        result = ApplyBackspace(message);
    } else if (duplicate && sel.IsRectangular() && !duplicateColumn) {
        // Duplicate uses the last byte of the bottom row as a corner.
        // A rectangle drawn from the top right ends at the left edge
        // instead. Let the per-row ranges track the original text.
        const CommandUndoGroup history(*this);
        {
            auto& mode = sel.selType;
            wxON_BLOCK_EXIT_SET(mode, mode);
            mode = core::Selection::SelTypes::stream;
            result = ScintillaBase::KeyCommand(message);
        }
        sel.Rectangular() = core::SelectionRange(sel.Range(sel.Count() - 1).caret, sel.Range(0).anchor);
        SetRectangularRange();
        RestoreNativeRectangleRanges();
    } else if (!handled) {
        result = ScintillaBase::KeyCommand(message);
    }
    // An unmarked outer row can still project a column through native bytes.
    if (!handled && message >= Message::LineDownRectExtend && message <= Message::PageDownRectExtend)
        RestoreNativeRectangleRanges();
    // CursorUpOrDown and PageMove project the preferred x onto a new row.
    // Keep that x for the return trip even if the hit splits a native pair.
    const bool vertical = (message >= Message::LineDown && message <= Message::LineUpExtend) ||
                          (message >= Message::PageUp && message <= Message::PageDownExtend) ||
                          (message >= Message::StutteredPageUp && message <= Message::StutteredPageDownExtend);
    // Home/End and paragraph jumps can retain a byte-oriented anchor,
    // including when selection extension is enabled by the selection mode.
    const bool boundary = (message >= Message::Home && message <= Message::DocumentEndExtend) ||
                          message == Message::VCHome || message == Message::VCHomeExtend ||
                          (message >= Message::HomeDisplay && message <= Message::HomeWrap) ||
                          (message >= Message::HomeWrapExtend && message <= Message::VCHomeWrapExtend) ||
                          message == Message::VCHomeDisplay || message == Message::VCHomeDisplayExtend ||
                          (message >= Message::ParaDown && message <= Message::ParaUpExtend);
    if (vertical || (boundary && !handled)) AlignStreamRanges(true);
    // LineScroll calls MoveCaretInsideView(false). Preserve the requested
    // viewport even when the caret now sits at its top or bottom edge.
    if (message == Message::LineScrollUp || message == Message::LineScrollDown) AlignStreamRanges(false);
    if (deleting) RepairAfterDeletion(lines);
    if (duplicateColumn && pdoc->LengthNoExcept() > before) {
        // A virtual caret can consume the inserted EOL and land on the copy
        // before Duplicate advances it again. Keep the original virtual
        // columns and shift just the bottom corner by the inserted bytes.
        auto& bottom = corners.anchor > corners.caret ? corners.anchor : corners.caret;
        bottom.Add(pdoc->LengthNoExcept() - before);
        sel.Rectangular() = corners;
        SetRectangularRange();
    }
    // Virtual columns consume inserted bytes, which may split CRLF or a character.
    if (duplicate) {
        FixSelectionBoundaries(window_);
        MergeStreamCaretsAfterEdit();
    }
    // Editor::WndProc returns directly for key commands, bypassing its final
    // selection snapshot. Record it before navigation or a UI update can intervene.
    RememberCurrentSelectionForRedoOntoStack();
    return result;
}

bool EditorControl::Core::EditingKey(const wxKeyEvent& event) {
    if (event.MetaDown()) return false;
    if (HandleApplicationKey(event)) return true;
    const auto key = CoreKeyCode(event.GetKeyCode());
    if (!key) return false;
    bool consumed = false;
    KeyDownWithModifiers(*key, KeyModifiers(event), &consumed);
    return consumed;
}

bool EditorControl::Core::Navigation(const wxKeyEvent& event) {
    if (event.MetaDown()) return false;
    Scintilla::Keys coreKey;
    switch (event.GetKeyCode()) {
        using enum Scintilla::Keys;
    case WXK_LEFT:
        coreKey = Left;
        break;
    case WXK_RIGHT:
        coreKey = Right;
        break;
    case WXK_UP:
        coreKey = Up;
        break;
    case WXK_DOWN:
        coreKey = Down;
        break;
    case WXK_HOME:
        coreKey = Home;
        break;
    case WXK_END:
        coreKey = End;
        break;
    case WXK_PAGEUP:
        coreKey = Prior;
        break;
    case WXK_PAGEDOWN:
        coreKey = Next;
        break;
    default:
        return false;
    }
    bool consumed = false;
    KeyDownWithModifiers(coreKey,
                         static_cast<Scintilla::KeyMod>((event.ControlDown() ? 2 : 0) | (event.ShiftDown() ? 1 : 0) |
                                                        (event.AltDown() ? 4 : 0)),
                         &consumed);
    return consumed;
}

void EditorControl::Core::TickCaret() {
    TickFor(TickReason::caret);
}

void EditorControl::Core::TickScroll() {
    TickFor(TickReason::scroll);
    RepairNativeMouseWord(ptMouseLast, false);
}

void EditorControl::Core::TickWiden() {
    TickFor(TickReason::widen);
}

void EditorControl::Core::TickDwell() {
    TickFor(TickReason::dwell);
}

void EditorControl::Core::Scroll(const wxScrollWinEvent& event) {
    const bool vertical = event.GetOrientation() == wxVERTICAL;
    int position = event.GetPosition();
    const int current = vertical ? static_cast<int>(topLine) : xOffset;
    // ScintillaWin leaves one line or one third of the text width visible between pages.
    constexpr int HorizontalArrowPixels = 20;
    const int line = vertical ? 1 : HorizontalArrowPixels;
    const int width = vertical ? 0 : static_cast<int>(GetTextRectangle().Width());
    const int page = vertical ? static_cast<int>(LinesToScroll()) : width * 2 / 3;
    const auto type = event.GetEventType();
    if (type == wxEVT_SCROLLWIN_LINEUP)
        position = current - line;
    else if (type == wxEVT_SCROLLWIN_LINEDOWN)
        position = current + line;
    else if (type == wxEVT_SCROLLWIN_PAGEUP)
        position = current - page;
    else if (type == wxEVT_SCROLLWIN_PAGEDOWN)
        position = current + page;
    else if (type == wxEVT_SCROLLWIN_TOP)
        position = 0;
    else if (type == wxEVT_SCROLLWIN_BOTTOM)
        position = vertical ? static_cast<int>(MaxScrollPos()) : scrollWidth;
    if (vertical)
        ScrollTo(position);
    else {
        const int maximum = horizontalScrollBarVisible && !Wrapping() ? std::max(0, scrollWidth - width + 1) : 0;
        HorizontalScrollTo(std::clamp(position, 0, maximum));
    }
}

void EditorControl::Core::Wheel(wxMouseEvent& event) {
    // ScintillaWin tests the whole control, including its scrollbars, before forwarding to completion.
    if (!mouseWheelCaptures && !wxRect(window_.GetSize()).Contains(event.GetPosition())) {
        event.Skip();
        return;
    }
    // Pinned ScintillaWin sends wheel input to its active native completion list.
    if (ac.Active()) {
        auto* popup = static_cast<wxWindow*>(ac.lb->GetID());
        wxMouseEvent routed(event);
        routed.SetEventObject(popup);
        popup->GetEventHandler()->ProcessEvent(routed);
        return;
    }
    // Pinned ScintillaWin: horizontal/Shift precedes Ctrl; the physical
    // wheel axis chooses the accumulator even when Shift changes scrolling.
    const bool horizontalAxis = event.GetWheelAxis() == wxMOUSE_WHEEL_HORIZONTAL;
    const bool horizontal = horizontalAxis || event.ShiftDown();
    if (horizontal ? Wrapping() || event.GetColumnsPerAction() == 0 : event.GetLinesPerAction() == 0) return;
    int& remainder = horizontalAxis ? horizontalWheel_ : verticalWheel_;
    remainder += event.GetWheelRotation();
    const int delta = event.GetWheelDelta();
    if (!delta) return;
    const int steps = remainder / delta;
    remainder %= delta;
    if (!steps) return;
    if (horizontal) {
        const int direction = horizontalAxis ? 1 : -1;
        const auto distance =
            static_cast<int>(std::lround(direction * steps * event.GetColumnsPerAction() * vs.aveCharWidth));
        const auto pageWidth = static_cast<int>(GetTextRectangle().Width());
        const int maximum = horizontalScrollBarVisible ? std::max(scrollWidth - pageWidth + 1, 0) : 0;
        HorizontalScrollTo(std::clamp(xOffset + distance, 0, maximum));
    } else if (event.ControlDown()) {
        // One core zoom action per accumulated event, independent of the
        // system's lines per action and the number of notches in the batch.
        window_.Send(steps > 0 ? Message::ZoomIn : Message::ZoomOut);
    } else {
        const auto distance =
            std::max<Sci::Line>(event.IsPageScroll() ? LinesOnScreen() - 1 : event.GetLinesPerAction(), 1);
        ScrollTo(topLine - steps * distance);
    }
}

void EditorControl::Core::Mouse(const wxMouseEvent& event) {
    const core::Point point(event.GetX(), event.GetY());
    // Like wxSTC, pass the second press to Scintilla's multi-click selection logic.
    const bool leftPress = event.LeftDown() || event.LeftDClick();
    // Additional selection-shape payloads remain a separate migration slice.
    dragDropEnabled = sel.selType == core::Selection::SelTypes::stream && sel.Count() == 1;
    if (event.RightDown() || event.RightDClick()) {
        window_.SetFocus();
        RightButtonDownWithModifiers(point, MouseTime(), KeyModifiers(event));
    } else if (leftPress) {
        window_.SetFocus();
        // Automatic margin clicks enter the core's FoldLine directly.
        // Resolve the clicked header and pending indentation gaps first.
        if (pdoc->GetEndStyled() < pdoc->LengthNoExcept() && vs.MarginFromLocation(point) == EditorMargin::Folding &&
            Scintilla::FlagSet(foldAutomatic, Scintilla::AutomaticFold::Click)) {
            const auto line = LineFromLocation(point);
            if (line >= 0 && line < pdoc->LinesTotal()) {
                const bool indentation = NeedsFoldIndentation(window_, window_.styleLanguage_);
                EnsureFoldLevels(window_, line, indentation);
                if (indentation && Scintilla::LevelIsHeader(pdoc->GetFoldLevel(line)))
                    LastFoldChild(window_, line, indentation);
            }
        }
        // A previous drag's autoscroll delay must not discard the first motion of this gesture.
        autoScrollTimer.ticksToWait = 0;
        ButtonDownWithModifiers(point, MouseTime(), KeyModifiers(event));
        RepairNativeMouseWord(point, true);
        RepairFoldSelection();
    } else if (event.GetEventType() == wxEVT_LEFT_UP) {
        // ButtonUp uses the last motion for rectangular, word and line selections.
        // Finish those gestures even if motion was throttled or coalesced.
        if (HaveMouseCapture() && inDragDrop == DragDrop::none &&
            (sel.IsRectangular() || selectionUnit != TextUnit::character)) {
            autoScrollTimer.ticksToWait = 0;
            ButtonMoveWithModifiers(point, MouseTime(), KeyModifiers(event));
            RepairNativeMouseWord(point, false);
        }
        ButtonUpWithModifiers(point, MouseTime(), KeyModifiers(event));
    } else {
        ButtonMoveWithModifiers(point, MouseTime(), KeyModifiers(event));
        RepairNativeMouseWord(point, false);
    }
    if (!event.LeftIsDown() && !event.LeftUp() && !leftPress) return;
    if (sel.IsRectangular()) {
        RestoreNativeRectangleRanges();
    } else if (sel.selType == core::Selection::SelTypes::stream && window_.UsesNativeCharacterBoundaries()) {
        auto range = sel.RangeMain();
        const auto start = range.Start().Position();
        const auto end = range.End().Position();
        // ButtonUp hit-tests the same pixel again after ButtonDown moved
        // the empty caret past a trail byte. Keep that click empty.
        if (!event.ShiftDown() && originalAnchorPos == start && range.caret.Position() == start && end > start &&
            selectionUnit == TextUnit::character && window_.NativeCharacterBoundary(start, 1) == end)
            range = core::SelectionRange(end);
        else
            AlignCharacterRange(range);
        if (range != sel.RangeMain()) {
            SetSelection(range.caret, range.anchor);
            SetLastXChosen();
        }
    }
}

void EditorControl::Core::CaptureLost() {
    if (inDragDrop == DragDrop::initial) inDragDrop = DragDrop::none;
    ChangeMouseCapture(false);
}

void EditorControl::Core::MouseDeparted() {
    // Without a native grab the button may be released over another window.
    if (mouseTracking_ == MouseTracking::Local) CaptureLost();
    MouseLeave();
}

void EditorControl::Core::SyncSystemCaret() {
    UpdateSystemCaret();
}

core::SelectionPosition EditorControl::Core::DropPositionAt(int x, int y) {
    auto pos = SPositionFromLocation(core::Point(x, y), false, false, UserVirtualSpace());
    if (window_.UsesNativeCharacterBoundaries())
        pos.Add(window_.NativeCharacterBoundary(pos.Position(), 1) - pos.Position());
    return pos;
}

void EditorControl::Core::ShowDropFeedback(int x, int y) {
    SetDragPosition(DropPositionAt(x, y));
}

void EditorControl::Core::ClearDropFeedback() {
    const core::SelectionPosition invalid(Sci::invalidPosition);
    if (!RunNativeOperation([&] { SetDragPosition(invalid); })) {
        // Clearing feedback can measure the caret before SetDragPosition clears
        // its state. Native drag callbacks must still discard that stale caret.
        posDrag = invalid;
        posDrop = invalid;
        Redraw();
    }
}

bool EditorControl::Core::HandleApplicationKey(const wxKeyEvent& event) {
    if (HandleClipboardKey(window_, event)) return true;
    // CMD_TAB_COMPLETION also handles pasted sequences and dismissed popups.
    if (event.GetKeyCode() == WXK_TAB && !event.HasAnyModifiers() && window_.GetCompletionSettings().latexInputMethod &&
        CompleteLatex(window_))
        return true;
    if (event.GetKeyCode() == WXK_ESCAPE && !event.HasAnyModifiers()) {
        // CMD_ESCAPE cancels completion UI, not the core's selection modes.
        if (window_.Send(Message::AutoCActive))
            window_.Send(Message::AutoCCancel);
        else if (window_.Send(Message::CallTipActive))
            window_.Send(Message::CallTipCancel);
        return true;
    }
    // IDR_MAINWND accelerators in pinned Notepad4.rc precede KeyMap.cxx.
    // Keep application commands on their original keys, rather than exposing
    // unrelated core defaults such as Ctrl+L (LineCut) or Ctrl+T (transpose).
    if (event.ControlDown() && !event.AltDown()) {
        if (HandleControlKey(window_, event)) return true;
        if (event.GetKeyCode() == 'U') {
            window_.Send(Message::CustomCaseMapping, static_cast<uintptr_t>(std::to_underlying(
                                                         event.ShiftDown() ? CaseMapping::upper : CaseMapping::lower)));
            return true;
        }
        if (event.GetKeyCode() == 'V' && !event.ShiftDown() && !event.MetaDown()) {
            // The original application accelerator consumes disabled Ctrl+V.
            // Direct SCI_PASTE retains its separate selection repair.
            if (CanPaste()) window_.Send(Message::Paste);
            return true;
        }
    }
    const auto applicationCommand = ApplicationKeyCommand(event);
    if (applicationCommand != Message{}) {
        window_.Send(applicationCommand);
        return true;
    }
    return false;
}

void EditorControl::Core::NotifyCaretMove() const noexcept {
    // Native caret placement is handled by UpdateSystemCaret; wx UI state
    // notifications are forwarded through NotifyParent.
}

#ifndef __WXMSW__
void EditorControl::Core::UpdateSystemCaret() {
    // Linux input methods use the wx host; the original core paints its caret.
}
#endif

void EditorControl::Core::SetHorizontalScrollPos() {
    window_.SetScrollPos(wxHORIZONTAL, xOffset);
    UpdateSystemCaret();
}

bool EditorControl::Core::ModifyScrollBars(Sci::Line maximum, Sci::Line page) {
    const auto before = window_.GetClientSize();
    // Match ScintillaWin's full-page thumb while hidden, keeping the actual top line.
    const int verticalRange = static_cast<int>(maximum + 1);
    window_.SetScrollbar(wxVERTICAL, verticalScrollBarVisible ? static_cast<int>(topLine) : 0,
                         verticalScrollBarVisible ? static_cast<int>(page) : verticalRange, verticalRange);
    // ScintillaWin::GetHorizontalScrollRange uses the text viewport and an
    // inclusive document endpoint; wx's range is an item count.
    const int pageWidth = static_cast<int>(GetTextRectangle().Width());
    const int documentEnd = std::max({scrollWidth, pageWidth - 1, 0});
    const int horizontalPage = horizontalScrollBarVisible && !Wrapping() ? pageWidth : documentEnd + 1;
    // A wider viewport can reduce the maximum offset while the bar is still visible.
    const int offset = std::min(xOffset, documentEnd + 1 - horizontalPage);
    window_.SetScrollbar(wxHORIZONTAL, offset, horizontalPage, documentEnd + 1);
    if (offset != xOffset) HorizontalScrollTo(offset);
    return before != window_.GetClientSize();
}

void EditorControl::Core::SetVerticalScrollPos() {
    // Let the core cancel stale deferred scrolls unless wrapping itself moved the viewport.
    ScintillaBase::SetVerticalScrollPos();
    if (verticalScrollBarVisible) window_.SetScrollPos(wxVERTICAL, static_cast<int>(topLine));
    UpdateSystemCaret();
}

void EditorControl::Core::Copy(bool) const {
    if (!sel.Empty()) WriteClipboardSelection(SelectedClipboardRows(false), true);
}

void EditorControl::Core::CopyToClipboard(const core::SelectionText& text) const {
    EditorClipboard::Write(window_, text);
}

std::optional<core::SelectionRange> EditorControl::Core::SelectedClipboardRows(bool dropAdditional) const noexcept {
    // An explicitly selected blank row still owns its EOL when the
    // only selected text is in a range that Cut will discard.
    if (!MainSelectsWholeRows(sel, dropAdditional) || sel.Empty()) return std::nullopt;
    const auto& range = sel.RangeMain();
    return LineSelectionRange(range.caret, range.anchor, true);
}

std::optional<core::SelectionRange> EditorControl::Core::ReplacementLineRange(bool mainOnly) const noexcept {
    // Match ClearSelection through the last EOL, even when the last selected row is blank.
    if (sel.selType != core::Selection::SelTypes::lines || (sel.Count() != 1 && !mainOnly)) return std::nullopt;
    const auto& range = sel.RangeMain();
    if (range.Empty()) return std::nullopt;
    return LineSelectionRange(range.caret, range.anchor, true);
}

bool EditorControl::Core::WriteClipboardSelection(const std::optional<core::SelectionRange>& rows, bool lineTag) const {
    core::SelectionText text;
    if (rows) {
        text.Copy(ClipboardRange(rows->Start().Position(), rows->End().Position()), pdoc->dbcsCodePage, false, lineTag);
    } else {
        ClipboardSelection(text, true);
    }
    return EditorClipboard::Write(window_, text);
}

bool EditorControl::Core::ReplacementProtected(bool mainOnly) const noexcept {
    if (mainOnly || sel.Count() == 1)
        return RangeContainsProtected(ReplacementLineRange(true).value_or(sel.RangeMain()));
    return SelectionContainsProtected();
}

bool EditorControl::Core::SelectionExpansionProtected() const noexcept {
    if (!vs.ProtectionActive()) return false;
    for (size_t i = 0; i < sel.Count(); ++i)
        if (ClipboardRangeExpansionProtected(sel.Range(i))) return true;
    return false;
}

bool EditorControl::Core::ClipboardRangeExpansionProtected(const core::SelectionRange& range) const noexcept {
    if (!range.Length()) return false;
    auto expanded = range;
    AlignCharacterRange(expanded);
    return expanded != range && RangeContainsProtected(expanded);
}

EditorControl::Core::CutStatus EditorControl::Core::PrepareCut(bool lineCopy, CutPurpose purpose) {
    if (window_.InputMethodComposing()) return CutStatus::Blocked;
    pdoc->CheckReadOnly();
    // Swap replaces all retained ranges through ClearSelection. Cut can
    // remove the complete selected row while keeping unrelated carets.
    auto rows = purpose == CutPurpose::Swap ? ReplacementLineRange(!additionalSelectionTyping)
                                            : SelectedClipboardRows(!additionalSelectionTyping);
    // CutLines has already expanded its main range. The clipboard tag
    // controls how it will paste, independently of which ranges are cut.
    if (rows) {
        if (rows->Empty()) return CutStatus::Blocked;
        lineCopy = true;
    } else if (purpose == CutPurpose::ExpandedLines || lineCopy) {
        // Empty rectangle rows determine placement. Empty stream carets
        // contribute no text and must not add separators to a cut line.
        if (sel.IsRectangular() || (additionalSelectionTyping && sel.Length() > sel.RangeMain().Length()))
            lineCopy = false;
        else
            rows = sel.RangeMain();
    }
    const auto blocked = [&] {
        if (pdoc->IsReadOnly()) return true;
        if (rows) return RangeContainsProtected(*rows);
        return SelectionContainsProtected() ||
               ((HasStreamRanges() || sel.IsRectangular()) && SelectionExpansionProtected());
    };
    if (blocked()) return CutStatus::Blocked;
    // Original Cut skips Copy on an empty stream but still filters carets.
    if (!lineCopy && (rows ? rows->Empty() : sel.Empty())) return CutStatus::Ready;
    const auto target = CaptureEditTarget();
    // Releasing the previous offer can synchronously change the editor.
    const bool written = WriteClipboardSelection(rows, lineCopy);
    if (!IsCurrent(target) || blocked()) return CutStatus::Stale;
    return written ? CutStatus::Ready : CutStatus::Blocked;
}

void EditorControl::Core::ClipboardAllowLine(bool cut) {
    if (cut && window_.InputMethodComposing()) return;
    // Editor::CopyLineRange appends the document EOL even to a final line
    // without a terminator. LineCopy instead copies the actual separators.
    if (!sel.Empty()) {
        if (cut) {
            if (PrepareCut(false) == CutStatus::Ready) {
                ClearCutSelection();
                SetLastXChosen();
            }
        } else {
            Copy(false);
        }
        return;
    }
    if (cut) {
        pdoc->CheckReadOnly();
        if (pdoc->IsReadOnly()) return;
    }
    const auto line = pdoc->SciLineFromPosition(sel.MainCaret());
    const auto start = pdoc->LineStart(line);
    const auto deleteEnd = pdoc->LineStart(line + 1);
    if (cut && RangeContainsProtected(start, deleteEnd)) return;
    const auto target = CaptureEditTarget();
    auto bytes = ClipboardRange(start, pdoc->LineEnd(line));
    bytes += pdoc->EOLString();
    core::SelectionText text;
    text.Copy(bytes, pdoc->dbcsCodePage, false, true);
    if (!EditorClipboard::Write(window_, text) || !cut || !IsCurrent(target) || pdoc->IsReadOnly() ||
        RangeContainsProtected(start, deleteEnd))
        return;
    KeyCommand(Message::LineDelete);
    SetLastXChosen();
}

void EditorControl::Core::Cut(bool, bool lineCopy) {
    if (PrepareCut(lineCopy) == CutStatus::Ready) ClearCutSelection();
}

void EditorControl::Core::ClearExactLineRange(Sci::Position start, Sci::Position end, bool keepAdditional) {
    // Delete the resolved bytes with the original selection still in place
    // for Undo. The last LF may belong to the surviving row.
    const core::UndoGroup group(pdoc);
    if (!pdoc->DeleteChars(start, end - start)) return;
    if (keepAdditional && sel.Count() > 1) {
        sel.selType = core::Selection::SelTypes::stream;
        sel.SetMoveExtends(false);
        SetSelection(start, start);
    } else {
        SetEmptySelection(start);
    }
    // Several carets can now share the same position, including after
    // moving a caret out of a newly joined CRLF.
    RepairJoinedCharacters(window_);
}

void EditorControl::Core::ClearCutSelection(bool expandedRows) {
    if (DeleteColumn(Message::Cut)) return;
    // Publish the full line first. Only the deletion may need to retain
    // the final LF to avoid consuming an adjacent blank row.
    if (const auto rows = SelectedClipboardRows(!additionalSelectionTyping)) {
        const auto start = rows->Start().Position();
        const auto end = LineDeletionEnd(window_, start, rows->End().Position());
        if (end != rows->End().Position() || sel.Count() > 1) {
            ClearExactLineRange(start, end, additionalSelectionTyping);
            return;
        }
    }
    const core::UndoGroup group(pdoc);
    const auto lines = pdoc->LinesTotal();
    RunStreamEdit(expandedRows ? StreamEdit::CutLines : StreamEdit::Selection, [&] {
        // CutLines expands the main range before publication. Shorten it
        // after character alignment so a retained LF can come from CRLF.
        if (expandedRows && !sel.IsRectangular()) {
            const auto start = sel.RangeMain().Start().Position();
            const auto end = sel.RangeMain().End().Position();
            const auto limit = LineDeletionEnd(window_, start, end);
            if (limit != end) SetSelection(start, limit);
        }
        WithSelectionDeletion([&] { ClearSelection(); });
        RepairAfterDeletion(lines);
    });
}

void EditorControl::Core::ReserveSelectionReplacement(bool dropAdditional) {
    if (pdoc->IsReadOnly() || sel.RangeMain().Empty()) return;
    // ClearSelection filters only stream ranges. A single rectangular row
    // still performs exactly one deletion before the replacement.
    if (sel.Count() != 1 && (sel.IsRectangular() || !dropAdditional)) return;
    const auto range = ReplacementLineRange(dropAdditional).value_or(sel.RangeMain());
    nativeBytes_.ReserveReplacement(range.Start().Position(), range.End().Position(), pdoc->IsCollectingUndo());
}

void EditorControl::Core::SwapSelection(const std::string& text, intptr_t replacementLength) {
    // PrepareCut publishes the selection. Reject a blocked insertion
    // before that can overwrite the clipboard, then recheck after callbacks.
    const auto blockedColumn = [&] {
        return vs.ProtectionActive() && ColumnInsertionProtected(window_, sel, ColumnInsertion::Main);
    };
    if (vs.ProtectionActive() && !pdoc->IsReadOnly()) {
        AdjustedRanges checked;
        if (blockedColumn() || !CollectStreamRanges(StreamEdit::InsertMain, checked)) return;
    }
    // Publish before starting the undo group so a nested edit cannot become
    // part of the swap. A protected Swap still repairs the original selection.
    if (!pdoc->IsReadOnly() && (PrepareCut(false, CutPurpose::Swap) != CutStatus::Ready || blockedColumn())) return;
    // A secondary selection can trigger Cut while the main range is
    // an empty insertion point inside a character.
    RunStreamEdit(StreamEdit::InsertMain, [&] { ApplySwap(text, replacementLength); });
}

void EditorControl::Core::ApplySwap(const std::string& text, intptr_t replacementLength) {
    const bool readOnly = pdoc->IsReadOnly();
    // Rectangular endpoints span all rows, including when the main
    // selection is only the last row.
    const auto caret = window_.Send(Message::GetCurrentPos);
    const auto anchor = window_.Send(Message::GetAnchor);
    const core::UndoGroup group(pdoc);
    if (readOnly)
        ScintillaBase::WndProc(Message::ReplaceSel, 0, reinterpret_cast<intptr_t>(text.c_str()));
    else if (!ReplaceMainText(text))
        return;
    // Earlier ranges can shift the main insertion even when both old
    // offsets still land on valid character boundaries. ReplaceSel leaves
    // its caret immediately after the replacement on a writable document.
    const auto start = readOnly ? std::min(anchor, caret) : sel.MainCaret() - replacementLength;
    const auto end = start + replacementLength;
    SetSelectionAfterEdit(window_, caret > anchor ? start : end, caret > anchor ? end : start);
}

bool EditorControl::Core::CanPaste() const noexcept {
    return CanPasteText(true) && EditorClipboard::HasText();
}

bool EditorControl::Core::PasteSelectionProtected() const noexcept {
    // ClearSelection keeps every rectangle row even with Paste Once.
    if (sel.IsRectangular() && SelectionExpansionProtected()) return true;
    return ReplacementProtected(!sel.IsRectangular() && !additionalSelectionTyping &&
                                multiPasteMode != Scintilla::MultiPaste::Each);
}

bool EditorControl::Core::CanPasteText(bool clipboardHasText) const noexcept {
    if (!clipboardHasText || !CanReceiveText() || PasteSelectionProtected()) return false;
    if (vs.ProtectionActive() && sel.IsRectangular())
        return !ColumnInsertionProtected(window_, sel,
                                         multiPasteMode == Scintilla::MultiPaste::Each ? ColumnInsertion::Each
                                                                                       : ColumnInsertion::Start);
    if (vs.ProtectionActive() && HasStreamRanges()) {
        for (size_t i = 0; i < sel.Count(); ++i) {
            const bool insertHere = i == sel.Main() || multiPasteMode == Scintilla::MultiPaste::Each;
            if (!insertHere && !additionalSelectionTyping) continue;
            const auto& range = sel.Range(i);
            // Paste Once can still clear a secondary range after expanding it to whole characters.
            if (ClipboardRangeExpansionProtected(range)) return false;
            if (range.Length() || !insertHere) continue;
            const auto pos = CharacterBoundary(range.caret.Position(), 1);
            if (IsProtectedEdit(window_, pos, pos)) return false;
        }
    }
    return true;
}

void EditorControl::Core::Paste(bool) {
    PasteWithEncoding(std::nullopt);
}

EditorControl::Core::EditTarget EditorControl::Core::CaptureEditTarget() const {
    return {window_.DocumentRevision(), pdoc->IsReadOnly(), additionalSelectionTyping, sel};
}

bool EditorControl::Core::IsCurrent(const EditTarget& target) const {
    // An IME can claim the selection during a delayed transfer before it
    // inserts any bytes. Its temporary history must never own another edit.
    if (window_.InputMethodComposing()) return false;
    // Read-only changes need not move the selection or edit the text. A
    // delayed command must keep the access mode it started with.
    const auto& original = target.selection;
    if (window_.DocumentRevision() != target.revision || pdoc->IsReadOnly() != target.readOnly ||
        sel.selType != original.selType || sel.Main() != original.Main() || sel.Count() != original.Count())
        return false;
    // Unchanged endpoints can still gain or lose deletion targets during
    // clipboard callbacks. Rectangles always retain every row.
    if (sel.Count() > 1 && !sel.IsRectangular() && additionalSelectionTyping != target.additionalTyping) return false;
    // Selection::ToString only saves the rectangle corners. A callback can
    // change a row independently, including its virtual space.
    if (sel.IsRectangular() && sel.RectangularCopy() != original.RectangularCopy()) return false;
    for (size_t i = 0; i < sel.Count(); ++i) {
        if (sel.Range(i) != original.Range(i)) return false;
    }
    return true;
}

bool EditorControl::Core::PasteShapeProtected(const EditorClipboard::ReadResult& text, const AdjustedRanges& adjusted) {
    if (!vs.ProtectionActive() || text.text.empty()) return false;
    if (!text.rectangular) {
        if (!text.lineCopy)
            return ColumnInsertionProtected(window_, sel,
                                            multiPasteMode == Scintilla::MultiPaste::Each ? ColumnInsertion::Each
                                                                                          : ColumnInsertion::Start);
        const auto pos = pdoc->LineStartPosition(sel.MainCaret());
        return IsProtectedEdit(window_, pos, pos);
    }

    const bool dropAdditional = !additionalSelectionTyping && multiPasteMode != Scintilla::MultiPaste::Each;
    return RectangularPasteProtected(text.text, dropAdditional, adjusted);
}

bool EditorControl::Core::RectangularPasteProtected(std::string_view rows, bool dropAdditional,
                                                    const AdjustedRanges& adjusted) {
    const auto count = adjusted.ranges.empty() ? sel.Count() : adjusted.ranges.size();
    const auto rangeAt = [&](size_t i) -> const core::SelectionRange& {
        return adjusted.ranges.empty() ? sel.Range(i) : adjusted.ranges[i];
    };
    const auto mainIndex = adjusted.ranges.empty() ? sel.Main() : adjusted.main;
    // ClearSelection includes the final EOL of a single line selection and
    // collapses each rectangle row to its left edge, even for a top-right corner.
    const auto main = ReplacementLineRange(dropAdditional).value_or(rangeAt(mainIndex));
    const auto start = sel.IsRectangular() ? std::min(rangeAt(0).Start(), rangeAt(count - 1).Start()) : main.Start();
    if (IsProtectedEdit(window_, start.Position(), start.Position())) return true;
    auto line = pdoc->SciLineFromPosition(sel.IsRectangular() ? start.Position() : main.End().Position());
    auto x = XFromPosition(start);
    const auto last = rows.find_last_not_of("\r\n");
    if (last == rows.npos) return false;
    rows = rows.substr(0, last + 1);
    // ClearSelection removes secondary ranges in selection order. Trace
    // the surviving line fragments in document order without editing them.
    using RemovedRange = std::pair<Sci::Position, Sci::Position>;
    std::vector<RemovedRange> removed;
    if (!dropAdditional && !sel.IsRectangular() && count > 1) {
        for (size_t i = 0; i < count; ++i) {
            const auto& range = rangeAt(i);
            if (i != mainIndex && range.Length())
                removed.emplace_back(range.Start().Position(), range.End().Position());
        }
        std::ranges::sort(removed);
        // Adjacent selections may together remove everything between a
        // lone CR and LF. The LF then belongs to the preceding separator,
        // so project past it without adding it to the actual deletion.
        size_t kept = 0;
        for (const auto& range : removed) {
            if (kept && removed[kept - 1].second == range.first && range.first != start.Position())
                removed[kept - 1].second = range.second;
            else
                removed[kept++] = range;
        }
        removed.resize(kept);
        for (auto& [first, end] : removed) {
            if (first > 0 && pdoc->CharAt(first - 1) == '\r' && pdoc->CharAt(end) == '\n') ++end;
        }
    }
    const auto pixel = [&](Sci::Position pos) { return XFromPosition(core::SelectionPosition(pos)); };
    // Removing text shifts the following fragment until a surviving tab
    // takes up some or all of the gap. Use the view's actual tab stops.
    struct TabProjection {
        int shift;
        bool needsPadding = false;
    };
    const auto shiftAfterTabs = [&](Sci::Position from, Sci::Position limit, int shift,
                                    std::optional<int> target) -> TabProjection {
        if (!shift || vs.tabDrawMode == Scintilla::TabDrawMode::ControlChar || vs.tabWidth <= 0) return {shift};
        // Only inspect tabs up to and including the projected hit.
        const auto limitForShift = [&] {
            return target ? std::min(limit, PositionFromLineX(pdoc->SciLineFromPosition(from), *target - shift) + 1)
                          : limit;
        };
        auto stopAt = limitForShift();
        for (auto pos = from; pos < stopAt; ++pos) {
            if (pdoc->CharAt(pos) != '\t' || !vs.styles[pdoc->StyleIndexAt(pos)].visible) continue;
            const int left = pixel(pos) + shift;
            if (target && *target <= left) break;
            const auto stop =
                view.NextTabstopPos(pdoc->SciLineFromPosition(pos), static_cast<core::XYPOSITION>(left), vs.tabWidth);
            const auto right = static_cast<int>(stop);
            if (target && *target < right) {
                // The left edge is short of the target even though the
                // mapped hit lands exactly on the original tab boundary.
                const bool before = *target - left < right - *target;
                return {*target - pixel(before ? pos : pos + 1), before};
            }
            const int nextShift = right - pixel(pos + 1);
            if (!nextShift) return {0};
            if (shift != nextShift) {
                shift = nextShift;
                stopAt = limitForShift();
            }
        }
        return {shift};
    };
    auto next = std::ranges::lower_bound(removed, start.Position(), {}, &RemovedRange::first);
    // Find the beginning of the surviving prefix, then measure its
    // fragments from left to right so successive tabs see the new column.
    auto prefix = pdoc->LineStartPosition(start.Position());
    auto it = next;
    while (it != removed.begin() && (it - 1)->second >= prefix) {
        --it;
        prefix = pdoc->LineStartPosition(it->first);
    }
    int shift = 0;
    while (it != next) {
        const auto [first, end] = *it++;
        const auto limit = it == next ? start.Position() : it->first;
        shift = shiftAfterTabs(end, limit, shift + pixel(first) - pixel(end), std::nullopt).shift;
    }
    x += shift;
    while (line + 1 < pdoc->LinesTotal()) {
        const auto eol = rows.find_first_of("\r\n");
        if (eol == rows.npos) break;
        rows.remove_prefix(eol + (rows.substr(eol).starts_with("\r\n") ? 2 : 1));
        // A selected separator joins the following row onto this one.
        while (next != removed.end() && pdoc->SciLineFromPosition(next->first) <= line) {
            line = pdoc->SciLineFromPosition(next->second);
            ++next;
        }
        if (++line >= pdoc->LinesTotal()) break;
        // Map the projected column back through any deleted prefix.
        auto targetX = x;
        auto pos = PositionFromLineX(line, targetX);
        bool needsPadding = false;
        while (next != removed.end() && next->first <= pos) {
            const auto [first, end] = *next++;
            line = pdoc->SciLineFromPosition(end);
            auto limit = pdoc->LineEnd(line);
            if (next != removed.end()) limit = std::min(limit, next->first);
            const int left = std::min(x, pixel(first) + x - targetX);
            const auto projection = shiftAfterTabs(end, limit, left - pixel(end), x);
            targetX = x - projection.shift;
            needsPadding = projection.needsPadding;
            pos = PositionFromLineX(line, targetX);
        }
        if (!IsProtectedEdit(window_, pos, pos)) continue;
        // A blank interior row only writes when PasteRectangular pads
        // the projected caret up to the requested pixel column.
        if (rows.front() != '\r' && rows.front() != '\n') return true;
        if (needsPadding || pixel(pos) < targetX) return true;
    }
    return false;
}

bool EditorControl::Core::PasteWithEncoding(std::optional<unsigned> nativeCodePage,
                                            std::optional<intptr_t> selectFrom) {
    if (window_.InputMethodComposing()) return false;
    // Swap supplies the document's encoding context to the same native Paste
    // boundary; ordinary Paste keeps its existing UTF-8 behavior.
    // Original ScintillaWin::Paste repairs selections even when document writes
    // are rejected. Native Paste availability and its actual outcome differ.
    if (!pdoc->IsReadOnly() && PasteSelectionProtected()) return false;
    auto target = CaptureEditTarget();
    const auto pasteMode = multiPasteMode;
    auto text = EditorClipboard::Read(window_, [this] { return sel.Empty(); });
    // A forced caret Swap clears non-text formats, but a failed read
    // of an advertised text offer must leave it available for retry.
    if (!text && selectFrom && EditorClipboard::HasText()) return false;
    // Applying a protected style does not change the document revision.
    if (!IsCurrent(target) || (!target.readOnly && PasteSelectionProtected())) return false;
    if (sel.Count() > 1 && multiPasteMode != pasteMode) return false;
    AdjustedRanges adjusted;
    if (text) {
        const auto edit =
            multiPasteMode == Scintilla::MultiPaste::Each ? StreamEdit::InsertEach : StreamEdit::InsertMain;
        const bool linePaste = text->lineCopy && !text->rectangular;
        if (!CollectStreamRanges(linePaste ? StreamEdit::Selection : edit, adjusted)) return false;
        if (!target.readOnly && PasteShapeProtected(*text, adjusted)) return false;
    }
    const bool selectInserted = selectFrom && text && !target.readOnly;
    // Clipboard reads may dispatch events. Group Swap only after reading,
    // through its final selection repair, so Redo selects the pasted span.
    std::optional<CommandUndoGroup> aligned;
    // Before the first write Paste can thin a column, discard secondary
    // selections, or replace all carets with a single rectangle origin.
    const bool filters = sel.Count() > 1 && !additionalSelectionTyping && multiPasteMode == Scintilla::MultiPaste::Once;
    const bool collapses =
        text && (sel.IsRectangular() ? !sel.Length() : text->rectangular && sel.Count() > 1 && sel.Empty());
    if (!adjusted.ranges.empty() || adjusted.hasVirtualSelection ||
        (text && !target.readOnly && (filters || collapses)))
        aligned.emplace(*this);
    const core::UndoGroup group(pdoc, selectFrom && text && !aligned);
    if (text) {
        const auto paste = [&] {
            ApplyStreamRanges(adjusted);
            PasteText(*text, nativeCodePage,
                      selectInserted ? PastePlacement::SelectInserted : PastePlacement::Selection);
        };
        // Reuse the validated pre-read selection to recover a rejected paste.
        if (!RunSelectionEdit(std::move(target.selection), paste)) return false;
    }
    if (selectFrom && !selectInserted) {
        const auto anchor = SnapToCharacterBoundary(window_, *selectFrom, BoundaryDirection::Backward);
        const auto caret =
            SnapToCharacterBoundary(window_, window_.Send(Message::GetCurrentPos), BoundaryDirection::Backward);
        window_.Send(Message::SetSel, anchor, caret);
    }
    return true;
}

StartupClipboardResult EditorControl::Core::ImportStartupClipboard(bool pasteBoard) {
    // DocumentEnd would redirect an active composition, and the IME would
    // roll back the append along with any inline preview when it ends.
    if (window_.InputMethodComposing()) return StartupClipboardResult::Deferred;
    if (!core::Editor::CanPaste()) return StartupClipboardResult::Skipped;
    const auto revision = window_.DocumentRevision();
    EditorClipboard::StartupReadResult text;
    // Both append paths paste at a single caret at EOF. Capture the line
    // marker even when the selection before DocumentEnd is nonempty.
    if (!RunNativeOperation([&] { text = EditorClipboard::ReadStartup(window_, [] { return true; }); }))
        return StartupClipboardResult::Failed;
    // Append to the document that requested the offer. Rendering delayed
    // data can replace that document or make it read-only.
    if (window_.InputMethodComposing()) return StartupClipboardResult::Deferred;
    if (window_.DocumentRevision() != revision || !core::Editor::CanPaste()) return StartupClipboardResult::Skipped;
    if (text.status == EditorClipboard::StartupReadStatus::NoText) return StartupClipboardResult::Skipped;
    if (text.status != EditorClipboard::StartupReadStatus::Ready) return StartupClipboardResult::Failed;
    const auto placement = pasteBoard ? PastePlacement::PasteBoard : PastePlacement::AppendWithNewlines;
    // DocumentEnd moves the caret before the first separator is written.
    // Preserve the live selection after any delayed clipboard rendering.
    if (!RunSelectionEdit([&] { PasteText(text.value, std::nullopt, placement); }))
        return StartupClipboardResult::EditFailed;
    return StartupClipboardResult::Imported;
}

void EditorControl::Core::SyncColumnCarets() {
    SyncColumnRanges(core::Selection::SelTypes::thin);
}

void EditorControl::Core::SyncColumnRanges(core::Selection::SelTypes mode) {
    // A deletion can join UTF-8 fragments or native bytes on any row.
    // Correct each insertion point before deriving the two column corners.
    const bool native = window_.UsesNativeCharacterBoundaries();
    for (size_t i = 0; i < sel.Count(); ++i) {
        auto& range = sel.Range(i);
        if (range.Empty() && (native || core::UTF8IsTrailByte(pdoc->UCharAt(range.caret.Position()))))
            AlignCharacterRange(range);
    }
    // History only stores the two corners of a column. Even on consecutive
    // rows, tabs or uneven indentation can move the individual carets to
    // positions that cannot be reproduced from those corners.
    const auto first = pdoc->SciLineFromPosition(sel.Range(0).caret.Position());
    const auto last = pdoc->SciLineFromPosition(sel.Range(sel.Count() - 1).caret.Position());
    bool matches = std::abs(last - first) + 1 == static_cast<Sci::Line>(sel.Count());
    if (matches) {
        auto actual = sel;
        if (mode == core::Selection::SelTypes::thin) {
            ThinRectangularRange();
        } else {
            SetRectangularRange();
            RestoreNativeRectangleRanges();
        }
        matches = sel.Count() == actual.Count();
        for (size_t i = 0; matches && i < sel.Count(); ++i)
            matches = sel.Range(i) == actual.Range(i);
        if (!matches) sel = std::move(actual);
    }
    if (!matches) {
        sel.selType = core::Selection::SelTypes::stream;
        sel.SetMoveExtends(false);
    }
    ContainerNeedsUpdate(Scintilla::Update::Selection);
}

void EditorControl::Core::PasteAtRanges(std::string_view text) {
    const bool prepare = sel.Count() > 1 && !nativeBytes_.Snapshot()->empty();
    if (prepare) nativeBytes_.ReserveRangeEdits(sel.Count());
    // Distinct physical carets need no sorting or deletion records.
    if (sel.Empty() && !HasVirtualStart(sel)) return InsertPaste(text);
    // Like InsertCharacter, visit the rightmost range first so deletion
    // cannot pull a trailing caret back or consume its virtual space.
    const auto ranges = sel.SortedRanges();
    if (prepare) ReserveInsertionHistory(ranges, false);
    PadSharedIndentation(ranges);
    for (size_t i = ranges.size(); i > 0; --i) {
        auto& range = *ranges[i - 1];
        if (RangeContainsProtected(range)) continue;
        if (!range.Length() && !PrepareVirtualIndentation(range.Start())) return;
        const auto start = range.Start().Position();
        // Multiline inserts change row numbers. Preserve each row at its
        // live byte position instead of restoring separators by line index.
        if (NeedsInsertionFirst(*pdoc, range.AsSegment(), text)) {
            const auto inserted = InsertBeforeRemoving(start, range.End().Position(), text);
            if (!inserted) return;
            range = core::SelectionRange(start + inserted);
            continue;
        }
        ClearSelectionRange(range);
        const auto pos = RealizeVirtualSpace(core::SelectionPosition(start, range.caret.VirtualSpace())).Position();
        const auto inserted = pdoc->InsertString(pos, text);
        if (inserted > 0) range = core::SelectionRange(pos + inserted);
        range.ClearVirtualSpace();
    }
}

void EditorControl::Core::PasteText(EditorClipboard::ReadResult& text, std::optional<unsigned> nativeCodePage,
                                    PastePlacement placement) {
    if (nativeCodePage)
        text.text = NativeDefaultEncodingText(wxString::FromUTF8(text.text), *nativeCodePage).ToStdString(wxConvUTF8);
    // Convert before removing the selection or appending a separator. The
    // pinned InsertPasteShape otherwise allocates after these edits.
    if (text.rectangular)
        NormalizeRectangleRows(text.text);
    else if (convertPastes)
        text.text = core::Document::TransformLineEnds(text.text, pdoc->eolMode);
    const auto shape = text.rectangular ? PasteShape::rectangular
                       : text.lineCopy  ? PasteShape::line
                                        : PasteShape::stream;
    const bool append = placement == PastePlacement::AppendWithNewlines || placement == PastePlacement::PasteBoard;
    if (!append && shape == PasteShape::rectangular && TryReplaceColumnRow(text.text)) return;
    const bool pasteEach =
        !append && shape == PasteShape::stream && multiPasteMode == Scintilla::MultiPaste::Each && !pdoc->IsReadOnly();
    const bool pasteEachRow = pasteEach && sel.IsRectangular();
    const bool separateInsertions = pasteEach && (sel.IsRectangular() || sel.Count() > 1);
    const bool keepAdditional = additionalSelectionTyping || multiPasteMode == Scintilla::MultiPaste::Each;
    const auto lineStart = !append && shape == PasteShape::line ? pdoc->LineStartPosition(sel.MainCaret()) : 0;
    const auto insert = [&] {
        if (separateInsertions && !text.text.empty()) {
            // With multiple ranges even line mode replaces only the stored
            // bytes. Keep each row intact until its replacement is ready.
            PasteAtRanges(text.text);
            // ClearSelection normally releases line mode via RemoveDuplicates.
            sel.Reset();
            return;
        }
        std::vector<Sci::Line> mixedRows;
        if (shape == PasteShape::rectangular && !sel.Empty() && !pdoc->IsReadOnly()) {
            // Clearing the only row resets its markers. Append the first
            // pasted row (its separator if blank) before removing the old
            // body. The rest of the rectangle still starts at column zero.
            if (pdoc->LinesTotal() == 1 && CoversOnlyRow(*pdoc, StreamReplacementRange(keepAdditional)) &&
                text.text.find_first_not_of('\n') != std::string::npos) {
                const std::string_view rows = text.text;
                const auto first = rows.substr(0, rows.find('\n'));
                const auto length = pdoc->LengthNoExcept();
                nativeBytes_.ReserveDeferredDeletion(0, length, 0, pdoc->IsCollectingUndo());
                if (!pdoc->InsertString(length, first.empty() ? pdoc->EOLString() : first) ||
                    !pdoc->DeleteChars(0, length))
                    return;
                SetEmptySelection(0);
                if (first.size() < rows.size()) PasteRectangular(sel.Start(), rows.substr(first.size()));
                return;
            }
            // A stream selection can span several rows. If clearing it
            // joins CR and LF, the core measures X on the preceding row.
            if (sel.IsRectangular())
                mixedRows = SelectedRowsBetweenCRAndLF();
            else if (!text.text.empty()) {
                const auto range = StreamReplacementRange(keepAdditional);
                if (BetweenCRAndLF(*pdoc, range))
                    mixedRows.push_back(pdoc->SciLineFromPosition(range.start.Position()));
            }
        }
        if (!append && shape == PasteShape::rectangular)
            ReserveClearSelection(keepAdditional, text.text, mixedRows.size());
        for (const auto line : mixedRows)
            if (!pdoc->InsertString(pdoc->LineStart(line), "\n")) return;
        // Preserve a column before ClearSelection thins it, but capture
        // stream carets only after filtering and removing duplicates.
        const bool linePaste = !append && shape == PasteShape::line && sel.Empty() && !pdoc->IsReadOnly();
        std::optional<core::Selection> carets;
        if (linePaste && sel.IsRectangular() && sel.MainCaret() == lineStart) carets.emplace(sel);
        ClearSelection(multiPasteMode == Scintilla::MultiPaste::Each);
        if (!mixedRows.empty() && sel.selType == core::Selection::SelTypes::stream) {
            // An empty caret stays before the temporary LF inserted at
            // its own byte. Move it past the widened separator as well.
            const auto pos = sel.Start().Position();
            if (pdoc->IsCrLf(pos - 1)) sel.RangeMain() = core::SelectionRange(pos + 1);
            // Removing earlier selections may have shifted the widened row.
            mixedRows.front() = pdoc->SciLineFromPosition(sel.Start().Position());
        }
        if (linePaste && sel.selType == core::Selection::SelTypes::stream &&
            (sel.Count() > 1 || sel.RangeMain().caret.VirtualSpace()))
            carets.emplace(sel);
        // PasteRectangular restores the start byte it was given. Realizing
        // virtual space can shorten a blank prefix to a single tab, leaving
        // the old byte inside the first pasted character.
        if (shape != PasteShape::line && !pdoc->IsReadOnly() && sel.Start().VirtualSpace()) {
            // Thin column corners do not follow document edits. Keep the
            // actual paste origin as a stream caret while rewriting its prefix.
            if (sel.IsRectangular() && (shape == PasteShape::rectangular || !pasteEach)) SetEmptySelection(sel.Start());
            if (!PrepareVirtualIndentation(sel.Start())) return;
            if (shape == PasteShape::rectangular) SetEmptySelection(RealizeVirtualSpace(sel.Start()));
        }
        wxON_BLOCK_EXIT_SET(convertPastes, convertPastes);
        convertPastes = false;
        const auto before = pdoc->LengthNoExcept();
        // PasteRectangular inserts each missing row's separator separately.
        // Like Enter, an appended LF must not consume the final lone CR.
        wxON_BLOCK_EXIT_SET(keyInsertion_, keyInsertion_);
        if (shape == PasteShape::rectangular) keyInsertion_ = KeyInsertion::NewLine;
        InsertPasteShape(text.text, shape);
        if (carets) {
            // A line-start insertion can collapse the selection or consume
            // virtual space. Include any terminator supplied by the core.
            const auto length = pdoc->LengthNoExcept() - before;
            sel = std::move(*carets);
            for (size_t i = 0; i < sel.Count(); ++i) {
                auto& range = sel.Range(i);
                if (range.caret.Position() >= lineStart) {
                    range.caret.Add(length);
                    range.anchor.Add(length);
                }
            }
        }
        RestoreRowEndings(mixedRows);
    };
    if (!append) {
        const auto before = pdoc->LengthNoExcept();
        const auto virtualSpace = multiPasteMode == Scintilla::MultiPaste::Once ? sel.Start().VirtualSpace()
                                                                                : sel.RangeMain().caret.VirtualSpace();
        // Line paste inserts above the caret line. Keep the first and
        // last pasted separators distinct from the document's own EOLs,
        // including a missing terminator that InsertPasteShape would add.
        if (shape == PasteShape::line && !text.text.empty() && !pdoc->IsReadOnly()) {
            if (text.text.front() == '\n' && lineStart > 0 && pdoc->CharAt(lineStart - 1) == '\r')
                text.text.insert(text.text.begin(), '\r');
            if (pdoc->CharAt(lineStart) == '\n') {
                if (text.text.back() == '\r')
                    text.text += '\n';
                else if (text.text.back() != '\n' && pdoc->eolMode == Scintilla::EndOfLine::Cr)
                    text.text += "\r\n";
            }
        }
        wxON_BLOCK_EXIT_OBJ0(nativeBytes_, NativeByteHistory::FinishRangeEdits);
        const core::UndoGroup undo(pdoc);
        // Paste Each retains secondary ranges even when typing would drop them.
        const auto replaced = shape == PasteShape::stream && !separateInsertions
                                  ? TryInsertBeforeRemoval(ReplacementRange::Selection, text.text)
                                  : std::nullopt;
        if (!replaced) {
            if (shape == PasteShape::stream && !text.text.empty() && (!separateInsertions || sel.Count() == 1))
                ReserveClearSelection(keepAdditional);
            insert();
        } else if (!*replaced) {
            return;
        }
        if (placement == PastePlacement::SelectInserted) {
            // Line paste adds a separator if needed. With Paste Each,
            // earlier insertions shift the main caret. Measure its own
            // span before selection repair moves it outside a joined CRLF.
            if (shape == PasteShape::rectangular) {
                // A rectangle returns to the first insertion. A stream span
                // back to the old bottom corner would select unrelated rows.
                SetSelectionAfterEdit(window_, sel.MainCaret(), sel.MainCaret());
            } else if (shape == PasteShape::line) {
                SetSelectionAfterEdit(window_, lineStart, lineStart + (pdoc->LengthNoExcept() - before));
            } else {
                auto start = sel.MainCaret() - static_cast<Sci::Position>(text.text.size());
                // RealizeVirtualSpace appends spaces or rewrites blank indentation
                // as leading tabs followed by spaces. Include only whole padding
                // characters, never a tab that also covers existing indentation.
                auto remaining = virtualSpace;
                while (remaining > 0 && start > 0) {
                    const char ch = pdoc->CharAt(start - 1);
                    if (ch != ' ' && ch != '\t') break;
                    const auto width = ch == '\t' ? pdoc->tabInChars : 1;
                    if (width > remaining) break;
                    remaining -= width;
                    --start;
                }
                SetSelectionAfterEdit(window_, start, sel.MainCaret());
            }
        } else if (!pdoc->IsReadOnly()) {
            RepairJoinedCharacters(window_);
            if ((pasteEachRow || shape == PasteShape::line) && sel.IsRectangular()) SyncColumnCarets();
        }
        return;
    }
    {
        wxON_BLOCK_EXIT_OBJ1(window_, EditorControl::SetAutoIndent, window_.AutoIndentEnabled());
        window_.SetAutoIndent(false);
        const core::UndoGroup undo(pdoc);
        // Keep all three edits inside the same RunNativeOperation. Send
        // catches failures at each message boundary and would resume past
        // a failed separator or report a partial append as successful.
        // Select Lines can leave movement extending the selection. Collapse
        // at EOF so the separator and payload cannot replace existing text.
        sel.SetMoveExtends(false);
        ScintillaBase::WndProc(Message::DocumentEnd, 0, 0);
        if (pdoc->Length() != 0) ScintillaBase::WndProc(Message::NewLine, 0, 0);
        insert();
        // PasteRectangular returns to its starting column. The append
        // separator belongs after the last pasted row.
        if (shape == PasteShape::rectangular) SetEmptySelection(pdoc->LengthNoExcept());
        // /c always inserts a final newline; pinned PasteBoardTimer only
        // inserts one when the final document byte is not already an EOL.
        const int last = pdoc->CharAt(pdoc->Length() - 1);
        if (placement == PastePlacement::AppendWithNewlines || (last != '\r' && last != '\n'))
            ScintillaBase::WndProc(Message::NewLine, 0, 0);
    }
    window_.JumpToInitialPosition(window_.Send(Message::GetCurrentPos));
}

void EditorControl::Core::NotifyChange() const noexcept {
    // NotifyModified tracks document edits. NotifyParent forwards wx state changes.
}

void EditorControl::Core::NotifyModified(core::Document* document, core::DocModification modification, void* userData) {
    using enum Scintilla::ModificationFlags;
    const auto flags = std::to_underlying(modification.modificationType);
    const auto has = [flags](Scintilla::ModificationFlags mask) { return (flags & std::to_underlying(mask)) != 0; };
    if (document == pdoc) {
        if (keyInsertion_ == KeyInsertion::TabSpaces && has(InsertCheck)) {
            // Editor::Indent has already removed this caret's selection. Leave
            // leading indentation alone and measure the live prefix for inline Tab.
            const auto pos = modification.position;
            const auto line = pdoc->SciLineFromPosition(pos);
            if (NativeByteRuns::Intersects(*RawNativeBytes(), pdoc->LineStart(line), pos)) {
                // Removing the selection can temporarily join the bytes on
                // either side. Each byte of the incomplete prefix occupies
                // one column again once the spaces separate them.
                const auto prefix = pos - window_.NativeCharacterBoundary(pos, -1);
                const auto column = NativeColumn(Message::GetColumn, pos, line) + prefix;
                const auto count = pdoc->tabInChars - column % pdoc->tabInChars;
                if (count != modification.length) pdoc->ChangeInsertion(std::string(count, ' ').data(), count);
            }
        }
        // Keep Enter and Duplicate Line from consuming an adjacent line break.
        // Duplicate inserts the copied content after the new separator, so
        // only an empty duplicate leaves it touching the following LF.
        if ((keyInsertion_ == KeyInsertion::NewLine || keyInsertion_ == KeyInsertion::DuplicateLine) &&
            has(InsertCheck) && modification.length == 1) {
            const auto pos = modification.position;
            const auto ch = modification.text[0];
            if ((ch == '\n' && pos > 0 && pdoc->CharAt(pos - 1) == '\r') ||
                (ch == '\r' && pdoc->CharAt(pos) == '\n' &&
                 (keyInsertion_ == KeyInsertion::NewLine || pdoc->IsLineStartPosition(pos))))
                pdoc->ChangeInsertion("\r\n", 2);
        }
        // Reserve against the actual deletion after selection filtering.
        // Each completion prefix can follow earlier edits in the same group.
        if ((typedEnclosure_ || keyInsertion_ == KeyInsertion::CompletionPrefix) && has(BeforeDelete)) {
            if (typedEnclosure_ && !typedEnclosure_->shifted.empty()) {
                // The core surrounds the copied bytes with two ASCII delimiters.
                nativeBytes_.ExpectInsertion(modification.position, modification.length + EnclosureDelimiterBytes,
                                             std::exchange(typedEnclosure_->shifted, {}));
            }
            nativeBytes_.ReserveReplacement(modification.position, modification.position + modification.length,
                                            pdoc->IsCollectingUndo());
        }
        if (has(BeforeInsert | BeforeDelete))
            nativeBytes_.BeforeChange(pdoc->UndoCurrent(), pdoc->IsCollectingUndo(), has(Undo), has(Redo),
                                      has(BeforeInsert), modification.position, modification.length, modification.text);
        else if (has(InsertText | DeleteText)) {
            for (auto& pos : trackedSeparators_) {
                if (has(DeleteText) && pos.Position() >= modification.position &&
                    pos.Position() < modification.position + modification.length)
                    pos.SetPosition(Sci::invalidPosition);
                else
                    pos.MoveForInsertDelete(has(InsertText), modification.position, modification.length, true);
            }
            // BatchUpdate can suppress parent notifications. Publish provenance
            // and invalidate cached document state before any UI callbacks.
            nativeBytes_.AfterChange(has(InsertText), modification.position, modification.length);
            ++window_.documentRevision_;
            // An edit can change the prefix without moving its final caret.
            // CharAdded and AutoCCharDeleted will renew it for live typing.
            if (ac.Active() && modification.position < window_.CompletionState().prefixEnd)
                window_.CompletionState().prefixEnd = Sci::invalidPosition;
            if (modification.position <= countedEnd_) selectionCountDirty_ = true;
            if (modification.linesAdded != 0) window_.lineNumberWidthDirty_ = true;
            if (has(DeleteText)) scrollWidthDirty_ = true;
        }
        if (has(ChangeStyle | LexerState)) braceStyleChanged_ = true;
    }
    ScintillaBase::NotifyModified(document, modification, userData);
    // RestoreSelection has just reconstructed the ranges from the saved corners.
    if (document == pdoc && has(Undo | Redo) && has(LastStepInUndoRedo) && !pdoc->TentativeActive()) {
        RestoreNativeRectangleRanges();
        // Without selection history the core restores the edit offset. It
        // may now be between two bytes of a single character or CRLF.
        if (!Scintilla::FlagSet(undoSelectionHistoryOption, Scintilla::UndoSelectionHistoryOption::Enabled) &&
            sel.Count() == 1 && sel.Empty() && !sel.IsRectangular()) {
            const auto caret = sel.MainCaret();
            const auto fixed = SnapToCharacterBoundary(window_, caret, BoundaryDirection::Forward);
            if (fixed != caret) {
                SetEmptySelection(fixed);
                EnsureCaretVisible();
            }
        }
    }
}

std::string EditorControl::Core::SelectedBytes(std::optional<unsigned> nativeCodePage, SelectionFormat format) {
    const bool binary = format == SelectionFormat::Binary;
    if (nativeCodePage) return NativeSelectedBytes(binary, nativeCodePage);
    std::string result;
    RunNativeOperation([&] {
        core::SelectionText selected;
        selected.asBinary = binary;
        CopySelectionRange(selected);
        result.assign(selected.AsView());
    });
    return result;
}

void EditorControl::Core::ForEachSelectedRange(const auto& append, bool wholeCharacters) const {
    const auto ranges = OrderedSelectionRanges(sel, wholeCharacters ? SelectionOrder::Start : SelectionOrder::Caret);
    const auto separator = SelectionSeparator();
    for (size_t index = 0; index < ranges.size(); ++index) {
        auto start = ranges[index]->Start().Position();
        auto end = ranges[index]->End().Position();
        if (wholeCharacters && start < end) {
            start = CharacterBoundary(start, -1);
            end = CharacterBoundary(end, 1);
            // Two or more ranges can divide one character. Decode them
            // together without duplicating it or inserting a separator.
            size_t carets = 0;
            while (index + 1 < ranges.size() && ranges[index + 1]->Start().Position() < end) {
                const auto& next = *ranges[++index];
                if (next.Length())
                    end = std::max(end, CharacterBoundary(next.End().Position(), 1));
                else
                    ++carets;
            }
            // Empty ranges still contribute separators after the merged
            // text, but cannot interrupt a character shared by two ranges.
            for (; carets; --carets) {
                append(start, end, separator);
                start = end;
            }
        }
        append(start, end, index + 1 != ranges.size() ? separator : std::string_view{});
    }
}

std::string EditorControl::Core::ClipboardRange(Sci::Position start, Sci::Position end) const {
    const auto page = window_.nativeBufferCodePage_;
    if (!page || nativeBytes_.Snapshot()->empty() || start >= end) return RangeText(start, end);
    auto copy = CopyDocumentRange(start, end);
    if (copy.raw.empty()) return std::move(copy.bytes);
    // Unmarked text is already UTF-8. Only decode literal native spans, even
    // when adjacent raw bytes happen to form a valid UTF-8 character.
    return DecodeNativeSpans(copy.bytes, copy.raw, *page);
}

void EditorControl::Core::ClipboardSelection(core::SelectionText& text, bool wholeCharacters) const {
    const bool align = wholeCharacters && (HasStreamRanges() || sel.IsRectangular());
    if (sel.Empty() || (!align && (!window_.nativeBufferCodePage_ || nativeBytes_.Snapshot()->empty()))) {
        CopySelectionRange(text);
        return;
    }
    std::string bytes;
    ForEachSelectedRange(
        [&](intptr_t start, intptr_t end, std::string_view separator) {
            bytes += ClipboardRange(start, end);
            bytes += separator;
        },
        align);
    text.Copy(bytes, pdoc->dbcsCodePage, sel.IsRectangular(), sel.selType == core::Selection::SelTypes::lines);
}

void EditorControl::Core::CopyConversionMarks(NativeTextCopy& text, ConversionInput input, intptr_t start, intptr_t end,
                                              intptr_t offset) {
    const auto raw = nativeBytes_.Snapshot();
    if (input != ConversionInput::ScanAscii || !window_.nativeBufferCodePage_) {
        NativeByteRuns::CopyRanges(text.raw, *raw, start, end, offset);
        return;
    }
    // A deleted lead can leave marked ASCII in a number or percent escape.
    // Preserve only native characters and any trail at a read-only range start.
    auto range = std::ranges::upper_bound(*raw, start, {}, &NativeByteRange::end);
    for (; range != raw->end() && range->start < end; ++range) {
        auto first = std::max(start, range->start);
        const auto last = std::min(end, range->end);
        if (first == start) {
            const auto next = std::min(last, window_.NativeCharacterBoundary(first, 1));
            if (next > first) text.raw.push_back({offset, offset + (next - first)});
            first = next;
        }
        if (first == last) continue;
        const auto destination = offset + (first - start);
        AppendNativeCharacters(text.raw, std::string_view(text.bytes).substr(destination, last - first), destination,
                               *window_.nativeBufferCodePage_);
    }
}

EditorControl::Core::ConversionSelection EditorControl::Core::ReadConversionSelection(ConversionInput input,
                                                                                      std::optional<unsigned> page) {
    ConversionSelection selection;
    if (sel.Empty()) return selection;
    if (!RunNativeOperation([&] {
            AdjustedRanges adjusted;
            if (!CollectStreamRanges(StreamEdit::MapText, adjusted)) return;
            const auto& main = adjusted.ranges.empty() ? sel.RangeMain() : adjusted.ranges[adjusted.main];
            selection.start = main.Start().Position();
            selection.end = main.End().Position();
            // An empty main range still receives text from other selections.
            if (selection.start == selection.end && sel.selType == core::Selection::SelTypes::stream &&
                !pdoc->IsReadOnly())
                selection.start = selection.end = CharacterBoundary(selection.start, 1, false);

            auto& bytes = selection.text.bytes;
            const bool binary = input == ConversionInput::Binary;
            const auto raw = nativeBytes_.Snapshot();
            const bool trackNative =
                !raw->empty() && (input == ConversionInput::ScanAscii || input == ConversionInput::PreserveNative);
            if (adjusted.ranges.empty()) {
                bytes = SelectedBytes(page, binary ? SelectionFormat::Binary : SelectionFormat::Text);
                if (!trackNative || bytes.empty()) return;
                intptr_t offset = 0;
                ForEachSelectedRange([&](intptr_t start, intptr_t end, std::string_view separator) {
                    if (start < end) CopyConversionMarks(selection.text, input, start, end, offset);
                    offset += end - start + static_cast<intptr_t>(separator.size());
                });
                return;
            }
            // Match CopySelectionRange order and separators after merging split characters.
            std::sort(adjusted.ranges.begin(), adjusted.ranges.end());
            for (const auto& range : adjusted.ranges) {
                if (&range != &adjusted.ranges.front()) bytes += SelectionSeparator();
                const auto start = range.Start().Position();
                const auto end = range.End().Position();
                if (start == end) continue;
                const auto offset = static_cast<intptr_t>(bytes.size());
                if (page)
                    bytes += NativeBytesFromRanges(RangeText(start, end), start, *raw, page);
                else
                    bytes += RangeText(start, end);
                if (trackNative) CopyConversionMarks(selection.text, input, start, end, offset);
            }
            if (!binary) std::replace(bytes.begin(), bytes.end(), '\0', ' ');
        }))
        return {};
    return selection;
}

std::string EditorControl::Core::NativeSelectedBytes(bool binary, std::optional<unsigned> codePage) {
    if (sel.Empty()) return {};
    std::string result;
    const auto raw = nativeBytes_.Snapshot();
    if (!RunNativeOperation([&] {
            ForEachSelectedRange([&](intptr_t start, intptr_t end, std::string_view separator) {
                result += NativeBytesFromRanges(RangeText(start, end), start, *raw, codePage);
                result += separator;
            });
        }))
        return {};
    if (!binary) std::replace(result.begin(), result.end(), '\0', ' ');
    return result;
}

std::string EditorControl::Core::NativeBytesAfter(intptr_t position, std::optional<unsigned> codePage) const {
    // A native lead cannot consume an ASCII trail across a provenance
    // boundary. Both UTF-8 and GB18030 require at most four source bytes.
    const auto raw = RawNativeBytes();
    const auto range = std::ranges::upper_bound(*raw, position, {}, &NativeByteRange::end);
    auto end = std::min(position + core::UTF8MaxBytes, pdoc->Length());
    if (range != raw->end()) {
        if (position >= range->start) return RangeText(position, std::min(end, range->end));
        end = std::min(end, range->start);
    }
    return NativeBytesFromRanges(RangeText(position, end), position, {}, codePage);
}

NativeTextCopy EditorControl::Core::CopyDocumentRange(Sci::Position start, Sci::Position end) const {
    // An appended separator leaves the original selection in place.
    // Its copy and the shifted byte origins are already prepared.
    if (typedEnclosure_ && typedEnclosure_->start == start &&
        static_cast<Sci::Position>(typedEnclosure_->prepared.bytes.size()) == end - start) {
        typedEnclosure_->start = Sci::invalidPosition;
        return std::move(typedEnclosure_->prepared);
    }
    NativeTextCopy copy;
    if (rangeEnclosures_ && !rangeEnclosures_->empty()) {
        // Temporary separators and virtual padding can move the selection.
        // Fill the reserved buffers from its current bounds, right to left.
        copy = std::move(rangeEnclosures_->back());
        rangeEnclosures_->pop_back();
        copy.bytes.resize(end - start);
        pdoc->GetCharRange(copy.bytes.data(), start, end - start);
    } else {
        copy.bytes = RangeText(start, end);
    }
    NativeByteRuns::CopyRanges(copy.raw, *nativeBytes_.Snapshot(), start, end, 0);
    // InsertCharacter copies before clearing only when enclosing a selection.
    // Prepare the shifted origins before the original range can be lost.
    if (typedEnclosure_) typedEnclosure_->shifted = EnclosedNativeRanges(copy.raw);
    return copy;
}

Sci::Position EditorControl::Core::InsertDocumentCopy(Sci::Position position, NativeTextCopy copy) {
    if (copy.raw.empty()) return pdoc->InsertString(position, copy.bytes);
    nativeBytes_.ExpectInsertion(position, static_cast<intptr_t>(copy.bytes.size()), std::move(copy.raw));
    wxON_BLOCK_EXIT_OBJ0(nativeBytes_, NativeByteHistory::FinishInsertion);
    return pdoc->InsertString(position, copy.bytes);
}

core::SelectionSegment EditorControl::Core::ReplacementTarget() const noexcept {
    // Backward search needs directed endpoints. Plan and apply replacements
    // in document order before trimming common bytes. At a single physical
    // position only the original start determines the virtual gap.
    auto range = targetRange;
    if (range.start.Position() > range.end.Position()) std::swap(range.start, range.end);
    return range;
}

intptr_t EditorControl::Core::ReplaceTargetWithNativeBytes(std::string_view text, NativeByteRanges ranges) {
    // RealizeVirtualSpace can insert padding of exactly the replacement's
    // length at the original target. BeforeInsert passes the source buffer
    // through synchronously, even if indentation moved the insertion point.
    const auto start = ReplacementTarget().start;
    const auto source = start.VirtualSpace() ? text.data() : nullptr;
    nativeBytes_.ExpectInsertion(start.Position(), static_cast<intptr_t>(text.size()), std::move(ranges), source);
    wxON_BLOCK_EXIT_OBJ0(nativeBytes_, NativeByteHistory::FinishInsertion);
    return WndProc(Message::ReplaceTarget, text.size(), reinterpret_cast<intptr_t>(text.data()));
}

void EditorControl::Core::ListNotify(core::ListBoxEvent* event) {
    // Native list selection and double-click bypass the editor's WndProc.
    // Reading the selected label can fail before NotifyParent is reached.
    if (ac.Active()) RunNativeOperation([&] { ScintillaBase::ListNotify(event); });
}

void EditorControl::Core::NotifyParent(Scintilla::NotificationData& notification) const noexcept {
    RecordNotificationChanges(notification);
    // Overtype needs one insertion per scalar, but typing assistance must
    // not add brackets, whitespace or completions inside a committed phrase.
    if (insertingImePhrase_ && notification.nmhdr.code == Scintilla::Notification::CharAdded &&
        notification.characterSource == Scintilla::CharacterSource::ImeResult)
        return;
    try {
        const bool confirming = notification.nmhdr.code == Scintilla::Notification::AutoCSelection;
        // The document can become read-only or the caret can move into
        // virtual space without changing the byte offset of the prefix.
        if (confirming &&
            (pdoc->IsReadOnly() || (sel.RangeMain().caret.VirtualSpace() && notification.position < sel.MainCaret()))) {
            window_.Send(Message::AutoCCancel);
            window_.typing_.ResetCompletionState();
            return;
        }
        if (confirming && (sel.IsRectangular() || sel.Count() > 1)) {
            // Completion selects the main prefix before the first edit. Preserve
            // all ranges on failure as well as for Undo after a successful edit.
            auto& editor = *window_.core_;
            const auto previousStatus = errorStatus;
            const auto revision = window_.DocumentRevision();
            const bool completed = editor.RunSelectionEdit([&] {
                const CommandUndoGroup selection(editor);
                window_.typing_.HandleNotification(notification);
            });
            // A cancelled completion should not clear an earlier error.
            if (completed && window_.DocumentRevision() == revision) editor.errorStatus = previousStatus;
            return;
        }
        if (window_.typing_.HandleNotification(notification)) return;
        if (notification.nmhdr.code == Scintilla::Notification::DwellStart && !ac.Active()
#ifdef __WXMSW__
            && !imeComposing_
#endif
        ) {
            window_.ShowColorCallTip(notification.position);
        } else if (notification.nmhdr.code == Scintilla::Notification::CallTipClick) {
            window_.QueueColorCallTipEdit();
        }
        UpdateNotificationState(notification);
    } catch (const std::bad_alloc&) {
        // Notifications run inside the document's edit/undo transaction. Keep
        // its mandatory revision bookkeeping even if optional UI work fails.
        const_cast<Core*>(this)->RecoverFromResourceFailure(Scintilla::Status::BadAlloc);
    } catch (const core::Failure& failure) {
        const_cast<Core*>(this)->RecoverFromResourceFailure(failure.status);
    } catch (const std::runtime_error&) {
        const_cast<Core*>(this)->RecoverFromResourceFailure(Scintilla::Status::Failure);
    }
}

void EditorControl::Core::RecordNotificationChanges(const Scintilla::NotificationData& notification) const noexcept {
    SelectionRevision();
    // Typing and Backspace update the prefix while the same list stays open.
    // A selection change alone must not extend it over existing text.
    if (ac.Active() && (notification.nmhdr.code == Scintilla::Notification::CharAdded ||
                        notification.nmhdr.code == Scintilla::Notification::AutoCCharDeleted))
        window_.CompletionState().prefixEnd = sel.MainCaret();
    if (notification.nmhdr.code == Scintilla::Notification::Zoom) {
        window_.lineNumberWidthDirty_ = true;
        window_.bookmarkMarginWidthDirty_ = true;
        window_.foldMarginWidthDirty_ = true;
    }
}

void EditorControl::Core::UpdateNotificationState(const Scintilla::NotificationData& notification) const {
    if (notification.nmhdr.code == Scintilla::Notification::UpdateUI) window_.occurrences_.Update(notification.updated);
    // Original bookmark-margin clicks use the clicked line and keep the caret.
    if (notification.nmhdr.code == Scintilla::Notification::MarginClick &&
        notification.margin == EditorMargin::Bookmark && window_.BookmarkMarginVisible()) {
        const auto line = window_.Send(Message::LineFromPosition, notification.position);
        EditorBookmarks::Toggle(window_, line);
    }
    using enum Scintilla::Notification;
    switch (notification.nmhdr.code) {
    case UpdateUI: {
        using Scintilla::Update;
        const auto flags = std::to_underlying(notification.updated);
        if ((flags & ~std::to_underlying(Update::VScroll | Update::HScroll)) == 0) break;
        // The pinned NotifyParent virtual is const. EditorControl owns this
        // mutable Core, and brace decoration updates use its normal WndProc path.
        const_cast<Core*>(this)->UpdateVisualBraceMatching();
        window_.QueueStateChange(Scintilla::FlagSet(notification.updated, Update::Text | Update::LineCount)
                                     ? EditorStateChange::Text
                                     : EditorStateChange::Selection);
        break;
    }
    case Zoom:
        window_.SetCurrentLineHighlightMode(window_.GetCurrentLineHighlightMode());
        window_.QueueStateChange(EditorStateChange::Zoom);
        break;
    case SavePointReached:
    case SavePointLeft:
        window_.QueueStateChange(EditorStateChange::SavePoint);
        break;
    default:
        break;
    }
}

std::unique_ptr<core::CaseFolder> EditorControl::Core::CaseFolderForEncoding() const {
    // The document always contains UTF-8, including when disk encoding differs.
    return std::make_unique<core::CaseFolderUnicode>();
}

namespace {
std::optional<NativeTextCopy> MapNativeSelection(const NativeTextCopy& source, const auto& map) {
    // Keep sentence boundaries, word context and the original comparison
    // through the first NUL across the whole selection. These mappings
    // preserve the UTF-8 SUBSTITUTE control, including literal occurrences.
    constexpr char substitute = '\x1a';
    auto masked = source.bytes;
    for (const auto range : source.raw)
        std::fill(masked.begin() + range.start, masked.begin() + range.end, substitute);
    auto mapped = map(masked);
    if (!mapped) return std::nullopt;
    if (*mapped == masked) return source;
    NativeTextCopy result{std::move(*mapped), {}};
    if (std::ranges::count(result.bytes, substitute) != std::ranges::count(masked, substitute)) return std::nullopt;

    size_t input = 0;
    size_t output = 0;
    for (const auto range : source.raw) {
        // Skip literal substitutes before this run in both strings.
        while ((input = masked.find(substitute, input)) < static_cast<size_t>(range.start)) {
            ++input;
            output = result.bytes.find(substitute, output) + 1;
        }
        output = result.bytes.find(substitute, output);
        const auto length = static_cast<size_t>(range.end - range.start);
        if (result.bytes.compare(output, length, masked, input, length) != 0) return std::nullopt;
        result.bytes.replace(output, length, source.bytes, input, length);
        result.raw.push_back({static_cast<intptr_t>(output), static_cast<intptr_t>(output + length)});
        input += length;
        output += length;
    }
    return result;
}

NativeTextCopy MapNativeSpans(const NativeTextCopy& source, int command) {
    if (command >= CustomCaseCommand::Sentence && command <= CustomCaseCommand::Katakana)
        return MapNativeSelection(
                   source, [command](std::string_view text) { return std::optional{MapCustomCase(text, command)}; })
            .value_or(source);
    NativeTextCopy result;
    const auto appendMapped = [&](std::string_view part) {
        if (part.empty()) return;
        if (command != CustomCaseCommand::Upper && command != CustomCaseCommand::Lower) {
            result.bytes += MapCustomCase(part, command);
            return;
        }
        // The pinned converter rejects a full buffer. A single span can
        // expand threefold without filling the complete selection buffer.
        const auto offset = result.bytes.size();
        const auto capacity = part.size() * core::maxExpansionCaseConversion + 1;
        result.bytes.resize(offset + capacity);
        const auto conversion =
            command == CustomCaseCommand::Upper ? core::CaseConversion::upper : core::CaseConversion::lower;
        const auto count =
            core::CaseConvertString(result.bytes.data() + offset, capacity, part.data(), part.size(), conversion);
        result.bytes.resize(offset + count);
    };
    const std::string_view text = source.bytes;
    intptr_t offset = 0;
    for (const auto range : source.raw) {
        appendMapped(text.substr(offset, range.start - offset));
        const auto first = static_cast<intptr_t>(result.bytes.size());
        result.bytes += text.substr(range.start, range.end - range.start);
        result.raw.push_back({first, static_cast<intptr_t>(result.bytes.size())});
        offset = range.end;
    }
    appendMapped(text.substr(offset));
    return result;
}
} // namespace

bool EditorControl::Core::ReplaceMappedText(Sci::Position start, const NativeTextCopy& source,
                                            const NativeTextCopy& result) {
    const auto replace = [&](const LineChange& change) {
        const auto first = start + static_cast<Sci::Position>(change.begin);
        core::Range range(first, start + static_cast<Sci::Position>(change.end));
        auto replacement =
            std::string_view(result.bytes).substr(change.outputBegin, change.outputEnd - change.outputBegin);
        pdoc->TrimReplacement(replacement, range);
        const auto prefix = static_cast<intptr_t>(change.outputBegin) + (range.start - first);
        NativeByteRanges raw;
        const auto length = static_cast<intptr_t>(replacement.size());
        NativeByteRuns::CopyRanges(raw, result.raw, prefix, prefix + length, 0);
        nativeBytes_.ExpectInsertion(range.start, length, std::move(raw));
        wxON_BLOCK_EXIT_OBJ0(nativeBytes_, NativeByteHistory::FinishInsertion);
        if (NeedsInsertionFirst(*pdoc, {range.start, range.end}, replacement))
            return InsertBeforeRemoving(range.start, range.end, replacement, ReplacementRange::Target) == length;
        if (length) nativeBytes_.ReserveReplacement(range.start, range.end, pdoc->IsCollectingUndo());
        if (!range.Empty() && !pdoc->DeleteChars(range.start, range.end - range.start)) return false;
        return !length || pdoc->InsertString(range.start, replacement) == length;
    };
    // Map with the complete selection's word and sentence context, then
    // replace only the changed parts of rows whose separators survived.
    if (source.bytes.find_first_of("\r\n") != std::string::npos) {
        if (const auto changes = LineBodyChanges(source.bytes, result.bytes)) {
            for (auto it = changes->rbegin(); it != changes->rend(); ++it) {
                if (!replace(*it)) return false;
            }
            return true;
        }
    }
    return replace({0, source.bytes.size(), 0, result.bytes.size()});
}

bool EditorControl::Core::MapSelectionText(CaseMapping mapping, std::span<NativeTextCopy> prepared) {
    // Retain the original core's read-only selection repair.
    if (pdoc->IsReadOnly()) return false;
    const auto command = std::to_underlying(mapping);
    const bool letterCase = mapping == CaseMapping::upper || mapping == CaseMapping::lower;
    const bool encodeHex = command == CustomCaseCommand::CharacterToHex;
    if (prepared.empty() && !letterCase &&
        !(command >= CustomCaseCommand::CharacterToHex && command <= CustomCaseCommand::Katakana))
        return false;

    // Adapt Editor::ChangeCaseOfSelection for stable line starts and native bytes.
    const core::UndoGroup undo(pdoc);
    const auto revision = window_.DocumentRevision();
    const auto lines = pdoc->LinesTotal();
    bool joined = false;
    for (size_t i = 0; i < sel.Count(); ++i) {
        auto current = sel.Range(i);
        const auto start = current.Start().Position();
        const auto end = current.End().Position();
        if (start == end) continue;
        const auto source = CopyDocumentRange(start, end);
        NativeTextCopy result;
        if (!prepared.empty()) {
            result = std::move(prepared.front());
            prepared = prepared.subspan(1);
        } else if (source.raw.empty() || (encodeHex && !window_.nativeBufferCodePage_)) {
            result.bytes = CaseMapString(source.bytes, mapping);
        } else if (encodeHex) {
            // Character to Hex consumes every character, including marked
            // native runs. Map the whole selection for the single-scalar annotation.
            result.bytes =
                CaseMapString(DecodeNativeSpans(source.bytes, source.raw, *window_.nativeBufferCodePage_), mapping);
        } else {
            result = MapNativeSpans(source, command);
        }
        if (result.bytes == source.bytes) continue;
        if (!ReplaceMappedText(start, source, result)) {
            errorStatus = Scintilla::Status::Failure;
            return true;
        }
        const auto delta = static_cast<Sci::Position>(result.bytes.size()) - (end - start);
        if (current.anchor > current.caret)
            current.anchor.Add(delta);
        else
            current.caret.Add(delta);
        sel.Range(i) = current;
        joined = joined || pdoc->IsCrLf(start - 1) || pdoc->IsCrLf(end + delta - 1);
    }
    // Decoded CR or LF can pair with a byte outside the selection or
    // split a rectangle row in two. Repair after visiting every range,
    // while the resulting selection can still be recorded for Redo.
    if (joined || (sel.IsRectangular() && pdoc->LinesTotal() != lines)) window_.RepairReplacementSelections(revision);
    return true;
}

std::string EditorControl::Core::CaseMapString(const std::string& value, CaseMapping mapping) const {
#ifdef __WXMSW__
    if (IsElsTransliteration(std::to_underlying(mapping)) && !preparedElsMappings_.empty()) {
        auto result = preparedElsMappings_.front().bytes;
        preparedElsMappings_ = preparedElsMappings_.subspan(1);
        return result;
    }
#endif
    if (mapping == CaseMapping::upper) return core::CaseConvertString(value, core::CaseConversion::upper);
    if (mapping == CaseMapping::lower) return core::CaseConvertString(value, core::CaseConversion::lower);
    return MapCustomCase(value, std::to_underlying(mapping));
}

#ifdef __WXMSW__
bool EditorControl::Core::TransliterateSelections(int command) {
    // ELS must finish every range before the original core opens its UndoGroup:
    // a failed later service call must retain text, save point and pending Redo.
    if (vs.ProtectionActive() && SelectionContainsProtected()) return true;
    AdjustedRanges adjusted;
    if (!CollectStreamRanges(StreamEdit::MapText, adjusted)) return true;
    const bool preserveNative = !nativeBytes_.Snapshot()->empty() && !pdoc->IsReadOnly();
    std::vector<NativeTextCopy> mapped;
    const auto count = adjusted.ranges.empty() ? sel.Count() : adjusted.ranges.size();
    for (size_t index = 0; index < count; ++index) {
        auto range = adjusted.ranges.empty() ? sel.Range(index) : adjusted.ranges[index];
        range.ClearVirtualSpace();
        if (!range.Length()) continue;
        const auto start = range.Start().Position();
        const auto end = range.End().Position();
        if (preserveNative) {
            auto source = CopyDocumentRange(start, end);
            auto result = MapNativeSelection(
                source, [command](std::string_view text) { return MapElsTransliteration(text, command); });
            if (!result) return false;
            mapped.push_back(std::move(*result));
        } else {
            auto result = MapElsTransliteration(RangeText(start, end), command);
            if (!result) return false;
            mapped.push_back({std::move(*result), {}});
        }
    }
    // Apply exactly the ranges passed to ELS. A successful service call
    // can still leave every selected character unchanged.
    bool success = false;
    RunPreparedStreamEdit(StreamEdit::MapText, adjusted, [&] {
        if (mapped.empty() || MapSelectionText(static_cast<CaseMapping>(command), mapped)) {
            success = true;
            return;
        }
        // The original read-only path consumes the same prepared results.
        wxON_BLOCK_EXIT_SET(preparedElsMappings_, preparedElsMappings_);
        preparedElsMappings_ = mapped;
        ChangeCaseOfSelection(static_cast<CaseMapping>(command));
        success = true;
    });
    return success;
}
#endif

bool SCICALL EditorControl::Core::DragThreshold(core::Point start, core::Point now) const noexcept {
#ifdef __WXMSW__
    const auto dpi = GetDpiForWindow(static_cast<HWND>(window_.GetHandle()));
    return std::abs(start.x - now.x) > GetSystemMetricsForDpi(SM_CXDRAG, dpi) ||
           std::abs(start.y - now.y) > GetSystemMetricsForDpi(SM_CYDRAG, dpi);
#else
    return core::Editor::DragThreshold(start, now);
#endif
}

bool EditorControl::Core::DragSourceUnchanged() const {
    // The native drag loop can dispatch a reload or a selection change
    // before either a self-drop or an external move deletes the source.
    return dragSource_ && IsCurrent(*dragSource_);
}

core::SelectionRange EditorControl::Core::DragRange() const {
    // Only one stream selection can start a drag. Resolve it without
    // moving the live endpoints while the platform can cancel the drag.
    auto range = sel.RangeMain();
    if (range.Length()) AlignCharacterRange(range);
    return range;
}

struct EditorControl::Core::DropPreparation {
    bool moving = false;
    std::string padding;
    Sci::Position previousIndent = 0;
    bool PreparePadding(Core& editor, TextDropPosition target, const core::SelectionRange& source);
    void RemovePreviousIndent(core::Document& doc, Sci::Position inserted) const;
};

// Match Editor::RealizeVirtualSpace and Document::SetLineIndentation before
// deleting the source. A move within the same row can change its indentation.
bool EditorControl::Core::DropPreparation::PreparePadding(Core& editor, TextDropPosition target,
                                                          const core::SelectionRange& source) {
    const auto& doc = *editor.pdoc;
    const auto sourceStart = source.Start().Position();
    const auto sourceEnd = source.End().Position();
    auto start = doc.LineStartPosition(target.offset);
    const bool joinsSource = moving && sourceEnd >= start && sourceEnd <= target.offset;
    if (joinsSource) start = doc.LineStartPosition(sourceStart);
    Sci::Position indent = 0;
    for (auto pos = start; pos < target.offset; ++pos) {
        if (joinsSource && pos == sourceStart) {
            pos = sourceEnd;
            if (pos == target.offset) break;
        }
        const auto ch = doc.CharAt(pos);
        if (ch != ' ' && ch != '\t') {
            // A nonblank line receives only the additional spaces.
            padding.assign(target.virtualSpace, ' ');
            return true;
        }
        indent = ch == '\t' ? (indent / doc.tabInChars + 1) * doc.tabInChars : indent + 1;
    }
    // Rebuilding indentation deletes the original whitespace. Check the
    // whole prefix, including any part that will join across the source.
    if (editor.RangeContainsProtected(start, target.offset)) return false;
    previousIndent = target.offset - start - (joinsSource ? sourceEnd - sourceStart : 0);
    padding = IndentationBytes(doc, indent + target.virtualSpace);
    return true;
}

void EditorControl::Core::DropPreparation::RemovePreviousIndent(core::Document& doc, Sci::Position inserted) const {
    if (!previousIndent) return;
    // Only discard the old indentation after the drop succeeds, and only
    // if it is still a whitespace-only prefix of the expected length.
    const auto line = doc.SciLineFromPosition(inserted);
    const auto start = doc.LineStart(line);
    if (inserted - start == previousIndent && doc.GetLineIndentPosition(line) >= inserted)
        doc.DeleteChars(start, previousIndent);
}

bool EditorControl::Core::DropTextAt(TextDropPosition target, std::string_view text, bool move) {
    const bool internal = inDragDrop == DragDrop::dragging;
    // A rejected self-drop must not be finalized as an outgoing move.
    if (internal) dropWentOutside = false;
    if (window_.DocumentRevision() != target.revision || !CanReceiveText()) return false;
    // DropAt adjusts the destination after deleting the source and skips
    // protected text only when the caret gives it a direction to move.
    if (IsProtectedEdit(window_, target.offset, target.offset)) return false;
    bool accepted = false;
    return RunNativeOperation([&] {
               if (internal && !DragSourceUnchanged()) return;
               DropPreparation drop;
               drop.moving = move && internal;
               const auto source = internal ? DragRange() : sel.RangeMain();
               // ClearSelection skips protected ranges, but DropAt would
               // still insert the copy at a deletion-adjusted position.
               if (drop.moving && RangeContainsProtected(source)) return;
               const core::SelectionPosition position(target.offset, target.virtualSpace);
               if (target.virtualSpace > 0) {
                   const bool copyAtEdge = !move && (position == source.Start() || position == source.End());
                   if ((!internal || copyAtEdge || !source.Contains(position)) &&
                       !drop.PreparePadding(*this, target, source))
                       return;
               }
               wxON_BLOCK_EXIT_SET(pendingDrop_, pendingDrop_);
               wxON_BLOCK_EXIT_OBJ0(nativeBytes_, NativeByteHistory::FinishInsertion);
               pendingDrop_ = &drop;
               const auto apply = [&] {
                   // DropAt selects the inserted bytes. Keep both endpoints outside
                   // newly joined CRLF and native pairs before recording Redo.
                   const core::UndoGroup group(pdoc);
                   DropAt(position, text, move, false);
                   if (window_.DocumentRevision() != target.revision) {
                       if (!drop.padding.empty()) {
                           drop.RemovePreviousIndent(*pdoc, sel.RangeMain().anchor.Position());
                           auto anchor = sel.RangeMain().anchor;
                           anchor.Add(static_cast<Sci::Position>(drop.padding.size()));
                           SetSelection(sel.RangeMain().caret, anchor);
                       }
                       RepairJoinedCharacters(window_);
                   }
                   accepted = true;
               };
               if (source == sel.RangeMain()) {
                   apply();
               } else {
                   // DropAt must read, remove and adjust the target by the
                   // same whole characters used for the external offer.
                   RunSelectionEdit([&] {
                       const CommandUndoGroup group(*this);
                       SetSelection(source.caret, source.anchor);
                       apply();
                   });
               }
           }) &&
           accepted;
}

NativeTextCopy EditorControl::Core::PrepareDrop(std::string_view value, core::SelectionPosition& position) {
    const auto first = SelectionStart().Position();
    const auto last = SelectionEnd().Position();
    const auto prepare = [&](NativeTextCopy copy) {
        if (pendingDrop_) {
            if (!pendingDrop_->padding.empty()) {
                // DropAt needs the full column for self-drop hit testing. Only
                // consume it once the padding is part of the inserted text.
                copy.bytes.insert(0, pendingDrop_->padding);
                position.SetVirtualSpace(0);
                const auto offset = static_cast<intptr_t>(pendingDrop_->padding.size());
                for (auto& range : copy.raw) {
                    range.start += offset;
                    range.end += offset;
                }
            }
            if (pendingDrop_->moving) nativeBytes_.ReserveReplacement(first, last, pdoc->IsCollectingUndo(), &copy);
        }
        return copy;
    };
    if (inDragDrop != DragDrop::dragging || !dragSource_)
        return prepare({core::Document::TransformLineEnds(value, pdoc->eolMode), {}});

    // Only a single stream can start a drag. Its plain-text offer replaces
    // NULs with spaces and may repair UTF-8. Read the verified source before
    // DropAt deletes it, converting line endings without stopping at NUL.
    auto source = CopyDocumentRange(first, last);
    value = source.bytes;
    if (value.find_first_of("\r\n") == std::string_view::npos) return prepare(std::move(source));

    NativeByteRuns::OrderedCopy ranges(source.raw);
    std::string text;
    text.reserve(value.size());
    size_t start = 0;
    while (start < value.size()) {
        const auto end = value.find_first_of("\r\n", start);
        const auto length = (end == std::string_view::npos ? value.size() : end) - start;
        if (length) {
            ranges.Copy(start, text.size(), length);
            text.append(value.substr(start, length));
        }
        if (end == std::string_view::npos) break;
        text.append(pdoc->EOLString());
        start = end + (value.substr(end).starts_with("\r\n") ? 2 : 1);
    }
    if (text == value) return prepare(std::move(source));
    return prepare({std::move(text), std::move(ranges.output)});
}

std::string_view EditorControl::Core::DragOffer(std::string& repaired) {
    // CopySelectionRange has no native byte metadata. Decode the marked
    // spans before offering Unicode, even if their bytes look like UTF-8.
    // PrepareDrop still reads the original bytes for an internal transfer.
    const auto source = DragRange();
    if (source != sel.RangeMain() || (window_.nativeBufferCodePage_ && !nativeBytes_.Snapshot()->empty()))
        drag.Copy(ClipboardRange(source.Start().Position(), source.End().Position()), pdoc->dbcsCodePage, false, false);
    const auto offer = drag.AsView();
    if (core::UTF8IsValid(offer)) return offer;
    repaired = WindowsUtf8::ReplaceInvalid(offer);
    return repaired;
}

void EditorControl::Core::StartDrag() {
    // DropAt owns internal deletion/position adjustment and its undo group.
    // Only a completed native move outside this control deletes the source.
    dragSource_ = CaptureEditTarget();
    std::string repaired;
    const auto offer = DragOffer(repaired);
    inDragDrop = DragDrop::dragging;
    dropWentOutside = true;
#ifdef __WXGTK__
    // wxGTK 3.3.3 exits its source loop on pointer events before Wayland
    // acknowledges asynchronous transfers. Retain native GTK ownership
    // through drag-end, including failed and cancelled drops.
    const wxWeakRef<EditorControl> source(&window_);
    const auto result = gtkDragDrop_->Start(offer);
    if (!source) return;
#else
    wxTextDataObject data(wxString::FromUTF8(offer.data(), offer.size()));
    wxDropSource source(&window_);
    source.SetData(data);
    const auto result = source.DoDragDrop(wxDrag_DefaultMove);
#endif
    if (result == wxDragMove && dropWentOutside && DragSourceUnchanged()) {
        // A completed outgoing move deletes the same range as Cut. Record
        // the original byte selection and the caret after any new join.
        const CommandUndoGroup group(*this);
        ClearCutSelection();
    }
    inDragDrop = DragDrop::none;
    ClearDropFeedback();
    drag.Clear();
    dragSource_.reset();
}

bool EditorControl::Core::FineTickerRunning(TickReason reason) const noexcept {
    if (reason == TickReason::scroll) return window_.scrollTimer_.IsRunning();
    if (reason == TickReason::widen) return window_.widenTimer_.IsRunning();
    if (reason == TickReason::dwell) return window_.dwellTimer_.IsRunning();
    return reason == TickReason::caret && window_.caretTimer_.IsRunning();
}

void EditorControl::Core::FineTickerStart(TickReason reason, int millis, int) noexcept {
    if (reason == TickReason::caret)
        window_.caretTimer_.Start(millis);
    else if (reason == TickReason::scroll)
        window_.scrollTimer_.Start(millis);
    else if (reason == TickReason::widen)
        window_.widenTimer_.Start(millis);
    else if (reason == TickReason::dwell)
        window_.dwellTimer_.StartOnce(millis);
}

void EditorControl::Core::FineTickerCancel(TickReason reason) noexcept {
    if (reason == TickReason::caret)
        window_.caretTimer_.Stop();
    else if (reason == TickReason::scroll)
        window_.scrollTimer_.Stop();
    else if (reason == TickReason::widen)
        window_.widenTimer_.Stop();
    else if (reason == TickReason::dwell)
        window_.dwellTimer_.Stop();
}

bool EditorControl::Core::SetIdle(bool on) noexcept {
    // ScintillaWin uses a low-priority 10ms timer, separate from SC_WORK_IDLE.
    // A lexer may leave its EOF newline unstyled; RequestMore would busy-loop.
    if (on && workFinalising_) return false;
    if (idler.state != on) {
        if (on) {
            constexpr int IdleIntervalMilliseconds = 10;
            idler.state = idleTimer_.Start(IdleIntervalMilliseconds);
        } else {
            idleTimer_.Stop();
            idler.state = false;
        }
    }
    return idler.state;
}

void EditorControl::Core::QueueIdleWork(core::WorkItems items, Sci::Position upTo) noexcept {
    if (workFinalising_) return;
    ScintillaBase::QueueIdleWork(items, upTo);
    if (workScheduled_) return;
    workScheduled_ = true;
    // Keep short styling/UI work ahead of the low-priority wrapping idler.
    // This handler owns its callbacks independently of the editor's UI events.
    if (!RunNativeOperation([this] {
            workEvents_.CallAfter([this] {
                workScheduled_ = false;
                RunNativeOperation([this] { IdleWork(); });
            });
        }))
        workScheduled_ = false;
}

void EditorControl::Core::IdleWork() {
    if (workNeeded.items != core::WorkItems::none) ScintillaBase::IdleWork();
}

void EditorControl::Core::SetMouseCapture(bool on) noexcept {
    // ScintillaWin tracks a selection gesture even when native capture is disabled.
    if (on) {
        if (mouseTracking_ != MouseTracking::None) return;
        mouseTracking_ = MouseTracking::Local;
        if (mouseDownCaptures && !window_.HasCapture()) {
            window_.CaptureMouse();
            mouseTracking_ = MouseTracking::Captured;
        }
    } else {
        const auto previous = std::exchange(mouseTracking_, MouseTracking::None);
        if (previous == MouseTracking::Captured && window_.HasCapture()) window_.ReleaseMouse();
    }
}

bool EditorControl::Core::HaveMouseCapture() const noexcept {
    return mouseTracking_ != MouseTracking::None;
}

void EditorControl::Core::UpdateBaseElements() noexcept {
    // Element colours are supplied by the editor's configured style scheme.
}

bool EditorControl::Core::ValidCodePage(int codepage) const noexcept {
    return codepage == Scintilla::CpUtf8;
}

std::string EditorControl::Core::UTF8FromEncoded(std::string_view text) const {
    return std::string(text);
}

std::string EditorControl::Core::EncodedFromUTF8(std::string_view text) const {
    return std::string(text);
}

intptr_t EditorControl::Core::DefWndProc(Message, uintptr_t, intptr_t) {
    return 0;
}
