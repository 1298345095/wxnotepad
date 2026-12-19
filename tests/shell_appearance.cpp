#include "diagnostics/print.h"
#include "native_key_helpers.h"
#include <print>
#include "native_paint_helpers.h"
#include "toolbar_art_reference.h"
#include "settings/settings_store.h"
#include "file_helpers.h"
#include "editor/occurrence_marking.h"
#include "editor/editor_ids.h"
#include "syntax/syntax_scheme.h"
#include <wx/toolbar.h>
#include <wx/statusbr.h>
#include <algorithm>
#include <memory>
#include <utility>
#include <vector>
#include <wx/log.h>
#include <wx/dialog.h>
#include <wx/modalhook.h>
#include <wx/menu.h>
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/settings.h>
#ifdef __WXMSW__
#include <commctrl.h>
#endif

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void CheckApplicationIcons(const EditorFrame* frame) {
    const auto& icons = frame->GetIcons();
    for (const int size : {16, 20, 24, 32, 40, 48, 64, 256}) {
        const auto icon = icons.GetIconOfExactSize(size);
        Require(icon.IsOk() && icon.GetSize() == wxSize(size, size),
                "application icon retains every original size without fallback scaling");
    }
}
void OriginalToolbarAlpha(const wxToolBar* toolbar) {
    using namespace ToolbarArtReference;
    const auto icon = toolbar->FindById(wxID_NEW)
                          ->GetNormalBitmapBundle()
                          .GetBitmap(wxSize(IconSizePixels, IconSizePixels))
                          .ConvertToImage();
    Require(icon.HasAlpha() && icon.GetSize() == wxSize(IconSizePixels, IconSizePixels),
            "original 150-percent toolbar artwork retains its alpha channel and physical size");
    Require(std::equal(NewIconAlpha.begin(), NewIconAlpha.end(), icon.GetAlpha()),
            "toolbar preserves every original anti-aliased edge alpha value instead of a binary mask");
}
#if defined(__WXGTK__) || defined(__WXMSW__)
void AwaitPaste(wxToolBar* toolbar, bool enabled) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    do {
        toolbar->UpdateWindowUI();
        wxYield();
        if (toolbar->GetToolEnabled(wxID_PASTE) == enabled) return;
        wxMilliSleep(10);
    } while (std::chrono::steady_clock::now() < deadline);
    Require(false, "native toolbar Paste follows asynchronous clipboard offers and document protection");
}

