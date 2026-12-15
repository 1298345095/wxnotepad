#include "app/dialogs/selection_warning.h"
#include "app/dialogs/find_replace_dialog.h"
#include "app/dialogs/dialog_layout.h"
#include "app/localization.h"
#include "app/search_shortcuts.h"
#include <wx/translation.h>
#include "search/search_limits.h"
#include "editor/editor_control.h"
#include "search/find_text.h"
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/msgdlg.h>
#include <wx/utils.h>
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/hyperlink.h>
#include <array>
#include <utility>

namespace {
#ifdef __WXMSW__
// wxTextCtrl normalizes CR and CRLF to LF even in single-line controls.
// Read the native text for both submission and ChangeValue's equality check.
class SearchTextCtrl final : public wxTextCtrl {
public:
    using wxTextCtrl::wxTextCtrl;

private:
    wxString DoGetValue() const override { return wxTextEntry::DoGetValue(); }
};
#else
using SearchTextCtrl = wxTextCtrl;
#endif
} // namespace

FindReplaceDialog::FindReplaceDialog(wxWindow* parent, EditorControl& editor, SearchSession& search,
                                     std::function<void(const FindResult&)> reportFind,
                                     std::function<void(wxKeyEvent&)> onKey, int selectionOptions,
                                     std::function<void(bool)> clearHistory)
    : wxDialog(parent, wxID_ANY, _("Find"), wxDefaultPosition, wxDefaultSize,
               DialogLayout::Style(DialogLayout::Resize::Horizontal)),
      editor_(editor), search_(search), reportFind_(std::move(reportFind)), clearHistory_(std::move(clearHistory)),
      selectionOptions_(selectionOptions) {
    const auto& request = search_.Request();
    long textStyle = wxTE_PROCESS_ENTER;
#ifdef __WXGTK__
    // GtkEntry truncates at 65534 bytes, below the original 1 MiB selection
    // limit. A native GtkTextView retains the full query in the same row.
    textStyle |= wxTE_MULTILINE | wxTE_DONTWRAP | wxTE_NO_VSCROLL;
#endif
    const int margin = FromDIP(DialogLayout::MarginDip);
    const int gap = FromDIP(DialogLayout::GapDip);
    auto fields = std::make_unique<wxBoxSizer>(wxVERTICAL);
    fields->Add(new wxStaticText(this, wxID_ANY, _("Find &what:")), 0, wxBOTTOM, gap);
    query_ = new SearchTextCtrl(this, wxID_ANY, request.query, wxDefaultPosition, FromDIP(wxSize(320, -1)), textStyle);
    query_->SetMaxLength(0);
    query_->SetMinSize(wxSize(FromDIP(320), query_->GetCharHeight() + FromDIP(12)));
    query_->SetName("Find query");
    AppLocalization::SetAccessibleName(*query_, _("Find what"));
    fields->Add(query_, 0, wxEXPAND | wxBOTTOM, gap);
    fields->Add(AddHistory(*query_, false), 0, wxEXPAND | wxBOTTOM, gap);
    matchCase_ = new wxCheckBox(this, wxID_ANY, _("Match &case"));
    matchCase_->SetName("Match case");
    matchCase_->SetValue(request.options.matchCase);
    wholeWord_ = new wxCheckBox(this, wxID_ANY, _("Whole &word"));
    wholeWord_->SetName("Whole word");
    wholeWord_->SetValue(request.options.wholeWord);
    wholeWord_->SetToolTip(_("Applies to literal searches. Use word boundaries in a regular expression."));
    // TRANSLATORS: Find/Replace word-start search option; original IDD_FIND/IDD_REPLACE IDC_FINDSTART.
    wordStart_ = new wxCheckBox(this, wxID_ANY, _("Match beginning of word only"));
    wordStart_->SetName("Match beginning of word only");
    wordStart_->SetValue(request.options.wordStart);
    regularExpression_ = new wxCheckBox(this, wxID_ANY, _("Regular &expression"));
    regularExpression_->SetName("Regular expression");
    // TRANSLATORS: Select the Boost regular-expression engine; original IDC_FIND_CXXREGEX.
    boostRegex_ = new wxCheckBox(this, wxID_ANY, _("Use Boost Regex"));
    boostRegex_->SetName("Use Boost Regex");
    boostRegex_->SetValue(request.preferBoostRegex);
    // TRANSLATORS: Let regex dot match a newline; original IDC_FIND_DOTALL. Keep regex punctuation literal.
    dotAll_ = new wxCheckBox(this, wxID_ANY, _("Regex dot (.) match newline"));
    dotAll_->SetName("Regex dot (.) match newline");
    dotAll_->SetValue(request.options.dotAll);
    transformBackslashes_ = new wxCheckBox(this, wxID_ANY, _("Transform &backslashes"));
    transformBackslashes_->SetName("Transform backslashes");
    wildcardSearch_ = new wxCheckBox(this, wxID_ANY, _("&Wildcard search"));
    wildcardSearch_->SetName("Wildcard search");
    RestoreSearchMode();
    wildcardSearch_->SetToolTip(_("* matches zero or more characters; ? matches exactly one character."));
    replacementLabel_ = new wxStaticText(this, wxID_ANY, _("Replace &with:"));
    fields->Add(replacementLabel_, 0, wxBOTTOM, gap);
    replacement_ =
        new SearchTextCtrl(this, wxID_ANY, request.replacement, wxDefaultPosition, FromDIP(wxSize(320, -1)), textStyle);
    replacement_->SetMaxLength(0);
    replacement_->SetMinSize(wxSize(FromDIP(320), replacement_->GetCharHeight() + FromDIP(12)));
    replacement_->SetName("Replacement text");
    AppLocalization::SetAccessibleName(*replacement_, _("Replace with"));
    fields->Add(replacement_, 0, wxEXPAND | wxBOTTOM, gap);
    replaceHistoryRow_ = AddHistory(*replacement_, true);
    fields->Add(replaceHistoryRow_, 0, wxEXPAND | wxBOTTOM, gap);
    wrapAround_ = new wxCheckBox(this, wxID_ANY, _("&Wrap around"));
    wrapAround_->SetName("Wrap around");
    wrapAround_->SetValue(request.wrapAround);
    bookmarkMatchedLines_ = new wxCheckBox(this, wxID_ANY, _("Boo&kmark matched line"));
    bookmarkMatchedLines_->SetName("Bookmark matched line");
    bookmarkMatchedLines_->SetValue(request.bookmarkMatchedLines);
    // TRANSLATORS: Find-mode close-after-action checkbox; original IDD_FIND IDC_FINDCLOSE.
    closeAfterAction_ = new wxCheckBox(this, wxID_ANY, _("Close after find"));
    closeAfterAction_->SetName("Close after action");
    auto options = std::make_unique<wxBoxSizer>(wxHORIZONTAL);
    auto leftOptions = std::make_unique<wxBoxSizer>(wxVERTICAL);
    auto rightOptions = std::make_unique<wxBoxSizer>(wxVERTICAL);
    for (auto* option : {matchCase_, wholeWord_, wordStart_, regularExpression_, transformBackslashes_})
        leftOptions->Add(option, 0, wxBOTTOM, gap);
    for (auto* option : {wrapAround_, wildcardSearch_, bookmarkMatchedLines_, closeAfterAction_, boostRegex_, dotAll_})
        rightOptions->Add(option, 0, wxBOTTOM, gap);
    options->Add(leftOptions.release(), 0, wxRIGHT, margin);
    options->Add(rightOptions.release());
    fields->Add(options.release(), 0, wxTOP, gap);
    InitializeAppearance(*fields);
    auto buttons = std::make_unique<wxBoxSizer>(wxVERTICAL);
    auto* next = new wxButton(this, wxID_FORWARD, _("Find &Next"));
    next->SetDefault();
    buttons->Add(next, 0, wxEXPAND | wxBOTTOM, gap);
    buttons->Add(new wxButton(this, wxID_BACKWARD, _("Find &Previous")), 0, wxEXPAND | wxBOTTOM, gap);
    findAllButton_ = new wxButton(this, wxID_ANY, _("&Find All"));
    findAllButton_->SetName("Find All");
    buttons->Add(findAllButton_, 0, wxEXPAND | wxBOTTOM, gap);
    // TRANSLATORS: Select every search match, not all document text; original IDD_FIND IDC_REPLACEALL.
    selectAllButton_ = new wxButton(this, wxID_ANY, _("&Select All"));
    selectAllButton_->SetName("Select All matches");
    buttons->Add(selectAllButton_, 0, wxEXPAND | wxBOTTOM, gap);
    replaceButton_ = new wxButton(this, wxID_REPLACE, _("&Replace"));
    buttons->Add(replaceButton_, 0, wxEXPAND | wxBOTTOM, gap);
    replaceAllButton_ = new wxButton(this, wxID_REPLACE_ALL, _("Replace &All"));
    buttons->Add(replaceAllButton_, 0, wxEXPAND | wxBOTTOM, gap);
    replaceSelectionButton_ = new wxButton(this, wxID_ANY, _("In &Selection"));
    replaceSelectionButton_->SetName("Replace in selection");
    buttons->Add(replaceSelectionButton_, 0, wxEXPAND | wxBOTTOM, gap);
    buttons->Add(new wxButton(this, wxID_CANCEL, _("Close")), 0, wxEXPAND);
    findAllResult_ = new wxStaticText(this, wxID_ANY, "");
    findAllResult_->SetName("Find All result");
    fields->Add(findAllResult_, 0, wxTOP, gap);
    replacementResult_ = new wxStaticText(this, wxID_ANY, "");
    replacementResult_->SetName("Replacement result");
    fields->Add(replacementResult_, 0, wxTOP, gap);
    modeLink_ = new wxHyperlinkCtrl(this, wxID_ANY, _("Switch to Replace"), "");
    modeLink_->SetName("Switch Find/Replace");
    modeLink_->Bind(wxEVT_HYPERLINK, [this](wxHyperlinkEvent&) { Present(!replace_, selectionOptions_, true); });
    fields->Add(modeLink_, 0, wxTOP, gap);
    auto layout = std::make_unique<wxBoxSizer>(wxHORIZONTAL);
    layout->Add(fields.release(), 1, wxALL | wxEXPAND, margin);
    layout->Add(buttons.release(), 0, wxTOP | wxRIGHT | wxBOTTOM, margin);
    DialogLayout::Fit(*this, std::move(layout), DialogLayout::Resize::Horizontal);

    query_->Bind(wxEVT_TEXT, [this](wxCommandEvent& event) {
        UpdateButtons();
        event.Skip();
    });
    regularExpression_->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
        if (regularExpression_->GetValue()) {
            transformBackslashes_->SetValue(false);
            wildcardSearch_->SetValue(false);
        }
    });
    transformBackslashes_->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
        if (transformBackslashes_->GetValue()) regularExpression_->SetValue(false);
    });
    wildcardSearch_->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) { regularExpression_->SetValue(false); });
    boostRegex_->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
        auto request = search_.Request();
        request.preferBoostRegex = boostRegex_->GetValue();
        search_.Configure(std::move(request));
    });
    bookmarkMatchedLines_->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
        auto request = search_.Request();
        request.bookmarkMatchedLines = bookmarkMatchedLines_->GetValue();
        search_.Configure(std::move(request));
    });
    BindSearchKeys(std::move(onKey));
    Bind(
        wxEVT_BUTTON, [this](wxCommandEvent&) { Find(SearchDirection::Forward, wxGetKeyState(WXK_SHIFT)); },
        wxID_FORWARD);
    Bind(
        wxEVT_BUTTON, [this](wxCommandEvent&) { Find(SearchDirection::Backward, wxGetKeyState(WXK_SHIFT)); },
        wxID_BACKWARD);
    Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { FindAll(); }, findAllButton_->GetId());
    Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { FindAll(true); }, selectAllButton_->GetId());
    Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ReplaceOne(); }, wxID_REPLACE);
    Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ReplaceAll(); }, wxID_REPLACE_ALL);
    Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ReplaceAll(true); }, replaceSelectionButton_->GetId());
    query_->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) { Find(SearchDirection::Forward); });
    replacement_->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) { Find(SearchDirection::Forward); });
    const auto close = [this, &editor] {
        CaptureAppearanceWidth();
        Hide();
        editor.SetFocus();
    };
    Bind(wxEVT_BUTTON, [close](wxCommandEvent&) { close(); }, wxID_CANCEL);
    Bind(wxEVT_CLOSE_WINDOW, [close](wxCloseEvent&) { close(); });
    UpdateButtons();
}

