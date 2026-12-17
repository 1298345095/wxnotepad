#include "editor/editor_control.h"
#include "editor/platform/clipboard.h"
#include "completion_allocation_fault.h"
#include <new>
#include "diagnostics/print.h"
#include <string_view>
#include <SciLexer.h>
#include <array>
#include "app/editor_frame.h"
#include "app/paste_board.h"
#include "editor_test_helpers.h"
#include "protected_style.h"
#include "file_helpers.h"
#include "clipboard_peer_response.h"
#include "clipboard_peer_observation.h"
#include "native_focus_helpers.h"
#include "native_search_helpers.h"
#include "native_key_helpers.h"
#include "native_transform_helpers.h"
#include "encoded_file_helpers.h"
#include "settings/settings_store.h"
#include "windows_failure_capture.h"
#include <wx/wx.h>
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/ffile.h>
#include <wx/filename.h>
#include <wx/process.h>
#include <wx/stdpaths.h>
#include "steady_stopwatch.h"
#include <cstdio>
#include <print>
#include <chrono>
#include <exception>
#include <stdexcept>
#include <functional>
#include <memory>
#include <vector>
#include <utility>
#ifdef __WXMSW__
#include <windows.h>
#include <wx/dnd.h>
#endif
#ifdef __WXGTK__
#include <gtk/gtk.h>
#endif

namespace {
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void SettleClipboard() {
    // Desktop clipboard synchronizers can briefly open the native clipboard
    // after our owned fixture changes. Never inspect or log previous contents.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
    while (std::chrono::steady_clock::now() < deadline) {
        wxYield();
        wxMilliSleep(10);
    }
}
std::string Text(EditorControl* editor) {
    using Scintilla::Message;
    std::string text(static_cast<size_t>(editor->Send(Message::GetLength)) + 1, '\0');
    editor->Send(Message::GetText, text.size(), reinterpret_cast<intptr_t>(text.data()));
    text.pop_back();
    return text;
}
class Peer {
public:
    void OfferText(std::string_view bytes, const char* command = "utility-offer") {
        {
            wxFFile file(directory_ + "/offer.txt", "wb");
            Require(file.IsOpened() && file.Write(bytes.data(), bytes.size()) == bytes.size(),
                    "write owned native text offer");
        }
        Require(Request(command) == "ready", "independent process publishes literal Unicode offer");
    }
    std::string SavedText() const {
        wxFFile file(directory_ + "/received.txt", "rb");
        Require(file.IsOpened(), "open independently saved native clipboard bytes");
        std::string bytes(static_cast<size_t>(file.Length()), '\0');
        Require(file.Read(bytes.data(), bytes.size()) == bytes.size(),
                "read independently saved native clipboard bytes");
        return bytes;
    }
    void PreserveSavedText(const wxString& filename) const {
        Require(wxCopyFile(directory_ + "/received.txt", filename, true), "retain peer's independent clipboard bytes");
    }
    Peer(EditorFrame* frame, EditorControl* editor) : frame_(frame), editor_(editor) {
        directory_ = wxFileName::CreateTempFileName("wxnotepad-clipboard-");
        wxRemoveFile(directory_);
        Require(wxMkdir(directory_), "create owned peer IPC directory");
        wxFileName executable(wxStandardPaths::Get().GetExecutablePath());
        executable.SetName("clipboard_peer");
        wxString launch = "\"" + executable.GetFullPath() + "\" \"" + directory_ + "\"";
#ifdef __WXMSW__
        launch += wxString::Format(" %lu", wxGetProcessId());
#endif
        process_ = wxExecute(launch, wxEXEC_ASYNC);
        Require(process_ > 0, "launch independent native text clipboard peer");
    }
    Peer(const Peer&) = delete;
    Peer& operator=(const Peer&) = delete;
    ~Peer() {
        if (std::uncaught_exceptions() > 0)
            NativeFailure::Capture("clipboard", {static_cast<long>(wxGetProcessId()), process_});
        try {
            Request("quit");
        } catch (const std::exception& error) {
            DiagnosticPrint::Print(stderr, "Clipboard peer shutdown failed: {}\n", error.what());
        } catch (...) {
            std::fputs("Clipboard peer shutdown failed: unknown exception\n", stderr);
        }
        wxFileName::Rmdir(directory_, wxPATH_RMDIR_RECURSIVE);
    }
    wxString Request(const wxString& command) {
#ifdef __WXMSW__
        const bool peerGrant =
            NativeFocus::GrantTo(static_cast<HWND>(frame_->GetHandle()), static_cast<DWORD>(process_));
#endif
        if (wxFileExists(directory_ + "/response")) wxRemoveFile(directory_ + "/response");
        {
            wxFFile file(directory_ + "/request.tmp", "wb");
            Require(file.Write(command, wxConvUTF8), "write peer request");
        }
        Require(wxRenameFile(directory_ + "/request.tmp", directory_ + "/request", true), "publish peer request");
        const auto responseDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        const auto received = ClipboardPeerResponse::Wait(directory_ + "/response", responseDeadline);
        if (!received) {
            wxString stage;
            wxFFile file(directory_ + "/peer-stage", "rb");
            if (file.IsOpened()) file.ReadAll(&stage, wxConvUTF8);
            ClipboardPeerObservation::Failure("editor.response", editor_, process_);
            std::println(stderr, "Peer timeout: alive={:d} request={:d} response.tmp={:d} stage={}",
                         wxProcess::Exists(static_cast<int>(process_)), wxFileExists(directory_ + "/request"),
                         wxFileExists(directory_ + "/response.tmp"), stage.utf8_string().c_str());
            const auto bounds = frame_->GetScreenRect();
            const auto dpi = frame_->GetDPI();
            std::println(
                stderr, "Editor at timeout: shown={:d} active={:d} focus={:d} bounds={:d},{:d},{:d},{:d} dpi={:d},{:d}",
                frame_->IsShown(), frame_->IsActive(), editor_->HasFocus(), bounds.x, bounds.y, bounds.width,
                bounds.height, dpi.x, dpi.y);
            throw std::runtime_error("independent peer response timeout: " + command.ToStdString());
        }
        wxString response = *received;
        if (response == "failed" || response == "native focus unavailable" ||
            response == "native gesture unavailable" || response == "native clipboard unavailable")
            throw std::runtime_error("independent peer " + command.ToStdString() + ": " + response.ToStdString());
        if (command == "copy") SettleClipboard();
        if (command == "paste") response.Replace("\r\n", "\n");
        const auto title = frame_->GetTitle();
        const auto focusTitle = wxString::Format("wxnotepad clipboard focus: editor [%lu]", wxGetProcessId());
        frame_->SetTitle(focusTitle);
        wxString privateFocusFile;
        if (wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &privateFocusFile)) {
            wxFFile file(privateFocusFile, "wb");
            file.Write("editor");
        }
#ifdef __WXMSW__
        // Raise() uses this same API. Retain its result so a hosted failure
        // distinguishes a rejected activation from subsequent focus loss.
        const auto beforeRaise = GetForegroundWindow();
        const bool accepted = SetForegroundWindow(static_cast<HWND>(frame_->GetHandle())) != FALSE;
        const auto afterRaise = GetForegroundWindow();
#else
        frame_->Raise();
#endif
        editor_->SetFocus();
#ifdef __WXMSW__
        const auto afterFocus = GetForegroundWindow();
#endif
        const auto activationDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        bool acknowledged = privateFocusFile.empty();
        while (std::chrono::steady_clock::now() < activationDeadline) {
            if (!privateFocusFile.empty()) {
                wxString pending;
                wxFFile file(privateFocusFile, "rb");
                file.ReadAll(&pending);
                acknowledged = pending.empty();
            }
            // The peer's first map can take native focus before this process
            // dispatches its deactivate event. Keep the request until the driver
            // claims it, and process native events before trusting cached focus.
            wxYield();
            if (acknowledged && HasNativeFocus()) break;
            wxMilliSleep(10);
        }
        if (!acknowledged || !HasNativeFocus()) {
#ifdef __WXMSW__
            std::println(stderr,
                         "Clipboard activation: peerGrant={:d} accepted={:d} before={} afterRaise={} afterFocus={} "
                         "foreground={}",
                         peerGrant, accepted, static_cast<void*>(beforeRaise), static_cast<void*>(afterRaise),
                         static_cast<void*>(afterFocus), static_cast<void*>(GetForegroundWindow()));
            wxString receipt;
            wxFFile handoff(directory_ + "/peer-foreground", "rb");
            if (handoff.IsOpened() && handoff.ReadAll(&receipt, wxConvUTF8))
                std::println(stderr, "Peer foreground grant: {}", receipt.utf8_string());
            DWORD foregroundTimeout = 0;
            if (SystemParametersInfoW(SPI_GETFOREGROUNDLOCKTIMEOUT, 0, &foregroundTimeout, 0))
                std::println(stderr, "Foreground lock timeout at failure: {} ms", foregroundTimeout);
#endif
            throw std::runtime_error("editor must receive actual native focus after peer command: " +
                                     command.ToStdString());
        }
        frame_->SetTitle(title);
        SettleClipboard();
        return response;
    }

private:
    bool HasNativeFocus() const {
#ifdef __WXMSW__
        // wxWidgets checks focus within this process; also require the desktop's
        // foreground window before continuing the cross-process exchange.
        if (GetForegroundWindow() != static_cast<HWND>(frame_->GetHandle())) return false;
#endif
        return frame_->IsActive() && editor_->HasFocus();
    }
    wxString directory_;
    long process_ = 0;
    EditorFrame* frame_;
    EditorControl* editor_;
};
void Gesture(EditorControl* editor) {
    wxString focusFile;
    if (!wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &focusFile)) return;
    bool received = false;
    wxEvtHandler nativeEvents;
    nativeEvents.Bind(wxEVT_KEY_UP, [&received](wxKeyEvent& event) {
        if (event.GetKeyCode() == WXK_SHIFT) received = true;
        event.Skip();
    });
    editor->PushEventHandler(&nativeEvents);
    {
        wxFFile file(focusFile, "wb");
        file.Write("gesture");
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!received && std::chrono::steady_clock::now() < deadline) {
        wxYield();
        wxMilliSleep(10);
    }
    editor->PopEventHandler(false);
    Require(received, "private native modifier gesture must be received before clipboard ownership changes");
}
void Key(EditorControl* editor, int key, bool shift = false, bool control = true) {
    Gesture(editor);
    wxKeyEvent event(wxEVT_KEY_DOWN);
    event.m_keyCode = key;
    event.m_controlDown = control;
    event.m_shiftDown = shift;
    event.SetEventObject(editor);
    editor->GetEventHandler()->ProcessEvent(event);
}
void Menu(EditorFrame* frame, int id) {
    if (id == wxID_COPY || id == wxID_CUT || id == wxID_PASTE) Gesture(frame->Editor());
    wxCommandEvent event(wxEVT_MENU, id);
    frame->GetEventHandler()->ProcessEvent(event);
}
#ifdef __WXGTK__
std::string NativeClipboardFormats(GtkClipboard* clipboard) {
    std::string formats;
    GdkAtom* targets = nullptr;
    gint count = 0;
    if (gtk_clipboard_wait_for_targets(clipboard, &targets, &count)) {
        for (int i = 0; i < count; ++i) {
            auto* name = gdk_atom_name(targets[i]);
            if (name) {
                formats += name;
                formats += ' ';
                g_free(name);
            }
        }
    }
    g_free(targets);
    return formats;
}
#endif
void NonTextOffer(EditorControl* editor) {
#ifdef __WXGTK__
    auto* clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    std::string formats;
    TestClock::StopWatch watch;
    do {
        formats = NativeClipboardFormats(clipboard);
        if (formats.find("application/x-wxnotepad-test") != std::string::npos) break;
        wxYield();
        wxMilliSleep(20);
    } while (watch.Time() < 2000);
    const bool nativeText = gtk_clipboard_wait_is_text_available(clipboard);
    const bool editorText = editor->Send(Scintilla::Message::CanPaste);
    std::println(stderr, "Owned offer targets: {}; GTK text={:d}; editor CanPaste={:d}", formats.c_str(), nativeText,
                 editorText);
    Require(formats.find("application/x-wxnotepad-test") != std::string::npos,
            "owned non-text MIME offer has not arrived at the focused editor");
    Require(nativeText == editorText, "editor CanPaste must agree with independent GTK native text availability");
    Require(!nativeText, "non-text fixture is still accompanied by native text targets");
#endif
    Require(!editor->Send(Scintilla::Message::CanPaste), "CanPaste rejects non-text clipboard");
}
void TextOffer(EditorControl* editor) {
#ifdef __WXGTK__
    auto* clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    TestClock::StopWatch watch;
    bool nativeText = false;
    do {
        nativeText = gtk_clipboard_wait_is_text_available(clipboard);
        if (nativeText) break;
        wxYield();
        wxMilliSleep(20);
    } while (watch.Time() < 2000);
    const bool editorText = editor->Send(Scintilla::Message::CanPaste);
    std::println(stderr, "New text offer: GTK text={:d}; editor CanPaste={:d}", nativeText, editorText);
    Require(nativeText, "new stock text MIME offer has not arrived at the focused editor");
    Require(editorText == nativeText, "editor CanPaste must agree with the new native text offer");
#endif
}
void Shapes(EditorFrame* frame, EditorControl* editor, Peer& peer, bool readinessOnly = false) {
    using Scintilla::Message;
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("first\nmiddle\nlast"));
    editor->Send(Message::GotoPos, 2);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame->GetMenuBar()->IsEnabled(wxID_COPY) && frame->GetMenuBar()->IsEnabled(wxID_CUT),
            "built-in Visual Studio mode enables current-line Copy/Cut with an empty selection");
    editor->Send(Message::EmptyUndoBuffer);
    editor->Send(Message::SetSavePoint);
    Menu(frame, wxID_COPY);
    SettleClipboard();
    Require(peer.Request("shape-read") == "line" && peer.SavedText() == "first\n",
            "default empty-selection Copy publishes the current line and original line tags");
    Require(Text(editor) == "first\nmiddle\nlast" && editor->Send(Message::GetCurrentPos) == 2 &&
                !editor->Send(Message::CanUndo) && !editor->Send(Message::GetModify),
            "current-line Copy preserves bytes, caret and history");
    editor->Send(Message::GotoPos, 8);
    Menu(frame, wxID_CUT);
    Require(Text(editor) == "first\nlast" && editor->Send(Message::GetCurrentPos) == 8,
            "default empty-selection Cut removes the middle line and retains the next line's column");
    if (readinessOnly) return;
    editor->Send(Message::Undo);
    Require(Text(editor) == "first\nmiddle\nlast" && !editor->Send(Message::GetModify) &&
                !editor->Send(Message::CanUndo),
            "one Undo restores current-line Cut and save point");
    editor->Send(Message::Redo);
    Require(Text(editor) == "first\nlast", "Redo restores current-line Cut");
    editor->Send(Message::GotoPos, 8);
    Key(editor, 'C');
    SettleClipboard();
    Require(peer.Request("shape-read") == "line" && peer.SavedText() == "last",
            "Ctrl+C follows the same current-line option as Copy menu");
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("A\t中文Z\nB\t日本Q"));
    editor->Send(Message::SetEOLMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::EndOfLine::Lf)));
    editor->Send(Message::SetRectangularSelectionAnchor, 1);
    editor->Send(Message::SetRectangularSelectionCaret, 18);
    Gesture(editor);
    editor->Send(Message::Copy);
    SettleClipboard();
    Require(peer.Request("shape-read") == "rectangle", "separate native peer receives original rectangle marker");
#ifdef __WXMSW__
    Require(peer.SavedText() == "\t中文\n\t日本", "peer independently saves exact rectangle Unicode/tab bytes");
#else
    Require(peer.SavedText() == "\t中文\n\t日本\n", "peer independently saves exact rectangle Unicode/tab bytes");
#endif
    peer.PreserveSavedText("clipboard-shape-peer.txt");
    std::puts("PASS: native rectangle marker and independent saved Unicode bytes");
    const auto load = [editor](const char* text, intptr_t start, intptr_t end) {
        using enum Scintilla::Message;
        editor->Send(SetText, 0, reinterpret_cast<intptr_t>(text));
        editor->Send(SetSel, start, end);
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
    };
    const auto paste = [editor, &peer](const char* offer) {
        const auto response = peer.Request(offer);
        if (response != "ready") throw std::runtime_error(std::string(offer) + ": " + response.ToStdString());
        editor->Send(Message::Paste);
    };
    const auto undo = [editor](const char* before) {
        using enum Scintilla::Message;
        editor->Send(Undo);
        Require(Text(editor) == before && !editor->Send(GetModify) && !editor->Send(CanUndo),
                "one Undo restores shape paste and save point");
        editor->Send(Redo);
    };
    load("A\t中文Z\nB\t日本Q", 0, 0);
    editor->Send(Message::SetRectangularSelectionAnchor, 1);
    editor->Send(Message::SetRectangularSelectionCaret, 18);
    Gesture(editor);
    editor->Send(Message::Cut);
    Require(Text(editor) == "AZ\nBQ", "rectangle Cut removes the selected Unicode/tab columns");
    SettleClipboard();
    Require(peer.Request("shape-read") == "rectangle", "rectangle Cut publishes native rectangle meaning");
    undo("A\t中文Z\nB\t日本Q");
    for (const bool board : {false, true}) {
        const auto append = [&] {
            const auto result = board ? editor->CapturePasteBoardClipboard() : editor->ImportStartupClipboard();
            Require(result == StartupClipboardResult::Imported, "append the peer clipboard");
        };
        load("seed\r", 1, 1);
        peer.OfferText("text");
        append();
        Require(Text(editor) == "seed\r\r\ntext\n", "the leading separator stays distinct from an existing CR");
        undo("seed\r");
        load("seed", 1, 1);
        Require(peer.Request("shape-rectangle") == "ready", "offer a rectangle for clipboard append");
        append();
        const std::string expected = "seed\n中文\tX\n日本\tY\n";
        Require(Text(editor) == expected, "append the final newline after all clipboard rectangle rows");
        Require(editor->Send(Message::GetCurrentPos) == editor->Send(Message::GetLength),
                "a clipboard append leaves the caret at document end");
        undo("seed");
        Require(Text(editor) == expected, "Redo restores the complete rectangular append");
        Require(peer.Request("shape-line") == "ready", "offer copied lines without a final newline");
        for (const auto end : {1, 3}) {
            load("seed", 1, end);
            append();
            Require(Text(editor) == (board ? "seed\n中文\tX\n日本\tY\n" : "seed\n中文\tX\n日本\tY\n\n"),
                    "append honors the line marker independently of the previous selection");
            undo("seed");
        }
    }
    load("ab12\ncd34", 2, 2);
    paste("shape-rectangle");
    Require(Text(editor) == "ab中文\tX12\ncd日本\tY34", "rectangle inserts each Unicode/tab row at the same column");
    undo("ab12\ncd34");
    const auto saved = wxFileName::GetCwd() + "/clipboard-shape-editor.txt";
    const auto saveResult = frame->SaveAs(saved);
    if (saveResult.status != SaveStatus::Saved)
        std::println(stderr, "Rectangle Save As failed (status {}, path {}): {}", std::to_underlying(saveResult.status),
                     saved.utf8_string(), saveResult.error.utf8_string());
    Require(saveResult.status == SaveStatus::Saved, "save actual rectangle edit result");
    {
        wxFFile file(saved, "rb");
        std::string bytes(static_cast<size_t>(file.Length()), '\0');
        Require(file.Read(bytes.data(), bytes.size()) == bytes.size() && bytes == "ab中文\tX12\ncd日本\tY34",
                "independent disk bytes retain rectangle Unicode and tabs");
    }
    load("ab12\ncd34", 2, 2);
    paste("shape-both");
    Require(Text(editor) == "ab中文\tX12\ncd日本\tY34", "rectangle wins over line metadata");
    {
        TestEditor::ProtectedStyle style(editor);
        bool retained = true;
        for (const bool rectangle : {false, true}) {
            constexpr auto input = "ab12\nab34";
            const auto caret = rectangle ? 2 : 7;
            const auto insertion = rectangle ? 7 : 5;
            load(input, caret, caret);
            style.Protect(insertion - 1);
            style.Protect(insertion);
            paste(rectangle ? "shape-rectangle" : "shape-line");
            editor->SwapClipboard();
            if (Text(editor) != input || editor->Send(Message::CanUndo) || editor->Send(Message::GetModify) ||
                editor->Send(Message::GetCurrentPos) != caret || !EditorClipboard::HasText()) {
                std::println(stderr, "Protected {} paste produced <{}>", rectangle ? "rectangle" : "line",
                             Text(editor));
                retained = false;
            }
            load(input, caret, caret);
            style.Protect(insertion);
            style.Protect(insertion + 1);
            editor->Send(Message::Paste);
            Require(Text(editor) == (rectangle ? "ab中文\tX12\nab日本\tY34" : "ab12\n中文\tX\n日本\tY\nab34"),
                    "shaped paste may insert just before a protected span");
            undo(input);
        }
        Require(retained, "a protected line start or subsequent column blocks the entire shaped paste");
        constexpr auto lines = std::to_underlying(Scintilla::SelectionMode::Lines);
        for (const auto input : {std::string_view("A\nB\nC"), std::string_view("A\r\nB\nC")}) {
            load(input.data(), 0, 1);
            editor->Send(Message::SetSelectionMode, lines);
            style.Protect(input.size() - 2);
            style.Protect(input.size() - 1);
            paste("shape-rectangle");
            Require(Text(editor) == input && !editor->Send(Message::CanUndo) && !editor->Send(Message::GetModify) &&
                        editor->Send(Message::GetSelectionMode) == lines,
                    "removing a whole row must not shift a rectangle paste into a protected later row");
            TestEditor::RequireSelection(editor, 0, 1, "blocked rectangular paste keeps the whole line selected");
            editor->Send(Message::ReplaceRectangular, 3, reinterpret_cast<intptr_t>("X\nY"));
            Require(Text(editor) == input && !editor->Send(Message::CanUndo) &&
                        editor->Send(Message::GetSelectionMode) == lines,
                    "direct rectangular replacement also checks the row after the removed line ending");
            load(input.data(), 0, 1);
            editor->Send(Message::SetSelectionMode, lines);
            style.Protect(input.size() - 1);
            editor->Send(Message::Paste);
            Require(Text(editor) == "中文\tXB\n日本\tYC", "a rectangle may start its second row at a protected edge");
            undo(input.data());
        }
        using enum Scintilla::Message;
        constexpr auto input = "abc\nabc\nabc";
        for (const bool reverse : {false, true}) {
            load(input, 0, 0);
            editor->Send(SetRectangularSelectionAnchor, reverse ? 5 : 2);
            editor->Send(SetRectangularSelectionCaret, reverse ? 2 : 5);
            style.Protect(8);
            style.Protect(9);
            editor->Send(ReplaceRectangular, 5, reinterpret_cast<intptr_t>("X\nY\nZ"));
            Require(Text(editor) == input && !editor->Send(CanUndo) && editor->Send(SelectionIsRectangle) &&
                        editor->Send(GetRectangularSelectionAnchor) == (reverse ? 5 : 2) &&
                        editor->Send(GetRectangularSelectionCaret) == (reverse ? 2 : 5),
                    "rectangle replacement projects the top row's left edge beyond the selected rows");
        }
        editor->Send(SetMultipleSelection, 1);
        editor->Send(SetAdditionalSelectionTyping, 1);
        for (const bool direct : {false, true}) {
            load(input, 1, 2);
            editor->Send(AddSelection, 8, 4);
            editor->Send(SetMainSelection, 0);
            style.Protect(8);
            style.Protect(9);
            if (direct)
                editor->Send(ReplaceRectangular, 3, reinterpret_cast<intptr_t>("X\nY"));
            else
                paste("shape-rectangle");
            Require(Text(editor) == input && !editor->Send(CanUndo) && !editor->Send(GetModify) &&
                        editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 0,
                    "a removed secondary row shifts the protected destination for rectangular paste");
        }
        editor->Send(SetAdditionalSelectionTyping, 0);
        editor->Send(ReplaceRectangular, 3, reinterpret_cast<intptr_t>("X\nY"));
        Require(Text(editor) == "aXc\naYbc\nabc", "discarded secondary selections do not shift projected rows");
        undo(input);
        load(input, 1, 2);
        editor->Send(AddSelection, 4, 8);
        editor->Send(SetMainSelection, 0);
        editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Each));
        style.Protect(9);
        style.Protect(10);
        paste("shape-rectangle");
        Require(Text(editor) == "a中文\tXc\na日本\tYbc", "paste after removing a row may touch a protected edge");
        undo(input);
    }
    for (const char* offer : {"shape-line", "shape-vsline"}) {
        load("ab12\ncd34", 2, 2);
        paste(offer);
        Require(Text(editor) == "中文\tX\n日本\tY\nab12\ncd34",
                "line paste inserts at current line start and adds missing EOL");
        Require(editor->Send(Message::GetCurrentPos) == 20, "line paste retains original caret content offset");
        undo("ab12\ncd34");
        load("ab12\ncd34", 1, 3);
        paste(offer);
        Require(Text(editor) == "a中文\tX\n日本\tY2\ncd34", "nonempty selection consumes line offer as stream");
        undo("ab12\ncd34");
    }
    load("ab12\ncd34", 2, 2);
    editor->Send(Message::LineCopy, 1);
    SettleClipboard();
    Require(peer.Request("shape-read") == "line" && peer.SavedText() == "ab12\n",
            "LineCopy publishes both original line tags with Unicode text");
    load("ab12\ncd34", 2, 2);
    editor->Send(Message::LineCut, 1);
    SettleClipboard();
    Require(Text(editor) == "cd34" && peer.Request("shape-read") == "line" && peer.SavedText() == "ab12\n",
            "LineCut preserves line tags and removes copied line");
    undo("ab12\ncd34");
    for (const bool tagged : {false, true}) {
        load("a\nbb\ncc\nlast", 6, 3);
        constexpr auto lines = std::to_underlying(Scintilla::SelectionMode::Lines);
        editor->Send(Message::SetSelectionMode, lines);
        Gesture(editor);
        editor->Send(Message::LineCut, tagged);
        Require(Text(editor) == "a\nlast", "direct LineCut stops before the first unselected row");
        Require(peer.Request("shape-read") == (tagged ? "line" : "stream") && peer.SavedText() == "bb\ncc\n",
                "direct LineCut honors the caller's tag and includes exactly the selected rows");
        editor->Send(Message::Undo);
        Require(Text(editor) == "a\nbb\ncc\nlast" && editor->Send(Message::GetSelectionMode) == lines &&
                    !editor->Send(Message::CanUndo),
                "one Undo restores the whole-line selection before direct LineCut");
        TestEditor::RequireSelection(editor, 7, 2, "direct LineCut undo restores the reversed endpoints");
        editor->Send(Message::Redo);
        Require(Text(editor) == "a\nlast", "direct LineCut redo preserves the next line");
    }
    load("ab12\ncd34", 1, 3);
    editor->Send(Message::SetReadOnly, 1);
    paste("shape-line");
    editor->Send(Message::Cut);
    Require(Text(editor) == "ab12\ncd34" && !editor->Send(Message::CanUndo),
            "read-only shape paste and cut retain bytes/history");
    editor->Send(Message::SetReadOnly, 0);
    editor->Send(Message::SetEOLMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::EndOfLine::CrLf)));
    load("ab12\r\ncd34", 2, 2);
    paste("shape-line");
    Require(Text(editor) == "中文\tX\r\n日本\tY\r\nab12\r\ncd34", "line paste converts peer LF to local CRLF");
    editor->Send(Message::SetPasteConvertEndings, 0);
    load("ab12\r\ncd34", 2, 2);
    paste("shape-line");
    Require(Text(editor) == "中文\tX\n日本\tY\r\nab12\r\ncd34",
            "disabled paste conversion retains peer LF and uses local appended EOL");
    editor->Send(Message::SetPasteConvertEndings, 1);
    editor->Send(Message::SetEOLMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::EndOfLine::Lf)));
    for (const auto mode : {Scintilla::MultiPaste::Once, Scintilla::MultiPaste::Each}) {
        load("ab12\ncd34", 1, 2);
        editor->Send(Message::SetMultipleSelection, 1);
        editor->Send(Message::SetAdditionalSelectionTyping, 0);
        editor->Send(Message::AddSelection, 7, 6);
        editor->Send(Message::SetMainSelection, 0);
        editor->Send(Message::SetMultiPaste, static_cast<uintptr_t>(std::to_underlying(mode)));
        paste("shape-line");
        Require(Text(editor) == (mode == Scintilla::MultiPaste::Each ? "a中文\tX\n日本\tY12\nc中文\tX\n日本\tY34"
                                                                     : "a中文\tX\n日本\tY12\ncd34"),
                "stream paste of selected line offer follows original multiple-selection policy");
        undo("ab12\ncd34");
    }
