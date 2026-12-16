#include "app/editor_frame.h"
#include "diagnostics/print.h"
#include "editor/editor_control.h"
#include "file_helpers.h"
#include "file_command_driver.h"
#include "native_search_helpers.h"
#include "settings/settings_store.h"
#include <wx/wx.h>
#include <memory>
#include <chrono>
#include <fstream>
#include <print>
#include <stdexcept>
#ifdef __WXMSW__
#include <psapi.h>
#endif

namespace {
using Scintilla::Message;
// Literal public storage observations from the pinned original fixtures.
constexpr intptr_t OriginalStyledLargeOptions = 256;
constexpr intptr_t OriginalUnstyledLargeOptions = 257;
constexpr intptr_t TextLargeStorage = 256;
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
wxMenu* Submenu(EditorFrame& frame, const char* name) {
    auto* item = frame.GetMenuBar()->FindItem(frame.GetMenuBar()->FindMenuItem("File", name));
    Require(item && item->GetSubMenu(), "original File submenu exists");
    return item->GetSubMenu();
}
int Command(EditorFrame& frame, const char* submenu) {
    const auto id = Submenu(frame, submenu)->FindItem("Large File Mode");
    Require(id != wxNOT_FOUND, "original Large File Mode command exists in its File submenu");
    return id;
}
void Conversion(EditorFrame& frame) {
    using enum Scintilla::Message;
    auto* editor = frame.Editor();
    const auto convert = Command(frame, "File Mode");
    const auto reload = Command(frame, "Reload");
    frame.UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame.GetMenuBar()->IsEnabled(convert) && frame.GetMenuBar()->IsEnabled(reload),
            "both large-mode actions are enabled for a normal empty document, including pathless reload");
    const auto source = TestFiles::TemporaryDirectory("large-mode-conversion.cpp");
    TestFiles::WriteBytes(source, "int value;\r\n// last\n");
    Require(frame.Open(TestFiles::Filename(source), FileEncoding::Utf8).status == OpenStatus::Opened,
            "the independent clean C++ conversion sample opens");
    editor->Send(SetSel, 7, 2);
    editor->Send(MarkerAdd, 0, 0);
    editor->Send(SetReadOnly, 1);
    NativeSearch::Command(&frame, convert);
    frame.UpdateWindowUI(wxUPDATE_UI_RECURSE);
    // Pinned EditConvertToLargeMode creates TEXT_LARGE without dropping styles,
    // resets view/markers/history, clears F10 and establishes a new savepoint.
    Require(editor->Send(GetDocumentOptions) == OriginalStyledLargeOptions &&
                NativeSearch::Text(editor) == "int value;\r\n// last\n" && editor->Send(GetAnchor) == 0 &&
                editor->Send(GetCurrentPos) == 0 && !editor->Send(GetReadOnly) && !editor->Send(GetModify) &&
                !editor->Send(CanUndo) && !editor->Send(CanRedo) && !editor->Send(MarkerGet, 0),
            "conversion uses actual TEXT_LARGE storage and preserves bytes while resetting the original lifecycle");
    Require(!frame.GetMenuBar()->IsEnabled(convert) && !frame.GetMenuBar()->IsEnabled(reload),
            "both actions are disabled once actual document storage is large");
    std::filesystem::remove(source);
    std::puts("PASS: original Large File Mode conversion and command state");
}
void DirtyConversion(EditorFrame& frame) {
    using enum Scintilla::Message;
    const auto source = TestFiles::TemporaryDirectory("large-mode-dirty.cpp");
    TestFiles::WriteBytes(source, "original\r\n");
    Require(frame.Open(TestFiles::Filename(source), FileEncoding::Utf8).status == OpenStatus::Opened,
            "the dirty conversion source opens");
    auto* editor = frame.Editor();
    editor->ToggleChangeHistory();
    editor->Send(InsertText, 0, reinterpret_cast<intptr_t>("edit"));
    NativeSearch::Command(&frame, Command(frame, "File Mode"));
    frame.UpdateWindowUI(wxUPDATE_UI_RECURSE);
    // User-approved correction of original.json close-*: storage conversion
    // must retain unsaved text dirtiness while resetting undo/redo history.
    Require(NativeSearch::Text(editor) == "editoriginal\r\n" && editor->Send(GetModify) && frame.DocumentIsModified() &&
                frame.GetMenuBar()->IsEnabled(wxID_SAVE) && !editor->Send(CanUndo) && !editor->Send(CanRedo) &&
                TestFiles::Bytes(source) == "original\r\n",
            "dirty conversion keeps unsaved text and Save enabled without retaining old undo history");
    editor->Send(DeleteRange, 0, 1);
    const auto modified = editor->Send(MarkerGet, 0);
    editor->Send(Undo);
    Require(modified && !editor->Send(MarkerGet, 0) && frame.DocumentIsModified(),
            "undoing the first deletion after conversion restores the unmarked but unsaved buffer");
    editor->Send(Redo);
    Require(editor->Send(MarkerGet, 0) == modified, "redo after conversion keeps the deletion unsaved");
    editor->Send(Undo);
    {
        NativeDialogs::FileCommandDriver driver(NativeDialogs::FileDialogProfile::Open, wxID_CANCEL);
        Require(!frame.NewDocument(), "New must ask before discarding converted unsaved text");
        frame.Close();
        driver.Stop();
        Require(driver.prompts == 2 && !frame.IsBeingDeleted() && frame.DocumentIsModified() &&
                    NativeSearch::Text(editor) == "editoriginal\r\n",
                "cancelled New and Close retain converted unsaved text");
    }
    Require(frame.Save().status == SaveStatus::Saved && TestFiles::Bytes(source) == "editoriginal\r\n" &&
                !frame.DocumentIsModified() && !editor->Send(GetModify),
            "Save writes all converted edits and establishes the ordinary clean savepoint");
    Require(frame.NewDocument() && editor->Send(GetDocumentOptions) == OriginalUnstyledLargeOptions &&
                !editor->Send(GetLength),
            "New after Save follows the original sticky style-free large storage lifecycle");
    std::filesystem::remove(source);
    std::puts("PASS: corrected dirty conversion, New/Close cancellation and exact Save bytes");
}