void ClipboardOffer(std::unique_ptr<wxDataObject> data) {
    wxClipboardLocker lock;
    if (!lock) throw std::runtime_error("private clipboard opens for a native toolbar offer");
    wxTheClipboard->Clear();
    if (!data) return;
#ifdef __WXGTK__
    // GTK retains the object before publishing the native offer, including a
    // publication failure. Keep local ownership until the lock is acquired.
    Require(wxTheClipboard->SetData(data.release()), "private clipboard accepts the offered native data");
#else
    // MSW transfers ownership only after OleSetClipboard succeeds.
    Require(wxTheClipboard->SetData(data.get()), "private clipboard accepts the offered native data");
    data.release();
#endif
}
#endif
void NativeSelectionColours(EditorControl* editor) {
    const auto foreground = wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHTTEXT);
    const auto background = wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHT);
    for (const auto& [element, expected] : {std::pair{Scintilla::Element::SelectionText, foreground},
                                            std::pair{Scintilla::Element::SelectionBack, background}}) {
        const auto colour =
            static_cast<uint32_t>(editor->Send(Scintilla::Message::GetElementColour, static_cast<uintptr_t>(element)));
        const uint32_t native = 0xFF000000U | expected.Red() | (expected.Green() << 8U) | (expected.Blue() << 16U);
        std::println("Selection element {:d}: expected={:08x} actual={:08x}", std::to_underlying(element), native,
                     colour);
        Require(colour == native, "default selected text uses the native highlight foreground/background pair");
    }
}
void OriginalProfileSelectionColours(EditorControl* editor) {
    using enum Scintilla::Message;
    for (const auto element : {Scintilla::Element::SelectionText, Scintilla::Element::SelectionAdditionalText,
                               Scintilla::Element::SelectionSecondaryText, Scintilla::Element::SelectionInactiveText}) {
        Require(!editor->Send(GetElementIsSet, std::to_underlying(element)) &&
                    editor->Send(GetElementColour, std::to_underlying(element)) == 0,
                "original profile leaves all four selected-text foreground overrides unset");
    }
    const auto background = wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHT);
    const uint32_t native = background.Red() | (background.Green() << 8U) | (background.Blue() << 16U);
    constexpr unsigned OriginalSelectionAlpha = 95;
    constexpr unsigned OriginalAdditionalSelectionAlpha = 50;
    Require(
        static_cast<uint32_t>(editor->Send(GetElementColour, std::to_underlying(Scintilla::Element::SelectionBack))) ==
            (native | (OriginalSelectionAlpha << 24U)),
        "original profile applies native highlight with alpha95 to the primary selection");
    for (const auto element : {Scintilla::Element::SelectionAdditionalBack, Scintilla::Element::SelectionSecondaryBack,
                               Scintilla::Element::SelectionInactiveBack})
        Require(static_cast<uint32_t>(editor->Send(GetElementColour, std::to_underlying(element))) ==
                    (native | (OriginalAdditionalSelectionAlpha << 24U)),
                "original profile applies native highlight with alpha50 to additional selections");
    Require(editor->Send(GetSelectionLayer) == std::to_underlying(Scintilla::Layer::OverText) &&
                editor->Send(GetSelEOLFilled),
            "original selection remains over text and fills the selected EOL");
}
std::vector<wxColour> FoldMarginPixels(EditorControl* editor) {
    using enum Scintilla::Message;
    int left = 0;
    for (int margin = 0; margin < EditorMargin::Folding; ++margin)
        left += static_cast<int>(editor->Send(GetMarginWidthN, margin));
    const auto width = editor->Send(GetMarginWidthN, EditorMargin::Folding);
    Require(width >= 2, "default folding margin is visible");
    return NativePaint::Read(editor, wxRect(left + static_cast<int>(width) / 2, editor->GetClientSize().y / 2, 2, 2));
}
void NativeFoldMargin(EditorControl* editor) {
    // wxSTC's native chrome pattern is used without fold-color overrides.
    const auto chrome = wxSystemSettings::GetColour(wxSYS_COLOUR_3DFACE);
    const auto highlight = wxSystemSettings::GetColour(wxSYS_COLOUR_3DHIGHLIGHT);
    const auto fill = highlight == *wxWHITE ? chrome : highlight;
    const auto pixels = FoldMarginPixels(editor);
    Require(std::ranges::count(pixels, fill) >= 2 && std::ranges::count(pixels, highlight) >= 2,
            "painted folding margin follows the native wxSTC chrome colors");
}
void CheckDisabledArtwork(const wxToolBarToolBase* tool, int command, int size, const wxColour& background) {
    const auto normal = tool->GetNormalBitmapBundle().GetBitmap(wxSize(size, size)).ConvertToImage();
    const auto luminance = normal.ConvertToGreyscale();
    const auto disabled = tool->GetDisabledBitmapBundle().GetBitmap(wxSize(size, size)).ConvertToImage();
    int visiblePixels = 0;
    unsigned darkest = 255;
    unsigned lightest = 0;
    wxPoint darkPoint;
    wxPoint lightPoint;
    for (int y = 0; y < disabled.GetHeight(); ++y) {
        for (int x = 0; x < disabled.GetWidth(); ++x) {
            Require(normal.GetAlpha(x, y) == disabled.GetAlpha(x, y),
                    "disabled Dark artwork preserves the supplied shape and edge transparency");
            if (disabled.GetAlpha(x, y) != wxALPHA_OPAQUE) continue;
            ++visiblePixels;
            const unsigned shade = luminance.GetRed(x, y);
            if (shade < darkest) {
                darkest = shade;
                darkPoint = wxPoint(x, y);
            }
            if (shade > lightest) {
                lightest = shade;
                lightPoint = wxPoint(x, y);
            }
        }
    }
    Require(visiblePixels > 0, "disabled Dark artwork contains visible native foreground strokes");
    const auto pixel = [&disabled](wxPoint point) {
        return wxColour(disabled.GetRed(point.x, point.y), disabled.GetGreen(point.x, point.y),
                        disabled.GetBlue(point.x, point.y));
    };
    if (command == wxID_SAVE || command == wxID_PASTE) {
        Require(darkest < lightest, "supplied Save/Paste artwork has opaque interior luminance detail");
        Require(pixel(darkPoint).GetLuminance() > pixel(lightPoint).GetLuminance(),
                "disabled Dark Save/Paste preserve opaque interior detail instead of a solid silhouette");
    }
    Require(pixel(darkPoint).GetLuminance() > background.GetLuminance(),
            "disabled Dark artwork retains visible foreground contrast against native chrome");
}

