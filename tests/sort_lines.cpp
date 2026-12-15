#include "diagnostics/print.h"
#include "native_search_helpers.h"
#include <print>
#include <array>
#include "native_key_helpers.h"
#include "settings/settings_store.h"
#include "sort_reference_fixtures.h"
#include "file_helpers.h"
#include <SciLexer.h>
#include <algorithm>
#include <vector>
#include <cstring>
#include <string_view>
#include <wx/radiobut.h>
#include <wx/ffile.h>
#include <wx/log.h>
#include <chrono>
#include <functional>
#include <memory>

namespace {
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
template <typename Condition> void WaitFor(const Condition& condition, const char* message) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    while (!condition() && std::chrono::steady_clock::now() < end) {
        wxYield();
        wxMilliSleep(10);
    }
    Require(condition(), message);
}
void NativeKey(wxWindow* window, int key, const char* name, [[maybe_unused]] bool alt = false,
               bool* externalRelease = nullptr) {
#ifdef __WXMSW__
    if (auto* dialog = wxDynamicCast(window, wxDialog)) {
        NativeKeys::DialogNavigation(dialog, key);
    } else {
        Require(NativeSearch::WindowsShortcut(
                    window, key, {{VK_MENU, static_cast<BYTE>(alt ? 0x80 : 0)}, {VK_SHIFT, 0}, {VK_CONTROL, 0}}),
                "native sort shortcut is handled");
    }
#else
    wxString path;
    Require(wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &path), "native keys use a private display");
    if (auto* dialog = wxDynamicCast(window, wxDialog); dialog && !dialog->IsActive()) {
        {
            wxFFile file(path, "wb");
            file.Write("front:" + dialog->GetTitle());
        }
        WaitFor(
            [&path] {
                wxString pending;
                wxFFile file(path, "rb");
                file.ReadAll(&pending);
                return pending.empty();
            },
            "private display focuses the owned modal dialog");
    }
    bool localReleased = false;
    bool& released = externalRelease ? *externalRelease : localReleased;
    NativeKeys::KeyReleaseObserver observer(key, released, nullptr);
    {
        wxFFile file(path, "wb");
        file.Write(wxString("key:") + name);
    }
    WaitFor([&released] { return released; }, "native key release reaches the owned window");
