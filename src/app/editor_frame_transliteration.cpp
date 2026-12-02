#include "app/editor_frame.h"
#include "editor/editor_control.h"
#include "editor/platform/custom_case.h"
#ifdef __WXMSW__
#include "editor/platform/windows_els.h"
#endif
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <memory>
#include <wx/translation.h>
#include <array>

void EditorFrame::AppendTransliterationCommands(wxMenu* tools) {
    auto transliteration = std::make_unique<wxMenu>();
    struct Conversion {
        const char* label;
        const char* help;
        int mapping;
    };
    const std::array commands{
        Conversion{wxTRANSLATE("Halfwidth Form to Full&width"),
                   wxTRANSLATE("Convert selected halfwidth text to fullwidth."), CustomCaseCommand::Fullwidth},
        Conversion{wxTRANSLATE("Fullwidth Form to H&alfwidth"),
                   wxTRANSLATE("Convert selected fullwidth text to halfwidth."), CustomCaseCommand::Halfwidth},
        Conversion{wxTRANSLATE("Chinese Traditional to &Simplified"),
                   wxTRANSLATE("Convert selected traditional Chinese to simplified Chinese."),
                   CustomCaseCommand::SimplifiedChinese},
        Conversion{wxTRANSLATE("Chinese Simplified to &Traditional"),
                   wxTRANSLATE("Convert selected simplified Chinese to traditional Chinese."),
                   CustomCaseCommand::TraditionalChinese},
        Conversion{wxTRANSLATE("Japanese Katakana to &Hiragana"),
                   wxTRANSLATE("Convert selected Japanese katakana to hiragana."), CustomCaseCommand::Hiragana},
        Conversion{wxTRANSLATE("Japanese Hiragana to &Katakana"),
                   wxTRANSLATE("Convert selected Japanese hiragana to katakana."), CustomCaseCommand::Katakana},
#ifdef __WXMSW__
        Conversion{wxTRANSLATE("Korean Han&ja to Hangul"), wxTRANSLATE("Convert selected Korean Hanja to Hangul."),
                   CustomCaseCommand::HanjaToHangul},
        Conversion{wxTRANSLATE("Korean Han&gul Decomposition"),
                   wxTRANSLATE("Decompose selected Korean Hangul using the Windows transliteration service."),
                   CustomCaseCommand::HangulDecomposition},
        Conversion{wxTRANSLATE("&Bengali to Latin"), wxTRANSLATE("Transliterate selected Bengali text to Latin."),
                   CustomCaseCommand::BengaliLatin},
        Conversion{wxTRANSLATE("C&yrillic to Latin"), wxTRANSLATE("Transliterate selected Cyrillic text to Latin."),
                   CustomCaseCommand::CyrillicLatin},
        Conversion{wxTRANSLATE("&Devanagari to Latin"), wxTRANSLATE("Transliterate selected Devanagari text to Latin."),
                   CustomCaseCommand::DevanagariLatin},
        Conversion{wxTRANSLATE("&Malayalam to Latin"), wxTRANSLATE("Transliterate selected Malayalam text to Latin."),
                   CustomCaseCommand::MalayalamLatin},
#endif
    };
    for (const auto& command : commands) {
        if (command.mapping == CustomCaseCommand::SimplifiedChinese || command.mapping == CustomCaseCommand::Hiragana ||
            command.mapping == CustomCaseCommand::HanjaToHangul || command.mapping == CustomCaseCommand::BengaliLatin)
            transliteration->AppendSeparator();
        const int id = wxWindow::NewControlId();
        transliteration->Append(id, wxGetTranslation(command.label), wxGetTranslation(command.help));
        Bind(
            wxEVT_MENU,
            [this, mapping = command.mapping](wxCommandEvent&) {
#ifdef __WXMSW__
                if (mapping == CustomCaseCommand::HanjaToHangul) {
                    if (!editor_->ConvertHanja())
                        wxMessageBox(_("The Korean Hanja dictionary is unavailable or failed."), "wxnotepad",
                                     wxOK | wxICON_WARNING, this);
                    return;
                }
#endif
                const auto success = editor_->Send(Scintilla::Message::CustomCaseMapping, mapping);
#ifdef __WXMSW__
                if (IsElsTransliteration(mapping) && !success)
                    wxMessageBox(_("The Windows transliteration service is unavailable or failed."), "wxnotepad",
                                 wxOK | wxICON_WARNING, this);
#else
                (void)success;
#endif
            },
            id);
        Bind(
            wxEVT_UPDATE_UI,
            [this](wxUpdateUIEvent& event) { event.Enable(!editor_->Send(Scintilla::Message::GetSelectionEmpty)); },
            id);
    }
    // TRANSLATORS: Original Tools/Text Transliteration submenu.
    tools->AppendSubMenu(transliteration.get(), _("Text &Transliteration"));
    transliteration.release();
}