void DisabledArtworkColours(const wxToolBar* toolbar) {
    if (!wxSystemSettings::GetAppearance().IsDark()) return;
    const auto foreground = wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT);
    const auto background = wxSystemSettings::GetColour(wxSYS_COLOUR_3DFACE);
    Require(foreground != background, "native Dark theme exposes a distinct disabled foreground");
    for (const int command : {wxID_SAVE, wxID_PASTE, wxID_UNDO, wxID_REDO, wxID_CUT}) {
        const auto* tool = toolbar->FindById(command);
        for (const int size : {16, 24, 32, 40, 48}) {
            CheckDisabledArtwork(tool, command, size, background);
        }
    }
    std::println("PASS: native Dark disabled artwork foreground #{:02x}{:02x}{:02x} on #{:02x}{:02x}{:02x}",
                 foreground.Red(), foreground.Green(), foreground.Blue(), background.Red(), background.Green(),
                 background.Blue());
}
#ifdef __WXMSW__
void DumpStatusLayout(wxStatusBar* status, const char* stage) {
    const auto window = static_cast<HWND>(status->GetHandle());
    const auto client = status->GetClientSize();
    std::fprintf(stderr, "Status %s: client=%dx%d DPI=%dx%d font=%s char=%dx%d grip=%d\n", stage, client.x, client.y,
                 status->GetDPI().x, status->GetDPI().y, status->GetFont().GetNativeFontInfoDesc().ToUTF8().data(),
                 status->GetCharWidth(), status->GetCharHeight(),
                 wxSystemSettings::GetMetric(wxSYS_HSCROLL_ARROW_X, status));
    for (int field = 0; field < StatusField::Count; ++field) {
        wxRect rectangle;
        const bool valid = status->GetFieldRect(field, rectangle);
        std::array<wchar_t, 512> rendered{};
        SendMessageW(window, SB_GETTEXTW, field, reinterpret_cast<LPARAM>(rendered.data()));
        std::fprintf(stderr,
                     "Status field %d: width=%d rect=%d,%d,%d,%d valid=%d textWidth=%d logical='%s' native='%s'\n",
                     field, status->GetStatusWidth(field), rectangle.x, rectangle.y, rectangle.width, rectangle.height,
                     valid, status->GetTextExtent(status->GetStatusText(field)).x,
                     status->GetStatusText(field).ToUTF8().data(), wxString(rendered.data()).ToUTF8().data());
    }
}
#endif
void CheckDocumentStatus(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    {
        wxFrame nativeHost(nullptr, wxID_ANY, "Native unprofiled editor palette");
        EditorControl nativeEditor(&nativeHost);
        NativeSelectionColours(&nativeEditor);
    }
    OriginalProfileSelectionColours(editor);
    editor->Send(SetFoldMarginColour, 0);
    editor->Send(SetFoldMarginHiColour, 0);
    NativePaint::Complete(editor);
    NativeFoldMargin(editor);
    ApplySyntaxStyles(*editor, SyntaxLanguage::PlainText);
    const auto pixels = FoldMarginPixels(editor);
    wxColour background;
    background.SetRGB(
        static_cast<unsigned>(editor->Send(StyleGetBack, std::to_underlying(Scintilla::StylesCommon::Default))));
    Require(std::ranges::count(pixels, background) == 4,
            "original profile paints all fold-margin pixels uniformly with the document background");
    for (const auto [text, size] : {std::pair{"", "0 bytes"}, std::pair{"a", "1 byte"}, std::pair{"ab", "2 bytes"}}) {
        editor->Send(SetText, 0, reinterpret_cast<intptr_t>(text));
        NativePaint::Complete(editor);
        Require(frame->GetStatusBar()->GetStatusText(StatusField::DocumentSize) == size,
                "document byte count uses singular only for one byte");
    }
    TestEditor::RequireThinRectangleUnchanged(
        editor,
        [&] {
            NativePaint::Complete(editor);
            Require(editor->SelectionCharacterCount() == 0 && editor->SelectionByteCount() == 0,
                    "empty column carets do not count intervening text");
            Require(frame->GetStatusBar()->GetStatusText(StatusField::Selection) == "Sel -- / --" &&
                        frame->GetStatusBar()->GetStatusText(StatusField::SelectedLines) == "SelLn 4",
                    "thin rectangles retain rectangular counts and selected row extent");
        },
        "reading rectangular status does not change selection");
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>("a\n\nz"));
    const auto selectedLines = [&] { return frame->GetStatusBar()->GetStatusText(StatusField::SelectedLines); };
    editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Rectangle));
    editor->Send(SetRectangularSelectionAnchor, 1);
    editor->Send(SetRectangularSelectionCaret, 2);
    NativePaint::Complete(editor);
    Require(selectedLines() == "SelLn 2", "a rectangular selection includes its empty bottom row");
    editor->Send(SetCurrentPos, 4);
    NativePaint::Complete(editor);
    Require(selectedLines() == "SelLn 3", "moving the rectangular caret refreshes the selected line count");
    editor->Send(SetAnchor, 2);
    NativePaint::Complete(editor);
    Require(selectedLines() == "SelLn 2", "moving the rectangular anchor refreshes the selected line count");
    for (const auto [anchor, caret] : {std::pair{2, 2}, std::pair{0, 2}, std::pair{2, 0}}) {
        editor->Send(SetSel, anchor, caret);
        NativePaint::Complete(editor);
        Require(selectedLines() == (anchor == caret ? "SelLn 0" : "SelLn 1"),
                "a stream selection stops before an empty line at its endpoint");
        editor->SelectLines();
        NativePaint::Complete(editor);
        Require(selectedLines() == (anchor == caret ? "SelLn 1" : "SelLn 2"),
                "line selection counts its final empty line even when the endpoints do not move");
        editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Stream));
    }
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>("one\r\n\t中😀"));
    editor->Send(SetTabWidth, 4);
    editor->Send(GotoPos, 13);
    NativePaint::Complete(editor);
    auto* status = frame->GetStatusBar();
    Require(status->GetStatusText(0) == "Ln 2 / 2" && status->GetStatusText(1) == "Col 7 / 6" &&
                status->GetStatusText(2) == "Ch 4 / 3" && status->GetStatusText(3) == "Sel 0 / 0" &&
                status->GetStatusText(4) == "SelLn 0" && status->GetStatusText(5) == "Fnd 0",
            "original line, column, scalar, selection and match fields follow tabs and Unicode");
    editor->Send(SetTabWidth, 8);
    NativePaint::Complete(editor);
    const auto wide = status->GetStatusText(StatusField::Column);
    editor->Send(SetTabWidth, 4);
    NativePaint::Complete(editor);
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    NativePaint::Complete(editor);
    const auto lf = status->GetStatusText(StatusField::Eol);
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Cr));
    NativePaint::Complete(editor);
    const auto cr = status->GetStatusText(StatusField::Eol);
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::CrLf));
    NativePaint::Complete(editor);
    Require(wide == "Col 11 / 10" && status->GetStatusText(StatusField::Column) == "Col 7 / 6",
            "changing the tab width updates the column without moving the caret");
    Require(lf == "LF" && cr == "CR" && status->GetStatusText(StatusField::Eol) == "CR+LF",
            "the EOL field follows mode changes without a document edit");
    editor->Send(SetSel, 0, 13);
    NativePaint::Complete(editor);
    Require(status->GetStatusText(3) == "Sel 8 / 13" && status->GetStatusText(4) == "SelLn 2",
            "original selection reports separate scalar and byte counts and selected lines");
    editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Lines)));
    NativePaint::Complete(editor);
    Require(status->GetStatusText(3) == "Sel 8 / 13" && status->GetStatusText(4) == "SelLn 2",
            "line selection reports original nonrectangular Unicode character and byte counts");
    editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Stream)));
    Require(frame->GetTitle().StartsWith("* "), "original modified title prefix includes its space");
    frame->SetSize(wxSize(1000, 700));
    editor->Send(GotoPos, 0);
    NativePaint::Complete(editor);
    for (int field = 0; field < StatusField::Count; ++field) {
        if (field == StatusField::Feedback) continue;
        wxRect rectangle;
        Require(status->GetFieldRect(field, rectangle) && rectangle.GetRight() <= status->GetClientSize().x &&
                    rectangle.width >= status->GetTextExtent(status->GetStatusText(field)).x,
                "every original field is readable within the captured normal window geometry");
#ifdef __WXMSW__
        std::array<wchar_t, 512> rendered{};
        SendMessageW(static_cast<HWND>(status->GetHandle()), SB_GETTEXTW, field,
                     reinterpret_cast<LPARAM>(rendered.data()));
        Require(wxString(rendered.data()) == status->GetStatusText(field),
                "native status text is fully rendered without ellipsis at normal geometry");
#endif
    }
