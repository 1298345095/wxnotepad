#include "syntax_menu_helpers.h"
#include "diagnostics/print.h"
#include "editor/word_completion.h"
#include "editor/completion_candidates.h"
#include "syntax/syntax_catalog.h"
#include "completion_allocation_fault.h"
#include "native_completion_helpers.h"
#include <array>
#include <chrono>
#include <cstdio>
#include <print>
#include <exception>
#include <format>
#include <iterator>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace {
using Scintilla::Message;

void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}

size_t CandidateBufferAllocationSize(size_t size) {
    const auto requested = CompletionAllocationFault::ByteVectorAllocationSize(size);
    Require(requested >= size, "candidate buffer probe observes the allocator's complete backing-storage request");
    return requested;
}

constexpr size_t RootLength = 33;
constexpr unsigned CandidateCount = 200;
constexpr size_t CandidateLength = RootLength + 5;

std::string KeywordFixture(std::string_view root) {
    std::string words;
    for (unsigned index = 0; index < CandidateCount; ++index) {
        words += root;
        std::format_to(std::back_inserter(words), "{:05} ", index);
    }
    return words;
}

struct FailurePoint {
    const char* name;
    size_t size;
    bool document = false;
    bool existingPopup = false;
};

void NativeAllocationFailure(const EditorFrame* frame, const FailurePoint& point) {
    auto* editor = frame->Editor();
    const std::string root(RootLength, 'q');
    const auto keywords = KeywordFixture(root);
    const std::array keywordSets{SyntaxKeywords{keywords.c_str(), 0}};
    auto definition = SyntaxFor(SyntaxLanguage::Cpp);
    definition.keywords = keywordSets;
    WordCompletionSettings settings;
    settings.completeOption = WordCompletionOption::CompleteWord;
    if (point.document)
        settings.completeOption |=
            WordCompletionOption::ScanWordsInDocument | WordCompletionOption::OnlyWordsInDocument;
    const auto before = (point.document ? keywords : std::string{}) + root.substr(0, root.size() - 1);
    const auto after = before + 'q';
    editor->SetCompletionSettings(settings);
    TestEditor::ResetStream(editor, before.c_str(), before.size(), before.size());
    editor->Send(Message::SetStatus, static_cast<uintptr_t>(std::to_underlying(Scintilla::Status::Ok)));
    bool called = false;
    bool injected = false;
    editor->SetWordCompletionHandler(
        [editor, &definition, &settings, &point, &called, &injected](WordCompletionCondition condition) {
            called = true;
            const CompletionAllocationFault::ScopedFailure failure(point.size);
            CompleteWord(*editor, definition, settings, false, condition);
            injected = failure.Injected();
        });
    if (point.existingPopup) {
        CompleteWord(*editor, definition, settings, false);
        Require(editor->Send(Message::AutoCActive), "the failure fixture starts with an existing completion popup");
    }
    wxKeyEvent event(wxEVT_CHAR);
    event.m_keyCode = 'q';
    event.m_uniChar = 'q';
    event.SetEventObject(editor);
    editor->GetEventHandler()->ProcessEvent(event);
    const auto status = editor->Send(Message::GetStatus);
    const bool active = editor->Send(Message::AutoCActive) != 0;
    const auto previousItemCount = editor->CompletionState().previousItemCount;
    editor->SetWordCompletionHandler({});
    Require(called && injected, "the typed-character notification reaches the selected completion allocation");
    Require(status == static_cast<intptr_t>(std::to_underlying(Scintilla::Status::BadAlloc)) && !active &&
                previousItemCount == 0,
            "allocation failure reports BadAlloc and cancels completion before leaving the native notification");
    Require(TestEditor::Text(editor) == after && editor->Send(Message::CanUndo) && !editor->Send(Message::CanRedo) &&
                editor->Send(Message::GetModify),
            "failed completion preserves the typed character and its modified history state");
    TestEditor::RequireSelection(editor, after.size(), after.size(), "failed completion retains the typed caret");
    editor->Send(Message::Undo);
    Require(TestEditor::Text(editor) == before && !editor->Send(Message::CanUndo) && editor->Send(Message::CanRedo) &&
                !editor->Send(Message::GetModify),
            "one Undo restores the original text and save point after failed completion");
    TestEditor::RequireSelection(editor, before.size(), before.size(), "Undo restores the pre-typing caret");
    editor->Send(Message::Redo);
    Require(TestEditor::Text(editor) == after, "Redo restores the typed character after failed completion");
    CompleteWord(*editor, definition, settings, false);
    Require(editor->Send(Message::AutoCActive) && editor->CompletionState().previousItemCount == CandidateCount,
            "completion can rebuild its full candidate list after an allocation failure");
    editor->Send(Message::AutoCCancel);
    Require(TestEditor::Text(editor) == after && editor->Send(Message::CanUndo),
            "retrying and canceling completion retain the document and its Undo step");
    std::println("PASS: native completion recovers from {} allocation failure", point.name);
}

