#include "completion_allocation_fault.h"
#include "app/window_request.h"
#include "native_completion_helpers.h"
#include "native_transform_helpers.h"
#include "search/search_session.h"
#include "file_helpers.h"
#include "editor/platform/custom_case.h"
#include "editor/platform/native_encoding.h"
#include "editor/latex_input.h"
#include "editor/native_byte_history.h"
#include "editor/character_information.h"
#include <ScintillaStructures.h>
#include <SciLexer.h>
#include <cstdio>
#include <exception>

namespace {
using enum Scintilla::Message;
constexpr auto Ok = static_cast<uintptr_t>(std::to_underlying(Scintilla::Status::Ok));
constexpr auto BadAlloc = static_cast<intptr_t>(std::to_underlying(Scintilla::Status::BadAlloc));
constexpr int SkipUnavailableProvenance = 77;

void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}

void RawFixture(EditorFrame* frame) {
    auto* editor = frame->Editor();
    editor->Send(SetSavePoint);
    const auto directory = TestFiles::TemporaryDirectory("native-byte-allocation");
    std::filesystem::create_directory(directory);
    const auto path = directory / "ansi.txt";
    TestFiles::WriteBytes(path, "");
    Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
            "open the named native ANSI allocation fixture");
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("File", "ANSI"));
    TestEditor::ResetStream(editor, "/w==", 0, 4);
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Tools", "Decode"));
    Require(TestEditor::Text(editor) == std::string(1, '\xff'), "native Base64 Decode installs the literal raw byte");
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    editor->Send(SetSel, 1, 1);
    Require(*editor->RawNativeBytes() == NativeByteRanges{{0, 1}}, "native ANSI Decode activates raw provenance");
    std::filesystem::remove_all(directory);
}

void CheckBytes(EditorControl* editor, std::string_view text, NativeByteRanges ranges) {
    if (TestEditor::Text(editor) != text)
        std::fprintf(stderr, "document length=%zu; expected=%zu\n", TestEditor::Text(editor).size(), text.size());
    Require(TestEditor::Text(editor) == text, "document bytes survive the rejected edit and history traversal");
    Require(*editor->RawNativeBytes() == ranges,
            "raw byte provenance survives the rejected edit and history traversal");
    editor->Send(SetSel, 0, text.size());
    Require(editor->NativeSelectedBytes(true) == text, "native conversion preserves the literal raw byte");
}

void CheckRaw(EditorControl* editor, std::string_view text) {
    CheckBytes(editor, text, {{0, 1}});
}

template <typename Operation>
void RejectAllocation(EditorControl* editor, size_t ranges, Operation operation, size_t skipMatches = 0) {
    editor->Send(SetStatus, Ok);
    const auto size = CompletionAllocationFault::ByteVectorAllocationSize(ranges * sizeof(NativeByteRange));
    bool injected = false;
    {
        const CompletionAllocationFault::ScopedFailure failure(size, skipMatches);
        operation();
        injected = failure.Injected();
    }
    Require(injected && editor->Send(GetStatus) == BadAlloc,
            "provenance reservation fails through the native editor and retains BadAlloc status");
    editor->Send(SetStatus, Ok);
}

void CheckRecovery(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const std::string raw(1, '\xff');
    RawFixture(frame);
    RejectAllocation(editor, 2, [&] { editor->Send(InsertText, 0, reinterpret_cast<intptr_t>("x")); });
    CheckRaw(editor, raw);
    Require(!editor->Send(CanUndo) && !editor->Send(GetModify), "rejected insertion retains the clean history");
    std::puts("PASS: rejected insertion preserves original bytes, provenance and save point");
    editor->Send(InsertText, 0, reinterpret_cast<intptr_t>("x"));
    CheckBytes(editor, "x" + raw, {{1, 2}});
    editor->Send(Undo);
    CheckRaw(editor, raw);
    editor->Send(Redo);
    CheckBytes(editor, "x" + raw, {{1, 2}});
    std::puts("PASS: rejected provenance allocation permits later insertion and Undo/Redo");
}

void CheckDeletionAndHistory(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const std::string raw(1, '\xff');
    RawFixture(frame);
    RejectAllocation(editor, 3, [&] { editor->Send(DeleteRange, 0, 1); });
    CheckRaw(editor, raw);
    Require(!editor->Send(CanUndo) && !editor->Send(GetModify), "rejected deletion retains the clean history");
    editor->Send(DeleteRange, 0, 1);
    CheckBytes(editor, "", {});
    Require(editor->Send(CanUndo) && editor->Send(GetModify), "the later deletion remains undoable");

    RejectAllocation(editor, 2, [&] { editor->Send(Undo); });
    CheckBytes(editor, "", {});
    Require(editor->Send(CanUndo) && !editor->Send(CanRedo) && editor->Send(GetModify),
            "rejected Undo retains its action and modified state");
    editor->Send(Undo);
    CheckRaw(editor, raw);
    Require(!editor->Send(CanUndo) && editor->Send(CanRedo) && !editor->Send(GetModify),
            "retried Undo restores the raw byte and its save point");

    RejectAllocation(editor, 3, [&] { editor->Send(Redo); });
    CheckRaw(editor, raw);
    Require(!editor->Send(CanUndo) && editor->Send(CanRedo) && !editor->Send(GetModify),
            "rejected Redo retains its action and save point");
    editor->Send(Redo);
    CheckBytes(editor, "", {});
    editor->Send(Undo);
    CheckRaw(editor, raw);
    const auto snapshot = editor->RawNativeBytes();
    editor->Send(InsertText, 1, reinterpret_cast<intptr_t>("z"));
    CheckRaw(editor, raw + "z");
    Require(editor->RawNativeBytes() == snapshot && !editor->Send(CanRedo),
            "a tail insertion reuses provenance and forks the pending raw deletion");
    editor->Send(Undo);
    CheckRaw(editor, raw);
    Require(editor->RawNativeBytes() == snapshot, "undoing a tail insertion reuses provenance");
    editor->Send(Redo);
    CheckRaw(editor, raw + "z");
    Require(editor->RawNativeBytes() == snapshot, "redoing the new branch does not restore the discarded raw range");
    std::puts("PASS: rejected deletion, Undo and Redo preserve provenance, save point and future editing");
}

void CheckRejectedFork(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const std::string raw(1, '\xff');
    for (const bool deletion : {false, true}) {
        RawFixture(frame);
        editor->Send(SetUndoSelectionHistory, std::to_underlying(Scintilla::UndoSelectionHistoryOption::Enabled));
        editor->Send(BeginUndoAction);
        editor->Send(AddText, 1, reinterpret_cast<intptr_t>("x"));
        editor->Send(SetSel, 2, 0);
        editor->Send(EndUndoAction);
        editor->Send(Undo);
        CheckRaw(editor, raw);
        editor->Send(SetSel, 0, 0);
        RejectAllocation(editor, deletion ? 3 : 2, [&] {
            if (deletion)
                editor->Send(DeleteRange, 0, 1);
            else
                editor->Send(InsertText, 0, reinterpret_cast<intptr_t>("z"));
        });
        CheckRaw(editor, raw);
        Require(!editor->Send(CanUndo) && editor->Send(CanRedo) && !editor->Send(GetModify),
                "rejected fork retains the original redo action and save point");
        editor->Send(Redo);
        TestEditor::RequireSelection(editor, 2, 0, "rejected fork retains the original reverse redo selection");
        CheckRaw(editor, raw + "x");
        editor->Send(Undo);
        CheckRaw(editor, raw);
        editor->Send(Redo);
        CheckRaw(editor, raw + "x");
    }
    std::puts("PASS: rejected insertion/deletion forks retain redo bytes, provenance and reverse selection");
}

void CheckRejectedSearches(EditorControl& editor) {
    // Document::FindText uses a heap buffer for long case-folded queries.
    const std::string query(1024, 'a');
    constexpr size_t utf8MaxBytes = 4;
    constexpr size_t maxFoldingExpansion = 3;
    const auto size = (query.size() + utf8MaxBytes) * maxFoldingExpansion + 1;
    const auto failSearch = [&](const auto& action) {
        editor.Send(SetStatus, Ok);
        const CompletionAllocationFault::ScopedFailure failure(size);
        const bool rejected = action();
        return failure.Injected() && rejected && editor.Send(GetStatus) == BadAlloc;
    };
    bool correct = true;
    TestEditor::ResetStream(&editor, "keep this text", 0, 14);
    editor.Send(SetSearchFlags, 0);
    for (const auto command : {SearchInTarget, FindTextFull, SearchNext, SearchPrev}) {
        editor.Send(TargetWholeDocument);
        Scintilla::TextToFindFull find{{0, 14}, query.c_str(), static_cast<intptr_t>(query.size()), {0, 0}};
        if (!failSearch([&] {
                if (command == FindTextFull) return editor.Send(command, 0, reinterpret_cast<intptr_t>(&find)) == -1;
                return editor.Send(command, command == SearchInTarget ? query.size() : 0,
                                   reinterpret_cast<intptr_t>(query.c_str())) == -1;
            })) {
            std::fprintf(stderr, "Failed search returned a match for message %d\n", static_cast<int>(command));
            correct = false;
        }
    }
    SearchSession search(editor);
    search.Configure({wxString::FromUTF8(query), "x", {}, false});
    for (const std::string_view action : {"find", "find all", "replace", "replace all", "selection"}) {
        TestEditor::ResetStream(&editor, "keep this text", 0, 14);
        const bool rejected = failSearch([&] {
            if (action == "find") return search.Find(SearchDirection::Forward).status == FindStatus::Failed;
            if (action == "find all") return search.FindAll(false).status == FindStatus::Failed && !search.MatchCount();
            if (action == "replace") {
                const auto result = search.ReplaceOne();
                return result.editFailed && !result.changed && !result.next;
            }
            const auto result = action == "replace all" ? search.ReplaceAll() : search.ReplaceInSelection();
            return result.status == ReplaceAllStatus::EditFailed && !result.count && !result.changed;
        });
        if (!rejected || TestEditor::Text(&editor) != "keep this text" || editor.Send(GetModify) ||
            editor.Send(CanUndo) || editor.Send(GetAnchor) != 0 || editor.Send(GetCurrentPos) != 14) {
            std::fprintf(stderr, "Failed %s: status=%lld, document length=%lld\n", action.data(),
                         static_cast<long long>(editor.Send(GetStatus)),
                         static_cast<long long>(editor.Send(GetLength)));
            correct = false;
        }
    }
    Require(correct, "a failed search must never expose the whole target as a match");
    auto& marks = editor.Occurrences();
    marks.FindAll("keep", Scintilla::FindOption::MatchCase, false, false);
    Require(marks.FindAllCount() == 1, "a later scan must not inherit the previous search error");
    marks.Clear();
    editor.Send(SetStatus, Ok);
}

void CheckRejectedReplacements(EditorControl& editor) {
    const std::string original = "é é é é é é";
    const NativeByteRanges raw{{0, 2}, {3, 5}, {6, 8}, {9, 11}, {12, 14}, {15, 17}};
    // Deleting the first match reserves the current ranges, the deleted run
    // and one spare slot. Fail this reservation before any bytes are changed.
    const auto size = CompletionAllocationFault::ByteVectorAllocationSize((raw.size() + 2) * sizeof(NativeByteRange));
    SearchSession search(editor);
    bool retained = true;
    for (const std::string_view action : {"one", "all", "selection"}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        const auto anchor = action == "selection" ? original.size() : 2;
        editor.Send(SetSel, anchor, 0);
        search.Configure({wxString::FromUTF8("é"), action == "selection" ? "" : "x", {.matchCase = true}, false});
        bool rejected = false;
        bool injected = false;
        {
            const CompletionAllocationFault::ScopedFailure failure(size);
            if (action == "one") {
                const auto result = search.ReplaceOne();
                rejected = result.editFailed && !result.changed && !result.next;
            } else {
                const auto result = action == "all" ? search.ReplaceAll() : search.ReplaceInSelection();
                rejected = result.status == ReplaceAllStatus::EditFailed && !result.changed && !result.count;
            }
            injected = failure.Injected();
        }
        Require(injected, "replacement reached the provenance allocation");
        if (!rejected || editor.Send(GetStatus) != BadAlloc ||
            editor.Send(GetAnchor) != static_cast<intptr_t>(anchor) || editor.Send(GetCurrentPos) != 0 ||
            editor.Send(GetModify) || editor.Send(CanUndo) || *editor.RawNativeBytes() != raw ||
            TestEditor::Text(&editor) != original) {
            std::fprintf(stderr, "Rejected replacement (%s): reported failure=%d, status=%lld, bytes=%lld\n",
                         action.data(), rejected, static_cast<long long>(editor.Send(GetStatus)),
                         static_cast<long long>(editor.Send(GetLength)));
            retained = false;
        }
        editor.Send(SetStatus, Ok);
    }
    Require(retained, "failed replacements stop without counting the match or moving the selection");

    // The next deletion needs one fewer range after replacing the first match.
    search.Configure({wxString::FromUTF8("é"), "x", {.matchCase = true}, false});
    const auto second = CompletionAllocationFault::ByteVectorAllocationSize((raw.size() + 1) * sizeof(NativeByteRange));
    ReplaceAllResult partial{};
    bool injected = false;
    {
        const CompletionAllocationFault::ScopedFailure failure(second);
        partial = search.ReplaceAll();
        injected = failure.Injected();
    }
    Require(injected && partial.status == ReplaceAllStatus::EditFailed && partial.changed && partial.count == 1 &&
                editor.Send(GetStatus) == BadAlloc && TestEditor::Text(&editor) == "x é é é é é",
            "only the completed replacement counts when the next edit fails");
    editor.Send(SetStatus, Ok);
    editor.Send(Undo);
    Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                !editor.Send(GetModify),
            "one Undo restores the interrupted batch and its byte origins");
}

void TypeCharacter(EditorControl& editor, int ch) {
    wxKeyEvent event(wxEVT_CHAR);
    event.m_keyCode = event.m_uniChar = ch;
    event.SetEventObject(&editor);
    editor.GetEventHandler()->ProcessEvent(event);
}