#ifdef __WXMSW__
    Require(frame->GetToolBar()->GetToolBitmapSize() == frame->FromDIP(wxSize(16, 16)),
            "native toolbar uses the original physical bitmap resolution at fractional DPI");
#endif
#ifdef __WXGTK__
    status->Update();
    Require(!status->GetField(StatusField::DocumentSize).IsEllipsized(),
            "native status painting displays the complete size beside its sizing grip");
#endif
}

void CheckToolbarClipboardAndHistory(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    auto* toolbar = frame->GetToolBar();
    DisabledArtworkColours(toolbar);
#if defined(__WXGTK__) || defined(__WXMSW__)
    ClipboardOffer(std::make_unique<wxTextDataObject>("native toolbar text"));
    AwaitPaste(toolbar, true);
    editor->Send(SetReadOnly, 1);
    AwaitPaste(toolbar, false);
    editor->Send(SetReadOnly, 0);
    AwaitPaste(toolbar, true);
    auto custom = std::make_unique<wxCustomDataObject>(wxDataFormat("application/x-wxnotepad-appearance"));
    custom->SetData(3, "art");
    ClipboardOffer(std::move(custom));
    AwaitPaste(toolbar, false);
    ClipboardOffer(std::make_unique<wxTextDataObject>("second native text offer"));
    AwaitPaste(toolbar, true);
    ClipboardOffer(nullptr);
    AwaitPaste(toolbar, false);
#endif
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(!toolbar->GetToolEnabled(wxID_UNDO) && !toolbar->GetToolEnabled(wxID_REDO) &&
                !frame->GetMenuBar()->IsEnabled(wxID_UNDO) && !frame->GetMenuBar()->IsEnabled(wxID_REDO),
            "clean native toolbar Undo and Redo share the menu's disabled state");
#ifdef __WXMSW__
    Require(!SendMessageW(static_cast<HWND>(toolbar->GetHandle()), TB_ISBUTTONENABLED, wxID_UNDO, 0) &&
                !SendMessageW(static_cast<HWND>(toolbar->GetHandle()), TB_ISBUTTONENABLED, wxID_REDO, 0),
            "native toolbar buttons are actually disabled for no-edit history");
#endif
    Require(toolbar->FindById(wxID_UNDO)->GetDisabledBitmap().IsOk(),
            "disabled history commands have native themed artwork");
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(toolbar->GetToolEnabled(wxID_UNDO), "editing enables the same toolbar Undo command");
    wxCommandEvent undo(wxEVT_TOOL, wxID_UNDO);
    undo.SetEventObject(toolbar);
    toolbar->GetEventHandler()->ProcessEvent(undo);
    Require(!editor->Send(GetModify) && editor->Send(CanRedo),
            "toolbar activation executes the real Undo and retains Redo/save point");
}