void ReloadCurrentFormat(EditorFrame& frame) {
    using enum Scintilla::Message;
    const auto source = TestFiles::TemporaryDirectory("large-mode-current-source.cpp");
    TestFiles::WriteBytes(source, "ABCD");
    Require(frame.Open(TestFiles::Filename(source), FileEncoding::Utf8).status == OpenStatus::Opened &&
                frame.SelectEncoding(EncodingChoice(FileEncoding::Utf16Le, true)),
            "UTF-8 disk source and the independently selected UTF-16LE current format differ");
    auto* editor = frame.Editor();
    editor->Send(SetSel, 3, 1);
    editor->Send(MarkerAdd, 0, 0);
    NativeSearch::Command(&frame, frame.GetMenuBar()->FindMenuItem("File", "Read Only Mode"));
    {
        NativeDialogs::FileCommandDriver driver(NativeDialogs::FileDialogProfile::Open, wxID_NO);
        NativeSearch::Command(&frame, Command(frame, "Reload"));
        driver.Stop();
        Require(driver.prompts == 1 && driver.errors == 0,
                "large-mode reload asks the original Save decision before reading the current file");
    }
    // Independent encoding.json: original bytes 41 42 43 44 interpreted with
    // current UTF-16LE become U+4241/U+4443, with no BOM on the loaded format.
    Require(
        NativeSearch::Text(editor) == "\x{e4}\x{89}\x{81}\x{e4}\x{91}\x{83}" &&
            editor->Send(GetDocumentOptions) == OriginalUnstyledLargeOptions && editor->Send(GetLexer) == 0 &&
            frame.DocumentEncoding() == FileEncoding::Utf16Le && !frame.DocumentHasBom() &&
            !frame.DocumentIsModified() && !editor->Send(CanUndo) && !editor->Send(CanRedo) &&
            editor->Send(GetReadOnly) && !editor->Send(MarkerGet, 0) && editor->Send(GetAnchor) == 3 &&
            editor->Send(GetCurrentPos) == 1,
        "reload decodes with current encoding into actual style-free large storage and restores original byte view");
    editor->Send(SetReadOnly, 0);
    Require(frame.Save().status == SaveStatus::Saved && TestFiles::Bytes(source) == "ABCD",
            "Save after current-format reload reproduces independent original disk bytes without a BOM");
    std::filesystem::remove(source);
    std::puts("PASS: current/source encoding distinction and original style-free large reload");
}