#ifdef __WXMSW__
    load("ab12\ncd34", 2, 2);
    paste("shape-borland");
    Require(Text(editor) == "ab中文\tX12\ncd日本\tY34", "Borland byte 0x02 selects rectangle paste");
    load("ab12\ncd34", 2, 2);
    paste("shape-malformed");
    Require(Text(editor) == "ab中文\tX\n日本\tY12\ncd34", "other Borland byte is ordinary stream");
    editor->Send(Message::EmptyUndoBuffer);
    editor->Send(Message::SetSavePoint);
    Require(peer.Request("hold") == "held", "peer holds clipboard before LineCut");
    editor->Send(Message::LineCut, 1);
    Require(Text(editor) == "ab中文\tX\n日本\tY12\ncd34" && !editor->Send(Message::CanUndo),
            "failed LineCut publication preserves bytes and history");
    Require(peer.Request("release") == "released", "peer releases clipboard");
#endif
    Require(peer.Request("copy") == "ready" && peer.Request("shape-read") == "stream",
            "stock native text widget offers ordinary Unicode without line/rectangle metadata");
    std::puts("PASS: line/rectangle precedence, insertion/EOL/multi-paste rules, history, read-only and saved bytes");
}
void NativeLineShortcut(EditorControl* editor, int key, bool shift = true, bool alt = false) {
#ifdef __WXMSW__
    BYTE previous[256];
    Require(GetKeyboardState(previous), "read native test thread modifiers");
    BYTE modified[256];
    std::copy(std::begin(previous), std::end(previous), std::begin(modified));
    modified[VK_CONTROL] = 0x80;
    modified[VK_SHIFT] = shift ? 0x80 : 0;
    modified[VK_MENU] = alt ? 0x80 : 0;
    Require(SetKeyboardState(modified), "set native test thread shortcut modifiers");
    int downs = 0;
    int ups = 0;
    bool modifiersCorrect = true;
    wxEvtHandler observed;
    const auto observe = [&](wxKeyEvent& event, int& count) {
        if (event.GetKeyCode() == key) {
            ++count;
            modifiersCorrect =
                modifiersCorrect && event.ControlDown() && event.ShiftDown() == shift && event.AltDown() == alt;
        }
        event.Skip();
    };
    observed.Bind(wxEVT_KEY_DOWN, [&](wxKeyEvent& event) { observe(event, downs); });
    observed.Bind(wxEVT_KEY_UP, [&](wxKeyEvent& event) { observe(event, ups); });
    editor->PushEventHandler(&observed);
    MSG message{};
    message.hwnd = static_cast<HWND>(editor->GetHandle());
    message.message = alt ? WM_SYSKEYDOWN : WM_KEYDOWN;
    message.wParam = key;
    // wxMSW reads Alt from the native message context, not keyboard state alone.
    message.lParam = alt ? (LPARAM{KF_ALTDOWN} << 16) : 0;
    const bool handled = wxGetTopLevelParent(editor)->MSWTranslateMessage(&message);
    if (!handled) SendMessageW(message.hwnd, message.message, key, message.lParam);
    SendMessageW(message.hwnd, alt ? WM_SYSKEYUP : WM_KEYUP, key, message.lParam);
    const bool restored = SetKeyboardState(previous);
    editor->PopEventHandler(false);
    Require(restored, "restore native test thread keyboard state");
    Require(ups == 1 && modifiersCorrect, "native shortcut release preserves actual Ctrl/Shift/Alt modifiers");
    Require((handled && !alt) || downs == 1, "unhandled and extra-Alt chords reach the actual editor key handler");
#else
    wxString focusFile;
    Require(wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &focusFile), "native keys require the private display");
    bool released = false;
    wxEvtHandler nativeEvents;
    nativeEvents.Bind(wxEVT_KEY_UP, [key, &released](wxKeyEvent& event) {
        if (event.GetKeyCode() == key) released = true;
        event.Skip();
    });
    editor->PushEventHandler(&nativeEvents);
    {
        wxFFile file(focusFile, "wb");
        Require(file.Write(wxString("key:ctrl+") + (shift ? "shift+" : "") + (alt ? "alt+" : "") +
                           wxString(wxUniChar(static_cast<unsigned int>(key - 'A' + 'a')))),
                "request an actual key on the isolated native display");
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!released && std::chrono::steady_clock::now() < deadline) {
        wxYield();
        wxMilliSleep(10);
    }
    editor->PopEventHandler(false);
    Require(released, "actual native line-shortcut key release reaches the editor");
#endif
    wxYield();
}
void LineCommandModes(EditorControl* editor, Peer& peer) {
    using enum LineSelectionMode;
    using Scintilla::Message;
    for (const auto mode : {None, VisualStudio, Normal, OldVisualStudio}) {
        using enum Scintilla::Message;
        editor->SetLineSelectionMode(mode);
        const bool line = mode == VisualStudio || mode == OldVisualStudio;
        TestEditor::ResetStream(editor, "aa\nbb\ncc", 4, 4, Scintilla::EndOfLine::Lf);
        Gesture(editor);
        editor->CopyLine();
        Require(peer.Request("shape-read") == (line ? "line" : "stream") && peer.SavedText() == "bb\n",
                "explicit Copy Line retains each original mode's metadata bit");
        TestEditor::RequireSelection(editor, 4, 4, "Copy Line retains the caret in every mode");
        Require(!editor->Send(CanUndo) && !editor->Send(GetModify), "Copy Line preserves history and save point");
        TestEditor::ResetStream(editor, "AB\nCD", 1, 1);
        editor->Send(Paste);
        Require(Text(editor) == (line ? "bb\nAB\nCD" : "Abb\nB\nCD"),
                "caret-only paste uses the original line or stream insertion position");
        TestEditor::RequireSelection(editor, 4, 4, "line or stream paste retains original caret offset");
        editor->Send(Undo);
        Require(Text(editor) == "AB\nCD" && !editor->Send(GetModify),
                "one Undo restores each mode's line paste and save point");
        TestEditor::ResetStream(editor, "aa\nbb\ncc", 4, 4);
        Gesture(editor);
        editor->CutLine();
        Require(Text(editor) == "aa\ncc" && peer.Request("shape-read") == (line ? "line" : "stream") &&
                    peer.SavedText() == "bb\n",
                "explicit Cut Line uses each mode's original metadata without ordinary Cut's column jump");
        TestEditor::RequireSelection(editor, 3, 3, "explicit Cut Line collapses at the deleted line start");
        editor->Send(Undo);
        Require(Text(editor) == "aa\nbb\ncc" && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "one Undo restores original Cut Line text and save point");
        editor->Send(Redo);
        Require(Text(editor) == "aa\ncc" && !editor->Send(CanRedo), "Redo restores explicit Cut Line");
    }
    editor->SetLineSelectionMode(VisualStudio);
    std::puts("PASS: all four explicit line-command modes, metadata, paste placement and Undo/Redo");
}
void LineCommandSelections(EditorControl* editor, Peer& peer) {
    using Scintilla::Message;
    editor->SetLineSelectionMode(LineSelectionMode::VisualStudio);
    for (const bool cut : {true, false}) {
        using enum Scintilla::Message;
        TestEditor::ResetStream(editor, "a\nbb\n\nlast", cut ? 3 : 5, cut ? 5 : 3, Scintilla::EndOfLine::Lf);
        editor->SelectLines(false);
        Gesture(editor);
        if (cut)
            editor->Cut();
        else
            editor->Copy();
        Require(Text(editor) == (cut ? "a\nlast" : "a\nbb\n\nlast"), "only Cut removes the two selected rows");
        Require(peer.Request("shape-read") == "line" && peer.SavedText() == "bb\n\n",
                "ordinary Cut and Copy preserve the final selected blank row");
        if (cut) {
            editor->Send(Paste);
            Require(Text(editor) == "a\nbb\n\nlast", "pasting cut lines restores the blank row");
        }
    }
    for (const bool reverse : {false, true}) {
        using enum Scintilla::Message;
        constexpr auto lines = std::to_underlying(Scintilla::SelectionMode::Lines);
        TestEditor::ResetStream(editor, "aa\nbb\ncc\ndd", reverse ? 7 : 4, reverse ? 4 : 7, Scintilla::EndOfLine::Lf);
        editor->Send(SetSelectionMode, lines);
        Gesture(editor);
        editor->CopyLine();
        Require(peer.Request("shape-read") == "line" && peer.SavedText() == "bb\ncc\n",
                "copy line uses exactly the rows selected in whole-line mode");
        Gesture(editor);
        editor->CutLine();
        Require(Text(editor) == "aa\ndd" && peer.Request("shape-read") == "line" && peer.SavedText() == "bb\ncc\n",
                "cut line removes and publishes the same rows as copy line in whole-line mode");
        editor->Send(Undo);
        Require(Text(editor) == "aa\nbb\ncc\ndd" && editor->Send(GetSelectionMode) == lines && !editor->Send(CanUndo),
                "one Undo restores the original whole-line selection");
        editor->Send(Redo);
        Require(Text(editor) == "aa\ndd", "redo does not cut an adjacent line");
    }
    for (const bool explicitLine : {true, false}) {
        const auto input = explicitLine ? "a\rB\n\nq" : "a\rB\r\n\nq";
        TestEditor::ResetStream(editor, input, 2, explicitLine ? 3 : 2, Scintilla::EndOfLine::Lf);
        Gesture(editor);
        if (explicitLine)
            editor->CutLine();
        else
            editor->Cut();
        Require(Text(editor) == "a\r\n\nq", "cutting the caret row preserves the following LF row");
        Require(peer.Request("shape-read") == "line" && peer.SavedText() == (explicitLine ? "B\n" : "B\r\n"),
                "the clipboard still receives the entire row with its separator");
        TestEditor::RequireSelection(editor, 3, 3, "Cut leaves caret at the start of the remaining line");
        editor->Send(Message::Undo);
        Require(Text(editor) == input && !editor->Send(Message::CanUndo), "Undo restores the cut row");
        TestEditor::RequireSelection(editor, 2, explicitLine ? 3 : 2, "Undo restores the original Cut range");
        editor->Send(Message::Redo);
        Require(Text(editor) == "a\r\n\nq", "Redo retains the adjacent empty row");
        TestEditor::RequireSelection(editor, 3, 3, "Redo keeps the Cut caret outside CRLF");
    }
    TestEditor::ResetStream(editor, "a\rB\nq", 2, 3, Scintilla::EndOfLine::Lf);
    Gesture(editor);
    editor->Cut();
    Require(Text(editor) == "a\r\nq", "ordinary stream Cut removes only the selected bytes between CR and LF");
    TestEditor::RequireSelection(editor, 3, 3, "Cut keeps the caret outside CRLF");
    editor->Send(Message::Undo);
    TestEditor::RequireSelection(editor, 2, 3, "Undo restores the original stream selection");
    editor->Send(Message::Redo);
    TestEditor::RequireSelection(editor, 3, 3, "Redo keeps the Cut caret outside CRLF");
    struct Fixture {
        const char* before;
        intptr_t anchor;
        intptr_t caret;
        const char* copied;
        const char* cut;
        intptr_t position;
        Scintilla::EndOfLine eol = Scintilla::EndOfLine::Lf;
    };
    // Editor::WndProc includes the physical line containing either endpoint.
    const std::array<Fixture, 8> fixtures = {{
        {"aa\nbb\ncc\ndd", 1, 4, "aa\nbb\n", "cc\ndd", 0},
        {"aa\nbb\ncc\ndd", 4, 1, "aa\nbb\n", "cc\ndd", 0},
        {"aa\nbb\ncc\ndd", 1, 3, "aa\nbb\n", "cc\ndd", 0},
        {"aa\nbb\ncc\ndd", 1, 7, "aa\nbb\ncc\n", "dd", 0},
        {"aa\nbb\ncc\ndd", 10, 10, "dd", "aa\nbb\ncc\n", 9},
        {"aa\r\nbb\r\ncc", 1, 5, "aa\r\nbb\r\n", "cc", 0, Scintilla::EndOfLine::CrLf},
        {"aa\rbb\rcc", 1, 4, "aa\rbb\r", "cc", 0, Scintilla::EndOfLine::Cr},
        {"tail", 2, 2, "tail", "", 0},
    }};
    for (const auto& fixture : fixtures) {
        using enum Scintilla::Message;
        TestEditor::ResetStream(editor, fixture.before, fixture.anchor, fixture.caret, fixture.eol);
        Gesture(editor);
        editor->CopyLine();
        Require(peer.Request("shape-read") == "line" && peer.SavedText() == fixture.copied,
                "independent native peer reads exact original selected-line boundaries and final EOL");
        TestEditor::RequireSelection(editor, fixture.anchor, fixture.caret, "Copy Line retains selection direction");
        Require(Text(editor) == fixture.before && !editor->Send(GetModify) && !editor->Send(CanUndo),
                "Copy Line preserves selected text, history and save point");
        Gesture(editor);
        editor->CutLine();
        Require(Text(editor) == fixture.cut, "Cut Line removes the same original inclusive physical-line range");
        TestEditor::RequireSelection(editor, fixture.position, fixture.position, "Cut Line's original position");
        Require(peer.Request("shape-read") == "line" && peer.SavedText() == fixture.copied,
                "Cut Line publishes exact original selected-line bytes");
        editor->Send(Undo);
        Require(Text(editor) == fixture.before && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "one Undo restores inclusive selected-line Cut");
        TestEditor::RequireSelection(editor, fixture.anchor, fixture.caret,
                                     "Cut Line Undo restores original endpoints");
        editor->Send(Redo);
        Require(Text(editor) == fixture.cut && !editor->Send(CanRedo), "Redo restores selected-line Cut");
    }
    struct DeleteFixture {
        intptr_t anchor;
        intptr_t caret;
        const char* after;
        intptr_t afterAnchor;
        intptr_t afterCaret;
    };
    for (const auto& fixture : {DeleteFixture{1, 4, "aa\ncc\ndd", 1, 3}, DeleteFixture{4, 1, "bb\ncc\ndd", 1, 0},
                                DeleteFixture{1, 3, "aa\ncc\ndd", 1, 3}, DeleteFixture{1, 7, "aa\nbb\ndd", 1, 6},
                                DeleteFixture{10, 10, "aa\nbb\ncc\n", 9, 9}}) {
        using enum Scintilla::Message;
        TestEditor::ResetStream(editor, "aa\nbb\ncc\ndd", fixture.anchor, fixture.caret);
        editor->DeleteLine();
        Require(Text(editor) == fixture.after, "Delete Line removes only the main caret's physical line");
        TestEditor::RequireSelection(editor, fixture.afterAnchor, fixture.afterCaret,
                                     "Delete Line retains original endpoint adjustment");
        editor->Send(Undo);
        Require(Text(editor) == "aa\nbb\ncc\ndd" && !editor->Send(GetModify), "one Undo restores caret-line Delete");
        editor->Send(Redo);
        Require(Text(editor) == fixture.after, "Redo restores caret-line Delete");
    }
    std::puts("PASS: partial/reversed/multiline/next-line-start selections, caret-line Delete and exact EOLs");
}
void LineCommandShapes(EditorControl* editor, Peer& peer) {
    using Scintilla::Message;
    const auto rectangle = [editor] {
        using enum Scintilla::Message;
        TestEditor::ResetStream(editor, "ab12\ncd34\nef56", 0, 0, Scintilla::EndOfLine::Lf);
        editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
        editor->Send(SetRectangularSelectionAnchor, 1);
        editor->Send(SetRectangularSelectionCaret, 12);
    };
    for (const auto mode : {LineSelectionMode::VisualStudio, LineSelectionMode::Normal}) {
        editor->SetLineSelectionMode(mode);
        const bool line = mode == LineSelectionMode::VisualStudio;
        rectangle();
        Gesture(editor);
        editor->CopyLine();
        Require(peer.Request("shape-read") == (line ? "line" : "stream") && peer.SavedText() == "ef56",
                "rectangle Copy Line copies the main range's physical line with the original mode tag");
        Require(editor->Send(Message::GetSelections) == 3 &&
                    editor->Send(Message::GetRectangularSelectionAnchor) == 1 &&
                    editor->Send(Message::GetRectangularSelectionCaret) == 12,
                "rectangle Copy Line preserves its ranges and rectangle endpoints");
        Gesture(editor);
        editor->CutLine();
        Require(Text(editor) == "a12\nc34\ne56", "rectangle Cut Line retains the original rectangle deletion");
        Require(peer.Request("shape-read") == "rectangle", "Cut Line publishes the shape of the deleted column");
        const auto rectangleBytes =
#ifdef __WXGTK__
            "b\nd\nf\n";
#else
            "b\nd\nf";
#endif
        Require(peer.SavedText() == rectangleBytes, "Cut Line publishes every deleted row of the rectangle");
        editor->Send(Message::Undo);
        Require(Text(editor) == "ab12\ncd34\nef56" && !editor->Send(Message::GetModify),
                "one Undo restores rectangle Cut Line");
        rectangle();
        editor->DeleteLine();
        Require(Text(editor) == "ab12\ncd34\n", "rectangle Delete Line deletes only the main caret line");
        editor->Send(Message::Undo);
        Require(Text(editor) == "ab12\ncd34\nef56", "one Undo restores rectangle Delete Line");
    }
    const auto multiple = [editor](bool additional) {
        using enum Scintilla::Message;
        TestEditor::ResetStream(editor, "aa\nbb\ncc\ndd", 1, 2, Scintilla::EndOfLine::Lf);
        editor->Send(SetMultipleSelection, 1);
        editor->Send(SetAdditionalSelectionTyping, additional);
        editor->Send(AddSelection, 10, 9);
        editor->Send(SetMainSelection, 0);
    };
    for (const auto mode : {LineSelectionMode::VisualStudio, LineSelectionMode::Normal}) {
        editor->SetLineSelectionMode(mode);
        const bool line = mode == LineSelectionMode::VisualStudio;
        multiple(true);
        Gesture(editor);
        editor->CopyLine();
        Require(peer.Request("shape-read") == (line ? "line" : "stream") && peer.SavedText() == "aa\n" &&
                    editor->Send(Message::GetSelections) == 2,
                "multiple-selection Copy Line uses only the main physical-line range and retains other ranges");
        Gesture(editor);
        editor->CutLine();
        Require(Text(editor) == "bb\ncc\nd" && editor->Send(Message::GetSelections) == 2,
                "Cut Line retains original additional-selection typing deletion");
        Require(peer.Request("shape-read") == "stream" && peer.SavedText() == "aa\n\nd",
                "Cut Line publishes the main row and the text removed from the secondary range");
        editor->Send(Message::Undo);
        Require(Text(editor) == "aa\nbb\ncc\ndd" && !editor->Send(Message::GetModify),
                "one Undo restores multiple-selection Cut Line");
    }
    editor->SetLineSelectionMode(LineSelectionMode::VisualStudio);
    multiple(false);
    Gesture(editor);
    editor->CutLine();
    Require(Text(editor) == "bb\ncc\ndd" && editor->Send(Message::GetSelections) == 1,
            "Cut Line drops additional selections when original additional typing is disabled");
    Require(peer.Request("shape-read") == "line" && peer.SavedText() == "aa\n",
            "filtering the secondary selection keeps the line tag and omits undeleted text");
    multiple(true);
    editor->Send(Message::SetSelectionNCaret, 1, 9);
    Gesture(editor);
    editor->CutLine();
    Require(Text(editor) == "bb\ncc\ndd" && peer.Request("shape-read") == "line" && peer.SavedText() == "aa\n",
            "an empty secondary caret does not turn a line cut into a stream");
    multiple(true);
    editor->DeleteLine();
    Require(Text(editor) == "bb\ncc\ndd" && editor->Send(Message::GetSelections) == 2,
            "multiple-selection Delete Line retains extra ranges and deletes only the main caret line");
    editor->Send(Message::SetAdditionalSelectionTyping, 0);
    std::puts("PASS: original rectangle and multiple-selection Cut/Copy/Delete distinctions");
}
void LineCommandUnchanged(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using enum Scintilla::Message;
    const int copy = frame->GetMenuBar()->FindMenuItem("Edit", "Copy Line");
    const int cut = frame->GetMenuBar()->FindMenuItem("Edit", "Cut Line");
    const int erase = frame->GetMenuBar()->FindMenuItem("Edit", "Delete Line");
    for (const char* text : {"", "aa\nbb\ncc"}) {
        TestEditor::ResetStream(editor, text);
        editor->Send(SetReadOnly, 1);
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(frame->GetMenuBar()->IsEnabled(copy) && frame->GetMenuBar()->IsEnabled(cut) &&
                    frame->GetMenuBar()->IsEnabled(erase),
                "original explicit line menus stay available for empty and read-only documents");
    }
    TestEditor::ResetStream(editor, "aa\nbb\ncc", 1, 4);
    editor->Send(SetReadOnly, 1);
    Gesture(editor);
    NativeSearch::Command(frame, copy);
    Require(peer.Request("shape-read") == "line" && peer.SavedText() == "aa\nbb\n",
            "read-only Copy Line remains available and publishes full lines");
    NativeSearch::Command(frame, cut);
    Require(Text(editor) == "aa\nbb\ncc" && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "read-only Cut Line preserves bytes and history");
    TestEditor::RequireSelection(editor, 6, 0, "read-only Cut Line retains the original expanded selection");
    Require(peer.Request("shape-read") == "line" && peer.SavedText() == "aa\nbb\n",
            "read-only Cut Line retains previous clipboard data");
    editor->Send(SetSel, 1, 4);
    NativeSearch::Command(frame, erase);
    TestEditor::RequireSelection(editor, 1, 4, "read-only Delete Line preserves the selection");
    Require(Text(editor) == "aa\nbb\ncc" && !editor->Send(CanUndo), "read-only Delete Line preserves history");
    for (const auto mode : {LineSelectionMode::None, LineSelectionMode::VisualStudio, LineSelectionMode::Normal,
                            LineSelectionMode::OldVisualStudio}) {
        editor->SetLineSelectionMode(mode);
        const bool line = mode == LineSelectionMode::VisualStudio || mode == LineSelectionMode::OldVisualStudio;
        TestEditor::ResetStream(editor, "tail\n", 5, 5);
        Require(peer.Request("shape-line") == "ready", "seed an independently owned nonempty tagged payload");
        Gesture(editor);
        editor->CutLine();
        Require(peer.Request("shape-read") == (line ? "line" : "stream") &&
                    peer.SavedText() == (line ? "" : "中文\tX\n日本\tY"),
                "empty Cut Line preserves each mode's original publication versus unchanged-clipboard behavior");
        Gesture(editor);
        editor->CopyLine();
        Require(peer.Request("shape-read") == (line ? "line" : "stream") && peer.SavedText().empty(),
                "empty Copy Line publishes an empty payload with each mode's original metadata");
        editor->DeleteLine();
        Require(Text(editor) == "tail\n" && !editor->Send(CanUndo) && !editor->Send(GetModify),
                "empty final-line commands preserve bytes/history/save point");
        TestEditor::RequireSelection(editor, 5, 5, "empty final-line commands retain original endpoints");
    }
    editor->SetLineSelectionMode(LineSelectionMode::VisualStudio);
    TestEditor::ResetStream(editor, "aa", 1, 1);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
    Gesture(editor);
    editor->CopyLine();
    Require(Text(editor) == "aa" && editor->Send(CanRedo) && !editor->Send(GetModify),
            "Copy Line preserves a pre-existing redo branch and save point");
    editor->Send(Redo);
    Require(Text(editor) == "aa!", "Copy Line retains the actual original redo edit");
    std::puts("PASS: original menu availability, read-only selection effects, empty payloads and retained redo");
}
void LineCommandSavedBytes(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using Scintilla::Message;
    TestEditor::ResetStream(editor, "tail", 2, 2, Scintilla::EndOfLine::Lf);
    Gesture(editor);
    editor->CopyLine();
    Require(peer.Request("shape-read") == "line" && peer.SavedText() == "tail",
            "Copy Line preserves an unterminated last line's native bytes");
    TestEditor::ResetStream(editor, "AB\nCD", 1, 1);
    editor->Send(Message::Paste);
    Require(Text(editor) == "tail\nAB\nCD", "caret-only line paste supplies the original missing terminal EOL");
    TestEditor::RequireSelection(editor, 6, 6, "unterminated line paste retains original caret offset");

    const char* original = "head\r\n中文\tline\r\ntail";
    TestEditor::ResetStream(editor, original, 9, 9, Scintilla::EndOfLine::CrLf);
    Gesture(editor);
    editor->CopyLine();
    Require(peer.Request("shape-read") == "line" && peer.SavedText() == "中文\tline\r\n",
            "independent native process saves exact UTF-8/tab/CRLF Copy Line bytes");
    peer.PreserveSavedText("clipboard-line-command-peer.txt");
    Require(peer.Request("paste") == wxString::FromUTF8("中文\tline\n"),
            "stock native text control pastes Copy Line as plain Unicode text");
    const auto path = TestFiles::TemporaryDirectory("line-commands.txt");
    Require(frame->SaveAs(TestFiles::Filename(path)).status == SaveStatus::Saved && TestFiles::Bytes(path) == original,
            "Copy Line retains the actual independently saved document bytes");
    Gesture(editor);
    editor->CutLine();
    Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == "head\r\ntail",
            "Cut Line independently saves the original UTF-8/CRLF deletion result");
    editor->Send(Message::Undo);
    Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == original,
            "one Undo and Save restores original Cut Line disk bytes");
    editor->Send(Message::Redo);
    Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == "head\r\ntail",
            "one Redo and Save restores Cut Line disk bytes");
    TestEditor::ResetStream(editor, original, 9, 9, Scintilla::EndOfLine::CrLf);
    editor->DeleteLine();
    Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == "head\r\ntail",
            "Delete Line independently saves the original UTF-8/CRLF deletion result");
    editor->Send(Message::Undo);
    Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == original,
            "one Undo and Save restores original Delete Line disk bytes");
    editor->Send(Message::Redo);
    Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == "head\r\ntail",
            "one Redo and Save restores Delete Line disk bytes");
    std::puts(
        "PASS: native stock-control interoperability, missing-EOL paste and independently saved UTF-8/CRLF bytes");
}
void LineCommands(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using Scintilla::Message;
    const int copy = frame->GetMenuBar()->FindMenuItem("Edit", "Copy Line");
    const int cut = frame->GetMenuBar()->FindMenuItem("Edit", "Cut Line");
    const int erase = frame->GetMenuBar()->FindMenuItem("Edit", "Delete Line");
    Require(copy != wxNOT_FOUND && cut != wxNOT_FOUND && erase != wxNOT_FOUND,
            "native Edit menu exposes Cut Line, Copy Line and Delete Line");
    editor->SetLineSelectionMode(LineSelectionMode::None);
    TestEditor::ResetStream(editor, "tail\n", 1, 1);
    editor->Send(Message::SetMultipleSelection, 1);
    editor->Send(Message::SetAdditionalSelectionTyping, 0);
    editor->Send(Message::AddSelection, 5, 5);
    editor->DeleteLine();
    Require(editor->Send(Message::GetSelections) == 2, "empty Delete Line retains additional caret ranges");
    editor->CutLine();
    Require(Text(editor) == "tail\n" && editor->Send(Message::GetSelections) == 1 && !editor->Send(Message::CanUndo) &&
                !editor->Send(Message::GetModify),
            "empty untagged Cut Line still applies the original additional-selection filtering");
    editor->SetLineSelectionMode(LineSelectionMode::VisualStudio);
    TestEditor::ResetStream(editor, "first\nmiddle\nlast", 8, 8, Scintilla::EndOfLine::Lf);
    Gesture(editor);
    NativeSearch::Command(frame, copy);
    Require(peer.Request("shape-read") == "line" && peer.SavedText() == "middle\n",
            "Copy Line publishes native whole-line text and metadata");
    TestEditor::ResetStream(editor, "tail\n", 5, 5);
    Gesture(editor);
    editor->CutLine();
    Require(peer.Request("shape-read") == "line" && peer.SavedText().empty(),
            "Cut Line on an empty final line publishes the original empty tagged payload");
    Require(Text(editor) == "tail\n" && !editor->Send(Message::CanUndo) && !editor->Send(Message::GetModify),
            "empty final-line Cut preserves bytes, history and save point");
    TestEditor::ResetStream(editor, "first\nmiddle\nlast", 8, 8);
    NativeLineShortcut(editor, 'C');
    Require(peer.Request("shape-read") == "line" && peer.SavedText() == "middle\n",
            "actual Ctrl+Shift+C publishes the line through the native menu accelerator");
    NativeLineShortcut(editor, 'X');
    Require(Text(editor) == "first\nlast", "actual Ctrl+Shift+X cuts the current line");
    TestEditor::RequireSelection(editor, 6, 6, "explicit native Cut Line retains the original core position");
    TestEditor::ResetStream(editor, "first\nmiddle\nlast", 8, 8);
    NativeLineShortcut(editor, 'D');
    Require(Text(editor) == "first\nlast", "actual Ctrl+Shift+D deletes the caret line");
    TestEditor::ResetStream(editor, "first\nmiddle\nlast", 8, 8);
    NativeLineShortcut(editor, 'D', false);
    if (Text(editor) != "first\nmiddle\nmiddle\nlast")
        std::println(stderr, "Native Ctrl+D actual=<{}>", Text(editor).c_str());
    Require(Text(editor) == "first\nmiddle\nmiddle\nlast", "ordinary Ctrl+D retains Line Duplicate");
    TestEditor::ResetStream(editor, "first\nmiddle\nlast", 1, 4);
    NativeLineShortcut(editor, 'C', false);
    Require(peer.Request("shape-read") == "stream" && peer.SavedText() == "irs",
            "ordinary native Ctrl+C retains selected-text Copy");
    NativeLineShortcut(editor, 'X', false);
    Require(Text(editor) == "ft\nmiddle\nlast", "ordinary native Ctrl+X retains selected-text Cut");
    for (const int key : {'C', 'X', 'D'}) {
        TestEditor::ResetStream(editor, "first\nmiddle\nlast", 8, 8);
        NativeLineShortcut(editor, key, true, true);
        Require(Text(editor) == "first\nmiddle\nlast" && !editor->Send(Message::CanUndo),
                "extra native Alt modifier does not invoke a line command");
        if (key == 'C')
            Require(peer.Request("shape-read") == "stream" && peer.SavedText() == "irs",
                    "extra native Alt modifier leaves the clipboard unchanged for Copy Line");
    }
    LineCommandModes(editor, peer);
    LineCommandSelections(editor, peer);
    LineCommandShapes(editor, peer);
    LineCommandUnchanged(frame, editor, peer);
    LineCommandSavedBytes(frame, editor, peer);
}
void CurrentLineEnabledMode(EditorControl* editor, EditorControl* other, Peer& peer, LineSelectionMode mode,
                            const wxString& shape) {
    using enum Scintilla::Message;
    const bool line = mode != LineSelectionMode::Normal;
    Require(shape == (line ? "line" : "stream") && peer.SavedText() == "middle\n",
            "current-line Copy follows the original mode's clipboard meaning");
    Require(!editor->Send(CanUndo) && !editor->Send(GetModify) && editor->Send(GetCurrentPos) == 8,
            "Copy preserves caret, save point and undo history in every enabled mode");
    other->Send(SetText, 0, reinterpret_cast<intptr_t>("ab\ncd"));
    other->Send(SetEOLMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::EndOfLine::Lf)));
    other->Send(GotoPos, 1);
    other->Send(Paste);
    Require(Text(other) == (line ? "middle\nab\ncd" : "amiddle\nb\ncd") && other->Send(GetCurrentPos) == 8,
            "a separate editor document pastes line/stream text at the original position");
    Key(editor, 'V');
    Require(Text(editor) == (line ? "first\nmiddle\nmiddle\nlast" : "first\nmimiddle\nddle\nlast") &&
                editor->Send(GetCurrentPos) == 15,
            "same-editor paste follows the original line/stream meaning and caret offset");
    editor->Send(Undo);
    Require(Text(editor) == "first\nmiddle\nlast" && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "one Undo restores current-line paste and save point");
    editor->Send(GotoPos, 8);
    Key(editor, 'X');
    Require(Text(editor) == "first\nlast" &&
                editor->Send(GetCurrentPos) == (mode == LineSelectionMode::OldVisualStudio ? 2 : 8),
            "Cut follows the original next-line or old Visual Studio previous-line column");
    editor->Send(Undo);
    Require(Text(editor) == "first\nmiddle\nlast" && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "one Undo restores Cut and save point in every enabled mode");
    TestEditor::RequireSelection(editor, 8, 8, "Undo restores the original column before current-line Cut");
    editor->Send(Redo);
    Require(Text(editor) == "first\nlast", "Redo restores each mode's Cut bytes");
    const intptr_t position = mode == LineSelectionMode::OldVisualStudio ? 2 : 8;
    TestEditor::RequireSelection(editor, position, position, "Redo restores the current-line Cut column");
}
void LoadCurrentLine(EditorControl* editor, const char* text, intptr_t position,
                     Scintilla::EndOfLine eol = Scintilla::EndOfLine::Lf) {
    using enum Scintilla::Message;
    editor->Send(SetReadOnly, 0);
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>(text));
    editor->Send(SetEOLMode, static_cast<uintptr_t>(std::to_underlying(eol)));
    editor->Send(GotoPos, position);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
}
void CurrentLineModes(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using Scintilla::Message;
    EditorControl otherWindow(frame);
    auto* other = &otherWindow;
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(!frame->GetMenuBar()->IsEnabled(wxID_COPY) && !frame->GetMenuBar()->IsEnabled(wxID_CUT),
            "empty document disables Copy/Cut menus in the original default mode");
    for (const auto mode : {LineSelectionMode::None, LineSelectionMode::VisualStudio, LineSelectionMode::Normal,
                            LineSelectionMode::OldVisualStudio}) {
        editor->SetLineSelectionMode(mode);
        LoadCurrentLine(editor, "first\nmiddle\nlast", 8);
        Require(peer.Request("shape-line") == "ready", "seed a separately owned line clipboard");
        Key(editor, 'C');
        SettleClipboard();
        const auto shape = peer.Request("shape-read");
        if (mode == LineSelectionMode::None) {
            Require(shape == "stream" && peer.SavedText() == "中文\tX\n日本\tY",
                    "None leaves the clipboard untouched for empty-selection Copy");
            Key(editor, 'X');
            Require(Text(editor) == "first\nmiddle\nlast" && editor->Send(Message::GetCurrentPos) == 8 &&
                        !editor->Send(Message::CanUndo),
                    "None leaves bytes, caret and history untouched for empty-selection Cut");
        } else {
            CurrentLineEnabledMode(editor, other, peer, mode, shape);
        }
        // Explicit line commands remain available in None and use the same tag bit.
        LoadCurrentLine(editor, "first\nmiddle\nlast", 8);
        Key(editor, 'C', true);
        SettleClipboard();
        Require(peer.Request("shape-read") == ((std::to_underlying(mode) & 1) ? "line" : "stream") &&
                    peer.SavedText() == "middle\n",
                "Ctrl+Shift+C follows the actual line-selection option");
        Key(editor, 'X', true);
        Require(Text(editor) == "first\nlast" && editor->Send(Message::GetCurrentPos) == 6,
                "Ctrl+Shift+X retains the original explicit line command position");
    }
}
void CurrentLines(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using Scintilla::Message;
    CurrentLineModes(frame, editor, peer);
    editor->SetLineSelectionMode(LineSelectionMode::VisualStudio);
    struct Case {
        const char* before;
        intptr_t caret;
        const char* after;
        intptr_t cutCaret;
        const char* copied;
        Scintilla::EndOfLine eol = Scintilla::EndOfLine::Lf;
    };
    for (const auto& item : {
             Case{"first\nmiddle\nlast", 2, "middle\nlast", 2, "first\n"},
             Case{"first\nmiddle\nlast", 8, "first\nlast", 8, "middle\n"},
             Case{"first\nmiddle\nlast", 15, "first\nmiddle\n", 13, "last"},
             Case{"first\nmiddle\nlast\n", 15, "first\nmiddle\n", 13, "last\n"},
             Case{"first\r\nmiddle\r\nlast", 2, "middle\r\nlast", 2, "first\r\n", Scintilla::EndOfLine::CrLf},
             Case{"first\r\nmiddle\r\nlast", 9, "first\r\nlast", 9, "middle\r\n", Scintilla::EndOfLine::CrLf},
             Case{"first\r\nmiddle\r\nlast", 17, "first\r\nmiddle\r\n", 15, "last", Scintilla::EndOfLine::CrLf},
             Case{"first\r\nmiddle\r\nlast\r\n", 17, "first\r\nmiddle\r\n", 15, "last\r\n", Scintilla::EndOfLine::CrLf},
             Case{"first\rmiddle\rlast", 8, "first\rlast", 8, "middle\r", Scintilla::EndOfLine::Cr},
         }) {
        using enum Scintilla::Message;
        LoadCurrentLine(editor, item.before, item.caret, item.eol);
        Menu(frame, wxID_CUT);
        Require(Text(editor) == item.after && editor->Send(GetCurrentPos) == item.cutCaret,
                "first/middle/final-line Cut preserves original EOL and next-line column");
        SettleClipboard();
        Require(peer.Request("shape-read") == "line" && peer.SavedText() == item.copied,
                "independent peer saves exact current-line bytes including the actual final newline");
        editor->Send(Undo);
        Require(Text(editor) == item.before && !editor->Send(GetModify) && !editor->Send(CanUndo),
                "one Undo restores each boundary Cut and save point");
        editor->Send(Redo);
        Require(Text(editor) == item.after, "Redo restores each boundary Cut");
    }
    LoadCurrentLine(editor, "first\n\t中文long\nab\tXYZ", 13);
    Key(editor, 'X');
    Require(Text(editor) == "first\nab\tXYZ" && editor->Send(Message::GetCurrentPos) == 11,
            "Cut restores the original expanded column across tabs and Unicode");
    LoadCurrentLine(editor, "first\nlast\n", 11);
    Key(editor, 'X');
    Require(Text(editor) == "first\nlast\n" && editor->Send(Message::GetCurrentPos) == 11 &&
                !editor->Send(Message::CanUndo),
            "Cut on the empty final line preserves bytes and history");
    LoadCurrentLine(editor, "first\nmiddle\nlast", 8);
    Key(editor, WXK_INSERT);
    SettleClipboard();
    Require(peer.Request("shape-read") == "line" && peer.SavedText() == "middle\n",
            "Ctrl+Insert uses current-line Copy");
    editor->Send(Message::SetReadOnly, 1);
    Key(editor, WXK_DELETE, true, false);
    Require(Text(editor) == "first\nmiddle\nlast" && !editor->Send(Message::CanUndo),
            "read-only current-line Cut preserves bytes/history");
    Key(editor, 'C');
    SettleClipboard();
    Require(peer.Request("shape-read") == "line" && peer.SavedText() == "middle\n",
            "read-only current-line Copy remains available");
    editor->Send(Message::SetReadOnly, 0);
    editor->Send(Message::GotoPos, 8);
    Key(editor, WXK_DELETE, true, false);
    Require(Text(editor) == "first\nlast" && editor->Send(Message::GetCurrentPos) == 8,
            "Shift+Delete uses current-line Cut");
    LoadCurrentLine(editor, "first\n中文\tline\nlast", 8);
    Menu(frame, wxID_COPY);
    SettleClipboard();
    Require(peer.Request("shape-read") == "line" && peer.SavedText() == "中文\tline\n",
            "independent peer saves current-line Unicode and tab bytes");
    peer.PreserveSavedText("clipboard-line-peer.txt");
    Key(editor, 'V');
    Require(frame->SaveAs(wxFileName::GetCwd() + "/clipboard-line-editor.txt").status == SaveStatus::Saved,
            "save actual same-editor line paste");
    {
        wxFFile file("clipboard-line-editor.txt", "rb");
        std::string bytes(static_cast<size_t>(file.Length()), '\0');
        Require(file.Read(bytes.data(), bytes.size()) == bytes.size() && bytes == "first\n中文\tline\n中文\tline\nlast",
                "independent disk bytes preserve current-line paste Unicode, tabs and line position");
    }
    std::puts("PASS: all original current-line modes, boundary EOLs, columns, same/peer paste, shortcuts and history");
}
void UtilityShortcut(EditorFrame* frame, int key, bool control, bool alt = false) {
    // Queued state events update the document title; drain them before naming
    // the temporary native input target.
    wxYield();
    const auto title = frame->GetTitle();
    const auto focusName = wxString::Format("wxnotepad clipboard utilities target %lu", wxGetProcessId());
    frame->SetTitle(focusName);
    NativeKeys::Shortcut(frame, key, control, alt, false, nullptr, focusName);
    frame->SetTitle(title);
}