#endif
}
class SortDialogDriver final : public wxModalDialogHook, private wxTimer {
public:
    explicit SortDialogDriver(std::function<void(wxDialog*)> action = {}) : action_(std::move(action)) { Register(); }
    int Enter(wxDialog* dialog) override {
        if (dialog->GetTitle() == "Sort Lines") {
            ++count;
            dialog_ = dialog;
            StartOnce(40);
        }
        return wxID_NONE;
    }
    int count = 0;
    std::exception_ptr failure;

private:
    void Notify() override {
        try {
            if (action_)
                action_(dialog_);
            else
                NativeSearch::Click(dialog_, wxID_OK);
        } catch (...) {
            failure = std::current_exception();
            NativeSearch::Click(dialog_, wxID_CANCEL);
        }
    }
    wxDialog* dialog_ = nullptr;
    std::function<void(wxDialog*)> action_;
};
wxCheckBox* Check(wxDialog* dialog, const char* name) {
    auto* box = wxDynamicCast(wxWindow::FindWindowByName(name, dialog), wxCheckBox);
    Require(box, "native Sort Lines option exists");
    return box;
}
wxRadioButton* Radio(wxDialog* dialog, const char* name) {
    auto* radio = wxDynamicCast(wxWindow::FindWindowByName(name, dialog), wxRadioButton);
    Require(radio, "native Sort Lines mode exists");
    return radio;
}
void Choose(wxRadioButton* radio) {
#ifdef __WXMSW__
    SendMessageW(static_cast<HWND>(radio->GetHandle()), BM_CLICK, 0, 0);
#elif defined(__WXGTK__)
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(radio->GetHandle()), TRUE);
#endif
    wxYield();
}
template <typename Action> void Dialog(EditorFrame* frame, const Action& action, bool native = false) {
    bool openingReleased = false;
    SortDialogDriver driver([native, &openingReleased, &action](wxDialog* dialog) {
        if (native)
            WaitFor([&openingReleased] { return openingReleased; },
                    "opening Alt+O is released before dialog navigation");
        action(dialog);
    });
    if (native) {
        frame->Editor()->SetFocus();
        wxYield();
#ifndef __WXMSW__
        wxString path;
        Require(wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &path), "private focus control exists");
        {
            wxFFile file(path, "wb");
            file.Write(frame->IsActive() ? "focus:wxnotepad" : "front:wxnotepad");
        }
        WaitFor(
            [&path, frame] {
                wxString pending;
                wxFFile file(path, "rb");
                file.ReadAll(&pending);
                return pending.empty() && frame->IsActive() && frame->Editor()->HasFocus();
            },
            "private display focuses the editor");
#endif
#ifdef __WXMSW__
        openingReleased = true;
#endif
        NativeKey(frame->Editor(), 'O', "alt+o", true, &openingReleased);
    } else
        NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", "Sort Lines..."));
    if (driver.failure) std::rethrow_exception(driver.failure);
    Require(driver.count == 1, "Sort Lines opens one native modal dialog");
}
void DialogBehavior(EditorFrame* frame) {
    auto* editor = frame->Editor();
    TestEditor::ResetStream(editor, "b2\nb10\nb1", 0, 9, Scintilla::EndOfLine::Lf);
    Dialog(frame, [](wxDialog* dialog) { NativeSearch::Click(dialog, wxID_CANCEL); }, true);
    Dialog(
        frame,
        [](wxDialog* dialog) {
            Require(Radio(dialog, "Sort ascending.")->GetValue(), "ascending is the initial accepted mode");
            auto* merge = Check(dialog, "Merge duplicate lines.");
            auto* remove = Check(dialog, "Remove duplicate lines.");
            auto* unique = Check(dialog, "Remove unique lines.");
            Require(!Check(dialog, "Column sort (rectangular selection).")->IsEnabled(), "stream disables column sort");
            auto* previousFocus = wxWindow::FindFocus();
            NativeKey(dialog, WXK_TAB, "Tab");
            Require(wxWindow::FindFocus() && wxWindow::FindFocus() != previousFocus &&
                        wxWindow::FindFocus()->IsEnabled(),
                    "native Tab moves focus to an enabled dialog control");
            NativeSearch::Toggle(merge, true);
            NativeSearch::Toggle(remove, true);
            Require(!merge->IsEnabled() && merge->GetValue(),
                    "Remove disables Merge without clearing its accepted check");
            Choose(Radio(dialog, "Shuffle lines."));
            Require(!remove->IsEnabled() && !unique->IsEnabled() &&
                        !Check(dialog, "Logical number comparison.")->IsEnabled(),
                    "shuffle disables filters and comparisons");
            Choose(Radio(dialog, "Sort descending."));
            Require(merge->IsEnabled(), "original mode-change enablement depends on Remove Unique");
            NativeSearch::Toggle(unique, true);
            Require(merge->IsEnabled(), "original Remove Unique checkbox has no enablement handler");
            Choose(Radio(dialog, "Don't sort."));
            Require(!merge->IsEnabled(), "changing mode applies the original Remove Unique dependency");
            NativeSearch::Toggle(Check(dialog, "Logical number comparison."), true);
            NativeSearch::Click(dialog, wxID_CANCEL);
        },
        false);
    Require(TestEditor::Text(editor) == "b2\nb10\nb1" && !editor->Send(Scintilla::Message::CanUndo),
            "Cancel preserves bytes and history");
    TestEditor::RequireSelection(editor, 0, 9, "Cancel preserves selection");
    Dialog(frame, [](wxDialog* dialog) {
        Require(Radio(dialog, "Sort ascending.")->GetValue() &&
                    !Check(dialog, "Logical number comparison.")->GetValue() &&
                    !Check(dialog, "Merge duplicate lines.")->GetValue(),
                "Cancel preserves all accepted options");
        Choose(Radio(dialog, "Sort descending."));
        NativeSearch::Toggle(Check(dialog, "Logical number comparison."), true);
        NativeSearch::Click(dialog, wxID_OK);
    });
    Require(TestEditor::Text(editor) == "b10\nb2\nb1", "native accepted descending logical sort edits the document");
    editor->Send(Scintilla::Message::Undo);
    Dialog(frame, [](wxDialog* dialog) {
        Require(Radio(dialog, "Sort descending.")->GetValue() &&
                    Check(dialog, "Logical number comparison.")->GetValue(),
                "accepted mode and options are recalled within the session");
        NativeSearch::Click(dialog, wxID_CANCEL);
    });
    Require(editor->Send(Scintilla::Message::CanRedo), "Cancel preserves pending Redo");
    TestEditor::ResetStream(editor, "x\ny\nz", 0, 5, Scintilla::EndOfLine::Lf);
    Dialog(frame, [editor](wxDialog* dialog) {
        Choose(Radio(dialog, "Sort descending."));
        TestEditor::ResetStream(editor, "a\nb\nc", 0, 5, Scintilla::EndOfLine::Lf);
        NativeSearch::Click(dialog, wxID_OK);
    });
    Require(TestEditor::Text(editor) == "a\nb\nc" && !editor->Send(Scintilla::Message::CanUndo) &&
                !editor->Send(Scintilla::Message::GetModify),
            "Sort Lines cannot reorder replacement text with identical selection endpoints");
    TestEditor::RequireSelection(editor, 0, 5, "Sort Lines preserves the replacement selection");
    std::puts("PASS: Alt+O, native Tab/OK/Cancel, exact option interactions, accepted-option recall and Cancel state");
}
void Fixtures(EditorControl* editor) {
    // Linux reproduces the captured zh-SG NLS reference. Windows deliberately
    // retains its native user-default collation, which varies with host locale.
    bool capturedLocale = true;
#ifdef __WXMSW__
    wchar_t locale[LOCALE_NAME_MAX_LENGTH]{};
    Require(GetUserDefaultLocaleName(locale, LOCALE_NAME_MAX_LENGTH) != 0, "read native collation locale");
    capturedLocale = std::wstring_view(locale) == L"zh-SG";
    if (!capturedLocale)
        std::printf("SKIP: two captured zh-SG linguistic fixtures; native Windows user locale is %ls\n", locale);
#endif
    struct Fixture {
        const char* before;
        unsigned options;
        const char* after;
        bool requiresCapturedLocale = false;
    };
    const std::array<Fixture, 18> fixtures = {{
        {"b\na\nc", SortOption::Descending, "c\nb\na"},
        {"a\nA\na\nB", SortOption::IgnoreCase, "a\nA\na\nB"},
        {"a\nA\na\nB", SortOption::IgnoreCase | SortOption::MergeDuplicate, "a\nB"},
        {"a\nA\na\nB", SortOption::IgnoreCase | SortOption::Descending | SortOption::MergeDuplicate, "B\na"},
        {"A\na\nb", SortOption::IgnoreCase | SortOption::MergeDuplicate, "A\nb"},
        {"A\na\nb", SortOption::IgnoreCase | SortOption::Descending | SortOption::MergeDuplicate, "b\na"},
        {"a\nA\nb", SortOption::IgnoreCase | SortOption::Descending, "b\nA\na"},
        {"B\na\nb\nC", SortOption::IgnoreCase | SortOption::RemoveDuplicate, "a\nC"},
        {"c\nb\na\nb", SortOption::RemoveUnique, "b\nb"},
        {"c\nb\na\nb", SortOption::RemoveUnique | SortOption::MergeDuplicate, "b"},
        {"c\nb\na\nb", SortOption::DontSort | SortOption::RemoveUnique, "b\nb"},
        {"\n😀\n中", SortOption::Ascending, "中\n😀\n"},
        {"é\né\nE\ne", SortOption::LogicalNumber, "E\ne\né\né"},
        {"a2\na02\na002\na10\na1\nA1\na01", SortOption::LogicalNumber, "a01\nA1\na1\na002\na02\na2\na10"},
        {"阿\n波\n中\n一\n丁", SortOption::LogicalNumber, "阿\n波\n丁\n一\n中", true},
        {SortReference::logicalInput, SortOption::LogicalNumber, SortReference::logicalExpected, true},
        {SortReference::fileTypeInput, SortOption::LogicalNumber | SortOption::FileType,
         SortReference::fileTypeExpected},
        {"b.txt\na.cpp\nz.TXT\nfile\na.tar.gz\n.gitignore\nname.\ndir.ext/file\ndir.ext\\file\na "
         "b.ext\na.txt:stream\nfile..ext",
         SortOption::FileType,
         "dir.ext\\file\nfile\nname.\nz.TXT\na.cpp\na "
         "b.ext\nfile..ext\ndir.ext/file\n.gitignore\na.tar.gz\nb.txt\na.txt:stream"},
    }};
    for (const auto& fixture : fixtures) {
        using enum Scintilla::Message;
        if (fixture.requiresCapturedLocale && !capturedLocale) continue;
        TestEditor::ResetStream(editor, fixture.before, 0, 0, Scintilla::EndOfLine::Lf);
        editor->Send(SetSel, 0, editor->Send(GetLength));
        editor->SortLines(fixture.options);
        if (TestEditor::Text(editor) != fixture.after)
            std::println(stderr, "options={:d} actual=<{}> expected=<{}>", fixture.options,
                         TestEditor::Text(editor).c_str(), fixture.after);
        Require(TestEditor::Text(editor) == fixture.after, "literal original sorting/filtering fixture");
        TestEditor::RequireSelection(editor, 0, static_cast<intptr_t>(std::strlen(fixture.after)),
                                     "sort selects full replacement");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == fixture.before && !editor->Send(CanUndo),
                "one Undo restores pre-sort bytes");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == fixture.after, "one Redo restores sorted bytes");
    }
    std::puts("PASS: original literal ordering, filtering, UTF-16, linguistic/numeric ties and file-type precedence");
}
void SelectionAndHistory(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    constexpr int locked = 60;
    const auto lexer = editor->Send(GetLexer);
    editor->Send(SetLexer, SCLEX_CONTAINER);
    editor->Send(StyleSetChangeable, locked, 0);
    editor->Send(TextHeight);
    for (const bool rectangle : {false, true}) {
        TestEditor::ResetStream(editor, "zoo\nx\nabc", 8, 1, Scintilla::EndOfLine::Lf);
        if (rectangle) {
            editor->Send(SetRectangularSelectionAnchor, 8);
            editor->Send(SetRectangularSelectionCaret, 1);
        }
        editor->Send(StartStyling, 8);
        editor->Send(SetStyling, 1, locked);
        editor->SortLines();
        Require(TestEditor::Text(editor) == "zoo\nx\nabc" && !editor->Send(CanUndo) && !editor->Send(GetModify) &&
                    bool(editor->Send(SelectionIsRectangle)) == rectangle,
                "protected row suffix blocks both sorting and preliminary column padding");
        Require(editor->Send(rectangle ? GetRectangularSelectionAnchor : GetAnchor) == 8 &&
                    editor->Send(rectangle ? GetRectangularSelectionCaret : GetCurrentPos) == 1,
                "protected sort keeps both selection corners");
    }
    editor->Send(StyleSetChangeable, locked, 1);
    editor->Send(SetLexer, lexer);
    TestEditor::ResetStream(editor, "b\n\nq", 2, 0, Scintilla::EndOfLine::Lf);
    editor->SortLines();
    Require(!editor->Send(CanUndo), "stream selection excludes the empty line at its endpoint");
    editor->SelectLines();
    editor->SortLines();
    Require(TestEditor::Text(editor) == "\nb\nq", "whole-line sort includes the last empty line");
    TestEditor::RequireSelection(editor, 3, 0, "sorted lines retain the reverse selection");
    TestEditor::ResetStream(editor, "p\rb\n\nq", 5, 2, Scintilla::EndOfLine::Lf);
    editor->SortLines();
    Require(TestEditor::Text(editor) == "p\r\r\nb\nq", "sorted empty line stays separate from the preceding CR");
    TestEditor::RequireSelection(editor, 6, 2, "reverse selection includes the sorted blank line");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "p\rb\n\nq", "undo restores mixed separators before sorting");
    editor->Send(Redo);
    TestEditor::RequireSelection(editor, 6, 2, "redo includes the sorted blank line");
    for (const auto& [mode, sorted] :
         {std::pair{Scintilla::EndOfLine::Lf, "a\nb\n"}, std::pair{Scintilla::EndOfLine::Cr, "a\rb\r\n"},
          std::pair{Scintilla::EndOfLine::CrLf, "a\r\nb\r\n"}}) {
        for (const bool merge : {false, true}) {
            const auto before = merge ? "p\rb\na\nb\r\n\nq" : "p\rb\na\n\nq";
            const auto after = std::string("p\r") + sorted + "\nq";
            const auto blankLine = merge ? 4 : 3;
            TestEditor::ResetStream(editor, before, merge ? 9 : 6, 2, mode);
            const auto first = editor->Send(MarkerAdd, 1, 0);
            const auto blank = editor->Send(MarkerAdd, blankLine, 0);
            const auto last = editor->Send(MarkerAdd, blankLine + 1, 0);
            const auto check = [&](const std::string& text, intptr_t line) {
                Require(TestEditor::Text(editor) == text, "only the selected rows are sorted");
                Require(editor->Send(MarkerLineFromHandle, first) == 1, "sorted row following CR retains its bookmark");
                Require(editor->Send(MarkerLineFromHandle, blank) == line &&
                            editor->Send(MarkerLineFromHandle, last) == line + 1,
                        "sorting preserves the bookmarks on both following rows");
                TestEditor::RequireSelection(editor, editor->Send(PositionFromLine, line), 2,
                                             "the selection includes the full sorted block and its terminator");
            };
            editor->SortLines(merge ? unsigned(SortOption::MergeDuplicate) : 0u);
            check(after, 3);
            Require(editor->Send(GetTargetEnd) == editor->Send(PositionFromLine, 3),
                    "the target includes the retained LF");
            editor->Send(Undo);
            check(before, blankLine);
            Require(!editor->Send(CanUndo), "one Undo restores the original row order");
            editor->Send(Redo);
            check(after, 3);
            for (const auto marker : {first, blank, last})
                editor->Send(MarkerDeleteHandle, marker);
        }
    }
    TestEditor::ResetStream(editor, "中\n中\nx", 9, 0, Scintilla::EndOfLine::Lf);
    editor->Send(SetReadOnly, 1);
    editor->SortLines(SortOption::RemoveDuplicate);
    TestEditor::RequireSelection(editor, 0, 0, "rejected filter avoids splitting the first UTF-8 character");
    editor->Send(SetReadOnly, 0);
    for (bool reverse : {false, true}) {
        TestEditor::ResetStream(editor, "PRE\nb\na\nTAIL", reverse ? 8 : 5, reverse ? 5 : 8, Scintilla::EndOfLine::Lf);
        editor->SortLines();
        Require(TestEditor::Text(editor) == "PRE\na\nb\nTAIL",
                "partial selection expands to lines and excludes a next-line-start endpoint");
        TestEditor::RequireSelection(editor, reverse ? 8 : 4, reverse ? 4 : 8, "sorting restores stream direction");
        editor->Send(Undo);
        editor->Send(Redo);
        TestEditor::RequireSelection(editor, reverse ? 8 : 4, reverse ? 4 : 8,
                                     "Redo restores sorted lines and direction");
    }
    for (const unsigned flags : {0u, unsigned(SortOption::Descending), unsigned(SortOption::DontSort),
                                 unsigned(SortOption::Shuffle), unsigned(SortOption::RemoveUnique)}) {
        for (intptr_t caret : {0, 1, 2}) {
            TestEditor::ResetStream(editor, "b\na", 0, caret, Scintilla::EndOfLine::Lf);
            editor->SortLines(flags);
            Require(TestEditor::Text(editor) == "b\na" && !editor->Send(CanUndo),
                    "empty or effective single-line selection does not edit or create history");
            TestEditor::RequireSelection(editor, 0, caret, "early return preserves endpoints");
        }
        TestEditor::ResetStream(editor, "b\na", 1, 3, Scintilla::EndOfLine::Lf);
        editor->Send(SetReadOnly, 1);
        const auto revision = editor->DocumentRevision();
        editor->SortLines(flags);
        Require(TestEditor::Text(editor) == "b\na" && !editor->Send(CanUndo) && editor->DocumentRevision() == revision,
                "read-only core preserves bytes, history and revision for all modes");
        TestEditor::RequireSelection(editor, 0, flags == SortOption::RemoveUnique ? 0 : 3,
                                     "read-only original caller still repairs the computed selection");
        editor->Send(SetReadOnly, 0);
    }
    TestEditor::ResetStream(editor, "a\nb", 0, 3, Scintilla::EndOfLine::Lf);
    const auto second = editor->Send(MarkerAdd, 1, 0);
    editor->SortLines();
    Require(editor->Send(CanUndo) && editor->Send(GetModify),
            "unchanged multiline sort keeps original replacement history");
    Require(editor->Send(MarkerLineFromHandle, second) == 1, "an already sorted row keeps its bookmark");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "a\nb" && !editor->Send(GetModify),
            "Undo identical replacement restores save point");
    editor->Send(SetSel, 0, 2);
    editor->SortLines();
    Require(editor->Send(CanRedo), "effective single-line no-op keeps pending Redo");
    editor->Send(SetSel, 3, 1);
    editor->SortLines();
    Require(!editor->Send(CanRedo), "identical multiline sort consumes pending Redo");
    TestEditor::RequireSelection(editor, 3, 0, "an unchanged sort still selects the complete rows");
    editor->Send(Undo);
    TestEditor::RequireSelection(editor, 3, 1, "Undo restores the partial input selection");
    editor->Send(Redo);
    TestEditor::RequireSelection(editor, 3, 0, "Redo restores the complete ordered rows");
    Require(editor->Send(MarkerLineFromHandle, second) == 1, "undo and re-sorting retain the same bookmark handle");
    editor->Send(MarkerDeleteHandle, second);
    for (const auto mode : {Scintilla::EndOfLine::Lf, Scintilla::EndOfLine::CrLf}) {
        const auto input = "a\r\nccc\nbb\rd\nf\ne\nz";
        const auto sorted =
            mode == Scintilla::EndOfLine::Lf ? "a\nbb\nccc\nd\ne\nf\nz" : "a\r\nbb\r\nccc\r\nd\r\ne\r\nf\r\nz";
        TestEditor::ResetStream(editor, input, std::string_view(input).size(), 0, mode);
        const auto first = editor->Send(MarkerAdd, 0, 0);
        const auto middle = editor->Send(MarkerAdd, 3, 0);
        const auto last = editor->Send(MarkerAdd, 6, 0);
        const auto check = [&](const char* expected) {
            Require(TestEditor::Text(editor) == expected, "sort pairs of rows around a retained middle row");
            Require(editor->Send(MarkerLineFromHandle, first) == 0 && editor->Send(MarkerLineFromHandle, middle) == 3 &&
                        editor->Send(MarkerLineFromHandle, last) == 6,
                    "unchanged rows retain their bookmark handles while other rows exchange positions");
        };
        editor->SortLines();
        check(sorted);
        editor->Send(Undo);
        check(input);
        Require(!editor->Send(CanUndo), "one Undo restores the partially reordered block");
        editor->Send(Redo);
        check(sorted);
        for (const auto marker : {first, middle, last})
            editor->Send(MarkerDeleteHandle, marker);
    }
    for (const auto flags : {0u, unsigned(SortOption::DontSort | SortOption::MergeDuplicate)}) {
        TestEditor::ResetStream(editor, "a\r\nb\nc", 6, 1, Scintilla::EndOfLine::Lf);
        const auto middle = editor->Send(MarkerAdd, 1, 0);
        const auto last = editor->Send(MarkerAdd, 2, 0);
        const auto check = [&](const char* expected, intptr_t anchor, intptr_t caret) {
            Require(TestEditor::Text(editor) == expected && editor->Send(MarkerLineFromHandle, middle) == 1 &&
                        editor->Send(MarkerLineFromHandle, last) == 2,
                    "normalizing separators without reordering leaves both rows bookmarked");
            TestEditor::RequireSelection(editor, anchor, caret, "sort preserves direction and full row bounds");
        };
        editor->SortLines(flags);
        check("a\nb\nc", 5, 0);
        editor->Send(Undo);
        check("a\r\nb\nc", 6, 1);
        Require(!editor->Send(CanUndo), "an order-preserving sort undoes in one step");
        editor->Send(Redo);
        check("a\nb\nc", 5, 0);
        editor->Send(MarkerDeleteHandle, middle);
        editor->Send(MarkerDeleteHandle, last);
    }
    for (const auto flags : {SortOption::MergeDuplicate, SortOption::RemoveDuplicate}) {
        const auto before = "a\r\nccc\nbb\rccc\nd\nf\ne\nz";
        const auto merge = flags == SortOption::MergeDuplicate;
        const auto expected = merge ? "a\nbb\nccc\nd\ne\nf\nz" : "a\nbb\nd\ne\nf\nz";
        TestEditor::ResetStream(editor, before, std::string_view(before).size(), 0, Scintilla::EndOfLine::Lf);
        const auto first = editor->Send(MarkerAdd, 0, 0);
        const auto middle = editor->Send(MarkerAdd, 4, 0);
        const auto last = editor->Send(MarkerAdd, 7, 0);
        const auto check = [&](const char* text, intptr_t removed) {
            Require(TestEditor::Text(editor) == text, "sort and filter the requested duplicate groups");
            Require(editor->Send(MarkerLineFromHandle, first) == 0 &&
                        editor->Send(MarkerLineFromHandle, middle) == 4 - removed &&
                        editor->Send(MarkerLineFromHandle, last) == 7 - removed,
                    "filtering while sorting preserves the bookmarks on retained rows");
        };
        editor->SortLines(flags);
        check(expected, merge ? 1 : 2);
        editor->Send(Undo);
        check(before, 0);
        Require(!editor->Send(CanUndo), "Undo restores both the order and removed rows together");
        editor->Send(Redo);
        check(expected, merge ? 1 : 2);
        for (const auto marker : {first, middle, last})
            editor->Send(MarkerDeleteHandle, marker);
    }
    TestEditor::ResetStream(editor, "same\nsame", 6, 2, Scintilla::EndOfLine::Lf);
    editor->SortLines(SortOption::Shuffle);
    Require(TestEditor::Text(editor) == "same\nsame" && editor->Send(CanUndo),
            "a permutation of identical rows records one sort");
    TestEditor::RequireSelection(editor, 9, 0, "identical shuffled rows are selected in full");
    editor->Send(Undo);
    TestEditor::RequireSelection(editor, 6, 2, "Undo restores the initial partial row selection");
    editor->Send(Redo);
    TestEditor::RequireSelection(editor, 9, 0, "Redo restores the sorted row selection");
    TestEditor::ResetStream(editor, "b\na\nb\n", 0, 6, Scintilla::EndOfLine::Lf);
    editor->SortLines(SortOption::Shuffle | SortOption::RemoveDuplicate | SortOption::RemoveUnique);
    const auto shuffled = TestEditor::Text(editor);
    Require(shuffled.size() == 6 && std::count(shuffled.begin(), shuffled.end(), 'b') == 2 &&
                std::count(shuffled.begin(), shuffled.end(), 'a') == 1 && shuffled.back() == '\n',
            "original shuffle preserves multiplicities and ignores filtering flags");
    TestEditor::RequireSelection(editor, 0, 6, "shuffle selects complete output");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "b\na\nb\n", "one Undo restores shuffled input");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == shuffled, "Redo restores the actual random permutation");
    TestEditor::ResetStream(editor, "", 0, 0, Scintilla::EndOfLine::Lf);
    const std::string embedded("b\0x\na\0y\nb\0z", 11);
    editor->Send(AddText, embedded.size(), reinterpret_cast<intptr_t>(embedded.data()));
    editor->Send(SetSel, 0, static_cast<intptr_t>(embedded.size()));
    editor->Send(EmptyUndoBuffer);
    editor->SortLines(SortOption::MergeDuplicate);
    Require(TestEditor::Text(editor) == std::string("a\0y\nb\0x\nb\0z", 11),
            "sort and duplicate comparison preserve bytes after an embedded NUL");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == embedded, "Undo restores embedded NUL bytes");
    const auto binarySort = [&](unsigned options, const std::string& before, const std::string& after) {
        TestEditor::ResetStream(editor, "", 0, 0, Scintilla::EndOfLine::Lf);
        editor->Send(AddText, before.size(), reinterpret_cast<intptr_t>(before.data()));
        editor->Send(SelectAll);
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        editor->SortLines(options);
        const bool sorted = TestEditor::Text(editor) == after;
        if (!sorted) std::println(stderr, "embedded NUL sort failed for options {}", options);
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && !editor->Send(GetModify), "Undo restores binary sort input");
        editor->Send(Redo);
        return sorted && TestEditor::Text(editor) == after;
    };
    using namespace std::string_literals;
    const bool numeric = binarySort(SortOption::LogicalNumber, "a\0x10\na\0x2"s, "a\0x2\na\0x10"s);
    const bool fields =
        binarySort(SortOption::LogicalNumber, "ab\na\0z\na\0b\na\0\0z\na"s, "a\na\0\0z\na\0b\na\0z\nab"s);
    const bool descending = binarySort(SortOption::LogicalNumber | SortOption::Descending, "x\0z\nx\0y9\nx\0y10\nxy"s,
                                       "xy\nx\0z\nx\0y10\nx\0y9"s);
    Require(fields && descending, "logical sorting compares each NUL-delimited field before the next field");
    const bool extension = binarySort(SortOption::FileType, "a\0a.z\nb\0b.a"s, "b\0b.a\na\0a.z"s);
    const bool repeated = binarySort(SortOption::LogicalNumber | SortOption::MergeDuplicate,
                                     "a\0\0x10\na\0\0x2\na\0\0x10"s, "a\0\0x2\na\0\0x10"s);
    Require(numeric && extension && repeated, "numeric and file-type sort keys include text after embedded NULs");
    TestEditor::ResetStream(editor, "b\nA\xff!\na\n", 0, 8, Scintilla::EndOfLine::Lf);
    editor->SortLines();
    Require(TestEditor::Text(editor) == "A\xff!\na\nb\n", "sort moves each original byte without recoding it");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "b\nA\xff!\na\n", "Undo restores the original malformed byte and line order");
    TestEditor::ResetStream(editor, "\xff\n\xc3\xbf\n\xff", 0, 6, Scintilla::EndOfLine::Lf);
    editor->SortLines(SortOption::MergeDuplicate);
    Require(TestEditor::Text(editor) == "\xc3\xbf\n\xff",
            "merging duplicates distinguishes raw FF from Unicode U+00FF");
    TestEditor::ResetStream(editor, "b\nA/w==", 3, 7, Scintilla::EndOfLine::Lf);
    const auto page = NativeEncodingChoice().value_or(EncodingChoice(FileEncoding::Utf8));
    Require(editor->ConvertBase64(Base64Conversion::Decode, {}, FindFileEncodingInfo(page.encoding).codePage),
            "decode one byte in the native encoding");
    const auto beforeSort = TestEditor::Text(editor);
    const auto beforeRanges = *editor->RawNativeBytes();
    auto sortedRanges = beforeRanges;
    for (auto& range : sortedRanges) {
        range.start -= 2;
        range.end -= 2;
    }
    editor->Send(SetSel, 0, editor->Send(GetLength));
    editor->SortLines();
    Require(TestEditor::Text(editor) == beforeSort.substr(2) + "\nb" && *editor->RawNativeBytes() == sortedRanges,
            "sorting moves the decoded byte and any native encoding provenance with its line");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == beforeSort && *editor->RawNativeBytes() == beforeRanges,
            "undo restores the decoded byte and its original provenance");
    TestEditor::ResetStream(editor, "b\r\na\nb\rC", 0, 8, Scintilla::EndOfLine::CrLf);
    editor->SortLines();
    Require(TestEditor::Text(editor) == "C\r\na\r\nb\r\nb",
            "sorting reconstructs mixed endings using current mode and preserves unterminated EOF");
    std::puts(
        "PASS: stream bounds/direction, empty and single lines, read-only, unchanged history, NUL, EOL and shuffle");
}
void EmptyColumnCorners(EditorControl* editor) {
    using enum Scintilla::Message;
    TestEditor::UseFixedWidthFont(editor);
    for (const bool reverse : {false, true}) {
        for (const auto options : {unsigned(SortOption::Column), unsigned(SortOption::RemoveUnique)}) {
            TestEditor::ResetStream(editor, "p\nb\n\nTAIL", 0, 0, Scintilla::EndOfLine::CrLf);
            editor->Send(SetRectangularSelectionAnchor, reverse ? 4 : 3);
            editor->Send(SetRectangularSelectionCaret, reverse ? 3 : 4);
            const auto space =
                reverse ? GetRectangularSelectionAnchorVirtualSpace : GetRectangularSelectionCaretVirtualSpace;
            if (options == SortOption::RemoveUnique)
                editor->Send(
                    reverse ? SetRectangularSelectionAnchorVirtualSpace : SetRectangularSelectionCaretVirtualSpace, 2);
            editor->Send(SetReadOnly, 1);
            editor->SortLines(options);
            editor->Send(SetReadOnly, 0);
            Require(TestEditor::Text(editor) == "p\nb\n\nTAIL" && !editor->Send(CanUndo) &&
                        editor->Send(GetSelections) == 2 &&
                        editor->Send(GetRectangularSelectionAnchor) == (reverse ? 4 : 3) &&
                        editor->Send(GetRectangularSelectionCaret) == (reverse ? 3 : 4) &&
                        editor->Send(space) == (options == SortOption::RemoveUnique ? 2 : 0),
                    "rejected sort retains the empty LF row even in CRLF output mode");
        }
    }
    for (const bool reverse : {false, true}) {
        TestEditor::ResetStream(editor, "p\nb\na", 0, 0, Scintilla::EndOfLine::CrLf);
        editor->Send(SetRectangularSelectionAnchor, reverse ? 5 : 2);
        editor->Send(SetRectangularSelectionCaret, reverse ? 2 : 5);
        editor->SortLines(SortOption::Column);
        const auto check = [&] {
            Require(TestEditor::Text(editor) == "p\na\r\nb" && editor->Send(GetSelections) == 2 &&
                        editor->Send(GetRectangularSelectionAnchor) == (reverse ? 6 : 2) &&
                        editor->Send(GetRectangularSelectionCaret) == (reverse ? 2 : 6),
                    "column sorting retains an unterminated last row shorter than CRLF");
        };
        check();
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "p\nb\na" && !editor->Send(CanUndo), "Undo restores both original rows");
        editor->Send(Redo);
        check();
    }
    for (const bool reverse : {false, true}) {
        TestEditor::ResetStream(editor, "\nbX1\naX2\n\nTAIL", 0, 0, Scintilla::EndOfLine::Lf);
        editor->Send(SetRectangularSelectionAnchor, reverse ? 9 : 0);
        editor->Send(SetRectangularSelectionCaret, reverse ? 0 : 9);
        editor->Send(SetRectangularSelectionAnchorVirtualSpace, 1);
        editor->Send(SetRectangularSelectionCaretVirtualSpace, 2);
        editor->Send(Clear);
        Require(TestEditor::Text(editor) == "\nb1\na2\n\nTAIL" && editor->Send(GetSelectionEmpty) &&
                    editor->Send(GetSelections) == 4 && editor->Send(GetSelectionNCaret, reverse ? 2 : 1) == 2,
                "clearing between empty corners leaves middle carets after the first letter");
        editor->SortLines(SortOption::Column);
        Require(TestEditor::Text(editor) == "\n\nb1\na2\nTAIL",
                "column sort uses the middle carets between empty rows");
        Require(editor->Send(GetSelectionEmpty) && editor->Send(GetSelections) == 4 &&
                    editor->Send(GetSelectionNCaret, reverse ? 1 : 2) == 3,
                "sorting restores the column from an interior row");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "\nb1\na2\n\nTAIL" &&
                    editor->Send(GetSelectionNCaret, reverse ? 2 : 1) == 2,
                "Undo restores both empty corners and the middle caret columns");
        editor->SortLines(SortOption::DontSort);
        Require(TestEditor::Text(editor) == "\nb1\na2\n\nTAIL" && editor->Send(GetSelectionEmpty) &&
                    editor->Send(GetSelectionNCaret, reverse ? 2 : 1) == 2,
                "keeping both empty corners retains the middle caret columns");
        editor->PadWithSpaces();
        Require(TestEditor::Text(editor) == " \nb1\na2\n \nTAIL" && editor->Send(GetSelectionEmpty),
                "padding fills both virtual corners after sorting");
    }
}
void Rectangles(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    editor->SetIndentationWidths(4, 4);
    for (const bool reverse : {false, true}) {
        TestEditor::ResetStream(editor, "bx2\nax1\ncx0\nTAIL", 0, 0, Scintilla::EndOfLine::Lf);
        editor->Send(SetRectangularSelectionAnchor, reverse ? 10 : 1);
        editor->Send(SetRectangularSelectionCaret, reverse ? 1 : 10);
        editor->Send(Clear);
        constexpr auto thin = std::to_underlying(Scintilla::SelectionMode::Thin);
        Require(editor->Send(GetSelectionMode) == thin && TestEditor::Text(editor) == "b2\na1\nc0\nTAIL",
                "deleting the second column leaves three rectangular carets");
        Dialog(frame, [](wxDialog* dialog) {
            auto* column = Check(dialog, "Column sort (rectangular selection).");
            Require(column->IsEnabled() && column->GetValue(), "a cleared column still enables column sort");
            NativeSearch::Click(dialog, wxID_CANCEL);
        });
        editor->SortLines(SortOption::Column);
        Require(TestEditor::Text(editor) == "c0\na1\nb2\nTAIL" && editor->Send(GetSelectionMode) == thin &&
                    editor->Send(GetRectangularSelectionAnchor) == (reverse ? 7 : 1) &&
                    editor->Send(GetRectangularSelectionCaret) == (reverse ? 1 : 7),
                "column sorting after deletion retains all thin carets and their direction");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "b2\na1\nc0\nTAIL", "undo only the column sort");
        TestEditor::ResetStream(editor, "abcXz\n\nabcXa\nTAIL", 0, 0, Scintilla::EndOfLine::Lf);
        editor->Send(SetRectangularSelectionAnchor, reverse ? 11 : 3);
        editor->Send(SetRectangularSelectionCaret, reverse ? 3 : 11);
        editor->Send(Clear);
        Require(TestEditor::Text(editor) == "abcz\n\nabca\nTAIL" && editor->Send(GetSelectionEmpty),
                "clearing a column spanning an empty row leaves no selected characters");
        const auto virtualColumn = editor->Send(GetSelectionNCaretVirtualSpace, 1);
        editor->SortLines(SortOption::Column);
        Require(TestEditor::Text(editor) == "\nabca\nabcz\nTAIL", "empty row sorts before populated rows");
        Require(editor->Send(GetSelectionMode) == thin && editor->Send(GetSelectionEmpty) &&
                    editor->Send(GetSelections) == 3 && editor->Send(GetSelectionNCaret, 1) == 4,
                "sorting an empty line to a corner must not select text between thin carets");
        Require(editor->Send(reverse ? GetRectangularSelectionCaretVirtualSpace
                                     : GetRectangularSelectionAnchorVirtualSpace) == virtualColumn,
                "the empty corner retains its virtual column");
        editor->PadWithSpaces();
        Require(TestEditor::Text(editor) == "   \nabca\nabcz\nTAIL" && editor->Send(GetSelectionEmpty) &&
                    editor->Send(GetSelectionNCaret, 1) == 7,
                "padding after sorting fills only the virtual column and keeps the carets");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "\nabca\nabcz\nTAIL" && editor->Send(GetSelectionEmpty) &&
                    editor->Send(GetSelectionMode) == thin && editor->Send(GetSelectionNCaret, 1) == 4,
                "undo padding restores the sorted thin carets");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == "   \nabca\nabcz\nTAIL" && editor->Send(GetSelectionEmpty) &&
                    editor->Send(GetSelectionMode) == thin && editor->Send(GetSelectionNCaret, 1) == 7,
                "redo padding restores the thin carets without selecting text");
        for (const bool descending : {false, true}) {
            TestEditor::ResetStream(editor, "bX\r\n\r\naX", 0, 0, Scintilla::EndOfLine::CrLf);
            editor->Send(SetRectangularSelectionAnchor, reverse ? 8 : 1);
            editor->Send(SetRectangularSelectionCaret, reverse ? 1 : 8);
            editor->Send(Clear);
            Require(TestEditor::Text(editor) == "b\r\n\r\na" && editor->Send(GetSelections) == 3,
                    "clearing a column reaches the unterminated final row");
            editor->SortLines(SortOption::Column | (descending ? unsigned(SortOption::Descending) : 0u));
            const auto sorted = descending ? "b\r\na\r\n" : "\r\na\r\nb";
            const auto checkSorted = [&] {
                Require(TestEditor::Text(editor) == sorted && editor->Send(GetSelectionMode) == thin &&
                            editor->Send(GetSelectionEmpty) && editor->Send(GetSelections) == 3 &&
                            editor->Send(GetRectangularSelectionCaret) == (reverse ? int(descending) : 6),
                        "sorting through EOF keeps a caret on the last short or empty row");
            };
            checkSorted();
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == "b\r\n\r\na" && editor->Send(GetSelections) == 3,
                    "Undo restores all three unsorted rows");
            editor->Send(Redo);
            checkSorted();
        }
    }
    for (bool reverse : {false, true}) {
        TestEditor::ResetStream(editor, "b2\na1\nc0\nTAIL", 0, 0, Scintilla::EndOfLine::Lf);
        editor->Send(SetRectangularSelectionAnchor, reverse ? 8 : 1);
        editor->Send(SetRectangularSelectionCaret, reverse ? 1 : 8);
        editor->SortLines(SortOption::Column);
        Require(TestEditor::Text(editor) == "c0\na1\nb2\nTAIL",
                "rectangle sorts full padded lines at the left selected column");
        Require(editor->Send(SelectionIsRectangle) &&
                    editor->Send(GetRectangularSelectionAnchor) == (reverse ? 8 : 1) &&
                    editor->Send(GetRectangularSelectionCaret) == (reverse ? 1 : 8),
                "rectangle keeps horizontal columns and vertical direction");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "b2\na1\nc0\nTAIL" && !editor->Send(CanUndo),
                "one Undo restores full rectangle operation");
    }
    TestEditor::ResetStream(editor, "b\n\na\nTAIL", 0, 0, Scintilla::EndOfLine::Lf);
    editor->Send(SetRectangularSelectionAnchor, 1);
    editor->Send(SetRectangularSelectionCaret, 4);
    editor->Send(SetRectangularSelectionCaretVirtualSpace, 2);
    editor->SortLines(SortOption::Column);
    Require(TestEditor::Text(editor) == "\na\nb\nTAIL", "ordinary rectangle sort skips empty-line padding");
    Require(editor->Send(GetRectangularSelectionCaretVirtualSpace) == 0, "restored rectangle clears virtual columns");
    TestEditor::ResetStream(editor, "x\n\nTAIL", 0, 0, Scintilla::EndOfLine::Lf);
    editor->Send(SetRectangularSelectionAnchor, 1);
    editor->Send(SetRectangularSelectionCaret, 2);
    editor->SortLines(SortOption::Shuffle);
    const auto shuffled = TestEditor::Text(editor);
    Require(shuffled.size() == 8 && shuffled.ends_with("TAIL") &&
                std::count(shuffled.begin(), shuffled.end(), ' ') == 1 &&
                std::count(shuffled.begin(), shuffled.end(), 'x') == 1,
            "rectangular shuffle pads empty lines while preserving complete-line multiplicities");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "x\n\nTAIL" && !editor->Send(CanUndo),
            "one Undo restores empty-line padding and shuffle together");
    TestEditor::ResetStream(editor, "bX\naX\ncA\nTAIL", 0, 0, Scintilla::EndOfLine::Lf);
    editor->Send(SetRectangularSelectionAnchor, 1);
    editor->Send(SetRectangularSelectionCaret, 8);
    editor->SortLines(SortOption::Column);
    Require(TestEditor::Text(editor) == "cA\naX\nbX\nTAIL",
            "equal column entries use the complete transformed line before original-index ties");
    TestEditor::ResetStream(editor, "a10X\na2 X\nb20A\nTAIL", 0, 0, Scintilla::EndOfLine::Lf);
    editor->Send(SetRectangularSelectionAnchor, 3);
    editor->Send(SetRectangularSelectionCaret, 13);
    editor->SortLines(SortOption::Column | SortOption::LogicalNumber);
    Require(TestEditor::Text(editor) == "b20A\na2 X\na10X\nTAIL",
            "equal column entries use numeric whole-line order in a logical sort");
    TestEditor::ResetStream(editor, "x\t2\ny\t1\nz\t0\nTAIL", 0, 0, Scintilla::EndOfLine::Lf);
    editor->Send(SetRectangularSelectionAnchor, 2);
    editor->Send(SetRectangularSelectionCaret, 10);
    editor->SortLines(SortOption::Column | SortOption::FileType);
    Require(TestEditor::Text(editor) == "z\t0\ny\t1\nx\t2\nTAIL",
            "column comparison takes precedence over file-type grouping and expands tab columns");
    Dialog(frame, [](wxDialog* dialog) {
        auto* column = Check(dialog, "Column sort (rectangular selection).");
        Require(column->IsEnabled() && column->GetValue(), "opening over a rectangle forces Column on");
        NativeSearch::Click(dialog, wxID_CANCEL);
    });
    std::puts("PASS: rectangle column precedence, tabs, padding, virtual columns, direction and grouped history");
}
void SavedBytes(EditorFrame* frame) {
    using Scintilla::Message;
    const auto directory = TestFiles::TemporaryDirectory("sort-lines");
    std::filesystem::create_directory(directory);
    struct Fixture {
        const char* name;
        FileEncoding encoding;
        std::string before;
        std::string after;
    };
    const std::array<Fixture, 3> fixtures = {{
        {"utf8", FileEncoding::Utf8, "\x{ef}\x{bb}\x{bf}中\r\nB\nA",
         "\x{ef}\x{bb}\x{bf}"
         "A\r\nB\r\n中"},
        {"gbk", FileEncoding::Gbk, "\x{d6}\x{d0}\r\nB\nA", "A\r\nB\r\n\x{d6}\x{d0}"},
        {"utf16", FileEncoding::Utf16Le, std::string("\x{ff}\x{fe}\x{2d}\x{4e}\r\0\n\0B\0\n\0A\0", 14),
         std::string("\x{ff}\x{fe}"
                     "A\0\r\0\n\0B\0\r\0\n\0\x{2d}\x{4e}",
                     16)},
    }};
    for (const auto& fixture : fixtures) {
        using enum Scintilla::Message;
        using enum SaveStatus;
        const auto path = directory / (std::string(fixture.name) + ".txt");
        TestFiles::WriteBytes(path, fixture.before);
        frame->Editor()->Send(SetSavePoint);
        Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened,
                "encoded sort fixture opens");
        auto* editor = frame->Editor();
        editor->Send(SetSel, 0, editor->Send(GetLength));
        editor->SortLines();
        Require(frame->Save().status == Saved && TestFiles::Bytes(path) == fixture.after,
                "independently reopened bytes retain encoding/BOM and original EOL reconstruction");
        editor->Send(Undo);
        Require(frame->Save().status == Saved && TestFiles::Bytes(path) == fixture.before,
                "Undo and Save restore independent original encoded bytes");
        editor->Send(Redo);
        Require(frame->Save().status == Saved && TestFiles::Bytes(path) == fixture.after,
                "Redo and Save restore independent sorted encoded bytes");
    }
    Require(frame->NewDocument(), "release the saved fixture and its directory watch before cleanup");
    std::filesystem::remove_all(directory);
    std::puts("PASS: independently reopened UTF-8/GBK/UTF-16 bytes, BOM/EOL and Undo/Redo");
}
void NativeColumnSort(EditorFrame* frame) {
    using enum Scintilla::Message;
    const TestFiles::TemporaryRoot directory;
    const auto path = directory.Path() / "column.txt";
    TestFiles::WriteBytes(path, "seed");
    const EncodingChoice gbk(FileEncoding::Gbk, false, true);
    Require(frame->OpenRestartDocument(TestFiles::Filename(path), gbk, {}, false, 0, 0).status == OpenStatus::Opened,
            "open a GBK file for column sorting");
    auto* editor = frame->Editor();
    editor->Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    for (const bool rectangle : {false, true}) {
        const std::string before = rectangle ? "\x81@10\n\x81Z2" : "\x81@z\n\x81Za";
        const std::string after = rectangle ? "\x81Z2\n\x81@10" : "\x81Za\n\x81@z";
        const intptr_t second = rectangle ? 5 : 4;
        const NativeByteRanges raw{{0, 2}, {second, second + 2}};
        const NativeByteRanges sorted{{0, 2}, {4, 6}};
        editor->Send(TargetWholeDocument);
        editor->ReplaceTargetWithNativeBytes(before, raw);
        editor->Send(EmptyUndoBuffer);
        if (rectangle) {
            editor->Send(SetRectangularSelectionAnchor, 8);
            editor->Send(SetRectangularSelectionCaret, 2);
            editor->SortLines(SortOption::Column | SortOption::LogicalNumber | SortOption::IgnoreCase);
        } else {
            editor->Send(SetSel, 0, 6);
            editor->SortLines(SortOption::Column);
        }
        Require(TestEditor::Text(editor) == after && *editor->RawNativeBytes() == sorted,
                "column comparison starts after the GBK pair, skipping its trail byte");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == before && *editor->RawNativeBytes() == raw && !editor->Send(CanUndo),
                "Undo restores the complete GBK prefixes");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == after && *editor->RawNativeBytes() == sorted,
                "Redo moves GBK prefixes with their sorted rows");
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == after,
                "saving sorted columns retains the original GBK bytes");
    }
    Require(frame->NewDocument(), "release the GBK sort fixture");
}
class SortApp final : public wxApp {
public:
    bool OnInit() override {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        std::unique_ptr<wxLog> previousLog{wxLog::SetActiveTarget(new wxLogStderr)};
        previousLog.reset();
        settings_ = std::make_unique<SettingsStore>();
        settings_->values = OriginalSettings{};
        settings_->values.wordWrap = false;
        settings_->values.warnLineEndings = false;
        settings_->values.fixLineEndings = false;
        settings_->values.fixTrailingBlanks = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "private compositor must present the owned editor before native scenarios");
                TestEditor::ResetStream(frame->Editor(), "b\na\nc", 0, 5, Scintilla::EndOfLine::Lf);
                const int id = frame->GetMenuBar()->FindMenuItem("Edit", "Sort Lines...");
                Require(id != wxNOT_FOUND, "Edit menu exposes Sort Lines");
                {
                    SortDialogDriver driver;
                    NativeSearch::Command(frame, id);
                    Require(driver.count == 1 && TestEditor::Text(frame) == "a\nb\nc",
                            "default Sort Lines is ascending");
                }
                TestEditor::RequireSelection(frame->Editor(), 0, 5, "sorting selects the replacement");
                Fixtures(frame->Editor());
                DialogBehavior(frame);
                SelectionAndHistory(frame);
                Rectangles(frame);
                EmptyColumnCorners(frame->Editor());
                SavedBytes(frame);
                NativeColumnSort(frame);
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
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(SortApp);