wxBoxSizer* FindReplaceDialog::AddHistory(wxTextCtrl& input, bool replacement) {
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    // TRANSLATORS: Captions/accessibility names for replacement/search MRUs; original IDC_REPLACETEXT/IDC_FINDTEXT.
    const auto label = replacement ? _("Replace history") : _("Find history");
    row->Add(new wxStaticText(this, wxID_ANY, label), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT,
             FromDIP(DialogLayout::GapDip));
    auto* history = new wxChoice(this, wxID_ANY);
    history->SetName(replacement ? "Replace history" : "Find history");
    AppLocalization::SetAccessibleName(*history, label);
    history->SetMinSize(FromDIP(wxSize(160, -1)));
    row->Add(history, 1, wxEXPAND);
    // TRANSLATORS: Clear only the adjacent search or replacement MRU; original IDC_CLEAR_FIND/IDC_CLEAR_REPLACE.
    auto* clear = new wxButton(this, wxID_ANY, _("Clear History"));
    clear->SetName(replacement ? "Clear replace history" : "Clear find history");
    // TRANSLATORS: Distinct accessible names for the two Clear History actions; IDC_CLEAR_REPLACE/IDC_CLEAR_FIND.
    AppLocalization::SetAccessibleName(*clear, replacement ? _("Clear replace history") : _("Clear find history"));
    row->Add(clear, 0, wxLEFT, FromDIP(DialogLayout::GapDip));
    clear->Bind(wxEVT_BUTTON, [this, replacement](wxCommandEvent&) {
        search_.ClearHistory(replacement);
        if (clearHistory_) clearHistory_(replacement);
        RefreshHistory();
    });
    (replacement ? replaceHistory_ : findHistory_) = history;
    history->Bind(wxEVT_CHOICE, [this, &input, history](wxCommandEvent& event) {
        input.ChangeValue(history->GetString(static_cast<unsigned>(event.GetSelection())));
        UpdateButtons();
        input.SetFocus();
        input.SelectAll();
    });
    return row;
}

