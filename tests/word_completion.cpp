#include "syntax_menu_helpers.h"
#include "diagnostics/print.h"
#include "native_completion_helpers.h"
#include "protected_style.h"
#include "document/document_session.h"
#include "file_helpers.h"
#include <print>
#include <wx/vlbox.h>
#include "completion_reference.h"
#include "editor/completion_candidates.h"
#include "completion_behavior_reference.h"
#include "settings/settings_store.h"
#include "syntax/syntax_catalog.h"
#include "SciLexer.h"
#include <ScintillaStructures.h>
#include <array>
#include <string_view>
#ifdef __WXGTK__
#include <gdk/gdkkeysyms.h>
#endif
namespace {
using Scintilla::Message;
void Require(bool value, const char* message) {
    if (!value) throw TestEditor::Failure(message);
}
std::string CurrentCandidate(EditorControl* editor) {
    const auto size = editor->Send(Message::AutoCGetCurrentText);
    std::string word(size + 1, 0);
    editor->Send(Message::AutoCGetCurrentText, 0, reinterpret_cast<intptr_t>(word.data()));
    word.pop_back();
    return word;
}
std::vector<std::string> Candidates(EditorControl* editor) {
    std::vector<std::string> words;
    intptr_t previous = -1;
    while (editor->Send(Message::AutoCActive)) {
        const auto current = editor->Send(Message::AutoCGetCurrent);
        if (current == previous) break;
        previous = current;
        words.push_back(CurrentCandidate(editor));
#ifdef __WXMSW__
        NativeCompletion::Key(editor, VK_DOWN);
#else
        NativeCompletion::Key(editor, GDK_KEY_Down);
#endif
    }
    return words;
}
void FrozenCompletion(EditorFrame* frame, int id) {
    auto* editor = frame->Editor();
    for (const auto& fixture : completionReference) {
        editor->Send(Message::AutoCCancel);
        TestSyntax::SelectScheme(frame,
                                 std::string_view(fixture.language) == "HTML"  ? "Web Source Code"
                                 : std::string_view(fixture.language) == "XML" ? "XML Document"
                                                                               : fixture.language,
                                 NativeSearch::Command);
        const auto length = std::strlen(fixture.before);
        TestEditor::ResetStream(editor, fixture.before, length, length);
        editor->Send(Message::Colourise, 0, -1);
        NativeSearch::Command(frame, id);
        const auto actual = Candidates(editor);
        if (TestEditor::Text(editor) != fixture.after || actual != fixture.items) {
            std::println(stderr, "Fixture {}: {}\nActual text: {}", fixture.language, fixture.before,
                         TestEditor::Text(editor).c_str());
            for (const auto& word : actual)
                std::print(stderr, "[{}] ", word.c_str());
            std::println(stderr, "");
        }
        Require(TestEditor::Text(editor) == fixture.after, "original command bytes");
        Require(actual == fixture.items, "original candidate list and native Down order");
        TestEditor::RequireSelection(editor, fixture.caret, fixture.caret, "original command caret");
        if (fixture.confirmed) {
            editor->Send(Message::AutoCSelect, 0, reinterpret_cast<intptr_t>(fixture.items.front().c_str()));
#ifdef __WXMSW__
            NativeCompletion::Key(editor, VK_RETURN);
#else
            NativeCompletion::Key(editor, GDK_KEY_Return);
#endif
            Require(TestEditor::Text(editor) == fixture.confirmed, "original native Enter confirmation bytes");
            TestEditor::RequireSelection(editor, fixture.confirmedCaret, fixture.confirmedCaret,
                                         "original Enter confirmation caret");
        }
    }
    std::puts("PASS: frozen original candidate lists, case, numbers, CJK, keywords and prefix fallbacks");
}
void RequireDocumentState(EditorControl* editor, const CompletionDocumentState& state) {
    using enum Scintilla::Message;
    Require(TestEditor::Text(editor) == state.text, "original completion document bytes");
    TestEditor::RequireSelection(editor, state.anchor, state.caret, "original completion selection");
    Require(static_cast<bool>(editor->Send(GetModify)) == state.modified &&
                static_cast<bool>(editor->Send(CanUndo)) == state.undo &&
                static_cast<bool>(editor->Send(CanRedo)) == state.redo,
            "original completion save point and history state");
}
void FrozenBehaviors(EditorFrame* frame, SettingsStore& store, int command) {
    auto* editor = frame->Editor();
    for (const auto& ref : completionBehaviors) {
        std::println(stderr, "Reference behavior {}: {}", ref.scheme, ref.before);
        editor->Send(Message::AutoCCancel);
        TestSyntax::SelectScheme(frame, ref.scheme, NativeSearch::Command);
        auto& settings = store.values.completion;
        settings = WordCompletionSettings{};
        settings.completeOption = ref.options;
        settings.ignoreCase = ref.ignoreCase;
        settings.latexInputMethod = ref.latex;
        settings.completeScope = ref.scopes & WordCompletionLimits::ScopeMask;
        settings.scanWordScope = ref.scopes >> WordCompletionLimits::ScanScopeShift;
        TestEditor::ResetStream(editor, ref.before, ref.initialCaret, ref.initialCaret);
        NativeSearch::Command(frame, command);
        RequireDocumentState(editor, ref.command);
        Require(Candidates(editor) == ref.items, "original completion order before paint");
        editor->Send(Message::AutoCCancel);
        TestEditor::ResetStream(editor, ref.before, ref.initialCaret, ref.initialCaret);
        editor->Send(Message::Colourise, 0, -1);
        const auto* focus = wxWindow::FindFocus();
        NativeSearch::Command(frame, command);
        RequireDocumentState(editor, ref.command);
        const auto actual = Candidates(editor);
        if (actual != ref.items) {
            for (const auto& item : actual)
                std::print(stderr, "[{}] ", item.c_str());
            std::println(stderr, "");
        }
        Require(actual == ref.items, "original document and language candidate order");
        if (!ref.items.empty()) {
            editor->Send(Message::AutoCSelect, 0, reinterpret_cast<intptr_t>(ref.items.front().c_str()));
#ifdef __WXMSW__
            NativeCompletion::Key(editor, VK_RETURN);
#else
            NativeCompletion::Key(editor, GDK_KEY_Return);
#endif
        }
        // The original records a replacement even when accepting the exact prefix.
        // In that case confirmation, Undo and Redo must all preserve the pre-confirmation state.
        const bool exact = !ref.items.empty() && std::string_view(ref.command.text) == ref.confirmed.text &&
                           ref.command.caret == ref.confirmed.caret && ref.command.anchor == ref.confirmed.anchor;
        RequireDocumentState(editor, exact ? ref.command : ref.confirmed);
        Require(!editor->Send(Message::AutoCActive), "confirmation closes the candidate list");
        Require(wxWindow::FindFocus() == focus, "native completion preserves editor keyboard focus");
        editor->Send(Message::AutoCCancel);
        editor->Send(Message::Undo);
        RequireDocumentState(editor, exact ? ref.command : ref.undo);
        editor->Send(Message::Redo);
        RequireDocumentState(editor, exact ? ref.command : ref.redo);
    }
    store.values.completion = WordCompletionSettings{};
    std::puts("PASS: original document candidates, language prefixes, bytes, caret, save point, Undo/Redo and focus");
}

void CheckUnpaintedScopes(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
    WordCompletionSettings settings;
    settings.completeScope = WordCompletionScope::Other;
    settings.scanWordScope = WordCompletionScope::Other;
    settings.completeOption = WordCompletionOption::CompleteWord | WordCompletionOption::ScanWordsInDocument |
                              WordCompletionOption::OnlyWordsInDocument;
    struct Scene {
        const char* text;
        intptr_t caret;
        const char* expected;
    };
    constexpr Scene scenes[] = {
        {"alpha\n// al", 11, "alpha\n// al"},
        {"alpha\n\"al", 9, "alpha\n\"al"},
        {"// alpha\nal", 11, "// alpha\nal"},
        {"al\n\"alpha\"", 2, "al\n\"alpha\""},
        {"al\n// alpha\nalpine", 2, "alpine\n// alpha\nalpine"},
        {"al// note\nalpha", 2, "alpha// note\nalpha"},
        {"al/* note */\nalpha", 2, "alpha/* note */\nalpha"},
        {"al\"note\"\nalpha", 2, "alpha\"note\"\nalpha"},
    };
    bool passed = true;
    for (const auto& scene : scenes) {
        editor->Send(AutoCCancel);
        TestEditor::ResetStream(editor, scene.text, scene.caret, scene.caret);
        CompleteWord(*editor, SyntaxFor(SyntaxLanguage::Cpp), settings);
        if (editor->Send(AutoCActive) || TestEditor::Text(editor) != scene.expected) {
            std::println(stderr, "unpainted scope: text=[{}] active={}", TestEditor::Text(editor),
                         editor->Send(AutoCActive));
            passed = false;
        }
    }
    editor->Send(AutoCCancel);
    Require(passed, "completion respects comment and string exclusions on both sides of an unpainted caret");

    settings.completeOption = WordCompletionOption::Default;
    for (const std::string& text : {std::string("/// @par "), std::string("/// \\par ")}) {
        const auto caret = std::ssize(text) - 1;
        TestEditor::ResetStream(editor, text.c_str(), caret, caret);
        CompleteWord(*editor, SyntaxFor(SyntaxLanguage::Cpp), settings);
        Require(!editor->Send(AutoCActive) && TestEditor::Text(editor) == text,
                "disabled comment completion also suppresses special documentation keywords");
    }
    settings.completeOption |= WordCompletionOption::OnlyWordsInDocument;
    settings.completeScope = WordCompletionScope::All;
    for (const auto* suffix : {"// alpha\nalpine", "/* alpha */\nalpine", "\"alpha\"\nalpine"}) {
        const auto text = std::string("al") + suffix;
        TestEditor::ResetStream(editor, text.c_str(), 2, 2);
        CompleteWord(*editor, SyntaxFor(SyntaxLanguage::Cpp), settings);
        Require(!editor->Send(AutoCActive) && TestEditor::Text(editor) == std::string("alpine") + suffix,
                "the token after the caret cannot enable scanning of excluded comments or strings");
    }
    std::string distant = "al\n/*\n";
    for (int line = 0; line < 1024; ++line)
        distant += std::string(80, 'x') + '\n';
    distant += "alpha\n*/\nalpine\n";
    TestEditor::ResetStream(editor, distant.c_str(), 2, 2);
    CompleteWord(*editor, SyntaxFor(SyntaxLanguage::Cpp), settings);
    Require(!editor->Send(AutoCActive) && TestEditor::Text(editor) == "alpine" + distant.substr(2),
            "scan-only exclusions follow block comments across incremental styling chunks");
    editor->SetCompletionSettings(WordCompletionSettings{});
}

void CheckSingleChoiceCalls(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestSyntax::SelectScheme(frame, "Plain Text", NativeSearch::Command);
    WordCompletionSettings settings;
    struct Call {
        const char* before;
        const char* after;
    };
    bool matched = true;
    for (const auto& call :
         {Call{"fo()", "foobar()"}, Call{"fo (x)", "foobar (x)"}, Call{"fo)", "foobar()"}, Call{"fo 1)", "foobar( 1)"},
          Call{"fo 1 + (x))", "foobar( 1 + (x))"}, Call{"fo 1 + (x)", "foobar() 1 + (x)"},
          Call{"outer(fo 1)", "outer(foobar() 1)"}, Call{"outer(fo)", "outer(foobar())"}, Call{"fo", "foobar()"}}) {
        const auto before = std::string("foobar()\n") + call.before;
        const auto after = std::string("foobar()\n") + call.after;
        const auto caret = before.rfind("fo") + 2;
        for (const bool ignoreCase : {false, true}) {
            settings.ignoreCase = ignoreCase;
            TestEditor::ResetStream(editor, before.c_str(), caret, caret);
            CompleteWord(*editor, SyntaxFor(SyntaxLanguage::PlainText), settings);
            if (editor->Send(AutoCActive) || TestEditor::Text(editor) != after) {
                std::println(stderr, "single completion expected [{}] actual [{}]", after, TestEditor::Text(editor));
                matched = false;
            }
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo), "one Undo restores the call");
            editor->Send(Redo);
            if (TestEditor::Text(editor) != after) matched = false;
        }
    }
    Require(matched, "a sole candidate reuses existing call delimiters without consuming the outer call");
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto mode = editor->Send(AutoCGetMulti);
    editor->Send(SetMultipleSelection, 1);
    for (const bool each : {false, true}) {
        editor->Send(AutoCSetMulti, std::to_underlying(each ? Scintilla::MultiAutoComplete::Each
                                                            : Scintilla::MultiAutoComplete::Once));
        for (const bool ignoreCase : {false, true}) {
            settings.ignoreCase = ignoreCase;
            constexpr auto before = "foobar()\nfo 1)";
            TestEditor::ResetStream(editor, before, 0, 0);
            editor->Send(AddSelection, 11, 11);
            if (each) {
                editor->Send(SetSelectionNAnchor, 0, 11);
                editor->Send(SetSelectionNCaret, 0, 11);
            }
            Require(editor->Send(GetSelections) == 2, "two carets before main-only or coincident completion");
            CompleteWord(*editor, SyntaxFor(SyntaxLanguage::PlainText), settings);
            const auto check = [&] {
                Require(TestEditor::Text(editor) == "foobar()\nfoobar( 1)" && editor->Send(GetSelections) == 1 &&
                            editor->Send(GetCurrentPos) == 16,
                        "a discarded caret cannot prevent reuse of the closing parenthesis");
            };
            check();
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetSelectionNCaret, 0) == (each ? 11 : 0) && editor->Send(GetCurrentPos) == 11,
                    "Undo restores the main prefix and the discarded caret");
            editor->Send(Redo);
            check();
        }
    }
    editor->Send(AutoCSetMulti, std::to_underlying(Scintilla::MultiAutoComplete::Each));
    editor->Send(AutoCSetChooseSingle, 1);
    struct Calls {
        const char* before;
        intptr_t first, second;
        const char* after;
        intptr_t firstEnd, secondEnd;
    };
    for (const auto& calls : {Calls{"fo (x)\nfo", 2, 9, "foobar (x)\nfoobar()", 6, 19},
                              Calls{"fo 1)\nouter(fo)", 2, 14, "foobar( 1)\nouter(foobar())", 7, 25},
                              Calls{"fo)\nfo", 2, 6, "foobar()\nfoobar()", 7, 17},
                              Calls{"foobar(x)\nfoobar", 6, 16, "foobar(x)\nfoobar()", 6, 18}}) {
        for (const bool reverse : {false, true}) {
            for (const bool ignoreCase : {false, true}) {
                const auto first = reverse ? calls.second : calls.first;
                const auto second = reverse ? calls.first : calls.second;
                TestEditor::ResetStream(editor, calls.before, first, first);
                editor->Send(AddSelection, second, second);
                editor->Send(AutoCSetIgnoreCase, ignoreCase);
                // Fix the choice so scanning a second call cannot open a list.
                InsertSingleCompletion(*editor, "foobar()", std::string_view(calls.before, calls.first));
                const auto check = [&] {
                    Require(TestEditor::Text(editor) == calls.after && editor->Send(GetSelections) == 2 &&
                                editor->Send(GetCurrentPos) == (reverse ? calls.firstEnd : calls.secondEnd) &&
                                editor->Send(GetSelectionNCaret, 0) == (reverse ? calls.secondEnd : calls.firstEnd),
                            "Each reuses only the delimiters at its own destination");
                };
                check();
                editor->Send(Undo);
                Require(TestEditor::Text(editor) == calls.before && !editor->Send(CanUndo) &&
                            editor->Send(GetSelections) == 2 && editor->Send(GetSelectionNCaret, 0) == first &&
                            editor->Send(GetCurrentPos) == second,
                        "Undo restores the two original call prefixes");
                editor->Send(Redo);
                check();
            }
        }
    }
    editor->Send(AutoCSetMulti, mode);
    editor->Send(SetMultipleSelection, multiple);
    editor->SetCompletionSettings(WordCompletionSettings{});
}

