// Inline composition adapted from Notepad4 89b8b36 ScintillaWin.cxx.
// Copyright 1998-2003 by Neil Hodgson. See licenses/Scintilla.txt
// and licenses/Notepad4.txt for redistribution terms.
#include "editor/editor_core.h"
#include "editor/display_units.h"
#include "editor/target_edit.h"
#include "directwrite_surface.h"
#include <wx/scopeguard.h>
#include <imm.h>
#include <cwchar>

namespace core = Scintilla::Internal;

namespace {
// Adapted from the pinned ScintillaWin IMContext and inline composition path.
class InputContext {
public:
    explicit InputContext(HWND window) : window_(window), context_(ImmGetContext(window)) {}
    ~InputContext() {
        if (context_) ImmReleaseContext(window_, context_);
    }
    InputContext(const InputContext&) = delete;
    InputContext& operator=(const InputContext&) = delete;
    explicit operator bool() const noexcept { return context_ != nullptr; }
    HIMC Get() const noexcept { return context_; }
    std::wstring Text(DWORD field) const {
        const LONG bytes = ImmGetCompositionStringW(context_, field, nullptr, 0);
        if (bytes <= 0 || bytes % sizeof(wchar_t)) return {};
        std::wstring text(static_cast<size_t>(bytes) / sizeof(wchar_t), L'\0');
        const LONG copied =
            ImmGetCompositionStringW(context_, field, text.data(), static_cast<DWORD>(text.size() * sizeof(wchar_t)));
        if (copied <= 0 || copied % sizeof(wchar_t)) return {};
        text.resize(static_cast<size_t>(copied) / sizeof(wchar_t));
        return text;
    }
    std::vector<BYTE> Attributes(size_t units) const {
        const LONG bytes = ImmGetCompositionStringW(context_, GCS_COMPATTR, nullptr, 0);
        std::vector<BYTE> attributes(static_cast<size_t>(std::max<LONG>(0, bytes)));
        if (bytes > 0) ImmGetCompositionStringW(context_, GCS_COMPATTR, attributes.data(), static_cast<DWORD>(bytes));
        attributes.resize(units, ATTR_INPUT);
        return attributes;
    }
    void Candidate(core::Point point, int height, int width, int caretHeight) const noexcept {
        const int x = static_cast<int>(point.x);
        int y = static_cast<int>(point.y);
        const auto language = PRIMARYLANGID(LOWORD(reinterpret_cast<uintptr_t>(GetKeyboardLayout(0))));
        if (language == LANG_CHINESE) {
            CANDIDATEFORM position{0, CFS_CANDIDATEPOS, {x, y}, {0, 0, 0, 0}};
            ImmSetCandidateWindow(context_, &position);
        }
        if (language == LANG_CHINESE || language == LANG_JAPANESE) SetCaretPos(x, y);
        if (language == LANG_KOREAN) ++y;
        CANDIDATEFORM exclude{0, CFS_EXCLUDE, {x, y + std::max(4, height / 4)}, {x, y, x + width, y + caretHeight}};
        ImmSetCandidateWindow(context_, &exclude);
    }

private:
    HWND window_;
    HIMC context_;
};

unsigned MapIndicators(std::vector<BYTE>& attributes) {
    unsigned mask = 0;
    constexpr int indicators[] = {core::IndicatorInput, core::IndicatorTarget, core::IndicatorConverted,
                                  core::IndicatorTarget};
    for (BYTE& attribute : attributes) {
        attribute =
            static_cast<BYTE>(attribute <= ATTR_TARGET_NOTCONVERTED ? indicators[attribute] : core::IndicatorUnknown);
        mask |= 1U << static_cast<unsigned>(attribute - core::IndicatorInput);
    }
    return mask;
}

std::string EncodeImeWord(std::wstring_view text) {
    if (text.empty() || !std::in_range<int>(text.size())) return {};
    const auto convert = [&](char* output, int capacity) {
        return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), output,
                                   capacity, nullptr, nullptr);
    };
    const int length = convert(nullptr, 0);
    if (!length) return {};
    std::string utf8(length, '\0');
    if (convert(utf8.data(), length) != length) return {};
    return utf8;
}
} // namespace