void UnstyledFormatting(EditorFrame& frame) {
    using enum Scintilla::Message;
    const auto source = TestFiles::TemporaryDirectory("large-mode-format.js");
    constexpr auto text = "const x = 10;\n";
    TestFiles::WriteBytes(source, text);
    Require(frame.Open(TestFiles::Filename(source), FileEncoding::Utf8).status == OpenStatus::Opened,
            "open JavaScript with syntax styles");
    auto* editor = frame.Editor();
    auto* bar = frame.GetMenuBar();
    const auto compress = bar->FindMenuItem("Tools", "CSS/JS/JSON Compress");
    const auto pretty = bar->FindMenuItem("Tools", "CSS/JS/JSON Pretty");
    frame.UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(bar->IsEnabled(compress) && bar->IsEnabled(pretty), "JavaScript enables both formatters");
    NativeSearch::Command(&frame, Command(frame, "Reload"));
    Require(editor->Send(GetDocumentOptions) == OriginalUnstyledLargeOptions, "reload without syntax storage");
    frame.UpdateWindowUI(wxUPDATE_UI_RECURSE);
    for (auto id : {compress, pretty}) {
        if (id == pretty) editor->Send(SetSel, 6, 12);
        wxCommandEvent event(wxEVT_MENU, id);
        frame.GetEventHandler()->ProcessEvent(event);
        Require(NativeSearch::Text(editor) == text && !editor->Send(GetModify) && !editor->Send(CanUndo),
                "formatting without styles must not erase the document or selection");
        Require(!bar->IsEnabled(id), "formatting is disabled without syntax storage");
    }
    std::filesystem::remove(source);
}

void ConversionSettings(EditorFrame& frame) {
    using enum Scintilla::Message;
    const auto source = TestFiles::TemporaryDirectory("large-mode-view.cpp");
    std::string text;
    for (int line = 0; line < 100; ++line)
        text += "int value; " + std::string(190, 'x') + '\n';
    TestFiles::WriteBytes(source, text);
    Require(frame.Open(TestFiles::Filename(source), FileEncoding::Utf8).status == OpenStatus::Opened,
            "the independently captured view sample opens");
    auto* editor = frame.Editor();
    editor->Send(SetWrapMode, 0);
    editor->Send(SetTabWidth, 4);
    editor->Send(SetIndent, 4);
    editor->Send(SetUseTabs, 1);
    editor->Send(SetTabIndents, 1);
    editor->Send(SetBackSpaceUnIndents, 2);
    editor->Send(SetScrollWidth, 4000);
    editor->Send(SetSel, 12010, 12003);
    editor->Send(SetFirstVisibleLine, 20);
    editor->Send(SetXOffset, 90);
    editor->SetChangeHistoryOptions(3);
    const auto history = editor->Send(GetChangeHistory);
    const auto selectionHistory = editor->Send(GetUndoSelectionHistory);
    const FileWatchingOptions watching{FileWatchingMode::ShowMessage, 1000, 1000, FileWatchingOption_KeepAtEnd, false};
    frame.SetFileWatchingOptions(watching);
    NativeSearch::Command(&frame, Command(frame, "File Mode"));
    Require(editor->Send(GetTabWidth) == 4 && editor->Send(GetIndent) == 4 && editor->Send(GetUseTabs) == 1 &&
                editor->Send(GetTabIndents) == 1 && editor->Send(GetBackSpaceUnIndents) == 2 &&
                editor->Send(GetXOffset) == 90 && !editor->Send(GetFirstVisibleLine) && !editor->Send(GetCurrentPos) &&
                !editor->Send(GetAnchor) && editor->Send(GetChangeHistory) == history &&
                editor->Send(GetUndoSelectionHistory) == selectionHistory && NativeSearch::Text(editor) == text &&
                frame.FileWatching().mode == watching.mode && frame.FileWatching().flags == watching.flags,
            "conversion retains independently observed indentation, horizontal view, history preferences and file "
            "watching");
    std::filesystem::remove(source);
    std::puts("PASS: conversion preserves indentation, horizontal offset, history preferences and watcher options");
}