void CheckCaretMergeFallback(EditorControl& editor) {
    // Pick a non-power-of-two count to isolate the sorted index allocation.
    constexpr intptr_t count = 37;
    const std::string text(count, 'a');
    const auto multiple = editor.Send(GetMultipleSelection);
    editor.Send(SetMultipleSelection, 1);
    TestEditor::ResetStream(&editor, text.c_str(), 1, 1);
    for (intptr_t pos = 2; pos < count; ++pos)
        editor.Send(AddSelection, pos, pos);
    editor.Send(AddSelection, 0, 0);
    const auto size = CompletionAllocationFault::ByteVectorAllocationSize(count * sizeof(size_t));
    {
        const CompletionAllocationFault::ScopedFailure failure(size);
        editor.StripFirstCharacter();
        Require(failure.Injected(), "the unordered caret index allocation was rejected");
    }
    Require(editor.Send(GetStatus) == Ok && editor.Send(GetLength) == count - 1 &&
                editor.Send(GetSelections) == count - 1 && !editor.Send(GetMainSelection),
            "the allocation-free fallback keeps the earliest equivalent caret");
    editor.Send(Undo);
    Require(TestEditor::Text(&editor) == text && editor.Send(GetSelections) == count &&
                editor.Send(GetMainSelection) == count - 1 && !editor.Send(CanUndo),
            "Undo restores the original caret order after the fallback");
    editor.Send(ClearSelections);
    editor.Send(SetMultipleSelection, multiple);
}

void CheckMixedRowReplacement(EditorControl& editor) {
    const std::string original = "a\ré\nb";
    const NativeByteRanges raw{{2, 4}, {5, 6}};
    EditorCoreObservation::SetNativeText(editor, original, raw);
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSavePoint);
    editor.Send(SetSel, 4, 2);
    const auto length = static_cast<intptr_t>(original.size());
    for (const bool reverse : {false, true}) {
        const auto start = reverse ? length : 0;
        const auto end = reverse ? 0 : length;
        editor.Send(SetTargetRange, start, end);
        const auto minimal = [&] { editor.Send(ReplaceTargetMinimal, 5, reinterpret_cast<intptr_t>("a\rX\nb")); };
        RejectAllocation(&editor, raw.size() + 2, minimal);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                    editor.Send(GetTargetStart) == start && editor.Send(GetTargetEnd) == end,
                "a rejected minimal replacement retains both original target endpoints");
        minimal();
        Require(TestEditor::Text(&editor) == "a\rX\nb" && editor.Send(GetTargetStart) == 2 &&
                    editor.Send(GetTargetEnd) == 3 && *editor.RawNativeBytes() == NativeByteRanges{{4, 5}},
                "retrying the same minimal replacement trims the original target once");
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == original && !editor.Send(CanUndo) && *editor.RawNativeBytes() == raw,
                "one Undo restores the native row after a retried minimal replacement");
    }
    editor.Send(SetTargetRange, 4, 2);
    const auto replace = [&] { editor.Send(ReplaceTarget, 1, reinterpret_cast<intptr_t>("X")); };
    // Reject the space for deleting the original run after inserting X.
    RejectAllocation(&editor, raw.size() + 2, replace);
    Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                !editor.Send(GetModify) && editor.Send(GetAnchor) == 4 && editor.Send(GetCurrentPos) == 2 &&
                editor.Send(GetTargetStart) == 4 && editor.Send(GetTargetEnd) == 2,
            "failed mixed-row replacement keeps both the text and its byte origins");
    replace();
    Require(TestEditor::Text(&editor) == "a\rX\nb" && *editor.RawNativeBytes() == NativeByteRanges{{4, 5}} &&
                editor.Send(GetTargetStart) == 2 && editor.Send(GetTargetEnd) == 3 && editor.Send(GetAnchor) == 2 &&
                editor.Send(GetCurrentPos) == 2,
            "retry replaces the row and preserves ordinary target and selection offsets");
    editor.Send(Undo);
    Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
            "one Undo restores the original raw row");
    editor.Send(Redo);
    Require(TestEditor::Text(&editor) == "a\rX\nb" && *editor.RawNativeBytes() == NativeByteRanges{{4, 5}},
            "Redo removes only the replaced raw run");
    editor.Send(Undo);
    editor.Send(SetTargetRange, 2, 4);
    EditorCoreObservation::ReplaceNativeTarget(editor, "X Y", {{0, 1}, {2, 3}});
    const NativeByteRanges replaced{{2, 3}, {4, 5}, {6, 7}};
    Require(TestEditor::Text(&editor) == "a\rX Y\nb" && *editor.RawNativeBytes() == replaced,
            "native replacement retains both new runs and the following row");
    editor.Send(Undo);
    Require(*editor.RawNativeBytes() == raw && !editor.Send(CanUndo), "Undo restores only original native runs");
    editor.Send(Redo);
    Require(*editor.RawNativeBytes() == replaced, "Redo restores the native replacement runs");
}

NativeByteRanges AppendRawRuns(std::string& original) {
    NativeByteRanges raw;
    for (int i = 0; i < 22; ++i) {
        const auto start = static_cast<intptr_t>(original.size());
        original += "é ";
        raw.push_back({start, start + 2});
    }
    return raw;
}

void CheckRejectedRowCompletion(EditorControl& editor, bool call, bool mixed) {
    const std::string prefix = "fofofofofofofofofofofofo";
    const auto candidate = prefix + (call ? "bar()" : "bar");
    const std::string leading = mixed ? "a\r" : "";
    std::string original = leading + prefix;
    const auto end = static_cast<intptr_t>(leading.size() + prefix.size());
    NativeByteRanges raw;
    for (auto pos = static_cast<intptr_t>(leading.size()); pos < end; pos += 2)
        raw.push_back({pos, pos + 1});
    const auto removed = raw.size();
    const auto line = mixed ? 1 : 0;
    NativeByteRanges kept;
    if (mixed) {
        original += '\n';
        kept = AppendRawRuns(original);
        raw.insert(raw.end(), kept.begin(), kept.end());
        for (auto& run : kept) {
            run.start += candidate.size() - prefix.size();
            run.end += candidate.size() - prefix.size();
        }
    }
    EditorCoreObservation::SetNativeText(editor, original, raw);
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSavePoint);
    editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor.Send(Undo);
    const auto anchor = end + (call && mixed);
    editor.Send(SetSel, anchor, end);
    const auto marker = editor.Send(MarkerAdd, line, 0);
    const auto complete = [&] {
        if (call)
            InsertSingleCompletion(editor, candidate.c_str(), prefix);
        else
            editor.Send(AutoCShow, prefix.size(), reinterpret_cast<intptr_t>(candidate.c_str()));
    };
    const auto reject = [&](size_t count, size_t skip = 0) {
        RejectAllocation(&editor, count, complete, skip);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                    editor.Send(CanRedo) && !editor.Send(GetModify) && !editor.Send(AutoCActive) &&
                    editor.Send(GetCurrentPos) == end && editor.Send(GetAnchor) == anchor &&
                    editor.Send(MarkerLineFromHandle, marker) == line,
                "rejected row completion preserves the prefix, bookmark and pending Redo");
    };
    reject(raw.size() + removed + 1);
    if (mixed) {
        // Both inserting the label and removing the temporary CR shift the suffix.
        reject(kept.size() + 1);
        reject(kept.size() + 1, 1);
    }
    editor.Send(Redo);
    Require(TestEditor::Text(&editor) == original + "!", "the original Redo survives rejected completion");
    editor.Send(Undo);
    editor.Send(SetSel, anchor, end);
    complete();
    const auto check = [&] {
        Require(TestEditor::Text(&editor) == leading + candidate + original.substr(end) &&
                    *editor.RawNativeBytes() == kept && editor.Send(MarkerLineFromHandle, marker) == line,
                "retry completes the row without losing its bookmark");
    };
    check();
    editor.Send(Undo);
    Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
            "one Undo restores the row after retrying completion");
    editor.Send(Redo);
    check();
    editor.Send(MarkerDeleteHandle, marker);
}

void CheckSingleCompletionFailure(EditorControl& editor) {
    const auto choose = editor.Send(AutoCGetChooseSingle);
    const auto ignoreCase = editor.Send(AutoCGetIgnoreCase);
    const auto mode = editor.Send(AutoCGetMulti);
    editor.Send(AutoCSetChooseSingle, 1);
    editor.Send(AutoCSetIgnoreCase, 1);
    const std::string original = "fo é é é é é";
    const NativeByteRanges raw{{0, 2}, {3, 5}, {6, 8}, {9, 11}, {12, 14}, {15, 17}};
    enum class Action { Once, Each, Call };
    for (const auto action : {Action::Once, Action::Each, Action::Call}) {
        const auto multi =
            action == Action::Once ? Scintilla::MultiAutoComplete::Once : Scintilla::MultiAutoComplete::Each;
        editor.Send(AutoCSetMulti, std::to_underlying(multi));
        CheckRejectedRowCompletion(editor, action == Action::Call, false);
        CheckRejectedRowCompletion(editor, action == Action::Call, true);
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        const auto anchor = action == Action::Call ? 3 : 2;
        editor.Send(SetSel, anchor, 2);
        const auto complete = [&] {
            if (action == Action::Call)
                InsertSingleCompletion(editor, "foobar()", "fo");
            else
                editor.Send(AutoCShow, 2, reinterpret_cast<intptr_t>("foobar"));
        };
        RejectAllocation(&editor, raw.size(), complete);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                    !editor.Send(GetModify) && !editor.Send(AutoCActive) && editor.Send(GetCurrentPos) == 2 &&
                    editor.Send(GetAnchor) == anchor,
                "failed completion preserves the prefix and its native byte origins");
        complete();
        const auto expected = (action == Action::Call ? "foobar()" : "foobar") + original.substr(2);
        const auto caret = action == Action::Call ? 8 : 6;
        const auto check = [&] {
            Require(TestEditor::Text(&editor) == expected && editor.RawNativeBytes()->size() == raw.size() - 1 &&
                        editor.RawNativeBytes()->front().start == caret + 1 && editor.Send(GetCurrentPos) == caret,
                    "retry completes the original prefix and shifts the remaining native runs");
        };
        check();
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
                "one Undo restores the prefix after a retried completion");
        editor.Send(Redo);
        check();
    }
    editor.Send(AutoCSetMulti, mode);
    editor.Send(AutoCSetIgnoreCase, ignoreCase);
    editor.Send(AutoCSetChooseSingle, choose);
}

void CheckReplacementInsertionFailure(EditorControl& editor) {
    const std::string original = "é é é é é é";
    const NativeByteRanges raw{{0, 2}, {3, 5}, {6, 8}, {9, 11}, {12, 14}, {15, 17}};
    bool retained = true;
    const auto eol = editor.Send(GetEOLMode);
    const auto tabs = editor.Send(GetUseTabs);
    const auto indent = editor.Send(GetTabIndents);
    const auto overtype = editor.Send(GetOvertype);
    const auto multiple = editor.Send(GetMultipleSelection);
    const auto additional = editor.Send(GetAdditionalSelectionTyping);
    editor.Send(SetMultipleSelection, 1);
    editor.Send(SetAdditionalSelectionTyping, 0);
    editor.Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    editor.Send(SetUseTabs, 1);
    editor.Send(SetTabIndents, 0);
    struct Replacement {
        std::string_view operation;
        bool filtered = false;
    };
    constexpr Replacement cases[]{
        {"target"}, {"minimal"},  {"regex"},        {"native"},         {"selection"},   {"typing"},         {"enter"},
        {"tab"},    {"overtype"}, {"typing", true}, {"overtype", true}, {"enter", true}, {"selection", true}};
    for (const auto& [operation, filtered] : cases) {
        const bool native = operation == "native";
        const bool overwrite = operation == "overtype";
        editor.Send(SetOvertype, overwrite);
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        const auto anchor = overwrite ? 0 : 2;
        if (filtered) {
            editor.Send(SetSel, 5, 3);
            editor.Send(AddSelection, 0, anchor);
        } else {
            editor.Send(SetSel, anchor, 0);
        }
        if (operation == "regex") {
            const auto flags = editor.Send(GetSearchFlags);
            editor.Send(SetSearchFlags, std::to_underlying(Scintilla::FindOption::RegExp));
            editor.Send(TargetWholeDocument);
            Require(editor.Send(SearchInTarget, 2, reinterpret_cast<intptr_t>("é")) == 0,
                    "find the first raw run for a regex replacement");
            editor.Send(SetSearchFlags, flags);
        } else {
            editor.Send(SetTargetRange, 0, 2);
        }
        // Inserting after removal of the first run needs a spare slot plus
        // the remaining runs and any native ranges in the inserted text.
        const auto replace = [&] {
            if (native)
                EditorCoreObservation::ReplaceNativeTarget(editor, "X", {{0, 1}});
            else if (operation == "regex")
                editor.Send(ReplaceTargetRE, 1, reinterpret_cast<intptr_t>("X"));
            else if (operation == "minimal")
                editor.Send(ReplaceTargetMinimal, 1, reinterpret_cast<intptr_t>("X"));
            else if (operation == "selection")
                editor.Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("X"));
            else if (overwrite || operation == "typing")
                TypeCharacter(editor, 'X');
            else if (operation == "enter")
                editor.Send(NewLine);
            else if (operation == "tab")
                editor.Send(Tab);
            else
                editor.Send(ReplaceTarget, 1, reinterpret_cast<intptr_t>("X"));
        };
        RejectAllocation(&editor, raw.size() + (native ? 1 : 0), replace);
        if (TestEditor::Text(&editor) != original || editor.Send(GetModify) || editor.Send(CanUndo) ||
            *editor.RawNativeBytes() != raw || editor.Send(GetAnchor) != anchor || editor.Send(GetCurrentPos) != 0 ||
            editor.Send(GetSelections) != (filtered ? 2 : 1) ||
            (filtered && (editor.Send(GetSelectionNAnchor, 0) != 5 || editor.Send(GetSelectionNCaret, 0) != 3))) {
            std::fprintf(stderr, "Rejected %s%s insertion left %lld bytes after target removal\n",
                         filtered ? "filtered " : "", operation.data(), static_cast<long long>(editor.Send(GetLength)));
            retained = false;
            continue;
        }
        replace();
        const auto changed = editor.RawNativeBytes();
        const char inserted = operation == "enter" ? '\n' : operation == "tab" ? '\t' : 'X';
        const auto expected = inserted + original.substr(2);
        Require(TestEditor::Text(&editor) == expected && changed->size() == raw.size() - (native ? 0 : 1) &&
                    changed->front().start == (native ? 0 : 2),
                "retry records the intended inserted byte origins");
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
                "retry after allocation failure is one undoable replacement");
        editor.Send(Redo);
        Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == *changed,
                "redo restores the insertion's prepared undo record");
        editor.Send(Undo);
    }
    editor.Send(SetTabIndents, indent);
    editor.Send(SetOvertype, overtype);
    editor.Send(SetAdditionalSelectionTyping, additional);
    editor.Send(SetMultipleSelection, multiple);
    editor.Send(SetUseTabs, tabs);
    editor.Send(SetEOLMode, eol);
    Require(retained, "failed replacement insertion reservation keeps the original target");
}