void CheckConfirmationFailure(EditorControl* editor) {
    using enum Scintilla::Message;
    // Use a label beyond small-string storage. The popup first copies its
    // selected label, then PrepareCompletionText builds the replacement.
    constexpr size_t labelSize = 95;
    const std::string label(labelSize, 'q');
    const auto bytes = CompletionAllocationFault::ByteVectorAllocationSize(label.capacity() + 1);
    const auto chooseSingle = editor->Send(AutoCGetChooseSingle);
    editor->Send(AutoCSetChooseSingle, 0);
    enum class Action { ReadLabel, PrepareText, Select, DoubleClick };
    for (const auto action : {Action::ReadLabel, Action::PrepareText, Action::Select, Action::DoubleClick}) {
        TestEditor::ResetStream(editor, "qq!", 2, 2);
        editor->Send(SetStatus, std::to_underlying(Scintilla::Status::Ok));
        editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>(label.c_str()));
        Require(editor->Send(AutoCActive), "open a long candidate for confirmation");
        const bool mouse = action == Action::Select || action == Action::DoubleClick;
        if (mouse) wxYield();
        auto* list = mouse ? wxWindow::FindWindowByName("Completion candidates", editor) : nullptr;
        Require(!mouse || (list && list->IsShown()), "find the active native completion list");
        wxCommandEvent event(action == Action::Select ? wxEVT_LISTBOX : wxEVT_LISTBOX_DCLICK);
        event.SetEventObject(list);
        bool injected;
        {
            const CompletionAllocationFault::ScopedFailure failure(bytes, action == Action::PrepareText ? 1 : 0);
            if (mouse)
                list->GetEventHandler()->ProcessEvent(event);
            else
                editor->Send(AutoCComplete);
            injected = failure.Injected();
        }
        const auto status = editor->Send(GetStatus);
        Require(injected && status == std::to_underlying(Scintilla::Status::BadAlloc) && !editor->Send(AutoCActive),
                "failed confirmation reports the error and closes the list");
        Require(TestEditor::Text(editor) == "qq!" && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "failed confirmation does not apply a fallback replacement");
        TestEditor::RequireSelection(editor, 2, 2, "failed confirmation keeps the original caret");
        editor->Send(SetStatus, std::to_underlying(Scintilla::Status::Ok));
        editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>(label.c_str()));
        editor->Send(AutoCComplete);
        Require(TestEditor::Text(editor) == label + "!", "retry confirms the candidate exactly once");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "qq!" && !editor->Send(CanUndo), "Undo restores the prefix after retry");
    }
    editor->Send(AutoCSetChooseSingle, chooseSingle);
}