void ReloadView(EditorFrame& frame) {
    using enum Scintilla::Message;
    const auto source = TestFiles::TemporaryDirectory("large-mode-reload-view.cpp");
    std::string text;
    for (int line = 0; line < 100; ++line)
        text += "int value; " + std::string(190, 'x') + '\n';
    TestFiles::WriteBytes(source, text);
    Require(frame.Open(TestFiles::Filename(source), FileEncoding::Utf8).status == OpenStatus::Opened,
            "the independent original reload view sample opens");
    auto* editor = frame.Editor();
    editor->Send(SetWrapMode, 0);
    editor->Send(SetScrollWidth, 4000);
    editor->Send(SetSel, 12010, 12003);
    editor->Send(SetFirstVisibleLine, 20);
    editor->Send(SetXOffset, 90);
    editor->Send(MarkerAdd, 40, 0);
    NativeSearch::Command(&frame, Command(frame, "Reload"));
    Require(editor->Send(GetDocumentOptions) == OriginalUnstyledLargeOptions && editor->Send(GetLexer) == 0 &&
                editor->Send(GetAnchor) == 12010 && editor->Send(GetCurrentPos) == 12003 &&
                editor->Send(GetFirstVisibleLine) == 20 && editor->Send(GetXOffset) == 90 &&
                !editor->Send(MarkerGet, 40) && NativeSearch::Text(editor) == text,
            "large reload preserves the independently observed reversed selection and viewport while clearing markers");
    std::filesystem::remove(source);
    std::puts("PASS: large reload preserves original reversed selection and horizontal/vertical view");
}

void PathlessReload(EditorFrame& frame) {
    using enum Scintilla::Message;
    auto* editor = frame.Editor();
    Require(frame.SelectEncoding(EncodingChoice(FileEncoding::Utf8, true)), "an unnamed document selects UTF-8 BOM");
    editor->Send(AppendText, 8, reinterpret_cast<intptr_t>("unsaved\n"));
    NativeSearch::Command(&frame, Command(frame, "Reload"));
    Require(frame.DocumentPath().empty() && NativeSearch::Text(editor) == "unsaved\n" && frame.DocumentHasBom() &&
                frame.DocumentIsModified() && editor->Send(GetDocumentOptions) == OriginalUnstyledLargeOptions &&
                !editor->Send(CanUndo),
            "pathless Reload converts the live unnamed document while retaining current BOM and unsaved state");
    const auto saved = TestFiles::TemporaryDirectory("large-mode-unnamed.txt");
    Require(frame.SaveFirst(TestFiles::Filename(saved)).status == SaveStatus::Saved &&
                TestFiles::Bytes(saved) == "\x{ef}\x{bb}\x{bf}unsaved\n",
            "first Save writes the unnamed converted document with its selected BOM");
    std::filesystem::remove(saved);
    std::puts("PASS: unnamed Large File Mode reload fallback and first Save BOM");
}

void EmptyConversion(EditorFrame& frame) {
    NativeSearch::Command(&frame, Command(frame, "File Mode"));
    Require(!frame.Editor()->Send(Message::GetLength) &&
                frame.Editor()->Send(Message::GetDocumentOptions) == OriginalUnstyledLargeOptions &&
                !frame.DocumentIsModified(),
            "an empty unnamed document converts to actual style-free large storage and stays clean");
    std::puts("PASS: empty document conversion remains clean");
}

void CancelledReload(EditorFrame& frame) {
    using enum Scintilla::Message;
    const auto source = TestFiles::TemporaryDirectory("large-mode-cancel.cpp");
    TestFiles::WriteBytes(source, "ABCD");
    Require(frame.Open(TestFiles::Filename(source), FileEncoding::Utf8).status == OpenStatus::Opened &&
                frame.SelectEncoding(EncodingChoice(FileEncoding::Utf16Le, true)),
            "the independently captured cancelled reload format is selected");
    {
        NativeDialogs::FileCommandDriver driver(NativeDialogs::FileDialogProfile::Open, wxID_CANCEL);
        NativeSearch::Command(&frame, Command(frame, "Reload"));
        driver.Stop();
        Require(driver.prompts == 1, "Cancel answers the actual reload Save decision");
    }
    Require(NativeSearch::Text(frame.Editor()) == "ABCD" &&
                frame.Editor()->Send(GetDocumentOptions) == OriginalStyledLargeOptions &&
                frame.DocumentEncoding() == FileEncoding::Utf16Le && frame.DocumentHasBom() &&
                frame.DocumentIsModified() && TestFiles::Bytes(source) == "ABCD",
            "original Cancel falls back to live conversion, preserving current format and its pending modification");
    Require(frame.Save().status == SaveStatus::Saved &&
                TestFiles::Bytes(source) == TestFiles::Unhex("fffe4100420043004400"),
            "Save after cancelled reload matches the independent original UTF-16LE BOM bytes");
    std::filesystem::remove(source);
    std::puts("PASS: cancelled reload follows the original live conversion fallback and format identity");
}