void UtilityBytes(EditorControl* editor, std::string_view text, intptr_t anchor, intptr_t caret) {
    using enum Scintilla::Message;
    TestEditor::ResetStream(editor, "", 0, 0, Scintilla::EndOfLine::Lf);
    editor->Send(AddText, text.size(), reinterpret_cast<intptr_t>(text.data()));
    editor->Send(SetSel, anchor, caret);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
}

void UtilityTextBoundaries(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using Scintilla::Message;
    const std::string malformed = "A\x{ff}中\x{e2}\x{82}Z";
    UtilityBytes(editor, malformed, 0, static_cast<intptr_t>(malformed.size()));
    for (bool cut : {true, false}) {
        Gesture(editor);
        editor->Send(cut ? Message::Cut : Message::Copy);
        Require(peer.Request("utility-read") == "stream" && peer.SavedText() == "A\u{fffd}中\u{fffd}Z",
                "Copy and Cut preserve valid text surrounding malformed UTF-8");
        if (cut) {
            Require(Text(editor).empty(), "Cut removes the published text");
            editor->Send(Message::Undo);
        }
        Require(Text(editor) == malformed && !editor->Send(Message::GetModify),
                "Copy and undone Cut preserve original malformed document bytes");
    }
    struct AppendCase {
        std::string old, added, expected;
        bool whole = false;
    };
    const std::array<AppendCase, 10> cases = {{
        {"", "alpha", "\r\n\r\nalpha"},
        {"old", "A\x{ff}中", "old\r\n\r\nA\u{fffd}中"},
        {"old", "中\x{e2}\x{82}Z", "old\r\n\r\n中\u{fffd}Z", true},
        {"X\nY\rZ", "中文😀\r\nB\nC\r", "X\nY\rZ\r\n\r\n中文😀\r\nB\nC\r"},
        {std::string("old\0suffix", 10), "new", "old\r\n\r\nnew"},
        {"old", std::string("A\0B", 3), "old\r\n\r\nA B"},
        {"old", std::string("\0B", 2), "old\r\n\r\n B"},
        {"old", std::string("A\0B", 3), "old\r\n\r\nA", true},
        {"old", std::string("\0B", 2), "old", true},
        {"old", "", "old"},
    }};
    for (const auto& fixture : cases) {
        UtilityBytes(editor, fixture.added, 0, fixture.whole ? 0 : static_cast<intptr_t>(fixture.added.size()));
        peer.OfferText(fixture.old);
        Gesture(editor);
        Require(editor->CopyAdd(), "plain append accepts literal Unicode and NUL-boundary fixture");
        Require(peer.Request("utility-read") == "stream" && peer.SavedText() == fixture.expected,
                "independent native text consumer receives original empty/mixed-EOL/NUL append boundary");
        Require(Text(editor) == fixture.added && !editor->Send(Message::GetModify) && !editor->Send(Message::CanUndo),
                "append boundary fixture retains full document bytes and save point");
    }
    UtilityBytes(editor, "whole\r\nbuffer", 3, 3);
    peer.OfferText("old");
    const int copyAdd = frame->GetMenuBar()->FindMenuItem("Edit", "Copy Add");
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(!frame->GetMenuBar()->IsEnabled(copyAdd), "caret-only native menu remains selection-gated");
    UtilityShortcut(frame, 'E', true);
    Require(peer.Request("utility-read") == "stream" && peer.SavedText() == "old",
            "disabled native Ctrl+E retains clipboard despite direct handler's whole-buffer branch");
    Gesture(editor);
    Require(editor->CopyAdd(), "direct caret-only append accepts a whole document");
    Require(peer.Request("utility-read") == "stream" && peer.SavedText() == "old\r\n\r\nwhole\r\nbuffer",
            "direct Copy Add whole-buffer branch is distinct from native availability");
    UtilityBytes(editor, std::string("A\0B", 3), 2, 0);
    Gesture(editor);
    editor->Send(Message::CopyRange, 0, editor->Send(Message::GetLength));
    Require(peer.Request("utility-raw") == "stream" && peer.SavedText() == "A B",
            "Copy All replaces embedded NUL with a space in native storage");
    Require(peer.Request("utility-read") == "stream" && peer.SavedText() == "A B",
            "ordinary native Unicode consumer receives Copy All's original NUL replacement");
    peer.PreserveSavedText("clipboard-utilities-nul.txt");
    UtilityBytes(editor, "", 0, 0);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(!frame->GetMenuBar()->IsEnabled(copyAdd) &&
                !frame->GetMenuBar()->IsEnabled(frame->GetMenuBar()->FindMenuItem("Edit", "Copy All")),
            "empty document disables original native bulk-copy commands");
    peer.OfferText("sentinel");
    UtilityShortcut(frame, 'A', false, true);
    Require(peer.Request("utility-read") == "stream" && peer.SavedText() == "sentinel",
            "disabled native Alt+A retains clipboard for an empty document");
    Gesture(editor);
    editor->Send(Message::CopyRange, 0, 0);
    Require(peer.Request("utility-read") == "stream" && peer.SavedText().empty(),
            "direct empty-range Copy All publishes empty Unicode text");
    std::puts("PASS: original clipboard empty, mixed-EOL and NUL boundaries");
}

void UtilityRectangleText(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using enum Scintilla::Message;
    TestEditor::ResetStream(editor, "a1b\nc2d", 0, 0, Scintilla::EndOfLine::Lf);
    editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
    editor->Send(SetRectangularSelectionAnchor, 1);
    editor->Send(SetRectangularSelectionCaret, 6);
    Gesture(editor);
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", "Copy All"));
    Require(peer.Request("shape-read") == "stream" && peer.SavedText() == "a1b\nc2d" &&
                editor->Send(SelectionIsRectangle) && editor->Send(GetRectangularSelectionAnchor) == 1 &&
                editor->Send(GetRectangularSelectionCaret) == 6,
            "Copy All publishes the whole buffer while retaining rectangular selection");
    Gesture(editor);
    editor->Send(Copy);
    SettleClipboard();
    TestEditor::ResetStream(editor, "tail", 0, 4);
    Gesture(editor);
    Require(editor->CopyAdd(), "stream Copy Add accepts an earlier rectangular clipboard");
    Require(peer.Request("shape-read") == "stream" && peer.SavedText() == "1\n2\r\n\r\ntail",
            "Copy Add uses rectangle text without a synthetic native transport separator");
    TestEditor::ResetStream(editor, "a1b\n\n", 0, 0, Scintilla::EndOfLine::Lf);
    editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
    editor->Send(SetRectangularSelectionAnchor, 1);
    editor->Send(SetRectangularSelectionCaret, 4);
    editor->Send(SetRectangularSelectionCaretVirtualSpace, 0);
    Gesture(editor);
    editor->Send(Copy);
    SettleClipboard();
    TestEditor::ResetStream(editor, "tail", 0, 4);
    Gesture(editor);
    Require(editor->CopyAdd(), "append accepts a previously copied rectangle with an empty final row");
    Require(peer.Request("shape-read") == "stream" && peer.SavedText() == "a\n\r\n\r\ntail",
            "plain rectangle transfer preserves a genuine final row separator");
    peer.PreserveSavedText("clipboard-utilities-rectangle.txt");
}

class UtilityFeedback final : public wxModalDialogHook {
public:
    UtilityFeedback() { Register(); }
    int Enter(wxDialog*) override {
        ++count;
        return wxID_OK;
    }
    int count = 0;
};