void FindReplaceDialog::RefreshHistory() {
    const auto fill = [](wxChoice& control, const std::vector<wxString>& items) {
        control.Clear();
        for (const auto& item : items)
            control.Append(item);
        control.Enable(!items.empty());
    };
    fill(*findHistory_, search_.RecentFind());
    fill(*replaceHistory_, search_.RecentReplace());
}

void FindReplaceDialog::BindSearchKeys(std::function<void(wxKeyEvent&)> onKey) {
    const int selectNext = wxWindow::NewControlId();
    const int selectPrevious = wxWindow::NewControlId();
    const int saveFind = wxWindow::NewControlId();
    const int nextSelection = wxWindow::NewControlId();
    const int previousSelection = wxWindow::NewControlId();
    const int replaceNext = wxWindow::NewControlId();
    using SearchShortcuts::F3Accelerator;
    const std::array<wxAcceleratorEntry, 8> searchKeys = {
        {F3Accelerator(F3SearchAction::Next, wxID_FORWARD),
         F3Accelerator(F3SearchAction::Previous, wxID_BACKWARD),
         F3Accelerator(F3SearchAction::SaveFindText, saveFind),
         F3Accelerator(F3SearchAction::SelectionNext, nextSelection),
         F3Accelerator(F3SearchAction::SelectionPrevious, previousSelection),
         {wxACCEL_NORMAL, WXK_F4, replaceNext},
         {wxACCEL_CTRL | wxACCEL_ALT, WXK_F2, selectNext},
         {wxACCEL_CTRL | wxACCEL_ALT | wxACCEL_SHIFT, WXK_F2, selectPrevious}}};
    SetAcceleratorTable(wxAcceleratorTable(static_cast<int>(searchKeys.size()), searchKeys.data()));
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { Find(SearchDirection::Forward); }, wxID_FORWARD);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { Find(SearchDirection::Backward); }, wxID_BACKWARD);
    Bind(
        wxEVT_MENU, [this](wxCommandEvent&) { Find(SearchDirection::Forward, true, FindOrigin::ExtendCommand); },
        selectNext);
    Bind(
        wxEVT_MENU, [this](wxCommandEvent&) { Find(SearchDirection::Backward, true, FindOrigin::ExtendCommand); },
        selectPrevious);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { SaveFindText(); }, saveFind);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { FindSelection(SearchDirection::Forward); }, nextSelection);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { FindSelection(SearchDirection::Backward); }, previousSelection);
    Bind(
        wxEVT_MENU,
        [this](wxCommandEvent&) {
            if (replace_) ReplaceOne();
        },
        replaceNext);
    Bind(wxEVT_CHAR_HOOK, [this, onKey = std::move(onKey)](wxKeyEvent& event) {
        if (!HandleSearchKey(event)) onKey(event);
    });
}

