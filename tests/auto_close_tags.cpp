#include "diagnostics/print.h"
#include "native_key_helpers.h"
#include "syntax/syntax_scheme.h"
#include "document/document_session.h"
#include "file_helpers.h"
#include "turkish_ctype.h"
#include <wx/timer.h>
#include <wx/wx.h>
#include <initializer_list>
#include "auto_close_tags_reference.h"
#include "auto_close_tags_encoding_reference.h"
#include <cstdio>
#include <print>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
namespace {
void Character(EditorFrame* frame, int ch, bool native) {
    auto* editor = frame->Editor();
#ifdef __WXMSW__
    (void)native;
    SendMessageW(static_cast<HWND>(editor->GetHandle()), WM_CHAR, ch, 0);
    return;
#else
    if (native) {
        NativeKeys::Shortcut(frame, '.', false, false, true);
        return;
    }
#endif
    wxKeyEvent event(wxEVT_CHAR);
    event.m_keyCode = ch;
    event.m_uniChar = ch;
    event.SetEventObject(editor);
    editor->GetEventHandler()->ProcessEvent(event);
}
void State(EditorControl* editor, const AutoCloseTagsReference::State& state) {
    using enum Scintilla::Message;
    if (NativeSearch::Text(editor) != state.text) {
        std::println(stderr, "actual='{}' expected='{}'", NativeSearch::Text(editor).c_str(), state.text);
        throw std::runtime_error("character notification must reproduce original text");
    }
    if (editor->Send(GetAnchor) != state.anchor || editor->Send(GetCurrentPos) != state.caret)
        throw std::runtime_error("original anchor and caret direction");
    if (editor->Send(GetSelections) != static_cast<intptr_t>(state.selections.size()))
        throw std::runtime_error("original selection count");
    size_t index = 0;
    for (const auto& selection : state.selections) {
        if (editor->Send(GetSelectionNAnchor, index) != selection.anchor ||
            editor->Send(GetSelectionNCaret, index) != selection.caret)
            throw std::runtime_error("original additional selection positions");
        ++index;
    }
    if (bool(editor->Send(GetModify)) != state.modified || bool(editor->Send(CanUndo)) != state.canUndo ||
        bool(editor->Send(CanRedo)) != state.canRedo)
        throw std::runtime_error("original modification and history state");
}
void EncodedFile(EditorFrame* frame, size_t index) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto& item = AutoCloseTagsEncodingReference::cases[index];
    const auto path = TestFiles::TemporaryDirectory(item.language == SyntaxLanguage::Html ? "tags.html" : "tags.xml");
    const auto before = TestFiles::Unhex(item.beforeBytes);
    TestFiles::WriteBytes(path, before);
    DocumentSession document(*editor);
    if (document.Load(DocumentLoad::Open{TestFiles::Filename(path), item.encoding}).status != OpenStatus::Opened)
        throw std::runtime_error("encoded tag fixture opens");
    ApplySyntaxLanguage(*editor, item.language);
    editor->Send(GotoPos, editor->Send(GetLength));
    editor->Send(Colourise, 0, -1);
    Character(frame, '>', false);
    State(editor, item.after);
    if (document.Encoding() != item.encoding || document.HasBom() != item.bom || editor->Send(GetEOLMode) != item.eol)
        throw std::runtime_error("tag closure preserves encoding, BOM and EOL metadata");
    if (document.Save().status != SaveStatus::Saved || TestFiles::Bytes(path) != TestFiles::Unhex(item.saved))
        throw std::runtime_error("tag closure saves exact original encoded bytes");
}
void CheckNonTagContexts(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    struct Fixture {
        SyntaxLanguage language;
        const char* prefix;
    };
    using enum SyntaxLanguage;
    bool correct = true;
    for (const auto& fixture : {Fixture{InnoSetup, "#include <common.iss"},
                                Fixture{InnoSetup, " \t#include <defs"},
                                Fixture{Verilog, "`include <header.vh"},
                                Fixture{Verilog, "\t`include <defs"},
                                Fixture{Php, "<script>a<b"},
                                Fixture{Php, "<script> a <Widget"},
                                Fixture{Html, "<x-组件"},
                                Fixture{Xml, "<ns:元素 id='a'"},
                                Fixture{Php, "<cafÉ"},
                                Fixture{Html, "<user@domain"},
                                Fixture{Xml, "<item/child"},
                                Fixture{Php, "<item$kind id='a'"},
                                Fixture{Html, "<x-{{name}}"},
                                Fixture{Html, "<div title='>'>text"},
                                Fixture{Xml, "<div title='>'/"},
                                Fixture{Html, "<!-- <div"},
                                Fixture{Xml, "<!--\n<node"},
                                Fixture{Php, "<!-- <span"},
                                Fixture{Xml, "<![CDATA[<example"},
                                Fixture{Xml, "<root><![CDATA[\n<x:node"},
                                Fixture{Html, "<script>// <example"},
                                Fixture{Html, "<style>/* <example"},
                                Fixture{Php, "<?php /* <example"},
                                Fixture{Php, "<script>/* <example"}}) {
        ApplySyntaxLanguage(*editor, fixture.language);
        editor->Send(SetText, 0, reinterpret_cast<intptr_t>(fixture.prefix));
        editor->Send(GotoPos, editor->Send(GetLength));
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        Character(frame, '>', false);
        if (NativeSearch::Text(editor) != std::string(fixture.prefix) + '>') {
            std::println(stderr, "Unexpected closing tag: {}", NativeSearch::Text(editor));
            correct = false;
            continue;
        }
        editor->Send(Undo);
        if (NativeSearch::Text(editor) != fixture.prefix || editor->Send(CanUndo) || editor->Send(GetModify))
            throw std::runtime_error("one Undo restores the input before the literal greater-than");
    }
    if (!correct) throw std::runtime_error("only a complete supported tag name may generate an end tag");
}
void CheckQuotedAttributes(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    for (const auto language : {SyntaxLanguage::Html, SyntaxLanguage::Xml, SyntaxLanguage::Php}) {
        ApplySyntaxLanguage(*editor, language);
        for (const std::string& prefix : {std::string("<div title=\""), std::string("<div title='a "),
                                          std::string("<div title=\"a '"), std::string("<div title='a\nb")}) {
            for (const auto* suffix : {"", " data", "b\">", "b'>"}) {
                const auto before = prefix + suffix;
                const auto position = prefix.size();
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>(before.c_str()));
                editor->Send(GotoPos, position);
                editor->Send(EmptyUndoBuffer);
                editor->Send(SetSavePoint);
                Character(frame, '>', false);
                if (NativeSearch::Text(editor) != prefix + '>' + suffix ||
                    editor->Send(GetCurrentPos) != static_cast<intptr_t>(position + 1))
                    throw std::runtime_error("typing > inside a quoted attribute must not insert a closing tag");
                editor->Send(Undo);
                if (NativeSearch::Text(editor) != before || editor->Send(GetModify) || editor->Send(CanUndo))
                    throw std::runtime_error("one Undo restores the original attribute");
            }
        }
        for (const std::string& prefix : {
                 std::string("<div\tid='a'"),
                 std::string("<div\nid='a'"),
                 std::string("<div title=\"\""),
                 std::string("<div title='x'"),
                 std::string("<div v-if=\"x<limit\""),
                 std::string("<div title='a<b<c'"),
                 std::string("<div title=\"<br\""),
                 std::string("<div title='中文'"),
                 std::string("<div v-if=\"x>limit\""),
                 std::string("<div title='a>b>c'"),
                 std::string("<div title=\"<br>\" id='a'"),
                 std::string("<div title='a\n>b'"),
                 std::string("<!-- <example> --><div title='x'"),
                 std::string("<![CDATA[<example>]]><div title='x'"),
             }) {
            editor->Send(SetText, 0, reinterpret_cast<intptr_t>(prefix.c_str()));
            editor->Send(GotoPos, editor->Send(GetLength));
            editor->Send(EmptyUndoBuffer);
            editor->Send(SetSavePoint);
            Character(frame, '>', false);
            if (NativeSearch::Text(editor) != prefix + "></div>" ||
                editor->Send(GetCurrentPos) != std::ssize(prefix) + 1) {
                std::println(stderr, "Wrong tag after attribute: {}", NativeSearch::Text(editor));
                throw std::runtime_error("a completed attribute allows closure of the outer tag only");
            }
            editor->Send(Undo);
            if (NativeSearch::Text(editor) != prefix + '>')
                throw std::runtime_error("the first Undo removes only the generated closing tag");
            editor->Send(Undo);
            if (NativeSearch::Text(editor) != prefix || editor->Send(GetModify) || editor->Send(CanUndo))
                throw std::runtime_error("the second Undo restores the tag and its quoted attributes");
        }
        // Only the quoted '<' is inside the original 511-byte scan window.
        const auto prefix = "<div title=\"<" + std::string(508, 'a') + "\"";
        editor->Send(SetText, 0, reinterpret_cast<intptr_t>(prefix.c_str()));
        editor->Send(GotoPos, editor->Send(GetLength));
        Character(frame, '>', false);
        if (NativeSearch::Text(editor) != prefix + '>')
            throw std::runtime_error("a quoted less-than at the look-back limit cannot start a tag");
    }
}
void CheckPhpAttributes(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    ApplySyntaxLanguage(*editor, SyntaxLanguage::Php);
    const auto check = [&](const std::string& before, bool close) {
        editor->Send(SetText, 0, reinterpret_cast<intptr_t>(before.c_str()));
        const auto pos = editor->Send(GetLength);
        editor->Send(GotoPos, pos);
        editor->Send(EmptyUndoBuffer);
        Character(frame, '>', false);
        const auto expected = before + (close ? "></div>" : ">");
        if (NativeSearch::Text(editor) != expected || editor->Send(GetCurrentPos) != pos + 1) {
            std::println(stderr, "PHP attribute expected [{}] actual [{}]", expected, NativeSearch::Text(editor));
            throw std::runtime_error("close only the outer HTML tag after embedded PHP");
        }
        if (close) {
            editor->Send(Undo);
            if (NativeSearch::Text(editor) != before + '>')
                throw std::runtime_error("the first Undo removes only the generated closing tag after PHP");
        }
        editor->Send(Undo);
        if (NativeSearch::Text(editor) != before || editor->Send(CanUndo))
            throw std::runtime_error("Undo leaves the PHP expression and attribute intact");
    };
    check("<div title=\"<?= $title ?>\"", true);
    check("<div class='x<?php echo $x; ?>y'", true);
    check("<div <?= $x > 0 ? 'hidden' : '' ?>", true);
    check("<div title='<?= $a ?><?= $b ?>'", true);
    check("<div title=\"<?= '<?php ?> <span>' ?>\" id='x'", true);
    check("<div title=\"<?= $title ?>", false);
    check("<div title='x<?php echo $x; ?>y", false);
    check("<div title='<?= $a ?><?= $b ?>", false);
    check("<div><?= $title ?>", false);
    check("<?xml version='1.0' ?>", false);
    check("<div <?= $attrs ?> /", false);
    constexpr size_t MaxPrefixBytes = 511 - 1; // The typed '>' is part of the scan window.
    const std::string tag = "<div", suffix = "<?= $attrs ?>";
    const auto limit = tag + std::string(MaxPrefixBytes - tag.size() - suffix.size(), ' ') + suffix;
    check(limit, true);
    check(limit + " ", false);
}
void CheckHtmlVoidTags(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    ApplySyntaxLanguage(*editor, SyntaxLanguage::Html);
    const TurkishCtype locale;
    for (const auto* prefix : {"<IMG", "<Input", "<LINK"}) {
        editor->Send(SetText, 0, reinterpret_cast<intptr_t>(prefix));
        editor->Send(GotoPos, editor->Send(GetLength));
        editor->Send(Colourise, 0, -1);
        Character(frame, '>', false);
        if (NativeSearch::Text(editor) != std::string(prefix) + '>')
            throw std::runtime_error("HTML void tags use ASCII case rules regardless of locale");
    }
}
void CheckHistory(EditorControl* editor, const AutoCloseTagsReference::State& after,
                  std::initializer_list<AutoCloseTagsReference::State> undo,
                  std::initializer_list<AutoCloseTagsReference::State> redo) {
    State(editor, after);
    for (const auto& state : undo) {
        editor->Send(Scintilla::Message::Undo);
        State(editor, state);
    }
    for (const auto& state : redo) {
        editor->Send(Scintilla::Message::Redo);
        State(editor, state);
    }
}
void OriginalCase(EditorFrame* frame, size_t index) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto& item = AutoCloseTagsReference::cases[index];
    std::println("case {:d} language={:d} ch={:d}", index, static_cast<int>(std::to_underlying(item.language)),
                 item.character);
    editor->Send(SetReadOnly, 0);
    ApplySyntaxLanguage(*editor, item.language);
    editor->Send(SetUndoSelectionHistory, 0);
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(item.before));
    editor->Send(SetSel, item.anchor, item.position);
    if (item.extraCaret >= 0) editor->Send(AddSelection, item.extraCaret, item.extraAnchor);
    editor->Send(SetOvertype, item.overtype);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    editor->Send(SetUndoSelectionHistory, 3);
    editor->Send(Colourise, 0, -1);
    editor->Send(SetReadOnly, item.readOnly);
    Character(frame, item.character, std::string_view(item.before) == "<div" && !item.readOnly);
    std::string saved = item.saved;
    // The pinned editor mistook the quoted '>' for the end of the tag.
    // Preserve the original capture and verify both edits in markup modes.
    if (item.undo.size() == 1 && (item.language == SyntaxLanguage::Html || item.language == SyntaxLanguage::Xml) &&
        std::string_view(item.before) == R"(<div data="a>b")") {
        saved = R"(<div data="a>b"></div>)";
        const auto caret = item.after.caret;
        const auto end = std::ssize(saved);
        auto typed = item.after;
        typed.canRedo = true;
        CheckHistory(editor, {saved.c_str(), caret, caret, true, true, false, {{caret, caret}}},
                     {typed, *item.undo.begin()}, {typed, {saved.c_str(), end, end, true, true, false, {{end, end}}}});
    } else {
        CheckHistory(editor, item.after, item.undo, item.redo);
    }
    DocumentSession document(*editor);
    const auto path = TestFiles::TemporaryDirectory("auto-close-tags.txt");
    if (document.SaveCopy(TestFiles::Filename(path)).status != SaveStatus::Saved || TestFiles::Bytes(path) != saved)
        throw std::runtime_error("saved bytes must match the completed document");
}
class AutoCloseTagsApp final : public wxApp {
public:
    bool OnInit() override {
        frame_ = new EditorFrame;
        frame_->ShowWithoutActivating();
        timer_.SetOwner(this);
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Step(); }, timer_.GetId());
        CallAfter([this] {
            NativeKeys::AfterPresentation(frame_, [this](bool presented) {
                if (presented) {
                    Step();
                    return;
                }
                DiagnosticPrint::Print(stderr, "FAIL: owned editor must be presented for native typing\n");
                Finish();
            });
        });
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }
    int OnExit() override { return result_; }