void UtilityFallbacks(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using enum Scintilla::Message;
    const int copyAdd = frame->GetMenuBar()->FindMenuItem("Edit", "Copy Add");
    for (const char* offer : {"utility-empty", "nontext"}) {
        for (const auto mode : {LineSelectionMode::None, LineSelectionMode::VisualStudio, LineSelectionMode::Normal,
                                LineSelectionMode::OldVisualStudio}) {
            TestEditor::ResetStream(editor, "first\nlast", 2, 2);
            editor->SetLineSelectionMode(mode);
            Require(peer.Request(offer) == "ready", "independent process seeds a missing-Unicode clipboard");
            const auto before = peer.Request("utility-formats");
            Gesture(editor);
            Require(editor->CopyAdd(), "caret-only missing-Unicode fallback invokes underlying Copy");
            Require(peer.Request("utility-formats") == before && !editor->Send(CanPaste),
                    "underlying Copy leaves missing-Unicode clipboard unchanged for every current-line preference");
            TestEditor::RequireSelection(editor, 2, 2, "caret-only fallback preserves its endpoints");
        }
        TestEditor::ResetStream(editor, "first\nlast", 1, 4);
        Require(peer.Request(offer) == "ready", "seed missing Unicode for selected fallback");
        Gesture(editor);
        NativeSearch::Command(frame, copyAdd);
        Require(peer.Request("shape-read") == "stream" && peer.SavedText() == "irs",
                "selected missing-Unicode fallback transfers ordinary core selection text");
        TestEditor::ResetStream(editor, "a1b\nc2d", 0, 0, Scintilla::EndOfLine::Lf);
        editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
        editor->Send(SetRectangularSelectionAnchor, 1);
        editor->Send(SetRectangularSelectionCaret, 6);
        Require(peer.Request(offer) == "ready", "seed missing Unicode for rectangular fallback");
        Gesture(editor);
        UtilityFeedback feedback;
        NativeSearch::Command(frame, copyAdd);
        Require(feedback.count == 0 && peer.Request("shape-read") == "rectangle",
                "missing-Unicode branch copies a rectangle without the Unicode-append warning");
#ifdef __WXMSW__
        Require(peer.SavedText() == "1\n2", "Windows fallback retains original rectangle text");
#else
        Require(peer.SavedText() == "1\n2\n", "GTK fallback retains native rectangle transport meaning");
#endif
    }
    editor->SetLineSelectionMode(LineSelectionMode::VisualStudio);
    TestEditor::ResetStream(editor, "a1b\nc2d", 0, 0, Scintilla::EndOfLine::Lf);
    editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
    editor->Send(SetRectangularSelectionAnchor, 1);
    editor->Send(SetRectangularSelectionCaret, 6);
    peer.OfferText("unchanged");
    Gesture(editor);
    {
        UtilityFeedback feedback;
        NativeSearch::Command(frame, copyAdd);
        Require(feedback.count == 1 && peer.Request("utility-read") == "stream" && peer.SavedText() == "unchanged",
                "Unicode append reports a rectangular selection and preserves the independently owned offer");
    }
    Require(Text(editor) == "a1b\nc2d" && editor->Send(GetRectangularSelectionAnchor) == 1 &&
                editor->Send(GetRectangularSelectionCaret) == 6 && !editor->Send(CanUndo),
            "rectangle rejection retains editor bytes, rectangle and history");
    editor->Send(SetRectangularSelectionCaret, 1);
    Gesture(editor);
    Require(editor->CopyAdd(), "empty rectangle uses the original whole-buffer Unicode branch");
    Require(peer.Request("utility-read") == "stream" && peer.SavedText() == "unchanged\r\n\r\na1b\nc2d",
            "empty rectangle is separate from rejected nonempty rectangular selection");
    std::puts("PASS: original clipboard fallback branches and rectangular notification");
}

void UtilitySavedState(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using Scintilla::Message;
    const auto directory = TestFiles::TemporaryDirectory("clipboard-utilities-中文");
    std::filesystem::create_directory(directory);
    const std::array<TestFiles::EncodedFixture, 3> fixtures = {{
        {"utf8", FileEncoding::Utf8,
         "\x{ef}\x{bb}\x{bf}"
         "A B\r\n",
         "\x{ef}\x{bb}\x{bf}"
         "A B\r\n!"},
        {"gbk", FileEncoding::Gbk, "\x{d6}\x{d0}\r\n", "\x{d6}\x{d0}\r\n!"},
        {"utf16", FileEncoding::Utf16Le,
         std::string("\x{ff}\x{fe}"
                     "A\0 \0B\0\r\0\n\0",
                     12),
         std::string("\x{ff}\x{fe}"
                     "A\0 \0B\0\r\0\n\0!\0",
                     14)},
    }};
    for (const auto& fixture : fixtures) {
        using enum Scintilla::Message;
        const auto path = directory / (std::string(fixture.name) + ".txt");
        TestFiles::WriteBytes(path, fixture.before);
        editor->Send(SetSavePoint);
        Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened,
                "open independently encoded clipboard utility fixture");
        const auto text = Text(editor);
        const auto bom = frame->DocumentHasBom();
        const auto eol = editor->Send(GetEOLMode);
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        Require(!editor->Send(CanUndo) && editor->Send(CanRedo),
                "seed an original pending Redo before clipboard commands");
        editor->Send(SetSel, 3, 0);
        editor->Send(SetReadOnly, 1);
        {
            UtilityFeedback feedback;
            for (const char* label : {"Copy All", "Copy Add", "Clear Clipboard"}) {
                const int command = frame->GetMenuBar()->FindMenuItem("Edit", label);
                frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
                Require(frame->GetMenuBar()->IsEnabled(command),
                        "selected read-only document retains copy availability");
                Gesture(editor);
                NativeSearch::Command(frame, command);
            }
            Require(feedback.count == 0, "successful clipboard utilities produce no modal notification");
        }
        Require(peer.Request("utility-formats") == "empty", "encoded utility commands leave no clipboard formats");
        Require(Text(editor) == text, "clipboard utilities retain full decoded editor bytes");
        Require(frame->DocumentEncoding() == fixture.encoding && frame->DocumentHasBom() == bom &&
                    editor->Send(GetEOLMode) == eol,
                "clipboard utilities retain encoding, BOM and EOL metadata");
        Require(!editor->Send(GetModify), "clipboard utilities retain document save point");
        Require(!editor->Send(CanUndo) && !editor->Send(CanRedo),
                "read-only clipboard commands retain disabled Undo/Redo availability");
        TestEditor::RequireSelection(editor, 3, 0, "clipboard utilities retain reverse selected endpoints");
        editor->Send(SetReadOnly, 0);
        Require(!editor->Send(CanUndo) && editor->Send(CanRedo),
                "clipboard commands preserve pending Redo while read-only commands are disabled");
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == fixture.before,
                "clipboard utilities independently save the unchanged original encoded bytes");
        const auto artifact = std::string("clipboard-utilities-") + fixture.name;
        std::filesystem::copy_file(path, artifact + "-before.txt", std::filesystem::copy_options::overwrite_existing);
        editor->Send(Redo);
        TestFiles::RequireSavedUndoRedo(frame, path, fixture,
                                        {"clipboard commands preserve previous Redo encoded result",
                                         "clipboard commands preserve previous Undo encoded result",
                                         "clipboard commands preserve repeated Redo encoded result"});
        std::filesystem::copy_file(path, artifact + "-after.txt", std::filesystem::copy_options::overwrite_existing);
    }
    std::filesystem::remove_all(directory);
    std::puts("PASS: clipboard utilities retain encoded disk bytes and original Undo/Redo");
}

void Utilities(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using enum Scintilla::Message;
    const int copyAll = frame->GetMenuBar()->FindMenuItem("Edit", "Copy All");
    Require(copyAll != wxNOT_FOUND, "native Copy All menu exists");
    const std::string text = "first\r\n中文😀\nlast\rtail";
    TestEditor::ResetStream(editor, text.c_str());
    editor->Send(SetSel, 12, 2);
    const auto anchor = editor->Send(GetAnchor);
    const auto caret = editor->Send(GetCurrentPos);
    Gesture(editor);
    NativeSearch::Command(frame, copyAll);
    Require(peer.Request("shape-read") == "stream" && peer.SavedText() == text,
            "Copy All transfers whole Unicode mixed-EOL buffer as native stream text");
    peer.PreserveSavedText("clipboard-utilities-peer.txt");
    Require(Text(editor) == text && editor->Send(GetAnchor) == anchor && editor->Send(GetCurrentPos) == caret &&
                !editor->Send(GetModify) && !editor->Send(CanUndo),
            "Copy All retains selection, caret, bytes and save point");
    UtilityShortcut(frame, 'A', false, true);
    Require(peer.Request("shape-read") == "stream" && peer.SavedText() == text, "native Alt+A invokes Copy All");
    std::puts("PASS: native Copy All");
    const int copyAdd = frame->GetMenuBar()->FindMenuItem("Edit", "Copy Add");
    Require(copyAdd != wxNOT_FOUND, "native Copy Add menu exists");
    TestEditor::ResetStream(editor, "alpha\nbeta", 0, 5);
    Require(peer.Request("shape-line") == "ready", "independent process owns tagged Unicode clipboard");
    Gesture(editor);
    NativeSearch::Command(frame, copyAdd);
    Require(peer.Request("shape-read") == "stream" && peer.SavedText() == "中文\tX\n日本\tY\r\n\r\nalpha",
            "Copy Add appends two CRLF separators and selected text while dropping line tags");
    Require(Text(editor) == "alpha\nbeta" && editor->Send(GetAnchor) == 0 && editor->Send(GetCurrentPos) == 5 &&
                !editor->Send(GetModify) && !editor->Send(CanUndo),
            "Copy Add retains document, selection, save point and history");
    Require(peer.Request("shape-line") == "ready", "prepare independently owned clipboard for native Ctrl+E");
    UtilityShortcut(frame, 'E', true);
    Require(peer.Request("shape-read") == "stream" && peer.SavedText() == "中文\tX\n日本\tY\r\n\r\nalpha",
            "native Ctrl+E invokes Copy Add");
    std::puts("PASS: native Copy Add");
    const int clearClipboard = frame->GetMenuBar()->FindMenuItem("Edit", "Clear Clipboard");
    Require(clearClipboard != wxNOT_FOUND, "native Clear Clipboard menu exists");
    Require(peer.Request("nontext") == "ready" && peer.Request("utility-formats") == "data",
            "independent owner publishes a non-text clipboard format");
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame->GetMenuBar()->IsEnabled(clearClipboard), "any native format enables Clear Clipboard");
#ifdef __WXMSW__
    Require(peer.Request("hold") == "held", "independent process holds the non-text clipboard during menu update");
    const auto formatsWhileHeld = ::CountClipboardFormats();
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    const bool clearEnabledWhileHeld = frame->GetMenuBar()->IsEnabled(clearClipboard);
    Require(peer.Request("release") == "released", "independent process releases the clipboard after menu update");
    Require(formatsWhileHeld > 0, "native clipboard format count remains queryable while another process holds it");
    Require(clearEnabledWhileHeld, "Clear Clipboard availability follows native format count without opening it");
#endif
    Gesture(editor);
    NativeSearch::Command(frame, clearClipboard);
    Require(peer.Request("utility-formats") == "empty", "independent native process observes a cleared clipboard");
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(!frame->GetMenuBar()->IsEnabled(clearClipboard), "empty native clipboard disables Clear Clipboard");
    Require(Text(editor) == "alpha\nbeta" && editor->Send(GetAnchor) == 0 && editor->Send(GetCurrentPos) == 5 &&
                !editor->Send(GetModify) && !editor->Send(CanUndo),
            "Clear Clipboard retains document, selection, save point and history");
    std::puts("PASS: native Clear Clipboard");
    UtilityRectangleText(frame, editor, peer);
    UtilityTextBoundaries(frame, editor, peer);
    UtilityFallbacks(frame, editor, peer);
    UtilitySavedState(frame, editor, peer);
#ifdef __WXMSW__
    // Adjacent raw C2 A0 bytes are valid UTF-8 for NBSP, but in the native
    // document they represent two CP1252 characters or one GBK character.
    for (auto page : {FileEncoding::Windows1252, FileEncoding::Gbk}) {
        const auto path = TestFiles::TemporaryDirectory("clipboard-native.txt");
        TestFiles::OpenEmptyAnsi(frame, path, page);
        const std::string before = "A\xc2\xa0éZ";
        const std::string selected = page == FileEncoding::Gbk ? "\u807dé" : "Â\u00a0é";
        EditorCoreObservation::SetNativeText(*editor, before, {{1, 3}});
        editor->Send(SetSel, 5, 1);
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        editor->Send(Copy);
        Require(peer.Request("utility-read") == "stream" && peer.SavedText() == selected,
                "Copy decodes native runs separately from ordinary UTF-8 using the document page");
        editor->Send(CopyRange, 0, before.size());
        Require(peer.Request("utility-read") == "stream" && peer.SavedText() == "A" + selected + "Z",
                "Copy All includes native runs outside the main selection");
        editor->Send(LineCopy, 1);
        Require(peer.Request("shape-read") == "line" && peer.SavedText() == "A" + selected + "Z",
                "Line Copy keeps the original clipboard tag and native text");
        peer.OfferText("old");
        Require(editor->CopyAdd() && peer.Request("utility-read") == "stream" &&
                    peer.SavedText() == "old\r\n\r\n" + selected,
                "Copy Add appends the decoded native selection");
        editor->Send(Cut);
        Require(peer.Request("utility-read") == "stream" && peer.SavedText() == selected && Text(editor) == "AZ",
                "Cut publishes the same native selection as Copy");
        editor->Send(Undo);
        Require(Text(editor) == before && *editor->RawNativeBytes() == NativeByteRanges{{1, 3}},
                "Undo restores the original native bytes after Cut");
        editor->Send(SetSel, 0, 0);
        peer.OfferText("old");
        Require(editor->CopyAdd() && peer.Request("utility-read") == "stream" &&
                    peer.SavedText() == "old\r\n\r\nA" + selected + "Z",
                "whole-document Copy Add decodes the same native bytes");
        std::filesystem::remove(path);
    }
#endif
}

void PathTextCopies(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using Scintilla::Message;
    auto* edit = frame->GetMenuBar()->GetMenu(frame->GetMenuBar()->FindMenu("Edit"));
    const int submenu = edit->FindItem("Copy to Clipboard");
    Require(submenu != wxNOT_FOUND, "original Copy to Clipboard submenu exists");
    auto* copy = edit->FindItem(submenu)->GetSubMenu();
    const auto state = [editor] {
        using enum Scintilla::Message;
        std::vector<intptr_t> result;
        for (const auto message : {GetAnchor, GetCurrentPos, GetModify, CanUndo, CanRedo, GetSelections,
                                   GetMainSelection, GetSelectionMode, GetEOLMode, GetReadOnly})
            result.push_back(editor->Send(message));
        for (intptr_t i = 0; i < editor->Send(GetSelections); ++i) {
            result.push_back(editor->Send(GetSelectionNAnchor, i));
            result.push_back(editor->Send(GetSelectionNCaret, i));
        }
        return result;
    };
    const auto check = [&](const char* label, std::string_view expected, int shortcut = 0) {
        const int id = copy->FindItem(label);
        Require(id != wxNOT_FOUND, "original filename copy command exists");
        // Every command must replace owned shaped bytes, even for repeated names.
        peer.OfferText("owned path-text clipboard baseline\n", "utility-offer-both");
        if (shortcut)
            Require(peer.Request("copy") == "ready", "independent peer seeds distinct owned text before shortcut");
        const auto before = state();
        const auto text = Text(editor);
        const auto encoding = frame->DocumentEncoding();
        const bool bom = frame->DocumentHasBom();
        if (shortcut) {
            std::println("Checking native {}Shift+F9 publication", shortcut == 2 ? "Alt+" : "");
            const auto title = frame->GetTitle();
            const auto focusName = wxString::Format("wxnotepad path copy target %lu", wxGetProcessId());
            frame->SetTitle(focusName);
            NativeKeys::Shortcut(frame, WXK_F9, false, shortcut == 2, true, nullptr, focusName);
            frame->SetTitle(title);
        } else {
            Gesture(editor);
            NativeSearch::Command(frame, id);
        }
        Require(peer.Request("shape-read") == "stream" && peer.SavedText() == expected,
                "independent native clipboard peer receives original literal filename text without shape tags");
        Require(Text(editor) == text && state() == before && frame->DocumentEncoding() == encoding &&
                    frame->DocumentHasBom() == bom,
                "copying preserves text, directed/all selection ranges, histories, save point and metadata");
    };
    TestEditor::ResetStream(editor, "AoldZ", 4, 1);
    for (const char* label : {"File Name", "File Name and Ext.", "Full Path Name"})
        check(label, "Untitled");
    const auto directory = TestFiles::TemporaryDirectory("path-text-copy") / std::filesystem::path(u8"目录😀");
    std::filesystem::create_directories(directory);
    const std::array<std::pair<const char*, const char*>, 8> names = {{{"report.txt", "report"},
                                                                       {"archive.part.txt", "archive.part"},
                                                                       {"README", "README"},
                                                                       {".env", ""},
                                                                       {".config.json", ".config"},
                                                                       {"dot.before space", "dot.before space"},
                                                                       {"no.ext space.txt", "no.ext space"},
                                                                       {"é中文😀.txt", "é中文😀"}}};
    for (const auto& [name, base] : names) {
        const auto path = directory / TestFiles::Utf8Path(name);
        TestFiles::WriteBytes(path, "AoldZ");
        editor->Send(Message::SetSavePoint);
        Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
                "copy filename fixture opens through native document identity");
        TestEditor::ResetStream(editor, "AoldZ", 4, 1);
        check("File Name", base);
        check("File Name and Ext.", name);
        check("Full Path Name", TestFiles::Filename(path).utf8_string());
    }
    const auto legacyPath = directory / std::filesystem::path(u8"é中文😀.txt");
    Require(frame->Open(TestFiles::Filename(legacyPath), FileEncoding::Gbk).status == OpenStatus::Opened,
            "open explicit GBK identity before Unicode clipboard publication");
    check("File Name and Ext.", "é中文😀.txt");
    for (const int shape : {0, 1, 2, 3, 4}) {
        TestEditor::ResetStream(editor, "abcd\nefgh", 1, 2, Scintilla::EndOfLine::Lf);
        if (shape == 0)
            editor->Send(Message::SetSel, 1, 1);
        else if (shape == 1)
            editor->Send(Message::AddSelection, 7, 6);
        else if (shape == 2) {
            editor->Send(Message::SetSelectionMode,
                         static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
            editor->Send(Message::SetRectangularSelectionAnchor, 1);
            editor->Send(Message::SetRectangularSelectionCaret, 7);
        } else if (shape == 3)
            editor->Send(Message::SetReadOnly, 1);
        else {
            editor->Send(Message::AppendText, 1, reinterpret_cast<intptr_t>("!"));
            check("File Name and Ext.", "é中文😀.txt");
            editor->Send(Message::Undo);
        }
        check("File Name and Ext.", "é中文😀.txt");
    }
    editor->Send(Message::SetReadOnly, 0);
    check("File Name and Ext.", "é中文😀.txt", 1);
    check("Full Path Name", frame->DocumentPath().utf8_string(), 2);
    const auto previous = frame->DocumentPath();
    Require(frame->SaveAs(std::nullopt).status == SaveStatus::Cancelled && frame->DocumentPath() == previous,
            "cancelled Save As retains the copied identity");
    check("File Name and Ext.", "é中文😀.txt");
    Require(frame->SaveAs(TestFiles::Filename(directory / "missing" / "failed.txt")).status == SaveStatus::Failed &&
                frame->DocumentPath() == previous,
            "failed Save As retains the copied identity");
    check("Full Path Name", previous.utf8_string());
    const auto renamed = directory / "renamed.txt";
    Require(frame->SaveAs(TestFiles::Filename(renamed)).status == SaveStatus::Saved,
            "successful Save As commits the copied identity");
    check("File Name and Ext.", "renamed.txt");
    check("Full Path Name", TestFiles::Filename(renamed).utf8_string());
    std::filesystem::remove(renamed);
    check("File Name and Ext.", "renamed.txt");
    std::puts("PASS: all three name/path copy commands, literal Unicode/native paths, identity transitions,");
    std::puts("      real menu/shortcuts, plain native peer bytes and unchanged editor/history/metadata");
}

void ReadOnlyCommands(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using Scintilla::Message;
    const int mode = frame->GetMenuBar()->FindMenuItem("File", "Read Only Mode");
    Require(mode != wxNOT_FOUND, "original read-only mode exists in the native File Mode menu");
    for (bool keyboard : {false, true}) {
        TestEditor::ResetStream(editor, "alpha\r\nbeta\r\n", 1, 4);
        Require(peer.Request("copy") == "ready", "independent stock app publishes the clipboard seed");
        const auto seed = peer.Request("paste");
        Gesture(editor);
        NativeSearch::Command(frame, mode);
        Require(frame->GetMenuBar()->IsEnabled(wxID_CUT), "original nonempty Cut stays enabled while protected");
        if (keyboard)
            NativeLineShortcut(editor, 'X', false);
        else
            NativeSearch::Command(frame, wxID_CUT);
        Require(Text(editor) == "alpha\r\nbeta\r\n" && !editor->Send(Message::GetModify) &&
                    editor->Send(Message::GetUndoActions) == 0 && peer.Request("paste") == seed,
                "protected native Cut and Ctrl+X retain bytes, save point, history and independent clipboard bytes");
        TestEditor::RequireSelection(editor, 1, 4, "original protected stream Cut retains selection");
        Gesture(editor);
        if (keyboard)
            NativeLineShortcut(editor, 'X', true);
        else
            NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", "Cut Line"));
        Require(Text(editor) == "alpha\r\nbeta\r\n" && peer.Request("paste") == seed,
                "protected native Cut Line and Ctrl+Shift+X preserve document and independently received clipboard");
        TestEditor::RequireSelection(editor, 7, 0,
                                     "original protected Cut Line expands selection before rejecting writes");
        editor->Send(Message::SetSel, 1, 4);
        Gesture(editor);
        if (keyboard)
            NativeLineShortcut(editor, 'C', false);
        else
            NativeSearch::Command(frame, wxID_COPY);
        Require(peer.Request("paste") == "lph", "native Copy and Ctrl+C remain usable on protected selections");

        TestEditor::ResetStream(editor, "alpha\r\nbeta\r\n", 4, 1);
        Require(peer.Request("copy") == "ready", "republish independent native text before protected Paste");
        Gesture(editor);
        NativeSearch::Command(frame, mode);
        Require(!frame->GetMenuBar()->IsEnabled(wxID_PASTE),
                "original native Paste menu is disabled by write protection");
        if (keyboard)
            NativeLineShortcut(editor, 'V', false);
        else
            editor->Send(Message::Paste);
        Require(Text(editor) == "alpha\r\nbeta\r\n" && !editor->Send(Message::GetModify) &&
                    editor->Send(Message::GetUndoActions) == 0 && peer.Request("paste") == seed,
                "protected Ctrl+V and independent editor-message Paste preserve text and history");
        // Original IDR_MAINWND consumes disabled Ctrl+V without dispatching SCI_PASTE.
        TestEditor::RequireSelection(editor, keyboard ? 4 : 1, 1,
                                     keyboard ? "original disabled Ctrl+V retains the selection"
                                              : "original direct protected Paste retains selection collapse");
    }
    TestEditor::ResetStream(editor, "history");
    editor->Send(Message::AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Message::Undo);
    NativeSearch::Command(frame, mode);
    const auto history = editor->Send(Message::GetUndoCurrent);
    NativeLineShortcut(editor, 'Z', false);
    NativeLineShortcut(editor, 'Y', false);
    Require(Text(editor) == "history" && editor->Send(Message::GetUndoCurrent) == history,
            "protected native Ctrl+Z/Ctrl+Y retain the underlying history cursor");
    NativeSearch::Command(frame, mode);
    editor->Send(Message::Redo);
    Require(Text(editor) == "history!", "original Redo survives protected keyboard Undo/Redo attempts");
    std::puts("PASS: F10 mode, native/keyboard Cut/Copy/Paste/Undo/Redo with independently received clipboard bytes");
}
void SwapNow(EditorControl* editor) {
    Gesture(editor);
    editor->SwapClipboard();
}

void SwapCharacterBoundaries(EditorControl* editor, Peer& peer) {
    using enum Scintilla::Message;
    for (const auto* unit : {"中", "😀", "\r\n"}) {
        const std::string original = std::string("a") + unit + "b";
        const auto start = static_cast<intptr_t>(original.size() - 1);
        TestEditor::ResetStream(editor, original.c_str(), 2, 2);
        peer.OfferText("Q");
        SwapNow(editor);
        Require(Text(editor) == std::string("a") + unit + "Qb", "caret Swap pastes after the complete character");
        TestEditor::RequireSelection(editor, start, start + 1, "caret Swap selects only the inserted text");
        editor->Send(Undo);
        Require(Text(editor) == original && !editor->Send(CanUndo), "one Undo removes the pasted text");
        editor->Send(Redo);
        TestEditor::RequireSelection(editor, start, start + 1, "Redo excludes the original character from Swap");
        editor->Send(Clear);
        Require(Text(editor) == original, "deleting the swapped text preserves the adjacent character");
    }
    for (const bool empty : {false, true}) {
        TestEditor::ResetStream(editor, empty ? "a\rb" : "a\roldb", empty ? 2 : 5, 2, Scintilla::EndOfLine::Lf);
        editor->Send(SetPasteConvertEndings, 1);
        peer.OfferText("\nQ");
        SwapNow(editor);
        Require(Text(editor) == "a\r\nQb", "the inserted LF joins the original CR");
        TestEditor::RequireSelection(editor, empty ? 3 : 4, empty ? 4 : 3, "Swap excludes the original CR");
        editor->Send(Clear);
        Require(Text(editor) == "a\r\nb", "deleting the swapped text preserves the joined line break");
        TestEditor::ResetStream(editor, empty ? "a\nb" : "aold\nb", 1, empty ? 1 : 4, Scintilla::EndOfLine::Cr);
        peer.OfferText("Q\r");
        SwapNow(editor);
        Require(Text(editor) == "aQ\r\nb", "the inserted CR joins the original LF");
        TestEditor::RequireSelection(editor, 1, 2, "Swap excludes the original LF");
        editor->Send(Clear);
        Require(Text(editor) == "a\r\nb", "clearing a swapped suffix preserves the joined line break");
    }
    TestEditor::ResetStream(editor, "Aold中", 4, 1);
    editor->Send(SetReadOnly, 1);
    peer.OfferText("1234");
    SwapNow(editor);
    editor->Send(SetReadOnly, 0);
    TestEditor::RequireSelection(editor, 4, 1, "protected Swap avoids splitting an adjacent character");
    editor->Send(Clear);
    Require(Text(editor) == "A中", "deleting after unlock preserves the adjacent character");

    TestEditor::ResetStream(editor, "abcd efgh", 1, 3);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    editor->Send(AddSelection, 8, 6);
    editor->Send(SetMainSelection, 1);
    peer.OfferText("中");
    SwapNow(editor);
    Require(Text(editor) == "ad e中h", "Swap inserts at the shifted main selection");
    TestEditor::RequireSelection(editor, 4, 7, "a shifted Swap selects the whole inserted character");
    editor->Send(Undo);
    editor->Send(Redo);
    TestEditor::RequireSelection(editor, 4, 7, "Redo restores the safe Swap range");
    editor->Send(SetMultipleSelection, 0);
    editor->Send(SetAdditionalSelectionTyping, 0);

    TestEditor::ResetStream(editor, "AoldZ", 2, 2, Scintilla::EndOfLine::CrLf);
    peer.OfferText("中", "utility-offer-line");
    SwapNow(editor);
    Require(Text(editor) == "中\r\nAoldZ", "line Swap inserts the Unicode offer before the caret line");
    TestEditor::RequireSelection(editor, 0, 5, "line Swap selects the character and generated CRLF only");
    editor->Send(Clear);
    Require(Text(editor) == "AoldZ", "Delete after line Swap preserves the original line prefix");
}