bool NativeFragmentNeedsRaw(char byte) {
#ifdef __WXMSW__
    if (GetACP() == CP_UTF8) return false;
    wchar_t decoded[2]{};
    const int units = MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS, &byte, 1, decoded, 2);
    if (!units) return true;
    char encoded[8]{};
    const int size = WideCharToMultiByte(CP_ACP, 0, decoded, units, encoded, 8, nullptr, nullptr);
    return size != 1 || encoded[0] != byte;
#else
    (void)byte;
    return false;
#endif
}

void NativeByteConversion() {
    using enum Scintilla::Message;
    auto host = std::make_unique<wxFrame>(nullptr, wxID_ANY, "Native-byte large storage");
    auto* editor = new EditorControl(host.get());
    DocumentSession document(*editor);
    const auto source = TestFiles::TemporaryDirectory("large-mode-native.txt");
    TestFiles::WriteBytes(source, "");
    Require(document.Load(DocumentLoad::Open{TestFiles::Filename(source), FileEncoding::Utf8}).status ==
                OpenStatus::Opened,
            "an independent UTF-8 disk source opens");
    const auto native = NativeEncodingChoice();
    Require(native && document.SelectEncoding(*native), "the public native ANSI current format is selected");
    // The public native Base64 boundary can produce Unicode or raw fragments,
    // depending on the process ANSI code page. Retain their actual byte widths.
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>("wg==\noA=="));
    editor->Send(SetSel, 0, 4);
    editor->ConvertBase64(Base64Conversion::Decode, {}, FindFileEncodingInfo(native->encoding).codePage);
    const auto secondLine = editor->Send(PositionFromLine, 1);
    editor->Send(SetSel, secondLine, editor->Send(GetLineEndPosition, 1));
    editor->ConvertBase64(Base64Conversion::Decode, {}, FindFileEncodingInfo(native->encoding).codePage);
    const auto firstLineEnd = editor->Send(GetLineEndPosition, 0);
    editor->Send(DeleteRange, firstLineEnd, secondLine - firstLineEnd);
    const auto raw = *editor->RawNativeBytes();
    const auto current = document.CurrentEncoding();
    const auto diskSource = document.DiskSourceEncoding();
    const bool converted = document.ConvertToLargeFileMode();
    // Preserve the literal raw-state check when NLS cannot round-trip a source
    // fragment; a single-byte ACP instead requires an empty raw snapshot.
    const bool expectRaw = NativeFragmentNeedsRaw('\x{c2}') || NativeFragmentNeedsRaw('\x{a0}');
    Require(raw.empty() != expectRaw && converted && document.CurrentEncoding() == current &&
                document.DiskSourceEncoding() == diskSource && diskSource == EncodingChoice(FileEncoding::Utf8) &&
                *editor->RawNativeBytes() == raw && document.IsModified() && !editor->Send(CanUndo),
            "conversion preserves native-byte provenance and independent current/source encoding identities");
    Require(document.Save().status == SaveStatus::Saved && TestFiles::Bytes(source) == "\x{c2}\x{a0}",
            "native ANSI conversion saves original C2 A0 bytes instead of re-encoding their UTF-8 interpretation");
    std::filesystem::remove(source);
    std::puts("PASS: raw native bytes and current/source identity survive storage conversion and Save");
}

