#include "syntax_menu_helpers.h"
#include "diagnostics/print.h"
#include "status_helpers.h"
#include "app/editor_frame.h"
#include "app/dialogs/feedback_dialog.h"
#include "editor_test_helpers.h"
#include "encoding_dialog_helpers.h"
#include "file_helpers.h"
#include "settings/settings_store.h"
#include <wx/wx.h>
#include <wx/menu.h>
#include <wx/timer.h>
#include "native_key_helpers.h"
#include "native_dialog_helpers.h"
#include "native_search_helpers.h"
#include "file_command_driver.h"
#include <wx/statusbr.h>
#include <cstdio>
#include <print>
#include <functional>
#include <stdexcept>
#include <utility>

namespace {
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void Command(EditorFrame* frame, const char* label) {
    const int id = frame->GetMenuBar()->FindMenuItem("File", label);
    Require(id != wxNOT_FOUND, "File Encoding must expose the delivered destination choice");
    wxCommandEvent command(wxEVT_MENU, id);
    frame->GetEventHandler()->ProcessEvent(command);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
}
void FormatOnly(EditorFrame* frame) {
    using enum Scintilla::Message;
    const auto path = TestFiles::TemporaryDirectory("current-encoding.txt");
    TestFiles::WriteBytes(path, "a\r\nb\n");
    Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
            "format fixture opens");
    auto* editor = frame->Editor();
    TestEditor::Append(frame, "x");
    editor->Send(Undo);
    editor->Send(SetSel, 3, 1);
    Command(frame, "UTF-8 BOM");
    Require(frame->DocumentHasBom() && frame->GetTitle().StartsWith("*") && frame->GetMenuBar()->IsEnabled(wxID_SAVE) &&
                StatusMetadata(frame).Contains("UTF-8 (BOM)") && !editor->Send(GetModify) && editor->Send(CanRedo) &&
                editor->Send(GetAnchor) == 3 && editor->Send(GetCurrentPos) == 1 &&
                TestEditor::Text(frame) == "a\r\nb\n" && TestFiles::Bytes(path) == "a\r\nb\n",
            "encoding-only change must enable Save and retain live text, selection, redo and disk");
    Command(frame, "UTF-8");
    Require(!frame->GetTitle().StartsWith("*") && !frame->GetMenuBar()->IsEnabled(wxID_SAVE),
            "returning to original encoding clears encoding-only modification");
    Command(frame, "UTF-8 BOM");
    Require(frame->Save().status == SaveStatus::Saved &&
                TestFiles::Bytes(path) == "\x{ef}\x{bb}\x{bf}"
                                          "a\r\nb\n" &&
                !frame->GetTitle().StartsWith("*") && editor->Send(CanRedo),
            "Save writes the selected BOM and commits identity while retaining redo");
    std::puts("PASS: destination format changes preserve history and commit independent exact bytes");
}
void Picker(EditorFrame* frame, bool native) {
    using Scintilla::Message;
    const auto path = TestFiles::TemporaryDirectory("picker.txt");
    TestFiles::WriteBytes(path, "live\r\n");
    Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
            "picker fixture opens");
    TestEditor::Append(frame, "x");
    frame->Editor()->Send(Message::Undo);
    TestFiles::WriteBytes(path, "external");
    {
        auto driver = EncodingDialogs::Picker::Current("UTF-16LE");
        if (native)
            NativeKeys::Shortcut(frame, WXK_F9, false);
        else
            Command(frame, "More...");
        driver.Stop();
        Require(driver.shown == 1 && driver.found && driver.initial == "UTF-8" &&
                    frame->DocumentEncoding() == FileEncoding::Utf16Le && !frame->DocumentHasBom() &&
                    TestEditor::Text(frame) == "live\r\n" && frame->Editor()->Send(Message::CanRedo) &&
                    TestFiles::Bytes(path) == "external",
                "More/F9 selects the live destination without reading or writing disk and keeps redo");
    }
    {
        auto driver = EncodingDialogs::Picker::Current("Simplified Chinese (GBK, GB2312)", wxID_CANCEL);
        Command(frame, "More...");
        driver.Stop();
        Require(driver.shown == 1 && driver.found && driver.initial == "UTF-16LE" &&
                    frame->DocumentEncoding() == FileEncoding::Utf16Le && frame->GetTitle().StartsWith("*"),
                "picker Cancel retains selected encoding and pending state");
    }
    Require(frame->Save().status == SaveStatus::Saved &&
                TestFiles::Bytes(path) == std::string("l\0i\0v\0e\0\r\0\n\0", 12),
            "BOM-less UTF-16LE saves exact independently specified bytes");
    std::puts("PASS: More/F9 live destination picker, cancellation and exact UTF-16 bytes");
}
void BigEndian(EditorFrame* frame, bool native) {
    using Scintilla::Message;
    const auto path = TestFiles::TemporaryDirectory("big-endian-destination.txt");
    const auto copy = TestFiles::TemporaryDirectory("big-endian-copy.txt");
    const auto renamed = TestFiles::TemporaryDirectory("big-endian-renamed.txt");
    const std::string utf8 = "A中😀\r\nB\nC\r";
    const std::string bytes("\0A\x{4e}\x{2d}\x{d8}\x{3d}\x{de}\0\0\r\0\n\0B\0\n\0C\0\r", 20);
    TestFiles::WriteBytes(path, utf8);
    Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
            "UTF-16BE destination fixture opens");
    TestEditor::Append(frame, "x");
    frame->Editor()->Send(Message::Undo);
    Command(frame, "UTF-16BE BOM");
    Require(frame->DocumentEncoding() == FileEncoding::Utf16Be && frame->DocumentHasBom() &&
                StatusMetadata(frame).Contains("UTF-16BE (BOM)") && frame->GetTitle().StartsWith("*") &&
                frame->Editor()->Send(Message::CanRedo),
            "direct UTF-16BE BOM choice updates live identity and preserves redo");
    Require(frame->SaveCopy(TestFiles::Filename(copy)).status == SaveStatus::Saved &&
                TestFiles::Bytes(copy) == "\x{fe}\x{ff}" + bytes && TestFiles::Bytes(path) == utf8 &&
                frame->DocumentIsModified(),
            "Save Copy writes exact UTF-16BE BOM bytes without committing the original identity");
    Require(frame->SaveAs(TestFiles::Filename(TestFiles::TemporaryDirectory())).status == SaveStatus::Failed &&
                frame->DocumentPath() == TestFiles::Filename(path) && frame->DocumentIsModified() &&
                frame->DocumentEncoding() == FileEncoding::Utf16Be && frame->DocumentHasBom() &&
                frame->Editor()->Send(Message::CanRedo) && TestEditor::Text(frame) == utf8 &&
                TestFiles::Bytes(path) == utf8,
            "failed UTF-16BE write retains path, pending encoding, live history and original bytes");
    Require(frame->Save({}, SaveTimeMode::Original).status == SaveStatus::Saved &&
                TestFiles::Bytes(path) == "\x{fe}\x{ff}" + bytes && !frame->DocumentIsModified(),
            "Save with Original Time commits exact UTF-16BE BOM bytes");
    {
        auto driver = EncodingDialogs::Picker::Current("UTF-16BE");
        if (native)
            NativeKeys::Shortcut(frame, WXK_F9, false);
        else
            Command(frame, "More...");
        driver.Stop();
        Require(driver.shown == 1 && driver.found && driver.initial == "UTF-16BE with BOM" &&
                    frame->DocumentEncoding() == FileEncoding::Utf16Be && !frame->DocumentHasBom() &&
                    frame->Editor()->Send(Message::CanRedo) && TestEditor::Text(frame) == utf8,
                "F9 selects BOM-less UTF-16BE without changing live text or redo");
    }
    Require(frame->SaveAs(TestFiles::Filename(renamed)).status == SaveStatus::Saved &&
                TestFiles::Bytes(renamed) == bytes && !frame->DocumentIsModified(),
            "Save As writes selected BOM-less UTF-16BE");
    {
        auto driver = EncodingDialogs::Picker::Current("UTF-16BE with BOM");
        Command(frame, "More...");
        driver.Stop();
        Require(driver.found && driver.initial == "UTF-16BE" && frame->DocumentHasBom(),
                "F9 offers both UTF-16BE destinations");
    }
    Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(renamed) == "\x{fe}\x{ff}" + bytes,
            "Save adds exactly the selected UTF-16BE BOM");
    Require(frame->NewDocument(), "saved UTF-16BE document closes cleanly");
    frame->SelectEncoding(EncodingChoice(FileEncoding::Utf16Be));
    TestEditor::Append(frame, utf8);
    Require(frame->SaveFirst(TestFiles::Filename(path)).status == SaveStatus::Saved && TestFiles::Bytes(path) == bytes,
            "first Save writes BOM-less UTF-16BE");
    frame->Editor()->Send(Message::SelectAll);
    const int identifier = frame->GetMenuBar()->FindMenuItem("Edit", "Encoding Identifier");
    wxCommandEvent insert(wxEVT_MENU, identifier);
    frame->GetEventHandler()->ProcessEvent(insert);
    Require(TestEditor::Text(frame) == "UTF-16BE", "encoding identifier distinguishes BOM-less UTF-16BE");
    frame->Editor()->Send(Message::Undo);
    Command(frame, "UTF-16BE BOM");
    frame->Editor()->Send(Message::SelectAll);
    frame->GetEventHandler()->ProcessEvent(insert);
    Require(TestEditor::Text(frame) == "UTF-16BE BOM", "encoding identifier distinguishes UTF-16BE BOM");
    frame->Editor()->Send(Message::Undo);
    Require(frame->Save().status == SaveStatus::Saved, "finish UTF-16BE format-only change");
    std::puts("PASS: UTF-16BE direct/F9 identities, all save variants, EOL bytes, redo and encoding identifiers");
}
class ConversionPrompt final : public wxTimer {
public:
    int shown = 0;
    bool accept = false;
    wxString title = "Encoding Conversion";
    std::function<void()> onPrompt;
    ConversionPrompt() { Start(40); }
    void Notify() override {
        for (auto* window : wxTopLevelWindows) {
            auto* dialog = wxDynamicCast(window, wxDialog);
            if (!dialog || !dialog->IsShown() || !dialog->IsModal() || dialog->GetTitle() != title) continue;
            PrepareResponse();
            NativeSearch::Click(dialog, accept ? wxID_YES : wxID_NO);
            return;
        }
#ifdef __WXMSW__
        EnumThreadWindows(
            GetCurrentThreadId(),
            [](HWND window, LPARAM data) -> BOOL {
                auto& driver = *reinterpret_cast<ConversionPrompt*>(data);
                wchar_t title[128]{};
                GetWindowTextW(window, title, static_cast<int>(std::size(title)));
                if (IsWindowVisible(window) && wxString(title) == driver.title) {
                    driver.PrepareResponse();
                    SendMessageW(window, TDM_CLICK_BUTTON, driver.accept ? IDYES : IDNO, 0);
                }
                return TRUE;
            },
            reinterpret_cast<LPARAM>(this));
#elif defined(__WXGTK__)
        GList* windows = gtk_window_list_toplevels();
        for (auto* item = windows; item; item = item->next) {
            auto* widget = GTK_WIDGET(item->data);
            if (GTK_IS_MESSAGE_DIALOG(widget) && gtk_widget_get_visible(widget) &&
                wxString::FromUTF8(gtk_window_get_title(GTK_WINDOW(widget))) == title) {
                PrepareResponse();
                NativeDialogs::Respond(widget, accept ? GTK_RESPONSE_YES : GTK_RESPONSE_NO);
            }
        }
        g_list_free(windows);
#endif
    }

private:
    void PrepareResponse() {
        ++shown;
        if (auto callback = std::exchange(onPrompt, {})) {
            // Consume the callback before native response handling can dispatch more events.
            Stop();
            callback();
        }
    }
};
#ifdef __WXMSW__
void HiddenModalObservation(EditorFrame* frame) {
    FeedbackDialog dialog(frame, Feedback::ConvertAnsi, "Observe an answered encoding prompt.", false);
    ConversionPrompt driver;
    driver.accept = true;
    bool observed = false;
    bool hiddenModal = false;
    driver.onPrompt = [&] {
        wxTheApp->CallAfter([&] {
            observed = true;
            hiddenModal =
                dialog.IsModal() && !dialog.IsShown() && !IsWindowVisible(static_cast<HWND>(dialog.GetHandle()));
            // NativeSearch::Click yields after the real EndModal/Hide, before
            // ShowModal unwinds. Re-observe that exact native lifetime boundary.
            if (hiddenModal) driver.Notify();
        });
    };
    const auto choice = dialog.Choose();
    driver.Stop();
    Require(observed && hiddenModal && !dialog.IsModal(),
            "real answered native prompt is hidden while modal until ShowModal unwinds");
    if (!choice.accepted || driver.shown != 1)
        std::println(stderr, "Hidden modal observation: accepted={:d} shown={:d}", choice.accepted, driver.shown);
    Require(choice.accepted && driver.shown == 1,
            "hidden answered native dialog must not be counted as a second visible prompt");
    std::puts("PASS: native conversion observer ignores the same answered hidden modal before ShowModal returns");
}
#endif
void AnsiTransition(EditorFrame* frame) {
    using enum Scintilla::Message;
    const auto native = NativeEncodingChoice();
    if (!native) return;
    const auto path = TestFiles::TemporaryDirectory("ansi-transition.txt");
    TestFiles::WriteBytes(path, "a中😀\r\n");
    Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
            "ANSI fixture opens");
    auto* editor = frame->Editor();
    TestEditor::Append(frame, "x");
    editor->Send(Undo);
    editor->Send(MarkerAdd, 0, 0);
    editor->Send(SetSel, 1, 4);
    editor->Send(SetReadOnly, 1);
    {
        ConversionPrompt driver;
        const bool changed = frame->SelectEncoding(*native);
        driver.Stop();
        Require(!changed && driver.shown == 1 && TestEditor::Text(frame) == "a中😀\r\n" && editor->Send(GetReadOnly) &&
                    editor->Send(GetUndoActions) && editor->Send(MarkerGet, 0) && editor->Send(GetAnchor) == 1 &&
                    editor->Send(GetCurrentPos) == 4 && !frame->GetTitle().StartsWith("*"),
                "cancelled ANSI confirmation retains text, identity, selection, read-only, markers and history");
    }
    {
        ConversionPrompt driver;
        driver.accept = true;
        Require(frame->SelectEncoding(*native), "accepted ANSI conversion changes identity");
        driver.Stop();
        const std::string expected = native->encoding == FileEncoding::Gbk    ? "a中??\r\n"
                                     : native->encoding == FileEncoding::Utf8 ? "a中😀\r\n"
                                                                              : "a???\r\n";
        const bool converted = native->encoding != FileEncoding::Utf8;
        if (const auto actualText = TestEditor::Text(frame);
            driver.shown != 1 || actualText != expected || bool(editor->Send(GetReadOnly)) != !converted ||
            bool(editor->Send(GetUndoActions)) != !converted || bool(editor->Send(MarkerGet, 0)) != !converted ||
            !frame->GetTitle().StartsWith("*")) {
            const auto hex = [](const std::string& text) {
                constexpr char digits[] = "0123456789abcdef";
                std::string result;
                for (const unsigned char byte : text) {
                    result += digits[byte >> 4];
                    result += digits[byte & 0xf];
                }
                return result;
            };
            std::println(stderr,
                         "ANSI conversion diagnostic: shown={:d} native_encoding={:d} converted={:d} read_only={:d} "
                         "undo_actions={:d} markers={:d} title={} expected_utf8_hex={} actual_utf8_hex={}",
                         driver.shown, std::to_underlying(native->encoding), converted,
                         static_cast<long long>(editor->Send(GetReadOnly)),
                         static_cast<long long>(editor->Send(GetUndoActions)),
                         static_cast<long long>(editor->Send(MarkerGet, 0)), frame->GetTitle().utf8_str().data(),
                         hex(expected).c_str(), hex(actualText).c_str());
        }
        Require(driver.shown == 1 && TestEditor::Text(frame) == expected &&
                    bool(editor->Send(GetReadOnly)) == !converted && bool(editor->Send(GetUndoActions)) == !converted &&
                    bool(editor->Send(MarkerGet, 0)) == !converted && frame->GetTitle().StartsWith("*"),
                "accepted ANSI conversion follows native loss and clears protection, markers and history");
    }
    {
        ConversionPrompt driver;
        driver.accept = true;
        frame->SelectEncoding(EncodingChoice(FileEncoding::Utf8));
        driver.Stop();
        Require(driver.shown == 1 && frame->GetTitle().StartsWith("*"),
                "ANSI crossing invalidates original encoding even when returning to the original format");
    }
    Require(frame->Save().status == SaveStatus::Saved, "ANSI transition fixture saves before the next scenario");
    std::puts("PASS: ANSI confirmation, native conversion and original history reset");
}
void AnsiTransitionAfterModalEdit(EditorFrame* frame) {
    using enum Scintilla::Message;
    const auto native = NativeEncodingChoice();
    if (!native) return;
    const auto path = TestFiles::TemporaryDirectory("ansi-modal-edit.txt");
    auto* editor = frame->Editor();
    struct Edit {
        const char* before;
        const char* after;
    };
    for (const auto& edit : {Edit{"old", "replacement ASCII text\n"}, Edit{"original ASCII text\n", ""}}) {
        TestFiles::WriteBytes(path, edit.before);
        Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
                "modal encoding edit fixture opens");
        ConversionPrompt driver;
        driver.accept = true;
        driver.onPrompt = [frame, editor, after = edit.after] {
            TestEditor::ResetStream(editor, after);
            TestEditor::Append(frame, "x");
            editor->Send(Undo);
            editor->Send(SetReadOnly, 1);
        };
        const bool changed = frame->SelectEncoding(*native);
        driver.Stop();
        const bool modified = edit.after[0] != '\0';
        const bool retained = native->encoding == FileEncoding::Utf8;
        Require(changed && driver.shown == 1 && TestEditor::Text(frame) == edit.after &&
                    frame->DocumentEncoding() == native->encoding && !frame->DocumentHasBom() &&
                    StatusMetadata(frame).Contains("ANSI") && frame->DocumentIsModified() == modified &&
                    frame->GetTitle().StartsWith("*") == modified &&
                    frame->GetMenuBar()->IsEnabled(wxID_SAVE) == modified,
                "accepted modal encoding choice uses replacement text length and refreshes encoding and dirty UI");
        Require(bool(editor->Send(GetUndoActions)) == retained && bool(editor->Send(GetReadOnly)) == retained &&
                    frame->DocumentPath() == TestFiles::Filename(path) && TestFiles::Bytes(path) == edit.before,
                "modal encoding choice applies native history rules to replacement state without saving it");
        editor->Send(SetReadOnly, 0);
        Require(bool(editor->Send(CanRedo)) == retained, "modal replacement redo follows native conversion rules");
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == edit.after,
                "modal replacement saves independently specified ASCII bytes without truncation or padding");
    }
    std::puts("PASS: real modal encoding confirmation applies the replacement text and current document state");
}
void EncodingAfterFileSwitch(EditorFrame* frame) {
    using enum Scintilla::Message;
    const auto path = TestFiles::TemporaryDirectory("different-document.txt");
    TestFiles::WriteBytes(path, "other text");
    auto* editor = frame->Editor();
    const auto switchFile = [&] {
        Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
                "open a different document during the encoding dialog");
        TestEditor::Append(frame, "!");
        editor->Send(Undo);
    };
    const auto unchanged = [&] {
        return frame->DocumentPath() == TestFiles::Filename(path) && frame->DocumentEncoding() == FileEncoding::Utf8 &&
               !frame->DocumentIsModified() && TestEditor::Text(frame) == "other text" && editor->Send(CanRedo);
    };
    {
        auto driver = EncodingDialogs::Picker::Current("UTF-16LE");
        wxTheApp->CallAfter(switchFile);
        Command(frame, "More...");
        driver.Stop();
        Require(driver.shown == 1 && driver.found && unchanged(),
                "a previous file's encoding picker cannot change the newly opened document");
    }
    if (const auto native = NativeEncodingChoice()) {
        const auto first = TestFiles::TemporaryDirectory("before-conversion.txt");
        TestFiles::WriteBytes(first, "first");
        Require(frame->Open(TestFiles::Filename(first), FileEncoding::Utf8).status == OpenStatus::Opened,
                "open the source of the ANSI conversion prompt");
        ConversionPrompt driver;
        driver.accept = true;
        driver.onPrompt = switchFile;
        const bool changed = frame->SelectEncoding(*native);
        driver.Stop();
        Require(driver.shown == 1 && !changed && unchanged(),
                "an ANSI warning for a different file cannot convert the new document or clear its history");
    }
}
void SaveVariants(EditorFrame* frame) {
    const auto source = TestFiles::TemporaryDirectory("save-source.txt");
    const auto copy = TestFiles::TemporaryDirectory("save-copy.txt");
    const auto renamed = TestFiles::TemporaryDirectory("save-as.txt");
    TestFiles::WriteBytes(source, "中\r\n");
    Require(frame->Open(TestFiles::Filename(source), FileEncoding::Utf8).status == OpenStatus::Opened,
            "save source opens");
    TestSyntax::SelectScheme(frame, "Python");
    Require(frame->SelectEncoding(EncodingChoice(FileEncoding::Gbk)) &&
                !frame->SelectEncoding(EncodingChoice(FileEncoding::Gbk)),
            "selecting current format is a no-op");
    Require(frame->SaveCopy(TestFiles::Filename(copy)).status == SaveStatus::Saved &&
                TestFiles::Bytes(copy) == "\x{d6}\x{d0}\r\n" && TestFiles::Bytes(source) == "中\r\n" &&
                frame->DocumentPath() == TestFiles::Filename(source) && frame->GetTitle().StartsWith("*") &&
                TestSyntax::SchemeSelected(frame, "Python"),
            "Save Copy writes pending GBK without committing identity, modification or language");
    Require(frame->SaveAs(std::nullopt).status == SaveStatus::Cancelled && frame->GetTitle().StartsWith("*") &&
                frame->SaveAs(TestFiles::Filename(TestFiles::TemporaryDirectory())).status == SaveStatus::Failed &&
                frame->GetTitle().StartsWith("*") && frame->DocumentEncoding() == FileEncoding::Gbk,
            "cancelled and failed saves retain pending encoding");
    Require(frame->SaveAs(TestFiles::Filename(renamed)).status == SaveStatus::Saved &&
                TestFiles::Bytes(renamed) == "\x{d6}\x{d0}\r\n" && !frame->GetTitle().StartsWith("*"),
            "Save As commits the pending format");
    frame->SelectEncoding(EncodingChoice(FileEncoding::Utf16Le, true));
    Require(frame->Save({}, SaveTimeMode::Original).status == SaveStatus::Saved &&
                TestFiles::Bytes(renamed) == std::string("\x{ff}\x{fe}\x{2d}\x{4e}\r\0\n\0", 8) &&
                !frame->GetTitle().StartsWith("*"),
            "Save with Original Time writes the selected BOM and codec");
    Require(frame->NewDocument(), "clean saved document can be replaced");
    frame->SelectEncoding(EncodingChoice(FileEncoding::Utf8, true));
    TestEditor::Append(frame, "😀");
    const auto first = TestFiles::TemporaryDirectory("first.txt");
    Require(frame->SaveFirst(TestFiles::Filename(first)).status == SaveStatus::Saved &&
                TestFiles::Bytes(first) == "\x{ef}\x{bb}\x{bf}😀",
            "first Save writes chosen UTF-8 BOM");
    frame->SelectEncoding(EncodingChoice(FileEncoding::Gbk));
    Require(frame->Save([] { return EncodingLossChoice::Cancel; }).status == SaveStatus::Cancelled &&
                frame->GetTitle().StartsWith("*") && frame->DocumentEncoding() == FileEncoding::Gbk &&
                TestFiles::Bytes(first) == "\x{ef}\x{bb}\x{bf}😀",
            "loss cancellation retains pending GBK and original bytes");
    frame->SelectEncoding(EncodingChoice(FileEncoding::Utf8, true));
    Require(!frame->GetTitle().StartsWith("*"), "loss cancellation did not commit original encoding");
    std::puts("PASS: all save variants commit or retain pending format at the original transaction boundary");
}
void EmptyRules(EditorFrame* frame) {
    using Scintilla::Message;
    Require(frame->NewDocument(), "empty cases start clean");
    TestEditor::Append(frame, "x");
    frame->Editor()->Send(Message::Undo);
    frame->SelectEncoding(EncodingChoice(FileEncoding::Utf8, true));
    Require(!frame->GetTitle().StartsWith("*") && frame->Editor()->Send(Message::CanRedo),
            "empty Untitled adopts BOM choice while retaining redo");
    const auto path = TestFiles::TemporaryDirectory("empty.txt");
    TestFiles::WriteBytes(path, "");
    Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
            "named empty opens");
    frame->SelectEncoding(EncodingChoice(FileEncoding::Utf16Le));
    Require(!frame->GetTitle().StartsWith("*"), "empty named format without changed BOM stays unmodified");
    frame->SelectEncoding(EncodingChoice(FileEncoding::Utf16Le, true));
    Require(frame->GetTitle().StartsWith("*"), "empty named added BOM is modified");
    {
        NativeDialogs::FileCommandDriver driver(NativeDialogs::FileDialogProfile::Open, wxID_CANCEL);
        Require(!frame->NewDocument(), "format-only pending change participates in New decision");
        driver.Stop();
        Require(driver.prompts == 1 && frame->DocumentPath() == TestFiles::Filename(path) && frame->DocumentHasBom(),
                "cancelled New keeps pending empty BOM");
    }
    Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == "\x{ff}\x{fe}",
            "empty named Save writes the BOM alone");
    frame->SelectEncoding(EncodingChoice(FileEncoding::Utf16Be, true));
    Require(frame->DocumentIsModified() && frame->GetMenuBar()->IsEnabled(wxID_SAVE),
            "a different byte order changes the saved BOM even with no text");
    frame->SelectEncoding(EncodingChoice(FileEncoding::Utf16Le, true));
    Require(!frame->DocumentIsModified(), "returning to the saved BOM restores the clean state");
    frame->SelectEncoding(EncodingChoice(FileEncoding::Utf16Le));
    Require(frame->DocumentIsModified(), "removing the only bytes in a file needs saving");
    TestSyntax::SelectScheme(frame, "Python");
    Require(frame->DocumentIsModified() && !frame->DocumentHasBom() && TestFiles::Bytes(path) == "\x{ff}\x{fe}",
            "switching schemes cannot acknowledge an unsaved BOM removal");
    frame->SelectEncoding(EncodingChoice(FileEncoding::Utf16Be, true));
    Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == "\x{fe}\x{ff}" &&
                !frame->DocumentIsModified(),
            "saving the empty document commits the new BOM bytes");
    TestEditor::Append(frame, "x");
    frame->Editor()->Send(Message::SelectAll);
    frame->Editor()->Send(Message::Clear);
    frame->SelectEncoding(EncodingChoice(FileEncoding::Gbk));
    Require(frame->GetTitle().StartsWith("*") && frame->Editor()->Send(Message::CanUndo),
            "empty-by-editing retains text modification and Undo when changing format");
    Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path).empty(), "empty GBK saves no BOM");
    if (const auto native = NativeEncodingChoice()) {
        {
            ConversionPrompt driver;
            driver.accept = true;
            frame->SelectEncoding(*native);
            driver.Stop();
        }
        TestEditor::Append(frame, "x");
        frame->Editor()->Send(Message::Undo);
        ConversionPrompt driver;
        Require(!frame->SelectEncoding(EncodingChoice(FileEncoding::Utf8)) && frame->Editor()->Send(Message::CanRedo),
                "empty ANSI document with history requires confirmation before history loss");
        driver.Stop();
        Require(driver.shown == 1, "empty ANSI conversion displays its separate confirmation");
    }
    std::puts("PASS: original named/Untitled/emptied document BOM and modification rules");
}
void FormatOnlyDecisions(EditorFrame* frame) {
    const auto path = TestFiles::TemporaryDirectory("watched-format.txt");
    TestFiles::WriteBytes(path, "kept live");
    Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
            "watcher source opens");
    frame->SelectEncoding(EncodingChoice(FileEncoding::Utf8, true));
    {
        NativeDialogs::FileCommandDriver driver(NativeDialogs::FileDialogProfile::Open, wxID_CANCEL);
        Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Cancelled,
                "Open asks before discarding a format-only change");
        frame->Close();
        driver.Stop();
        Require(driver.prompts == 2 && !frame->IsBeingDeleted() && frame->DocumentHasBom() &&
                    frame->DocumentIsModified(),
                "cancelled Open and Close retain the format-only modification");
    }
    FileWatchingOptions options{FileWatchingMode::AutoReload};
    frame->Editor()->Send(Scintilla::Message::SelectAll);
    frame->Editor()->Send(Scintilla::Message::Clear);
    frame->SelectEncoding(EncodingChoice(FileEncoding::Utf16Le));
    frame->Editor()->Send(Scintilla::Message::Undo);
    Require(frame->DocumentIsModified() && !frame->Editor()->Send(Scintilla::Message::GetModify),
            "Undo restores the original text while the changed encoding still needs saving");
    options.checkInterval = 20;
    options.autoReloadDelay = 20;
    frame->SetFileWatchingOptions(options);
    ConversionPrompt driver;
    driver.title = "File Change Notification";
    TestFiles::WriteBytes(path, "external disk replacement");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
    while (!driver.shown && std::chrono::steady_clock::now() < deadline) {
        wxYield();
        wxMilliSleep(10);
    }
    driver.Stop();
    frame->SetFileWatchingOptions({FileWatchingMode::None});
    Require(driver.shown == 1 && TestEditor::Text(frame) == "kept live" &&
                frame->DocumentEncoding() == FileEncoding::Utf16Le && !frame->DocumentHasBom() &&
                frame->DocumentIsModified() && !frame->Editor()->Send(Scintilla::Message::GetModify),
            "automatic watcher prompts and retains pending format when external reload is declined");
    frame->SelectEncoding(EncodingChoice(FileEncoding::Utf16Le, true));
    frame->Editor()->Send(Scintilla::Message::SelectAll);
    const int identifier = frame->GetMenuBar()->FindMenuItem("Edit", "Encoding Identifier");
    Require(identifier != wxNOT_FOUND, "Encoding Identifier command is delivered");
    wxCommandEvent insert(wxEVT_MENU, identifier);
    frame->GetEventHandler()->ProcessEvent(insert);
    Require(TestEditor::Text(frame) == "UTF-16LE BOM" && StatusMetadata(frame).Contains("UTF-16LE (BOM)"),
            "Encoding Identifier and status report the chosen live encoding and BOM");
    std::puts("PASS: Open, Close and automatic file watching use effective format-only modification");
}
class CurrentEncodingApp final : public wxApp {
public:
    bool OnInit() override {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        settings_.values.warnLineEndings = false;
        settings_.values.fileWatching.mode = FileWatchingMode::None;
        auto* frame = new EditorFrame(&settings_);
        frame->Show();
        wxString mode;
        const bool native = wxGetEnv("WXNOTEPAD_CURRENT_ENCODING_NATIVE_KEYS", &mode) && mode == "1";
        auto run = [this, frame, native](bool ready) {
            try {
                Require(ready, "encoding fixture is presented on the private display");
#ifdef __WXMSW__
                HiddenModalObservation(frame);
#endif
                FormatOnly(frame);
                Picker(frame, native);
                BigEndian(frame, native);
                AnsiTransition(frame);
                AnsiTransitionAfterModalEdit(frame);
                EncodingAfterFileSwitch(frame);
                SaveVariants(frame);
                EmptyRules(frame);
                FormatOnlyDecisions(frame);
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
            }
            frame->Destroy();
            ExitMainLoop();
        };
        if (native)
            NativeKeys::AfterPresentation(frame, std::move(run));
        else
            CallAfter([run = std::move(run)] { run(true); });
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
wxIMPLEMENT_APP(CurrentEncodingApp);