void CheckStatusActions(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    auto* status = frame->GetStatusBar();
    wxRect overtype;
    Require(status->GetFieldRect(StatusField::Overtype, overtype), "native overtype field has a rectangle");
    wxMouseEvent mode(wxEVT_LEFT_DCLICK);
    mode.SetPosition(overtype.GetPosition() + wxPoint(overtype.width / 2, overtype.height / 2));
    mode.SetEventObject(status);
    const auto oldMode = editor->Send(GetOvertype);
    status->GetEventHandler()->ProcessEvent(mode);
    Require(editor->Send(GetOvertype) != oldMode, "status overtype action changes the real editor mode");
    status->GetEventHandler()->ProcessEvent(mode);
    Require(editor->Send(GetOvertype) == oldMode && !editor->Send(GetModify) && editor->Send(CanRedo),
            "status mode actions preserve document bytes, history and save point");
    bool encodingDialog = false;
    std::exception_ptr encodingFailure;
    wxTheApp->CallAfter([frame, &encodingDialog, &encodingFailure] {
        try {
            for (auto* child : frame->GetChildren()) {
                auto* dialog = wxDynamicCast(child, wxDialog);
                if (!dialog || dialog->GetTitle() != "Select Encoding" || !dialog->IsModal()) continue;
                encodingDialog = true;
                NativeSearch::Click(dialog, wxID_CANCEL);
                return;
            }
            throw std::runtime_error("status encoding action opens the shared native encoding dialog");
        } catch (...) {
            encodingFailure = std::current_exception();
        }
    });
    wxRect encodingField;
    Require(status->GetFieldRect(StatusField::Encoding, encodingField), "native encoding field has bounds");
    wxMouseEvent chooseEncoding(wxEVT_LEFT_DCLICK);
    chooseEncoding.SetPosition(encodingField.GetPosition() +
                               wxPoint(encodingField.width / 2, encodingField.height / 2));
    chooseEncoding.SetEventObject(status);
    status->GetEventHandler()->ProcessEvent(chooseEncoding);
    if (encodingFailure) std::rethrow_exception(encodingFailure);
    Require(encodingDialog && frame->DocumentEncoding() == FileEncoding::Utf8 && !editor->Send(GetModify) &&
                editor->Send(CanRedo),
            "cancelling status encoding action preserves current encoding and history");
}

void CheckToolbarLayout(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    auto* toolbar = frame->GetToolBar();
    Require(toolbar->FindById(wxID_REPLACE), "default toolbar includes the delivered Replace command");
    const auto command = [frame](const char* menu, const char* label) {
        return frame->GetMenuBar()->FindMenuItem(menu, label);
    };
    // Frozen from the pinned default toolbar order, with commands
    // without a delivered host menu action omitted.
    const auto expectedOrder = std::to_array<int>({wxID_NEW,
                                                   command("File", "New Window"),
                                                   wxID_OPEN,
                                                   wxID_SEPARATOR,
                                                   wxID_SAVE,
                                                   wxID_SAVEAS,
                                                   command("File", "Save Copy..."),
                                                   wxID_SEPARATOR,
                                                   wxID_UNDO,
                                                   wxID_REDO,
                                                   wxID_SEPARATOR,
                                                   wxID_CUT,
                                                   wxID_COPY,
                                                   wxID_PASTE,
                                                   wxID_DELETE,
                                                   wxID_SEPARATOR,
                                                   wxID_FIND,
                                                   wxID_REPLACE,
                                                   wxID_SEPARATOR,
                                                   command("View", "Word Wrap"),
                                                   wxID_SEPARATOR,
                                                   command("View", "Default Levels"),
                                                   wxID_SEPARATOR,
                                                   command("View", "Zoom In"),
                                                   command("View", "Zoom Out"),
                                                   wxID_SEPARATOR,
                                                   command("Scheme", "Syntax Scheme..."),
                                                   command("Scheme", "Customize Schemes..."),
                                                   wxID_SEPARATOR,
                                                   wxID_EXIT});
    Require(toolbar->GetToolsCount() == expectedOrder.size(), "default toolbar retains original delivered groups");
    for (size_t index = 0; index < expectedOrder.size(); ++index) {
        const auto* tool = toolbar->GetToolByPos(static_cast<int>(index));
        Require(expectedOrder[index] != wxNOT_FOUND &&
                    (tool->IsSeparator() ? wxID_SEPARATOR : tool->GetId()) == expectedOrder[index],
                "native toolbar order and separators match the delivered original commands");
    }
    for (size_t index = 0; index < toolbar->GetToolsCount(); ++index) {
        const auto* tool = toolbar->GetToolByPos(static_cast<int>(index));
        if (tool->IsSeparator()) continue;
        Require(frame->GetMenuBar()->FindItem(tool->GetId()) && !tool->GetShortHelp().empty(),
                "each toolbar tool owns an existing real menu command and tooltip");
        for (int size : {16, 24, 32, 40, 48})
            Require(tool->GetNormalBitmapBundle().GetBitmap(wxSize(size, size)).IsOk(),
                    "original artwork is available at every supplied native resolution");
    }
    const auto text = NativeSearch::Text(editor);
    const auto encoding = frame->DocumentEncoding();
    const auto dirty = frame->DocumentIsModified();
    NativeKeys::Shortcut(frame, WXK_F11, true);
    Require(!toolbar->IsShown(), "Ctrl F11 hides toolbar alone");
    NativeKeys::Shortcut(frame, WXK_F11, true);
    Require(toolbar->IsShown() && editor->HasFocus(), "Ctrl F11 restores toolbar without taking editor focus");
    Require(NativeSearch::Text(editor) == text && frame->DocumentEncoding() == encoding &&
                frame->DocumentIsModified() == dirty,
            "toolbar visibility is observational for document bytes, encoding and save point");
}

