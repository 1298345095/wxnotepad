#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include "editor/editor_control.h"
#include "editor/editor_ids.h"
#include "native_search_helpers.h"
#include <wx/wx.h>
#include <wx/checkbox.h>
#include <wx/dialog.h>
#include <wx/textctrl.h>
#include <cstdio>
#include <stdexcept>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
class SearchEngineOptionsApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        frame->Show();
        CallAfter([this, frame] {
            try {
                using enum Scintilla::Message;
                NativeSearch::AcceptFeedback feedback;
                auto* editor = frame->Editor();
                NativeSearch::Command(frame, wxID_FIND);
                auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame), wxTextCtrl);
                auto* wordStart =
                    wxDynamicCast(wxWindow::FindWindowByName("Match beginning of word only", frame), wxCheckBox);
                Require(query && wordStart && wordStart->IsEnabled() && !wordStart->GetValue(),
                        "native Find exposes an enabled, initially unchecked word-start option");
                auto* dialog = wxDynamicCast(query->GetParent(), wxDialog);
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("xone one2 one_one one-one"));
                editor->Send(SetSel, 0, 0);
                query->SetValue("one");
                NativeSearch::Toggle(wordStart, true);
                NativeSearch::Click(dialog, wxID_FORWARD);
                NativeSearch::Selection(editor, 5, 8, "word-start skips word interiors but accepts a suffix");
                NativeSearch::Click(dialog, wxID_FORWARD);
                NativeSearch::Selection(editor, 10, 13, "word-start accepts the beginning of an underscore word");
                NativeSearch::Click(dialog, wxID_BACKWARD);
                NativeSearch::Selection(editor, 5, 8, "Previous shares the literal word-start boundary");
                std::puts("PASS: native word-start option and both search directions");
                auto* wholeWord = wxDynamicCast(wxWindow::FindWindowByName("Whole word", frame), wxCheckBox);
                auto* regex = wxDynamicCast(wxWindow::FindWindowByName("Regular expression", frame), wxCheckBox);
                auto* boost = wxDynamicCast(wxWindow::FindWindowByName("Use Boost Regex", frame), wxCheckBox);
                Require(wholeWord && regex && boost && boost->IsEnabled() && boost->GetValue(),
                        "native Find retains the port's enabled, checked Boost default");
                NativeSearch::Toggle(wholeWord, true);
                editor->Send(SetSel, 0, 0);
                NativeSearch::Click(dialog, wxID_FORWARD);
                NativeSearch::Selection(editor, 18, 21, "Whole word and word-start combine at the original boundary");
                auto* wordFindAll = wxWindow::FindWindowByName("Find All", dialog);
                auto* wordCount = wxDynamicCast(wxWindow::FindWindowByName("Find All result", dialog), wxStaticText);
                Require(wordFindAll && wordCount, "word-start Find All exposes its actual count");
                NativeSearch::Click(dialog, wordFindAll->GetId());
                Require(wordCount->GetLabel() == "2 matches", "Whole word plus word-start counts only complete words");
                NativeSearch::Toggle(wholeWord, false);
                NativeSearch::Click(dialog, wordFindAll->GetId());
                Require(wordCount->GetLabel() == "4 matches",
                        "word-start Find All includes the four original word prefixes");
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("xé élan _é é_"));
                editor->Send(SetSel, 0, 0);
                query->SetValue(wxString::FromUTF8("é"));
                NativeSearch::Click(dialog, wxID_FORWARD);
                NativeSearch::Selection(editor, 4, 6, "word-start uses the original Unicode prefix boundary");
                NativeSearch::Click(dialog, wxID_FORWARD);
                NativeSearch::Selection(editor, 14, 16, "word-start rejects the underscore interior in Unicode text");
                NativeSearch::Command(frame, wxID_REPLACE);
                auto* replacement = wxDynamicCast(wxWindow::FindWindowByName("Replacement text", frame), wxTextCtrl);
                Require(replacement, "Replace exposes its actual replacement input");
                const auto load = [editor](const char* text, intptr_t start = 0, intptr_t end = 0) {
                    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(text));
                    editor->Send(EmptyUndoBuffer);
                    editor->Send(SetSavePoint);
                    editor->Send(SetSel, start, end);
                };
                query->SetValue("one");
                replacement->SetValue("X");
                load("xone one2 one_one", 5, 8);
                NativeSearch::Click(dialog, wxID_REPLACE);
                Require(NativeSearch::Text(editor) == "xone X2 one_one", "Replace One shares word-start matching");
                editor->Send(Undo);
                NativeSearch::Click(dialog, wxID_REPLACE_ALL);
                Require(NativeSearch::Text(editor) == "xone X2 X_one", "Replace All shares word-start matching");
                editor->Send(Undo);
                auto* inSelection = wxWindow::FindWindowByName("Replace in selection", dialog);
                Require(inSelection, "Replace exposes its public selection action");
                editor->Send(SetSel, 5, 9);
                NativeSearch::Click(dialog, inSelection->GetId());
                Require(NativeSearch::Text(editor) == "xone X2 one_one",
                        "selection replacement shares word-start matching");
                std::puts("PASS: combined/Unicode word-start and all replacement actions");
                NativeSearch::Command(frame, wxID_FIND);
                NativeSearch::Toggle(regex, true);
                Require(wholeWord->IsEnabled() && wordStart->IsEnabled(),
                        "original word options remain enabled in regex mode");
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("b"));
                editor->Send(SetSel, 0, 0);
                query->SetValue("(a|b)");
                NativeSearch::Click(dialog, wxID_FORWARD);
                NativeSearch::Selection(editor, 0, 1, "Boost finds the original alternation match");
                NativeSearch::Toggle(boost, false);
                NativeSearch::Click(dialog, wxID_CANCEL);
                editor->Send(SetSel, 0, 0);
                NativeSearch::NativeF3(editor);
                NativeSearch::Selection(editor, 0, 1, "preference-only toggles retain the submitted Boost engine");
                NativeSearch::Command(frame, wxID_FIND);
                query->SetValue("(a|b)");
                editor->Send(SetSel, 0, 0);
                NativeSearch::Click(dialog, wxID_FORWARD);
                NativeSearch::Selection(editor, 0, 0, "built-in POSIX does not accept Boost alternation");
                query->SetValue("(?=b)");
                NativeSearch::Click(dialog, wxID_FORWARD);
                NativeSearch::Selection(editor, 0, 0, "POSIX leaves selection unchanged for unsupported lookahead");
                NativeSearch::Toggle(boost, true);
                NativeSearch::Click(dialog, wxID_FORWARD);
                NativeSearch::Selection(editor, 0, 0, "Boost supports the original zero-width lookahead");
                query->SetValue(".");
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("é中文"));
                for (const bool useBoost : {false, true}) {
                    NativeSearch::Toggle(boost, useBoost);
                    editor->Send(SetSel, 0, 0);
                    NativeSearch::Click(dialog, wxID_FORWARD);
                    NativeSearch::Selection(editor, 0, 2, "both engines select the complete original Unicode scalar");
                }
                std::puts("PASS: actual Boost/POSIX matching, original Unicode ranges and enabled option rules");
                auto* dotAll =
                    wxDynamicCast(wxWindow::FindWindowByName("Regex dot (.) match newline", frame), wxCheckBox);
                Require(dotAll && dotAll->IsEnabled() && !dotAll->GetValue(),
                        "native Find exposes an enabled, initially unchecked DotAll option");
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("a\nb a\nb"));
                editor->Send(SetSel, 0, 0);
                query->SetValue("a.b");
                NativeSearch::Click(dialog, wxID_FORWARD);
                NativeSearch::Selection(editor, 0, 0, "Boost dot does not cross a newline by default");
                NativeSearch::Toggle(dotAll, true);
                NativeSearch::Click(dialog, wxID_FORWARD);
                NativeSearch::Selection(editor, 0, 3, "Boost DotAll matches the original multiline range");
                editor->Send(SetSel, 7, 7);
                NativeSearch::Click(dialog, wxID_BACKWARD);
                NativeSearch::Selection(editor, 7, 7, "original backward regex remains line bounded with DotAll");
                auto* findAll = wxWindow::FindWindowByName("Find All", dialog);
                auto* findAllResult =
                    wxDynamicCast(wxWindow::FindWindowByName("Find All result", dialog), wxStaticText);
                Require(findAll && findAllResult, "Find All exposes its public action and result");
                NativeSearch::Click(dialog, findAll->GetId());
                Require(findAllResult->GetLabel() == "2 matches" &&
                            editor->Send(IndicatorValueAt, EditorIndicator::Occurrence, 0) &&
                            editor->Send(IndicatorValueAt, EditorIndicator::Occurrence, 6),
                        "Find All counts and highlights both multiline DotAll matches");
                NativeSearch::Toggle(boost, false);
                editor->Send(SetSel, 0, 0);
                NativeSearch::Click(dialog, wxID_FORWARD);
                NativeSearch::Selection(editor, 0, 0, "POSIX ignores checked DotAll and stays line bounded");
                std::puts("PASS: DotAll Next/Previous/Find All and POSIX line boundary");
                NativeSearch::Command(frame, wxID_REPLACE);
                NativeSearch::Toggle(boost, true);
                NativeSearch::Toggle(dotAll, true);
                query->SetValue("a.b");
                replacement->SetValue("X");
                load("a\nb a\nb", 0, 3);
                NativeSearch::Click(dialog, wxID_REPLACE);
                Require(NativeSearch::Text(editor) == "X a\nb", "Replace One applies the actual DotAll matcher");
                editor->Send(Undo);
                NativeSearch::Click(dialog, wxID_REPLACE_ALL);
                Require(NativeSearch::Text(editor) == "X X", "Replace All applies the actual DotAll matcher");
                editor->Send(Undo);
                editor->Send(SetSel, 0, 3);
                NativeSearch::Click(dialog, inSelection->GetId());
                Require(NativeSearch::Text(editor) == "X a\nb",
                        "selection replacement applies the actual DotAll matcher");
                for (const bool useBoost : {false, true}) {
                    NativeSearch::Toggle(boost, useBoost);
                    query->SetValue("(a)");
                    replacement->SetValue(R"([$1\1])");
                    load("a a");
                    NativeSearch::Click(dialog, wxID_REPLACE_ALL);
                    Require(NativeSearch::Text(editor) == "[aa] [aa]",
                            "both engine paths expand dollar and slash captures");
                    editor->Send(Undo);
                    Require(NativeSearch::Text(editor) == "a a" && !editor->Send(GetModify),
                            "each engine's capture replacement retains one undo and the save point");
                    query->SetValue("^");
                    replacement->SetValue("!");
                    load("a\nb");
                    NativeSearch::Click(dialog, wxID_REPLACE_ALL);
                    Require(NativeSearch::Text(editor) == "!a\n!b",
                            "both engines advance zero-width replacements once per line");
                    editor->Send(Undo);
                    replacement->SetValue("\\n");
                    load("a\n");
                    NativeSearch::Click(dialog, wxID_REPLACE_ALL);
                    Require(NativeSearch::Text(editor) == "\na\n\n",
                            "a replacement ending at a line start includes the final empty row");
                    editor->Send(Undo);
                    query->SetValue("(?=a)");
                    load("a");
                    NativeSearch::Click(dialog, findAll->GetId());
                    Require(findAllResult->GetLabel() == (useBoost ? "1 match" : "0 matches"),
                            "Find All reports the actual engine's zero-width lookahead result");
                    query->SetValue("[");
                    NativeSearch::Click(dialog, findAll->GetId());
                    Require(findAllResult->GetLabel() == (useBoost ? "Invalid regular expression" : "0 matches"),
                            "engine-specific invalid-pattern status preserves existing feedback rules");
                }
                std::puts("PASS: DotAll replacements, both capture paths, zero-width progress and invalid feedback");
                // Original EditSaveSelectionAsFindText clears all regex flags,
                // while its global engine preference remains independent.
                query->SetValue("a.b");
                NativeSearch::Toggle(dotAll, true);
                load("a\nb a\nb");
                NativeSearch::Click(dialog, wxID_FORWARD);
                editor->Send(SetSel, 0, 3);
                NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Search", "Save Find Text"));
                NativeSearch::Click(dialog, wxID_CANCEL);
                NativeSearch::Command(frame, wxID_FIND);
                Require(!regex->GetValue() && !dotAll->GetValue() && boost->GetValue(),
                        "Save Find Text clears submitted regex/DotAll flags and retains the Boost preference");
                auto* wildcard = wxDynamicCast(wxWindow::FindWindowByName("Wildcard search", frame), wxCheckBox);
                auto* transform = wxDynamicCast(wxWindow::FindWindowByName("Transform backslashes", frame), wxCheckBox);
                Require(wildcard && transform, "engine controls coexist with original wildcard and transform options");
                NativeSearch::Toggle(regex, true);
                NativeSearch::Toggle(dotAll, true);
                NativeSearch::Toggle(wildcard, true);
                Require(!regex->GetValue() && dotAll->GetValue() && boost->IsEnabled() && dotAll->IsEnabled() &&
                            wholeWord->IsEnabled() && wordStart->IsEnabled(),
                        "wildcard clears regex while original engine and word controls remain enabled");
                query->SetValue("(a|b)");
                load("(a|b) b");
                NativeSearch::Click(dialog, wxID_FORWARD);
                NativeSearch::Selection(editor, 0, 5,
                                        "wildcard retains the built-in non-POSIX route despite Boost preference");
                NativeSearch::Toggle(transform, true);
                query->SetValue(R"(\x61?)");
                load("aZ");
                NativeSearch::Click(dialog, wxID_FORWARD);
                NativeSearch::Selection(editor, 0, 2,
                                        "wildcard and backslash transform combine independently of Boost and DotAll");
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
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

private:
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(SearchEngineOptionsApp);
