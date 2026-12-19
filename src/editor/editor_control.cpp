#include "editor/editor_control.h"
#include "editor/font_settings.h"
#include "editor/display_units.h"
#include "editor/editor_ids.h"
#include "editor/native_byte_runs.h"
#include "editor/platform/native_encoding.h"
#include "editor/editor_core.h"
#include "editor/command_undo_group.h"
#include "editor/platform/clipboard.h"
#include "editor/selection_scope.h"
#include "diagnostics/trace.h"
#include <wx/dcclient.h>
#include <wx/wupdlock.h>
#include <wx/settings.h>
#include <cmath>
#include <limits>
#include <algorithm>
#include <type_traits>
#include <utility>
#ifdef __WXGTK__
#include <gtk/gtk.h>
#endif

using Scintilla::Message;
namespace core = Scintilla::Internal;
wxDEFINE_EVENT(wxEVT_EDITOR_STATE_CHANGED, wxCommandEvent);

namespace {
bool UseLineClipboardTag(LineSelectionMode mode) {
    return (std::to_underlying(mode) & std::to_underlying(LineSelectionMode::VisualStudio)) != 0;
}

// Like Styles.cpp::ScaleStylePixel, round once and apply the minimum after
// scaling. MulDiv returns -1 when the result cannot fit in a signed int.
int ScaleStylePixel(double value, int dpi, intptr_t zoom) {
    const double pixels = std::round(value * dpi * zoom / (DisplayUnits::DefaultDpi * DisplayUnits::ZoomPercentScale));
    if (pixels < std::numeric_limits<int>::min() || pixels > std::numeric_limits<int>::max()) return -1;
    return static_cast<int>(pixels);
}
bool HandleControlDelete(EditorControl& editor, const wxKeyEvent& event) {
    if (!event.ControlDown() || event.ShiftDown() || event.AltDown() || event.MetaDown() ||
        (event.GetKeyCode() != WXK_BACK && event.GetKeyCode() != WXK_DELETE))
        return false;
    editor.DeleteWord(event.GetKeyCode() == WXK_BACK);
    return true;
}
} // namespace

template <typename Action> bool EditorControl::RunNativeEvent(Action&& action) {
    return core_->RunNativeOperation(std::forward<Action>(action));
}

template <typename Event, typename Handler>
void EditorControl::BindCoreEvent(const wxEventTypeTag<Event>& type, Handler handler, int id) {
    Bind(
        type,
        [this, handler](Event& event) {
            RunNativeEvent([&] {
                if constexpr (std::is_member_function_pointer_v<Handler>)
                    (this->*handler)(event);
                else
                    handler(event);
            });
        },
        id);
}