void ClickStatus(const EditorFrame* frame, int field, wxEventType type) {
    auto* status = frame->GetStatusBar();
    wxRect bounds;
    Require(status->GetFieldRect(field, bounds) && bounds.width > 0, "status action has a visible native field");
    wxMouseEvent event(type);
    event.SetPosition(bounds.GetPosition() + wxPoint(bounds.width / 2, bounds.height / 2));
    event.SetEventObject(status);
    status->GetEventHandler()->ProcessEvent(event);
}

class CancelStatusDialog final : public wxModalDialogHook {
public:
    explicit CancelStatusDialog(EditorFrame* frame) : frame_(frame) { Register(); }
    int Enter(wxDialog* dialog) override {
        if (dialog->GetParent() != frame_) return wxID_NONE;
        title_ = dialog->GetTitle();
        wxTheApp->CallAfter([dialog] { NativeSearch::Click(dialog, wxID_CANCEL); });
        return wxID_NONE;
    }
    const wxString& Title() const { return title_; }
    void ClearTitle() { title_.clear(); }

private:
    EditorFrame* frame_;
    wxString title_;
};

#if defined(__WXMSW__) || defined(__WXGTK__)
class ObserveStatusMenu final : public wxEvtHandler {
public:
    explicit ObserveStatusMenu(EditorFrame* frame) : frame_(frame) {
        frame_->Bind(wxEVT_MENU_OPEN, &ObserveStatusMenu::Opened, this);
    }
    ~ObserveStatusMenu() override { frame_->Unbind(wxEVT_MENU_OPEN, &ObserveStatusMenu::Opened, this); }
    const wxMenu* Menu() const { return menu_; }

private:
    EditorFrame* frame_;
    wxMenu* menu_ = nullptr;
    void Opened(wxMenuEvent& event) {
        menu_ = event.GetMenu();
        if (menu_) {
            // Observe the actual popup selected by the status action, then
            // dismiss its native modal loop without choosing a language.
            wxTheApp->CallAfter([opened = menu_] {
#ifdef __WXMSW__
                (void)opened;
                EndMenu();
#else
                gtk_menu_popdown(GTK_MENU(opened->m_menu));
#endif
            });
        }
        event.Skip();
    }
};
#endif

