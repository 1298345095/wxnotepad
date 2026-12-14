#include "native_fixture.h"
#include "app/editor_frame.h"
#include "app/command_ids.h"
#include "app/localization.h"
#include "diagnostics/print.h"
#include "editor_test_helpers.h"
#include "file_helpers.h"
#include "native_dialog_helpers.h"
#include "native_search_helpers.h"
#include "settings/settings_store.h"
#include <wx/wx.h>
#include <wx/stdpaths.h>
#include <wx/timer.h>
#include <wx/ffile.h>
#include <array>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <print>
#include <stdexcept>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw NativeFixture::Failure(message);
}
using Scintilla::Message;
using TestFiles::Filename;
void Configuration(const std::filesystem::path& path, const std::string& text) {
    wxFFile output(Filename(path), "wb");
    Require(output.IsOpened() &&
                output.Write(wxString(wxUniChar(0xfeff)) + wxString::FromUTF8(text), wxMBConvUTF16LE()) &&
                output.Close(),
            "original Unicode INI fixture must be written as UTF-16LE");
}
class Chooser final : public wxTimer {
public:
    explicit Chooser(wxString destination = {}) : destination_(std::move(destination)) {
#ifdef __WXGTK__
        errorSource_ = g_timeout_add(
            100,
            [](gpointer data) {
                static_cast<Chooser*>(data)->HandleNativeErrors();
                return G_SOURCE_CONTINUE;
            },
            this);
#endif
        Start(100);
    }
    ~Chooser() override {
#ifdef __WXGTK__
        g_source_remove(errorSource_);
#endif
    }
    const wxString& Folder() const { return folder_; }
    const std::vector<wxString>& Filters() const { return filters_; }
    int Count() const { return count_; }
    int NativeErrors() const { return nativeErrors_; }
    void Notify() override {
#ifdef __WXMSW__
        EnumThreadWindows(
            GetCurrentThreadId(),
            [](HWND window, LPARAM data) -> BOOL {
                auto& self = *reinterpret_cast<Chooser*>(data);
                wchar_t kind[64]{};
                GetClassNameW(window, kind, 64);
                if (!IsWindowVisible(window) || wxString(kind) != "#32770") return TRUE;
                if (self.count_) return TRUE;
                EnumChildWindows(
                    window,
                    [](HWND child, LPARAM data) -> BOOL {
                        auto& chooser = *reinterpret_cast<Chooser*>(data);
                        wchar_t kind[64]{}, text[4096]{};
                        GetClassNameW(child, kind, 64);
                        GetWindowTextW(child, text, 4096);
                        const wxString label(text);
                        const auto prefix = label.find(": ");
                        if (wxString(kind) == "ToolbarWindow32" && prefix != wxString::npos &&
                            wxFileName(label.Mid(prefix + 2)).IsAbsolute())
                            chooser.folder_ = label.Mid(prefix + 2);
                        return TRUE;
                    },
                    data);
                // Invalid initial paths may leave the chooser in a virtual native view.
                if (self.folder_.empty()) {
                    ++self.folderPolls_;
                    if (self.folderPolls_ < NativeFolderPolls) return TRUE;
                }
                self.filters_ = NativeDialogs::FileTypes(window);
                ++self.count_;
                self.Stop();
                if (self.destination_.empty())
                    PostMessageW(window, WM_COMMAND, IDCANCEL, 0);
                else
                    NativeDialogs::ChooseFile(window, self.destination_);
                return FALSE;
            },
            reinterpret_cast<LPARAM>(this));
#elif defined(__WXGTK__)
        GList* windows = gtk_window_list_toplevels();
        for (GList* item = windows; item; item = item->next) {
            auto* widget = GTK_WIDGET(item->data);
            if (!gtk_widget_get_visible(widget)) continue;
            if (!GTK_IS_FILE_CHOOSER(widget)) continue;
            if (count_) {
                if (NativeDialogs::CanAcceptFile(widget, destination_)) {
                    Stop();
                    NativeDialogs::Respond(widget, GTK_RESPONSE_ACCEPT);
                }
                break;
            }
            char* directory = gtk_file_chooser_get_current_folder(GTK_FILE_CHOOSER(widget));
            if (!directory) {
                ++folderPolls_;
                if (folderPolls_ < NativeFolderPolls) continue;
            }
            folder_ = wxString::FromUTF8(directory ? directory : "");
            g_free(directory);
            filters_ = NativeDialogs::FileTypes(widget);
            ++count_;
            if (destination_.empty()) {
                Stop();
                NativeDialogs::Respond(widget, GTK_RESPONSE_CANCEL);
            } else
                NativeDialogs::ChooseFile(widget, destination_);
            break;
        }
        g_list_free(windows);
#endif
    }

private:
    wxString folder_;
    std::vector<wxString> filters_;
    int count_ = 0;
    int nativeErrors_ = 0;
#ifdef __WXGTK__
    guint errorSource_ = 0;
    void HandleNativeErrors() {
        GList* windows = gtk_window_list_toplevels();
        for (auto* item = windows; item; item = item->next) {
            auto* widget = GTK_WIDGET(item->data);
            if (!gtk_widget_get_visible(widget)) continue;
            if (!GTK_IS_MESSAGE_DIALOG(widget)) continue;
            int response = GTK_RESPONSE_OK;
            if (!gtk_dialog_get_widget_for_response(GTK_DIALOG(widget), response)) response = GTK_RESPONSE_CLOSE;
            if (!gtk_dialog_get_widget_for_response(GTK_DIALOG(widget), response)) continue;
            char* message = nullptr;
            g_object_get(widget, "text", &message, nullptr);
            DiagnosticPrint::Print(stderr, "Native chooser message: {}\n", message ? message : "");
            g_free(message);
            ++nativeErrors_;
            NativeDialogs::Respond(widget, response);
        }
        g_list_free(windows);
    }
#endif
    static constexpr int NativeFolderPolls = 10;
    int folderPolls_ = 0;
    wxString destination_;
};
auto HistoryAndFormat(const EditorFrame* frame) {
    std::array<Scintilla::sptr_t, 9> state{};
    size_t index = 0;
    using enum Scintilla::Message;
    for (const auto message : {CanUndo, CanRedo, GetModify, GetAnchor, GetCurrentPos, GetReadOnly, GetEOLMode,
                               GetCodePage, GetSelectionMode})
        state[index++] = frame->Editor()->Send(message);
    return state;
}
void ChooseAt(EditorFrame* frame, const wxString& expected, int command, const wxString& destination = {}) {
    const wxString path = frame->DocumentPath();
    const auto text = TestEditor::Text(frame);
    const auto state = HistoryAndFormat(frame);
    Chooser chooser(destination);
    NativeSearch::Command(frame, command);
    chooser.Stop();
    DiagnosticPrint::Print(stdout, "command={} folder='{}' expected='{}'\n", command,
                           chooser.Folder().utf8_str().data(), expected.utf8_str().data());
    std::fflush(stdout);
    Require(chooser.Count() == 1 && (expected.empty() || chooser.Folder() == expected),
            "native chooser must use original initial directory");
    Require(expected.empty() || chooser.NativeErrors() == 0, "valid initial directory must not raise a native error");
    Require(!chooser.Filters().empty(), "native chooser must retain file-type filters");
    if (destination.empty())
        Require(frame->DocumentPath() == path && TestEditor::Text(frame) == text && HistoryAndFormat(frame) == state,
                "cancel must preserve document identity, text, history, selection and format");
}
void CancelAll(EditorFrame* frame, const wxString& expected) {
    ChooseAt(frame, expected, wxID_OPEN);
    TestEditor::Append(frame, "native chooser");
    frame->Editor()->Send(Message::SetSel, 2, 5);
    ChooseAt(frame, expected, wxID_SAVE);
    ChooseAt(frame, expected, wxID_SAVEAS);
    ChooseAt(frame, expected, std::to_underlying(AppCommand::SaveCopy));
    // Leave the dirty text available to the caller without invoking a close prompt.
}
void Case(const std::filesystem::path& root, const wxString& raw, const wxString& expected,
          const std::filesystem::path& recent = {}) {
    std::filesystem::create_directories(root);
    const auto ini = root / "original.ini";
    const auto line = "DefaultDirectory=" + raw.ToStdString(wxConvUTF8);
    auto config = "[Settings]\nSaveSettings=0\nDefaultEncoding=0\nSaveRecentFiles=65\nWarnLineEndings=0\n"
                  "[Settings2]\nRelativeFileMRU=0\n" +
                  line + "\n";
    if (!recent.empty()) config += "[Recent Files]\n01=\"" + Filename(recent).ToStdString(wxConvUTF8) + "\"\n";
    Configuration(ini, config);
    SettingsStore settings(Filename(ini));
    auto frame = std::make_unique<EditorFrame>(&settings);
    frame->Show();
    CancelAll(frame.get(), expected);
    Require(settings.Save(true), "explicit settings save must succeed");
    Require(settings.Save(false), "exit settings save must succeed");
    wxFFile input(Filename(ini), "rb");
    wxString saved;
    Require(input.ReadAll(&saved, wxMBConvUTF16LE()) && saved.Contains(wxString::FromUTF8(line)),
            "settings saves retain raw load-only DefaultDirectory");
    if (!recent.empty())
        Require(saved.Contains("01=" + wxString("\"") + Filename(recent) + wxString("\"")),
                "chooser cancellation retains the recent-file history");
    Require(std::distance(std::filesystem::directory_iterator(root), std::filesystem::directory_iterator{}) == 1,
            "cancelled chooser must not create a document");
}
void RequireLanguage(const EditorFrame& frame, int language) {
    wxString expected = "&Save\tCtrl+S";
    if (language == 2052) expected = wxString::FromUTF8("保存(&S)\tCtrl+S");
    if (language == 1028) expected = wxString::FromUTF8("儲存(&S)\tCtrl+S");
    DiagnosticPrint::Print(stdout, "language={} actual=[{}] expected=[{}]\n", language,
                           frame.GetMenuBar()->FindItem(wxID_SAVE)->GetItemLabel().utf8_str().data(),
                           expected.utf8_str().data());
    std::fflush(stdout);
    Require(frame.GetMenuBar()->FindItem(wxID_SAVE)->GetItemLabel() == expected,
            "native menu must load the requested English, Simplified or Traditional Chinese catalog");
}
void Workflow(const std::filesystem::path& root, const std::filesystem::path& preferred, int language) {
    const auto ini = root / "workflow.ini";
    Configuration(ini,
                  "[Settings]\nSaveSettings=0\nDefaultEncoding=0\nWarnLineEndings=0\n[Settings2]\nDefaultDirectory=" +
                      Filename(preferred).ToStdString(wxConvUTF8) + "\n");
    SettingsStore settings(Filename(ini));
    auto frame = std::make_unique<EditorFrame>(&settings);
    frame->Show();
    RequireLanguage(*frame, language);
    TestEditor::Append(frame.get(), "native chooser");
    const auto first = preferred / "first.txt";
    ChooseAt(frame.get(), Filename(preferred), wxID_SAVE, Filename(first));
    Require(frame->DocumentPath() == Filename(first) && TestFiles::Bytes(first) == "native chooser",
            "first native Save selects the effective filename and independently verified bytes");
    const auto current = root / "current";
    const auto copy = root / "copy";
    std::filesystem::create_directory(current);
    std::filesystem::create_directory(copy);
    const auto savedAs = current / "saved-as.txt";
    ChooseAt(frame.get(), Filename(preferred), wxID_SAVEAS, Filename(savedAs));
    Require(frame->DocumentPath() == Filename(savedAs) && TestFiles::Bytes(savedAs) == "native chooser",
            "native Save As must choose its final directory and exact bytes");
    ChooseAt(frame.get(), Filename(current), wxID_OPEN);
    ChooseAt(frame.get(), Filename(current), wxID_SAVEAS);
    const auto opened = preferred / "opened.txt";
    TestFiles::WriteBytes(opened, "selected native bytes");
    ChooseAt(frame.get(), Filename(current), wxID_OPEN, Filename(opened));
    Require(frame->DocumentPath() == Filename(opened) && TestEditor::Text(frame.get()) == "selected native bytes" &&
                TestFiles::Bytes(opened) == "selected native bytes",
            "native Open must select and load the actual chosen file");
    const auto copied = copy / "copied.txt";
    ChooseAt(frame.get(), Filename(preferred), std::to_underlying(AppCommand::SaveCopy), Filename(copied));
    Require(frame->DocumentPath() == Filename(opened) && TestFiles::Bytes(copied) == "selected native bytes",
            "native Save Copy retains document identity and exact bytes");
    ChooseAt(frame.get(), Filename(copy), std::to_underlying(AppCommand::SaveCopy));
    Require(TestFiles::Bytes(first) == "native chooser" && TestFiles::Bytes(savedAs) == "native chooser",
            "subsequent chooser cancellation leaves earlier saved files untouched");
}
#ifndef __WXMSW__
void InaccessibleDirectory(const std::filesystem::path& root, const std::filesystem::path& recentFile) {
    using enum std::filesystem::perms;
    const auto denied = root / "denied";
    std::filesystem::create_directory(denied);
    std::filesystem::permissions(denied, none);
    try {
        Case(root / "inaccessible", Filename(denied), {}, recentFile);
    } catch (...) {
        std::filesystem::permissions(denied, owner_all);
        throw;
    }
    std::filesystem::permissions(denied, owner_all);
}
#endif
class DefaultDirectoryFixture {
public:
    bool Start() {
        wxTheApp->SetExitOnFrameDelete(false);
        if (wxTheApp->argc > 1 && wxString(wxTheApp->argv[1]) == "--configuration") {
            if (wxTheApp->argc != 3 && wxTheApp->argc != 4) return false;
            settings_ = wxTheApp->argc == 4 ? std::make_unique<SettingsStore>(wxTheApp->argv[3])
                                            : std::make_unique<SettingsStore>();
            AppLocalization::Initialize(settings_->values.uiLanguage);
        } else {
            language_ = wxTheApp->argc > 1 ? std::stoi(wxString(wxTheApp->argv[1]).ToStdString()) : 1033;
            AppLocalization::Initialize(static_cast<uint16_t>(language_));
        }
        wxTheApp->CallAfter([this] { Execute(); });
        return true;
    }
    int Run() const {
        wxTheApp->OnRun();
        return result_;
    }

private:
    void Execute() noexcept {
        try {
            if (wxTheApp->argc > 1 && wxString(wxTheApp->argv[1]) == "--configuration") {
                auto& settings = *settings_;
                auto frame = std::make_unique<EditorFrame>(&settings);
                frame->Show();
                RequireLanguage(*frame, settings.values.uiLanguage);
                CancelAll(frame.get(), wxTheApp->argv[2]);
                Require(settings.Save(true) && settings.Save(false), "configuration modes save settings");
            } else {
                const auto language = language_;
                const auto root = TestFiles::TemporaryDirectory("default-directory");
                const auto preferred = root / u8"默认 目錄";
                const auto recent = root / "recent";
                std::filesystem::create_directories(preferred);
                std::filesystem::create_directory(recent);
                const auto recentFile = recent / "recent.txt";
                TestFiles::WriteBytes(recentFile, "recent sentinel");
                if (language == 1033) {
                    Case(root / "absolute", Filename(preferred), Filename(preferred), recentFile);
                    wxSetEnv("WXNOTEPAD_DIR_362", Filename(preferred));
                    Case(root / "environment", "%WXNOTEPAD_DIR_362%", Filename(preferred), recentFile);
                    Case(root / "empty", "", Filename(recent), recentFile);
                    Case(root / "caller", "", wxGetCwd());
#ifndef __WXMSW__
                    std::filesystem::create_directory(preferred / "child");
                    std::filesystem::create_directory_symlink(preferred / "child", root / "alias");
                    Case(root / "linked", Filename(root / "alias" / ".." / "."), Filename(preferred), recentFile);
                    const auto nativePosix = root / R"(native\directory)";
                    std::filesystem::create_directory(nativePosix);
                    Case(root / "native-posix", Filename(nativePosix), Filename(nativePosix), recentFile);
                    Case(root / "native-environment", "$WXNOTEPAD_DIR_362", Filename(preferred), recentFile);
                    const auto literal = root / "literal-$WXNOTEPAD_CHILD";
                    std::filesystem::create_directory(literal);
                    std::filesystem::create_directory(root / "literal-expanded");
                    wxSetEnv("WXNOTEPAD_CHILD", "expanded");
                    wxSetEnv("WXNOTEPAD_PARENT", Filename(literal));
                    Case(root / "literal-environment", "%WXNOTEPAD_PARENT%", Filename(literal), recentFile);
                    wxUnsetEnv("WXNOTEPAD_PARENT");
                    wxUnsetEnv("WXNOTEPAD_CHILD");
                    Case(root / "windows-drive", R"(C:\unmapped\directory)", Filename(recent), recentFile);
                    Case(root / "windows-unc", R"(\\server\share)", Filename(recent), recentFile);
#endif
                    // No application-defined lower-priority directory is asserted
                    // for native unavailable-path fallback. Observe and cancel it.
                    Case(root / "missing", Filename(root / "absent"), {}, recentFile);
                    const auto notDirectory = root / "not-directory.txt";
                    TestFiles::WriteBytes(notDirectory, "file sentinel");
                    Case(root / "not-directory", Filename(notDirectory), {}, recentFile);
                    wxUnsetEnv("WXNOTEPAD_UNKNOWN_362");
                    Case(root / "unknown", "%WXNOTEPAD_UNKNOWN_362%/absent", {}, recentFile);
#ifndef __WXMSW__
                    InaccessibleDirectory(root, recentFile);
#endif
                    Require(TestFiles::Bytes(recentFile) == "recent sentinel" &&
                                TestFiles::Bytes(notDirectory) == "file sentinel",
                            "native fallbacks and cancellation retain independent existing bytes");
                }
                Workflow(root, preferred, language);
            }
            result_ = 0;
            std::puts("PASS: original DefaultDirectory native priorities, selection, cancellation and load-only saves");
        } catch (const std::exception& error) {
            DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
        }
        wxTheApp->ExitMainLoop();
    }
    int result_ = 1;
    int language_ = 1033;
    std::unique_ptr<SettingsStore> settings_;
};
} // namespace
WXNOTEPAD_NATIVE_FIXTURE(DefaultDirectoryFixture);
