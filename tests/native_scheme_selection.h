#pragma once

#include "app/command_ids.h"
#include "app/editor_frame.h"
#include "editor/editor_control.h"
#include "native_key_helpers.h"
#include "native_dialog_helpers.h"
#include "syntax/syntax_scheme.h"
#include <wx/modalhook.h>
#include <wx/treectrl.h>
#include <algorithm>

namespace TestSyntax {
inline const SyntaxDefinition* SchemeDefinition(const wxString& name) {
    const auto catalog = SyntaxCatalog();
    const auto found = std::ranges::find_if(catalog, [&](const SyntaxDefinition& definition) {
        return name == wxString::FromUTF8(definition.name) || name == wxGetTranslation(definition.name) ||
               name == wxString::FromUTF8(definition.chooserCaption) ||
               name == wxGetTranslation(definition.chooserCaption) ||
               (definition.menu.caption && name == wxMenuItem::GetLabelText(wxGetTranslation(definition.menu.caption)));
    });
    return found == catalog.end() ? nullptr : &*found;
}

inline bool SchemeSelected(EditorFrame* frame, const wxString& name) {
    if (const auto* definition = SchemeDefinition(name))
        return frame->DocumentLanguageOverride() == definition->language;
    return name == "Automatic" && !frame->DocumentLanguageOverride();
}

inline int QuickSchemeCommand(wxMenu& menu, const wxString& caption) {
    for (auto* item : menu.GetMenuItems()) {
        if (auto* children = item->GetSubMenu()) {
            if (const int found = QuickSchemeCommand(*children, caption); found != wxNOT_FOUND) return found;
        } else if (!item->IsSeparator() && item->GetItemLabelText() == caption)
            return item->GetId();
    }
    return wxNOT_FOUND;
}

inline void CheckSchemeMarks(EditorFrame* frame) {
    auto* menu = frame->GetMenuBar()->GetMenu(4);
    for (const auto& definition : SyntaxCatalog()) {
        if (!definition.menu.caption && definition.language != SyntaxLanguage::Csv) continue;
        const auto caption = definition.menu.caption
                                 ? wxMenuItem::GetLabelText(wxGetTranslation(definition.menu.caption))
                                 : LanguageName(definition.language) + "...";
        const int id = QuickSchemeCommand(*menu, caption);
        const auto* item = menu->FindItem(id);
        if (!item || !item->IsCheckable() ||
            item->IsChecked() != (frame->DocumentLanguageOverride() == definition.language))
            throw TestEditor::Failure("every original quick choice must reflect the exact selected scheme");
    }
    const int automatic = QuickSchemeCommand(*menu, wxMenuItem::GetLabelText(wxGetTranslation("&Automatic")));
    if (automatic == wxNOT_FOUND || menu->IsChecked(automatic) != !frame->DocumentLanguageOverride())
        throw TestEditor::Failure("Automatic must share the exclusive scheme selection");
}

class SchemeSelection final : public wxModalDialogHook {
public:
    explicit SchemeSelection(const wxString& caption) : caption_(caption) { Register(); }
    int Enter(wxDialog* dialog) override {
        if (dialog->GetTitle() != wxGetTranslation("Select Scheme")) return wxID_NONE;
        ++shown;
        wxTheApp->CallAfter([this, dialog] {
            NativeKeys::AfterPresentation(dialog, [this, dialog](bool ready) {
                try {
                    if (!ready) throw TestEditor::Failure("F12 chooser must be natively presented");
                    auto* tree = wxDynamicCast(wxWindow::FindWindowByName("Syntax schemes", dialog), wxTreeCtrl);
                    if (!tree || !NativeDialogs::SelectTreeLabel(*tree, caption_))
                        throw TestEditor::Failure("requested original scheme must be selectable in F12");
                    if (tree->GetItemText(tree->GetSelection()) != caption_)
                        throw TestEditor::Failure("native F12 tree must select the requested original scheme");
                    NativeSearch::Click(dialog, wxID_OK);
                } catch (...) {
                    failure = std::current_exception();
                    dialog->EndModal(wxID_CANCEL);
                }
            });
        });
        return wxID_NONE;
    }
    unsigned shown = 0;
    std::exception_ptr failure;

private:
    wxString caption_;
};

template <class Command> void SelectScheme(EditorFrame* frame, const wxString& name, Command command) {
    constexpr size_t SchemeMenuIndex = 4;
    auto* menu = frame->GetMenuBar()->GetMenu(SchemeMenuIndex);
    const auto* definition = SchemeDefinition(name);
    wxString caption = name;
    if (definition) {
        if (definition->menu.caption)
            caption = wxMenuItem::GetLabelText(wxGetTranslation(definition->menu.caption));
        else if (definition->language == SyntaxLanguage::Csv)
            caption = LanguageName(definition->language) + "...";
    }
    if (const int id = QuickSchemeCommand(*menu, caption); id != wxNOT_FOUND) {
        command(frame, id);
        if (definition && !frame->GetMenuBar()->IsChecked(id))
            throw TestEditor::Failure("original quick choice must reflect the selected scheme");
    } else {
        if (!definition) throw TestEditor::Failure("requested scheme must exist in the complete delivered catalog");
        SchemeSelection picker(
            wxGetTranslation(SyntaxFor(SyntaxSettingsLanguage(definition->language)).chooserCaption));
        command(frame, std::to_underlying(AppCommand::SyntaxScheme));
        if (picker.failure) std::rethrow_exception(picker.failure);
        if (picker.shown != 1) throw TestEditor::Failure("standalone scheme must use exactly one real F12 chooser");
    }
    if (definition && frame->DocumentLanguageOverride() != definition->language)
        throw TestEditor::Failure("scheme selection must apply the exact requested document override");
    CheckSchemeMarks(frame);
}

inline void SelectScheme(EditorFrame* frame, const wxString& name) {
    SelectScheme(frame, name, NativeSearch::Command);
}
} // namespace TestSyntax