void CheckRejectedColumnReplacement(EditorControl& editor) {
    std::string original = "A ";
    const auto tail = AppendRawRuns(original);
    auto raw = tail;
    raw.insert(raw.begin(), {0, 1});
    const auto tabs = editor.Send(GetUseTabs);
    const auto indent = editor.Send(GetTabIndents);
    const auto paste = editor.Send(GetMultiPaste);
    editor.Send(SetUseTabs, 1);
    editor.Send(SetTabIndents, 0);
    for (const bool reverse : {false, true}) {
        const auto anchor = reverse ? 1 : 0;
        const auto caret = reverse ? 0 : 1;
        for (const std::string_view operation : {"replace", "tab", "swap", "paste", "each"}) {
            editor.Send(SetMultiPaste, std::to_underlying(operation == "each" ? Scintilla::MultiPaste::Each
                                                                              : Scintilla::MultiPaste::Once));
            EditorCoreObservation::SetNativeText(editor, original, raw);
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSavePoint);
            editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
            editor.Send(Undo);
            editor.Send(SetRectangularSelectionAnchor, anchor);
            editor.Send(SetRectangularSelectionCaret, caret);
            editor.Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
            const auto replace = [&] {
                if (operation == "replace")
                    editor.Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("X"));
                else if (operation == "tab")
                    editor.Send(Tab);
                else if (operation == "swap")
                    editor.SwapClipboard();
                else
                    editor.Send(Paste);
            };
            RejectAllocation(&editor, raw.size(), replace);
            const auto originalColumn = [&] {
                Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw &&
                            !editor.Send(CanUndo) && editor.Send(CanRedo) && !editor.Send(GetModify) &&
                            editor.Send(SelectionIsRectangle) && editor.Send(GetRectangularSelectionAnchor) == anchor &&
                            editor.Send(GetRectangularSelectionCaret) == caret,
                        "the single-row rectangle retains both corners, original bytes and history");
            };
            originalColumn();
            // Swap publishes the selection before editing the document.
            if (operation == "swap") editor.Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
            replace();
            const auto expected = (operation == "tab" ? "\t" : "X") + original.substr(1);
            const auto check = [&] {
                Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == tail,
                        "retry replaces just the selected native byte on one column row");
            };
            check();
            editor.Send(Undo);
            originalColumn();
            editor.Send(Redo);
            check();
        }
    }
    editor.Send(SetUseTabs, tabs);
    editor.Send(SetTabIndents, indent);
    editor.Send(SetMultiPaste, paste);
}

void CheckRejectedColumnInput(EditorControl& editor, bool multiple, size_t skip = 0) {
    std::string original = multiple ? "A \nb " : "A ";
    const auto tail = AppendRawRuns(original);
    auto raw = tail;
    raw.insert(raw.begin(), {0, 1});
    const std::string counted = multiple ? "X\nY" : std::string("X\0Z\r\n", 5);
    for (const bool direct : {true, false}) {
        if (!direct) {
            TestEditor::ResetStream(&editor, multiple ? "X\nY" : "XYZ", 0, 0);
            editor.Send(SetRectangularSelectionAnchor, 0);
            editor.Send(SetRectangularSelectionCaret, 3);
            editor.Send(Copy);
        }
        for (const bool column : {false, true}) {
            EditorCoreObservation::SetNativeText(editor, original, raw);
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSavePoint);
            if (column) {
                editor.Send(SetRectangularSelectionAnchor, 1);
                editor.Send(SetRectangularSelectionCaret, 0);
            } else {
                editor.Send(SetSel, 1, 0);
            }
            const auto replace = [&] {
                if (direct)
                    editor.Send(ReplaceRectangular, counted.size(), reinterpret_cast<intptr_t>(counted.data()));
                else
                    editor.Send(Paste);
            };
            RejectAllocation(&editor, raw.size() + (multiple ? 2 : 0), replace, skip);
            const auto checkOriginal = [&] {
                Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw &&
                            !editor.Send(CanUndo) && !editor.Send(GetModify) &&
                            bool(editor.Send(SelectionIsRectangle)) == column && editor.Send(GetAnchor) == 1 &&
                            !editor.Send(GetCurrentPos),
                        "rejected rectangular input preserves all the original bytes and the directed selection");
            };
            checkOriginal();
            if (multiple) {
                // Neither insertion may allocate its own snapshot after deleting A.
                const auto bytes =
                    CompletionAllocationFault::ByteVectorAllocationSize(raw.size() * sizeof(NativeByteRange));
                const CompletionAllocationFault::ScopedFailure failure(bytes);
                replace();
                Require(!failure.Injected(), "column replacement uses the reserved snapshots for both rows");
            } else {
                replace();
            }
            const auto expected =
                multiple ? "X \nY" + original.substr(3) : (direct ? counted.substr(0, 3) : "XYZ") + original.substr(1);
            auto kept = tail;
            for (auto& span : kept) {
                span.start += multiple ? 1 : 2;
                span.end += multiple ? 1 : 2;
            }
            const auto check = [&] {
                Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == kept &&
                            !editor.Send(GetCurrentPos) && !editor.Send(GetAnchor) &&
                            !editor.Send(SelectionIsRectangle),
                        "retried rectangular input keeps its counted bytes and returns to the insertion origin");
            };
            check();
            editor.Send(Undo);
            checkOriginal();
            editor.Send(Redo);
            check();
        }
    }
}

void CheckRejectedColumnRows(EditorControl& editor) {
    std::string original = "AB \nCD ";
    const auto kept = AppendRawRuns(original);
    auto raw = kept;
    raw.insert(raw.begin(), {{0, 1}, {5, 6}});
    for (const bool direct : {true, false}) {
        if (!direct) {
            TestEditor::ResetStream(&editor, "XY\nPQ", 0, 0);
            editor.Send(SetRectangularSelectionAnchor, 0);
            editor.Send(SetRectangularSelectionCaret, 5);
            editor.Send(Copy);
        }
        for (const auto [anchor, caret] : {std::pair{0, 6}, {6, 0}, {2, 4}, {4, 2}}) {
            EditorCoreObservation::SetNativeText(editor, original, raw);
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSavePoint);
            editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
            editor.Send(Undo);
            editor.Send(SetRectangularSelectionAnchor, anchor);
            editor.Send(SetRectangularSelectionCaret, caret);
            const auto replace = [&] {
                if (direct)
                    editor.Send(ReplaceRectangular, 5, reinterpret_cast<intptr_t>("XY\nPQ"));
                else
                    editor.Send(Paste);
            };
            RejectAllocation(&editor, raw.size() + 2, replace, 1);
            const auto checkOriginal = [&] {
                Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw &&
                            !editor.Send(CanUndo) && editor.Send(CanRedo) && !editor.Send(GetModify) &&
                            editor.Send(SelectionIsRectangle) && editor.Send(GetRectangularSelectionAnchor) == anchor &&
                            editor.Send(GetRectangularSelectionCaret) == caret,
                        "rejecting a multi-row replacement keeps both native rows, corners and Redo");
            };
            checkOriginal();
            {
                // Without preparation, the second deletion allocates this snapshot after the first row is gone.
                const auto bytes =
                    CompletionAllocationFault::ByteVectorAllocationSize((raw.size() + 1) * sizeof(NativeByteRange));
                const CompletionAllocationFault::ScopedFailure failure(bytes);
                replace();
                Require(!failure.Injected(), "no second-row snapshot allocation after clearing the first row");
            }
            const auto check = [&] {
                Require(TestEditor::Text(&editor) == "XY \nPQ" + original.substr(6) && *editor.RawNativeBytes() == kept,
                        "multi-row replacement removes only selected native bytes");
            };
            check();
            editor.Send(Undo);
            checkOriginal();
            editor.Send(Redo);
            check();
        }
    }
}

void CheckColumnAtStreamRanges(EditorControl& editor) {
    const auto multiple = editor.Send(GetMultipleSelection);
    const auto additional = editor.Send(GetAdditionalSelectionTyping);
    const auto paste = editor.Send(GetMultiPaste);
    editor.Send(SetMultipleSelection, 1);
    std::string original = "AB \nCD ";
    const auto tail = AppendRawRuns(original);
    auto raw = tail;
    raw.insert(raw.begin(), {{0, 1}, {5, 6}});
    for (const bool direct : {true, false}) {
        if (!direct) {
            TestEditor::ResetStream(&editor, "XY\nPQ", 0, 0);
            editor.Send(SetRectangularSelectionAnchor, 0);
            editor.Send(SetRectangularSelectionCaret, 5);
            editor.Send(Copy);
        }
        for (const bool retain : {true, false}) {
            // Paste Each retains the second range even when typing would drop it.
            editor.Send(SetMultiPaste,
                        std::to_underlying(retain ? Scintilla::MultiPaste::Each : Scintilla::MultiPaste::Once));
            editor.Send(SetAdditionalSelectionTyping, direct && retain);
            EditorCoreObservation::SetNativeText(editor, original, raw);
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSavePoint);
            editor.Send(SetSel, 4, 6);
            editor.Send(AddSelection, 0, 2);
            const auto replace = [&] {
                if (direct)
                    editor.Send(ReplaceRectangular, 5, reinterpret_cast<intptr_t>("XY\nPQ"));
                else
                    editor.Send(Paste);
            };
            RejectAllocation(&editor, raw.size() + 2, replace, 1);
            const auto checkOriginal = [&] {
                Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw &&
                            !editor.Send(CanUndo) && !editor.Send(GetModify) && editor.Send(GetSelections) == 2 &&
                            editor.Send(GetMainSelection) == 1 && editor.Send(GetAnchor) == 2 &&
                            !editor.Send(GetCurrentPos),
                        "rejected column paste preserves both stream selections before filtering or deletion");
            };
            checkOriginal();
            replace();
            auto kept = tail;
            if (!retain) {
                for (auto& span : kept) {
                    span.start += 2;
                    span.end += 2;
                }
                kept.insert(kept.begin(), {7, 8});
            }
            const auto check = [&] {
                Require(TestEditor::Text(&editor) == "XY \nPQ" + original.substr(retain ? 6 : 4) &&
                            *editor.RawNativeBytes() == kept,
                        "pasting a column clears only the stream ranges retained by the command");
            };
            check();
            editor.Send(Undo);
            checkOriginal();
            editor.Send(Redo);
            check();
        }
    }
    editor.Send(SetAdditionalSelectionTyping, 1);
    const NativeByteRanges overlap{{1, 2}, {3, 4}, {5, 6}};
    EditorCoreObservation::SetNativeText(editor, "ABCD\nz", overlap);
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSel, 0, 2);
    editor.Send(AddSelection, 4, 4);
    editor.Send(SetSelectionNAnchor, 1, 1);
    Require(editor.Send(GetSelectionNEnd, 0) == 2 && editor.Send(GetSelectionNStart, 1) == 1,
            "stream ranges overlap on the native B");
    editor.Send(ReplaceRectangular, 3, reinterpret_cast<intptr_t>("X\nY"));
    const auto checkOverlap = [&] {
        Require(TestEditor::Text(&editor) == "X\nYz" && *editor.RawNativeBytes() == NativeByteRanges{{3, 4}},
                "overlap clears the shared byte once and retains the trailing native z");
    };
    checkOverlap();
    editor.Send(Undo);
    Require(TestEditor::Text(&editor) == "ABCD\nz" && *editor.RawNativeBytes() == overlap && !editor.Send(CanUndo),
            "Undo restores the native B and D at their own offsets after overlapping deletions");
    editor.Send(Redo);
    checkOverlap();
    editor.Send(SetAdditionalSelectionTyping, additional);
    editor.Send(SetMultipleSelection, multiple);
    editor.Send(SetMultiPaste, paste);
}

void CheckPlainReplacementAtRanges(EditorControl& editor) {
    const auto multiple = editor.Send(GetMultipleSelection);
    const auto additional = editor.Send(GetAdditionalSelectionTyping);
    const auto paste = editor.Send(GetMultiPaste);
    editor.Send(SetMultipleSelection, 1);
    editor.Send(SetAdditionalSelectionTyping, 1);
    const auto tabs = editor.Send(GetUseTabs);
    const auto indent = editor.Send(GetTabIndents);
    editor.Send(SetUseTabs, 1);
    editor.Send(SetTabIndents, 0);
    std::string original = "A \nB ";
    const auto tail = AppendRawRuns(original);
    auto kept = tail;
    auto raw = kept;
    raw.insert(raw.begin(), {{0, 1}, {3, 4}});
    for (auto& span : kept) {
        --span.start;
        --span.end;
    }
    for (const bool column : {false, true}) {
        for (const std::string_view command : {"tab", "each", "replace", "paste", "swap"}) {
            const bool each = command == "each" || command == "tab";
            editor.Send(SetMultiPaste,
                        std::to_underlying(each ? Scintilla::MultiPaste::Each : Scintilla::MultiPaste::Once));
            EditorCoreObservation::SetNativeText(editor, original, raw);
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSavePoint);
            editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
            editor.Send(Undo);
            if (column) {
                editor.Send(SetRectangularSelectionAnchor, 4);
                editor.Send(SetRectangularSelectionCaret, 0);
            } else {
                editor.Send(SetSel, 3, 4);
                editor.Send(AddSelection, 0, 1);
            }
            const auto replace = [&] {
                if (command == "replace")
                    editor.Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("X"));
                else if (command == "tab")
                    editor.Send(Tab);
                else if (command == "paste" || each)
                    editor.Send(Paste);
                else
                    editor.SwapClipboard();
            };
            editor.Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
            RejectAllocation(&editor, raw.size() + (each ? 2 : 1), replace, 1);
            const auto checkOriginal = [&] {
                Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw &&
                            !editor.Send(CanUndo) && editor.Send(CanRedo) && !editor.Send(GetModify) &&
                            editor.Send(GetSelections) == 2 && bool(editor.Send(SelectionIsRectangle)) == column &&
                            !editor.Send(GetCurrentPos),
                        "plain replacement reserves the insertion before removing either selected byte");
            };
            checkOriginal();
            if (command == "swap") editor.Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
            {
                // The insertion used to allocate after both deletions.
                const auto bytes =
                    CompletionAllocationFault::ByteVectorAllocationSize((raw.size() - 1) * sizeof(NativeByteRange));
                const CompletionAllocationFault::ScopedFailure failure(bytes);
                replace();
                Require(!failure.Injected(), "plain insertion reuses the prepared byte snapshot");
            }
            const auto check = [&] {
                Require(TestEditor::Text(&editor) == (command == "tab" ? "\t \n\t"
                                                      : each           ? "X \nX"
                                                                       : "X \n") +
                                                         original.substr(4) &&
                            *editor.RawNativeBytes() == (each ? tail : kept),
                        "plain replacement inserts at exactly the requested ranges");
            };
            check();
            editor.Send(Undo);
            checkOriginal();
            editor.Send(Redo);
            check();
        }
    }
    editor.Send(SetAdditionalSelectionTyping, additional);
    editor.Send(SetMultipleSelection, multiple);
    editor.Send(SetMultiPaste, paste);
    editor.Send(SetUseTabs, tabs);
    editor.Send(SetTabIndents, indent);
}