void SwapBoundaries(EditorControl* editor, Peer& peer) {
    using Scintilla::Message;
    // Literal original Windows results at Notepad4 89b8b36; see original-clipboard-transfer.md.
    struct EolCase {
        Scintilla::EndOfLine mode;
        const char* selected;
        intptr_t selectedEnd;
        const char* pasted;
        intptr_t pastedEnd;
    };
    const std::array<EolCase, 3> endings = {{
        {Scintilla::EndOfLine::CrLf, "AX\r\nY\r\nZ\r\nQZ", 11, "AoX\r\nY\r\nZ\r\nQldZ", 12},
        {Scintilla::EndOfLine::Cr, "AX\rY\rZ\rQZ", 8, "AoX\rY\rZ\rQldZ", 9},
        {Scintilla::EndOfLine::Lf, "AX\nY\nZ\nQZ", 8, "AoX\nY\nZ\nQldZ", 9},
    }};
    for (const auto& fixture : endings) {
        for (const bool convert : {false, true}) {
            TestEditor::ResetStream(editor, "AoldZ", 1, 4, fixture.mode);
            editor->Send(Message::SetPasteConvertEndings, convert);
            peer.OfferText("X\r\nY\nZ\rQ");
            SwapNow(editor);
            Require(Text(editor) == fixture.selected,
                    "selected Swap always applies original clipboard EOL normalization");
            TestEditor::RequireSelection(editor, 1, fixture.selectedEnd,
                                         "normalized selected Swap uses byte endpoints");
            Require(peer.Request("utility-read") == "stream" && peer.SavedText() == "old",
                    "normalized Swap independently transfers the original cut bytes");
            TestEditor::ResetStream(editor, "AoldZ", 2, 2, fixture.mode);
            peer.OfferText("X\r\nY\nZ\rQ");
            SwapNow(editor);
            Require(Text(editor) == (convert ? fixture.pasted : "AoX\r\nY\nZ\rQldZ"),
                    "empty-selection Swap preserves the ordinary paste-convert setting");
            TestEditor::RequireSelection(editor, 2, convert ? fixture.pastedEnd : 10,
                                         "ordinary Paste determines the exact selected span");
            editor->Send(Message::Undo);
            TestEditor::RequireSelection(editor, 2, 2, "Undo restores the caret before Swap");
            editor->Send(Message::Redo);
            TestEditor::RequireSelection(editor, 2, convert ? fixture.pastedEnd : 10,
                                         "Redo selects the same pasted span as Swap");
            Require(peer.Request("utility-formats") == "empty",
                    "mixed-EOL caret Swap independently clears native data");
        }
    }
    editor->Send(Message::SetPasteConvertEndings, 1);
    for (const auto& offer : {std::string(), std::string("\0suffix", 7), std::string("X\0suffix", 8)}) {
        const bool inserts = !offer.empty() && offer.front() == 'X';
        TestEditor::ResetStream(editor, "AoldZ", 1, 4);
        peer.OfferText(offer);
        SwapNow(editor);
        Require(Text(editor) == (inserts ? "AXZ" : "AoldZ") && (editor->Send(Message::GetModify) != 0) == inserts &&
                    (editor->Send(Message::CanUndo) != 0) == inserts,
                "selected Swap uses the native C-string boundary and leaves empty text unchanged");
        TestEditor::RequireSelection(editor, 1, inserts ? 2 : 4,
                                     "selected C-string boundary retains original endpoints");
        Require(peer.Request("utility-read") == "stream" && peer.SavedText() == (inserts ? "old" : ""),
                "independent consumer sees original C-string clipboard results");
        TestEditor::ResetStream(editor, "AoldZ", 2, 2);
        peer.OfferText(offer);
        SwapNow(editor);
        Require(Text(editor) == (inserts ? "AoXldZ" : "AoldZ") && peer.Request("utility-formats") == "empty",
                "caret C-string Swap clears Unicode even when Paste inserts nothing");
    }
    UtilityBytes(editor, std::string("A\0BCZ", 5), 0, 4);
    peer.OfferText("Q");
    SwapNow(editor);
    Require(Text(editor) == "QZ" && peer.Request("utility-read") == "stream" && peer.SavedText() == "A BC",
            "Swap Cut preserves original selected NUL-to-space clipboard conversion");
    editor->Send(Message::Undo);
    Require(Text(editor) == std::string("A\0BCZ", 5), "single Undo independently restores original embedded NUL bytes");
    TestEditor::ResetStream(editor, "A中文😀Z", 1, 11);
    peer.OfferText("X");
    SwapNow(editor);
    Require(Text(editor) == "AXZ" && peer.Request("utility-read") == "stream" && peer.SavedText() == "中文😀",
            "selected Swap independently transfers the original non-ASCII cut text as native Unicode");
    std::puts("PASS: original Swap EOL and empty/embedded-NUL text boundaries");
}

void SwapAvailability(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using enum Scintilla::Message;
    const int swap = frame->GetMenuBar()->FindMenuItem("Edit", "Swap");
    for (const char* offer : {"utility-empty", "nontext"}) {
        TestEditor::ResetStream(editor, "AoldZ", 1, 4);
        Require(peer.Request(offer) == "ready", "independent owner publishes absent/non-text Swap fixture");
        const auto formats = peer.Request("utility-formats");
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(frame->GetMenuBar()->IsEnabled(swap), "selection enables Swap without native paste capability");
        SwapNow(editor);
        Require(Text(editor) == "AoldZ" && !editor->Send(CanUndo) && !editor->Send(GetModify) &&
                    peer.Request("utility-formats") == formats,
                "unreadable selected Swap retains document history and independent native formats");
        editor->Send(SetSel, 2, 2);
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(!frame->GetMenuBar()->IsEnabled(swap), "absent/non-text caret disables native Swap");
        UtilityShortcut(frame, 'K', true);
        Require(peer.Request("utility-formats") == formats, "disabled native Ctrl+K retains the independent offer");
        SwapNow(editor);
        Require(Text(editor) == "AoldZ" && !editor->Send(CanUndo) && peer.Request("utility-formats") == "empty",
                "forced caret command clears non-text formats separately from native availability");
    }
    const int readOnly = frame->GetMenuBar()->FindMenuItem("File", "Read Only Mode");
    for (const bool empty : {false, true}) {
        TestEditor::ResetStream(editor, "AoldZ", empty ? 2 : 1, empty ? 2 : 4);
        peer.OfferText("replacement");
        NativeSearch::Command(frame, readOnly);
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(frame->GetMenuBar()->IsEnabled(swap) == !empty, "original selection enables Swap in read-only mode");
        SwapNow(editor);
        Require(Text(editor) == "AoldZ" && !editor->Send(GetModify) && !editor->Send(CanUndo),
                "read-only Swap retains document bytes and history");
        TestEditor::RequireSelection(editor, empty ? 2 : 1, empty ? 2 : 5,
                                     "read-only Swap retains original selected endpoint side effect");
        if (empty)
            Require(peer.Request("utility-formats") == "empty", "forced read-only caret Swap clears the native offer");
        else
            Require(peer.Request("utility-read") == "stream" && peer.SavedText() == "replacement",
                    "selected read-only Swap independently retains the offered text");
        NativeSearch::Command(frame, readOnly);
    }
    TestEditor::ResetStream(editor, "AoldZ", 1, 4);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
    editor->Send(SetSel, 1, 4);
    Require(peer.Request("nontext") == "ready", "prepare a non-text no-op with pending Redo");
    SwapNow(editor);
    Require(!editor->Send(CanUndo) && editor->Send(CanRedo), "no-op Swap preserves pending Redo");
    peer.OfferText("X");
    SwapNow(editor);
    Require(Text(editor) == "AXZ" && !editor->Send(CanRedo), "actual Swap replaces the old Redo branch");
#ifdef __WXMSW__
    TestEditor::ResetStream(editor, "AoldZ", 1, 4);
    peer.OfferText("owned held offer");
    Require(peer.Request("hold") == "held", "independent process holds Windows clipboard");
    SwapNow(editor);
    Require(peer.Request("release") == "released", "independent process releases Windows clipboard");
    Require(Text(editor) == "AoldZ" && !editor->Send(GetModify) && peer.Request("utility-read") == "stream" &&
                peer.SavedText() == "owned held offer",
            "unavailable Windows clipboard leaves selected Swap unchanged");
#endif
    std::puts("PASS: native Swap availability, read-only outcomes, unavailable text and pending Redo");
}

void RequireRectangleRanges(EditorControl* editor, bool reverse) {
    using Scintilla::Message;
    const std::array<std::array<intptr_t, 2>, 3> ranges = {{{1, 2}, {7, 8}, {13, 14}}};
    for (int index = 0; index < 3; ++index) {
        const auto& range = ranges[reverse ? 2 - index : index];
        Require(editor->Send(Message::GetSelectionNAnchor, index) == range[reverse ? 1 : 0] &&
                    editor->Send(Message::GetSelectionNCaret, index) == range[reverse ? 0 : 1],
                "native rectangular ranges match independent original byte positions");
    }
}
void SwapColumnCarets(EditorControl* editor, Peer& peer) {
    using enum Scintilla::Message;
    const auto savedMode = editor->Send(GetMultiPaste);
    for (const bool reverse : {false, true}) {
        const auto reset = [&] {
            TestEditor::ResetStream(editor, "ab\r\nab", 0, 0, Scintilla::EndOfLine::CrLf);
            editor->Send(SetRectangularSelectionAnchor, reverse ? 5 : 1);
            editor->Send(SetRectangularSelectionCaret, reverse ? 1 : 5);
            Require(editor->Send(GetSelectionEmpty) && editor->Send(GetSelections) == 2,
                    "column Swap starts at two empty carets");
        };
        for (const auto mode : {Scintilla::MultiPaste::Once, Scintilla::MultiPaste::Each}) {
            reset();
            editor->Send(SetMultiPaste, std::to_underlying(mode));
            editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("Q"));
            SwapNow(editor);
            const bool each = mode == Scintilla::MultiPaste::Each;
            const auto start = each && !reverse ? 6 : 1;
            Require(Text(editor) == (each ? "aQb\r\naQb" : "aQb\r\nab"), "column Swap follows Once and Each");
            TestEditor::RequireSelection(editor, start, start + 1, "column Swap selects just the main insertion");
            editor->Send(Undo);
            Require(Text(editor) == "ab\r\nab" && editor->Send(SelectionIsRectangle) && !editor->Send(CanUndo),
                    "Undo restores the empty column");
            editor->Send(Redo);
            TestEditor::RequireSelection(editor, start, start + 1, "Redo selects the main column insertion");
            editor->Send(Clear);
            Require(Text(editor) == (!each     ? "ab\r\nab"
                                     : reverse ? "ab\r\naQb"
                                               : "aQb\r\nab"),
                    "clearing a column Swap leaves adjacent text and line endings intact");
        }
        reset();
        peer.OfferText("X\r\nY\r\n", "utility-offer-rectangle");
        SwapNow(editor);
        Require(Text(editor) == "aXb\r\naYb", "rectangle offer inserts at the top of the empty column");
        TestEditor::RequireSelection(editor, 1, 1, "rectangle Swap does not select the text between the corners");
        editor->Send(Undo);
        Require(Text(editor) == "ab\r\nab" && editor->Send(SelectionIsRectangle) &&
                    editor->Send(GetRectangularSelectionAnchor) == (reverse ? 5 : 1) &&
                    editor->Send(GetRectangularSelectionCaret) == (reverse ? 1 : 5),
                "Undo restores both corners after a rectangular offer");
    }
    editor->Send(SetMultiPaste, savedMode);
}

void SwapSelectedRectangles(EditorControl* editor, Peer& peer) {
    using Scintilla::Message;
    for (const bool reverse : {false, true}) {
        using enum Scintilla::Message;
        // Identical rows keep the original post-Cut rectangle geometry independent of native fonts.
        TestEditor::ResetStream(editor, "abcd\r\nabcd\r\nabcd", 0, 0, Scintilla::EndOfLine::CrLf);
        wxYield();
        editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
        editor->Send(SetRectangularSelectionAnchor, reverse ? 14 : 1);
        editor->Send(SetRectangularSelectionCaret, reverse ? 1 : 14);
        peer.OfferText("Q\nR");
        Require(editor->Send(GetSelections) == 3 && editor->Send(GetMainSelection) == 2,
                "uniform native rectangle matches independently captured original selection state");
        RequireRectangleRanges(editor, reverse);
        SwapNow(editor);
        Require(Text(editor) == (reverse ? "aQ\r\nRcd\r\nacd\r\nacd" : "acd\r\nacd\r\naQ\r\nRcd"),
                "selected rectangle Swap retains original main-range insertion site");
        const auto check = [&] {
            TestEditor::RequireSelection(editor, reverse ? 5 : 11, reverse ? 1 : 15,
                                         "rectangle Swap selects the actual replacement in the original direction");
        };
        check();
        Require(!editor->Send(SelectionIsRectangle) && peer.Request("utility-read") == "rectangle",
                "selected rectangle Swap independently publishes original rectangular Cut metadata");
#ifdef __WXGTK__
        Require(peer.SavedText() == "b\r\nb\r\nb\n", "GTK native rectangle retains its required LF transport carrier");
#else
        Require(peer.SavedText() == "b\r\nb\r\nb", "Windows native rectangle retains original cut text bytes");
#endif
        peer.PreserveSavedText("clipboard-swap-rectangle-peer.txt");
        editor->Send(Undo);
        Require(Text(editor) == "abcd\r\nabcd\r\nabcd" && !editor->Send(CanUndo),
                "one Undo restores the rectangle before Swap");
        editor->Send(Redo);
        check();
        editor->Send(Clear);
        Require(Text(editor) == "acd\r\nacd\r\nacd", "Delete after rectangle Swap only removes the replacement");
    }
}
void SwapRectanglePlainText(EditorControl* editor) {
    using Scintilla::Message;
    // Our earlier rectangle Copy offers exact plain text in addition to its native shape carrier.
    for (const bool emptyLastRow : {false, true}) {
        using enum Scintilla::Message;
        TestEditor::ResetStream(editor, emptyLastRow ? "a1b\n\n" : "a1b\nc2d", 0, 0, Scintilla::EndOfLine::Lf);
        editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
        editor->Send(SetRectangularSelectionAnchor, 1);
        editor->Send(SetRectangularSelectionCaret, emptyLastRow ? 4 : 6);
        if (emptyLastRow) editor->Send(SetRectangularSelectionCaretVirtualSpace, 2);
        Gesture(editor);
        editor->Send(Copy);
        TestEditor::ResetStream(editor, "AoldZ", 1, 4, Scintilla::EndOfLine::Lf);
        SwapNow(editor);
        Require(Text(editor) == (emptyLastRow ? "A1\nZ" : "A1\n2Z"),
                "selected Swap retains exact rectangle plain text and genuine empty final rows");
    }
}
void SwapShapes(EditorControl* editor, Peer& peer) {
    using Scintilla::Message;
    TestEditor::ResetStream(editor, "a\r\nbb\r\n\r\nlast", 7, 4, Scintilla::EndOfLine::CrLf);
    editor->Send(Message::SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
    peer.OfferText("X\r\n");
    SwapNow(editor);
    Require(Text(editor) == "a\r\nX\r\nlast", "Swap replaces precisely the two selected rows");
    Require(peer.Request("utility-read") == "line" && peer.SavedText() == "bb\r\n\r\n",
            "Swap publishes the final selected blank row with its CRLF");
    editor->Send(Message::Undo);
    Require(Text(editor) == "a\r\nbb\r\n\r\nlast" && !editor->Send(Message::CanUndo),
            "one Undo restores the swapped lines");
    for (const char* marker : {"utility-offer-line", "utility-offer-vsline"}) {
        TestEditor::ResetStream(editor, "AoldZ", 2, 2, Scintilla::EndOfLine::CrLf);
        peer.OfferText("X\r\nY", marker);
        SwapNow(editor);
        Require(Text(editor) == "X\r\nY\r\nAoldZ", "caret Swap uses original tagged line insertion at line start");
        TestEditor::RequireSelection(editor, 0, 6, "line Swap selects the inserted rows and their final separator");
        Require(peer.Request("utility-formats") == "empty",
                "tagged line Swap independently clears every native format");
        editor->Send(Message::Undo);
        Require(Text(editor) == "AoldZ" && !editor->Send(Message::CanUndo), "Undo removes both inserted rows");
        TestEditor::RequireSelection(editor, 2, 2, "Undo restores the column before line Swap");
        editor->Send(Message::Redo);
        TestEditor::RequireSelection(editor, 0, 6, "Redo selects the inserted lines above the caret");
        editor->Send(Message::Clear);
        Require(Text(editor) == "AoldZ", "clearing a line Swap leaves the original text intact");
    }
    for (const char* marker : {"utility-offer-rectangle", "utility-offer-both"}) {
        TestEditor::ResetStream(editor, "AA\r\nAA", 1, 1, Scintilla::EndOfLine::CrLf);
        peer.OfferText("X\r\nY\r\n", marker);
        SwapNow(editor);
        Require(Text(editor) == "AXA\r\nAYA",
                "caret Swap retains rectangle insertion and rectangle-over-line precedence");
        TestEditor::RequireSelection(editor, 1, 1,
                                     "rectangle Paste can retain an empty old/new caret span after editing");
        Require(peer.Request("utility-formats") == "empty", "rectangle Swap independently clears its native tags");
        TestEditor::ResetStream(editor, "AoldZ", 1, 4, Scintilla::EndOfLine::CrLf);
        peer.OfferText("b\r\n", marker);
        SwapNow(editor);
        Require(Text(editor) == "Ab\r\nZ", "selected Swap consumes tagged rectangle text as normalized stream bytes");
        Require(peer.Request("utility-read") == "stream" && peer.SavedText() == "old",
                "selected stream Swap replaces incoming shape metadata with original Cut metadata");
    }
    SwapSelectedRectangles(editor, peer);
    SwapRectanglePlainText(editor);
    std::puts("PASS: line/rectangle native offers, precedence, selection direction and clipboard metadata");
}

void SwapMultiple(EditorControl* editor, Peer& peer) {
    using enum Scintilla::Message;
    for (const std::string unit : {"中", "😀", "\r\n"}) {
        const auto before = "a" + unit + "bcd";
        const auto end = static_cast<intptr_t>(unit.size() + 1);
        for (const bool additional : {false, true}) {
            TestEditor::ResetStream(editor, before.c_str(), end + 1, end + 2, Scintilla::EndOfLine::CrLf);
            editor->Send(SetMultipleSelection, 1);
            editor->Send(SetAdditionalSelectionTyping, additional);
            editor->Send(AddSelection, 2, 2);
            editor->Send(CopyText, 1, reinterpret_cast<intptr_t>("Q"));
            SwapNow(editor);
            const auto expected = "a" + unit + (additional ? "Qbd" : "Qbcd");
            Require(Text(editor) == expected, "Swap with secondary text inserts after the whole main character");
            TestEditor::RequireSelection(editor, end + 1, end, "Swap selects only the insertion at the main caret");
            editor->Send(Undo);
            Require(Text(editor) == before && !editor->Send(CanUndo), "one Undo restores the mixed Swap");
            editor->Send(Redo);
            Require(Text(editor) == expected, "Redo restores the complete character and mixed Swap");
        }
    }
    for (const bool additional : {false, true}) {
        TestEditor::ResetStream(editor, "abcd efgh ijkl", 1, 3, Scintilla::EndOfLine::CrLf);
        editor->Send(SetMultipleSelection, 1);
        editor->Send(SetAdditionalSelectionTyping, additional);
        editor->Send(AddSelection, 8, 6);
        editor->Send(SetMainSelection, 1);
        peer.OfferText("QQQ");
        SwapNow(editor);
        Require(Text(editor) == (additional ? "ad eQQQh ijkl" : "abcd eQQQh ijkl"),
                "Swap retains original selected-range filtering and main insertion");
        const auto start = additional ? 4 : 6;
        TestEditor::RequireSelection(editor, start, start + 3, "Swap follows the main range after earlier deletions");
        Require(editor->Send(GetSelections) == 1 && peer.Request("utility-read") == "stream" &&
                    peer.SavedText() == "bc\r\nfg",
                "Cut extracts every original range before selection filtering");
        editor->Send(Undo);
        Require(Text(editor) == "abcd efgh ijkl" && !editor->Send(CanUndo), "one Undo restores both swapped ranges");
        editor->Send(Redo);
        TestEditor::RequireSelection(editor, start, start + 3, "Redo selects the shifted ASCII replacement");
        editor->Send(Clear);
        Require(Text(editor) == (additional ? "ad eh ijkl" : "abcd eh ijkl"),
                "Delete after Swap keeps all neighboring ASCII characters");
    }
    for (const auto mode : {Scintilla::MultiPaste::Once, Scintilla::MultiPaste::Each}) {
        TestEditor::ResetStream(editor, "abcd efgh", 1, 1);
        editor->Send(SetMultipleSelection, 1);
        editor->Send(SetAdditionalSelectionTyping, 1);
        editor->Send(AddSelection, 6, 6);
        editor->Send(SetMainSelection, 1);
        editor->Send(SetMultiPaste, static_cast<uintptr_t>(std::to_underlying(mode)));
        peer.OfferText("Q");
        SwapNow(editor);
        Require(Text(editor) == (mode == Scintilla::MultiPaste::Once ? "abcd eQfgh" : "aQbcd eQfgh"),
                "caret Swap retains original Once/Each multi-paste behavior");
        const auto start = mode == Scintilla::MultiPaste::Once ? 6 : 7;
        TestEditor::RequireSelection(editor, start, start + 1, "multi-caret Swap selects just the main insertion");
        Require(peer.Request("utility-formats") == "empty", "multi-caret Swap clears independent native ownership");
        editor->Send(Undo);
        Require(Text(editor) == "abcd efgh" && !editor->Send(CanUndo), "Undo removes all caret insertions");
        editor->Send(Redo);
        TestEditor::RequireSelection(editor, start, start + 1, "Redo follows the shifted main insertion");
        editor->Send(Clear);
        Require(Text(editor) == (mode == Scintilla::MultiPaste::Once ? "abcd efgh" : "aQbcd efgh"),
                "clearing the main insertion leaves the preceding original character intact");
    }
    editor->Send(SetMultipleSelection, 0);
    editor->Send(SetAdditionalSelectionTyping, 0);
    editor->Send(SetMultiPaste, static_cast<uintptr_t>(std::to_underlying(Scintilla::MultiPaste::Once)));
    TestEditor::ResetStream(editor, "a\r\nb", 1, 1, Scintilla::EndOfLine::CrLf);
    editor->Send(SetVirtualSpaceOptions, 3);
    editor->Send(SetSelectionNAnchorVirtualSpace, 0, 2);
    editor->Send(SetSelectionNCaretVirtualSpace, 0, 2);
    peer.OfferText("Q");
    SwapNow(editor);
    Require(Text(editor) == "a  Q\r\nb", "caret Swap realizes original virtual space through Paste");
    TestEditor::RequireSelection(editor, 1, 4, "virtual caret Swap selects padding and inserted text together");
    editor->Send(Undo);
    Require(editor->Send(GetSelectionNCaretVirtualSpace, 0) == 2, "Undo restores the original virtual caret state");
    TestEditor::ResetStream(editor, "ab\r\ncd", 1, 1, Scintilla::EndOfLine::CrLf);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Each));
    editor->Send(AddSelection, 6, 6);
    editor->Send(SetSelectionNAnchorVirtualSpace, 1, 2);
    editor->Send(SetSelectionNCaretVirtualSpace, 1, 2);
    peer.OfferText("Q");
    SwapNow(editor);
    Require(Text(editor) == "aQb\r\ncd  Q", "Swap realizes the main virtual caret after an earlier paste");
    TestEditor::RequireSelection(editor, 7, 10, "only the main padding and pasted bytes are selected");
    editor->Send(Undo);
    Require(Text(editor) == "ab\r\ncd" && !editor->Send(CanUndo) && editor->Send(GetSelections) == 2 &&
                editor->Send(GetSelectionNCaretVirtualSpace, 1) == 2,
            "Undo restores both carets including virtual space");
    editor->Send(Redo);
    TestEditor::RequireSelection(editor, 7, 10, "Redo selects the shifted virtual paste");
    editor->Send(Clear);
    Require(Text(editor) == "aQb\r\ncd", "clearing the virtual paste leaves preceding text alone");
    editor->Send(SetMultipleSelection, 0);
    editor->Send(SetAdditionalSelectionTyping, 0);
    editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Once));
    TestEditor::ResetStream(editor, "   \r\nZ", 3, 3, Scintilla::EndOfLine::CrLf);
    const auto useTabs = editor->Send(GetUseTabs);
    const auto tabWidth = editor->Send(GetTabWidth);
    editor->Send(SetUseTabs, 1);
    editor->Send(SetTabWidth, 4);
    editor->Send(SetSelectionNAnchorVirtualSpace, 0, 1);
    editor->Send(SetSelectionNCaretVirtualSpace, 0, 1);
    peer.OfferText("Q");
    SwapNow(editor);
    Require(Text(editor) == "\tQ\r\nZ", "Swap expands the virtual caret using the configured tab stop");
    TestEditor::RequireSelection(editor, 1, 2, "a tab covering pre-existing indentation stays outside the selection");
    editor->Send(Clear);
    Require(Text(editor) == "\t\r\nZ", "clearing the swapped text retains indentation and the next row");
    editor->Send(SetUseTabs, useTabs);
    editor->Send(SetTabWidth, tabWidth);
    TestEditor::ResetStream(editor, "a\r\nb", 0, 0, Scintilla::EndOfLine::CrLf);
    editor->Send(SetSelectionMode, static_cast<uintptr_t>(std::to_underlying(Scintilla::SelectionMode::Rectangle)));
    editor->Send(SetRectangularSelectionAnchor, 1);
    editor->Send(SetRectangularSelectionCaret, 4);
    editor->Send(SetRectangularSelectionAnchorVirtualSpace, 1);
    editor->Send(SetRectangularSelectionCaretVirtualSpace, 3);
    peer.OfferText("Q");
    SwapNow(editor);
    Require(Text(editor) == "a\r\nbQ" && peer.Request("utility-read") == "rectangle" && peer.SavedText() == "\r\n",
            "selected virtual rectangle Swap retains original empty-row Cut payload and insertion");
    TestEditor::RequireSelection(editor, 4, 5, "virtual rectangle Swap selects Q instead of half the CRLF");
    std::puts("PASS: multiple selections, Once/Each carets and original virtual space");
}