void CheckExactWord(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestSyntax::SelectScheme(frame, "Plain Text", NativeSearch::Command);
    const std::string before = "alpha alphabet\nalpha";
    const auto caret = static_cast<intptr_t>(before.size());
    TestEditor::ResetStream(editor, before.c_str(), caret, caret);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
    editor->Send(SetSel, caret, caret);
    CompleteWord(*editor, SyntaxFor(SyntaxLanguage::PlainText), WordCompletionSettings{});
    Require(editor->Send(AutoCActive) && CurrentCandidate(editor) == "alpha",
            "the popup offers an exact word alongside its longer alternative");
    Require(editor->Send(CanRedo), "an exact completion has a pending Redo");
    editor->Send(AutoCComplete);
    TestEditor::RequireSelection(editor, caret, caret, "confirming an exact word leaves the caret in place");
    Require(TestEditor::Text(editor) == before && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                editor->Send(CanRedo) && !editor->Send(AutoCActive),
            "confirming an exact word keeps the save point and pending Redo");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == before + "!", "the edit preceding exact completion can still be redone");
}

void CheckCompletedCalls(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestSyntax::SelectScheme(frame, "Plain Text", NativeSearch::Command);
    WordCompletionSettings settings;
    const std::string existing = "foobar()\nfoobar(x)";
    const auto caret = static_cast<intptr_t>(existing.rfind('('));
    settings.ignoreCase = true;
    for (const bool direct : {true, false}) {
        TestEditor::ResetStream(editor, existing.c_str(), caret, caret);
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        editor->Send(SetSel, caret, caret);
        Require(editor->Send(CanRedo), "an already complete call has a pending Redo");
        CompleteWord(*editor, SyntaxFor(SyntaxLanguage::PlainText), settings, direct);
        if (!direct) {
            Require(editor->Send(AutoCActive), "a complete call still offers popup confirmation");
            editor->Send(AutoCComplete);
        }
        Require(TestEditor::Text(editor) == existing && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                    editor->Send(CanRedo) && !editor->Send(AutoCActive),
                "an already complete call preserves the save point and Redo");
        const auto expectedCaret = direct ? caret : caret + 1;
        TestEditor::RequireSelection(editor, expectedCaret, expectedCaret, "only popup confirmation enters the call");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == existing + "!", "the original pending edit can still be redone");
        TestEditor::ResetStream(editor, "FooBar()\nfoobar(x)", caret, caret);
        CompleteWord(*editor, SyntaxFor(SyntaxLanguage::PlainText), settings, direct);
        if (!direct) editor->Send(AutoCComplete);
        Require(TestEditor::Text(editor) == "FooBar()\nFooBar(x)", "case-only changes still apply to a complete call");
    }
    editor->SetCompletionSettings(WordCompletionSettings{});
}

