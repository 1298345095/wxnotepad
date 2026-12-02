#include "diagnostics/print.h"
#include "native_search_helpers.h"
#include "native_paint_helpers.h"
#include <wx/textctrl.h>
#include <cstdio>
#include <stdexcept>

namespace {
using Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void Selections(EditorControl* editor, std::initializer_list<std::pair<intptr_t, intptr_t>> ranges,
                intptr_t main) {
    Require(editor->Send(Message::GetSelections) == static_cast<intptr_t>(ranges.size()),
            "Select All creates exactly the original number of real selections");
    size_t index = 0;
    for (const auto& [anchor, caret] : ranges) {
        Require(editor->Send(Message::GetSelectionNAnchor, index) == anchor &&
                    editor->Send(Message::GetSelectionNCaret, index) == caret,
                "Select All retains exact UTF-8 anchors and carets in document order");
        ++index;
    }
    Require(editor->Send(Message::GetMainSelection) == main, "last original match is the main selection");
}
class SelectAllApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        frame->Show();
        CallAfter([this, frame] {
            try {
                auto* editor = frame->Editor();
                editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("one one\none"));
                editor->Send(Message::EmptyUndoBuffer);
                editor->Send(Message::SetSavePoint);
                editor->Send(Message::SetSel, 4, 7);
                NativePaint::Complete(editor);
                NativeSearch::Command(frame, wxID_FIND);
                auto* query = wxDynamicCast(wxWindow::FindWindowByName("Find query", frame), wxTextCtrl);
                const auto* action = wxDynamicCast(wxWindow::FindWindowByName("Select All matches", frame), wxButton);
                Require(query && action && action->IsShown() && action->IsEnabled(),
                        "native Find exposes enabled Select All below Find All for a nonempty query");
                query->SetValue("one");
                NativeSearch::Click(query->GetParent(), action->GetId());
                NativePaint::Complete(editor);
                Selections(editor, {{0, 3}, {4, 7}, {8, 11}}, 2);
                Require(NativeSearch::Text(editor) == "one one\none" && !editor->Send(Message::GetModify) &&
                            !editor->Send(Message::CanUndo),
                        "selecting matches preserves document bytes, save point and text undo history");
                std::puts("PASS: native Select All matches creates real ranges and the original main selection");
                result_ = 0;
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

private:
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(SelectAllApp);