EditorControl::EditorControl(wxWindow* parent, int selectionOptions)
    : wxControl(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                wxBORDER_NONE | wxWANTS_CHARS | wxVSCROLL | wxHSCROLL),
      caretTimer_(this), scrollTimer_(this), widenTimer_(this), dwellTimer_(this) {
    // The native Notepad4 host initializes these tables before any document
    // copies its ASCII word classes. The wx host must do the same.
    [[maybe_unused]] static const bool unicodeDataInitialized = [] {
        core::CharClassify::InitUnicodeData();
        return true;
    }();
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    core_ = std::make_unique<Core>(*this, selectionOptions);
    // wxSTC initializes selection colors from the native text-control palette;
    // the core's light-grey selection cannot pair with a dark-theme foreground.
    for (const auto [element, systemColour] : {std::pair{Scintilla::Element::SelectionText, wxSYS_COLOUR_HIGHLIGHTTEXT},
                                               std::pair{Scintilla::Element::SelectionBack, wxSYS_COLOUR_HIGHLIGHT}}) {
        const auto colour = wxSystemSettings::GetColour(systemColour);
        Send(Message::SetElementColour, static_cast<uintptr_t>(element),
             0xFF000000U | colour.Red() | (colour.Green() << 8U) | (colour.Blue() << 16U));
    }
#ifdef __WXMSW__
    // A top-level move can change monitor calibration without changing DPI.
    // The wx member-function binding disconnects when this editor is destroyed.
    wxGetTopLevelParent(this)->Bind(wxEVT_MOVE, &EditorControl::OnHostMove, this);
#endif
    SetAutoInsertMask(AutoInsertMask_Default);
    // Notepad4 89b8b36 Notepad4.cpp startup / GetFoldDisplayEllipsis:
    // editor storage is UTF-8, independently of the document's file encoding.
    Send(Message::FoldDisplayTextSetStyle,
         static_cast<uintptr_t>(std::to_underlying(Scintilla::FoldDisplayTextStyle::Boxed)));
    Send(Message::SetDefaultFoldDisplayText, 0, reinterpret_cast<intptr_t>("\xC2\xB7\xC2\xB7\xC2\xB7"));
    // Original Notepad4.cpp::CreateEditControl current-line preferences.
    Send(Message::SetCaretLineVisibleAlways, 1);
    Send(Message::SetCaretLineHighlightSubLine, 1);
    SetCurrentLineHighlightMode(lineHighlightMode_);
    WXNOTE_TRACE("editor.create", "\ttarget=%p\thandle=%p", static_cast<void*>(this), GetHandle());
    Send(Message::SetMarginTypeN, EditorMargin::LineNumber,
         static_cast<intptr_t>(std::to_underlying(Scintilla::MarginType::Number)));
    Send(Message::SetMarginMaskN, EditorMargin::LineNumber, 0);
    SetLineNumbersVisible(true);
    Send(Message::SetMarginTypeN, EditorMargin::Bookmark,
         static_cast<intptr_t>(std::to_underlying(Scintilla::MarginType::Symbol)));
    Send(Message::SetMarginMaskN, EditorMargin::Bookmark, ~Scintilla::MaskFolders);
    Send(Message::SetMarginSensitiveN, EditorMargin::Bookmark, 1);
    Send(Message::SetMarginCursorN, EditorMargin::Bookmark,
         static_cast<intptr_t>(std::to_underlying(Scintilla::CursorShape::Arrow)));
    SetBookmarkMarginVisible(false);
    // Original Styles.cpp change-history defaults: saved green, modified blue.
    for (const auto marker :
         {Scintilla::MarkerOutline::HistoryRevertedToOrigin, Scintilla::MarkerOutline::HistorySaved,
          Scintilla::MarkerOutline::HistoryModified, Scintilla::MarkerOutline::HistoryRevertedToModified}) {
        const auto colour = marker <= Scintilla::MarkerOutline::HistorySaved ? 0xFF008000 : 0xFFFF8000;
        Send(Message::MarkerSetForeTranslucent, static_cast<uintptr_t>(std::to_underlying(marker)), colour);
        Send(Message::MarkerSetBackTranslucent, static_cast<uintptr_t>(std::to_underlying(marker)),
             marker == Scintilla::MarkerOutline::HistoryRevertedToOrigin ||
                     marker == Scintilla::MarkerOutline::HistoryRevertedToModified
                 ? 0xFF000000 | Send(Message::StyleGetBack,
                                     static_cast<uintptr_t>(std::to_underlying(Scintilla::StylesCommon::LineNumber)))
                 : colour);
    }
    SetCurrentBlockHighlighted(true);
    ApplyCaretAppearance();
    BindCoreEvent(wxEVT_DPI_CHANGED, [this](wxDPIChangedEvent& event) {
        core_->DpiChanged();
        bookmarkMarginWidthDirty_ = true;
        UpdateBookmarkMargin();
        ApplyStylePixelSettings();
        Refresh(false);
        event.Skip();
    });
    BindCoreEvent(wxEVT_SET_FOCUS, [this](wxFocusEvent& event) {
        WXNOTE_TRACE("editor.focus-in", "\ttarget=%p\tfocus=%p", static_cast<void*>(this),
                     static_cast<void*>(wxWindow::FindFocus()));
        Send(Message::SetFocus, 1);
        core_->SyncSystemCaret();
        Refresh(false);
        event.Skip();
    });
    BindCoreEvent(wxEVT_KILL_FOCUS, [this](wxFocusEvent& event) {
        WXNOTE_TRACE("editor.focus-out", "\ttarget=%p\tfocus=%p", static_cast<void*>(this),
                     static_cast<void*>(wxWindow::FindFocus()));
        Send(Message::SetFocus, 0);
        core_->SyncSystemCaret();
        Refresh(false);
        event.Skip();
    });
    BindCoreEvent(wxEVT_TIMER, [this](wxTimerEvent&) { core_->TickCaret(); }, caretTimer_.GetId());
    BindCoreEvent(wxEVT_TIMER, [this](wxTimerEvent&) { core_->TickScroll(); }, scrollTimer_.GetId());
    BindCoreEvent(wxEVT_TIMER, [this](wxTimerEvent&) { core_->TickWiden(); }, widenTimer_.GetId());
    BindCoreEvent(wxEVT_TIMER, [this](wxTimerEvent&) { core_->TickDwell(); }, dwellTimer_.GetId());
    BindCoreEvent(wxEVT_LEFT_DOWN, [this](wxMouseEvent& event) { core_->Mouse(event); });
    BindCoreEvent(wxEVT_LEFT_DCLICK, [this](wxMouseEvent& event) { core_->Mouse(event); });
    BindCoreEvent(wxEVT_LEFT_UP, [this](wxMouseEvent& event) { core_->Mouse(event); });
    const auto rightDown = [this](wxMouseEvent& event) {
        core_->Mouse(event);
#ifdef __WXGTK__
        if (event.RightDClick()) {
            // wxGTK filters the second press into RIGHT_DCLICK and emits its
            // context-menu event only for RIGHT_DOWN. Keep rapid right-clicks
            // usable without emitting another event for ordinary presses.
            wxContextMenuEvent context(wxEVT_CONTEXT_MENU, GetId(), ClientToScreen(event.GetPosition()));
            context.SetEventObject(this);
            ProcessWindowEvent(context);
            return;
        }
#endif
        // wxSTC OnMouseRightDown: let wx generate one native context-menu
        // event after the original core has cancelled completion/CallTip.
        event.Skip();
    };
    BindCoreEvent(wxEVT_RIGHT_DOWN, rightDown);
    BindCoreEvent(wxEVT_RIGHT_DCLICK, rightDown);
    BindCoreEvent(wxEVT_MOTION, [this](wxMouseEvent& event) { core_->Mouse(event); });
    BindCoreEvent(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { core_->MouseDeparted(); });
    BindCoreEvent(wxEVT_MOUSE_CAPTURE_LOST, [this](wxMouseCaptureLostEvent&) { core_->CaptureLost(); });
    BindCoreEvent(wxEVT_MOUSEWHEEL, [this](wxMouseEvent& event) { core_->Wheel(event); });
    const auto scroll = [this](wxScrollWinEvent& event) { core_->Scroll(event); };
    BindCoreEvent(wxEVT_SCROLLWIN_TOP, scroll);
    BindCoreEvent(wxEVT_SCROLLWIN_BOTTOM, scroll);
    BindCoreEvent(wxEVT_SCROLLWIN_LINEUP, scroll);
    BindCoreEvent(wxEVT_SCROLLWIN_LINEDOWN, scroll);
    BindCoreEvent(wxEVT_SCROLLWIN_PAGEUP, scroll);
    BindCoreEvent(wxEVT_SCROLLWIN_PAGEDOWN, scroll);
    BindCoreEvent(wxEVT_SCROLLWIN_THUMBTRACK, scroll);
    BindCoreEvent(wxEVT_SCROLLWIN_THUMBRELEASE, scroll);
    BindCoreEvent(wxEVT_KEY_DOWN, &EditorControl::OnKeyDown);
#ifdef WXNOTEPAD_DIAGNOSTICS
    BindCoreEvent(wxEVT_KEY_UP, [this](wxKeyEvent& event) {
        WXNOTE_TRACE(
            "editor.key-up", "\ttarget=%p\tfocus=%p\tkey=%d\tmodifiers=%d\tlength=%lld\tanchor=%lld\tcaret=%lld",
            static_cast<void*>(this), static_cast<void*>(wxWindow::FindFocus()), event.GetKeyCode(),
            event.GetModifiers(), static_cast<long long>(Send(Message::GetLength)),
            static_cast<long long>(Send(Message::GetAnchor)), static_cast<long long>(Send(Message::GetCurrentPos)));
        event.Skip();
    });
#endif
    BindCoreEvent(wxEVT_CHAR, [this](wxKeyEvent& event) {
        const int character = event.GetUnicodeKey();
        if (character >= 32 && character != WXK_DELETE && !event.ControlDown() && !event.AltDown()) {
            // Keep the conversion owner alive: ToUTF8().data() on a temporary
            // would leave InsertCharacter holding a dangling view.
            const wxString text(wxUniChar(static_cast<unsigned int>(character)));
            const auto utf8 = text.ToUTF8();
            core_->Character(std::string_view(utf8.data(), utf8.length()));
        } else {
            event.Skip();
        }
    });
    BindCoreEvent(wxEVT_PAINT, &EditorControl::OnPaint);
    BindCoreEvent(wxEVT_SIZE, &EditorControl::OnSize);
}