bool FindReplaceDialog::HandleSearchKey(const wxKeyEvent& event) {
    using enum SearchDirection;
    if (event.GetKeyCode() == WXK_F3) {
        switch (SearchShortcuts::ClassifyF3(event.GetModifiers())) {
        case F3SearchAction::Next:
            Find(Forward);
            break;
        case F3SearchAction::Previous:
            Find(Backward);
            break;
        case F3SearchAction::SaveFindText:
            SaveFindText();
            break;
        case F3SearchAction::SelectionNext:
            FindSelection(Forward);
            break;
        case F3SearchAction::SelectionPrevious:
            FindSelection(Backward);
            break;
        case F3SearchAction::Ignore:
            break;
        }
    } else if (event.GetKeyCode() == WXK_F4 && !event.AltDown()) {
        if (replace_ && !event.HasAnyModifiers()) ReplaceOne();
    } else if (event.GetKeyCode() == WXK_F2 && event.ControlDown() && event.AltDown() && !event.MetaDown()) {
        Find(event.ShiftDown() ? Backward : Forward, true, FindOrigin::ExtendCommand);
    } else {
        return false;
    }
    return true;
}

void FindReplaceDialog::ClearReplacementResult() {
    replacementResult_->SetLabel({});
    replacementResultRevision_.reset();
}

