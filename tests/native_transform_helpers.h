#pragma once

#include "app/editor_frame.h"
#include "editor/editor_control.h"
#include "file_helpers.h"
#include <format>
#include <utility>

struct EditorCoreObservation {
    static void ReplaceNativeTarget(EditorControl& editor, std::string_view bytes, NativeByteRanges ranges) {
        editor.ReplaceTargetWithNativeBytes(bytes, std::move(ranges));
    }
    static void SetNativeText(EditorControl& editor, std::string_view bytes, NativeByteRanges ranges) {
        editor.Send(Scintilla::Message::TargetWholeDocument);
        ReplaceNativeTarget(editor, bytes, std::move(ranges));
    }
};

#ifdef __WXMSW__
namespace TestFiles {
// Two isolated GBK lead bytes become valid UTF-8 when joined. Save must
// still use the original bytes after a command rebuilds the surrounding text.
inline void CheckNativeTransform(EditorFrame* frame, const std::filesystem::path& path, const std::string& before,
                                 const std::string& after, const auto& transform) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    DocumentSession document(editor);
    WriteBytes(path, "seed");
    const EncodingChoice nativeGbk(FileEncoding::Gbk, false, true);
    if (document.Load(DocumentLoad::Open{Filename(path), nativeGbk}).status != OpenStatus::Opened)
        throw std::runtime_error("open a native GBK document");
    const auto source = static_cast<intptr_t>(before.find("\xc2\x81"));
    EditorCoreObservation::SetNativeText(editor, before, {{source, source + 2}});
    editor.Send(SetEOLMode, static_cast<uintptr_t>(Scintilla::EndOfLine::Lf));
    const auto check = [&](const std::string& expected) {
        const auto start = static_cast<intptr_t>(expected.find("\xc2\x81"));
        if (*editor.RawNativeBytes() != NativeByteRanges{{start, start + 2}})
            throw std::runtime_error(
                std::format("{} expected native range at {}, got {} for {} bytes (lexer {})", path.filename().string(),
                            start, editor.RawNativeBytes()->empty() ? -1 : editor.RawNativeBytes()->front().start,
                            editor.Send(GetLength), editor.Send(GetLexer)));
        if (document.Save().status != SaveStatus::Saved || Bytes(path) != expected)
            throw std::runtime_error(std::format("{} expected {} bytes on disk, got {}", path.filename().string(),
                                                 expected.size(), Bytes(path).size()));
    };
    check(before);
    transform(editor);
    check(after);
    editor.Send(Undo);
    check(before);
    editor.Send(Redo);
    check(after);
}
} // namespace TestFiles
#endif