void CheckTabExposedIndentation(EditorControl& editor) {
    const auto multiple = editor.Send(GetMultipleSelection);
    const auto tabs = editor.Send(GetUseTabs);
    const auto indent = editor.Send(GetTabIndents);
    const auto width = editor.Send(GetIndent);
    editor.Send(SetMultipleSelection, 1);
    editor.Send(SetUseTabs, 0);
    editor.Send(SetTabIndents, 1);
    editor.Send(SetIndent, 2);
    std::string original = "A z\nB z ";
    const auto kept = AppendRawRuns(original);
    auto raw = kept;
    raw.insert(raw.begin(), {{0, 2}, {4, 6}});
    for (const bool both : {false, true}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        if (both) {
            editor.Send(SetSel, 5, 4);
            editor.Send(AddSelection, 0, 1);
        } else {
            editor.Send(SetSel, 1, 0);
        }
        const auto tab = [&] { editor.Send(Tab); };
        RejectAllocation(&editor, raw.size() + (both ? 2 : 1), tab, 1);
        const auto checkOriginal = [&] {
            Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                        !editor.Send(GetModify) && editor.Send(GetSelections) == (both ? 2 : 1) &&
                        editor.Send(GetAnchor) == 1 && editor.Send(GetCurrentPos) == 0,
                    "rejected Tab retains the selected letters and their native spaces");
        };
        checkOriginal();
        {
            const auto bytes =
                CompletionAllocationFault::ByteVectorAllocationSize((raw.size() + 2) * sizeof(NativeByteRange));
            const CompletionAllocationFault::ScopedFailure failure(bytes, both ? 2 : 0);
            tab();
            Require(!failure.Injected(), "the exposed whitespace has its own prepared deletion record");
        }
        auto expected = kept;
        if (!both) expected.insert(expected.begin(), {4, 6});
        const auto check = [&] {
            Require(TestEditor::Text(&editor) == (both ? "  z\n  " + original.substr(6) : "  " + original.substr(2)) &&
                        *editor.RawNativeBytes() == expected && (!both || editor.Send(GetSelectionNCaret, 0) == 6) &&
                        editor.Send(GetCurrentPos) == 2,
                    "Tab replaces exposed indentation prefixes in document order");
        };
        check();
        editor.Send(Undo);
        checkOriginal();
        editor.Send(Redo);
        check();
    }
    editor.Send(SetIndent, width);
    editor.Send(SetTabIndents, indent);
    editor.Send(SetUseTabs, tabs);
    editor.Send(SetMultipleSelection, multiple);
}

void CheckBlockIndentHistory(EditorControl& editor) {
    const auto tabs = editor.Send(GetUseTabs);
    const auto indent = editor.Send(GetIndent);
    editor.Send(SetUseTabs, 0);
    editor.Send(SetIndent, 2);
    const std::string block = "    A\n    B";
    std::string original = block + "\n";
    const auto tail = AppendRawRuns(original);
    auto raw = tail;
    raw.insert(raw.begin(), {{0, 4}, {6, 10}});
    for (const auto command : {LineIndent, LineDedent, Tab, BackTab}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor.Send(Undo);
        editor.Send(SetSel, block.size(), 0);
        const auto change = [&] { editor.Send(command); };
        RejectAllocation(&editor, raw.size() + 2, change, 1);
        const auto checkOriginal = [&] {
            Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                        editor.Send(CanRedo) && !editor.Send(GetModify) &&
                        editor.Send(GetAnchor) == std::ssize(block) && !editor.Send(GetCurrentPos),
                    "rejected block indentation retains both native prefixes, selection and Redo");
        };
        checkOriginal();
        {
            const auto bytes =
                CompletionAllocationFault::ByteVectorAllocationSize((raw.size() - 1) * sizeof(NativeByteRange));
            const CompletionAllocationFault::ScopedFailure failure(bytes);
            change();
            Require(!failure.Injected(), "the final prefix is inserted without allocating another snapshot");
        }
        const bool forward = command == LineIndent || command == Tab;
        const std::string padding(forward ? 6 : 2, ' ');
        const auto expected = padding + "A\n" + padding + "B" + original.substr(block.size());
        auto kept = tail;
        for (auto& span : kept) {
            span.start += forward ? 4 : -4;
            span.end += forward ? 4 : -4;
        }
        const auto check = [&] {
            Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == kept,
                    "block indentation replaces both native prefixes in one step");
        };
        check();
        editor.Send(Undo);
        checkOriginal();
        editor.Send(Redo);
        check();
    }
    editor.Send(SetIndent, indent);
    editor.Send(SetUseTabs, tabs);
}

void CheckMixedMainReplacement(EditorControl& editor) {
    const auto multiple = editor.Send(GetMultipleSelection);
    const auto additional = editor.Send(GetAdditionalSelectionTyping);
    const auto paste = editor.Send(GetMultiPaste);
    editor.Send(SetMultipleSelection, 1);
    editor.Send(SetAdditionalSelectionTyping, 1);
    editor.Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Once));
    std::string original = "A \rBC\nD ";
    auto kept = AppendRawRuns(original);
    auto raw = kept;
    raw.insert(raw.begin(), {{0, 1}, {3, 5}, {6, 7}});
    for (auto& span : kept) {
        span.start -= 3;
        span.end -= 3;
    }
    for (const bool direct : {true, false}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor.Send(Undo);
        editor.Send(SetSel, 0, 1);
        editor.Send(AddSelection, 7, 6);
        editor.Send(AddSelection, 3, 4);
        editor.Send(AddSelection, 4, 5);
        const auto marker = editor.Send(MarkerAdd, 1, 0);
        editor.Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
        const auto replace = [&] {
            if (direct)
                editor.Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("X"));
            else
                editor.Send(Paste);
        };
        RejectAllocation(&editor, raw.size() + 1, replace, 1);
        const auto checkOriginal = [&] {
            Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                        editor.Send(CanRedo) && !editor.Send(GetModify) && editor.Send(GetSelections) == 4 &&
                        editor.Send(GetAnchor) == 5 && editor.Send(GetCurrentPos) == 4 &&
                        editor.Send(MarkerLineFromHandle, marker) == 1,
                    "rejected mixed-row replacement preserves both adjacent and disjoint ranges");
        };
        checkOriginal();
        {
            const auto bytes =
                CompletionAllocationFault::ByteVectorAllocationSize(raw.size() * sizeof(NativeByteRange));
            const CompletionAllocationFault::ScopedFailure failure(bytes);
            replace();
            Require(!failure.Injected(), "clearing the last disjoint span reuses the prepared snapshot");
        }
        const auto check = [&] {
            Require(TestEditor::Text(&editor) == " \rX\n" + original.substr(7) && *editor.RawNativeBytes() == kept &&
                        editor.Send(MarkerLineFromHandle, marker) == 1 && editor.Send(GetCurrentPos) == 3,
                    "the main mixed row retains its marker while ranges on either side are removed");
        };
        check();
        editor.Send(Undo);
        checkOriginal();
        editor.Send(Redo);
        check();
        editor.Send(MarkerDeleteHandle, marker);
    }
    editor.Send(SetAdditionalSelectionTyping, additional);
    editor.Send(SetMultipleSelection, multiple);
    editor.Send(SetMultiPaste, paste);
}

void CheckPasteEachMixedRows(EditorControl& editor) {
    const auto multiple = editor.Send(GetMultipleSelection);
    const auto additional = editor.Send(GetAdditionalSelectionTyping);
    const auto paste = editor.Send(GetMultiPaste);
    const auto tabs = editor.Send(GetUseTabs);
    editor.Send(SetUseTabs, 0);
    editor.Send(SetMultipleSelection, 1);
    editor.Send(SetAdditionalSelectionTyping, 1);
    editor.Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Each));
    std::string original = "a\rB\nc\r \n";
    auto kept = AppendRawRuns(original);
    auto raw = kept;
    raw.insert(raw.begin(), {{2, 3}, {6, 7}});
    for (auto& span : kept) {
        span.start += 2;
        span.end += 2;
    }
    for (const bool virtualSpace : {true, false}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(SetSel, 2, virtualSpace ? 3 : 2);
        const int second = virtualSpace ? 7 : 6;
        editor.Send(AddSelection, second, second);
        if (virtualSpace) {
            editor.Send(SetSelectionNAnchorVirtualSpace, 1, 1);
            editor.Send(SetSelectionNCaretVirtualSpace, 1, 1);
        }
        editor.Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
        const auto insert = [&] { editor.Send(Paste); };
        RejectAllocation(&editor, raw.size() + 2, insert, 1);
        const auto checkOriginal = [&] {
            Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                        !editor.Send(GetModify) && editor.Send(GetSelections) == 2 &&
                        editor.Send(GetSelectionNCaretVirtualSpace, 1) == (virtualSpace ? 1 : 0),
                    "Paste Each retains both mixed rows and virtual space on failure and Undo");
        };
        checkOriginal();
        {
            const auto count = virtualSpace ? raw.size() - 1 : raw.size() + 1;
            const auto bytes = CompletionAllocationFault::ByteVectorAllocationSize(count * sizeof(NativeByteRange));
            const CompletionAllocationFault::ScopedFailure failure(bytes);
            insert();
            Require(!failure.Injected(), "every Paste Each destination retains its prepared storage");
        }
        auto expected = kept;
        if (!virtualSpace) expected.insert(expected.begin(), {{3, 4}, {8, 9}});
        const auto check = [&] {
            const auto prefix = virtualSpace ? "a\rX\nc\r  X\n" : "a\rXB\nc\rX \n";
            Require(TestEditor::Text(&editor) == prefix + original.substr(8) && *editor.RawNativeBytes() == expected,
                    "each caret inserts on its own row without merging CR and LF");
        };
        check();
        editor.Send(Undo);
        checkOriginal();
        editor.Send(Redo);
        check();
    }
    editor.Send(SetUseTabs, tabs);
    editor.Send(SetAdditionalSelectionTyping, additional);
    editor.Send(SetMultipleSelection, multiple);
    editor.Send(SetMultiPaste, paste);
}

void CheckMixedColumnInput(EditorControl& editor) {
    std::string original = "z\rA\nb\nc ";
    auto kept = AppendRawRuns(original);
    auto raw = kept;
    raw.insert(raw.begin(), {2, 3});
    EditorCoreObservation::SetNativeText(editor, original, raw);
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSavePoint);
    editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor.Send(Undo);
    editor.Send(SetSel, 3, 2);
    const auto replace = [&] {
        constexpr char rows[] = "X\r\nY\nZ";
        editor.Send(ReplaceRectangular, sizeof(rows) - 1, reinterpret_cast<intptr_t>(rows));
    };
    // The temporary LF and the three input rows share the same buffers.
    RejectAllocation(&editor, raw.size() + 4, replace, 1);
    Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                editor.Send(CanRedo) && !editor.Send(GetModify) && editor.Send(GetAnchor) == 3 &&
                editor.Send(GetCurrentPos) == 2,
            "rejected column paste preserves the mixed line endings and pending Redo");
    replace();
    for (auto& span : kept) {
        span.start += 2;
        span.end += 2;
    }
    const auto check = [&] {
        Require(TestEditor::Text(&editor) == "z\rX\nYb\nZ" + original.substr(6) && *editor.RawNativeBytes() == kept &&
                    editor.Send(GetCurrentPos) == 2 && editor.Send(GetAnchor) == 2,
                "column paste removes only the temporary LF after writing all rows");
    };
    check();
    editor.Send(Undo);
    Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
            "one Undo restores the mixed row and raw bytes");
    editor.Send(Redo);
    check();
}

void CheckPublishedColumnSnapshot() {
    NativeByteHistory history;
    history.Reset(std::make_shared<const NativeByteRanges>(NativeByteRanges{{0, 12}}));
    history.ReserveRangeEdits(4);
    const auto insert = [&](intptr_t at) {
        history.BeforeChange(0, false, false, false, true, at, 1);
        history.AfterChange(true, at, 1);
    };
    insert(1);
    const auto first = history.Snapshot();
    insert(5);
    insert(9);
    insert(13);
    history.FinishRangeEdits();
    Require(*first == NativeByteRanges{{0, 1}, {2, 13}} &&
                *history.Snapshot() == NativeByteRanges{{0, 1}, {2, 5}, {6, 9}, {10, 13}, {14, 16}},
            "later column edits leave a retained native byte snapshot intact");
}

void CheckCountedColumnRows(EditorControl& editor) {
    std::string original = "a\nb ";
    const auto raw = AppendRawRuns(original);
    const std::string row("中\0Z", sizeof("中\0Z") - 1);
    for (const bool skipFirst : {false, true}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(SetSel, 0, 0);
        const auto input = skipFirst ? "\n" + row : row;
        const auto insert = [&] {
            editor.Send(ReplaceRectangular, input.size(), reinterpret_cast<intptr_t>(input.data()));
        };
        RejectAllocation(&editor, raw.size() + (skipFirst ? 2 : 1), insert);
        Require(!editor.Send(GetCurrentPos) && !editor.Send(GetAnchor),
                "rejecting a column insertion leaves the original caret before any skipped rows");
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
                "rejecting the first column insertion leaves the original bytes intact");
        const auto revision = editor.DocumentRevision();
        insert();
        Require(editor.DocumentRevision() == revision + 1, "a counted row emits a single document edit");
        const auto expected = std::string(original).insert(skipFirst ? 2 : 0, row);
        auto shifted = raw;
        for (auto& range : shifted) {
            range.start += row.size();
            range.end += row.size();
        }
        const auto check = [&] {
            Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == shifted &&
                        !editor.Send(GetCurrentPos) && !editor.Send(GetAnchor),
                    "a counted column row is inserted without splitting a UTF-8 character across edits");
        };
        check();
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == original && !editor.Send(CanUndo) && *editor.RawNativeBytes() == raw &&
                    !editor.Send(GetAnchor) && !editor.Send(GetCurrentPos),
                "one Undo removes the complete counted row");
        editor.Send(Redo);
        check();
    }
}