bool EditorControl::Core::UsesInlineIme() const noexcept {
    const auto language = PRIMARYLANGID(LOWORD(reinterpret_cast<uintptr_t>(GetKeyboardLayout(0))));
    return imeInteraction == Scintilla::IMEInteraction::Inline || language == LANG_KOREAN;
}

std::optional<intptr_t> EditorControl::Core::ImeMessage(unsigned message, uintptr_t wParam, intptr_t& lParam) {
    const auto flags = static_cast<uintptr_t>(lParam);
    switch (message) {
    case WM_IME_STARTCOMPOSITION:
        if (ac.Active()) AutoCompleteCancel();
        UpdateSystemCaret();
        imeComposing_ = true;
        if (UsesInlineIme()) return 0;
        DropCaret();
        break;
    case WM_IME_ENDCOMPOSITION:
        imeComposing_ = false;
        view.imeCaretBlockOverride = false;
        UndoImePreedit();
        ShowCaretAtCurrentPosition();
        UpdateSystemCaret();
        break;
    case WM_IME_COMPOSITION:
        if (UsesInlineIme()) return InlineComposition(flags);
        if (flags & GCS_RESULTSTR) {
            if (const InputContext context(static_cast<HWND>(window_.GetHandle())); context)
                InsertImeText(context.Text(GCS_RESULTSTR), Scintilla::CharacterSource::ImeResult);
            UpdateSystemCaret();
            return 0;
        }
        UpdateSystemCaret();
        break;
    case WM_IME_SETCONTEXT:
        if (wParam && UsesInlineIme())
            lParam = static_cast<intptr_t>(flags & ~static_cast<uintptr_t>(ISC_SHOWUICOMPOSITIONWINDOW));
        UpdateSystemCaret();
        break;
    case WM_INPUTLANGCHANGE:
        UpdateSystemCaret();
        break;
    case WM_LBUTTONDOWN:
    case WM_KILLFOCUS:
        // Original MouseMessage/FocusMessage complete preedit before the
        // click changes the selection or the editor loses native focus.
        if (const InputContext context(static_cast<HWND>(window_.GetHandle())); context)
            ImmNotifyIME(context.Get(), NI_COMPOSITIONSTR, CPS_COMPLETE, 0);
        break;
    default:
        break;
    }
    return std::nullopt;
}

void EditorControl::Core::UndoImePreedit() {
    if (!preedit_) return;
    pdoc->TentativeUndo();
    if (pdoc->TentativeActive()) return;
    auto preview = std::move(preedit_);
    pdoc->SwapUndoHistory(preview->history);
    nativeBytes_ = std::move(preview->nativeBytes);
    sel = std::move(preview->selection);
    pdoc->Markers()->RestoreRange(preview->markers, pdoc->LinesTotal());
    if (preview->changeHistory) WndProc(Scintilla::Message::SetChangeHistory, *preview->changeHistory, 0);
    InvalidateWholeSelection();
    ContainerNeedsUpdate(Scintilla::Update::Selection);
}

bool EditorControl::Core::ImeEditProtected(std::wstring_view text) const {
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
            size_t index = range.Empty() ? 0 : core::UTF16CharLength(text.front());
            while (index < text.size() && end < lineEnd) {
                end = CharacterBoundary(end + 1, 1);
                index += core::UTF16CharLength(text[index]);
            }
        }
        if (IsProtectedEdit(window_, start, end)) return true;
    }
    return false;
}