EditorControl::~EditorControl() {
    WXNOTE_TRACE("editor.destroy", "\ttarget=%p", static_cast<void*>(this));
#ifdef __WXGTK__
    if (commitHandler_) g_signal_handler_disconnect(m_imContext, commitHandler_);
    if (preeditStartHandler_) g_signal_handler_disconnect(m_imContext, preeditStartHandler_);
    if (preeditEndHandler_) g_signal_handler_disconnect(m_imContext, preeditEndHandler_);
#endif
    SetDropTarget(nullptr);
}

void EditorControl::Refresh(bool eraseBackground, const wxRect* rect) {
    if (core_) core_->RequestDamage(rect);
    wxControl::Refresh(eraseBackground, rect);
}

void EditorControl::FlushPendingUIUpdate() {
    core_->FlushPendingUIUpdate();
}

void EditorControl::SetColorCallTipMode(ColorCallTipMode mode) {
    constexpr int colorDwellMilliseconds = 250;
    colorCallTipMode_ = mode;
    Send(Message::SetMouseDwellTime, mode == ColorCallTipMode::Off ? Scintilla::TimeForever : colorDwellMilliseconds);
}

void EditorControl::SetLineSelectionMode(LineSelectionMode mode) {
    lineSelectionMode_ = mode;
    if (mode == LineSelectionMode::None) {
        // SetSelectionMode toggles extending movement, even when already
        // in stream mode. Turning off line selection must always end it.
        Send(Message::ChangeSelectionMode, std::to_underlying(Scintilla::SelectionMode::Stream));
        Send(Message::SetMoveExtendsSelection, 0);
    }
}

void EditorControl::SetCurrentLineHighlightMode(LineHighlightMode mode) {
    lineHighlightMode_ = mode;
    const auto element = static_cast<uintptr_t>(std::to_underlying(Scintilla::Element::CaretLineBack));
    // Zoom and mode changes also reach this path outside a full profile refresh.
    if (SystemHighContrast()) {
        Send(Message::SetElementColour, element, 0);
        return;
    }
    if (mode == LineHighlightMode::None) {
        Send(Message::ResetElementColour, element);
        return;
    }
    // Original Styles.cpp::Style_HighlightCurrentLine and stlDefault.cpp.
    // One rounding step preserves ScaleStylePixel's DPI * zoom scaling.
    const bool outline = mode == LineHighlightMode::OutlineFrame;
    const auto style = Fonts().GlobalStyle("Current Line");
    const auto colour = StyleColour(style, outline ? "fore" : "back");
    if (!colour) {
        Send(Message::ResetElementColour, element);
        return;
    }
    const int width =
        outline ? std::max(1, ScaleStylePixel(StyleInteger(style, "size", 0), GetDPI().y, Send(Message::GetZoom))) : 0;
    Send(Message::SetCaretLineFrame, width);
    Send(Message::SetCaretLineLayer, static_cast<uintptr_t>(std::to_underlying(Scintilla::Layer::UnderText)));
    const auto alpha = std::clamp(StyleInteger(style, outline ? "outline" : "alpha", 255), 0, 255);
    Send(Message::SetElementColour, element, *colour | (static_cast<unsigned>(alpha) << 24U));
}

void EditorControl::ApplyStylePixelSettings(std::optional<SyntaxLanguage> language) {
    if (language && styleLanguage_ != language) {
        styleLanguage_ = language;
        QueueStateChange(EditorStateChange::Font);
    }
    constexpr int StrokeWidthHundredthsPerPixel = 100;
    const auto scale = [dpi = GetDPI().y, zoom = Send(Message::GetZoom)](double value) {
        return ScaleStylePixel(value, dpi, zoom);
    };
    const auto whitespace = Fonts().GlobalStyle("Whitespace");
    Send(Message::SetWhitespaceSize, std::max(1, scale(StyleInteger(whitespace, "size", 0))));
    auto lineSpacing = Fonts().GlobalStyle("Extra Line Spacing");
    if (styleLanguage_ == SyntaxLanguage::AnsiArt) {
        for (const auto& style : SyntaxStyleDefinitions(SyntaxLanguage::AnsiArt))
            if (wxString::FromUTF8(style.key) == "Extra Line Spacing")
                lineSpacing = Fonts().TokenStyle(SyntaxLanguage::AnsiArt, style);
    }
    const double spacingSize = StyleInteger(lineSpacing, "size", 0);
    const int spacing = std::max(0, scale(std::abs(spacingSize)));
    Send(Message::SetExtraAscent, spacing - spacing / 2);
    Send(Message::SetExtraDescent, spacing / 2);
    for (auto id = std::to_underlying(Scintilla::MarkerOutline::FolderEnd);
         id <= std::to_underlying(Scintilla::MarkerOutline::FolderOpen); ++id)
        Send(Message::MarkerSetStrokeWidth, id,
             std::max(StrokeWidthHundredthsPerPixel, scale(StrokeWidthHundredthsPerPixel)));
    SetCurrentLineHighlightMode(lineHighlightMode_);
    ApplyCaretAppearance();
}

void EditorControl::Copy() {
    // Notepad4.cpp::IDM_EDIT_COPY at 89b8b36; see licenses/Notepad4.txt.
    if (Send(Message::GetSelectionEmpty) && lineSelectionMode_ != LineSelectionMode::None)
        CopyLine();
    else
        Send(Message::Copy);
}

bool EditorControl::CopyAdd() {
    // Edit.cpp::EditCopyAppend at 89b8b36. The missing-Unicode branch calls
    // the underlying Copy message, bypassing the application's line preference.
    if (!EditorClipboard::HasText()) {
        Send(Message::Copy);
        return true;
    }
    const bool empty = Send(Message::GetSelectionEmpty);
    if (empty && IsWholeLineSelection(*this)) return true;
    if (!empty && Send(Message::SelectionIsRectangle)) return false;
    core_->RunNativeOperation([&] {
        std::string added;
        if (empty) {
            added = core_->ClipboardRange(0, Send(Message::GetLength));
            if (const auto nul = added.find('\0'); nul != std::string::npos) added.resize(nul);
        } else {
            core::SelectionText selection;
            core_->ClipboardSelection(selection, true);
            added.assign(selection.AsView());
        }
        if (added.empty()) return;
        auto old = EditorClipboard::ReadPlainText(*GetParent());
        if (!old) return;
        old->append("\r\n\r\n");
        old->append(added);
        core::SelectionText text;
        text.Copy(*old, Scintilla::CpUtf8, false, false);
        EditorClipboard::Write(*GetParent(), text);
    });
    return true;
}

StartupClipboardResult EditorControl::ImportStartupClipboard() {
    return core_->ImportStartupClipboard();
}

StartupClipboardResult EditorControl::CapturePasteBoardClipboard() {
    return core_->ImportStartupClipboard(true);
}