void CheckRejectedSingleRowReplacement(EditorControl& editor) {
    std::string original;
    const auto raw = AppendRawRuns(original);
    editor.Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    for (const auto command : {ReplaceRectangular, NewLine}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(SetSel, original.size(), 0);
        const auto marker = editor.Send(MarkerAdd, 0, 0);
        const auto replace = [&] {
            if (command == NewLine)
                editor.Send(NewLine);
            else
                editor.Send(ReplaceRectangular, 2, reinterpret_cast<intptr_t>("\nX"));
        };
        RejectAllocation(&editor, 2 * raw.size() + 1, replace);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                    !editor.Send(GetModify) && editor.Send(GetAnchor) == editor.Send(GetLength) &&
                    editor.Send(GetCurrentPos) == 0 && editor.Send(MarkerLineFromHandle, marker) == 0,
                "a rejected row replacement leaves the original selection and clean history intact");
        replace();
        Require(TestEditor::Text(&editor) == (command == NewLine ? "\n" : "\nX") && editor.RawNativeBytes()->empty() &&
                    editor.Send(MarkerLineFromHandle, marker) == (command == NewLine ? 1 : 0),
                "retry replaces all native bytes and retains the bookmark on the caret row");
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                    editor.Send(MarkerLineFromHandle, marker) == 0,
                "one Undo restores the native runs without clearing the first row");
        editor.Send(MarkerDeleteHandle, marker);
    }
}

void CheckRejectedSingleRowTyping(EditorControl& editor) {
    std::string original;
    const auto raw = AppendRawRuns(original);
    for (const auto& [ch, close] : {std::pair{'X', '\0'}, std::pair{'(', ')'}, std::pair{'[', ']'}, std::pair{'{', '}'},
                                    std::pair{'"', '"'}, std::pair{'\'', '\''}, std::pair{'`', '`'}}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSel, original.size(), 0);
        editor.Send(SetSavePoint);
        editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor.Send(Undo);
        const auto marker = editor.Send(MarkerAdd, 0, 0);
        const auto type = [&] { TypeCharacter(editor, ch); };
        const auto reject = [&](size_t size) {
            RejectAllocation(&editor, size, type);
            Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                        editor.Send(CanRedo) && !editor.Send(GetModify) &&
                        editor.Send(GetAnchor) == editor.Send(GetLength) && !editor.Send(GetCurrentPos) &&
                        editor.Send(MarkerLineFromHandle, marker) == 0,
                    "rejected typing over the only row preserves the original selection and pending Redo");
        };
        reject(raw.size() * 2 + 1);
        if (close) {
            reject(raw.size());
            reject(raw.size() + 1);
        }
        editor.Send(Redo);
        Require(TestEditor::Text(&editor) == original + "!", "the original Redo remains usable");
        editor.Send(Undo);
        type();
        auto expected = close ? raw : NativeByteRanges{};
        for (auto& range : expected) {
            ++range.start;
            ++range.end;
        }
        const auto check = [&] {
            Require(TestEditor::Text(&editor) == (close ? ch + original + close : "X") &&
                        *editor.RawNativeBytes() == expected && editor.Send(MarkerLineFromHandle, marker) == 0,
                    "retried typing over the only row keeps only the enclosed native bytes");
        };
        check();
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
                "one Undo restores the native bytes after retrying single-row typing");
        editor.Send(Redo);
        check();
        editor.Send(MarkerDeleteHandle, marker);
    }
}

void CheckAdjacentEnter(EditorControl& editor) {
    const auto multiple = editor.Send(GetMultipleSelection);
    const auto additional = editor.Send(GetAdditionalSelectionTyping);
    const auto eol = editor.Send(GetEOLMode);
    editor.Send(SetMultipleSelection, 1);
    editor.Send(SetAdditionalSelectionTyping, 1);
    editor.Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::CrLf));
    std::string original = "a\rBC\nz ";
    auto kept = AppendRawRuns(original);
    auto raw = kept;
    raw.insert(raw.begin(), {2, 4});
    for (auto& span : kept) {
        span.start += 2;
        span.end += 2;
    }
    for (const bool reverse : {false, true}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor.Send(Undo);
        editor.Send(SetSel, reverse ? 4 : 2, 3);
        editor.Send(AddSelection, 3, reverse ? 2 : 4);
        const auto marker = editor.Send(MarkerAdd, 1, 0);
        const auto enter = [&] { editor.Send(NewLine); };
        RejectAllocation(&editor, raw.size() + 3, enter, 1);
        const auto checkOriginal = [&] {
            Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                        editor.Send(CanRedo) && !editor.Send(GetModify) && editor.Send(GetSelections) == 2 &&
                        editor.Send(GetAnchor) == (reverse ? 2 : 4) && editor.Send(GetCurrentPos) == 3 &&
                        editor.Send(MarkerLineFromHandle, marker) == 1,
                    "rejected Enter keeps both adjacent selections and the original mixed row");
        };
        checkOriginal();
        {
            const auto bytes =
                CompletionAllocationFault::ByteVectorAllocationSize(raw.size() * sizeof(NativeByteRange));
            const CompletionAllocationFault::ScopedFailure failure(bytes);
            enter();
            Require(!failure.Injected(), "both CRLF insertions reuse the prepared snapshots");
        }
        const auto check = [&] {
            Require(TestEditor::Text(&editor) == "a\r\r\n\r\n" + original.substr(4) &&
                        *editor.RawNativeBytes() == kept && editor.Send(GetSelections) == 2 &&
                        editor.Send(GetCurrentPos) == (reverse ? 4 : 6) &&
                        editor.Send(MarkerLineFromHandle, marker) == 3,
                    "Enter inserts one CRLF per adjacent selection and carries the row marker");
        };
        check();
        editor.Send(Undo);
        checkOriginal();
        editor.Send(Redo);
        check();
        editor.Send(MarkerDeleteHandle, marker);
    }
    editor.Send(SetEOLMode, eol);
    editor.Send(SetAdditionalSelectionTyping, additional);
    editor.Send(SetMultipleSelection, multiple);
}

void CheckRejectedMixedRowKeys(EditorControl& editor) {
    const auto savedMode = editor.Send(GetEOLMode);
    const auto tabs = editor.Send(GetUseTabs);
    const auto indent = editor.Send(GetTabIndents);
    editor.Send(SetUseTabs, 1);
    editor.Send(SetTabIndents, 0);
    std::string original = "a\r";
    const auto start = static_cast<intptr_t>(original.size());
    const auto body = AppendRawRuns(original);
    const auto end = static_cast<intptr_t>(original.size());
    original += '\n';
    const auto tail = AppendRawRuns(original);
    auto raw = body;
    raw.insert(raw.end(), tail.begin(), tail.end());
    using enum Scintilla::EndOfLine;
    for (const auto& [key, mode] : {std::pair{'X', Lf}, std::pair{'(', Lf}, std::pair{'\t', Lf}, std::pair{'\n', Lf},
                                    std::pair{'\n', Cr}, std::pair{'\n', CrLf}}) {
        editor.Send(SetEOLMode, std::to_underlying(mode));
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(SetSel, end, start);
        editor.Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor.Send(Undo);
        const auto marker = editor.Send(MarkerAdd, 1, 0);
        const auto type = [&] {
            if (key == '\n')
                editor.Send(NewLine);
            else if (key == '\t')
                editor.Send(Tab);
            else
                TypeCharacter(editor, key);
        };
        const auto reject = [&](size_t count, size_t skip = 0) {
            RejectAllocation(&editor, count, type, skip);
            Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                        editor.Send(CanRedo) && !editor.Send(GetModify) && editor.Send(GetAnchor) == end &&
                        editor.Send(GetCurrentPos) == start && editor.Send(MarkerLineFromHandle, marker) == 1,
                    "rejected key between CR and LF preserves the row, selection and pending Redo");
        };
        reject(raw.size() + body.size() + 1);
        if (key == '(') reject(body.size());
        const auto slots = (key == '(' ? raw.size() : tail.size()) + 1;
        reject(slots);
        reject(slots, 1);
        editor.Send(Redo);
        Require(TestEditor::Text(&editor) == original + "!", "the pending Redo remains usable after a rejected key");
        editor.Send(Undo);
        type();
        const auto replacement = key == '('    ? "(" + original.substr(start, end - start) + ")"
                                 : key == '\n' ? "\r\n"
                                               : std::string(1, key);
        const auto shift = static_cast<intptr_t>(replacement.size()) - (end - start);
        NativeByteRanges expected;
        if (key == '(')
            for (const auto& range : body)
                expected.push_back({range.start + 1, range.end + 1});
        for (const auto& range : tail)
            expected.push_back({range.start + shift, range.end + shift});
        const auto check = [&] {
            Require(TestEditor::Text(&editor) == original.substr(0, start) + replacement + original.substr(end) &&
                        *editor.RawNativeBytes() == expected &&
                        editor.Send(MarkerLineFromHandle, marker) == (key == '\n' ? 2 : 1),
                    "retrying a key retains the adjacent line endings, bookmark and remaining native runs");
        };
        check();
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
                "Undo restores the complete mixed row after retry");
        editor.Send(Redo);
        check();
        editor.Send(MarkerDeleteHandle, marker);
    }
    editor.Send(SetEOLMode, savedMode);
    editor.Send(SetUseTabs, tabs);
    editor.Send(SetTabIndents, indent);
}

void CheckRejectedLineCopies(EditorControl& editor) {
    std::string original = "head\n";
    const auto raw = AppendRawRuns(original);
    editor.Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    for (const auto command : {LineDuplicate, SelectionDuplicate}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        const auto start = raw.front().start;
        editor.Send(SetSel, start, start);
        RejectAllocation(&editor, 2 * raw.size() + 1, [&] { editor.Send(command); });
        Require(TestEditor::Text(&editor) == original && !editor.Send(CanUndo) && !editor.Send(GetModify) &&
                    !editor.Send(GetUndoSequence) && *editor.RawNativeBytes() == raw,
                "a rejected native line copy must not leave a standalone separator");
        editor.Send(command);
        const auto after = original + "\n" + original.substr(start);
        Require(TestEditor::Text(&editor) == after && editor.RawNativeBytes()->size() == 2 * raw.size(),
                "retry inserts both the separator and all copied native spans");
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
                "one Undo after retry restores only the original line");
        editor.Send(Redo);
        Require(TestEditor::Text(&editor) == after && editor.RawNativeBytes()->size() == 2 * raw.size(),
                "Redo restores the complete native line copy");
    }
}

void CheckRejectedCaretDeletion(EditorControl& editor) {
    std::string original = "keep word\n  text\n";
    const auto raw = AppendRawRuns(original);
    for (const bool left : {false, true}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(SetMultipleSelection, 1);
        editor.Send(SetAdditionalSelectionTyping, 1);
        if (left) {
            editor.Send(SetSel, 9, 9);
            editor.Send(SetSelectionNAnchorVirtualSpace, 0, 2);
            editor.Send(SetSelectionNCaretVirtualSpace, 0, 2);
            editor.Send(AddSelection, 12, 12);
        } else {
            editor.Send(SetSel, 2, 1);
            editor.Send(AddSelection, 5, 6);
        }
        const auto check = [&] {
            Require(TestEditor::Text(&editor) == original && !editor.Send(CanUndo) && !editor.Send(GetModify) &&
                        !editor.Send(GetUndoSequence) && *editor.RawNativeBytes() == raw,
                    "a rejected caret deletion preserves the original document and history");
            Require(editor.Send(GetSelections) == 2 && editor.Send(GetMainSelection) == 1 &&
                        editor.Send(GetSelectionNAnchor, 0) == (left ? 9 : 2) &&
                        editor.Send(GetSelectionNCaret, 0) == (left ? 9 : 1) &&
                        editor.Send(GetSelectionNCaretVirtualSpace, 0) == (left ? 2 : 0) &&
                        editor.Send(GetAnchor) == (left ? 12 : 6) && editor.Send(GetCurrentPos) == (left ? 12 : 5),
                    "a rejected caret deletion preserves both ranges and virtual space");
        };
        check();
        RejectAllocation(&editor, raw.size() + 1, [&] {
            if (left)
                editor.DeleteWord(true);
            else
                editor.Send(DelLineRight);
        });
        check();
    }
}

void CheckRejectedCaretKeys(EditorControl& editor) {
    std::string original = "first word\nnext\n";
    const auto raw = AppendRawRuns(original);
    const auto spaces = editor.Send(GetVirtualSpaceOptions);
    editor.Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    bool retained = true;
    for (const auto command : {NewLine, DelWordLeft, DelLineLeft, DelWordRight, DelWordRightEnd, DelLineRight}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        const bool right = command == DelWordRight || command == DelWordRightEnd || command == DelLineRight;
        const auto anchor = right ? 4 : 10;
        const auto caret = right ? 1 : 10;
        const auto virtualSpace = right ? 0 : 3;
        editor.Send(SetSel, anchor, caret);
        editor.Send(SetSelectionNAnchorVirtualSpace, 0, virtualSpace);
        editor.Send(SetSelectionNCaretVirtualSpace, 0, virtualSpace);
        RejectAllocation(&editor, raw.size() + 1, [&] { editor.Send(command); });
        Require(TestEditor::Text(&editor) == original && !editor.Send(CanUndo) && !editor.Send(GetModify) &&
                    !editor.Send(GetUndoSequence) && *editor.RawNativeBytes() == raw,
                "rejected key leaves the document and history intact");
        if (editor.Send(GetAnchor) != anchor || editor.Send(GetCurrentPos) != caret ||
            editor.Send(GetSelectionNAnchorVirtualSpace, 0) != virtualSpace ||
            editor.Send(GetSelectionNCaretVirtualSpace, 0) != virtualSpace) {
            std::fprintf(stderr, "Rejected message %u changed the primary selection\n", static_cast<unsigned>(command));
            retained = false;
        }
    }
    editor.Send(SetVirtualSpaceOptions, spaces);
    Require(retained, "rejected keys preserve virtual columns and selected text");
}