void CheckLongQualifiedPrefix(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestSyntax::SelectScheme(frame, "Plain Text", NativeSearch::Command);
    WordCompletionSettings settings;
    settings.completeOption |= WordCompletionOption::OnlyWordsInDocument;
    settings.scanWordsTimeout = 10000; // Allow instrumented builds to exercise every applicable suffix.
    std::string root;
    for (unsigned i = 0; i < 2 * CompletionWordLimit; ++i)
        root += "q-";
    root += "ze";
    std::string text;
    for (int line = 0; line < 8192; ++line)
        text += std::string(127, 'x') + '\n';
    text += "zebra " + root;
    TestEditor::ResetStream(editor, text.c_str(), text.size(), text.size());
    const auto& definition = SyntaxFor(SyntaxLanguage::PlainText);
    const auto start = std::chrono::steady_clock::now();
    CompleteWord(*editor, definition, settings);
    const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start);
    std::println(stderr, "Qualified prefix ({} bytes, {} document bytes): {:.2f} ms", root.size(), text.size(),
                 elapsed.count());
    Require(TestEditor::Text(editor) == text + "bra", "an overlong prefix still retries its short final segment");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == text, "Undo restores the long qualified prefix");
    editor->Send(GotoPos, text.size());
    bool injected;
    {
        // AutoC_AddDocWord reserves two extra bytes for the optional prefix and NUL.
        const CompletionAllocationFault::ScopedFailure failure(root.size() + 2);
        CompleteWord(*editor, definition, settings);
        injected = failure.Injected();
    }
    Require(!injected && TestEditor::Text(editor) == text + "bra",
            "impossible prefixes must not allocate a document search before retrying a shorter suffix");
    const std::string name(CompletionWordLimit, 'z');
    const auto boundary = name + "() " + name;
    TestEditor::ResetStream(editor, boundary.c_str(), boundary.size(), boundary.size());
    CompleteWord(*editor, definition, settings);
    Require(TestEditor::Text(editor) == boundary + "()", "a name at the limit still accepts a call suffix");

    // Exhaust the scan budget during the first document search. The suffix
    // would complete immediately if a retry were granted a fresh budget.
    settings.scanWordsTimeout = WordCompletionLimits::MinScanTimeoutMs;
    const auto qualified = std::string(RootLength, 'q') + "-ze";
    const auto before = "zebra " + qualified;
    TestEditor::ResetStream(editor, before.c_str(), before.size(), before.size());
    {
        CompletionAllocationFault::ScopedFailure delay(qualified.size() + 2);
        delay.InsteadOfThrowing([]() noexcept {
            std::this_thread::sleep_for(std::chrono::milliseconds(WordCompletionLimits::MinScanTimeoutMs));
        });
        CompleteWord(*editor, definition, settings);
        Require(delay.Injected(), "the first search consumes the scan timeout");
    }
    Require(!editor->Send(AutoCActive) && !editor->Send(CanUndo) && TestEditor::Text(editor) == before,
            "an expired document scan cannot restart for a shorter prefix");
    CompleteWord(*editor, definition, settings);
    Require(TestEditor::Text(editor) == before + "bra", "a new completion command gets a fresh scan budget");
}

void CheckAllocationFailures(EditorFrame* frame, bool presented) {
    Require(presented, "native compositor presents the completion allocation fixture");
    TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
    // Keep the original seven native failure stages. Their allocation sizes
    // select known candidate work before the popup's noexcept native callbacks.
    const std::array points{
        FailurePoint{"root buffer", RootLength + 1},
        FailurePoint{"insertion path", 32 * sizeof(void*)},
        FailurePoint{"initial candidate buffer", CandidateBufferAllocationSize(4096)},
        FailurePoint{"candidate buffer growth", CandidateBufferAllocationSize(8192)},
        FailurePoint{"serialized candidates", CandidateCount * (CandidateLength + 1) + 1},
        FailurePoint{"document search buffer", RootLength + 2, true},
        FailurePoint{"active popup root buffer", RootLength + 1, false, true},
    };
    for (const auto& point : points)
        NativeAllocationFailure(frame, point);
}

class CompletionAllocationApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                CheckAllocationFailures(frame, presented);
                CheckConfirmationFailure(frame->Editor());
                CheckLongQualifiedPrefix(frame);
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
wxIMPLEMENT_APP(CompletionAllocationApp);