void FindReplaceDialog::ClearSearchResults() {
    ClearReplacementResult();
    findAllErrorRevision_.reset();
    findAllResult_->SetLabel({});
}

void FindReplaceDialog::UpdateSearchResults() {
    if (replacementResultRevision_ && *replacementResultRevision_ != editor_.DocumentRevision())
        ClearReplacementResult();
    if (const auto count = search_.MatchCount(); count.has_value()) {
        UpdateFindAllCount(*count);
    } else if (!findAllErrorRevision_.has_value() || *findAllErrorRevision_ != editor_.DocumentRevision()) {
        findAllResult_->SetLabel("");
        findAllErrorRevision_.reset();
    }
}

void FindReplaceDialog::FindAll(bool selectAll) {
    if (query_->IsEmpty()) return;
    ConfigureSearch(Submission::FindAll);
    CloseAfterAction();
    const auto result = search_.FindAll(selectAll);
    const bool failed = result.status == FindStatus::InvalidPattern || result.status == FindStatus::Failed;
    findAllErrorRevision_ = failed ? std::optional(editor_.DocumentRevision()) : std::nullopt;
    if (failed) {
        findAllResult_->SetLabel(result.status == FindStatus::Failed ? _("Search failed")
                                                                     : _("Invalid regular expression"));
        DialogLayout::Fit(*this, GetSizer(), DialogLayout::Resize::Horizontal, true);
    } else {
        UpdateFindAllCount(result.count);
    }
}