void CheckRejectedMultiCaretKeys(EditorControl& editor) {
    std::string original = "first\nsecond\n";
    const auto raw = AppendRawRuns(original);
    EditorCoreObservation::SetNativeText(editor, original, raw);
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSavePoint);
    editor.Send(SetMultipleSelection, 1);
    const auto additional = editor.Send(GetAdditionalSelectionTyping);
    editor.Send(SetAdditionalSelectionTyping, 0);
    bool retained = true;
    for (const auto command : {NewLine, Tab, Clear, DeleteBack, DeleteBackNotLine, DelLineLeft, DelLineRight,
                               DelWordLeft, DelWordRight, DelWordRightEnd}) {
        editor.Send(SetSel, 1, 1);
        editor.Send(AddSelection, 8, 8);
        RejectAllocation(&editor, raw.size() + 1, [&] { editor.Send(command); });
        Require(TestEditor::Text(&editor) == original && !editor.Send(CanUndo) && !editor.Send(GetModify) &&
                    !editor.Send(GetUndoSequence) && *editor.RawNativeBytes() == raw,
                "rejected commands preserve document bytes, native spans and history");
        if (editor.Send(GetSelections) != 2 || editor.Send(GetSelectionNCaret, 0) != 1 ||
            editor.Send(GetCurrentPos) != 8) {
            std::fprintf(stderr, "Rejected message %u lost a caret\n", static_cast<unsigned>(command));
            retained = false;
        }
    }
    const auto checkSelection = [&](const char* command, const auto& invoke) {
        editor.Send(SetSel, 2, 1);
        editor.Send(AddSelection, 8, 9);
        RejectAllocation(&editor, raw.size() + 1, invoke);
        Require(TestEditor::Text(&editor) == original && !editor.Send(CanUndo) && !editor.Send(GetModify) &&
                    !editor.Send(GetUndoSequence) && *editor.RawNativeBytes() == raw,
                "rejected multi-selection edits preserve document bytes, native spans and history");
        if (editor.Send(GetSelections) != 2 || editor.Send(GetMainSelection) != 1 ||
            editor.Send(GetSelectionNAnchor, 0) != 2 || editor.Send(GetSelectionNCaret, 0) != 1 ||
            editor.Send(GetAnchor) != 9 || editor.Send(GetCurrentPos) != 8) {
            std::fprintf(stderr, "Rejected %s changed selected ranges\n", command);
            retained = false;
        }
    };
    checkSelection("clear", [&] { editor.Send(Clear); });
    checkSelection("replace", [&] { editor.Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("x")); });
    checkSelection("typing", [&] { TypeCharacter(editor, 'X'); });
    const auto chooseSingle = editor.Send(AutoCGetChooseSingle);
    editor.Send(AutoCSetChooseSingle, 0);
    checkSelection("completion", [&] {
        editor.Send(AutoCShow, 2, reinterpret_cast<intptr_t>("secondly"));
        editor.Send(AutoCComplete);
    });
    Require(!editor.Send(AutoCActive), "rejected completion closes the popup");
    editor.Send(AutoCSetChooseSingle, chooseSingle);
    editor.Send(SetAdditionalSelectionTyping, additional);
    Require(retained, "rejected commands restore secondary carets when additional typing is disabled");
}

void CheckRejectedTypedEnclosure(EditorControl& editor) {
    std::string original;
    const auto raw = AppendRawRuns(original);
    bool retained = true;
    for (const bool reverse : {false, true}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        const auto anchor = reverse ? 5 : 0;
        const auto caret = reverse ? 0 : 5;
        editor.Send(SetSel, anchor, caret);
        const auto type = [&] { TypeCharacter(editor, reverse ? '(' : '['); };
        RejectAllocation(&editor, raw.size() + 1, type);
        if (TestEditor::Text(&editor) != original || editor.Send(CanUndo) || editor.Send(GetModify) ||
            editor.Send(GetUndoSequence) || *editor.RawNativeBytes() != raw || editor.Send(GetAnchor) != anchor ||
            editor.Send(GetCurrentPos) != caret) {
            std::fprintf(stderr, "Rejected typed enclosure (reverse=%d) left %lld bytes\n", reverse,
                         static_cast<long long>(editor.Send(GetLength)));
            retained = false;
            continue;
        }
        type();
        const auto expected = (reverse ? "(é é)" : "[é é]") + original.substr(5);
        auto enclosed = raw;
        for (auto& range : enclosed) {
            const auto shift = range.start < 5 ? 1 : 2;
            range.start += shift;
            range.end += shift;
        }
        Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == enclosed,
                "retry wraps both native runs without changing their provenance");
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
                "one Undo removes the typed enclosure");
        editor.Send(Redo);
        Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == enclosed,
                "Redo restores the enclosed native runs");
    }
    Require(retained, "failed typed enclosure keeps the original selection intact");
}

void CheckRejectedEnclosureSuffix(EditorControl& editor) {
    std::string original;
    const auto raw = AppendRawRuns(original);
    original[5] = '\n';
    for (const bool reverse : {false, true}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        const auto anchor = reverse ? 5 : 0;
        const auto caret = reverse ? 0 : 5;
        editor.Send(SetSel, anchor, caret);
        const auto enclose = [&] { editor.EncloseSelection("<i>", "</i>"); };
        RejectAllocation(&editor, raw.size() + 1, enclose, 1);
        Require(TestEditor::Text(&editor) == original && !editor.Send(CanUndo) && !editor.Send(GetModify) &&
                    !editor.Send(GetUndoSequence) && *editor.RawNativeBytes() == raw &&
                    editor.Send(GetAnchor) == anchor && editor.Send(GetCurrentPos) == caret,
                "failure preparing the second delimiter leaves no unmatched prefix");
        enclose();
        const auto expected = "<i>é é</i>" + original.substr(5);
        auto enclosed = raw;
        for (auto& range : enclosed) {
            const auto shift = range.start < 5 ? 3 : 7;
            range.start += shift;
            range.end += shift;
        }
        Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == enclosed &&
                    editor.Send(GetAnchor) == anchor + 3 && editor.Send(GetCurrentPos) == caret + 3,
                "retry wraps the original selection once and retains its direction");
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
                "one Undo removes both delimiters");
        editor.Send(Redo);
        Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == enclosed,
                "Redo restores both delimiters and native byte ranges");
    }
    EditorCoreObservation::SetNativeText(editor, original, raw);
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSavePoint);
    editor.Send(SetSel, 0, 5);
    const auto modify = [&] { editor.ModifyLines("[", "]", false); };
    RejectAllocation(&editor, raw.size() + 1, modify, 1);
    Require(TestEditor::Text(&editor) == original && !editor.Send(CanUndo) && !editor.Send(GetModify) &&
                *editor.RawNativeBytes() == raw && editor.Send(GetAnchor) == 0 && editor.Send(GetCurrentPos) == 5,
            "line modification prepares both delimiters before starting the row");
    modify();
    Require(TestEditor::Text(&editor) == "[é é]" + original.substr(5), "retry encloses the first line once");
    editor.Send(Undo);
    Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
            "Undo restores the retried line modification");

    std::string contiguous = "abcd ";
    auto runs = AppendRawRuns(contiguous);
    runs.insert(runs.begin(), NativeByteRange{0, 4});
    EditorCoreObservation::SetNativeText(editor, contiguous, runs);
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSavePoint);
    editor.Send(SetSel, 1, 3);
    const auto split = [&] { editor.EncloseSelection("[", "]"); };
    // The prefix splits the first original run. The suffix needs space
    // for the extra range and can itself split the remaining part.
    RejectAllocation(&editor, runs.size() + 2, split);
    Require(TestEditor::Text(&editor) == contiguous && *editor.RawNativeBytes() == runs && !editor.Send(CanUndo) &&
                !editor.Send(GetModify) && editor.Send(GetAnchor) == 1 && editor.Send(GetCurrentPos) == 3,
            "a rejected split cannot leave a delimiter inside a native run");
    split();
    const auto result = editor.RawNativeBytes();
    Require(TestEditor::Text(&editor) == "a[bc]d" + contiguous.substr(4) && result->size() == runs.size() + 2 &&
                result->at(0) == NativeByteRange{0, 1} && result->at(1) == NativeByteRange{2, 4} &&
                result->at(2) == NativeByteRange{5, 6},
            "each delimiter splits the original native run exactly once");
    editor.Send(Undo);
    Require(TestEditor::Text(&editor) == contiguous && *editor.RawNativeBytes() == runs && !editor.Send(CanUndo),
            "Undo merges the three parts of the original native run");
}

void CheckRejectedUncomment(EditorControl& editor) {
    const auto lexer = editor.Send(GetLexer);
    editor.Send(SetLexer, SCLEX_CPP);
    for (const bool nativeMarkers : {false, true}) {
        std::string original = "/*body*/ ";
        auto raw = AppendRawRuns(original);
        if (nativeMarkers) raw.insert(raw.begin(), {{0, 2}, {6, 8}});
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(SetSel, 6, 2);
        editor.Send(Colourise, 0, -1);
        const auto style = static_cast<int>(editor.Send(GetStyleIndexAt, 2));
        Require(style > 0, "the C++ fixture is styled as a comment");
        const auto uncomment = [&] { editor.ToggleBlockComments("/*", "*/", style); };
        RejectAllocation(&editor, raw.size() + (nativeMarkers ? 2 : 1), uncomment, 1);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                    !editor.Send(GetModify) && !editor.Send(GetUndoSequence) && editor.Send(GetAnchor) == 6 &&
                    editor.Send(GetCurrentPos) == 2,
                "a rejected opening-marker deletion must leave the closing marker intact");
        uncomment();
        const auto after = "body" + original.substr(8);
        auto remaining = raw;
        if (nativeMarkers) remaining.erase(remaining.begin(), remaining.begin() + 2);
        for (auto& range : remaining) {
            range.start -= 4;
            range.end -= 4;
        }
        Require(TestEditor::Text(&editor) == after && *editor.RawNativeBytes() == remaining &&
                    editor.Send(GetAnchor) == 4 && editor.Send(GetCurrentPos) == 0,
                "retry removes both markers and keeps the selected body reversed");
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
                "one Undo restores both markers including their native bytes");
        editor.Send(Redo);
        Require(TestEditor::Text(&editor) == after && *editor.RawNativeBytes() == remaining,
                "Redo removes both markers and only their native ranges");
    }
    editor.Send(SetLexer, lexer);
}

void CheckRejectedSplitEdits(EditorControl& editor) {
    std::string original = "中aB ";
    const auto raw = AppendRawRuns(original);
    bool retained = true;
    const auto tabs = editor.Send(GetTabIndents);
    editor.Send(SetTabIndents, 0);
    for (const auto command : {Clear, ReplaceSel, ReplaceRectangular, DeleteBack, DeleteBackNotLine, NewLine, Tab,
                               FormFeed, SelectionDuplicate, UpperCase, LowerCase, CustomCaseMapping, Null}) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(SetSel, 5, 1);
        const auto invoke = [&] {
            if (command == Null)
                TypeCharacter(editor, 'X');
            else if (command == ReplaceSel || command == ReplaceRectangular)
                editor.Send(command, 1, reinterpret_cast<intptr_t>("X"));
            else
                editor.Send(command, command == CustomCaseMapping ? CustomCaseCommand::Invert : 0);
        };
        RejectAllocation(&editor, raw.size() + 1, invoke);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                    !editor.Send(GetModify) && !editor.Send(GetUndoSequence),
                "a rejected stream edit preserves the original bytes and history");
        if (editor.Send(GetAnchor) != 5 || editor.Send(GetCurrentPos) != 1) {
            std::fprintf(stderr, "Rejected message %u changed split selection\n", static_cast<unsigned>(command));
            retained = false;
        }
    }
    editor.Send(SetTabIndents, tabs);
    Require(retained, "a rejected stream edit preserves split byte selections");
}

void CheckRejectedSplitCarets(EditorControl& editor) {
    std::string original = "中x ";
    const auto raw = AppendRawRuns(original);
    const auto overtype = editor.Send(GetOvertype);
    const auto multiple = editor.Send(GetMultipleSelection);
    const auto additional = editor.Send(GetAdditionalSelectionTyping);
    editor.Send(SetMultipleSelection, 1);
    editor.Send(SetAdditionalSelectionTyping, 1);
    bool retained = true;
    for (const auto command : {DeleteBack, DeleteBackNotLine, FormFeed, Null}) {
        const auto replacement = command == Null ? "X" : command == FormFeed ? "\f" : "";
        editor.Send(SetOvertype, command == Null || command == FormFeed);
        for (const int count : {1, 2}) {
            EditorCoreObservation::SetNativeText(editor, original, raw);
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSavePoint);
            editor.Send(SetSel, 1, 1);
            if (count == 2) editor.Send(AddSelection, 2, 2);
            const auto invoke = [&] {
                if (command == Null)
                    TypeCharacter(editor, 'X');
                else
                    editor.Send(command);
            };
            RejectAllocation(&editor, raw.size() + 1, invoke);
            Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                        !editor.Send(GetModify) && !editor.Send(GetUndoSequence),
                    "a rejected caret edit preserves the original bytes and history");
            if (editor.Send(GetSelections) != count || editor.Send(GetMainSelection) != count - 1 ||
                !editor.Send(GetSelectionEmpty) || editor.Send(GetSelectionNCaret, 0) != 1 ||
                editor.Send(GetCurrentPos) != count) {
                std::fprintf(stderr, "Rejected message %u changed %d split carets\n", static_cast<unsigned>(command),
                             count);
                retained = false;
            }
            invoke();
            Require(TestEditor::Text(&editor) == replacement + original.substr(3),
                    "retry edits the shared character once");
            editor.Send(Undo);
            Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                        editor.Send(GetSelections) == count && editor.Send(GetCurrentPos) == count &&
                        editor.Send(GetSelectionNCaret, 0) == 1,
                    "Undo after retry restores the character and every original caret");
        }
    }
    editor.Send(SetOvertype, overtype);
    editor.Send(SetAdditionalSelectionTyping, additional);
    editor.Send(SetMultipleSelection, multiple);
    Require(retained, "a rejected caret edit restores every original byte offset");
}

void CheckRejectedSplitClipboardEdits(EditorControl& editor) {
    std::string original = "中 ";
    const auto raw = AppendRawRuns(original);
    bool retained = true;
    for (const std::string_view command : {"paste", "swap", "cut", "cut allow line"}) {
        for (const int anchor : {1, 3}) {
            if (anchor == 1 && command.starts_with("cut")) continue;
            EditorCoreObservation::SetNativeText(editor, original, raw);
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSavePoint);
            editor.Send(SetSel, anchor, 1);
            editor.Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
            const auto invoke = [&] {
                if (command == "swap")
                    editor.SwapClipboard();
                else
                    editor.Send(command == "paste" ? Paste : command == "cut" ? Cut : CutAllowLine);
            };
            RejectAllocation(&editor, raw.size() + 1, invoke);
            Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                        !editor.Send(GetModify) && !editor.Send(GetUndoSequence),
                    "a rejected clipboard edit leaves the original text and history intact");
            if (editor.Send(GetAnchor) != anchor || editor.Send(GetCurrentPos) != 1) {
                std::fprintf(stderr, "Rejected %s changed selection %d/1\n", command.data(), anchor);
                retained = false;
            }
            if (command == "swap") editor.Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
            invoke();
            const auto prefix = anchor == 1 ? "中X" : command.starts_with("cut") ? "" : "X";
            Require(TestEditor::Text(&editor) == prefix + original.substr(3),
                    "retrying the clipboard edit resolves the complete character once");
            editor.Send(Undo);
            Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
                    "one Undo after retry restores the entire original buffer");
        }
    }
    Require(retained, "a rejected clipboard edit restores the exact byte offsets");
}