void EditorControl::SwapClipboard(std::optional<unsigned> nativeCodePage) {
    if (InputMethodComposing()) return;
    // Notepad4.cpp::IDM_EDIT_SWAP at 89b8b36; see licenses/Notepad4.txt.
    core_->RunNativeOperation([&] {
        if (Send(Message::GetSelectionEmpty)) {
            if (core_->PasteWithEncoding(nativeCodePage, Send(Message::GetCurrentPos)))
                EditorClipboard::Clear(*GetParent());
            return;
        }
        const auto target = core_->CaptureEditTarget();
        auto text = EditorClipboard::ReadPlainText(*GetParent());
        if (!text || text->empty() || !core_->IsCurrent(target)) return;
        text = core::Document::TransformLineEnds(*text, static_cast<Scintilla::EndOfLine>(Send(Message::GetEOLMode)));
        const bool protectedDefault = nativeCodePage && Send(Message::GetReadOnly);
        size_t nativeLength = 0;
        if (nativeCodePage)
            text = NativeDefaultEncodingText(wxString::FromUTF8(*text), *nativeCodePage,
                                             protectedDefault ? &nativeLength : nullptr)
                       .ToStdString(wxConvUTF8);
        // Protected writes insert nothing: retain the original raw native-byte
        // displacement and SetSel's clamp. Writable replacements use UTF-8 bytes.
        const auto replacementLength = static_cast<intptr_t>(protectedDefault ? nativeLength : text->size());
        core_->SwapSelection(*text, replacementLength);
    });
}

void EditorControl::Cut() {
    // Original IDM_EDIT_CUT and EditJumpTo (1-based line/column).
    if (!Send(Message::GetSelectionEmpty) || lineSelectionMode_ == LineSelectionMode::None) {
        Send(Message::Cut);
        return;
    }
    // Whole-line cuts bypass WndProc's resource failure handling.
    const auto column = Send(Message::GetColumn, Send(Message::GetCurrentPos), -1);
    core_->RunNativeOperation([&] { core_->CutLines(UseLineClipboardTag(lineSelectionMode_), column); });
}

void EditorControl::Core::CutLines(bool lineCopy, std::optional<intptr_t> column) {
    if (window_.InputMethodComposing()) return;
    const auto mode = window_.GetLineSelectionMode();
    auto original = sel;
    auto initial = CommandUndoGroup::Capture(*this);
    // Match Editor::WndProc(LineCut), including its inclusive last line
    // and reversed endpoints. Clipboard callbacks must run outside our undo group.
    const auto first = pdoc->SciLineFromPosition(SelectionStart().Position());
    const auto last = pdoc->SciLineFromPosition(SelectionEnd().Position());
    const auto start = pdoc->LineStart(first);
    const auto end = pdoc->LineStart(last + 1);
    // The exclusive end already includes the last EOL. Leave line mode
    // without discarding the secondary ranges before Cut filters them.
    if (sel.selType == core::Selection::SelTypes::lines) {
        sel.selType = core::Selection::SelTypes::stream;
        sel.SetMoveExtends(false);
    }
    SetSelection(start, end);
    const auto status = PrepareCut(lineCopy, CutPurpose::ExpandedLines);
    if (status == CutStatus::Stale) return;

    const CommandUndoGroup group(*this, std::move(initial));
    // Restore only after publication has confirmed the target is still current.
    if (status == CutStatus::Ready && !RunSelectionEdit(std::move(original), [&] { ClearCutSelection(true); })) return;
    SetLastXChosen();
    if (!column) return;
    auto line = window_.Send(Message::LineFromPosition, window_.Send(Message::GetCurrentPos));
    if (mode == LineSelectionMode::OldVisualStudio && line > 0) --line;
    const Scintilla::CharacterRangeFull range{line, *column};
    const auto position =
        window_.Send(Message::FindColumnEx, static_cast<uintptr_t>(std::to_underlying(Scintilla::ColumnType::Default)),
                     reinterpret_cast<intptr_t>(&range));
    window_.JumpToPosition(position);
}

void EditorControl::CopyLine() {
    // Original IDM_EDIT_COPYLINE: the low mode bit controls line-copy metadata.
    Send(Message::LineCopy, UseLineClipboardTag(lineSelectionMode_));
}

void EditorControl::CutLine() {
    // Explicit Cut Line retains the core's position, unlike caret-only Cut.
    Send(Message::LineCut, UseLineClipboardTag(lineSelectionMode_));
}

void EditorControl::DeleteLine() {
    Send(Message::LineDelete);
}

void EditorControl::DeleteWord(bool left) {
    using enum Scintilla::Message;
    // Notepad4 CMD_CTRLBACK/CMD_CTRLDEL precede the core key map. Share these
    // host overrides with the menu, including selection collapse in read-only mode.
    // A secondary selection must also trigger collapse. Otherwise the main
    // caret's deletion command can erase text outside the selected range.
    if (const auto caret = Send(GetCurrentPos); caret != Send(GetAnchor) || !Send(GetSelectionEmpty)) {
        Send(SetSel, caret, caret);
    } else {
        if (Send(GetSelections) > 1 && core_->DeleteAtCarets(left ? DelWordLeft : DelWordRight, true)) return;
        const auto line = Send(LineFromPosition, caret);
        const auto start = Send(PositionFromLine, line);
        if (left) {
            auto message = DelWordLeft;
            if (caret == start)
                message = DeleteBack;
            else if (caret <= Send(GetLineIndentPosition, line))
                message = DelLineLeft;
            Send(message);
        } else
            Send(start == Send(GetLineEndPosition, line) ? LineDelete : DelWordRight);
    }
}

void EditorControl::JumpToPosition(intptr_t position) {
    // Original EditSelectEx: unfold and center the destination, then restore
    // the normal policies and the preferred column for subsequent navigation.
    using enum Scintilla::CaretPolicy;
    const auto even = static_cast<uintptr_t>(std::to_underlying(Even));
    const auto slop = static_cast<uintptr_t>(std::to_underlying(Slop));
    const auto strictPolicy = slop | static_cast<uintptr_t>(std::to_underlying(Strict)) | even;
    Send(Message::SetXCaretPolicy, strictPolicy, 50);
    Send(Message::SetYCaretPolicy, strictPolicy, 5);
    Send(Message::EnsureVisibleEnforcePolicy, Send(Message::LineFromPosition, position));
    Send(Message::GotoPos, position);
    Send(Message::SetXCaretPolicy, slop | even, 50);
    Send(Message::SetYCaretPolicy, even, 0);
    Send(Message::ChooseCaretX);
}

void EditorControl::JumpToInitialPosition(intptr_t position) {
    JumpToPosition(position);
    // Native startup configuration can still shrink the viewport before its
    // first paint. Keep the requested caret visible through those size events.
    initialPositionPending_ = true;
}