void FindReplaceDialog::UpdateFindAllCount(size_t count) {
    const auto label = wxString::Format(wxPLURAL("%zu match", "%zu matches", count), count);
    if (findAllResult_->GetLabel() == label) return;
    findAllResult_->SetLabel(label);
    DialogLayout::Fit(*this, GetSizer(), DialogLayout::Resize::Horizontal, true);
}

void FindReplaceDialog::Present(bool replace, int selectionOptions, bool toggle) {
    const bool opening = !IsShown();
    selectionOptions_ = selectionOptions;
    const bool firstTime = opening || replace_ != replace;
    if (firstTime) {
        RefreshHistory();
        const auto& request = search_.Request();
        // The original recreates a switched mode with the source mode's
        // committed close bit, discarding any unchecked draft checkbox edit.
        const bool sourceReplace = opening ? replace : replace_;
        closeAfterAction_->SetValue(sourceReplace ? request.closeAfterReplace : request.closeAfterFind);
        // Both controls survive mode switches. Keep even empty drafts here
        // without changing the last submitted F3/F4 request.
        if (opening) {
            seededTransform_.reset();
            query_->ChangeValue(request.query);
            replacement_->ChangeValue(request.replacement);
            if (query_->IsEmpty() && !search_.RecentFind().empty()) query_->ChangeValue(search_.RecentFind().front());
            if (replacement_->IsEmpty() && !search_.LastReplaceEmpty() && !search_.RecentReplace().empty())
                replacement_->ChangeValue(search_.RecentReplace().front());
        }
        matchCase_->SetValue(request.options.matchCase);
        wholeWord_->SetValue(request.options.wholeWord);
        wordStart_->SetValue(request.options.wordStart);
        RestoreSearchMode();
        boostRegex_->SetValue(request.preferBoostRegex);
        dotAll_->SetValue(request.options.dotAll);
        wrapAround_->SetValue(request.wrapAround);
        bookmarkMatchedLines_->SetValue(request.bookmarkMatchedLines);
    }
    // The explicit dialog link sets original bSwitchedFindReplace == 3,
    // suppressing both seed sources. Ctrl+F/Ctrl+H switch with value 2.
    const bool selected = !toggle && SeedQuery(firstTime);
    UpdateButtons();
    replace_ = replace;
    // TRANSLATORS: Mode-specific close-after-action checkbox; original IDD_REPLACE/IDD_FIND IDC_FINDCLOSE.
    closeAfterAction_->SetLabel(replace ? _("Close after replace") : _("Close after find"));
    SetTitle(replace ? _("Replace") : _("Find"));
    modeLink_->SetLabel(replace ? _("Switch to Find") : _("Switch to Replace"));
    replacementLabel_->Show(replace);
    replacement_->Show(replace);
    replaceHistoryRow_->ShowItems(replace);
    replaceButton_->Show(replace);
    replaceAllButton_->Show(replace);
    selectAllButton_->Show(!replace);
    replaceSelectionButton_->Show(replace);
    replacementResult_->Show(replace);
    // Reopening starts from the template when the stored width was reset.
    // Switching modes in a visible dialog keeps the current resize.
    DialogLayout::Fit(*this, GetSizer(), DialogLayout::Resize::Horizontal, !opening);
    if (opening) RestoreAppearancePosition();
    Show();
    auto* focus = selected && replace ? replacement_ : query_;
    focus->SetFocus();
    focus->SelectAll();
}