void CheckKeywordSpacing(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestSyntax::SelectScheme(frame, "Plain Text", NativeSearch::Command);
    WordCompletionSettings settings;
    bool matched = true;
    settings.completeOption |= WordCompletionOption::OnlyWordsInDocument;
    for (const bool direct : {false, true}) {
        for (const auto* gap : {"", " ", "  ", "\t"}) {
            const std::string prefix = "if (ready) {} i";
            const auto before = prefix + gap + "(ok)";
            const auto expected = prefix + "f" + (*gap ? gap : " ") + "(ok)";
            TestEditor::ResetStream(editor, before.c_str(), prefix.size(), prefix.size());
            CompleteWord(*editor, SyntaxFor(SyntaxLanguage::PlainText), settings, direct);
            if (!direct) {
                Require(editor->Send(AutoCActive), "a function keyword can be confirmed from the list");
                editor->Send(AutoCComplete);
            }
            if (TestEditor::Text(editor) != expected) {
                std::println(stderr, "direct={} expected=[{}] actual=[{}]", direct, expected, TestEditor::Text(editor));
                matched = false;
            } else if (!direct) {
                const auto inside = static_cast<intptr_t>(expected.rfind('(') + 1);
                TestEditor::RequireSelection(editor, inside, inside, "confirmation moves inside the existing call");
            }
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo), "one Undo restores spacing");
        }
    }
    Require(matched, "completion reuses existing spaces and tabs before a keyword's opening parenthesis");
    editor->SetCompletionSettings(WordCompletionSettings{});
}

void CheckStaleCompletion(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestSyntax::SelectScheme(frame, "Plain Text", NativeSearch::Command);
    const auto complete = [&] {
        CompleteWord(*editor, SyntaxFor(SyntaxLanguage::PlainText), WordCompletionSettings{});
    };
    for (const std::string suffix : {" keep", "\tkeep", "!", "other"}) {
        const std::string prefix = "alpha alpine al";
        const auto text = prefix + suffix;
        TestEditor::ResetStream(editor, text.c_str(), prefix.size(), prefix.size());
        complete();
        Require(editor->Send(AutoCActive), "offer words before an existing suffix");
        editor->Send(SetSel, text.size(), text.size());
        editor->Send(AutoCComplete);
        Require(TestEditor::Text(editor) == text && !editor->Send(CanUndo) && !editor->Send(AutoCActive),
                "moving across existing text does not extend the completion prefix");
    }
    for (const std::string separator : {" ", "\n", "\r", "\r\n"}) {
        const auto text = "alpha alpine al" + separator + "keep";
        const auto start = static_cast<intptr_t>(text.find(separator + "keep"));
        const auto end = static_cast<intptr_t>(text.size());
        TestEditor::ResetStream(editor, text.c_str(), start, start);
        complete();
        Require(editor->Send(AutoCActive) && CurrentCandidate(editor) == "alpha", "offer two completions for al");
        editor->Send(SetSel, end, end);
        Require(editor->Send(AutoCActive), "programmatic caret movement leaves the word popup active");
        if (separator == " ")
            complete();
        else
            editor->Send(AutoCComplete);
        Require(!editor->Send(AutoCActive) && TestEditor::Text(editor) == text && !editor->Send(CanUndo) &&
                    editor->Send(GetCurrentPos) == end && editor->Send(GetAnchor) == end,
                "a stale completion must not replace the next row or survive an unsuccessful retry");
    }
}

