#pragma once

#include "completion_allocation_fault.h"
#include "editor_test_helpers.h"
#include "native_transform_helpers.h"

namespace NativeByteTest {
inline constexpr auto Ok = static_cast<uintptr_t>(std::to_underlying(Scintilla::Status::Ok));
inline constexpr auto BadAlloc = static_cast<intptr_t>(std::to_underlying(Scintilla::Status::BadAlloc));

inline void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}

template <typename Operation>
void RejectAllocation(EditorControl* editor, size_t ranges, Operation operation, size_t skipMatches = 0) {
    using enum Scintilla::Message;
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

inline void TypeCharacter(EditorControl& editor, int ch) {
    wxKeyEvent event(wxEVT_CHAR);
    event.m_keyCode = event.m_uniChar = ch;
    event.SetEventObject(&editor);
    editor.GetEventHandler()->ProcessEvent(event);
}

inline NativeByteRanges AppendRawRuns(std::string& original) {
    NativeByteRanges raw;
    for (int i = 0; i < 22; ++i) {
        const auto start = static_cast<intptr_t>(original.size());
        original += "é ";
        raw.push_back({start, start + 2});
    }
    return raw;
}

void CheckSelectionEdits(EditorControl& editor);
} // namespace NativeByteTest