private:
    void Step() {
        try {
            if (next_ == 0) {
                CheckNonTagContexts(frame_);
                CheckQuotedAttributes(frame_);
                CheckPhpAttributes(frame_);
                CheckHtmlVoidTags(frame_);
            }
            if (next_ < AutoCloseTagsReference::cases.size()) {
                OriginalCase(frame_, next_++);
                if (next_ == AutoCloseTagsReference::cases.size())
                    frame_->Editor()->Send(Scintilla::Message::SetReadOnly, 0);
            } else {
                EncodedFile(frame_, next_++ - AutoCloseTagsReference::cases.size());
            }
            if (next_ < AutoCloseTagsReference::cases.size() + AutoCloseTagsEncodingReference::cases.size()) {
                // Return to the native loop between independent cases so input,
                // painting and accessibility requests can run.
                if (!timer_.StartOnce(1)) throw std::runtime_error("schedule the next automatic tag-closure case");
                return;
            }
            std::puts("PASS: original character notifications, styles, read-only state and Undo/Redo");
            result_ = 0;
        } catch (const std::exception& error) {
            DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
        }
        Finish();
    }
    void Finish() {
        timer_.Stop();
        frame_->Destroy();
        ExitMainLoop();
    }
    EditorFrame* frame_ = nullptr;
    wxTimer timer_;
    size_t next_ = 0;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(AutoCloseTagsApp);
