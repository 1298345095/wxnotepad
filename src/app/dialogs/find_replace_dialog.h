#pragma once

#include "settings/original_settings_constants.h"
#include "search/search_session.h"
#include "settings/window_position.h"
#include <wx/dialog.h>
#include <functional>
#include <cstdint>
#include <optional>

class wxTextCtrl;
class wxStaticText;
class wxButton;
class wxCheckBox;
class EditorControl;
class wxHyperlinkCtrl;
class wxSizer;
class SettingsStore;
struct OriginalSettings;
class wxChoice;
class wxBoxSizer;

class FindReplaceDialog final : public wxDialog {
public:
    enum class FindOrigin { Standard, ExtendCommand };
    FindReplaceDialog(wxWindow* parent, EditorControl& editor, SearchSession& search,
                      std::function<void(const FindResult&)> reportFind, std::function<void(wxKeyEvent&)> onKey,
                      int selectionOptions = SelectOption_Default, std::function<void(bool)> clearHistory = {});
    void Present(bool replace, int selectionOptions = SelectOption_Default, bool toggle = false);
    void Find(SearchDirection direction, bool extendSelection = false, FindOrigin origin = FindOrigin::Standard);
    void ConfigureAppearance(SettingsStore* store, OriginalSettings& settings, bool useCodeStyle);
    void UpdateEditorFont(bool useCodeStyle);
    void UpdateSearchResults();
    void ClearSearchResults();
    void UpdateButtons();
    void CaptureAppearanceWidth();

private:
    EditorControl& editor_;
    SearchSession& search_;
    std::function<void(const FindResult&)> reportFind_;
    std::function<void(bool)> clearHistory_;
    wxTextCtrl* query_;
    wxTextCtrl* replacement_;
    wxChoice* findHistory_;
    wxChoice* replaceHistory_;
    wxBoxSizer* replaceHistoryRow_;
    wxCheckBox* matchCase_;
    wxCheckBox* wholeWord_;
    wxCheckBox* wordStart_;
    wxCheckBox* regularExpression_;
    wxCheckBox* boostRegex_;
    wxCheckBox* dotAll_;
    wxCheckBox* transformBackslashes_;
    wxCheckBox* wildcardSearch_;
    wxCheckBox* wrapAround_;
    wxCheckBox* bookmarkMatchedLines_;
    wxCheckBox* closeAfterAction_;
    wxButton* findAllButton_;
    wxButton* selectAllButton_;
    wxStaticText* findAllResult_;
    wxStaticText* replacementLabel_;
    wxButton* replaceButton_;
    wxButton* replaceAllButton_;
    wxButton* replaceSelectionButton_;
    wxStaticText* replacementResult_;
    wxHyperlinkCtrl* modeLink_;
    wxCheckBox* transparentOnBlur_;
    wxCheckBox* monospacedFont_;
    wxStaticText* appearanceCapability_;
    wxButton* saveDialogPosition_;
    wxButton* resetDialogPosition_;
    FindReplacePosition localAppearancePosition_;
    int lastWidthDialogUnits_ = 0;
    OriginalSettings* appearanceSettings_ = nullptr;
    SettingsStore* appearanceStore_ = nullptr;
    bool appearanceUseCodeStyle_ = true;
    bool appearanceTransparencyFailed_ = false;
    void InitializeAppearance(wxSizer& fields);
    void UpdateAppearanceCapabilities();
    void ApplyAppearanceFont(bool force = false);
    void ApplyAppearanceTransparency(bool active);
    FindReplacePosition AppearancePosition() const;
    void SetAppearanceOffset(wxPoint offset);
    void RestoreAppearancePosition();
    void ConstrainAppearancePosition(wxPoint position);
    bool replace_ = false;
    int selectionOptions_;
    std::optional<bool> seededTransform_;
    std::optional<uint64_t> findAllErrorRevision_;
    std::optional<uint64_t> replacementResultRevision_;
    void RestoreSearchMode();
    bool SeedQuery(bool firstTime);
    void BindSearchKeys(std::function<void(wxKeyEvent&)> onKey);
    bool HandleSearchKey(const wxKeyEvent& event);
    enum class Submission { Single, FindAll, ReplaceAll };
    void ConfigureSearch(Submission action);
    void ClearReplacementResult();
    wxBoxSizer* AddHistory(wxTextCtrl& input, bool replacement);
    void RefreshHistory();
    void CloseAfterAction(bool forwardFind = false);
    void SaveFindText();
    void FindSelection(SearchDirection direction);
    void FindAll(bool selectAll = false);
    void UpdateFindAllCount(size_t count);
    bool PrepareReplacement(Submission action);
    void ReplaceOne();
    void ReplaceAll(bool inSelection = false);
};