class ReloadErrorResponse final : public wxTimer {
public:
    ReloadErrorResponse() { Start(20); }
    int shown = 0;
    void Notify() override {
#ifdef __WXMSW__
        EnumThreadWindows(
            GetCurrentThreadId(),
            [](HWND window, LPARAM data) -> BOOL {
                auto& driver = *reinterpret_cast<ReloadErrorResponse*>(data);
                wchar_t title[128]{};
                GetWindowTextW(window, title, static_cast<int>(std::size(title)));
                if (IsWindowVisible(window) && wxString(title) == "Could not reload file") {
                    ++driver.shown;
                    driver.Stop();
                    SendMessageW(window, TDM_CLICK_BUTTON, IDOK, 0);
                }
                return TRUE;
            },
            reinterpret_cast<LPARAM>(this));
#elif defined(__WXGTK__)
        GList* windows = gtk_window_list_toplevels();
        for (auto* item = windows; item; item = item->next) {
            auto* widget = GTK_WIDGET(item->data);
            if (GTK_IS_MESSAGE_DIALOG(widget) && gtk_widget_get_visible(widget) &&
                wxString::FromUTF8(gtk_window_get_title(GTK_WINDOW(widget))) == "Could not reload file") {
                ++shown;
                Stop();
                NativeDialogs::Respond(widget, GTK_RESPONSE_OK);
            }
        }
        g_list_free(windows);
#endif
    }
};

void NativeCurrentReload(EditorFrame& frame) {
    using enum Scintilla::Message;
    const auto native = NativeEncodingChoice();
    Require(native && frame.SelectEncoding(*native), "the actual host-native ANSI current format is selected");
    auto* editor = frame.Editor();
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>("gQ=="));
    editor->Send(SetSel, 0, 4);
    editor->ConvertBase64(Base64Conversion::Decode, {}, FindFileEncodingInfo(native->encoding).codePage);
    const auto source = TestFiles::TemporaryDirectory("large-mode-native-current.txt");
    Require(frame.SaveFirst(TestFiles::Filename(source)).status == SaveStatus::Saved &&
                TestFiles::Bytes(source) == "\x{81}",
            "the real native ANSI workflow saves the independently known raw 81 byte");
    ReloadErrorResponse response;
    NativeSearch::Command(&frame, Command(frame, "Reload"));
    response.Stop();
    Require(!response.shown && editor->Send(GetDocumentOptions) == OriginalUnstyledLargeOptions &&
                frame.DocumentEncoding() == native->encoding && !frame.DocumentHasBom() &&
                !frame.DocumentIsModified() && frame.Save().status == SaveStatus::Saved &&
                TestFiles::Bytes(source) == "\x{81}",
            "large reload reads arbitrary native ANSI bytes with the actual current format on every host");
    std::filesystem::remove(source);
    std::puts("PASS: current native ANSI reload preserves raw 81 bytes including UTF-8 native hosts");
}

void FailedReload(EditorFrame& frame) {
    using enum Scintilla::Message;
    const auto source = TestFiles::TemporaryDirectory("large-mode-missing.cpp");
    TestFiles::WriteBytes(source, "ABCD");
    Require(frame.Open(TestFiles::Filename(source), FileEncoding::Utf8).status == OpenStatus::Opened,
            "the missing reload source first opens");
    frame.SetFileWatchingOptions({FileWatchingMode::None});
    std::filesystem::remove(source);
    ReloadErrorResponse response;
    NativeSearch::Command(&frame, Command(frame, "Reload"));
    response.Stop();
    Require(response.shown == 1 && NativeSearch::Text(frame.Editor()) == "ABCD" &&
                frame.Editor()->Send(GetDocumentOptions) == OriginalStyledLargeOptions &&
                frame.DocumentPath() == TestFiles::Filename(source) && !frame.DocumentIsModified() &&
                !std::filesystem::exists(source),
            "failed disk reload reports its error and follows the original live conversion fallback without data loss");
    std::puts("PASS: failed reload reports its error and converts the retained live text");
}

void ReadOnlyFileConversion(EditorFrame& frame) {
    const auto source = TestFiles::TemporaryDirectory("large-mode-readonly.cpp");
    TestFiles::WriteBytes(source, "int readonly;\n");
    Require(frame.Open(TestFiles::Filename(source), FileEncoding::Utf8).status == OpenStatus::Opened,
            "the owned read-only-file sample opens");
    const auto protection = frame.GetMenuBar()->FindMenuItem("File", "Read Only File");
    NativeSearch::Command(&frame, protection);
    Require(frame.GetMenuBar()->IsChecked(protection) && frame.GetMenuBar()->IsEnabled(Command(frame, "File Mode")),
            "read-only disk protection does not disable conversion of a normal document");
    NativeSearch::Command(&frame, Command(frame, "File Mode"));
    Require(frame.GetMenuBar()->IsChecked(protection) && !frame.Editor()->Send(Message::GetReadOnly) &&
                frame.Editor()->Send(Message::GetDocumentOptions) == OriginalStyledLargeOptions &&
                TestFiles::Bytes(source) == "int readonly;\n",
            "conversion retains independent disk protection and bytes while releasing editor read-only mode");
    NativeSearch::Command(&frame, protection);
    Require(!frame.GetMenuBar()->IsChecked(protection), "the owned file protection is restored");
    std::filesystem::remove(source);
    std::puts("PASS: native read-only file protection remains independent from conversion storage");
}