void EditorControl::SetAutoShrinkScrollWidth(bool enabled) {
    autoShrinkScrollWidth_ = enabled;
    core_->RequestScrollWidthUpdate();
    Refresh(false);
}

void EditorControl::ToggleWordWrap() {
    SetWordWrapMode(Send(Message::GetWrapMode) ? Scintilla::Wrap::None : wordWrapMode_);
}

void EditorControl::SetWordWrapMode(Scintilla::Wrap mode) {
    if (mode != Scintilla::Wrap::None) wordWrapMode_ = mode;
    Send(Message::SetWrapMode, static_cast<uintptr_t>(std::to_underlying(mode)));
    core_->UpdateWrapLayout();
}

void EditorControl::SetWordWrapIndent(WrapContinuationIndent indent) {
    wordWrapIndent_ = indent;
    ApplyWrapIndent();
    core_->UpdateWrapLayout();
}

void EditorControl::ApplyWrapIndent() {
    // Notepad4 89b8b36 Edit.cpp::EditSetWrapIndentMode/EditSetWrapStartIndent.
    // Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
    using enum WrapContinuationIndent;
    auto mode = Scintilla::WrapIndentMode::Fixed;
    switch (wordWrapIndent_) {
    case Same:
        mode = Scintilla::WrapIndentMode::Same;
        break;
    case Indent:
        mode = Scintilla::WrapIndentMode::Indent;
        break;
    case DeepIndent:
        mode = Scintilla::WrapIndentMode::DeepIndent;
        break;
    default: {
        int indent = 0;
        const auto indentWidth = Send(Message::GetIndent);
        const int width = static_cast<int>(indentWidth ? indentWidth : Send(Message::GetTabWidth));
        switch (wordWrapIndent_) {
        case OneCharacter:
            indent = 1;
            break;
        case TwoCharacters:
            indent = 2;
            break;
        case OneLevel:
            indent = width;
            break;
        case TwoLevels:
            indent = 2 * width;
            break;
        default:
            break;
        }
        Send(Message::SetWrapStartIndent, indent);
        break;
    }
    }
    Send(Message::SetWrapIndentMode, std::to_underlying(mode));
}

void EditorControl::SetIndentationWidths(int tabWidth, int indentWidth) {
    Send(Message::SetTabWidth, tabWidth);
    Send(Message::SetIndent, indentWidth);
    ApplyWrapIndent();
    core_->UpdateWrapLayout();
}

#ifdef __WXMSW__
void EditorControl::SetEditLayoutRTL(bool enabled) {
    editLayoutRTL_ = enabled;
    ApplyEditLayoutDirection();
}

void EditorControl::ApplyEditLayoutDirection() {
    const bool mirror = editLayoutRTL_ && core_->WndProc(Message::GetTechnology, 0, 0) ==
                                              std::to_underlying(Scintilla::Technology::Default);
    // wxMSW updates the existing HWND's WS_EX_LAYOUTRTL and refreshes it.
    // Keep the document, editor control and active input context alive.
    SetLayoutDirection(mirror ? wxLayout_RightToLeft : wxLayout_LeftToRight);
}
#endif

bool EditorControl::CanPasteText(bool clipboardHasText) const noexcept {
    return core_->CanPasteText(clipboardHasText);
}

void EditorControl::QueueStateChange(EditorStateChange change) {
    auto event = std::make_unique<wxCommandEvent>(wxEVT_EDITOR_STATE_CHANGED, GetId());
    event->SetEventObject(this);
    event->SetInt(std::to_underlying(change));
    wxQueueEvent(this, event.release());
}

intptr_t EditorControl::Send(Message message, uintptr_t wParam, intptr_t lParam) {
    // A notification or ordinary tip reuses the color preview's popup.
    // Only ShowColorCallTip can attach a new editable range to it.
    if (message == Message::CallTipShow || message == Message::ShowNotification || message == Message::CallTipCancel)
        colorCallTip_.reset();
    if (message == Message::SetBidirectional && wParam <= std::to_underlying(Scintilla::Bidirectional::R2L))
        bidirectional_ = static_cast<Scintilla::Bidirectional>(wParam);
    const bool switchDocument =
        message == Message::SetDocPointer && lParam != core_->WndProc(Message::GetDocPointer, 0, 0);
    const bool replaceText =
        (message == Message::ClearAll || (message == Message::SetText && lParam)) && !core_->pdoc->IsReadOnly();
    const auto revision = documentRevision_;
    if (switchDocument || replaceText) {
        core_->WndProc(Message::AutoCCancel, 0, 0);
        typing_.ResetCompletionState();
        // A detached document can be reattached later.
        if (switchDocument) occurrences_.Stop();
    }
    core_->SelectionRevision();
    const auto result = core_->WndProc(message, wParam, lParam);
    if (message == Message::SetTechnology) {
        core_->WndProc(Message::SetBidirectional, std::to_underlying(bidirectional_), 0);
#ifdef __WXMSW__
        ApplyEditLayoutDirection();
#endif
    }
    // A rejected deletion leaves the original text and its indicators intact.
    const bool replaced = replaceText && (documentRevision_ != revision || !core_->pdoc->LengthNoExcept());
    if (replaced) occurrences_.Stop();
    if (switchDocument || replaced) {
        // Ordinary typing keeps a color preview open, but its range and
        // popup belong to the old document after a full replacement.
        colorCallTip_.reset();
        if (core_->WndProc(Message::CallTipActive, 0, 0)) core_->WndProc(Message::CallTipCancel, 0, 0);
    }
    const auto removesBookmarks = [](int marker) {
        return marker < 0 || marker == static_cast<int>(EditorMarker::Bookmark);
    };
    if ((message == Message::MarkerDeleteAll && removesBookmarks(static_cast<int>(wParam))) ||
        (message == Message::MarkerDelete && removesBookmarks(static_cast<int>(lParam))) ||
        message == Message::MarkerDeleteHandle)
        occurrences_.BookmarksRemoved(message == Message::MarkerDeleteAll);
    if ((switchDocument || replaced) && documentRevision_ == revision) {
        // Switching buffers or replacing an empty document may emit no
        // insertion or deletion notification. Invalidate revision-based state.
        ++documentRevision_;
        QueueStateChange(EditorStateChange::Text);
    }
    if (message == Message::StyleClearAll || message == Message::StyleSetFont || message == Message::StyleSetSize ||
        message == Message::StyleSetSizeFractional || message == Message::StyleSetBold ||
        message == Message::StyleSetItalic || message == Message::StyleSetWeight || message == Message::SetZoom ||
        message == Message::SetTechnology || message == Message::SetFontQuality || message == Message::SetExtraAscent ||
        message == Message::SetExtraDescent) {
        lineNumberWidthDirty_ = true;
        bookmarkMarginWidthDirty_ = true;
        foldMarginWidthDirty_ = true;
    }
    UpdateLineNumberMargin();
    UpdateBookmarkMargin();
    if (message == Message::FoldAll) core_->RepairFoldSelection();
    if (message == Message::SetZoom || message == Message::ZoomIn || message == Message::ZoomOut) {
        ApplyStylePixelSettings();
        // Margin and font measurements can each reproject the selection.
        core_->RestoreNativeRectangleRanges(true);
    }
    core_->SelectionRevision();
    return result;
}