void CheckSplitPrefix(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestSyntax::SelectScheme(frame, "Plain Text", NativeSearch::Command);
    WordCompletionSettings settings;
    for (const bool ignoreCase : {false, true}) {
        settings.ignoreCase = ignoreCase;
        for (const std::string unit : {"é", "中", "😀"}) {
            const auto text = "ab" + unit + "xyz ab" + unit;
            const auto start = static_cast<intptr_t>(text.size() - unit.size());
            for (intptr_t caret = start + 1; caret < static_cast<intptr_t>(text.size()); ++caret) {
                TestEditor::ResetStream(editor, text.c_str(), caret, caret);
                CompleteWord(*editor, SyntaxFor(SyntaxLanguage::PlainText), settings);
                Require(TestEditor::Text(editor) == text && !editor->Send(CanUndo) && !editor->Send(AutoCActive) &&
                            editor->Send(GetCurrentPos) == caret && editor->Send(GetAnchor) == caret,
                        "manual completion cannot complete a prefix ending inside a character");
            }
        }
    }
    editor->SetCompletionSettings(WordCompletionSettings{});
}
void CheckVirtualPrefix(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto options = editor->Send(GetVirtualSpaceOptions);
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    const auto choose = editor->Send(AutoCGetChooseSingle);
    constexpr intptr_t columns = 3;
    WordCompletionSettings settings;
    bool intact = true;
    enum class Action { Collect, Confirm, Direct };
    for (const auto action : {Action::Collect, Action::Confirm, Action::Direct}) {
        for (const std::string& input : {std::string("alpha al"), std::string("alpha alpine al")}) {
            const auto end = std::ssize(input);
            TestEditor::ResetStream(editor, input.c_str(), end, end);
            if (action == Action::Confirm) {
                CompleteWord(*editor, SyntaxFor(SyntaxLanguage::PlainText), settings, false);
                Require(editor->Send(AutoCActive), "open completion before moving into virtual space");
            }
            editor->Send(SetSelectionNAnchorVirtualSpace, 0, columns);
            editor->Send(SetSelectionNCaretVirtualSpace, 0, columns);
            if (action == Action::Confirm) {
                editor->Send(AutoCComplete);
            } else if (action == Action::Direct) {
                editor->Send(AutoCSetChooseSingle, 1);
                editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha"));
            } else {
                CompleteWord(*editor, SyntaxFor(SyntaxLanguage::PlainText), settings);
            }
            if (editor->Send(AutoCActive) || TestEditor::Text(editor) != input || editor->Send(CanUndo) ||
                editor->Send(GetCurrentPos) != end || editor->Send(GetSelectionNCaretVirtualSpace, 0) != columns ||
                editor->Send(GetSelectionNAnchorVirtualSpace, 0) != columns) {
                std::println(stderr, "virtual prefix action {} on [{}] left [{}], popup={}", static_cast<int>(action),
                             input, TestEditor::Text(editor), editor->Send(AutoCActive));
                intact = false;
            }
        }
    }
    editor->Send(AutoCSetChooseSingle, choose);
    editor->Send(SetVirtualSpaceOptions, options);
    Require(intact, "completion cannot reach back across virtual space to edit the word at the line end");
}
void CheckProtectedSingleChoice(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestSyntax::SelectScheme(frame, "Plain Text", NativeSearch::Command);
    TestEditor::ProtectedStyle style(editor);
    WordCompletionSettings settings;
    const auto complete = [&] { CompleteWord(*editor, SyntaxFor(SyntaxLanguage::PlainText), settings); };
    bool intact = true;
    for (const bool replace : {false, true}) {
        settings.ignoreCase = replace;
        const char* text = replace ? "Alpha al!" : "alpha al!";
        TestEditor::ResetStream(editor, text, 8, 8);
        if (replace) {
            style.Protect(6);
        } else {
            style.Protect(7);
            style.Protect(8);
        }
        complete();
        if (TestEditor::Text(editor) != text || editor->Send(CanUndo) || editor->Send(GetModify) ||
            editor->Send(AutoCActive) || editor->Send(GetCurrentPos) != 8 || editor->Send(GetAnchor) != 8) {
            std::println(stderr, "protected single choice: replace={} actual=[{}]", replace, TestEditor::Text(editor));
            intact = false;
        }
        TestEditor::ResetStream(editor, text, 8, 8);
        style.Protect(8);
        complete();
        Require(TestEditor::Text(editor) == (replace ? "Alpha Alpha!" : "alpha alpha!"),
                "single completion beside a protected suffix is allowed");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == text && !editor->Send(CanUndo), "one Undo restores the original word");
    }
    Require(intact, "single-candidate completion respects both insertion and replacement protection");
    settings.ignoreCase = false;
    TestEditor::ResetStream(editor, "alpha al", 8, 8);
    style.Protect(7);
    complete();
    Require(TestEditor::Text(editor) == "alpha alpha" && editor->Send(GetStyleIndexAt, 7) == style.locked,
            "case-sensitive completion can append to a protected prefix without replacing it");
    editor->SetCompletionSettings(WordCompletionSettings{});
}

void CheckVirtualChoice(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto options = editor->Send(GetVirtualSpaceOptions);
    const auto tabs = editor->Send(GetUseTabs);
    const auto width = editor->Send(GetTabWidth);
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    editor->Send(SetUseTabs, 1);
    editor->Send(SetTabWidth, 4);
    for (const bool reverse : {false, true}) {
        constexpr auto original = "a\r  \nb\r   \nc";
        TestEditor::ResetStream(editor, original, 4, 4);
        const int left = reverse ? 1 : 0;
        const int right = 1 - left;
        for (int i = 0; i < 3; ++i) {
            const auto pos = i == 2 ? 10 : 4;
            const auto space = i == right ? 3 : 1;
            if (i) editor->Send(AddSelection, pos, pos);
            editor->Send(SetSelectionNAnchorVirtualSpace, i, space);
            editor->Send(SetSelectionNCaretVirtualSpace, i, space);
        }
        const auto marker = editor->Send(MarkerAdd, 3, 0);
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "a\r   X  X\nb\r\tX\nc" && editor->Send(GetSelections) == 3 &&
                        editor->Send(GetSelectionNCaret, left) == 6 && editor->Send(GetSelectionNCaret, right) == 9 &&
                        editor->Send(GetCurrentPos) == 14,
                    "prefix-free completion inserts once at each requested virtual column");
            Require(editor->Send(MarkerLineFromHandle, marker) == 3,
                    "completing a virtual column retains the original row's bookmark");
        };
        editor->Send(AutoCShow, 0, reinterpret_cast<intptr_t>("X"));
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == original && !editor->Send(CanUndo) && editor->Send(GetSelections) == 3 &&
                    editor->Send(GetSelectionNCaretVirtualSpace, left) == 1 &&
                    editor->Send(GetSelectionNCaretVirtualSpace, right) == 3 &&
                    editor->Send(GetSelectionNCaretVirtualSpace, 2) == 1,
                "one Undo restores the virtual columns before completion");
        editor->Send(Redo);
        check();
        editor->Send(MarkerDeleteHandle, marker);
    }
    bool matched = true;
    for (const bool reverse : {false, true}) {
        for (const bool virtualOnly : {false, true}) {
            constexpr auto original = "ab\r  \nx";
            const auto left = virtualOnly ? 2 : 1;
            const auto leftSpace = virtualOnly ? 1 : 0;
            const auto anchorSpace = reverse ? 3 : leftSpace;
            const auto caretSpace = reverse ? leftSpace : 3;
            TestEditor::ResetStream(editor, original, reverse ? 2 : left, reverse ? left : 2);
            editor->Send(SetSelectionNAnchorVirtualSpace, 0, anchorSpace);
            editor->Send(SetSelectionNCaretVirtualSpace, 0, caretSpace);
            editor->Send(AddSelection, 5, 5);
            editor->Send(SetSelectionNAnchorVirtualSpace, 1, 3);
            editor->Send(SetSelectionNCaretVirtualSpace, 1, 3);
            const auto marker = editor->Send(MarkerAdd, 1, 0);
            editor->Send(AutoCShow, 0, reinterpret_cast<intptr_t>("X"));
            const auto completed = [&] {
                return TestEditor::Text(editor) == (virtualOnly ? "ab X\r\t X\nx" : "aXb\r\t X\nx") &&
                       editor->Send(GetSelectionNCaret, 0) == (virtualOnly ? 4 : 2) &&
                       editor->Send(GetCurrentPos) == (virtualOnly ? 8 : 7) &&
                       editor->Send(MarkerLineFromHandle, marker) == 1;
            };
            if (!completed()) {
                std::println(stderr, "each reverse={} virtualOnly={} got [{}], marker={}", reverse, virtualOnly,
                             TestEditor::Text(editor), editor->Send(MarkerLineFromHandle, marker));
                matched = false;
            }
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == original && !editor->Send(CanUndo) &&
                        editor->Send(GetSelectionNAnchorVirtualSpace, 0) == anchorSpace &&
                        editor->Send(GetSelectionNCaretVirtualSpace, 0) == caretSpace,
                    "Undo restores both ends of the original virtual range");
            editor->Send(Redo);
            if (!completed()) matched = false;
            editor->Send(MarkerDeleteHandle, marker);
        }
    }
    Require(matched, "Each uses the same start column in both directions and preserves the other row's bookmark");
    for (const bool reverse : {false, true}) {
        constexpr auto original = "al\nXY\nal";
        TestEditor::ResetStream(editor, original, reverse ? 5 : 2, reverse ? 2 : 5);
        editor->Send(reverse ? SetSelectionNCaretVirtualSpace : SetSelectionNAnchorVirtualSpace, 0, 3);
        editor->Send(AddSelection, 8, 8);
        editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha"));
        Require(TestEditor::Text(editor) == original && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2,
                "Each cannot replace a physical prefix before a virtual range start");
    }
    editor->Send(SetTabWidth, width);
    editor->Send(SetUseTabs, tabs);
    editor->Send(SetVirtualSpaceOptions, options);
}