void CheckRejectedClipboardEdits(EditorControl& editor) {
    std::string original;
    const auto raw = AppendRawRuns(original);
    const auto multiple = editor.Send(GetMultipleSelection);
    const auto additional = editor.Send(GetAdditionalSelectionTyping);
    const auto pasteMode = editor.Send(GetMultiPaste);
    editor.Send(SetMultipleSelection, 1);
    editor.Send(SetAdditionalSelectionTyping, 0);
    editor.Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Once));
    bool retained = true;
    for (const std::string_view operation : {"cut", "cut allow line", "paste", "swap"}) {
        const bool replacing = operation == "paste" || operation == "swap";
        for (const bool insertion : {false, true}) {
            if (insertion && !replacing) continue;
            EditorCoreObservation::SetNativeText(editor, original, raw);
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSavePoint);
            editor.Send(SetSel, 5, 3);
            editor.Send(AddSelection, 0, 2);
            if (replacing) editor.Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
            // Removing the first run needs a copy of its origins as well as
            // the spare slot. Reinsertion needs only the remaining runs and a slot.
            const auto invoke = [&] {
                if (operation == "swap")
                    editor.SwapClipboard();
                else
                    editor.Send(operation == "paste" ? Paste : operation == "cut" ? Cut : CutAllowLine);
            };
            RejectAllocation(&editor, raw.size() + (insertion ? 0 : 2), invoke);
            if (TestEditor::Text(&editor) != original || editor.Send(CanUndo) || editor.Send(GetModify) ||
                editor.Send(GetUndoSequence) || *editor.RawNativeBytes() != raw || editor.Send(GetSelections) != 2 ||
                editor.Send(GetMainSelection) != 1 || editor.Send(GetSelectionNAnchor, 0) != 5 ||
                editor.Send(GetSelectionNCaret, 0) != 3 || editor.Send(GetAnchor) != 2 ||
                editor.Send(GetCurrentPos) != 0) {
                std::fprintf(stderr, "Rejected %s (insertion=%d) left %lld bytes, %lld selections\n", operation.data(),
                             insertion, static_cast<long long>(editor.Send(GetLength)),
                             static_cast<long long>(editor.Send(GetSelections)));
                retained = false;
                continue;
            }
            // Swap publishes the selection before attempting to edit the document.
            if (operation == "swap") editor.Send(CopyText, 1, reinterpret_cast<intptr_t>("X"));
            invoke();
            Require(TestEditor::Text(&editor) == (replacing ? "X" : "") + original.substr(2) &&
                        editor.RawNativeBytes()->size() == raw.size() - 1,
                    "retry edits only the main selection");
            editor.Send(Undo);
            Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) &&
                        !editor.Send(GetModify),
                    "a single Undo restores the original clipboard edit target");
        }
    }
    editor.Send(SetMultiPaste, pasteMode);
    editor.Send(SetAdditionalSelectionTyping, additional);
    editor.Send(SetMultipleSelection, multiple);
    Require(retained, "failed clipboard edits preserve both selections, bytes and history");
}

void CheckRejectedLineDeletion(EditorControl& editor) {
    std::string original = "a\rB\n\nq\n";
    const auto raw = AppendRawRuns(original);
    constexpr auto lines = std::to_underlying(Scintilla::SelectionMode::Lines);
    bool retained = true;
    for (const auto command : {Clear, DeleteBack, DeleteBackNotLine, Cut, CutAllowLine, LineCut}) {
        for (const bool blank : {false, true}) {
            // A blank selection has no text to offer through ordinary Cut.
            if (blank && (command == Cut || command == CutAllowLine)) continue;
            EditorCoreObservation::SetNativeText(editor, original, raw);
            editor.Send(EmptyUndoBuffer);
            editor.Send(SetSavePoint);
            const auto anchor = blank ? 4 : 3;
            const auto caret = blank ? 4 : 2;
            editor.Send(SetSel, anchor, caret);
            editor.Send(SetSelectionMode, lines);
            RejectAllocation(&editor, raw.size() + 1, [&] { editor.Send(command); });
            Require(TestEditor::Text(&editor) == original && !editor.Send(CanUndo) && !editor.Send(GetModify) &&
                        !editor.Send(GetUndoSequence) && *editor.RawNativeBytes() == raw,
                    "failed line deletion preserves bytes, native ranges and history");
            if (editor.Send(GetSelectionMode) != lines || editor.Send(GetAnchor) != anchor ||
                editor.Send(GetCurrentPos) != caret) {
                std::fprintf(stderr, "Rejected message %u changed whole-line selection (blank=%d)\n",
                             static_cast<unsigned>(command), blank);
                retained = false;
                continue;
            }
            editor.Send(command);
            auto expected = original;
            expected.erase(caret, 1);
            Require(TestEditor::Text(&editor) == expected, "retry deletes only the intended row");
            editor.Send(Undo);
            Require(TestEditor::Text(&editor) == original && !editor.Send(CanUndo) && *editor.RawNativeBytes() == raw,
                    "one Undo restores the original rows and native byte ranges");
        }
    }
    editor.Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Stream));
    Require(retained, "failed deletion keeps the original whole-line selection");
}

void CheckRejectedCommands(EditorControl& editor) {
    std::string original = "1 \\alpha\nB\n  b \n  aa  \n\n\nc\n\n\nd\n// one\n// two\n/* body */\n";
    original += ",word\n{\n";
    const auto raw = AppendRawRuns(original);
    bool retained = true;
    const auto check = [&](const char* command, intptr_t anchor, intptr_t caret, const auto& invoke,
                           bool rectangle = false) {
        EditorCoreObservation::SetNativeText(editor, original, raw);
        editor.Send(EmptyUndoBuffer);
        editor.Send(SetSavePoint);
        editor.Send(SetSel, anchor, caret);
        if (rectangle) {
            editor.Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Rectangle));
            editor.Send(SetRectangularSelectionAnchor, anchor);
            editor.Send(SetRectangularSelectionCaret, caret);
        }
        RejectAllocation(&editor, raw.size() + 1, invoke);
        Require(!editor.Send(GetUndoSequence), "a failed command closes its undo group");
        if (TestEditor::Text(&editor) != original || editor.Send(GetModify) || editor.Send(CanUndo) ||
            *editor.RawNativeBytes() != raw || bool(editor.Send(SelectionIsRectangle)) != rectangle ||
            editor.Send(rectangle ? GetRectangularSelectionAnchor : GetAnchor) != anchor ||
            editor.Send(rectangle ? GetRectangularSelectionCaret : GetCurrentPos) != caret) {
            std::fprintf(stderr, "Rejected %s: bytes=%lld anchor=%lld caret=%lld\n", command,
                         static_cast<long long>(editor.Send(GetLength)), static_cast<long long>(editor.Send(GetAnchor)),
                         static_cast<long long>(editor.Send(GetCurrentPos)));
            retained = false;
        }
    };
    check("enclosure", 1, 0, [&] { editor.EncloseSelection("(", ")"); });
    check("line modification", 10, 0, [&] { editor.ModifyLines("[", "]", false); });
    check("number conversion", 1, 0, [&] { editor.ConvertNumberRadix(16); });
    check("LaTeX completion", 8, 8, [&] { CompleteLatex(editor); });
    check("show hex", 1, 0, [&] { ShowHexCode(editor, std::nullopt); });
    const auto typed = [&](int ch) {
        Scintilla::NotificationData notification{};
        notification.nmhdr.code = Scintilla::Notification::CharAdded;
        notification.ch = ch;
        TypingAssistance(editor).HandleNotification(notification);
    };
    const auto comma = static_cast<intptr_t>(original.find(',')) + 1;
    const auto newline = static_cast<intptr_t>(original.find('{')) + 2;
    check("comma spacing", comma, comma, [&] { typed(','); });
    check("auto indentation", newline, newline, [&] { typed('\r'); });
    check("word completion", 8, 8, [&] {
        Scintilla::NotificationData notification{};
        notification.listCompletionMethod = Scintilla::CompletionMethods::Command;
        notification.position = 3;
        notification.text = "alphabet()";
        AcceptWordCompletion(editor, editor.GetCompletionSettings(), notification);
    });
    const auto first = static_cast<intptr_t>(original.find("  b"));
    const auto last = static_cast<intptr_t>(original.find("d\n"));
    check("Base64", first + 4, first, [&] { editor.ConvertBase64(Base64Conversion::Encode); });
    check("strip first character", first, last, [&] { editor.StripFirstCharacter(); });
    check("strip last character", last, first, [&] { editor.StripLastCharacter(); });
    auto alignment = AlignmentResult::Complete;
    check("left alignment", first + 1, last, [&] { alignment = editor.AlignLines(AlignmentMode::Left); });
    Require(alignment == AlignmentResult::EditFailed, "failed line replacement interrupts left alignment");
    check("right alignment", last, first + 1, [&] { alignment = editor.AlignLines(AlignmentMode::Right); });
    Require(alignment == AlignmentResult::EditFailed, "failed indentation interrupts right alignment");
    const auto comments = static_cast<intptr_t>(original.find("// one"));
    const auto block = static_cast<intptr_t>(original.find("/* body */"));
    check("add line comments", first + 1, last, [&] { editor.ToggleLineComments("//", true); });
    check("remove line comments", block, comments + 1, [&] { editor.ToggleLineComments("//", true); });
    const auto lexer = editor.Send(GetLexer);
    editor.Send(SetLexer, SCLEX_CPP);
    check("remove block comment", block + 3, block + 7, [&] {
        editor.Send(Colourise, 0, -1);
        const auto style = editor.Send(GetStyleIndexAt, block + 3);
        Require(style > 0, "the current lexer identifies the comment body");
        editor.ToggleBlockComments("/*", "*/", static_cast<int>(style));
    });
    editor.Send(SetLexer, lexer);
    check("strip leading", first, last, [&] { editor.StripLeadingBlanks(); });
    check("strip trailing", last, first, [&] { editor.StripTrailingBlanks(); });
    check("remove blank lines", first, last, [&] { editor.RemoveBlankLines(false); });
    check("merge blank lines", first, last + 1, [&] { editor.RemoveBlankLines(true); });
    check("padding", first + 1, last, [&] { editor.PadWithSpaces(); });
    check("indent", first + 1, last, [&] { editor.Send(LineIndent); });
    check("dedent", last, first + 1, [&] { editor.Send(LineDedent); });
    check("indent rectangle", first, first + 11, [&] { editor.Send(LineIndent); }, true);
    check("dedent rectangle", first + 11, first, [&] { editor.Send(LineDedent); }, true);
    check("enter rectangle", first, first + 11, [&] { editor.Send(NewLine); }, true);
    check("reverse enter rectangle", first + 11, first, [&] { editor.Send(NewLine); }, true);
    check("tab rectangle", first, first + 11, [&] { editor.Send(Tab); }, true);
    check("backtab rectangle", first + 11, first, [&] { editor.Send(BackTab); }, true);
    editor.Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Stream));
    check("enter", first + 1, first + 2, [&] { editor.Send(NewLine); });
    check("tab", first + 1, first + 2, [&] { editor.Send(Tab); });
    check("duplicate line", 1, 0, [&] { editor.Send(LineDuplicate); });
    check("duplicate selection", 1, 0, [&] { editor.Send(SelectionDuplicate); });
    check("transpose", 10, 9, [&] { editor.Send(LineTranspose); });
    check("reverse lines", first + 1, last, [&] { editor.Send(LineReverse); });
    check("move line down", 1, 0, [&] { editor.MoveLines(false); });
    check("move line up", 10, 9, [&] { editor.MoveLines(true); });
    check("move block down", first + 1, last, [&] { editor.MoveLines(false); });
    check("move block up", last, first + 1, [&] { editor.MoveLines(true); });
    check("move rectangle", first, first + 11, [&] { editor.MoveLines(false); }, true);
    editor.Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Stream));
    check("direct move down", first + 1, last, [&] { editor.Send(MoveSelectedLinesDown); });
    check("direct move up", last, first + 1, [&] { editor.Send(MoveSelectedLinesUp); });
    check("sort", first + 1, last, [&] { editor.SortLines(); });
    check("sort rectangle", first, first + 11, [&] { editor.SortLines(); }, true);
    editor.Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Stream));
    Require(retained, "rejected edits stop before applying later text or moving the selection");
}

void CheckRejectedDocumentChanges(EditorFrame* frame) {
    const auto path = TestFiles::TemporaryDirectory("before-clear.txt");
    const auto other = TestFiles::TemporaryDirectory("after-clear.txt");
    TestFiles::WriteBytes(path, "seed");
    TestFiles::WriteBytes(other, "new file");
    std::string original = "edited ";
    const auto raw = AppendRawRuns(original);
    bool retained = true;
    for (const std::string_view operation : {"open", "new", "encoding", "large"}) {
        EditorControl editor(frame);
        DocumentSession document(editor);
        Require(document.Load(DocumentLoad::Open{TestFiles::Filename(path), FileEncoding::Utf8}).status ==
                    OpenStatus::Opened,
                "open the original document before replacing it");
        using History = Scintilla::ChangeHistoryOption;
        editor.SetChangeHistoryOptions(std::to_underlying(History::Enabled) | std::to_underlying(History::Markers));
        editor.Send(SetUndoSelectionHistory, std::to_underlying(Scintilla::UndoSelectionHistoryOption::Enabled));
        editor.Send(SetSel, 3, 1);
        EditorCoreObservation::SetNativeText(editor, original, raw);
        const auto markers = editor.Send(MarkerGet, 0);
        Require(markers != 0, "replacement records a visible change history marker");
        editor.Send(SetSel, 4, 1);
        editor.Occurrences().FindAll("edited", Scintilla::FindOption::MatchCase, false, false);
        Require(editor.Occurrences().FindAllCount() == 1, "find the edit before replacing the document");
        const auto revision = editor.DocumentRevision();
        editor.Send(SetReadOnly, 1);
        const auto source = document.Path();
        const auto encoding = document.CurrentEncoding();
        const auto disk = document.DiskSourceEncoding();
        bool accepted = false;
        // ClearAll must reserve space for both the old and the removed native ranges.
        RejectAllocation(&editor, 2 * raw.size() + 1, [&] {
            if (operation == "open") {
                const auto result = document.Load(DocumentLoad::Open{TestFiles::Filename(other), FileEncoding::Utf8});
                accepted = result.status != OpenStatus::Failed || result.error.empty();
            } else if (operation == "new")
                accepted = document.New().status != OpenStatus::Failed;
            else if (operation == "encoding")
                accepted = document.SelectEncoding(EncodingChoice(FileEncoding::Windows1252, false, true));
            else
                accepted = document.ConvertToLargeFileMode();
        });
        const bool readOnly = editor.Send(GetReadOnly);
        editor.Send(SetReadOnly, 0);
        if (accepted || document.Path() != source || document.CurrentEncoding() != encoding ||
            document.DiskSourceEncoding() != disk || document.IsLargeFileMode() || !document.IsModified() ||
            TestEditor::Text(&editor) != original || *editor.RawNativeBytes() != raw || !readOnly ||
            !editor.Send(GetUndoCollection) || !editor.Send(CanUndo) || editor.Send(GetAnchor) != 4 ||
            editor.Send(GetCurrentPos) != 1) {
            std::fprintf(stderr, "Rejected %s: accepted=%d length=%lld modified=%d undo=%d\n", operation.data(),
                         accepted, static_cast<long long>(editor.Send(GetLength)), document.IsModified(),
                         int(editor.Send(CanUndo)));
            retained = false;
            continue;
        }
        if (editor.DocumentRevision() != revision || editor.Occurrences().FindAllCount() != 1) {
            std::fprintf(stderr, "Rejected %s invalidated the previous search results\n", operation.data());
            retained = false;
        }
        const bool keptMarkers = editor.Send(MarkerGet, 0) == markers;
        editor.Send(Undo);
        if (!keptMarkers || editor.Send(GetAnchor) != 3 || editor.Send(GetCurrentPos) != 1) {
            std::fprintf(stderr, "Rejected %s: markers retained=%d, undo selection=%lld..%lld\n", operation.data(),
                         keptMarkers, static_cast<long long>(editor.Send(GetAnchor)),
                         static_cast<long long>(editor.Send(GetCurrentPos)));
            retained = false;
        }
        Require(TestEditor::Text(&editor) == "seed" && editor.RawNativeBytes()->empty() && !document.IsModified(),
                "undo still restores the old file after a failed document change");
    }
    std::filesystem::remove(path);
    std::filesystem::remove(other);
    Require(retained, "failed document clear preserves the previous session and history");
}