std::string EditorControl::RangeUtf8(intptr_t start, intptr_t end) {
    if (start < 0 || end <= start || end > Send(Message::GetLength)) return {};
    std::string text;
    core_->RunNativeOperation([&] { text = core_->ClipboardRange(start, end); });
    return text;
}

std::string EditorControl::SelectionUtf8(size_t maxBufferBytes) {
    if (maxBufferBytes != std::string::npos) {
        const auto length = SelectionByteCount();
        if (!length) return {};
        if (!nativeBufferCodePage_ || *nativeBufferCodePage_ == Scintilla::CpUtf8) {
            if (length > maxBufferBytes) return {};
        } else {
            // The UTF-8 core and supported native encodings use at most
            // four bytes per scalar. Only materialize native bytes near
            // the bound, keeping the returned Unicode text lossless.
            constexpr size_t maxWidth = 4;
            if ((length - 1) / maxWidth >= maxBufferBytes) return {};
            if (length > maxBufferBytes / maxWidth) {
                const auto native = core_->NativeSelectedBytes(false, nativeBufferCodePage_);
                if (native.empty() || native.size() > maxBufferBytes) return {};
            }
        }
    }
    std::string result;
    core_->RunNativeOperation([&] {
        core::SelectionText selection;
        core_->ClipboardSelection(selection);
        result.assign(selection.AsView());
    });
    return result;
}

void EditorControl::SetInitialNativeBytes(NativeByteSnapshot ranges) {
    core_->SetInitialNativeBytes(std::move(ranges));
}

NativeByteSnapshot EditorControl::RawNativeBytes() const {
    return core_->RawNativeBytes();
}

bool EditorControl::IsNativeTrailByte(intptr_t position) {
    return NativeCharacterBoundary(position, -1) != position;
}

bool EditorControl::IsNativePair(std::string_view bytes) const {
    return bytes.size() == 2 && nativeBufferCodePage_ && StartsWithDbcsPair(bytes, *nativeBufferCodePage_);
}

bool EditorControl::Core::IsNativeTrailByte(intptr_t position) {
    const auto raw = RawNativeBytes();
    const auto range = std::ranges::upper_bound(*raw, position, {}, &NativeByteRange::end);
    if (range == raw->end() || range->start >= position || pdoc->UCharAt(position - 1) < 0x80) return false;
    // Retained byte ranges without a known page can still contain a native pair.
    if (!window_.nativeBufferCodePage_) return true;
    const int page = static_cast<int>(*window_.nativeBufferCodePage_);
    if (!core::IsDBCSCodePage(page)) return false;

    // Adjacent bytes may each be both a lead and a trail. Find the first
    // possible pair, then alternate. Reuse that chain in either direction.
    const auto revision = window_.DocumentRevision();
    auto first = position;
    while (first > range->start) {
        if (pairChain_.revision == revision && pairChain_.page == page && pairChain_.rangeStart == range->start &&
            first >= pairChain_.first && first <= pairChain_.last) {
            pairChain_.last = std::max(pairChain_.last, position);
            return (position - pairChain_.first) % 2 != 0;
        }
        if (!core::DBCSIsLeadByte(page, pdoc->UCharAt(first - 1)) || !core::DBCSIsTrailByte(page, pdoc->UCharAt(first)))
            break;
        --first;
    }
    pairChain_ = {revision, page, range->start, first, position};
    return (position - first) % 2 != 0;
}

std::string EditorControl::SelectedBytes(std::optional<unsigned> nativeCodePage, SelectionFormat format) {
    return core_->SelectedBytes(nativeCodePage, format);
}

std::string EditorControl::NativeSelectedBytes(bool binary) {
    return core_->NativeSelectedBytes(binary, std::nullopt);
}

std::string EditorControl::NativeBytesAfter(intptr_t position, std::optional<unsigned> codePage) {
    return core_->NativeBytesAfter(position, codePage);
}

intptr_t EditorControl::ReplaceTargetWithNativeBytes(std::string_view text, NativeByteRanges ranges) {
    return core_->ReplaceTargetWithNativeBytes(text, std::move(ranges));
}

std::function<bool()> EditorControl::CaptureEditTargetCheck() const {
    return [this, target = core_->CaptureEditTarget()] { return core_->IsCurrent(target); };
}

uint64_t EditorControl::SelectionRevision() const {
    return core_->SelectionRevision();
}

uint64_t EditorControl::SelectionByteCount() const {
    return core_->SelectionByteCount();
}

intptr_t EditorControl::SelectionCharacterCount() {
    return core_->SelectionCharacterCount();
}

void EditorControl::SetLineNumbersVisible(bool visible) {
    lineNumbersVisible_ = visible;
    lineNumberWidthDirty_ = true;
    UpdateLineNumberMargin();
    Send(Message::ScrollCaret);
}

void EditorControl::SetBookmarkMarginVisible(bool visible) {
    bookmarkMarginVisible_ = visible;
    // Original Styles.cpp::Style_SetBookmark at 89b8b36.
    Send(Message::MarkerDefine, EditorMarker::Bookmark,
         static_cast<intptr_t>(std::to_underlying(visible ? Scintilla::MarkerSymbol::VerticalBookmark
                                                          : Scintilla::MarkerSymbol::Background)));
    const auto style = Fonts().GlobalStyle("Bookmark");
    const auto colour = StyleColour(style, visible ? "fore" : "back", visible ? 0x00408040 : 0x0000ff00);
    const auto alpha = visible ? 255 : std::clamp(StyleInteger(style, "alpha", 40), 0, 255);
    Send(Message::MarkerSetBackTranslucent, EditorMarker::Bookmark, colour | (static_cast<unsigned>(alpha) << 24U));
    if (visible) Send(Message::MarkerSetForeTranslucent, EditorMarker::Bookmark, 0xff000000U | colour);
    Send(Message::MarkerSetLayer, EditorMarker::Bookmark,
         static_cast<intptr_t>(std::to_underlying(Scintilla::Layer::OverText)));
    bookmarkMarginWidthDirty_ = true;
    UpdateBookmarkMargin();
}