void SwapSavedState(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using Scintilla::Message;
    const auto directory = TestFiles::TemporaryDirectory("clipboard-swap-中文");
    std::filesystem::create_directory(directory);
    const std::array<TestFiles::EncodedFixture, 4> fixtures = {{
        {"utf8", FileEncoding::Utf8, "AoldZ", "AXZ"},
        {"utf8-bom", FileEncoding::Utf8,
         "\x{ef}\x{bb}\x{bf}"
         "AoldZ",
         "\x{ef}\x{bb}\x{bf}"
         "AXZ"},
        {"gbk", FileEncoding::Gbk,
         "\x{c7}\x{b0}"
         "old"
         "\x{e1}\x{e1}",
         "\x{c7}\x{b0}"
         "X"
         "\x{e1}\x{e1}"},
        {"utf16", FileEncoding::Utf16Le,
         std::string("\x{ff}\x{fe}"
                     "A\0o\0l\0d\0Z\0",
                     12),
         std::string("\x{ff}\x{fe}"
                     "A\0X\0Z\0",
                     8)},
    }};
    for (const auto& fixture : fixtures) {
        using enum Scintilla::Message;
        const auto path = directory / (std::string(fixture.name) + ".txt");
        TestFiles::WriteBytes(path, fixture.before);
        editor->Send(SetSavePoint);
        Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened,
                "open independently encoded Swap fixture with Unicode path");
        const auto bom = frame->DocumentHasBom();
        const auto eol = editor->Send(GetEOLMode);
        const bool gbk = fixture.encoding == FileEncoding::Gbk;
        editor->Send(SetSel, gbk ? 3 : 1, gbk ? 6 : 4);
        editor->Send(EmptyUndoBuffer);
        peer.OfferText("X");
        SwapNow(editor);
        Require(Text(editor) == (gbk ? "前X後" : "AXZ") && frame->DocumentEncoding() == fixture.encoding &&
                    frame->DocumentHasBom() == bom && editor->Send(GetEOLMode) == eol,
                "Swap retains decoded Unicode, file encoding, BOM and EOL metadata");
        Require(peer.Request("utility-read") == "stream" && peer.SavedText() == "old",
                "independent peer receives cut text from every encoded document");
        TestFiles::RequireSavedUndoRedo(frame, path, fixture,
                                        {"Swap saves independent expected encoded bytes",
                                         "one Undo saves the independent original encoded bytes",
                                         "one Redo saves the independent exchanged encoded bytes"});
        Require(peer.Request("utility-read") == "stream" && peer.SavedText() == "old",
                "independent encoded Save/Undo/Redo leaves clipboard ownership unchanged");
        const auto artifact = std::string("clipboard-swap-") + fixture.name + ".txt";
        std::filesystem::copy_file(path, artifact, std::filesystem::copy_options::overwrite_existing);
    }
    peer.PreserveSavedText("clipboard-swap-peer.txt");
    std::filesystem::remove_all(directory);
    std::puts("PASS: independent UTF-8/BOM/UTF-16LE/GBK disk bytes, metadata, save points and history");
}

void SwapDefaultCaretEncoding(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using Scintilla::Message;
#ifdef __WXMSW__
    if (GetACP() != 936) {
        std::puts("SKIP: captured default-ANSI caret Swap requires system ACP 936");
        return;
    }
    const std::string expected = "Aoé中文??\r\nXldZ";
    const std::string saved = "Ao\x{a8}\x{a6}\x{d6}\x{d0}\x{ce}\x{c4}??\r\nXldZ";
    constexpr intptr_t end = 15;
#else
    const std::string expected = "Aoé中文😀\r\nXldZ";
    const std::string saved = "Aoé中文😀\r\nXldZ";
    constexpr intptr_t end = 17;
#endif
    const auto directory = TestFiles::TemporaryDirectory("clipboard-swap-default-caret");
    std::filesystem::create_directory(directory);
    const auto path = directory / "default.txt";
    TestFiles::WriteBytes(path, "AoldZ");
    Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened,
            "configured system-default caret document opens through native detection");
    editor->Send(Message::SetSel, 2, 2);
    peer.OfferText("é中文😀\rX");
    Gesture(editor);
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", "Swap"));
    Require(Text(editor) == expected, "caret Swap applies captured system-default conversion in native Paste");
    TestEditor::RequireSelection(editor, 2, end, "default-ANSI caret Swap selects the converted UTF-8 byte span");
    Require(peer.Request("utility-formats") == "empty", "default-ANSI caret Swap clears all native formats");
    int lossPrompts = 0;
    Require(frame->Save([&lossPrompts] {
                     ++lossPrompts;
                     return EncodingLossChoice::Cancel;
                 }).status == SaveStatus::Saved &&
                lossPrompts == 0 && TestFiles::Bytes(path) == saved,
            "default-ANSI caret Swap saves captured native bytes without a second loss decision");
    editor->Send(Message::Undo);
    Require(Text(editor) == "AoldZ" && !editor->Send(Message::CanUndo) && editor->Send(Message::CanRedo) &&
                frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == "AoldZ",
            "one Undo restores independent original default-ANSI caret bytes");
    editor->Send(Message::Redo);
    Require(Text(editor) == expected && frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == saved &&
                peer.Request("utility-formats") == "empty",
            "Redo restores converted caret bytes and preserves independent clipboard emptiness");
    std::filesystem::remove_all(directory);
    std::puts("PASS: captured system-default caret Swap conversion, span, disk and history");
}

void SwapExplicitGbk(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using Scintilla::Message;
    const auto directory = TestFiles::TemporaryDirectory("clipboard-swap-explicit-gbk");
    std::filesystem::create_directory(directory);
    const auto path = directory / "gbk.txt";
    const std::string original = "\x{c7}\x{b0}old\x{e1}\x{e1}";
    for (const bool caret : {false, true}) {
        TestFiles::WriteBytes(path, original);
        editor->Send(Message::SetSavePoint);
        Require(frame->Open(TestFiles::Filename(path), FileEncoding::Gbk).status == OpenStatus::Opened,
                "explicit GBK document opens into the UTF-8 core");
        editor->Send(Message::SetSel, 3, caret ? 3 : 6);
        peer.OfferText("中文😀\nX");
        Gesture(editor);
        NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", "Swap"));
        // Independent original actual-GBK captures in 141/original-swap-corrected.json.
        const std::string expected = caret ? "前中文😀\r\nXold後" : "前中文😀\r\nX後";
        Require(Text(editor) == expected && frame->DocumentEncoding() == FileEncoding::Gbk,
                "explicit GBK Swap retains original Unicode until the encoded-save boundary");
        TestEditor::RequireSelection(editor, 3, 16, "explicit GBK Swap retains captured UTF-8 byte endpoints");
        if (caret)
            Require(peer.Request("utility-formats") == "empty", "explicit GBK caret Swap clears native formats");
        else
            Require(peer.Request("utility-read") == "stream" && peer.SavedText() == "old",
                    "explicit GBK selected Swap independently publishes the original selection");
        Require(frame->Save([] { return EncodingLossChoice::Cancel; }).status == SaveStatus::Cancelled &&
                    TestFiles::Bytes(path) == original && Text(editor) == expected && editor->Send(Message::GetModify),
                "explicit GBK save cancellation preserves Unicode, modification and original disk bytes");
        const std::string saved = caret ? "\x{c7}\x{b0}\x{d6}\x{d0}\x{ce}\x{c4}??\r\nXold\x{e1}\x{e1}"
                                        : "\x{c7}\x{b0}\x{d6}\x{d0}\x{ce}\x{c4}??\r\nX\x{e1}\x{e1}";
        Require(frame->Save([] { return EncodingLossChoice::Replace; }).status == SaveStatus::Saved &&
                    TestFiles::Bytes(path) == saved && Text(editor) == expected,
                "approved GBK save writes native placeholders while keeping Unicode in the editor");
    }
    std::filesystem::remove_all(directory);
    std::puts("PASS: explicit GBK selected/caret Swap preserves Unicode and existing loss-save decisions");
}

void SwapDefaultReadOnly(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using Scintilla::Message;
#ifdef __WXMSW__
    if (GetACP() != 936) {
        std::puts("SKIP: captured default-ANSI read-only Swap requires system ACP 936");
        return;
    }
#endif
    const std::string ascii = "0123456789012345678901234567890123456789";
    const auto directory = TestFiles::TemporaryDirectory("clipboard-swap-default-readonly");
    std::filesystem::create_directory(directory);
    const auto path = directory / "default.txt";
    const int swap = frame->GetMenuBar()->FindMenuItem("Edit", "Swap");
    const int readOnly = frame->GetMenuBar()->FindMenuItem("File", "Read Only Mode");
    for (const bool dbcs : {false, true}) {
        const std::string original = dbcs ? "Aold中文XYZ" : ascii;
#ifdef __WXMSW__
        const std::string disk = dbcs ? "Aold\x{d6}\x{d0}\x{ce}\x{c4}XYZ" : ascii;
        constexpr intptr_t end = 7;
#else
        const std::string disk = original;
        constexpr intptr_t end = 11;
#endif
        for (const bool reversed : {false, true}) {
            using enum Scintilla::Message;
            TestFiles::WriteBytes(path, disk);
            Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened,
                    "configured system-default protected document opens through native detection");
            NativeSearch::Command(frame, readOnly);
            Require(editor->Send(GetReadOnly), "native Read Only mode protects the actual document");
            editor->Send(SetSel, reversed ? 4 : 1, reversed ? 1 : 4);
            peer.OfferText("中文😀");
            frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
            Require(frame->GetMenuBar()->IsEnabled(swap), "original selected Swap remains enabled in Read Only mode");
            Gesture(editor);
            NativeSearch::Command(frame, swap);
            // Independently observed original ACP936 endpoints in
            // review-fixes/original-ansi-readonly.json; protected writes insert nothing.
            TestEditor::RequireSelection(editor, reversed ? end : 1, reversed ? 1 : end,
                                         "protected default-ANSI Swap uses original converted native byte endpoints");
            Require(Text(editor) == original && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                        !editor->Send(CanRedo) && TestFiles::Bytes(path) == disk &&
                        peer.Request("utility-read") == "stream" && peer.SavedText() == "中文😀",
                    "protected default-ANSI Swap preserves independent document, disk, clipboard and history");
            NativeSearch::Command(frame, readOnly);
        }
    }
    std::filesystem::remove_all(directory);
    std::puts("PASS: captured default-ANSI read-only native byte endpoints and independent unchanged state");
}

void SwapDefaultEncoding(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using Scintilla::Message;
#ifdef __WXMSW__
    if (GetACP() != 936) {
        std::puts("SKIP: captured default-ANSI Swap requires system ACP 936");
        return;
    }
    const std::string replacement = "é中文??\r\nX";
    const std::string saved = "A\x{a8}\x{a6}\x{d6}\x{d0}\x{ce}\x{c4}??\r\nXZ";
#else
    const std::string replacement = "é中文😀\r\nX";
    const std::string saved = "Aé中文😀\r\nXZ";
#endif
    // Independent original ACP936 capture: 141/original-swap.json and
    // capture-conclusions.md, not the migrated encoder's output.
    const auto directory = TestFiles::TemporaryDirectory("clipboard-swap-default");
    std::filesystem::create_directory(directory);
    const auto path = directory / "default.txt";
    const int swap = frame->GetMenuBar()->FindMenuItem("Edit", "Swap");
    for (const bool reversed : {false, true}) {
        TestFiles::WriteBytes(path, "AoldZ");
        editor->Send(Message::SetSavePoint);
        Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened,
                "configured system-default document opens through native detection");
        const auto encoding = frame->DocumentEncoding();
        const auto bom = frame->DocumentHasBom();
        editor->Send(Message::SetSel, reversed ? 4 : 1, reversed ? 1 : 4);
        peer.OfferText("é中文😀\rX");
        if (reversed) {
            UtilityShortcut(frame, 'K', true);
        } else {
            Gesture(editor);
            NativeSearch::Command(frame, swap);
        }
        Require(Text(editor) == "A" + replacement + "Z",
                "selected Swap applies captured system-default conversion before replacement");
        const auto end = 1 + static_cast<intptr_t>(replacement.size());
        TestEditor::RequireSelection(editor, reversed ? end : 1, reversed ? 1 : end,
                                     "default-ANSI Swap retains direction with converted UTF-8 endpoints");
        Require(peer.Request("utility-read") == "stream" && peer.SavedText() == "old",
                "default-ANSI Swap independently publishes the original selected text");
        int lossPrompts = 0;
        Require(frame->Save([&lossPrompts] {
                         ++lossPrompts;
                         return EncodingLossChoice::Cancel;
                     }).status == SaveStatus::Saved &&
                    lossPrompts == 0 && TestFiles::Bytes(path) == saved && frame->DocumentEncoding() == encoding &&
                    frame->DocumentHasBom() == bom,
                "converted default-ANSI Swap saves captured bytes without a second loss decision");
        editor->Send(Message::Undo);
        Require(Text(editor) == "AoldZ" && !editor->Send(Message::CanUndo) && editor->Send(Message::CanRedo),
                "one Undo restores the default-ANSI source edit");
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == "AoldZ",
                "Undo saves independent original default-ANSI bytes");
        editor->Send(Message::Redo);
        Require(Text(editor) == "A" + replacement + "Z" && frame->Save().status == SaveStatus::Saved &&
                    TestFiles::Bytes(path) == saved && peer.Request("utility-read") == "stream" &&
                    peer.SavedText() == "old",
                "Redo restores converted bytes while independent clipboard retains cut text");
    }
    std::filesystem::remove_all(directory);
    std::puts("PASS: captured system-default selected Swap conversion, endpoints, disk and history");
}

void Swap(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using enum Scintilla::Message;
    const int swap = frame->GetMenuBar()->FindMenuItem("Edit", "Swap");
    Require(swap != wxNOT_FOUND, "native Swap menu exists");
    TestEditor::ResetStream(editor, "AoldZ", 1, 4);
    peer.OfferText("X");
    Gesture(editor);
    NativeSearch::Command(frame, swap);
    Require(Text(editor) == "AXZ", "original selected Swap replaces the cut span with the earlier offer");
    TestEditor::RequireSelection(editor, 1, 2, "selected Swap retains forward replacement endpoints");
    Require(peer.Request("utility-read") == "stream" && peer.SavedText() == "old",
            "independent native receiver gets the original cut selection");
    editor->Send(Undo);
    Require(Text(editor) == "AoldZ" && !editor->Send(GetModify) && !editor->Send(CanUndo) && editor->Send(CanRedo),
            "one Undo restores the original saved document");
    editor->Send(Redo);
    Require(Text(editor) == "AXZ" && peer.Request("utility-read") == "stream" && peer.SavedText() == "old",
            "Redo restores the document exchange while the native clipboard retains cut text");
    std::puts("PASS: original selected Swap and independent clipboard history");
    TestEditor::ResetStream(editor, "AoldZ", 4, 1);
    peer.OfferText("中文😀");
    UtilityShortcut(frame, 'K', true);
    Require(Text(editor) == "A中文😀Z", "native Ctrl+K exchanges a reversed Unicode selection");
    TestEditor::RequireSelection(editor, 11, 1, "native Ctrl+K retains reversed UTF-8 byte endpoints");
    Require(peer.Request("utility-read") == "stream" && peer.SavedText() == "old",
            "independent receiver observes the cut selection from native Ctrl+K");
    std::puts("PASS: real native Ctrl+K and reversed Unicode endpoints");
    TestEditor::ResetStream(editor, "AoldZ", 2, 2);
    peer.OfferText("X");
    Gesture(editor);
    editor->SwapClipboard();
    Require(Text(editor) == "AoXldZ", "empty-selection Swap uses the original native paste path");
    TestEditor::RequireSelection(editor, 2, 3, "empty-selection Swap selects the original-to-resulting caret span");
    Require(peer.Request("utility-formats") == "empty", "empty-selection Swap clears every native clipboard format");
    editor->Send(Undo);
    Require(Text(editor) == "AoldZ" && !editor->Send(GetModify) && !editor->Send(CanUndo) && editor->Send(CanRedo) &&
                peer.Request("utility-formats") == "empty",
            "empty-selection Undo restores the saved document while its clipboard remains cleared");
    editor->Send(Redo);
    Require(Text(editor) == "AoXldZ" && peer.Request("utility-formats") == "empty",
            "empty-selection Redo retains independently observed clipboard emptiness");
    std::puts("PASS: empty-selection Paste, selected span and independent Clear Clipboard history");
    SwapColumnCarets(editor, peer);
    SwapCharacterBoundaries(editor, peer);
    SwapBoundaries(editor, peer);
    SwapAvailability(frame, editor, peer);
    SwapShapes(editor, peer);
    SwapMultiple(editor, peer);
    SwapSavedState(frame, editor, peer);
}

#ifdef __WXGTK__
void UnchangedToolbarClipboard(EditorFrame* frame) {
    auto* toolbar = frame->GetToolBar();
    SettleClipboard();
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(toolbar->GetToolEnabled(wxID_PASTE), "toolbar reflects the settled native text offer");
    class Probe final : public wxEvtHandler {
    public:
        explicit Probe(wxToolBar* toolbar) : toolbar_(toolbar) {
            sentinel_.Bind(wxEVT_CLIPBOARD_CHANGED, [this](wxClipboardEvent&) { completed = true; });
            toolbar_->Bind(wxEVT_CLIPBOARD_CHANGED, &Probe::OnFormats, this);
        }
        ~Probe() override { toolbar_->Unbind(wxEVT_CLIPBOARD_CHANGED, &Probe::OnFormats, this); }
        bool tested = false;
        bool accepted = false;
        bool completed = false;

    private:
        void OnFormats(wxClipboardEvent& event) {
            if (!scheduled_) {
                scheduled_ = true;
                // Run after the toolbar consumes its response, before idle can
                // ask again. wxGTK permits only one pending async clipboard sink.
                CallAfter([this] {
                    toolbar_->UpdateWindowUI();
                    accepted = wxTheClipboard->IsSupportedAsync(&sentinel_);
                    tested = true;
                });
            }
            event.Skip();
        }
        wxToolBar* toolbar_;
        wxEvtHandler sentinel_;
        bool scheduled_ = false;
    } probe(toolbar);
    wxTheClipboard->UsePrimarySelection(false);
    // A false return means a toolbar response is already in flight.
    wxTheClipboard->IsSupportedAsync(toolbar);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while ((!probe.tested || (probe.accepted && !probe.completed)) && std::chrono::steady_clock::now() < deadline) {
        NativeSearch::DispatchEvents(frame);
        wxMilliSleep(10);
    }
    Require(probe.tested && probe.accepted && probe.completed,
            "unchanged toolbar UpdateUI leaves the async clipboard sink available to an independent requester");
}
#endif

// Render an owned offer on demand inside the platform clipboard read.
class DeferredText final : public wxTextDataObject {
public:
    explicit DeferredText(std::shared_ptr<std::function<void()>> callback, bool onRelease = false)
        : wxTextDataObject("offer"), callback_(std::move(callback)), onRelease_(onRelease) {}
    ~DeferredText() override {
        if (onRelease_) Dispatch();
    }
    wxString GetText() const override {
        if (!onRelease_) Dispatch();
        return wxTextDataObject::GetText();
    }

private:
    void Dispatch() const {
        if (auto callback = std::exchange(*callback_, {})) callback();
    }
    std::shared_ptr<std::function<void()>> callback_;
    bool onRelease_;
};

#ifdef __WXMSW__
void CheckComposingClipboard(EditorControl* editor, Peer& peer) {
    using enum Scintilla::Message;
    peer.OfferText("offer");
    const auto window = static_cast<HWND>(editor->GetHandle());
    const auto check = [&](int anchor, auto transfer) {
        TestEditor::ResetStream(editor, "draft", anchor, 0);
        SendMessageW(window, WM_IME_STARTCOMPOSITION, 0, 0);
        const bool canPaste = editor->CanPasteText(true);
        transfer();
        SendMessageW(window, WM_IME_ENDCOMPOSITION, 0, 0);
        Require(!canPaste && Text(editor) == "draft" && !editor->Send(CanUndo) &&
                    EditorClipboard::ReadPlainText(*editor) == "offer",
                "clipboard transfers cannot change either side during composition");
        TestEditor::RequireSelection(editor, anchor, 0, "a blocked transfer keeps the IME target");
    };
    check(0, [&] { editor->SwapClipboard(); });
    check(3, [&] { editor->SwapClipboard(); });
    check(3, [&] { editor->Send(Paste); });
    check(3, [&] { editor->Send(Cut); });
    check(3, [&] { editor->Send(LineCut); });
    check(0, [&] { editor->Send(CutAllowLine); });
    editor->SwapClipboard();
    Require(Text(editor) == "offerdraft", "a caret swap works again after composition");
}

void CheckDeferredOleDrop(EditorControl* editor) {
    using enum Scintilla::Message;
    auto* target = editor->GetDropTarget();
    bool retained = true;
    for (const bool protect : {false, true}) {
        TestEditor::ResetStream(editor, "left right");
        auto callback = std::make_shared<std::function<void()>>();
        DeferredText data(callback);
        bool rendered = false;
        *callback = [&] {
            rendered = true;
            if (protect)
                editor->Send(SetReadOnly, 1);
            else
                TestEditor::ResetStream(editor, "next draft");
        };
        // Supply the same IDataObject that wxIDropTarget passes to OnData.
        target->MSWSetDataSource(data.GetInterface());
        const auto action = target->OnData(50, 5, wxDragMove);
        target->MSWSetDataSource(nullptr);
        Require(rendered, "OLE requested delayed text for the drop");
        if (action != wxDragNone || Text(editor) != (protect ? "left right" : "next draft") || editor->Send(CanUndo) ||
            editor->Send(GetModify)) {
            std::println(stderr, "OLE drop on {} target: <{}> action={}", protect ? "protected" : "replaced",
                         Text(editor), static_cast<int>(action));
            retained = false;
        }
        editor->Send(SetReadOnly, 0);
    }
    Require(retained, "a rejected OLE drop cannot request deletion of the source text");

    TestEditor::ResetStream(editor, "draft", 3, 0);
    const auto window = static_cast<HWND>(editor->GetHandle());
    auto compose =
        std::make_shared<std::function<void()>>([window] { SendMessageW(window, WM_IME_STARTCOMPOSITION, 0, 0); });
    DeferredText late(compose);
    target->MSWSetDataSource(late.GetInterface());
    const auto move = target->OnData(50, 5, wxDragMove);
    target->MSWSetDataSource(nullptr);
    SendMessageW(window, WM_IME_ENDCOMPOSITION, 0, 0);
    Require(!*compose && move == wxDragNone && Text(editor) == "draft" && !editor->Send(CanUndo),
            "an IME session started during OLE rendering owns the destination");

    std::string contents = "left right";
    for (int i = 0; i < 100; ++i)
        contents.append("\nlower line");
    TestEditor::ResetStream(editor, contents.c_str());
    editor->Send(SetFirstVisibleLine, 0);
    const auto x = static_cast<int>(editor->Send(PointXFromPosition, 0, 5));
    const auto y = static_cast<int>(editor->Send(PointYFromPosition, 0, 5)) + 5;
    bool scrolled = false;
    auto scroll = std::make_shared<std::function<void()>>([&] {
        editor->Send(SetFirstVisibleLine, 10);
        scrolled = editor->Send(GetFirstVisibleLine) == 10;
    });
    DeferredText data(scroll);
    target->MSWSetDataSource(data.GetInterface());
    const auto action = target->OnData(x, y, wxDragMove);
    target->MSWSetDataSource(nullptr);
    Require(scrolled && action == wxDragMove, "OLE move completes after the viewport scrolls");
    const auto offset = Text(editor).find("offer");
    if (offset != 5) std::println(stderr, "OLE dropped at byte {} instead of 5", offset);
    contents.insert(5, "offer");
    Require(Text(editor) == contents, "scrolling during OLE rendering keeps the drop at the original byte position");
}
#endif