bool EditorControl::Core::InsertImeText(std::wstring_view text, Scintilla::CharacterSource source,
                                        std::span<const unsigned char> indicators) {
    const bool tentative = source == Scintilla::CharacterSource::TentativeInput;
    if (preedit_ || pdoc->IsReadOnly() || (tentative && !pdoc->IsCollectingUndo())) return false;
    // Validate the entire input before replacing a selection. Converting
    // one surrogate at a time can consume an unrelated following character.
    const auto encoded = EncodeImeWord(text);
    if (encoded.empty() || ImeEditProtected(text)) return false;
    // A result can arrive without STARTCOMPOSITION. Never accept a popup
    // through a character supplied by the input method.
    if (ac.Active()) AutoCompleteCancel();
    wxON_BLOCK_EXIT_SET(insertingImePhrase_, insertingImePhrase_);
    insertingImePhrase_ = !tentative && text.size() > core::UTF16CharLength(text.front());
    wxON_BLOCK_EXIT_SET(undoSelectionHistoryOption, undoSelectionHistoryOption);
    if (tentative) {
        // Appending even one tentative action discards the redo branch.
        // Keep the action indices, native bytes and selection history of
        // committed edits together while the preview has its own history.
        auto preview = std::make_unique<ImePreedit>(sel);
        // Removing a line merges its markers into the preceding row.
        // Emptying the entire buffer resets even a single row's markers.
        if (pdoc->Markers()->IsActive()) {
            for (size_t i = 0; i < sel.Count(); ++i) {
                if (!additionalSelectionTyping && i != sel.Main()) continue;
                const auto& range = sel.Range(i);
                const auto first = pdoc->SciLineFromPosition(range.Start().Position());
                const auto last = pdoc->SciLineFromPosition(range.End().Position());
                if (first != last || pdoc->LinesTotal() == 1) pdoc->Markers()->SaveRange(preview->markers, first, last);
            }
        }
        if (!pdoc->IsSavePoint()) preview->history->SetSavePoint(-1);
        preview->nativeBytes.Reset(nativeBytes_.Snapshot());
        std::swap(nativeBytes_, preview->nativeBytes);
        pdoc->SwapUndoHistory(preview->history);
        preedit_ = std::move(preview);
        undoSelectionHistoryOption = Scintilla::UndoSelectionHistoryOption::Disabled;
        pdoc->TentativeStart();
    }
    const core::UndoGroup group(pdoc, !tentative);
    size_t index = 0;
    for (std::string_view remaining = encoded; !remaining.empty();) {
        const int bytes = core::UTF8BytesOfLead(static_cast<unsigned char>(remaining.front()));
        const auto revision = window_.DocumentRevision();
        Character(remaining.substr(0, bytes), source);
        if (window_.DocumentRevision() == revision) {
            if (tentative) UndoImePreedit();
            return false;
        }
        if (!indicators.empty()) DrawImeIndicator(indicators[index], bytes);
        remaining.remove_prefix(bytes);
        index += core::UTF16LengthFromUTF8ByteCount(bytes);
    }
    return true;
}

bool EditorControl::Core::PositionImeCarets(std::wstring_view text, intptr_t cursor) {
    // An IMM error or a stale cursor must not position a caret outside
    // its preview. A UTF-16 midpoint is valid for queries, not for typing.
    const auto length = std::ssize(text);
    const auto offset = std::clamp<intptr_t>(cursor, 0, length) - length;
    if (!offset) return false;
    const auto position = CurrentPosition();
    const auto target = pdoc->GetRelativePositionUTF16(position, offset);
    if (target == Sci::invalidPosition) return false;
    MoveImeCarets(pdoc->MovePositionOutsideChar(target, -1, false) - position);
    return true;
}

intptr_t EditorControl::Core::InlineComposition(uintptr_t flags) {
    const InputContext context(static_cast<HWND>(window_.GetHandle()));
    if (!context) return 0;
    if (pdoc->IsReadOnly()) {
        ImmNotifyIME(context.Get(), NI_COMPOSITIONSTR, CPS_CANCEL, 0);
        return 0;
    }
    const core::DelaySavePoint delay(pdoc);
    UndoImePreedit();
    view.imeCaretBlockOverride = false;
    if (flags & GCS_RESULTSTR) {
        const auto result = context.Text(GCS_RESULTSTR);
        if (!result.empty() && !InsertImeText(result, Scintilla::CharacterSource::ImeResult)) {
            ImmNotifyIME(context.Get(), NI_COMPOSITIONSTR, CPS_CANCEL, 0);
            return 0;
        }
    }
    if (flags & GCS_COMPSTR) {
        const auto text = context.Text(GCS_COMPSTR);
        if (text.empty()) {
            ShowCaretAtCurrentPosition();
            return 0;
        }
        context.Candidate(LocationFromPosition(sel.RangeMain().Start()), vs.lineHeight, systemCaretWidth_,
                          systemCaretHeight_);
        auto attributes = context.Attributes(text.size());
        const auto mask = MapIndicators(attributes);
        if (!InsertImeText(text, Scintilla::CharacterSource::TentativeInput, attributes)) {
            // With history disabled there is no way to roll back a preview.
            // Keep the input session alive for the confirmed result.
            if (pdoc->IsCollectingUndo()) ImmNotifyIME(context.Get(), NI_COMPOSITIONSTR, CPS_CANCEL, 0);
            ShowCaretAtCurrentPosition();
            return 0;
        }
        constexpr unsigned targetMask = 1U << (core::IndicatorTarget - core::IndicatorInput);
        if (mask != targetMask) {
            LONG cursor = 0;
            if (!(flags & CS_NOMOVECARET) && (flags & GCS_CURSORPOS))
                cursor = ImmGetCompositionStringW(context.Get(), GCS_CURSORPOS, nullptr, 0);
            if (PositionImeCarets(text, cursor) && (mask & targetMask))
                context.Candidate(PointMainCaret(), vs.lineHeight, systemCaretWidth_, systemCaretHeight_);
        }
        view.imeCaretBlockOverride =
            PRIMARYLANGID(LOWORD(reinterpret_cast<uintptr_t>(GetKeyboardLayout(0)))) == LANG_KOREAN;
    }
    EnsureCaretVisible();
    ShowCaretAtCurrentPosition();
    return 0;
}