void EditorControl::UpdateBookmarkMargin() {
    if (deferStyleMetrics_ || !bookmarkMarginWidthDirty_) return;
    bookmarkMarginWidthDirty_ = false;
    const auto width =
        (bookmarkMarginVisible_ || changeHistoryOptions_ != 0) ? core_->WndProc(Message::TextHeight, 0, 0) - 2 : 0;
    if (core_->WndProc(Message::GetMarginWidthN, EditorMargin::Bookmark, 0) != width) {
        core_->WndProc(Message::SetMarginWidthN, EditorMargin::Bookmark, width);
        core_->UpdateWrapLayout();
    }
}

void EditorControl::SetChangeHistoryOptions(int options) {
    changeHistoryOptions_ = options;
    Send(Message::SetChangeHistory, static_cast<uintptr_t>(options));
    bookmarkMarginWidthDirty_ = true;
    UpdateBookmarkMargin();
}

void EditorControl::ToggleChangeHistory() {
    using enum Scintilla::ChangeHistoryOption;
    // Notepad4.cpp::IDM_VIEW_CHANGE_HISTORY_MARKER. Never discard undo to enable it.
    if (changeHistoryOptions_ != 0 || !Send(Message::CanUndo))
        SetChangeHistoryOptions(changeHistoryOptions_ == 0 ? std::to_underlying(Enabled) | std::to_underlying(Markers)
                                                           : std::to_underlying(Disabled));
}

void EditorControl::SetCodeFoldingVisible(bool visible) {
    codeFoldingVisible_ = visible;
    foldMarginWidthDirty_ = true;
    UpdateFoldMargin();
    if (!visible) Send(Message::FoldAll, static_cast<uintptr_t>(std::to_underlying(Scintilla::FoldAction::Expand)));
    core_->UpdateWrapLayout();
}

void EditorControl::ToggleAllFolds() {
    using enum Scintilla::FoldAction;
    {
        const wxWindowUpdateLocker redraw(this);
        core_->WndProc(Message::FoldAll,
                       static_cast<uintptr_t>(std::to_underlying(Toggle) | std::to_underlying(ContractEveryLevel)), 0);
    }
    FinishBatchFold();
}

void EditorControl::FinishBatchFold() {
    using enum Scintilla::Message;
    using enum Scintilla::CaretPolicy;
    constexpr int horizontalCaretSlop = 50;
    constexpr int verticalCaretSlop = 5;
    constexpr auto strictPolicy = static_cast<uintptr_t>(std::to_underlying(Slop | Strict | Even));
    Send(SetXCaretPolicy, strictPolicy, horizontalCaretSlop);
    Send(SetYCaretPolicy, strictPolicy, verticalCaretSlop);
    Send(ScrollCaret);
    Send(SetXCaretPolicy, static_cast<uintptr_t>(std::to_underlying(Slop | Even)), horizontalCaretSlop);
    Send(SetYCaretPolicy, static_cast<uintptr_t>(std::to_underlying(Even)), 0);
    Refresh(false);
}

void EditorControl::UpdateFoldMargin() {
    if (deferStyleMetrics_ || !foldMarginWidthDirty_) return;
    foldMarginWidthDirty_ = false;
    // Styles.cpp::UpdateFoldMarginWidth adds signed padding to the measured label.
    intptr_t width = 0;
    if (codeFoldingVisible_) {
        width = core_->WndProc(Message::TextWidth,
                               static_cast<uintptr_t>(std::to_underlying(Scintilla::StylesCommon::LineNumber)),
                               reinterpret_cast<intptr_t>("+_"));
        const int size = StyleInteger(Fonts().GlobalStyle("Code Folding"), "size", 0);
        const int padding = ScaleStylePixel(size, GetDPI().y, core_->WndProc(Message::GetZoom, 0, 0));
        if (padding <= std::numeric_limits<int>::max() - width) width = std::max<intptr_t>(0, width + padding);
    }
    if (core_->WndProc(Message::GetMarginWidthN, EditorMargin::Folding, 0) != width) {
        core_->WndProc(Message::SetMarginWidthN, EditorMargin::Folding, width);
        core_->UpdateWrapLayout();
    }
}

void EditorControl::SetCurrentBlockHighlighted(bool enabled) {
    highlightCurrentBlock_ = enabled;
    Send(Message::MarkerEnableHighlight, enabled);
}

void EditorControl::UpdateLineNumberMargin() {
    if (deferStyleMetrics_) return;
    UpdateFoldMargin();
    if (!lineNumberWidthDirty_) return;
    lineNumberWidthDirty_ = false;
    intptr_t width = 0;
    if (lineNumbersVisible_) {
        const auto count = core_->WndProc(Message::GetLineCount, 0, 0);
        const std::string digits(std::to_string(count).size(), '9');
        // Like Notepad4's UpdateLineNumberWidth, measure the core's number style.
        // Use the required digit count and native DIP padding, without reading text.
        width = core_->WndProc(Message::TextWidth,
                               static_cast<uintptr_t>(std::to_underlying(Scintilla::StylesCommon::LineNumber)),
                               reinterpret_cast<intptr_t>(digits.c_str())) +
                FromDIP(8);
    }
    if (core_->WndProc(Message::GetMarginWidthN, EditorMargin::LineNumber, 0) != width) {
        core_->WndProc(Message::SetMarginWidthN, EditorMargin::LineNumber, width);
        // A changed text width invalidates wrapping. Reveal the caret against
        // the new display rows, rather than scrolling with the old layout.
        core_->UpdateWrapLayout();
    }
}

bool EditorControl::RangeContainsProtected(intptr_t start, intptr_t end) const {
    return core_->RangeContainsProtected(start, end);
}

void EditorControl::PrepareHexReplacement(NativeTextCopy& replacement) const {
    if (replacement.raw.empty()) return;
    const auto page = static_cast<int>(nativeBufferCodePage_.value_or(Scintilla::CpUtf8));
    NativeByteRanges escaped;
    escaped.swap(replacement.raw);
    if (page == Scintilla::CpUtf8) return;

    // Keep escaped ASCII syntax such as $0 available to the formatter,
    // except when it belongs to a double-byte character (e.g. GBK 81 5C).
    const std::string_view bytes(replacement.bytes);
    for (const auto& span : escaped) {
        // An ASCII trail may be typed directly. Never consume the first
        // byte of a neighbouring Unicode scalar as a trail.
        auto end = static_cast<size_t>(span.end);
        if (end < bytes.size() && static_cast<unsigned char>(bytes[end]) <= 0x7f) ++end;
        AppendNativeCharacters(replacement.raw, bytes.substr(span.start, end - span.start), span.start, page);
    }
}