void CheckCommandIdentity(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* menus = frame->GetMenuBar();
    auto* toolbar = frame->GetToolBar();
    auto* editor = frame->Editor();
    const auto command = [menus](const char* menu, const char* label) {
        const int id = menus->FindMenuItem(menu, label);
        Require(id != wxNOT_FOUND, "original menu command exists before changing its presentation");
        return id;
    };
    const int rebuild = command("Settings", "Use Large Toolbar");
    const int wordWrap = command("View", "Word Wrap");
    const int schemeCommand = command("Scheme", "Syntax Scheme...");
    const std::array statusCommands{command("Search", "Goto Line..."),  command("File", "More..."),
                                    command("View", "Zoom Level..."),   command("File", "Windows (CR+LF)"),
                                    command("File", "Unix/macOS (LF)"), command("File", "Classic Mac OS (CR)")};
    std::vector<std::pair<wxMenuItem*, wxString>> labels;
    const auto rename = [menus, &labels](int id) {
        auto* item = menus->FindItem(id);
        Require(item, "shared command has an actual menu item");
        labels.emplace_back(item, item->GetItemLabel());
        item->SetItemLabel(wxString::Format("Renamed command %d", id));
    };
    std::vector<int> toolbarOrder;
    for (size_t index = 0; index < toolbar->GetToolsCount(); ++index) {
        const auto* tool = toolbar->GetToolByPos(static_cast<int>(index));
        toolbarOrder.push_back(tool->IsSeparator() ? wxID_SEPARATOR : tool->GetId());
        if (!tool->IsSeparator()) rename(tool->GetId());
    }
    for (const int id : statusCommands)
        rename(id);
    wxMenu* scheme = nullptr;
    menus->FindItem(schemeCommand, &scheme);
    size_t schemeIndex = 0;
    while (schemeIndex < menus->GetMenuCount() && menus->GetMenu(schemeIndex) != scheme)
        ++schemeIndex;
    Require(schemeIndex < menus->GetMenuCount(), "scheme command belongs to the actual top-level scheme menu");
    const auto schemeLabel = menus->GetMenuLabel(schemeIndex);
    Require(menus->Insert(0, menus->Remove(schemeIndex), schemeLabel), "move scheme menu before the File menu");
    NativeSearch::Command(frame, rebuild);
    Require(toolbar->GetToolsCount() == toolbarOrder.size(), "renaming commands preserves the toolbar layout");
    for (size_t index = 0; index < toolbarOrder.size(); ++index) {
        const auto* tool = toolbar->GetToolByPos(static_cast<int>(index));
        Require((tool->IsSeparator() ? wxID_SEPARATOR : tool->GetId()) == toolbarOrder[index],
                "toolbar command identity and separators survive caption and menu-order changes");
        if (!tool->IsSeparator())
            Require(tool->GetShortHelp() == menus->FindItem(tool->GetId())->GetItemLabelText(),
                    "rebuilt toolbar takes its new display text from the menu");
    }
    const bool wrapped = editor->Send(GetWrapMode) != 0;
    for (const bool expected : {!wrapped, wrapped}) {
        wxCommandEvent toggle(wxEVT_TOOL, wordWrap);
        toggle.SetEventObject(toolbar);
        toolbar->GetEventHandler()->ProcessEvent(toggle);
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        toolbar->UpdateWindowUI();
        Require((editor->Send(GetWrapMode) != 0) == expected && menus->IsChecked(wordWrap) == expected &&
                    toolbar->GetToolState(wordWrap) == expected,
                "renamed toolbar command shares editor behavior and menu check state");
    }
#if defined(__WXMSW__) || defined(__WXGTK__)
    {
        ObserveStatusMenu popup(frame);
        ClickStatus(frame, StatusField::Scheme, wxEVT_LEFT_DCLICK);
        Require(popup.Menu() == scheme, "status opens the actual scheme menu after top-level menu reordering");
    }
#endif
    {
        CancelStatusDialog dialog(frame);
        for (const auto& [field, title] :
             {std::pair{StatusField::Line, "Go To Line"}, std::pair{StatusField::Encoding, "Select Encoding"},
              std::pair{StatusField::Zoom, "Zoom Level"}}) {
            dialog.ClearTitle();
            ClickStatus(frame, field, field == StatusField::Zoom ? wxEVT_LEFT_UP : wxEVT_LEFT_DCLICK);
            Require(dialog.Title() == wxGetTranslation(title), "renamed status command opens its original dialog");
        }
    }
    TestEditor::ResetStream(editor, "a\r\nb\nc\r", 0, 0);
    editor->Send(SetEOLMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::EndOfLine::CrLf)));
    NativePaint::Complete(editor);
    ClickStatus(frame, StatusField::Eol, wxEVT_LEFT_UP);
    Require(NativeSearch::Text(editor) == "a\r\nb\r\nc\r\n", "status single click converts to its current EOL mode");
    editor->Send(Undo);
    Require(NativeSearch::Text(editor) == "a\r\nb\nc\r", "status conversion retains undo of mixed line endings");
    for (const auto& [mode, text] :
         {std::pair{Scintilla::EndOfLine::Lf, "a\nb\nc\n"}, std::pair{Scintilla::EndOfLine::Cr, "a\rb\rc\r"},
          std::pair{Scintilla::EndOfLine::CrLf, "a\r\nb\r\nc\r\n"}}) {
        NativePaint::Complete(editor);
        ClickStatus(frame, StatusField::Eol, wxEVT_LEFT_DCLICK);
        Require(editor->Send(GetEOLMode) == std::to_underlying(mode) && NativeSearch::Text(editor) == text,
                "status double click cycles and converts all EOL modes after their labels change");
    }
    for (const auto& [item, label] : labels)
        item->SetItemLabel(label);
    Require(menus->Insert(schemeIndex, menus->Remove(0), schemeLabel), "restore original menu order");
    NativeSearch::Command(frame, rebuild);
}

void CheckMultipleSelectionStatus(const EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto* status = frame->GetStatusBar();
    editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
    editor->Send(SetRectangularSelectionAnchor, 1);
    editor->Send(SetRectangularSelectionCaret, 9);
    NativePaint::Complete(editor);
    Require(status->GetStatusText(3) == "Sel -- / --", "rectangular selection preserves original unknown counts");
    editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Stream)));
    editor->Send(ClearSelections);
    editor->Send(SetSelection, 1, 0);
    editor->Send(AddSelection, 9, 6);
    NativePaint::Complete(editor);
    Require(status->GetStatusText(3) == "Sel 1 / 6", "multiple selection combines selected bytes and CRLF "
                                                     "separator with original main-range scalar count");
    editor->Send(SetCopySeparator, 0, reinterpret_cast<intptr_t>(" / "));
    NativePaint::Complete(editor);
    Require(status->GetStatusText(StatusField::Selection) == "Sel 1 / 7",
            "changing only the copy separator refreshes the selected byte count");
    editor->Send(SetSelectionNCaret, 1, 13);
    NativePaint::Complete(editor);
    Require(status->GetStatusText(3) == "Sel 2 / 11",
            "multiple selection byte count follows the configured copy separator");
    editor->Send(SetCopySeparator, 0, reinterpret_cast<intptr_t>(""));
    NativePaint::Complete(editor);
    Require(status->GetStatusText(StatusField::Selection) == "Sel 2 / 10",
            "clearing the copy separator restores the document EOL byte count");
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    NativePaint::Complete(editor);
    Require(status->GetStatusText(StatusField::Selection) == "Sel 2 / 9",
            "changing only the document EOL updates the default selection separator length");
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::CrLf));
}