void SavedMemory(size_t sampleBytes) {
    // Match the existing resource observer's one-second quiet snapshots, not
    // peak usage. Expected file buffers have already been released by caller.
    wxMilliSleep(1000);
#ifdef __WXMSW__
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    Require(GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                                 sizeof(counters)) != 0,
            "native saved-document memory counters are available");
    std::println("MEMORY bytes={} working_set_bytes={} private_bytes={}", sampleBytes, counters.WorkingSetSize,
                 counters.PrivateUsage);
#elif defined(__linux__)
    std::ifstream status("/proc/self/status");
    for (std::string line; std::getline(status, line);) {
        if (!line.starts_with("VmRSS:")) continue;
        constexpr uint64_t BytesPerKiB = 1024;
        const auto value = line.find_first_of("0123456789");
        Require(value != std::string::npos, "the native Linux RSS counter has a value");
        std::println("MEMORY bytes={} rss_bytes={}", sampleBytes, std::stoull(line.substr(value)) * BytesPerKiB);
        return;
    }
    Require(false, "the native Linux RSS counter is available");
#endif
}

void MeasureLifecycle(EditorFrame& frame, size_t sampleBytes) {
    using enum Scintilla::Message;
    using Clock = std::chrono::steady_clock;
    const auto source = TestFiles::TemporaryDirectory("large-mode-measure.txt");
    std::string bytes;
    bytes.reserve(sampleBytes + 32);
    while (bytes.size() < sampleBytes)
        bytes += "alpha beta\r\n";
    const auto matchPosition = bytes.size();
    bytes += "needle\r\n";
    TestFiles::WriteBytes(source, bytes);
    const auto started = Clock::now();
    Require(frame.Open(TestFiles::Filename(source), FileEncoding::Utf8).status == OpenStatus::Opened,
            "the 10/100 MiB ordinary plaintext sample opens");
    const auto opened = Clock::now();
    auto* editor = frame.Editor();
    Require(!(editor->Send(GetDocumentOptions) & TextLargeStorage),
            "10/100 MiB samples retain ordinary storage before the explicit large-mode command");
    // Keep the measurement at the existing hidden-control API boundary. This
    // dispatches the actual menu handler without introducing native paint time.
    wxCommandEvent reload(wxEVT_MENU, Command(frame, "Reload"));
    frame.GetEventHandler()->ProcessEvent(reload);
    const auto reloaded = Clock::now();
    Require(editor->Send(GetDocumentOptions) == OriginalUnstyledLargeOptions && !frame.DocumentIsModified() &&
                editor->Send(GetLength) == static_cast<intptr_t>(bytes.size()),
            "large-mode reload uses real 64-bit, style-free storage for the complete sample");
    constexpr intptr_t BeyondSmallPosition = (intptr_t{1} << 31) + 17;
    editor->Send(SetTargetStart, BeyondSmallPosition);
    editor->Send(SetTargetEnd, BeyondSmallPosition + 29);
    Require(editor->Send(GetTargetStart) == BeyondSmallPosition &&
                editor->Send(GetTargetEnd) == BeyondSmallPosition + 29,
            "the public large-document position boundary retains values beyond signed 32-bit positions");
    SearchSession search(*editor);
    search.Configure({"needle", "found", {.matchCase = true}});
    const auto match = search.Find(SearchDirection::Forward);
    Require(match.status == FindStatus::Found && match.start == static_cast<intptr_t>(matchPosition),
            "search locates the independent terminal marker in the complete large document");
    const auto replaced = search.ReplaceAll();
    Require(replaced.status == ReplaceAllStatus::Completed && replaced.count == 1 && replaced.changed,
            "large-mode editing replaces exactly the independent terminal marker");
    const auto searched = Clock::now();
    bytes.resize(matchPosition);
    bytes += "found\r\n";
    Require(frame.Save().status == SaveStatus::Saved && TestFiles::Bytes(source) == bytes &&
                !frame.DocumentIsModified(),
            "large-mode Save retains the full independently constructed edited byte sample");
    const auto saved = Clock::now();
    const auto outputBytes = bytes.size();
    std::string{}.swap(bytes);
    SavedMemory(outputBytes);
    editor->Send(Undo);
    Require(frame.DocumentIsModified() && editor->Send(CanRedo),
            "ordinary edit Undo crosses the saved large-document point");
    editor->Send(Redo);
    Require(!frame.DocumentIsModified(), "ordinary Redo returns to the saved large-document point");
    const auto milliseconds = [](auto elapsed) { return std::chrono::duration<double, std::milli>(elapsed).count(); };
    std::println("MEASURE bytes={} open_ms={:.3f} reload_large_ms={:.3f} search_edit_ms={:.3f} save_ms={:.3f}",
                 outputBytes, milliseconds(opened - started), milliseconds(reloaded - opened),
                 milliseconds(searched - reloaded), milliseconds(saved - searched));
    Require(frame.NewDocument() && !editor->Send(GetLength) && !frame.DocumentIsModified(),
            "the ordinary New lifecycle recovers after saving a large-mode document");
    std::filesystem::remove(source);
}

