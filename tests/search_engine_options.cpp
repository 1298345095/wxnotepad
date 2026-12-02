#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include "editor/editor_control.h"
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
                auto* wordStart = wxDynamicCast(wxWindow::FindWindowByName("Match beginning of word only", frame),
                                               wxCheckBox);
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
                NativeSearch::Toggle(regex, true);
                Require(wholeWord->IsEnabled() && wordStart->IsEnabled(),
                        "original word options remain enabled in regex mode");
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>("b"));
                editor->Send(SetSel, 0, 0);
                query->SetValue("(a|b)");
                NativeSearch::Click(dialog, wxID_FORWARD);
                NativeSearch::Selection(editor, 0, 1, "Boost finds the original alternation match");
                NativeSearch::Toggle(boost, false);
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
                auto* dotAll = wxDynamicCast(wxWindow::FindWindowByName("Regex dot (.) match newline", frame),
                                            wxCheckBox);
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
                auto* findAllResult = wxDynamicCast(wxWindow::FindWindowByName("Find All result", dialog), wxStaticText);
                Require(findAll && findAllResult, "Find All exposes its public action and result");
                NativeSearch::Click(dialog, findAll->GetId());
                Require(findAllResult->GetLabel() == "2 matches" && editor->Send(IndicatorValueAt, 8, 0) &&
                            editor->Send(IndicatorValueAt, 8, 6),
                        "Find All counts and highlights both multiline DotAll matches");
                NativeSearch::Toggle(boost, false);
                editor->Send(SetSel, 0, 0);
                NativeSearch::Click(dialog, wxID_FORWARD);
                NativeSearch::Selection(editor, 0, 0, "POSIX ignores checked DotAll and stays line bounded");
                std::puts("PASS: DotAll Next/Previous/Find All and POSIX line boundary");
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