void CheckColumnChoice(EditorControl* editor) {
    using enum Scintilla::Message;
    for (const bool reverse : {false, true}) {
        for (const bool replace : {false, true}) {
            TestEditor::ResetStream(editor, "al\nal", 0, 0);
            editor->Send(SetRectangularSelectionAnchor, reverse ? 5 : 2);
            editor->Send(SetRectangularSelectionCaret, reverse ? 2 : 5);
            editor->Send(AutoCSetIgnoreCase, replace);
            const auto original = [&] {
                Require(TestEditor::Text(editor) == "al\nal" && !editor->Send(CanUndo) &&
                            editor->Send(SelectionIsRectangle) && editor->Send(GetSelections) == 2,
                        "completion starts and undoes with the original column");
                TestEditor::RequireSelection(editor, reverse ? 5 : 2, reverse ? 2 : 5, "original completion corners");
            };
            const auto completed = [&] {
                Require(TestEditor::Text(editor) == "alpha\nalpha" && editor->Send(GetSelections) == 2 &&
                            editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Thin) &&
                            editor->Send(GetSelectionEmpty),
                        "single-choice completion retains two aligned column carets");
                TestEditor::RequireSelection(editor, reverse ? 11 : 5, reverse ? 5 : 11,
                                             "completion corners follow the ends of both inserted labels");
            };
            original();
            editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha"));
            completed();
            editor->Send(Undo);
            original();
            editor->Send(Redo);
            completed();
        }
    }
}

void CheckDirectSingleChoice(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestEditor::ProtectedStyle style(editor);
    const auto choose = editor->Send(AutoCGetChooseSingle);
    const auto ignoreCase = editor->Send(AutoCGetIgnoreCase);
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto mode = editor->Send(AutoCGetMulti);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(AutoCSetChooseSingle, 1);
    bool intact = true;
    for (const bool each : {false, true}) {
        editor->Send(AutoCSetMulti, std::to_underlying(each ? Scintilla::MultiAutoComplete::Each
                                                            : Scintilla::MultiAutoComplete::Once));
        const auto check = [&](const char* input, int caret, int protect, bool replace, const char* label = "alpha") {
            TestEditor::ResetStream(editor, input, caret, caret);
            if (each) editor->Send(AddSelection, editor->Send(GetLength), editor->Send(GetLength));
            if (protect >= 0) {
                style.Protect(protect);
                if (!replace) style.Protect(protect + 1);
            }
            editor->Send(AutoCSetIgnoreCase, replace);
            editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>(label));
            if (TestEditor::Text(editor) != input || editor->Send(CanUndo) || editor->Send(GetModify) ||
                editor->Send(AutoCActive) || editor->Send(GetSelections) != (each ? 2 : 1) ||
                editor->Send(GetSelectionNCaret, 0) != caret) {
                std::println(stderr, "direct completion changed [{}] at {} (each={}, replace={})", input, caret, each,
                             replace);
                intact = false;
            }
        };
        check("al! al", 2, 0, true);
        check("al! al", 2, 1, false);
        check("中 al", 3, -1, true);
        check("xx中 al", 3, -1, false);
        check("al al", 2, -1, false, "a");
        check("al al", 2, -1, false, "中");
        check("x\r\na al", 4, -1, true);
        check("x\na al", 3, -1, true);
        TestEditor::ResetStream(editor, "al al", 2, 2);
        if (each) editor->Send(AddSelection, 5, 5);
        editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha"));
        Require(TestEditor::Text(editor) == (each ? "alpha alpha" : "alpha al"),
                "direct completion still inserts at every requested writable prefix");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "al al" && !editor->Send(CanUndo), "undo direct completion once");
        editor->Send(AutoCSetIgnoreCase, 1);
        TestEditor::ResetStream(editor, "AL", 2, 2);
        const auto only = editor->Send(MarkerAdd, 0, 0);
        editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha"));
        const auto checkOnly = [&] {
            Require(TestEditor::Text(editor) == "alpha" && editor->Send(GetCurrentPos) == 5 &&
                        editor->Send(MarkerLineFromHandle, only) == 0,
                    "completing a whole-document prefix retains the only row's bookmark");
        };
        checkOnly();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "AL" && !editor->Send(CanUndo) && editor->Send(GetCurrentPos) == 2 &&
                    editor->Send(MarkerLineFromHandle, only) == 0,
                "undo restores the bookmarked single prefix");
        editor->Send(Redo);
        checkOnly();
        editor->Send(MarkerDeleteHandle, only);
        constexpr auto before = "a\ral\nb\rAL\nc";
        TestEditor::ResetStream(editor, before, 9, 9);
        if (each) editor->Send(AddSelection, 4, 4);
        const auto first = editor->Send(MarkerAdd, 1, 0);
        const auto last = editor->Send(MarkerAdd, 3, 0);
        const auto checkMarkers = [&] {
            Require(editor->Send(MarkerLineFromHandle, first) == 1 && editor->Send(MarkerLineFromHandle, last) == 3,
                    "single-choice completion preserves the bookmarked prefix rows");
        };
        const auto checkCompletion = [&] {
            Require(TestEditor::Text(editor) == (each ? "a\ralpha\nb\ralpha\nc" : "a\ral\nb\ralpha\nc") &&
                        editor->Send(GetSelectionNCaret, 0) == (each ? 15 : 12) &&
                        editor->Send(GetCurrentPos) == (each ? 7 : 12),
                    "each completed prefix ends at its own caret before LF");
            checkMarkers();
        };
        editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha"));
        checkCompletion();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo) &&
                    editor->Send(GetCurrentPos) == (each ? 4 : 9),
                "Undo restores the original prefixes and main caret");
        checkMarkers();
        editor->Send(Redo);
        checkCompletion();
        editor->Send(MarkerDeleteHandle, first);
        editor->Send(MarkerDeleteHandle, last);
        TestEditor::ResetStream(editor, "al al", 2, 2);
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        editor->Send(SetSel, 2, 2);
        if (each) editor->Send(AddSelection, 5, 5);
        Require(editor->Send(CanRedo), "direct completion starts with pending Redo");
        editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("al"));
        if (editor->Send(GetModify) || editor->Send(CanUndo) || !editor->Send(CanRedo) || editor->Send(AutoCActive) ||
            editor->Send(GetSelections) != (each ? 2 : 1) || editor->Send(GetCurrentPos) != (each ? 5 : 2)) {
            std::println(stderr, "exact direct completion changed history or carets (each={})", each);
            intact = false;
        }
        editor->Send(Redo);
        if (TestEditor::Text(editor) != "al al!") intact = false;
    }
    editor->Send(AutoCSetMulti, std::to_underlying(Scintilla::MultiAutoComplete::Each));
    for (const bool replace : {false, true}) {
        editor->Send(AutoCSetIgnoreCase, replace);
        for (const bool column : {false, true}) {
            constexpr auto input = "alXY\nalXY";
            TestEditor::ResetStream(editor, input, 2, 4);
            if (column) {
                editor->Send(SetRectangularSelectionAnchor, 2);
                editor->Send(SetRectangularSelectionCaret, 9);
            } else {
                editor->Send(AddSelection, 7, 9);
            }
            style.Protect(8);
            editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha"));
            Require(TestEditor::Text(editor) == input && !editor->Send(CanUndo) && !editor->Send(GetModify) &&
                        editor->Send(GetSelections) == 2 && bool(editor->Send(SelectionIsRectangle)) == column &&
                        editor->Send(GetSelectionNStart, 0) == 2 && editor->Send(GetSelectionNEnd, 0) == 4 &&
                        editor->Send(GetSelectionNStart, 1) == 7 && editor->Send(GetSelectionNEnd, 1) == 9,
                    "a protected selection prevents partial completion even when both prefixes are writable");
        }
    }
    editor->Send(AutoCSetIgnoreCase, 1);
    CheckVirtualChoice(editor);
    CheckColumnChoice(editor);
    for (const bool replace : {false, true}) {
        editor->Send(AutoCSetIgnoreCase, replace);
        for (const int entered : {0, 2}) {
            TestEditor::ResetStream(editor, "al al!", 2, 2);
            editor->Send(AddSelection, 5, 5);
            editor->Send(AddSelection, 6, 6);
            editor->Send(SetSelectionNAnchor, 2, 2);
            editor->Send(SetSelectionNCaret, 2, 2);
            Require(editor->Send(GetSelections) == 3 && editor->Send(GetMainSelection) == 2,
                    "the main completion caret coincides with the first caret");
            editor->Send(AutoCShow, entered, reinterpret_cast<intptr_t>(entered ? "alpha" : "pha"));
            const auto check = [&] {
                Require(TestEditor::Text(editor) == "alpha alpha!" && editor->Send(GetSelections) == 2 &&
                            editor->Send(GetCurrentPos) == 5 && editor->Send(GetSelectionNCaret, 1) == 11,
                        "each distinct completion destination receives the candidate once");
            };
            check();
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "al al!" && !editor->Send(CanUndo) &&
                        editor->Send(GetSelections) == 3 && editor->Send(GetMainSelection) == 2 &&
                        editor->Send(GetCurrentPos) == 2,
                    "Undo restores all original completion carets");
            editor->Send(Redo);
            check();
        }
    }
    TestEditor::ResetStream(editor, "AL al", 2, 2);
    editor->Send(AddSelection, 5, 5);
    editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("al"));
    Require(TestEditor::Text(editor) == "al al", "an exact main prefix still allows a secondary case change");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "AL al" && !editor->Send(CanUndo), "undo the secondary case change");
    for (const bool reverse : {false, true}) {
        for (const bool overlap : {false, true}) {
            const auto input = overlap ? "Xaaa!" : "Xaaaa!";
            const int left = 3;
            const int right = overlap ? 4 : 5;
            const int first = reverse ? right : left;
            const int second = reverse ? left : right;
            TestEditor::ResetStream(editor, input, first, first);
            editor->Send(AddSelection, second, second);
            editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("aa中"));
            if (overlap) {
                if (TestEditor::Text(editor) != input || editor->Send(CanUndo) || editor->Send(GetModify) ||
                    editor->Send(GetSelections) != 2 || editor->Send(GetSelectionNCaret, 0) != first ||
                    editor->Send(GetCurrentPos) != second) {
                    std::println(stderr, "overlapping completion changed the document (reverse={}, bytes={})", reverse,
                                 editor->Send(GetLength));
                    intact = false;
                }
            } else {
                Require(TestEditor::Text(editor) == "Xaa中aa中!", "adjacent prefixes can both be completed");
                editor->Send(Undo);
                Require(TestEditor::Text(editor) == input && !editor->Send(CanUndo), "undo both adjacent completions");
            }
        }
    }
    editor->Send(AutoCSetMulti, mode);
    editor->Send(SetMultipleSelection, multiple);
    editor->Send(AutoCSetIgnoreCase, ignoreCase);
    editor->Send(AutoCSetChooseSingle, choose);
    Require(intact, "direct completion validates each prefix before inserting a single candidate");
}