void CheckDeferredReads(EditorControl* editor) {
    using enum Scintilla::Message;
    bool retained = true;
    for (const bool swap : {false, true}) {
        for (const bool caret : {false, true}) {
            TestEditor::ResetStream(editor, "one two", 0, caret ? 0 : 3);
            auto callback = std::make_shared<std::function<void()>>();
            {
                wxClipboardLocker lock;
                Require(!!lock && wxTheClipboard->SetData(new DeferredText(callback)), "publish deferred native text");
            }
            bool rendered = false;
            *callback = [&] {
                rendered = true;
                if (caret)
                    TestEditor::ResetStream(editor, "new doc", 0, 0);
                else
                    editor->Send(SetSel, 4, 7);
            };
            if (swap)
                editor->SwapClipboard();
            else
                editor->Send(Paste);
            *callback = {};
            Require(rendered, "clipboard text was rendered during the command");
            Require(EditorClipboard::ReadPlainText(*editor) == "offer",
                    "abandoned clipboard commands leave the delayed offer available");
            if (Text(editor) != (caret ? "new doc" : "one two") || editor->Send(CanUndo) || editor->Send(GetModify) ||
                editor->Send(GetAnchor) != (caret ? 0 : 4) || editor->Send(GetCurrentPos) != (caret ? 0 : 7)) {
                std::println(stderr, "{} changed a new {}: {}", swap ? "Swap" : "Paste",
                             caret ? "document" : "selection", Text(editor));
                retained = false;
            }
        }
    }
    Require(retained, "clipboard reads cannot replace a new document or selection");
}

void CheckDeferredProtection(EditorControl* editor) {
    using enum Scintilla::Message;
    bool retained = true;
    for (const bool initiallyReadOnly : {false, true}) {
        for (const bool swap : {false, true}) {
            for (const bool caret : {false, true}) {
                const auto end = caret ? 0 : 3;
                TestEditor::ResetStream(editor, "one two", 0, end);
                editor->Send(SetReadOnly, initiallyReadOnly);
                auto callback = std::make_shared<std::function<void()>>();
                {
                    wxClipboardLocker lock;
                    Require(!!lock && wxTheClipboard->SetData(new DeferredText(callback)), "publish delayed offer");
                }
                bool rendered = false;
                *callback = [&] {
                    rendered = true;
                    editor->Send(SetReadOnly, !initiallyReadOnly);
                };
                if (swap)
                    editor->SwapClipboard();
                else
                    editor->Send(Paste);
                *callback = {};
                Require(rendered && editor->Send(GetReadOnly) == !initiallyReadOnly,
                        "the delayed clipboard read changed write access");
                editor->Send(SetReadOnly, 0);
                if (Text(editor) != "one two" || editor->Send(CanUndo) || editor->Send(GetModify) ||
                    editor->Send(GetAnchor) != 0 || editor->Send(GetCurrentPos) != end ||
                    EditorClipboard::ReadPlainText(*editor) != "offer") {
                    std::println(stderr, "Stale {}: readOnly={}, caret={}, result={}", swap ? "Swap" : "Paste",
                                 initiallyReadOnly, caret, Text(editor));
                    retained = false;
                }
            }
        }
    }
    Require(retained, "Paste and Swap abandon delayed offers when write access changes");
}

auto OfferWithReleaseCallback() {
    auto callback = std::make_shared<std::function<void()>>();
    wxClipboardLocker lock;
    Require(!!lock && wxTheClipboard->SetData(new DeferredText(callback, true)),
            "publish an owned offer with an ownership-loss callback");
    return callback;
}

void CheckPartialNativeCut(EditorFrame* frame, EditorControl* editor, [[maybe_unused]] Peer& peer) {
    using enum Scintilla::Message;
    editor->Send(SetReadOnly, 0);
    editor->Send(SetSavePoint);
    const auto path = TestFiles::TemporaryDirectory("partial-cut.txt");
    TestFiles::WriteBytes(path, "seed");
    const EncodingChoice gbk(FileEncoding::Gbk, false, true);
    Require(frame->OpenRestartDocument(TestFiles::Filename(path), gbk, {}, false, 0, 0).status == OpenStatus::Opened,
            "open a native GBK buffer for failed clipboard transfers");
    const std::string before = "a\x81]b";
    const NativeByteRanges raw{{1, 3}};
    EditorCoreObservation::SetNativeText(*editor, before, raw);
    editor->Send(SetSel, 2, 1);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
#ifdef __WXMSW__
    Require(peer.Request("hold") == "held", "hold clipboard during a partial native Cut");
    editor->Send(Cut);
    Require(peer.Request("release") == "released", "release clipboard after failed native Cut");
#else
    {
        wxClipboardLocker lock;
        Require(!!lock, "hold clipboard during a partial native Cut");
        editor->Send(Cut);
    }
#endif
    Require(Text(editor) == before && *editor->RawNativeBytes() == raw && !editor->Send(CanUndo) &&
                editor->Send(GetAnchor) == 2 && editor->Send(GetCurrentPos) == 1,
            "a failed Cut retains the exact original partial selection");
    auto callback = OfferWithReleaseCallback();
    *callback = [&] { editor->Send(SetSel, 3, 4); };
    editor->Send(Cut);
    *callback = {};
    Require(Text(editor) == before && !editor->Send(CanUndo) && editor->Send(GetAnchor) == 3 &&
                editor->Send(GetCurrentPos) == 4,
            "a delayed Cut keeps the new selection made by a clipboard callback");
}

void CheckDeferredRectangle(EditorControl* editor) {
    using enum Scintilla::Message;
    bool retained = true;
    for (const std::string_view command : {"Paste", "Cut", "Swap"}) {
        constexpr auto original = "abcd\r\nabcd\r\nabcd";
        TestEditor::ResetStream(editor, original, 0, 0, Scintilla::EndOfLine::CrLf);
        editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Rectangle));
        editor->Send(SetRectangularSelectionAnchor, 1);
        editor->Send(SetRectangularSelectionCaret, 14);
        Require(editor->Send(GetSelections) == 3 && editor->Send(GetSelectionNEnd, 1) == 8,
                "rectangle starts with three one-character rows");
        const bool cut = command == "Cut";
        auto callback = std::make_shared<std::function<void()>>();
        {
            wxClipboardLocker lock;
            Require(!!lock && wxTheClipboard->SetData(new DeferredText(callback, cut)), "publish rectangle fixture");
        }
        bool changed = false;
        *callback = [&] {
            editor->Send(SetSelectionNEnd, 1, 9);
            changed = editor->Send(GetSelectionNEnd, 1) == 9 && editor->Send(GetRectangularSelectionAnchor) == 1 &&
                      editor->Send(GetRectangularSelectionCaret) == 14;
        };
        if (cut)
            editor->Send(Cut);
        else if (command == "Paste")
            editor->Send(Paste);
        else
            editor->SwapClipboard();
        *callback = {};
        Require(changed, "clipboard callback changed just the middle row of the rectangle");
        if (Text(editor) != original || editor->Send(CanUndo) || editor->Send(GetModify) ||
            editor->Send(GetSelections) != 3 || editor->Send(GetSelectionNEnd, 1) != 9 ||
            (!cut && EditorClipboard::ReadPlainText(*editor) != "offer")) {
            std::println(stderr, "{} edited a changed rectangle: {}", command, Text(editor));
            retained = false;
        }
    }
    Require(retained, "clipboard edits must retain every row of the original rectangle");
}

void CheckClipboardRelease(EditorControl* editor) {
    using enum Scintilla::Message;
    bool retained = true;
    for (const bool swap : {false, true}) {
        TestEditor::ResetStream(editor, "one two", 0, 3);
        auto callback = OfferWithReleaseCallback();
        bool released = false;
        *callback = [&] {
            released = true;
            editor->Send(SetSel, 4, 7);
        };
        if (swap)
            editor->SwapClipboard();
        else
            editor->Send(Cut);
        *callback = {};
        Require(released, "the previous offer was released during clipboard publication");
        Require(EditorClipboard::ReadPlainText(*editor) == "one", "the clipboard received the original selection");
        if (Text(editor) != "one two" || editor->Send(CanUndo) || editor->Send(GetModify) ||
            editor->Send(GetAnchor) != 4 || editor->Send(GetCurrentPos) != 7) {
            std::println(stderr, "{} edited the new selection on clipboard release: {}", swap ? "Swap" : "Cut",
                         Text(editor));
            retained = false;
        }
    }
    Require(retained, "clipboard ownership changes cannot redirect Cut or Swap to another selection");
}

void CheckDeferredMultiSelection(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto additional = editor->Send(GetAdditionalSelectionTyping);
    const auto mode = editor->Send(GetMultiPaste);
    editor->SetLineSelectionMode(LineSelectionMode::VisualStudio);
    bool retained = true;
    for (const std::string_view command : {"Cut Line", "Swap", "Paste", "Paste Each"}) {
        TestEditor::ResetStream(editor, "one\ntwo", 0, 3, Scintilla::EndOfLine::Lf);
        editor->Send(SetMultipleSelection, 1);
        editor->Send(SetAdditionalSelectionTyping, 0);
        editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Once));
        editor->Send(AddSelection, 7, 4);
        editor->Send(SetMainSelection, 0);
        const bool cut = command == "Cut Line";
        auto callback = std::make_shared<std::function<void()>>();
        {
            wxClipboardLocker lock;
            Require(!!lock && wxTheClipboard->SetData(new DeferredText(callback, cut)), "offer multi-range text");
        }
        bool changed = false;
        *callback = [&] {
            changed = true;
            if (command == "Paste Each")
                editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Each));
            else
                editor->Send(SetAdditionalSelectionTyping, 1);
        };
        if (cut)
            editor->CutLine();
        else if (command == "Swap")
            editor->SwapClipboard();
        else
            editor->Send(Paste);
        *callback = {};
        Require(changed, "clipboard callback enabled editing additional ranges");
        const auto offer = EditorClipboard::ReadPlainText(*editor);
        if (Text(editor) != "one\ntwo" || editor->Send(CanUndo) || editor->Send(GetModify) ||
            editor->Send(GetSelections) != 2 || offer != (cut ? "one\n" : "offer")) {
            std::println(stderr, "{} changed multi-selection targets: text=<{}> offer=<{}>", command, Text(editor),
                         offer.value_or(""));
            retained = false;
        }
    }
    editor->Send(SetMultiPaste, mode);
    editor->Send(SetAdditionalSelectionTyping, additional);
    editor->Send(SetMultipleSelection, multiple);
    Require(retained, "clipboard callbacks cannot extend an edit to previously excluded selections");
}

void CheckLineCutRelease(EditorControl* editor) {
    using enum Scintilla::Message;
    editor->SetLineSelectionMode(LineSelectionMode::VisualStudio);
    bool retained = true;
    for (const bool explicitLine : {false, true}) {
        for (const bool edit : {false, true}) {
            TestEditor::ResetStream(editor, "one\ntwo", 1, explicitLine ? 2 : 1);
            auto callback = OfferWithReleaseCallback();
            bool released = false;
            *callback = [&] {
                released = true;
                editor->Send(SetSel, 4, 7);
                if (edit) editor->Send(ReplaceSel, 0, reinterpret_cast<intptr_t>("other"));
            };
            if (explicitLine)
                editor->CutLine();
            else
                editor->Cut();
            *callback = {};
            Require(released, "line cut released the previous offer");
            if (edit) {
                Require(Text(editor) == "one\nother" && editor->Send(CanUndo), "only the nested edit was applied");
                editor->Send(Undo);
            }
            if (Text(editor) != "one\ntwo" || editor->Send(CanUndo) || editor->Send(GetModify) ||
                editor->Send(GetAnchor) != 4 || editor->Send(GetCurrentPos) != 7) {
                std::println(stderr, "{} changed the nested selection {}: {} -> {}", explicitLine ? "Cut Line" : "Cut",
                             edit ? "on Undo" : "on release", editor->Send(GetAnchor), editor->Send(GetCurrentPos));
                retained = false;
            }
        }
    }
    Require(retained, "line cuts leave the new selection and nested undo history intact");
}

void CheckAllowLine(EditorControl* editor, Peer& peer) {
    using enum Scintilla::Message;
    TestEditor::ResetStream(editor, "one\ntwo", 1, 1, Scintilla::EndOfLine::Lf);
#ifdef __WXMSW__
    Require(peer.Request("hold") == "held", "peer holds clipboard before CutAllowLine");
    editor->Send(CutAllowLine);
    Require(peer.Request("release") == "released", "peer releases clipboard after CutAllowLine");
    Require(Text(editor) == "one\ntwo" && !editor->Send(CanUndo),
            "failed CutAllowLine publication must not delete the line");
#endif
    auto callback = OfferWithReleaseCallback();
    bool released = false;
    *callback = [&] {
        released = true;
        editor->Send(SetSel, 5, 5);
    };
    editor->Send(CutAllowLine);
    *callback = {};
    Require(released && EditorClipboard::ReadPlainText(*editor) == "one\n",
            "CutAllowLine offers the original line including the document EOL");
    Require(Text(editor) == "one\ntwo" && editor->Send(GetCurrentPos) == 5 && !editor->Send(GetModify) &&
                !editor->Send(CanUndo),
            "CutAllowLine does not delete the new caret line after a clipboard callback");
    Gesture(editor);
    editor->Send(CopyAllowLine);
    SettleClipboard();
    Require(peer.Request("shape-read") == "line" && peer.SavedText() == "two\n",
            "CopyAllowLine appends a line ending to an unterminated last line");
    Gesture(editor);
    editor->Send(CutAllowLine);
    SettleClipboard();
    Require(Text(editor) == "one\n" && peer.Request("shape-read") == "line" && peer.SavedText() == "two\n",
            "CutAllowLine deletes the line after successful publication");
    editor->Send(Undo);
    Require(Text(editor) == "one\ntwo" && !editor->Send(CanUndo), "one Undo restores the last line");
    TestEditor::ResetStream(editor, "a\rB\n\nq", 2, 2, Scintilla::EndOfLine::Lf);
    Gesture(editor);
    editor->Send(CutAllowLine);
    SettleClipboard();
    Require(Text(editor) == "a\r\n\nq" && peer.Request("shape-read") == "line" && peer.SavedText() == "B\n",
            "CutAllowLine copies the full line without consuming the following empty row");
    TestEditor::RequireSelection(editor, 3, 3, "CutAllowLine leaves the caret outside CRLF");
    editor->Send(Undo);
    Require(Text(editor) == "a\rB\n\nq" && !editor->Send(CanUndo), "Undo restores the cut row");
    editor->Send(Redo);
    Require(Text(editor) == "a\r\n\nq", "Redo preserves the following empty row");
    TestEditor::RequireSelection(editor, 3, 3, "Redo leaves the caret outside CRLF");
}

void CheckProtectedClipboardRanges(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto lexer = editor->Send(GetLexer);
    editor->Send(SetLexer, SCLEX_CONTAINER);
    constexpr int protectedStyle = 60;
    bool applied = true;
    editor->Send(StyleSetChangeable, protectedStyle, 0);
    editor->Send(TextHeight);
    const auto protect = [&](int start, int length) {
        editor->Send(StartStyling, start);
        editor->Send(SetStyling, length, protectedStyle);
        applied &= editor->Send(GetStyleIndexAt, start) == protectedStyle;
    };
    bool retained = true;
    for (const bool onRelease : {false, true}) {
        TestEditor::ResetStream(editor, "one\r\ntwo", 1, 1, Scintilla::EndOfLine::CrLf);
        auto callback = OfferWithReleaseCallback();
        bool released = false;
        *callback = [&] {
            released = true;
            if (onRelease) protect(4, 1);
        };
        if (!onRelease) protect(3, 1);
        editor->Send(CutAllowLine);
        *callback = {};
        if (released != onRelease || Text(editor) != "one\r\ntwo" || editor->Send(GetModify) || editor->Send(CanUndo) ||
            editor->Send(GetCurrentPos) != 1) {
            std::println(stderr, "CutAllowLine ignored protected CRLF: onRelease={}, text={}", onRelease, Text(editor));
            retained = false;
        }
    }
    const auto mode = editor->Send(GetMultiPaste);
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto additional = editor->Send(GetAdditionalSelectionTyping);
    const auto checkLine = [&](bool paste, bool secondary) {
        TestEditor::ResetStream(editor, "one\r\ntwo", 1, 1, Scintilla::EndOfLine::CrLf);
        if (secondary) {
            editor->Send(SetMultipleSelection, 1);
            editor->Send(SetAdditionalSelectionTyping, 0);
            editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Once));
            editor->Send(AddSelection, 6, 6);
            editor->Send(SetMainSelection, 0);
        }
        editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Lines));
        const auto count = secondary ? 2 : 1;
        Require(editor->Send(GetSelections) == count, "expected line selection count before filtering");
        OfferWithReleaseCallback();
        protect(4, 1);
        const bool canPaste = editor->CanPasteText(true) || editor->Send(CanPaste);
        editor->Send(paste ? Paste : Cut);
        if (canPaste || Text(editor) != "one\r\ntwo" || editor->Send(GetModify) || editor->Send(CanUndo) ||
            editor->Send(GetSelections) != count || EditorClipboard::ReadPlainText(*editor) != "offer") {
            std::println(stderr, "Line selection {} ignored protected LF with {} ranges: {}", paste ? "Paste" : "Cut",
                         count, Text(editor));
            retained = false;
        }
    };
    for (const bool secondary : {false, true}) {
        checkLine(false, secondary);
        checkLine(true, secondary);
    }
    editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Each));
    Require(editor->CanPasteText(true) && editor->Send(CanPaste), "paste into both ranges leaves the LF outside them");
    editor->Send(Paste);
    Require(Text(editor) == "offer\r\ntofferwo", "paste into each range retains the protected CRLF");
    editor->Send(SetAdditionalSelectionTyping, additional);
    editor->Send(SetMultipleSelection, multiple);
    TestEditor::ResetStream(editor, "one two", 0, 3);
    editor->Send(SetMultiPaste, std::to_underlying(Scintilla::MultiPaste::Once));
    auto callback = std::make_shared<std::function<void()>>();
    {
        wxClipboardLocker lock;
        Require(!!lock && wxTheClipboard->SetData(new DeferredText(callback)), "publish delayed paste");
    }
    bool rendered = false;
    *callback = [&] {
        rendered = true;
        protect(1, 1);
    };
    editor->Send(Paste);
    *callback = {};
    Require(rendered, "Paste read the delayed offer");
    if (Text(editor) != "one two" || editor->Send(GetModify) || editor->Send(CanUndo) || editor->Send(GetAnchor) != 0 ||
        editor->Send(GetCurrentPos) != 3) {
        std::println(stderr, "Paste ignored newly protected selection: {}", Text(editor));
        retained = false;
    }
    editor->Send(SetMultiPaste, mode);
    editor->Send(StyleSetChangeable, protectedStyle, 1);
    editor->Send(TextHeight);
    editor->Send(SetLexer, lexer);
    Require(applied, "protected style applied");
    Require(retained, "clipboard edits respect protected ranges before and after native callbacks");
}

void CheckPendingPasteBoard(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using enum Scintilla::Message;
    SettleClipboard();
    peer.OfferText("external");
    PasteBoard board(*frame);
    if (!board.Error().empty()) return; // Continuous capture is unavailable on Wayland.
    // Model the external notification immediately followed by our own copy,
    // before the 200 ms settle period expires.
    TestEditor::ResetStream(editor, "one two", 0, 3);
    Require(!EditorClipboard::IsOwnedBy(*frame), "external offer precedes the editor copy");
    board.Changed();
    editor->Send(Copy);
    Require(EditorClipboard::IsOwnedBy(*frame), "editor supersedes the external clipboard offer");
    board.Changed();
    // Cover the settle period and at least one subsequent timer tick.
    SettleClipboard();
    SettleClipboard();
    Require(Text(editor) == "one two" && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "a pending external offer must not make Paste Board import its own copy");
#ifdef __WXMSW__
    const auto mode = editor->Send(GetEOLMode);
    TestEditor::ResetStream(editor, "one two", 3, 0, Scintilla::EndOfLine::Lf);
    const auto window = static_cast<HWND>(editor->GetHandle());
    SendMessageW(window, WM_IME_STARTCOMPOSITION, 0, 0);
    peer.OfferText("earlier");
    board.Changed();
    SettleClipboard();
    SettleClipboard();
    peer.OfferText("external");
    board.Changed();
    SettleClipboard();
    SettleClipboard();
    const bool untouched = Text(editor) == "one two" && editor->Send(GetAnchor) == 3 &&
                           editor->Send(GetCurrentPos) == 0 && !editor->Send(CanUndo);
    SendMessageW(window, WM_IME_ENDCOMPOSITION, 0, 0);
    Require(untouched, "Paste Board must not move the IME target or append inside a composition");
    SettleClipboard();
    SettleClipboard();
    Require(Text(editor) == "one two\nexternal\n", "Paste Board resumes with one pending append after IME input");
    editor->Send(Undo);
    Require(Text(editor) == "one two" && !editor->Send(CanUndo), "the deferred append has its own undo step");
    editor->Send(SetEOLMode, mode);
#endif
}

#ifdef __WXGTK__
void CheckUnreadableSwap(EditorControl* editor) {
    using enum Scintilla::Message;
    TestEditor::ResetStream(editor, "seed", 2, 2);
    Gesture(editor);
    auto* clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    char format[] = "UTF8_STRING";
    const GtkTargetEntry target{format, 0, 0};
    // Advertise text but fail to render it. A forced Swap with only
    // non-text formats has different, intentional clearing behavior.
    Require(gtk_clipboard_set_with_data(
                clipboard, &target, 1, [](GtkClipboard*, GtkSelectionData*, guint, gpointer) {}, nullptr, nullptr),
            "publish unreadable text");
    Require(EditorClipboard::HasText() && !EditorClipboard::ReadPlainText(*editor), "text rendering failed");
    editor->SwapClipboard();
    Require(EditorClipboard::HasText() && Text(editor) == "seed" && !editor->Send(CanUndo),
            "failed caret Swap keeps the unreadable offer available for retry");
    gtk_clipboard_clear(clipboard);
}
#endif

void CheckClipboardReadFailures(EditorControl* editor) {
    using enum Scintilla::Message;
    const std::string offer(2047, 'x');
    Gesture(editor);
    TestEditor::ResetStream(editor, offer.c_str(), 0, offer.size());
    editor->Send(Copy);
    Require(EditorClipboard::ReadPlainText(*editor) == offer, "read the complete offer before injecting failures");
    const auto allocation = CompletionAllocationFault::ByteVectorAllocationSize(offer.capacity() + 1);
    bool retained = true;
    for (const std::string_view operation : {"startup", "board", "swap", "caret", "copy add"}) {
        const auto anchor = operation == "caret" ? 0 : 3;
        TestEditor::ResetStream(editor, "one two", anchor, 0);
        editor->Send(SetStatus, std::to_underlying(Scintilla::Status::Ok));
        bool handled = true;
        bool injected = false;
        {
            const CompletionAllocationFault::ScopedFailure failure(allocation);
            try {
                if (operation == "startup")
                    handled = editor->ImportStartupClipboard() == StartupClipboardResult::Failed;
                else if (operation == "board")
                    handled = editor->CapturePasteBoardClipboard() == StartupClipboardResult::Failed;
                else if (operation == "copy add")
                    editor->CopyAdd();
                else
                    editor->SwapClipboard();
            } catch (const std::bad_alloc&) {
                handled = false;
            }
            injected = failure.Injected();
        }
        if (!handled || !injected || Text(editor) != "one two" || editor->Send(GetAnchor) != anchor ||
            editor->Send(GetCurrentPos) != 0 || editor->Send(CanUndo) || editor->Send(GetModify) ||
            EditorClipboard::ReadPlainText(*editor) != offer) {
            std::println(stderr, "Clipboard {}: injected={} handled={}", operation, injected, handled);
            retained = false;
        }
    }
    Require(retained, "failed reads retain the clipboard offer, editor selection and history for retry");
    editor->Send(SetStatus, std::to_underlying(Scintilla::Status::Ok));
}

void CheckDeferredImports(EditorControl* editor) {
    using enum Scintilla::Message;
    bool retained = true;
    for (const bool board : {false, true}) {
        for (const bool protect : {false, true}) {
            TestEditor::ResetStream(editor, "one two", 0, 3);
            auto callback = std::make_shared<std::function<void()>>();
            {
                wxClipboardLocker lock;
                Require(!!lock && wxTheClipboard->SetData(new DeferredText(callback)), "publish deferred import text");
            }
            bool rendered = false;
            *callback = [&] {
                rendered = true;
                if (protect)
                    editor->Send(SetReadOnly, 1);
                else
                    TestEditor::ResetStream(editor, "new doc", 0, 3);
            };
            const auto result = board ? editor->CapturePasteBoardClipboard() : editor->ImportStartupClipboard();
            *callback = {};
            Require(rendered, "native text is rendered during clipboard import");
            if (result != StartupClipboardResult::Skipped || Text(editor) != (protect ? "one two" : "new doc") ||
                editor->Send(CanUndo) || editor->Send(GetModify) || editor->Send(GetAnchor) != 0 ||
                editor->Send(GetCurrentPos) != 3) {
                std::println(stderr, "{} targeted a {} document: {}", board ? "Paste Board" : "Startup import",
                             protect ? "protected" : "replacement", Text(editor));
                retained = false;
            }
            editor->Send(SetReadOnly, 0);
        }
    }
    Require(retained, "clipboard imports skip replaced or newly protected documents without moving the caret");
#ifdef __WXMSW__
    TestEditor::ResetStream(editor, "one two", 0, 3);
    auto callback = std::make_shared<std::function<void()>>();
    {
        wxClipboardLocker lock;
        Require(!!lock && wxTheClipboard->SetData(new DeferredText(callback)), "publish delayed text before IME");
    }
    const auto window = static_cast<HWND>(editor->GetHandle());
    *callback = [window] { SendMessageW(window, WM_IME_STARTCOMPOSITION, 0, 0); };
    const auto result = editor->CapturePasteBoardClipboard();
    *callback = {};
    SendMessageW(window, WM_IME_ENDCOMPOSITION, 0, 0);
    Require(result == StartupClipboardResult::Deferred && Text(editor) == "one two" && !editor->Send(CanUndo),
            "Paste Board rechecks composition started during delayed rendering");
#endif
}