#ifdef __WXMSW__
void CheckNarrowStatus(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    auto* status = frame->GetStatusBar();
    frame->SetSize(wxSize(620, 430));
    NativePaint::Complete(editor);
    if (status->GetStatusWidth(StatusField::Scheme) != 0) {
        // At smaller native fonts 620 pixels can display all metadata.
        // Verify this observed state before forcing the hidden state.
        for (int field = StatusField::Scheme; field <= StatusField::Zoom; ++field) {
            wxRect rectangle;
            std::array<wchar_t, 512> rendered{};
            SendMessageW(static_cast<HWND>(status->GetHandle()), SB_GETTEXTW, field,
                         reinterpret_cast<LPARAM>(rendered.data()));
            Require(status->GetFieldRect(field, rectangle) && rectangle.GetRight() <= status->GetClientSize().x &&
                        rectangle.width >= status->GetTextExtent(status->GetStatusText(field)).x &&
                        wxString(rendered.data()) == status->GetStatusText(field),
                    "metadata that fits at 620 pixels retains every complete native caption");
        }
        wxRect firstMetadata;
        wxRect documentSize;
        Require(status->GetFieldRect(StatusField::Scheme, firstMetadata) &&
                    status->GetFieldRect(StatusField::DocumentSize, documentSize),
                "native rectangles identify the counters and final size reservation");
        const int grip = wxSystemSettings::GetMetric(wxSYS_HSCROLL_ARROW_X, status);
        const int narrowClientWidth = firstMetadata.x + documentSize.width + grip;
        Require(narrowClientWidth < status->GetClientSize().x,
                "measured narrow geometry removes the metadata reservation");
        frame->SetClientSize(wxSize(narrowClientWidth, frame->GetClientSize().y));
        NativePaint::Complete(editor);
    }
    Require(status->GetStatusWidth(StatusField::Scheme) == 0,
            "the narrow native fixture reaches the metadata-hidden state");
    for (int field = StatusField::Scheme; field <= StatusField::Zoom; ++field) {
        std::array<wchar_t, 512> rendered{};
        SendMessageW(static_cast<HWND>(status->GetHandle()), SB_GETTEXTW, field,
                     reinterpret_cast<LPARAM>(rendered.data()));
        if (rendered[0] != 0) DumpStatusLayout(status, "narrow metadata caption failure");
        Require(rendered[0] == 0, "narrow native panes do not paint fragments of hidden metadata");
    }
    frame->SetSize(wxSize(1000, 700));
    editor->Send(GotoPos, 0);
    NativePaint::Complete(editor);
    std::array<wchar_t, 512> restored{};
    SendMessageW(static_cast<HWND>(status->GetHandle()), SB_GETTEXTW, StatusField::Encoding,
                 reinterpret_cast<LPARAM>(restored.data()));
    Require(wxString(restored.data()) == "UTF-8", "normal resize restores the native encoding text");
}

#endif
class AppearanceApp final : public wxApp {
public:
    bool OnInit() override {
        wxLog::SetActiveTarget(new wxLogStderr);
        settings_ =
            std::make_unique<SettingsStore>(TestFiles::Filename(TestFiles::TemporaryDirectory() / "appearance.ini"));
        settings_->values.selectOption &= ~SelectOption_CopyPasteBufferAsFindText;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool ready) {
            try {
                Require(ready, "main window is natively presented");
                CheckApplicationIcons(frame);
                Require(frame->GetToolBar() && frame->GetToolBar()->IsShown(),
                        "default toolbar is present and visible");
                Require(frame->GetToolBar()->FindById(wxID_NEW)->GetNormalBitmap().IsOk(),
                        "toolbar command displays its original artwork");
                Require(frame->GetStatusBar()->GetFieldsCount() == 13, "status exposes the original thirteen fields");
                OriginalToolbarAlpha(frame->GetToolBar());
                CheckDocumentStatus(frame);
                CheckToolbarClipboardAndHistory(frame);
                CheckStatusActions(frame);
                CheckToolbarLayout(frame);
                CheckMultipleSelectionStatus(frame);
#ifdef __WXMSW__
                CheckNarrowStatus(frame);
#endif
                CheckCommandIdentity(frame);
                result_ = 0;
                std::puts("PASS: native default toolbar");
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            }
            frame->Destroy();
            ExitMainLoop();
        });
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }
    int OnExit() override { return result_; }

private:
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(AppearanceApp);