void CheckDocumentOnlyRetry(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestSyntax::SelectScheme(frame, "CSS Style Sheet", NativeSearch::Command);
    WordCompletionSettings settings;
    settings.completeOption |= WordCompletionOption::OnlyWordsInDocument;
    const auto complete = [&](const std::string& text) {
        editor->Send(AutoCCancel);
        TestEditor::ResetStream(editor, text.c_str(), text.size(), text.size());
        CompleteWord(*editor, SyntaxFor(SyntaxLanguage::Css), settings);
    };
    for (const std::string prefix : {"site-backgro", "site-user-backgro"}) {
        complete(prefix);
        Require(!editor->Send(AutoCActive) && TestEditor::Text(editor) == prefix,
                "document-only completion cannot add CSS keywords after retrying a suffix");
        const auto text = "backgroup " + prefix;
        complete(text);
        Require(!editor->Send(AutoCActive) && TestEditor::Text(editor) == text + "up",
                "a document-only retry still completes the suffix from document words");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == text, "Undo restores the original qualified prefix");
    }
    settings.completeOption &= ~WordCompletionOption::OnlyWordsInDocument;
    complete("site-backgro");
    Require(editor->Send(AutoCActive), "ordinary suffix retries still offer CSS keywords");
    editor->Send(AutoCCancel);
    editor->SetCompletionSettings(WordCompletionSettings{});
}

void CheckFollowingMacros(EditorFrame* frame) {
    auto* editor = frame->Editor();
    WordCompletionSettings settings;
    settings.completeOption = WordCompletionOption::ScanWordsInDocument | WordCompletionOption::OnlyWordsInDocument;
    TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
    TestEditor::ResetStream(editor, "Thi\n#define Thing (x)", 3, 3);
    CompleteWord(*editor, SyntaxFor(SyntaxLanguage::Cpp), settings);
    Require(TestEditor::Text(editor) == "Thing\n#define Thing (x)",
            "a later object-like macro does not add function parentheses");
    TestSyntax::SelectScheme(frame, "Rust", NativeSearch::Command);
    TestEditor::ResetStream(editor, "us\nuser!=other;", 2, 2);
    CompleteWord(*editor, SyntaxFor(SyntaxLanguage::Rust), settings);
    Require(TestEditor::Text(editor) == "user!\nuser!=other;",
            "a later Rust macro keeps its original lexer-dependent suffix");
    editor->SetCompletionSettings(WordCompletionSettings{});
}