void EditorControl::Core::UpdateSystemCaret() {
    if (!hasFocus) {
        DestroySystemCaret();
        return;
    }
    const auto point = PointMainCaret();
    const int height = std::max(1, vs.lineHeight);
    const auto window = static_cast<HWND>(window_.GetHandle());
    const int width = std::max(1, vs.caret.width);
    if (!systemCaretBitmap_ || width != systemCaretWidth_ || height != systemCaretHeight_) {
        DestroySystemCaret();
        const std::vector<BYTE> bits(static_cast<size_t>((width + 15) / 16) * 2 * height);
        systemCaretBitmap_ = CreateBitmap(width, height, 1, 1, bits.data());
        if (systemCaretBitmap_ && ::CreateCaret(window, static_cast<HBITMAP>(systemCaretBitmap_), width, height)) {
            systemCaretWidth_ = width;
            systemCaretHeight_ = height;
            ::ShowCaret(window);
        }
    }
    ::SetCaretPos(static_cast<int>(point.x), static_cast<int>(point.y));
    if (imeComposing_ && UsesInlineIme()) return;
    const InputContext context(window);
    if (!context) return;
    COMPOSITIONFORM composition{};
    composition.dwStyle = CFS_POINT;
    composition.ptCurrentPos = {static_cast<LONG>(point.x), static_cast<LONG>(point.y)};
    ::GetClientRect(window, &composition.rcArea);
    ImmSetCompositionWindow(context.Get(), &composition);
    CANDIDATEFORM candidate{};
    candidate.dwStyle = CFS_EXCLUDE;
    candidate.ptCurrentPos = {static_cast<LONG>(point.x), static_cast<LONG>(point.y) + height};
    candidate.rcArea = {static_cast<LONG>(point.x), static_cast<LONG>(point.y), static_cast<LONG>(point.x) + 1,
                        static_cast<LONG>(point.y) + height};
    ImmSetCandidateWindow(context.Get(), &candidate);
    LOGFONTW font{};
    // Use the original ScintillaWin character-height calculation, not line leading.
    const auto& style = vs.styles[pdoc->StyleIndexAt(sel.MainCaret())];
    const int sizeZoomed = core::GetFontSizeZoomed(style.size, vs.zoomLevel);
    font.lfHeight =
        -MulDiv(sizeZoomed, window_.GetDPI().y, DisplayUnits::PointsPerInch * Scintilla::FontSizeMultiplier);
    font.lfWeight = static_cast<LONG>(style.weight);
    font.lfItalic = style.italic;
    font.lfCharSet = DEFAULT_CHARSET;
    font.lfQuality = core::WindowsFontQuality(vs.extraFontFlag);
    const auto name =
        wxString::FromUTF8(style.fontName ? style.fontName : core::Platform::DefaultFont()).ToStdWstring();
    std::wcsncpy(font.lfFaceName, name.c_str(), LF_FACESIZE - 1);
    ImmSetCompositionFontW(context.Get(), &font);
}

void EditorControl::Core::DestroySystemCaret() {
    if (!systemCaretBitmap_) return;
    ::DestroyCaret();
    DeleteObject(static_cast<HBITMAP>(systemCaretBitmap_));
    systemCaretBitmap_ = nullptr;
}