void MeasureTenMiB(EditorFrame& frame) {
    MeasureLifecycle(frame, size_t{10} * 1024 * 1024);
}
void MeasureHundredMiB(EditorFrame& frame) {
    MeasureLifecycle(frame, size_t{100} * 1024 * 1024);
}
void NormalLifecycle(EditorFrame& frame) {
    const auto source = TestFiles::TemporaryDirectory("large-mode-recovery.txt");
    TestFiles::WriteBytes(source, "normal\r\n");
    Require(frame.Open(TestFiles::Filename(source), FileEncoding::Utf8).status == OpenStatus::Opened &&
                !(frame.Editor()->Send(Message::GetDocumentOptions) & TextLargeStorage),
            "a fresh document window recovers the ordinary storage lifecycle");
    frame.Editor()->Send(Message::InsertText, 0, reinterpret_cast<intptr_t>("restored "));
    Require(frame.Save().status == SaveStatus::Saved && TestFiles::Bytes(source) == "restored normal\r\n",
            "ordinary editing and exact Save work after a previous large-mode window closes");
    std::filesystem::remove(source);
}

void RunCase(SettingsStore& settings, void (*scenario)(EditorFrame&), bool show = true) {
    auto* frame = new EditorFrame(&settings);
    if (show) frame->ShowWithoutActivating();
    try {
        scenario(*frame);
    } catch (...) {
        frame->Destroy();
        throw;
    }
    frame->Destroy();
    wxTheApp->ProcessIdle();
}
class LargeFileApp final : public wxApp {
public:
    bool OnInit() override {
        SetExitOnFrameDelete(false);
        settings_ = std::make_unique<SettingsStore>();
        settings_->values.warnLineEndings = false;
        CallAfter([this] {
            try {
                wxString measurement;
                if (wxGetEnv("WXNOTEPAD_LARGE_MODE_MEASURE", &measurement) && measurement == "1") {
                    RunCase(*settings_, MeasureTenMiB, false);
                    RunCase(*settings_, MeasureHundredMiB, false);
                    RunCase(*settings_, NormalLifecycle, false);
                } else {
                    RunCase(*settings_, UnstyledFormatting);
                    RunCase(*settings_, Conversion);
                    RunCase(*settings_, DirtyConversion);
                    RunCase(*settings_, ReloadCurrentFormat);
                    RunCase(*settings_, ConversionSettings);
                    RunCase(*settings_, ReloadView);
                    RunCase(*settings_, PathlessReload);
                    RunCase(*settings_, EmptyConversion);
                    RunCase(*settings_, CancelledReload);
                    RunCase(*settings_, FailedReload);
                    RunCase(*settings_, NativeCurrentReload);
                    RunCase(*settings_, ReadOnlyFileConversion);
                    NativeByteConversion();
                }
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            }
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
wxIMPLEMENT_APP(LargeFileApp);