#ifdef __WXMSW__
void NativeDocumentCompletion(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    DocumentSession document(editor);
    const auto path = TestFiles::TemporaryDirectory("gbk-completion.txt");
    TestFiles::WriteBytes(path, "seed");
    const EncodingChoice gbk(FileEncoding::Gbk, false, true);
    Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path), gbk}).status == OpenStatus::Opened,
            "open a native GBK document for completion");
    WordCompletionSettings settings;
    settings.completeOption = WordCompletionOption::CompleteWord | WordCompletionOption::ScanWordsInDocument |
                              WordCompletionOption::OnlyWordsInDocument;
    bool passed = true;
    for (bool nativePrefix : {false, true}) {
        // C3 A9 is 茅 in GBK but é in UTF-8. A regular é is A8 A6 in this file.
        const std::string input = nativePrefix ? "ab\xa8\xa6xyz ab\xc3\n\xa9" : "ab\xc3\n\xa9 ab";
        TestFiles::WriteBytes(path, input);
        Require(document.Load(DocumentLoad::ReloadLargeFileMode{}).status == OpenStatus::Opened,
                "load isolated GBK bytes for completion");
        editor.Send(DeleteRange, editor.Send(GetLineEndPosition, 0), 1);
        const auto before = TestEditor::Text(&editor);
        const auto raw = editor.RawNativeBytes();
        Require(before == (nativePrefix ? "abéxyz abé" : "abé ab") && !raw->empty(), "join native C3 A9");
        editor.Send(GotoPos, editor.Send(GetLength));
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        CompleteWord(editor, SyntaxFor(SyntaxLanguage::PlainText), settings);
        const auto expected = nativePrefix ? before : before + "茅";
        const auto saved = nativePrefix ? "ab\xa8\xa6xyz ab\xc3\xa9" : "ab\xc3\xa9 ab\xc3\xa9";
        if (document.Save().status != SaveStatus::Saved || TestFiles::Bytes(path) != saved ||
            TestEditor::Text(&editor) != expected || *editor.RawNativeBytes() != *raw) {
            std::println(stderr, "native prefix={} actual={} expected={}", nativePrefix, TestEditor::Text(&editor),
                         expected);
            passed = false;
        }
        if (nativePrefix) {
            Require(!editor.Send(CanUndo) && !editor.Send(AutoCActive), "leave a native prefix untouched");
        } else {
            editor.Send(Undo);
            Require(TestEditor::Text(&editor) == before && *editor.RawNativeBytes() == *raw && !editor.Send(CanUndo),
                    "Undo restores the native candidate and typed prefix");
        }
    }
    Require(passed, "completion must distinguish native GBK bytes from identical UTF-8");

    const auto checkAsciiTrail = [&](bool candidate, bool deleteLead) {
        // The apparent 'a' belongs to GBK 81 61 until the first byte is deleted.
        const intptr_t lead = candidate ? 0 : 6;
        NativeTextCopy text{candidate ? "\x81"
                                        "alpha al"
                                      : "alpha \x81"
                                        "al",
                            {{lead, lead + 2}}};
        editor.PrepareHexReplacement(text);
        editor.Send(TargetWholeDocument);
        editor.ReplaceTargetWithNativeBytes(text.bytes, text.raw);
        if (deleteLead) editor.Send(DeleteRange, lead, 1);
        editor.Send(GotoPos, editor.Send(GetLength));
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        const auto before = TestEditor::Text(&editor);
        const auto raw = editor.RawNativeBytes();
        if (!candidate && !deleteLead) {
            editor.Send(AutoCSetChooseSingle, 0);
            editor.Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha"));
            Require(!editor.Send(AutoCActive), "do not offer a prefix starting on a GBK trail byte");
            // Confirmation must also reject a stale range independently of the opening check.
            Scintilla::NotificationData notification{};
            notification.listCompletionMethod = Scintilla::CompletionMethods::Command;
            notification.position = lead + 1;
            notification.text = "alpha";
            AcceptWordCompletion(editor, editor.GetCompletionSettings(), notification);
            Require(!editor.Send(AutoCActive) && TestEditor::Text(&editor) == before &&
                        *editor.RawNativeBytes() == *raw && !editor.Send(CanUndo) && !editor.Send(GetModify),
                    "a completion prefix cannot consume the lead byte before it");
            editor.Send(AutoCSetChooseSingle, 1);
            editor.Send(AutoCSetIgnoreCase, 1);
            editor.Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha"));
            Require(!editor.Send(AutoCActive) && TestEditor::Text(&editor) == before &&
                        *editor.RawNativeBytes() == *raw && !editor.Send(CanUndo) && !editor.Send(GetModify),
                    "direct completion cannot replace a prefix starting on a GBK trail byte");
        }
        CompleteWord(editor, SyntaxFor(SyntaxLanguage::PlainText), settings);
        const auto expected = deleteLead ? "alpha alpha" : before;
        if (TestEditor::Text(&editor) != expected || bool(editor.Send(CanUndo)) != deleteLead) {
            std::println(stderr, "GBK word: candidate={} deleted={} length={} expected={}", candidate, deleteLead,
                         editor.Send(GetLength), expected.size());
            passed = false;
        }
        if (editor.Send(CanUndo)) editor.Send(Undo);
        Require(TestEditor::Text(&editor) == before && *editor.RawNativeBytes() == *raw && !editor.Send(GetModify),
                "Undo restores the original marked word and input prefix");
    };
    for (bool candidate : {false, true}) {
        checkAsciiTrail(candidate, false);
        checkAsciiTrail(candidate, true);
    }
    Require(passed, "completion respects native word boundaries before and after lead-byte deletion");
}
#endif
void EscapePrefixCompletion(EditorFrame* frame) {
    auto* editor = frame->Editor();
    struct Fixture {
        const char* scheme;
        SyntaxLanguage language;
        const char* text;
        int escapeStyle;
        bool completes;
    };
    const std::array fixtures = {
        Fixture{"Web Source Code", SyntaxLanguage::Html,
                "<script>const name = 'alpha'; const suffix = '\\nal';</script>", js_style(SCE_JS_ESCAPECHAR), true},
        Fixture{"JavaScript", SyntaxLanguage::JavaScript, "const name = 'alpha'; const suffix = '\\nal';",
                SCE_JS_ESCAPECHAR, true},
        Fixture{"JavaScript", SyntaxLanguage::JavaScript, R"(const name = 'alpha'; const suffix = '\\\nal';)",
                SCE_JS_ESCAPECHAR, true},
        Fixture{"JavaScript", SyntaxLanguage::JavaScript, R"(const name = 'alpha'; const suffix = '\\\\nal';)",
                SCE_JS_ESCAPECHAR, false},
        Fixture{"Web Source Code", SyntaxLanguage::Html,
                R"(<script>const name = 'alpha'; const suffix = '\\nal';</script>)", js_style(SCE_JS_ESCAPECHAR),
                false},
    };
    WordCompletionSettings settings;
    settings.completeOption = WordCompletionOption::CompleteWord | WordCompletionOption::ScanWordsInDocument |
                              WordCompletionOption::OnlyWordsInDocument;
    for (const auto& fixture : fixtures) {
        using enum Scintilla::Message;
        editor->Send(AutoCCancel);
        TestSyntax::SelectScheme(frame, fixture.scheme, NativeSearch::Command);
        const std::string before = fixture.text;
        const auto escape = before.find("\\nal");
        Require(escape != std::string::npos, "escape completion fixture contains its explicit caret marker");
        const auto caret = escape + 4;
        TestEditor::ResetStream(editor, before.c_str(), caret, caret);
        CompleteWord(*editor, SyntaxFor(fixture.language), settings, false);
        Require(bool(editor->Send(AutoCActive)) == fixture.completes, "escape prefixes are recognized before paint");
        editor->Send(AutoCCancel);
        TestEditor::ResetStream(editor, before.c_str(), caret, caret);
        editor->Send(Colourise, 0, -1);
        Require(editor->Send(GetStyleIndexAt, escape) == fixture.escapeStyle,
                "native lexer marks the escape prefix in its embedded or standalone style");
        CompleteWord(*editor, SyntaxFor(fixture.language), settings, false);
        if (!fixture.completes) {
            Require(!editor->Send(AutoCActive) && TestEditor::Text(editor) == before && !editor->Send(CanUndo),
                    "an escaped backslash keeps the following n in the completion root");
            continue;
        }
        Require(Candidates(editor) == std::vector<std::string>{"alpha"},
                "completion searches after the escape character and finds the document word");
#ifdef __WXMSW__
        NativeCompletion::Key(editor, VK_RETURN);
#else
        NativeCompletion::Key(editor, GDK_KEY_Return);
#endif
        auto after = before;
        after.replace(escape + 2, 2, "alpha");
        Require(TestEditor::Text(editor) == after, "completion retains the escape prefix and surrounding source");
        TestEditor::RequireSelection(editor, escape + 7, escape + 7, "escape completion caret");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(CanUndo),
                "escape completion remains one Undo action");
    }
    std::puts("PASS: embedded and standalone JavaScript completion preserves escape prefixes");
}
void LargeKeywordList(EditorFrame* frame) {
    using enum Scintilla::Message;
    constexpr int CandidateCount = 200000;
    std::string words;
    words.reserve(CandidateCount * 10);
    for (int index = 0; index < CandidateCount; ++index) {
        const auto digits = std::to_string(index);
        words += 'a';
        words.append(8 - digits.size(), '0');
        words += digits;
        words += ' ';
    }
    const std::array keywords = {SyntaxKeywords{words.c_str(), 0}};
    auto definition = SyntaxFor(SyntaxLanguage::Cpp);
    definition.keywords = keywords;
    WordCompletionSettings settings;
    settings.completeOption = WordCompletionOption::CompleteWord;
    auto* editor = frame->Editor();
    editor->Send(AutoCCancel);
    TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
    TestEditor::ResetStream(editor, "a", 1, 1);
    CompleteWord(*editor, definition, settings, false);
    Require(editor->Send(AutoCActive) && editor->Send(AutoCGetCurrent) == 0 && CurrentCandidate(editor) == "a00000000",
            "large sorted keyword lists retain the first completion candidate");
    editor->Send(AutoCSelect, 0, reinterpret_cast<intptr_t>("a00199999"));
    Require(editor->Send(AutoCGetCurrent) == CandidateCount - 1 && CurrentCandidate(editor) == "a00199999",
            "large keyword insertion and traversal preserve every candidate in sorted order");
    editor->Send(AutoCCancel);
    Require(TestEditor::Text(editor) == "a" && !editor->Send(CanUndo),
            "constructing and canceling a large completion list leaves document history unchanged");
    std::puts("PASS: 200000 sorted completion candidates exceed the former tree traversal stack bound");
}
class WordCompletionApp final : public wxApp {
public:
    bool OnInit() override {
        settings_.values = OriginalSettings{};
        auto* frame = new EditorFrame(&settings_);
#ifdef __WXMSW__
        frame->ShowWithoutActivating();
#else
        frame->Show();
#endif
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "native compositor presents completion test editor");
                auto* editor = frame->Editor();
                TestEditor::ResetStream(editor, "alpha al", 8, 8);
                const auto id = frame->GetMenuBar()->FindMenuItem("Edit", "Complete Word");
                Require(id != wxNOT_FOUND, "Edit > Special > Complete Word exists");
                TestEditor::ResetStream(editor, "", 0, 0);
                frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
                Require(!frame->GetMenuBar()->IsEnabled(id), "empty document disables original Complete Word");
                TestEditor::ResetStream(editor, "alpha al", 8, 8);
                frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
                Require(frame->GetMenuBar()->IsEnabled(id), "nonempty document enables original Complete Word");
                NativeSearch::Command(frame, id);
                Require(TestEditor::Text(editor) == "alpha alpha", "manual completion inserts original sole candidate");
                TestEditor::RequireSelection(editor, 11, 11, "single candidate caret");
                Require(!editor->Send(Message::AutoCActive), "single candidate has no popup");
                editor->Send(Message::Undo);
                Require(TestEditor::Text(editor) == "alpha al" && !editor->Send(Message::CanUndo),
                        "one Undo restores completion");
                std::puts("PASS: original Complete Word single-candidate command and Undo");
#ifdef __WXMSW__
                for (const int key : {VK_OEM_2, VK_DIVIDE}) {
                    TestEditor::ResetStream(editor, "alpha al", 8, 8);
                    Require(
                        NativeSearch::WindowsShortcut(editor, key, {{VK_CONTROL, 0}, {VK_SHIFT, 0}, {VK_MENU, 0x80}}),
                        "native Alt+/ accelerator is handled");
                    Require(TestEditor::Text(editor) == "alpha alpha",
                            "native Alt+/ and keypad Divide invoke completion");
                }
#else
                for(const int key:{static_cast<int>('/'),static_cast<int>(WXK_NUMPAD_DIVIDE)}) {
                    TestEditor::ResetStream(editor,"alpha al",8,8);
                    NativeKeys::Shortcut(frame,key,false,true);
                    Require(TestEditor::Text(editor)=="alpha alpha","physical native Alt+/ and keypad Divide invoke completion");
                }
#endif
                const std::string prefix(CompletionWordLimit - 1, 'x');
                const auto document = prefix + "éclair xx";
                TestEditor::ResetStream(editor, document.c_str(), document.size(), document.size());
                NativeSearch::Command(frame, id);
                Require(TestEditor::Text(editor) == document.substr(0, document.size() - 2) + prefix,
                        "document completion clips a long identifier at a complete UTF-8 character");
                editor->Send(Message::Undo);
                Require(TestEditor::Text(editor) == document, "Undo restores the original Unicode word and prefix");
                FrozenCompletion(frame, id);
                CheckSingleChoiceCalls(frame);
                CheckExactWord(frame);
                CheckCompletedCalls(frame);
                CheckKeywordSpacing(frame);
                CheckStaleCompletion(frame);
                CheckSplitPrefix(frame);
                CheckVirtualPrefix(frame);
                CheckProtectedSingleChoice(frame);
                CheckDirectSingleChoice(frame);
                CheckDocumentOnlyRetry(frame);
                CheckFollowingMacros(frame);
                FrozenBehaviors(frame, settings_, id);
                CheckUnpaintedScopes(frame);
#ifdef __WXMSW__
                NativeDocumentCompletion(frame);
#endif
                EscapePrefixCompletion(frame);
                LargeKeywordList(frame);
                editor->Send(Message::AutoCCancel);
                TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
                const std::string longestKeyword(124, 'x');
                const auto keywordList = longestKeyword + "^y(z";
                const std::array keywords = {SyntaxKeywords{keywordList.c_str(), 0}};
                auto definition = SyntaxFor(SyntaxLanguage::Cpp);
                definition.keywords = keywords;
                WordCompletionSettings boundarySettings;
                boundarySettings.completeOption = WordCompletionOption::CompleteWord;
                TestEditor::ResetStream(editor, "x", 1, 1);
                CompleteWord(*editor, definition, boundarySettings, false);
                Require(Candidates(editor) == std::vector<std::string>{longestKeyword, longestKeyword + "()"},
                        "keyword prefix markers at the original word limit preserve bounded completion suffixes");
                editor->Send(Message::AutoCCancel);
                TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
                TestEditor::ResetStream(editor, "pri", 3, 3);
                NativeSearch::Command(frame, id);
#ifdef __WXMSW__
                NativeCompletion::Key(editor, VK_RETURN);
#else
                NativeCompletion::Key(editor, GDK_KEY_Return);
#endif
                Require(TestEditor::Text(editor) == "printf()", "native Enter confirms original function candidate");
                TestEditor::RequireSelection(editor, 7, 7, "native confirmation leaves caret inside parentheses");
                editor->Send(Message::Undo);
                Require(TestEditor::Text(editor) == "pri" && !editor->Send(Message::CanUndo),
                        "confirmation is one Undo step");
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
    SettingsStore settings_;
    int result_ = 0;
};
} // namespace
wxIMPLEMENT_APP(WordCompletionApp);