void FindReplaceDialog::RestoreSearchMode() {
    // Old startup searches could save incompatible flags. Keep the original
    // dialog's wildcard priority and let an active regex handle its own escapes.
    const auto& options = search_.Request().options;
    const bool regex = options.regularExpression && !options.wildcardSearch;
    wildcardSearch_->SetValue(options.wildcardSearch);
    regularExpression_->SetValue(regex);
    transformBackslashes_->SetValue(!regex && seededTransform_.value_or(options.transformBackslashes));
}

bool FindReplaceDialog::SeedQuery(bool firstTime) {
    // Pinned Edit.cpp::CopySelectionAsFindText and Helpers.cpp::AddBackslashW.
    wxString text;
    if (selectionOptions_ & SelectOption_CopySelectionAsFindText)
        text = search_.SelectionAsFindText(SearchLimits::SelectionBytes).value_or(wxString{});
    const bool selected = !text.empty();
    if (!selected && firstTime && (selectionOptions_ & SelectOption_CopyPasteBufferAsFindText) &&
        wxTheClipboard->Open()) {
        wxTextDataObject data;
        if (wxTheClipboard->IsSupported(wxDF_UNICODETEXT) && wxTheClipboard->GetData(data)) {
            // Original EditGetClipboardTextW normalizes clipboard line endings
            // to the document's insertion mode before AddBackslashW.
            text = data.GetText();
            text.Replace("\r\n", "\n");
            text.Replace("\r", "\n");
            const auto mode = static_cast<Scintilla::EndOfLine>(editor_.Send(Scintilla::Message::GetEOLMode));
            if (mode == Scintilla::EndOfLine::CrLf)
                text.Replace("\n", "\r\n");
            else if (mode == Scintilla::EndOfLine::Cr)
                text.Replace("\n", "\r");
        }
        wxTheClipboard->Close();
    }
    if (firstTime && !text.empty()) {
        const bool regex = regularExpression_->GetValue();
        const auto escaped = EscapeFindText(text, {.regexPattern = regex});
        // Seeding a draft must not reinterpret the previous F3/F4 request on Cancel.
        seededTransform_ = escaped.controls && !regex;
        transformBackslashes_->SetValue(*seededTransform_);
        query_->ChangeValue(escaped.text);
    }
    return selected;
}

void FindReplaceDialog::ConfigureSearch(Submission action) {
    auto request = search_.Request();
    request.query = query_->GetValue();
    if (replace_) request.replacement = replacement_->GetValue();
    request.options = {matchCase_->GetValue(), wholeWord_->GetValue(), regularExpression_->GetValue(),
                       transformBackslashes_->GetValue(), wildcardSearch_->GetValue()};
    request.options.wordStart = wordStart_->GetValue();
    request.options.boostRegex = !request.options.regularExpression || boostRegex_->GetValue();
    request.options.dotAll = request.options.regularExpression && boostRegex_->GetValue() && dotAll_->GetValue();
    request.preferBoostRegex = boostRegex_->GetValue();
    request.wrapAround = wrapAround_->GetValue();
    request.bookmarkMatchedLines = bookmarkMatchedLines_->GetValue();
    (replace_ ? request.closeAfterReplace : request.closeAfterFind) = closeAfterAction_->GetValue();
    // A failed search may never move the selection. Retire the old
    // highlights on submission, while Find All manages its own bookmarks.
    const auto& previous = search_.Request();
    const bool searchChanged = request.query != previous.query || request.options != previous.options;
    if (searchChanged && action != Submission::FindAll && search_.MatchCount()) editor_.Occurrences().Clear();
    if (action != Submission::ReplaceAll && (searchChanged || request.replacement != previous.replacement))
        ClearReplacementResult();
    search_.Configure(std::move(request));
    search_.Remember(replace_, seededTransform_.has_value());
    seededTransform_.reset();
    RefreshHistory();
    if (!search_.MatchCount().has_value()) {
        findAllResult_->SetLabel("");
        findAllErrorRevision_.reset();
    }
}