std::optional<NativeTextCopy> EditorControl::ExpandRegexReplacement(const NativeTextCopy& replacement) {
    const auto raw = RawNativeBytes();
    NativeTextCopy result;
    std::vector<core::RegexCapture> captures;
    size_t offset = 0;
    const auto expandUntil = [&](size_t end) {
        if (offset == end) return true;
        auto length = static_cast<Sci::Position>(end - offset);
        captures.clear();
        const auto* expanded = core_->pdoc->SubstituteByPosition(replacement.bytes.c_str() + offset, &length,
                                                                 raw->empty() ? nullptr : &captures);
        if (!expanded) return false;
        for (const auto& capture : captures)
            NativeByteRuns::CopyRanges(result.raw, *raw, capture.start, capture.start + capture.length,
                                       static_cast<intptr_t>(result.bytes.size() + capture.offset));
        result.bytes.append(expanded, static_cast<size_t>(length));
        return true;
    };
    // Native characters, including any backslash trail byte, are literal.
    // Expand the intervening templates with the same current match.
    for (const auto& span : replacement.raw) {
        if (!expandUntil(span.start)) return std::nullopt;
        NativeByteRuns::CopyRanges(result.raw, replacement.raw, span.start, span.end,
                                   static_cast<intptr_t>(result.bytes.size()));
        result.bytes.append(replacement.bytes, span.start, span.end - span.start);
        offset = span.end;
    }
    if (!expandUntil(replacement.bytes.size())) return std::nullopt;
    return result;
}

#ifdef __WXGTK__
void EditorControl::GTKHandleRealized() {
    // wxGTK's default commit handler splits every result into wxEVT_CHAR
    // events. Supply the context before realization so wx keeps ownership,
    // focus and cursor positioning, while the editor receives whole phrases.
    if (!m_imContext) {
        m_imContext = gtk_im_multicontext_new();
        gtk_im_context_set_use_preedit(m_imContext, false);
        commitHandler_ =
            g_signal_connect(m_imContext, "commit", G_CALLBACK(+[](GtkIMContext*, const char* text, gpointer value) {
                                 auto* editor = static_cast<EditorControl*>(value);
                                 editor->RunNativeEvent([&] {
                                     if (!text || !*text || !g_utf8_validate(text, -1, nullptr)) return;
                                     // GTK also commits ordinary keystrokes through the context.
                                     if (!editor->InputMethodComposing() && !*g_utf8_next_char(text))
                                         editor->GTKDoInsertTextFromIM(text);
                                     else
                                         editor->core_->CommitImeText(text);
                                 });
                             }),
                             this);
    }
    wxControl::GTKHandleRealized();
    if (m_imContext && !preeditStartHandler_) {
        preeditStartHandler_ =
            g_signal_connect(m_imContext, "preedit-start", G_CALLBACK(+[](GtkIMContext*, gpointer value) {
                                 auto* editor = static_cast<EditorControl*>(value);
                                 editor->inputMethodComposing_ = true;
                                 editor->Send(Message::AutoCCancel);
                             }),
                             this);
        preeditEndHandler_ =
            g_signal_connect(m_imContext, "preedit-end", G_CALLBACK(+[](GtkIMContext*, gpointer value) {
                                 static_cast<EditorControl*>(value)->inputMethodComposing_ = false;
                             }),
                             this);
    }
}
#endif

bool EditorControl::InputMethodComposing() const noexcept {
#ifdef __WXMSW__
    return core_->InputMethodComposing();
#elif defined(__WXGTK__)
    return inputMethodComposing_;
#else
    return false;
#endif
}

void EditorControl::OnKeyDown(wxKeyEvent& event) {
    if (InputMethodComposing()) {
        // wxGTK offers the key to the input method after KEY_DOWN. Running
        // editor commands here would edit the document underneath the candidates.
        event.Skip();
        return;
    }
    WXNOTE_TRACE("editor.key-down", "\ttarget=%p\tfocus=%p\tkey=%d\tmodifiers=%d\tlength=%lld\tanchor=%lld\tcaret=%lld",
                 static_cast<void*>(this), static_cast<void*>(wxWindow::FindFocus()), event.GetKeyCode(),
                 event.GetModifiers(), static_cast<long long>(Send(Message::GetLength)),
                 static_cast<long long>(Send(Message::GetAnchor)),
                 static_cast<long long>(Send(Message::GetCurrentPos)));
    if (core_->Navigation(event)) return;
    if (HandleControlDelete(*this, event)) return;
    if (event.GetKeyCode() == WXK_TAB && event.ShiftDown() && !event.ControlDown() && !event.AltDown() &&
        !event.MetaDown()) {
        IndentLines(false);
        return;
    }
    if (!core_->EditingKey(event)) event.Skip();
}

void EditorControl::OnPaint(wxPaintEvent&) {
    wxPaintDC dc(this);
    core_->Draw(dc);
    initialPositionPending_ = false;
}

void EditorControl::OnSize(wxSizeEvent& event) {
    core_->Resize();
    if (initialPositionPending_) core_->WndProc(Message::ScrollCaret, 0, 0);
    Refresh(false);
    event.Skip();
}

#ifdef __WXMSW__
void EditorControl::OnHostMove(wxMoveEvent& event) {
    RunNativeEvent([&] { core_->RenderingSettingsChanged(false); });
    event.Skip();
}

WXLRESULT EditorControl::MSWWindowProc(WXUINT message, WXWPARAM wParam, WXLPARAM lParam) {
#ifdef WXNOTEPAD_DIAGNOSTICS
    if (message == WM_DESTROYCLIPBOARD) WXNOTE_TRACE("clipboard.cleared", "\ttarget=%p", static_cast<void*>(this));
    if (message == WM_RENDERFORMAT || message == WM_RENDERALLFORMATS)
        WXNOTE_TRACE("clipboard.transfer", "\ttarget=%p\tformat=%llu", static_cast<void*>(this),
                     static_cast<unsigned long long>(wParam));
#endif
    if (core_) {
        std::optional<intptr_t> result;
        if (!RunNativeEvent([&] {
                if (message == WM_SETTINGCHANGE) core_->RenderingSettingsChanged(true);
                result = core_->ImeMessage(message, wParam, lParam);
            }))
            return 0;
        if (result) {
            if (message == WM_IME_STARTCOMPOSITION) {
                // Inline composition suppresses DefWindowProc, but wx still
                // needs its native IME-entry bookkeeping to balance END below.
                WXLRESULT nativeResult = 0;
                wxControl::MSWHandleMessage(&nativeResult, message, wParam, lParam);
            }
            return *result;
        }
    }
    return wxControl::MSWWindowProc(message, wParam, lParam);
}
#endif