void CheckNativeDocumentInsertion(EditorFrame* frame) {
    const auto path = TestFiles::TemporaryDirectory("raw-document.txt");
    std::string bytes;
    NativeByteRanges raw;
    for (int i = 0; i < 22; ++i) {
        const auto start = static_cast<intptr_t>(bytes.size());
        bytes += "\x81 ";
        raw.push_back({start, start + 1});
    }
    TestFiles::WriteBytes(path, bytes);
    const EncodingChoice gbk(FileEncoding::Gbk, false, true);
    const DocumentLoad::Open open{TestFiles::Filename(path), gbk};
    bool intact = true;
    for (const bool convert : {false, true}) {
        EditorControl editor(frame);
        DocumentSession document(editor);
        if (convert) {
            Require(document.Load(open).status == OpenStatus::Opened && *editor.RawNativeBytes() == raw,
                    "open the raw document for live storage conversion");
        } else {
            editor.Send(SetText, 0, reinterpret_cast<intptr_t>("previous"));
        }
        // Loading a complete document already has all its native ranges.
        // Rebuilding them after ClearAll used to leave an empty clean buffer.
        const auto size =
            CompletionAllocationFault::ByteVectorAllocationSize((raw.size() + 1) * sizeof(NativeByteRange));
        bool success = false;
        bool injected = false;
        {
            const CompletionAllocationFault::ScopedFailure failure(size);
            success = convert ? document.ConvertToLargeFileMode() : document.Load(open).status == OpenStatus::Opened;
            injected = failure.Injected();
        }
        if (injected || !success || document.IsLargeFileMode() != convert || TestEditor::Text(&editor) != bytes ||
            *editor.RawNativeBytes() != raw || document.IsModified() || editor.Send(CanUndo)) {
            std::fprintf(stderr, "Native load: convert=%d injected=%d success=%d length=%lld\n", convert, injected,
                         success, static_cast<long long>(editor.Send(GetLength)));
            intact = false;
            continue;
        }
        editor.Send(InsertText, 0, reinterpret_cast<intptr_t>("x"));
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == bytes && *editor.RawNativeBytes() == raw && !document.IsModified(),
                "the installed native ranges survive subsequent edits and Undo");
    }
    std::filesystem::remove(path);
    Require(intact, "opening or converting a native document must install the complete text and original byte ranges");
}

void CheckNativeEncodingBlocks() {
    constexpr size_t blockBytes = 1024 * 1024;
    for (size_t split = 1; split <= 3; ++split) {
        const std::string prefix(blockBytes - split, 'a');
        const std::string suffix(blockBytes + 101, 'b');
        const auto text = prefix + "😀" + suffix;
        const auto units = prefix.size() + 2 + suffix.size();
        const auto storage = (std::wstring(units, L' ').capacity() + 1) * sizeof(wchar_t);
        const auto allocation = CompletionAllocationFault::ByteVectorAllocationSize(storage);
        std::string encoded;
        {
            const CompletionAllocationFault::ScopedFailure failure(allocation);
            encoded = NativeBytesFromRanges(text, 0, {}, 54936);
        }
        Require(encoded == prefix + "\x94\x39\xfc\x36" + suffix,
                "native encoding keeps a four-byte character across bounded UTF-8 blocks");
        NativeByteRanges raw;
        std::string decoded;
        {
            const CompletionAllocationFault::ScopedFailure failure(allocation);
            decoded = NativeDefaultEncodingBuffer(encoded, raw, 54936);
        }
        Require(decoded == text && raw.empty(), "native decoding needs no full-document UTF-16 buffer");
        std::optional<std::string> roundTrip;
        {
            const CompletionAllocationFault::ScopedFailure failure(allocation);
            roundTrip = NativeDefaultEncodingRoundTrip(text, 54936);
        }
        Require(roundTrip == text, "switching to ANSI needs no full-document UTF-16 buffer");
        const std::string truncated = "\xf0\x9f\x98";
        const auto substitution = NativeDefaultEncodingRoundTrip(truncated, 1252);
        Require(substitution && NativeDefaultEncodingRoundTrip(prefix + truncated + suffix, 1252) ==
                                    prefix + *substitution + suffix,
                "a truncated UTF-8 sequence gets the same ANSI substitution across a block boundary");
    }
}

void CheckRejectedStartupEncoding(EditorFrame* frame) {
    using enum Scintilla::EndOfLine;
    auto* editor = frame->Editor();
    WindowRequest initial;
    initial.currentEncoding = EncodingChoice(FileEncoding::Utf8);
    Require(frame->ApplyStartupFormat(initial).empty() && frame->ApplyStartupFormat(initial).empty(),
            "reapplying the active format is successful");
    WindowRequest request;
    request.currentEncoding = EncodingChoice(FileEncoding::Windows1252, false, true);
    request.eol = CrLf;
    const std::string text = std::string(2081, 'a') + "\n";
    const auto storage = std::string(text.size() + 1, ' ').capacity() + 1;
    const auto allocation = CompletionAllocationFault::ByteVectorAllocationSize(storage);
    bool retained = true;
    for (const bool restart : {true, false}) {
        TestEditor::ResetStream(editor, text.c_str(), 7, 2, Lf);
        editor->Send(SetStatus, Ok);
        bool rejected = true;
        bool injected = false;
        {
            const CompletionAllocationFault::ScopedFailure failure(allocation);
            if (restart) {
                const auto result = frame->OpenRestartDocument({}, request.currentEncoding, {}, false, 0, 0);
                rejected = result.status == OpenStatus::Failed && !result.error.empty();
            } else
                rejected = !frame->ApplyStartupFormat(request).empty();
            injected = failure.Injected();
        }
        if (!injected || !rejected || editor->Send(GetStatus) != BadAlloc || TestEditor::Text(editor) != text ||
            editor->Send(GetEOLMode) != std::to_underlying(Lf) || frame->DocumentEncoding() != FileEncoding::Utf8 ||
            editor->Send(GetCurrentPos) != 2 || editor->Send(GetAnchor) != 7) {
            std::fprintf(stderr, "Rejected startup format: restart=%d injected=%d rejected=%d status=%lld\n", restart,
                         injected, rejected, static_cast<long long>(editor->Send(GetStatus)));
            retained = false;
        }
    }
    editor->Send(SetStatus, Ok);
    Require(retained, "failed startup encoding stops subsequent edits and reports failure to the caller");
}

void CheckRejectedLineEndings(EditorFrame* frame) {
    using enum Scintilla::EndOfLine;
    auto* editor = frame->Editor();
    std::string original = "first\nsecond\n";
    const auto raw = AppendRawRuns(original);
    bool retained = true;
    for (const bool startup : {false, true}) {
        EditorCoreObservation::SetNativeText(*editor, original, raw);
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        editor->Send(SetEOLMode, std::to_underlying(Lf));
        const auto command = frame->GetMenuBar()->FindMenuItem("File", "Windows (CR+LF)");
        Require(command != wxNOT_FOUND, "find the CRLF menu command");
        WindowRequest request;
        request.eol = CrLf;
        RejectAllocation(editor, raw.size() + 1, [&] {
            if (startup)
                retained &= !frame->ApplyStartupFormat(request).empty();
            else
                NativeSearch::Command(frame, command);
        });
        if (editor->Send(GetEOLMode) != std::to_underlying(Lf) || TestEditor::Text(editor) != original ||
            editor->Send(GetModify) || editor->Send(CanUndo) || *editor->RawNativeBytes() != raw)
            retained = false;
    }
    Require(retained, "a rejected menu or startup conversion must not change the line ending preference");
}

void CheckRejectedSaveCleanup(EditorFrame* frame) {
    const auto path = TestFiles::TemporaryDirectory("failed-cleanup.txt");
    const auto destination = TestFiles::Filename(path);
    std::string original = "first \nsecond \n";
    const auto raw = AppendRawRuns(original);
    bool retained = true;
    for (const std::string_view command : {"save", "save as", "copy"}) {
        for (const bool convert : {false, true}) {
            EditorControl editor(frame);
            DocumentSession document(editor);
            TestFiles::WriteBytes(path, "previous disk content");
            if (command == "save")
                Require(document.Load(DocumentLoad::Open{destination, FileEncoding::Utf8}).status == OpenStatus::Opened,
                        "open existing cleanup destination");
            const auto previousPath = document.Path();
            TestEditor::ResetStream(&editor, "before", 0, 0, Scintilla::EndOfLine::CrLf);
            EditorCoreObservation::SetNativeText(editor, original, raw);
            document.SetSaveCleanup({.fixLineEndings = convert, .fixTrailingBlanks = true});
            const auto save = [&] {
                if (command == "save") return document.Save();
                return command == "copy" ? document.SaveCopy(destination) : document.SaveAs(destination);
            };
            SaveResult result{};
            RejectAllocation(&editor, raw.size() + 1, [&] { result = save(); });
            if (result.status != SaveStatus::Failed || result.error.empty() ||
                TestFiles::Bytes(path) != "previous disk content" || TestEditor::Text(&editor) != original ||
                !editor.Send(GetModify) || document.Path() != previousPath || editor.Send(GetUndoSequence) ||
                *editor.RawNativeBytes() != raw) {
                std::fprintf(stderr, "Save after failed cleanup: command=%s convert=%d result=%d bytes=%zu\n",
                             command.data(), convert, static_cast<int>(result.status), TestFiles::Bytes(path).size());
                retained = false;
            }
            editor.Send(SetStatus, BadAlloc);
            Require(save().status == SaveStatus::Saved && TestFiles::Bytes(path) != "previous disk content",
                    "a retry clears the previous editor failure before applying cleanup");
        }
    }
    std::filesystem::remove(path);
    Require(retained, "failed save cleanup must stop before writing or adopting a destination");
}

class NativeByteAllocationApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "native compositor presents the provenance allocation fixture");
                CheckRejectedSearches(*frame->Editor());
                CheckCaretMergeFallback(*frame->Editor());
                CheckRejectedReplacements(*frame->Editor());
                CheckMixedRowReplacement(*frame->Editor());
                CheckSingleCompletionFailure(*frame->Editor());
                CheckReplacementInsertionFailure(*frame->Editor());
                CheckRejectedMultiCaretKeys(*frame->Editor());
                CheckRejectedCaretKeys(*frame->Editor());
                CheckRejectedLineDeletion(*frame->Editor());
                CheckRejectedClipboardEdits(*frame->Editor());
                CheckRejectedSplitClipboardEdits(*frame->Editor());
                CheckRejectedSplitEdits(*frame->Editor());
                CheckRejectedSplitCarets(*frame->Editor());
                CheckRejectedTypedEnclosure(*frame->Editor());
                CheckRejectedEnclosureSuffix(*frame->Editor());
                CheckRejectedUncomment(*frame->Editor());
                CheckRejectedCommands(*frame->Editor());
                CheckRejectedSingleRowReplacement(*frame->Editor());
                CheckRejectedColumnReplacement(*frame->Editor());
                CheckRejectedColumnInput(*frame->Editor(), false);
                CheckRejectedColumnInput(*frame->Editor(), true);
                CheckRejectedColumnInput(*frame->Editor(), true, 1);
                CheckRejectedColumnRows(*frame->Editor());
                CheckColumnAtStreamRanges(*frame->Editor());
                CheckPlainReplacementAtRanges(*frame->Editor());
                CheckTabExposedIndentation(*frame->Editor());
                CheckBlockIndentHistory(*frame->Editor());
                CheckMixedMainReplacement(*frame->Editor());
                CheckPasteEachMixedRows(*frame->Editor());
                CheckMixedColumnInput(*frame->Editor());
                CheckPublishedColumnSnapshot();
                CheckCountedColumnRows(*frame->Editor());
                CheckRejectedSingleRowTyping(*frame->Editor());
                CheckAdjacentEnter(*frame->Editor());
                CheckRejectedMixedRowKeys(*frame->Editor());
                CheckRejectedLineCopies(*frame->Editor());
                CheckRejectedCaretDeletion(*frame->Editor());
                CheckNativeEncodingBlocks();
                CheckRejectedStartupEncoding(frame);
                CheckRejectedLineEndings(frame);
                CheckRejectedSaveCleanup(frame);
                CheckRejectedDocumentChanges(frame);
                CheckNativeDocumentInsertion(frame);
                NativeByteRanges raw;
                const auto decoded = NativeDefaultEncodingBuffer(std::string(1, '\xff'), raw);
                if (NativeEncodingChoice() && decoded == std::string(1, '\xff') && raw == NativeByteRanges{{0, 1}}) {
                    CheckRecovery(frame);
                    CheckDeletionAndHistory(frame);
                    CheckRejectedFork(frame);
                    result_ = 0;
                } else {
                    std::printf("SKIP: native ACP %u does not provide this raw-origin fixture\n", GetACP());
                    result_ = SkipUnavailableProvenance;
                }
            } catch (const std::exception& error) {
                std::fprintf(stderr, "FAIL: %s\n", error.what());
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
wxIMPLEMENT_APP(NativeByteAllocationApp);