void FindReplaceDialog::UpdateButtons() {
    const bool hasQuery = !query_->IsEmpty();
    for (const int id : {wxID_FORWARD, wxID_BACKWARD})
        FindWindow(id)->Enable(hasQuery);
    const bool editable = hasQuery && !editor_.Send(Scintilla::Message::GetReadOnly);
    for (auto* button : {replaceButton_, replaceAllButton_, replaceSelectionButton_})
        button->Enable(editable);
    findAllButton_->Enable(hasQuery);
    selectAllButton_->Enable(hasQuery);
}

void FindReplaceDialog::SaveFindText() {
    if (!search_.SaveSelectionAsFindText(true)) return;
    seededTransform_.reset();
    query_->ChangeValue(search_.Request().query);
    regularExpression_->SetValue(false);
    dotAll_->SetValue(false);
    transformBackslashes_->SetValue(false);
    UpdateButtons();
    query_->SetFocus();
    query_->SelectAll();
}

void FindReplaceDialog::FindSelection(SearchDirection direction) {
    if (const auto result = search_.FindSelection(direction)) reportFind_(*result);
}

void FindReplaceDialog::Find(SearchDirection direction, bool extendSelection, FindOrigin origin) {
    if (query_->IsEmpty()) return;
    ConfigureSearch(Submission::Single);
    // Original IDOK remains open in Replace even with Shift held, while
    // IDACC_SELTONEXT closes. Extension and the action's origin are independent.
    CloseAfterAction(direction == SearchDirection::Forward && origin == FindOrigin::Standard);
    reportFind_(search_.Find(direction, extendSelection));
}

bool FindReplaceDialog::PrepareReplacement(Submission action) {
    // Accelerators can bypass the disabled buttons. Check before committing
    // the draft or applying the close-after-replace preference.
    if (!replace_ || query_->IsEmpty() || editor_.Send(Scintilla::Message::GetReadOnly)) return false;
    ConfigureSearch(action);
    CloseAfterAction();
    return true;
}

void FindReplaceDialog::ReplaceOne() {
    if (!PrepareReplacement(Submission::Single)) return;
    const auto result = search_.ReplaceNext();
    if (result.editFailed)
        ShowReplacementFailure(IsShown() ? this : GetParent());
    else if (result.next)
        reportFind_(*result.next);
}

void FindReplaceDialog::ReplaceAll(bool inSelection) {
    using enum ReplaceAllStatus;
    if (!PrepareReplacement(Submission::ReplaceAll)) return;
    const auto result = inSelection ? search_.ReplaceInSelection() : search_.ReplaceAll();
    if (result.status == RectangularSelection) {
        ShowReplaceSelectionWarning(IsShown() ? this : GetParent());
        return;
    }
    if (result.status == EditFailed) {
        ClearReplacementResult();
        ShowReplacementFailure(IsShown() ? this : GetParent());
        return;
    }
    if (result.status == ExpansionFailed || result.status == ReadOnly) return;
    replacementResultRevision_ = editor_.DocumentRevision();
    replacementResult_->SetLabel(
        result.status == InvalidPattern
            ? _("Invalid regular expression")
            : wxString::Format(wxPLURAL("%zu replacement", "%zu replacements", result.count), result.count));
    DialogLayout::Fit(*this, GetSizer(), DialogLayout::Resize::Horizontal, true);
}

void FindReplaceDialog::CloseAfterAction(bool forwardFind) {
    const auto& request = search_.Request();
    if (!(replace_ ? request.closeAfterReplace : request.closeAfterFind) || (replace_ && forwardFind)) return;
    // Pinned EditFindReplaceDlgProc destroys the window before the operation,
    // including its not-found, invalid-pattern and replacement feedback.
    CaptureAppearanceWidth();
    Hide();
    editor_.SetFocus();
}
