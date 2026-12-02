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