void ClipboardRoundtrip(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using enum Scintilla::Message;
    {
        wxClipboardLocker lock;
        Require(!(!lock), "open system clipboard for owned fixture");
        Require(wxTheClipboard->SetData(new wxTextDataObject("owned seed")), "seed clipboard");
    }
    SettleClipboard();
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>("A中文\r\nline B"));
    editor->Send(SetSel, 1, 15);
    Gesture(editor);
    editor->Send(Copy);
    SettleClipboard();
    wxTextDataObject copied;
    {
        wxClipboardLocker lock;
        Require(!(!lock) && wxTheClipboard->GetData(copied), "read copied text");
    }
    auto copiedText = copied.GetText();
    copiedText.Replace("\r\n", "\n");
    if (copiedText != wxString::FromUTF8("中文\nline B"))
        std::println(stderr, "Copy diagnostic: seed remains={:d}, returned characters={:d}, selection={:d}..{:d}",
                     copiedText == "owned seed", copiedText.length(),
                     static_cast<long>(editor->Send(GetSelectionStart)),
                     static_cast<long>(editor->Send(GetSelectionEnd)));
    Require(copiedText == wxString::FromUTF8("中文\nline B"), "Copy publishes selected Unicode multiline text");
    std::puts("PASS: Copy selected Unicode multiline text to system clipboard");
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    {
        wxClipboardLocker lock;
        Require(!(!lock) &&
                    wxTheClipboard->SetData(new wxTextDataObject(wxString::FromUTF8("paste中文\nsecond line\n第三行"))),
                "publish paste fixture");
    }
    SettleClipboard();
    editor->Send(Paste);
    Require(Text(editor) == "Apaste中文\r\nsecond line\r\n第三行",
            "Paste replaces selection with owned UTF-8 and core EOL conversion");
    Require(editor->Send(GetModify), "Paste marks document modified");
    editor->Send(Undo);
    Require(Text(editor) == "A中文\r\nline B" && !editor->Send(GetModify) && !editor->Send(CanUndo),
            "one Undo restores the replaced selection at save point");
    editor->Send(Redo);
    Require(Text(editor) == "Apaste中文\r\nsecond line\r\n第三行" && editor->Send(GetModify),
            "Redo restores paste and modified state");
    std::puts("PASS: Paste selection replacement, one-step Undo/Redo and save point");
    editor->Send(SetSel, 1, editor->Send(GetLength));
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
#ifdef __WXMSW__
    Require(peer.Request("hold") == "held", "external peer holds system clipboard");
    editor->Send(Cut);
    Require(Text(editor) == "Apaste中文\r\nsecond line\r\n第三行" && !editor->Send(GetModify) && !editor->Send(CanUndo),
            "failed system copy must not delete Cut selection or change history");
    Require(peer.Request("release") == "released", "external peer releases clipboard");
#endif
    Gesture(editor);
    editor->Send(Cut);
    Require(Text(editor) == "A" && editor->Send(GetModify), "Cut deletes selection after copy succeeds");
    SettleClipboard();
    Require(peer.Request("paste") == wxString::FromUTF8("paste中文\nsecond line\n第三行"),
            "independent stock text app receives Cut text");
    editor->Send(Undo);
    Require(Text(editor) == "Apaste中文\r\nsecond line\r\n第三行" && !editor->Send(GetModify) && !editor->Send(CanUndo),
            "one Undo restores Cut at save point");
    editor->Send(Redo);
    Require(Text(editor) == "A" && editor->Send(GetModify), "Redo restores Cut and modified state");
    std::puts("PASS: Cut success/failure, external receiver, one-step Undo/Redo and save point");
    Require(peer.Request("nontext") == "ready", "independent app publishes non-text fixture");
    SettleClipboard();
    editor->Send(SetSel, 0, 0);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame->GetMenuBar()->IsEnabled(wxID_COPY), "nonempty document enables Copy");
    Require(frame->GetMenuBar()->IsEnabled(wxID_CUT), "nonempty writable document enables Cut");
    NonTextOffer(editor);
    Require(!frame->GetMenuBar()->IsEnabled(wxID_PASTE), "non-text clipboard disables Paste menu");
    Require(peer.Request("copy") == "ready", "independent stock text app copies Unicode multiline fixture");
    TextOffer(editor);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame->GetMenuBar()->IsEnabled(wxID_PASTE), "text from external app enables Paste");
#ifdef __WXGTK__
    UnchangedToolbarClipboard(frame);
#endif
    editor->Send(SetSel, 0, 1);
    editor->Send(SetReadOnly, 1);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame->GetMenuBar()->IsEnabled(wxID_COPY), "original read-only nonempty document permits Copy");
    Require(frame->GetMenuBar()->IsEnabled(wxID_CUT), "original read-only nonempty document keeps Cut available");
    Require(!frame->GetMenuBar()->IsEnabled(wxID_PASTE), "original read-only document disables the Paste menu");
    editor->Send(Cut);
    editor->Send(Paste);
    Require(Text(editor) == "A", "read-only commands preserve document");
    TestEditor::RequireSelection(editor, 0, 0, "original direct protected Paste collapses the selection");
    editor->Send(SetReadOnly, 0);
    editor->Send(SetSel, 0, 1);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    Menu(frame, wxID_PASTE);
    Require(Text(editor) == "peer English 中文 😀\r\n第二行\r\nlast", "Paste menu receives external stock-widget text");
    editor->Send(SelectAll);
    Key(editor, 'C');
    SettleClipboard();
    Require(peer.Request("paste") == wxString::FromUTF8("peer English 中文 😀\n第二行\nlast"),
            "Ctrl+C publishes complete external roundtrip");
    Menu(frame, wxID_CUT);
    Require(Text(editor).empty(), "Cut menu deletes selection");
    SettleClipboard();
    Key(editor, 'V');
    Require(Text(editor) == "peer English 中文 😀\r\n第二行\r\nlast", "Ctrl+V pastes copied selection");
    editor->Send(SelectAll);
    Key(editor, 'X');
    Require(Text(editor).empty(), "Ctrl+X cuts selection");
    SettleClipboard();
    Menu(frame, wxID_PASTE);
    Menu(frame, wxID_UNDO);
    Require(Text(editor).empty(), "one Undo reverses only the latest Paste");
    Menu(frame, wxID_UNDO);
    Require(Text(editor) == "peer English 中文 😀\r\n第二行\r\nlast",
            "next Undo independently reverses the preceding Cut");
    Menu(frame, wxID_COPY);
    SettleClipboard();
    Require(peer.Request("paste") == wxString::FromUTF8("peer English 中文 😀\n第二行\nlast"),
            "Copy menu sends external text");
    std::puts("PASS: menus, Ctrl+C/X/V events, availability, independent process Unicode multiline "
              "roundtrips");
}
void OfferArrival(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    using Scintilla::Message;
    Require(peer.Request("nontext") == "ready", "external app publishes non-text fixture");
    NonTextOffer(editor);
    Require(peer.Request("copy") == "ready", "external stock app publishes text fixture");
    TextOffer(editor);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(editor->Send(Message::CanPaste) && frame->GetMenuBar()->IsEnabled(wxID_PASTE),
            "new native text offer enables Paste");
    std::puts("PASS: focused native offer arrival and Paste availability");
}
void RtfFont(EditorControl* editor, const char* face,
             unsigned style = static_cast<unsigned>(Scintilla::StylesCommon::Default)) {
    using enum Scintilla::Message;
    editor->Send(StyleSetFont, style, reinterpret_cast<intptr_t>(face));
    constexpr intptr_t pointSize = 11;
    editor->Send(StyleSetSizeFractional, style, pointSize * Scintilla::FontSizeMultiplier);
}

void RtfStyleOverrides(EditorControl* editor) {
    using enum Scintilla::Message;
    constexpr unsigned keyword = SCE_C_WORD;
    constexpr unsigned comment = SCE_C_COMMENTLINE;
    editor->Send(StyleSetFont, keyword, reinterpret_cast<intptr_t>("Consolas"));
    editor->Send(StyleSetSizeFractional, keyword, 1350);
    editor->Send(StyleSetWeight, keyword, static_cast<intptr_t>(Scintilla::FontWeight::SemiBold));
    editor->Send(StyleSetItalic, keyword, 1);
    editor->Send(StyleSetUnderline, keyword, 1);
    editor->Send(StyleSetStrike, keyword, 1);
    editor->Send(StyleSetCharacterSet, keyword, static_cast<intptr_t>(Scintilla::CharacterSet::Russian));
    editor->Send(StyleSetBack, keyword, 0xD0D0FF);
    editor->Send(StyleSetBack, comment, 0xF0FFF0);
    editor->Send(StyleSetEOLFilled, comment, 1);
}

std::vector<intptr_t> RtfSelectionState(EditorControl* editor) {
    using enum Scintilla::Message;
    std::vector<intptr_t> state;
    for (const auto message : {GetAnchor, GetCurrentPos, GetModify, CanUndo, CanRedo, GetSelections, GetMainSelection,
                               GetSelectionMode, GetReadOnly, GetSelectionStart, GetSelectionEnd})
        state.push_back(editor->Send(message));
    for (intptr_t index = 0; index < editor->Send(GetSelections); ++index) {
        for (const auto message :
             {GetSelectionNAnchor, GetSelectionNCaret, GetSelectionNAnchorVirtualSpace, GetSelectionNCaretVirtualSpace})
            state.push_back(editor->Send(message, index));
    }
    return state;
}

void RequireNativeRtf(Peer& peer, std::string_view fixture, unsigned codePage) {
    const auto original = std::filesystem::path(WXNOTEPAD_RTF_REFERENCE_DIR) / (std::string(fixture) + ".rtf");
    auto expected = TestFiles::Bytes(original);
    constexpr std::string_view capturedCodePage = "936";
    const auto codePageTag = expected.find(R"(\ansicpg936)");
    Require(codePageTag != std::string::npos, "reference capture contains the original ACP936 header");
    expected.replace(codePageTag + std::string_view(R"(\ansicpg)").size(), capturedCodePage.size(),
                     std::to_string(codePage));
    Require(peer.Request("rtf-read") == "rtf", "independent peer receives only the native rich-text offer");
    const auto actual = peer.SavedText();
    if (actual != expected) {
        peer.PreserveSavedText("rtf-peer-mismatch.rtf");
        throw std::runtime_error("native RTF differs from the reference bytes: " + std::string(fixture));
    }
    std::println("PASS: peer read {} matching {:d} reference RTF bytes", std::string(fixture).c_str(), actual.size());
}

void RichTextCopy(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    if (frame->DocumentEncoding() != FileEncoding::Utf8)
        Require(frame->SelectEncoding(EncodingChoice(FileEncoding::Utf8, false)),
                "empty editor uses the original capture's initial UTF-8 document identity");
    auto* bar = frame->GetMenuBar();
    auto* edit = bar->GetMenu(bar->FindMenu("Edit"));
    const auto submenu = edit->FindItem("Copy to Clipboard");
    Require(submenu != wxNOT_FOUND, "Edit contains Copy to Clipboard");
    auto* clipboard = edit->FindItem(submenu)->GetSubMenu();
    const int item = clipboard->FindItem("Copy as RTF");
    Require(item != wxNOT_FOUND, "Edit > Copy to Clipboard contains Copy as RTF");
    const auto* add = clipboard->FindItem(clipboard->FindItem("Copy Add"));
    const auto* rich = clipboard->FindItem(item);
    constexpr size_t originalPosition = 6;
    Require(add && rich && clipboard->FindItemByPosition(originalPosition - 1) == add &&
                clipboard->FindItemByPosition(originalPosition) == rich,
            "Copy as RTF follows Copy Add in Copy to Clipboard");

    using enum Scintilla::Message;
    TestEditor::ResetStream(editor, "one two", 0, 3, Scintilla::EndOfLine::Lf);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(rich->IsEnabled(), "Copy as RTF is enabled for a selection");
    editor->Send(GotoPos, 3);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(!rich->IsEnabled(), "Copy as RTF is disabled with no selection");

    RtfFont(editor, "Microsoft YaHei UI");
    editor->Send(StyleClearAll);
    editor->Send(SetTabWidth, 4);
    editor->Send(SetUseTabs, 1);
    const auto codePage = [] {
#ifdef __WXMSW__
        auto native = ::GetACP();
        if (native == CP_UTF8) {
            constexpr LCTYPE legacyAnsi = 0x00000666;
            ::GetLocaleInfoEx(LOCALE_NAME_SYSTEM_DEFAULT, legacyAnsi | LOCALE_RETURN_NUMBER,
                              reinterpret_cast<LPWSTR>(&native), sizeof(native) / sizeof(WCHAR));
        }
        return native;
#else
        return 1252U;
#endif
    }();
    const auto copy = [&](std::string_view fixture, bool enabled) {
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(rich->IsEnabled() == enabled, "rich-text copy requires a nonempty export range");
        const auto bytes = Text(editor);
        const auto state = RtfSelectionState(editor);
        Gesture(editor);
        Menu(frame, item);
        RequireNativeRtf(peer, fixture, codePage);
        Require(Text(editor) == bytes && RtfSelectionState(editor) == state,
                "RTF copy preserves bytes, all selections, dirty state and Undo/Redo");
    };

    constexpr auto text = "\t{ alpha \\ 中文 😀 }\r\nBeta\nthird\rlast";
    TestEditor::ResetStream(editor, text, 22, 1, Scintilla::EndOfLine::CrLf);
    copy("selected", true);
    editor->Send(GotoPos, 2);
    copy("all", false);

    constexpr auto rows = "ab12\ncd34\nef56";
    TestEditor::ResetStream(editor, rows, 1, 12, Scintilla::EndOfLine::Lf);
    editor->Send(SetSelectionMode, static_cast<uintptr_t>(Scintilla::SelectionMode::Rectangle));
    editor->Send(SetRectangularSelectionAnchor, 1);
    editor->Send(SetRectangularSelectionCaret, 12);
    copy("rectangle", true);
    for (const bool emptyMain : {false, true}) {
        TestEditor::ResetStream(editor, rows, 1, 2, Scintilla::EndOfLine::Lf);
        editor->Send(SetMultipleSelection, 1);
        editor->Send(AddSelection, emptyMain ? 10 : 12, 10);
        // An empty main range leaves the preceding selection's RTF untouched.
        copy("multiple", !emptyMain);
    }
    // The original empty-main capture contains the whole file. Only a
    // direct command with no selection at all may produce those bytes.
    TestEditor::ResetStream(editor, rows, 0, 0, Scintilla::EndOfLine::Lf);
    copy("multiple-empty-main", false);
    TestEditor::ResetStream(editor, "", 0, 0, Scintilla::EndOfLine::Lf);
    copy("multiple-empty-main", false);
    TestEditor::ResetStream(editor, "x\tY\tZ", 0, 5, Scintilla::EndOfLine::Lf);
    editor->Send(SetUseTabs, 0);
    copy("expanded-tabs", true);

    for (const char* extra : {"Q", "R"}) {
        editor->Send(BeginUndoAction);
        editor->Send(AddText, 1, reinterpret_cast<intptr_t>(extra));
        editor->Send(EndUndoAction);
    }
    editor->Send(Undo);
    Require(editor->Send(GetModify) && editor->Send(CanUndo) && editor->Send(CanRedo),
            "RTF state fixture has a dirty document and both Undo and Redo history");
    editor->Send(SetSel, 0, 5);
    copy("expanded-tabs", true);
    editor->Send(Undo);
    editor->Send(SetSavePoint);

    const std::filesystem::path fixtures(WXNOTEPAD_RTF_REFERENCE_DIR);
    const auto openFixture = [&](const std::filesystem::path& source, std::string_view fileName,
                                 FileEncoding encoding) {
        const auto path = TestFiles::TemporaryDirectory(fileName);
        TestFiles::WriteBytes(path, TestFiles::Bytes(fixtures / source));
        Require(frame->Open(TestFiles::Filename(path), encoding).status == OpenStatus::Opened,
                "open the pinned original RTF input in the counterpart");
        editor->Send(SelectAll);
    };
    openFixture("styled-cpp.bin", "rtf.cpp", FileEncoding::Utf8);
    for (const auto style : {SCE_C_DEFAULT, SCE_C_COMMENTLINE, SCE_C_WORD, SCE_C_WORD2, SCE_C_OPERATOR, SCE_C_STRING,
                             SCE_C_ESCAPECHAR, SCE_C_NUMBER, SCE_C_IDENTIFIER})
        RtfFont(editor, "DejaVu Sans Mono", style);
    copy("cpp", true);
    RtfStyleOverrides(editor);
    copy("cpp-overrides", true);
#ifdef __WXMSW__
    Require(peer.Request("rtf-paste") == "rtf-pasted", "Windows RichEdit pastes C++ text and syntax color");
#endif
    openFixture("windows-1252.bin", "rtf-western.txt", FileEncoding::Windows1252);
    RtfFont(editor, "Microsoft YaHei UI");
    copy("legacy", true);
#ifdef __WXMSW__
    if (::GetACP() == 936) {
        const auto path = TestFiles::TemporaryDirectory("rtf-ansi.txt");
        TestFiles::WriteBytes(path, TestFiles::Bytes(fixtures / "ansi-936.bin"));
        Require(frame->OpenRestartDocument(TestFiles::Filename(path), EncodingChoice(FileEncoding::Gbk, false, true),
                                           std::nullopt, false, 0, 0)
                        .status == OpenStatus::Opened,
                "open the ACP936 fixture with the original ANSI identity");
        editor->Send(SelectAll);
        RtfFont(editor, "Microsoft YaHei UI");
        copy("ansi", true);
    }
    for (auto page : {FileEncoding::Windows1252, FileEncoding::Gbk}) {
        TestFiles::OpenEmptyAnsi(frame, TestFiles::TemporaryDirectory("rtf-page.txt"), page);
        TestEditor::ResetStream(editor, "AéZ", 0, 4);
        Gesture(editor);
        Menu(frame, item);
        Require(peer.Request("rtf-read") == "rtf", "independent peer receives native ANSI RTF");
        const auto bytes = peer.SavedText();
        const bool gbk = page == FileEncoding::Gbk;
        Require(bytes.contains(gbk ? R"(\ansicpg936)" : R"(\ansicpg1252)") &&
                    bytes.contains(gbk ? "A\xa8\xa6Z" : "A\xe9Z"),
                "RTF header and text use the same document ANSI code page");
    }
#endif
}

void RunClipboardScenario(EditorFrame* frame, EditorControl* editor, Peer& peer) {
    wxString shapes;
    if (wxGetEnv("WXNOTEPAD_CLIPBOARD_SHAPES", &shapes)) {
        if (shapes == "focus-transfer") {
            constexpr unsigned TransferIterations = 100;
            for (unsigned transfer = 0; transfer < TransferIterations; ++transfer) {
                TestEditor::ResetStream(editor, "AoldZ", 4, 1);
                peer.OfferText("中文😀");
                UtilityShortcut(frame, 'K', true);
                Require(Text(editor) == "A中文😀Z", "native Ctrl+K exchanges the reversed Unicode selection");
                TestEditor::RequireSelection(editor, 11, 1, "native Ctrl+K retains reversed UTF-8 byte endpoints");
                Require(peer.Request("utility-read") == "stream" && peer.SavedText() == "old",
                        "native peer receives the original cut bytes after the keyboard focus handoff");
            }
            std::println("PASS: {} native Ctrl+K exchanges with independent peer/editor foreground handoffs",
                         TransferIterations);
        } else if (shapes == "swap-ansi-readonly")
            SwapDefaultReadOnly(frame, editor, peer);
        else if (shapes == "swap-ansi-caret")
            SwapDefaultCaretEncoding(frame, editor, peer);
        else if (shapes == "swap-encoding") {
            SwapDefaultEncoding(frame, editor, peer);
#ifdef __WXMSW__
            for (auto page : {FileEncoding::Windows1252, FileEncoding::Gbk}) {
                const auto path = TestFiles::TemporaryDirectory("swap-ansi-page.txt");
                TestFiles::OpenEmptyAnsi(frame, path, page);
                for (const bool selected : {false, true}) {
                    TestEditor::ResetStream(editor, selected ? "AoldZ" : "AZ", 1, selected ? 4 : 1);
                    peer.OfferText("中");
                    Gesture(editor);
                    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Edit", "Swap"));
                    Require(Text(editor) == (page == FileEncoding::Gbk ? "A中Z" : "A?Z"),
                            "Swap at the caret and over a selection uses the document ANSI code page");
                    Require(frame->Save([] { return EncodingLossChoice::Cancel; }).status == SaveStatus::Saved &&
                                TestFiles::Bytes(path) == (page == FileEncoding::Gbk ? "A\xd6\xd0Z" : "A?Z"),
                            "Swap saves the converted bytes without another loss prompt");
                }
            }
#endif
            SwapDefaultCaretEncoding(frame, editor, peer);
            SwapExplicitGbk(frame, editor, peer);
            SwapDefaultReadOnly(frame, editor, peer);
        } else if (shapes == "swap")
            Swap(frame, editor, peer);
        else if (shapes == "utilities")
            Utilities(frame, editor, peer);
        else if (shapes == "rtf")
            RichTextCopy(frame, editor, peer);
        else if (shapes == "path-text")
            PathTextCopies(frame, editor, peer);
        else if (shapes == "read-only")
            ReadOnlyCommands(frame, editor, peer);
        else if (shapes == "commands")
            LineCommands(frame, editor, peer);
        else if (shapes == "lines")
            CurrentLines(frame, editor, peer);
        else
            Shapes(frame, editor, peer, shapes == "readiness");
    } else {
        wxString offerOnly;
        if (wxGetEnv("WXNOTEPAD_CLIPBOARD_OFFER_ONLY", &offerOnly)) {
            OfferArrival(frame, editor, peer);
        } else {
            ClipboardRoundtrip(frame, editor, peer);
            CheckDeferredReads(editor);
            CheckDeferredProtection(editor);
            CheckClipboardRelease(editor);
            CheckDeferredRectangle(editor);
            CheckDeferredMultiSelection(editor);
            CheckLineCutRelease(editor);
            CheckAllowLine(editor, peer);
            CheckProtectedClipboardRanges(editor);
            CheckPendingPasteBoard(frame, editor, peer);
            CheckDeferredImports(editor);
            CheckClipboardReadFailures(editor);
#ifdef __WXGTK__
            CheckUnreadableSwap(editor);
#endif
#ifdef __WXMSW__
            CheckDeferredOleDrop(editor);
            CheckComposingClipboard(editor, peer);
#endif
            CheckPartialNativeCut(frame, editor, peer);
        }
    }
}

class ClipboardApp final : public wxApp {
public:
    bool OnInit() override {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        wxLog::SetActiveTarget(new wxLogStderr);
        wxString mode;
        const bool defaultSwap =
            wxGetEnv("WXNOTEPAD_CLIPBOARD_SHAPES", &mode) &&
            (mode == "swap-encoding" || mode == "swap-ansi-caret" || mode == "swap-ansi-readonly" || mode == "rtf");
        encodingSettings_.values.encoding.defaultEncoding = 0;
        encodingSettings_.values.encoding.loadASCIIasUTF8 = false;
        encodingSettings_.values.encoding.loadANSIasUTF8 = false;
        auto* frame = new EditorFrame(defaultSwap ? &encodingSettings_ : nullptr);
        TestEditor::UseFixedWidthFont(frame->Editor());
        wxString focusProbe;
        if (wxGetEnv("WXNOTEPAD_CLIPBOARD_FOCUS_PROBE", &focusProbe)) {
            InitFocusProbe(frame);
            return true;
        }
        // Clipboard command fixtures remove named files to check identity and
        // saved bytes. File-change decisions have their own native fixture.
        auto monitoring = frame->FileWatching();
        monitoring.mode = FileWatchingMode::None;
        frame->SetFileWatchingOptions(monitoring);
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "private compositor must present the owned editor before native scenarios");
                using Scintilla::Message;
                auto* editor = frame->Editor();
                Peer peer(frame, editor);
                Require(peer.Request("ready") == "ready", "external clipboard application is running");
                RunClipboardScenario(frame, editor, peer);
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
    int OnExit() override { return result_; }

private:
    void InitFocusProbe(EditorFrame* frame) {
        // Read-only native-window identity preflight: no clipboard query,
        // activation request, keyboard or mouse input.
        frame->SetMenuBar(nullptr);
        const auto title = wxString::Format("wxnotepad clipboard focus: editor [%lu]", wxGetProcessId());
        frame->SetTitle(title);
        frame->ShowWithoutActivating();
        probeTimer_.SetOwner(this);
        const auto started = wxGetUTCTimeMillis();
        Bind(wxEVT_TIMER, [this, frame, title, started](wxTimerEvent&) {
            if (wxGetUTCTimeMillis() - started < 15000)
                frame->SetTitle(title);
            else {
                probeTimer_.Stop();
                result_ = 0;
                frame->Destroy();
                ExitMainLoop();
            }
        });
        probeTimer_.Start(100);
    }

    int result_ = 1;
    wxTimer probeTimer_;
    SettingsStore encodingSettings_;
};
} // namespace
wxIMPLEMENT_APP(ClipboardApp);
