#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include "editor_test_helpers.h"
#include "file_helpers.h"
#include "settings/settings_store.h"
#include "app/localization.h"
#include "status_helpers.h"
#include "native_key_helpers.h"
#include "native_dialog_helpers.h"
#include "encoding_dialog_helpers.h"
#include <wx/wx.h>
#include <wx/treectrl.h>
#include <wx/listbox.h>
#include <wx/statusbr.h>
#include <array>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
struct Codec {
    int page;
    const char* label;
    const char* sourceLabel;
    const char* identifier;
    std::string bytes, text;
    const char* group = nullptr;
};
#if defined(EBCDIC_CODECS)
const std::array<Codec, 6> codecs = {{
    {37, "US-Canada (IBM037)", "EBCDIC (US-Canada)", "ebcdic-cp-us", "\xc1\x9f", "A¤", "IBM EBCDIC"},
    {1140, "US-Canada + Euro Symbol (IBM1140)", "EBCDIC (US-Canada Euro)", "x-ebcdic-cp-us-euro", "\xc1\x9f", "A€",
     "IBM EBCDIC"},
    {500, "International (IBM500)", "EBCDIC (Intl.)", "x-ebcdic-international", "\xc1\x9f", "A¤", "IBM EBCDIC"},
    {870, "Latin-2 (IBM870)", "EBCDIC (Latin-2)", "CP870", "\xc1\x9f", "A¤", "IBM EBCDIC"},
    {875, "Greek Modern (CP875)", "EBCDIC (Greek)", "x-EBCDIC-GreekModern", "\xc1\x9f", "Aμ", "IBM EBCDIC"},
    {1026, "Turkish (Latin-5) (IBM1026)", "EBCDIC (Latin-5)", "CP1026", "\xc1\x9f", "A¤", "IBM EBCDIC"},
}};
const std::string encodedCrLf = "\x0d\x25";
#elif defined(ISO_KOI8_CODECS)
#include "iso_koi8_encoding_cases.h"
#elif defined(MAC_SINGLE_BYTE_CODECS)
#include "mac_single_byte_encoding_cases.h"
#elif defined(MAC_CJK_CODECS)
#include "mac_cjk_encoding_cases.h"
#elif defined(OEM_DOS_CODECS)
const std::array<Codec, 16> codecs = {{
    {850, "OEM Latin-1 (DOS-850)", "DOS-850", "IBM850", "\x80\x82", "Çé", "Western European"},
    {858, "OEM Latin-1 + Euro Symbol (DOS-858)", "DOS-858", "IBM858", "\x80\x82", "Çé", "Western European"},
    {852, "OEM Latin-2 (DOS-852)", "DOS-852", "IBM852", "\x80\x82", "Çé", "Central and Eastern European"},
    {720, "Transparent ASMO (DOS-720)", "DOS-720", "DOS-720", "\xa0\xa1", "بة", "Arabic"},
    {864, "OEM Arabic (DOS-864)", "OEM Arabic", "IBM864", "\xc7\xc8", "ﺍﺑ", "Arabic"},
    {775, "OEM Baltic (DOS-775)", "DOS-775", "IBM775", "\x80\x82", "Ćé", "Baltic and Northern European"},
    {855, "OEM Cyrillic (primarily Russian) (IBM855)", "OEM Cyrillic", "IBM855", "\x80\x82", "ђѓ", "Cyrillic"},
    {866, "OEM Russian (DOS-866)", "DOS-866", "CP866", "\x80\x82", "АВ", "Cyrillic"},
    {863, "OEM French Canadian (DOS-863)", "DOS-863", "IBM863", "\x80\x82", "Çé", "Western European"},
    {737, "OEM Greek (DOS-737)", "DOS-737", "IBM737", "\x80\x82", "ΑΓ", "Greek"},
    {869, "OEM Modern Greek (DOS-869)", "DOS-869", "IBM869", "\x86\x9b", "Άά", "Greek"},
    {862, "OEM Hebrew (DOS-862)", "DOS-862", "DOS-862", "\x80\x82", "אג", "Hebrew"},
    {861, "OEM Icelandic (DOS-861)", "DOS-861", "IBM861", "\x80\x82", "Çé", "Baltic and Northern European"},
    {865, "OEM Nordic (DOS-865)", "DOS-865", "IBM865", "\x80\x82", "Çé", "Baltic and Northern European"},
    {860, "OEM Portuguese (DOS-860)", "DOS-860", "IBM860", "\x80\x82", "Çé", "Western European"},
    {857, "OEM Turkish (DOS-857)", "DOS-857", "IBM857", "\x80\x82", "Çé", "Turkish"},
}};
#elif defined(REMAINING_WINDOWS_CODECS)
const std::array<Codec, 7> codecs = {{
    {1253, "Windows-1253", "Windows-1253", "Windows-1253", "\xc1\xe1", "Αα", "Greek"},
    {1254, "Windows-1254", "Windows-1254", "Windows-1254", "\xd0\xfd", "Ğı", "Turkish"},
    {1255, "Windows-1255", "Windows-1255", "Windows-1255", "\xe0\xfa", "את", "Hebrew"},
    {1256, "Windows-1256", "Windows-1256", "Windows-1256", "\xc7\xe1", "ال", "Arabic"},
    {1257, "ANSI Baltic (Windows-1257)", "Windows-1257", "Windows-1257", "\xc0\xe0", "Ąą",
     "Baltic and Northern European"},
    {1258, "Vietnamese (Windows-1258)", "Windows-1258", "Windows-1258", "\xd5\xf5", "Ơơ", "Southeast Asia"},
    {874, "Thai (TIS-620, Windows-874, ISO 8859-11)", "TIS-620", "Windows-874", "\xa1\xa2", "กข", "Southeast Asia"},
}};
#else
const std::array<Codec, 4> codecs = {{
    {1250, "Latin-2 (Windows-1250)", "Windows-1250", "Windows-1250", "\x8a\xe8", "Šč"},
    {1251, "Windows-1251", "Windows-1251", "Windows-1251", "\xcf\xf0", "Пр"},
    {28591, "Latin-1 (ISO 8859-1)", "ISO 8859-1", "ISO-8859-1", "\x80\xa3", "\u0080£"},
    {28605, "Latin-9 (ISO 8859-15)", "ISO 8859-15", "ISO-8859-15", "\xa4\xbc", "€Œ"},
}};
#endif
#ifndef EBCDIC_CODECS
const std::string encodedCrLf = "\r\n";
#endif
void Command(EditorFrame* frame, const wxString& menu, const wxString& label) {
    const int id = frame->GetMenuBar()->FindMenuItem(menu, label);
    Require(id != wxNOT_FOUND, "original encoding menu command exists");
    wxCommandEvent command(wxEVT_MENU, id);
    frame->GetEventHandler()->ProcessEvent(command);
}
class Picker final : public wxTimer {
public:
    wxString selected;
    wxString initial;
    wxString expectedGroup;
    bool source = false;
    bool cancel = false;
    bool found = false;
    bool defaults = false;
    int shown = 0;
    explicit Picker(const wxString& label, bool reload = false) : selected(label), source(reload) { Start(30); }
    void Notify() override {
        for (auto* window : wxTopLevelWindows) {
            auto* dialog = wxDynamicCast(window, wxDialog);
            if (!dialog || !dialog->IsModal()) continue;
            if (defaults && dialog->GetTitle() == wxGetTranslation("Default Encoding")) {
                HandleDefaultDialog(dialog);
                continue;
            }
            if (dialog->GetTitle() != wxGetTranslation(source ? "Reload With Encoding" : "Select Encoding")) continue;
            ++shown;
            if (source)
                SelectSource(dialog);
            else
                SelectDestination(dialog);
            wxCommandEvent response(wxEVT_BUTTON, found && !cancel ? wxID_OK : wxID_CANCEL);
            dialog->GetEventHandler()->ProcessEvent(response);
            return;
        }
    }

private:
    void HandleDefaultDialog(wxDialog* dialog) {
        if (!shown) {
            auto* choose = dialog->FindWindowByName("Choose default encoding", dialog);
            if (!choose) return;
            ++shown;
            wxTheApp->CallAfter([choose] {
                wxCommandEvent click(wxEVT_BUTTON, choose->GetId());
                choose->GetEventHandler()->ProcessEvent(click);
            });
        } else if (shown == 2) {
            wxCommandEvent accept(wxEVT_BUTTON, wxID_OK);
            dialog->GetEventHandler()->ProcessEvent(accept);
        }
    }
    void SelectSource(wxDialog* dialog) {
        auto* list = wxDynamicCast(dialog->FindWindowByName("Source encoding", dialog), wxListBox);
        if (!list) return;
        if (list->GetSelection() != wxNOT_FOUND) initial = list->GetStringSelection();
        const int index = list->FindString(selected);
        if (index != wxNOT_FOUND) {
            list->SetSelection(index);
            found = true;
        }
    }
    void SelectDestination(wxDialog* dialog) {
        auto* tree = wxDynamicCast(dialog->FindWindowByName(defaults ? "Default encoding" : "Current encoding", dialog),
                                   wxTreeCtrl);
        if (!tree) return;
        initial = tree->GetItemText(tree->GetSelection());
        found = NativeDialogs::SelectTreeLabel(*tree, selected);
        if (found && !expectedGroup.empty())
            Require(tree->GetItemText(tree->GetItemParent(tree->GetSelection())) == expectedGroup,
                    "current/default picker retains the original encoding category");
#ifdef EBCDIC_CODECS
        if (found && expectedGroup == wxGetTranslation("IBM EBCDIC")) {
            const auto group = tree->GetItemParent(tree->GetSelection());
            Require(!tree->GetNextSibling(group).IsOk(), "original IBM EBCDIC category remains last");
            wxTreeItemIdValue cookie;
            auto child = tree->GetFirstChild(group, cookie);
            for (const auto& codec : codecs) {
                Require(child.IsOk() && tree->GetItemText(child) == wxGetTranslation(codec.label),
                        "EBCDIC category retains the original six-entry order");
                child = tree->GetNextChild(group, cookie);
            }
            Require(!child.IsOk(), "EBCDIC category has exactly the six original entries");
        }
#endif
    }
};
void OriginalBytes(EditorFrame* frame) {
    const std::filesystem::path fixtures(SINGLE_BYTE_FIXTURES);
    for (const auto& codec : codecs) {
        const int page = codec.page;
        const auto choice = DefaultEncodingChoice(page);
        Require(choice.has_value(), "original numeric default resolves to a delivered single-byte encoding");
        const auto path = TestFiles::TemporaryDirectory("single-byte-" + std::to_string(page) + ".txt");
#ifdef EBCDIC_CODECS
        const auto boundaries = TestFiles::Bytes(fixtures / ("cp" + std::to_string(page) + ".controls.utf8"));
        const auto boundaryBytes = codec.bytes + TestFiles::Bytes(fixtures / "controls.bin") + codec.bytes;
#else
        const std::string boundaries("A\0\r\n", 4);
        const auto boundaryBytes = codec.bytes + boundaries + codec.bytes;
#endif
        TestFiles::WriteBytes(path, boundaryBytes);
        Require(frame->Open(TestFiles::Filename(path), choice->encoding).status == OpenStatus::Opened &&
                    TestEditor::Text(frame) == codec.text + boundaries + codec.text,
                "explicit single-byte load preserves terminal and repeated repertoire around NUL and CRLF");
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == boundaryBytes,
                "actual Save preserves independent single-byte boundary bytes including NUL and CRLF");
#ifdef MAC_CJK_CODECS
        TestFiles::WriteBytes(path, TestFiles::Bytes(fixtures / "all-single-pairs.bin"));
#else
        TestFiles::WriteBytes(path, TestFiles::Bytes(fixtures / "all256.bin"));
#endif
        const auto prefix = "cp" + std::to_string(page);
        Require(frame->Open(TestFiles::Filename(path), choice->encoding).status == OpenStatus::Opened &&
                    TestEditor::Text(frame) == TestFiles::Bytes(fixtures / (prefix + ".utf8")) &&
                    frame->DocumentEncoding() == choice->encoding && !frame->DocumentIsModified(),
                "explicit file load matches independent original all-256 Unicode including C1 and undefined bytes");
        Require(frame->Save().status == SaveStatus::Saved &&
                    TestFiles::Bytes(path) == TestFiles::Bytes(fixtures / (prefix + ".saved.bin")),
                "actual Save matches independent original all-256 reverse mapping");
#if defined(MAC_SINGLE_BYTE_CODECS) || defined(MAC_CJK_CODECS)
        TestFiles::WriteBytes(path, TestFiles::Bytes(fixtures / (prefix + ".controls.bin")));
        Require(frame->Open(TestFiles::Filename(path), choice->encoding).status == OpenStatus::Opened &&
                    TestEditor::Text(frame) == TestFiles::Bytes(fixtures / (prefix + ".controls.utf8")),
                "NUL and mixed CRLF/LF/CR load match independent original editor observations");
        Require(frame->Save().status == SaveStatus::Saved &&
                    TestFiles::Bytes(path) == TestFiles::Bytes(fixtures / (prefix + ".controls.saved.bin")),
                "NUL and mixed CRLF/LF/CR Save matches independent original disk bytes");
#endif
    }
}
#ifdef EBCDIC_CODECS
void EBCDICCandidates(EditorFrame* frame) {
    const std::filesystem::path fixtures(SINGLE_BYTE_FIXTURES);
    const auto path = TestFiles::TemporaryDirectory("ebcdic-candidates.txt");
    for (const auto& codec : codecs) {
        SettingsStore configured;
        configured.values.warnLineEndings = false;
        configured.values.fileWatching.mode = FileWatchingMode::None;
        configured.values.encoding.defaultEncoding = codec.page;
        auto* candidate = new EditorFrame(&configured);
        const auto prefix = "cp" + std::to_string(codec.page);
        TestFiles::WriteBytes(path, TestFiles::Bytes(fixtures / (prefix + ".default.bin")));
        Require(candidate->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                    candidate->DocumentEncoding() == DefaultEncodingChoice(codec.page)->encoding &&
                    TestEditor::Text(candidate) == TestFiles::Bytes(fixtures / (prefix + ".default.utf8")) &&
                    candidate->Save().status == SaveStatus::Saved &&
                    TestFiles::Bytes(path) == TestFiles::Bytes(fixtures / (prefix + ".default.saved.bin")),
                "strict configured EBCDIC default accepts original all-byte input and saves exact original bytes");
        candidate->Destroy();
        wxYield();
        TestFiles::WriteBytes(path, TestFiles::Bytes(fixtures / (prefix + ".declaration.bin")));
        Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                    frame->DocumentEncoding() == DefaultEncodingChoice(codec.page)->encoding &&
                    TestEditor::Text(frame) == TestFiles::Bytes(fixtures / (prefix + ".declaration.utf8")) &&
                    frame->Save().status == SaveStatus::Saved &&
                    TestFiles::Bytes(path) == TestFiles::Bytes(fixtures / (prefix + ".declaration.saved.bin")),
                "strict declared EBCDIC source includes undefined bytes and transforms the ASCII declaration header");
    }
}
void EBCDICLineEndings(EditorFrame* frame) {
    const std::filesystem::path fixtures(SINGLE_BYTE_FIXTURES);
    const auto path = TestFiles::TemporaryDirectory("ebcdic-controls.txt");
    for (const auto& codec : codecs) {
        TestFiles::WriteBytes(path, TestFiles::Bytes(fixtures / "controls.bin"));
        const auto prefix = "cp" + std::to_string(codec.page);
        Require(frame->Open(TestFiles::Filename(path), DefaultEncodingChoice(codec.page)->encoding).status ==
                        OpenStatus::Opened &&
                    TestEditor::Text(frame) == TestFiles::Bytes(fixtures / (prefix + ".controls.utf8")),
                "EBCDIC NUL, TAB, space, CRLF, LF, CR, NEL and byte 0A match the original editor buffer");
        Command(frame, wxGetTranslation("&File"), wxGetTranslation("&Unix/macOS (LF)"));
        Require(TestEditor::Text(frame) == TestFiles::Bytes(fixtures / (prefix + ".lf.utf8")) &&
                    frame->Save().status == SaveStatus::Saved &&
                    TestFiles::Bytes(path) == TestFiles::Bytes(fixtures / (prefix + ".lf.saved.bin")),
                "newline conversion edits decoded CR/LF and saves EBCDIC bytes without changing NEL or byte 0A");
        frame->Editor()->Send(Scintilla::Message::Undo);
        Require(TestEditor::Text(frame) == TestFiles::Bytes(fixtures / (prefix + ".controls.utf8")) &&
                    frame->DocumentIsModified() && frame->Editor()->Send(Scintilla::Message::CanRedo),
                "EBCDIC newline conversion retains Undo, Redo and the saved-point distinction");
        frame->Editor()->Send(Scintilla::Message::Redo);
        Require(!frame->DocumentIsModified() &&
                    TestEditor::Text(frame) == TestFiles::Bytes(fixtures / (prefix + ".lf.utf8")),
                "Redo restores the converted EBCDIC document to its save point");
    }
}
#endif
void Pickers(EditorFrame* frame, SettingsStore& settings, bool native) {
    using enum Scintilla::Message;
    const auto path = TestFiles::TemporaryDirectory("single-byte-picker.txt");
    for (const auto& codec : codecs) {
        const auto encoding = DefaultEncodingChoice(codec.page)->encoding;
        TestFiles::WriteBytes(path, codec.text + "\r\n");
        Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
                "picker opens independent UTF-8 source");
        TestEditor::Append(frame, "x");
        frame->Editor()->Send(Undo);
        frame->Editor()->Send(SetSel, 0, codec.text.size());
        {
            Picker driver(wxGetTranslation(codec.label));
            if (codec.group) driver.expectedGroup = wxGetTranslation(codec.group);
            if (native)
                NativeKeys::Shortcut(frame, WXK_F9, false);
            else
                Command(frame, wxGetTranslation("&File"), wxGetTranslation("&More...\tF9"));
            driver.Stop();
            Require(driver.shown == 1 && driver.found && frame->DocumentEncoding() == encoding &&
                        TestEditor::Text(frame) == codec.text + "\r\n" && frame->Editor()->Send(CanRedo) &&
                        frame->Editor()->Send(GetCurrentPos) == static_cast<intptr_t>(codec.text.size()) &&
                        StatusMetadata(frame).Contains(codec.sourceLabel) && frame->DocumentIsModified(),
                    "F9 includes original codec and preserves text, selection, Redo, file bytes and status");
            Require(TestFiles::Bytes(path) == codec.text + "\r\n", "F9 selection does not write disk");
        }
        {
            Picker driver("UTF-8");
            driver.cancel = true;
            Command(frame, wxGetTranslation("&File"), wxGetTranslation("&More...\tF9"));
            driver.Stop();
            Require(driver.initial == wxGetTranslation(codec.label) && frame->DocumentEncoding() == encoding &&
                        frame->Editor()->Send(CanRedo),
                    "cancelled current picker retains identity and Redo");
        }
        Command(frame, wxGetTranslation("&Edit"), wxGetTranslation("&Encoding Identifier\tCtrl+F8"));
        Require(TestEditor::Text(frame) == std::string(codec.identifier) + "\r\n",
                "identifier insertion uses exact original catalog parse name");
        frame->Editor()->Send(Undo);
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == codec.bytes + encodedCrLf,
                "selected current codec saves real original bytes");
        {
            const auto undo = frame->Editor()->Send(CanUndo);
            const auto redo = frame->Editor()->Send(CanRedo);
            const auto actions = frame->Editor()->Send(GetUndoActions);
            const auto anchor = frame->Editor()->Send(GetAnchor);
            const auto caret = frame->Editor()->Send(GetCurrentPos);
            const auto top = frame->Editor()->Send(GetFirstVisibleLine);
            Require(!undo && redo, "undoing the fixture's only insertion leaves Redo available before cancellation");
            Picker driver(codec.sourceLabel, true);
            driver.cancel = true;
            Require(frame->ReloadWithEncoding().status == OpenStatus::Cancelled, "F8 cancellation is explicit");
            driver.Stop();
            Require(
                driver.found && frame->DocumentEncoding() == encoding && !frame->DocumentIsModified() &&
                    TestEditor::Text(frame) == codec.text + "\r\n" && frame->Editor()->Send(CanUndo) == undo &&
                    frame->Editor()->Send(CanRedo) == redo && frame->Editor()->Send(GetUndoActions) == actions &&
                    frame->Editor()->Send(GetAnchor) == anchor && frame->Editor()->Send(GetCurrentPos) == caret &&
                    frame->Editor()->Send(GetFirstVisibleLine) == top &&
                    frame->DocumentPath() == TestFiles::Filename(path) &&
                    TestFiles::Bytes(path) == codec.bytes + encodedCrLf,
                "cancelled source picker retains text, identity, disk, save point, history, selection and viewport");
        }
        TestFiles::WriteBytes(path, "before");
        Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
                "source reload begins with different source identity");
        TestFiles::WriteBytes(path, codec.bytes);
        {
            Picker driver(codec.sourceLabel, true);
            if (native)
                NativeKeys::Shortcut(frame, WXK_F8, false);
            else
                Require(frame->ReloadWithEncoding().status == OpenStatus::Opened, "F8 source reload opens");
            driver.Stop();
            Require(driver.shown == 1 && driver.found && driver.initial == "UTF-8" &&
                        frame->DocumentEncoding() == encoding && TestEditor::Text(frame) == codec.text &&
                        !frame->DocumentIsModified() && !frame->Editor()->Send(CanUndo),
                    "F8 reloads actual source bytes with separate load intent and resets source save point");
        }
        {
            Picker driver(wxGetTranslation(codec.label));
            if (codec.group) driver.expectedGroup = wxGetTranslation(codec.group);
            driver.defaults = true;
            Command(frame, wxGetTranslation("&File"), wxGetTranslation("&Default..."));
            driver.Stop();
            Require(driver.found && driver.shown == 2 && settings.values.encoding.defaultEncoding == codec.page,
                    "nested Default Encoding picker retains original numeric persisted identity");
        }
    }
}
void Saves(EditorFrame* frame) {
    using enum Scintilla::Message;
    const auto fixtures = std::filesystem::path(SINGLE_BYTE_FIXTURES);
    const std::string rich = "A€∞Ā中😀\ue000\r\n";
    for (const auto& codec : codecs) {
        const auto encoding = DefaultEncodingChoice(codec.page)->encoding;
        const auto source = TestFiles::TemporaryDirectory("single-byte-loss-" + std::to_string(codec.page) + ".txt");
        const auto copy = TestFiles::TemporaryDirectory("single-byte-copy-" + std::to_string(codec.page) + ".txt");
        const auto cancelled =
            TestFiles::TemporaryDirectory("single-byte-cancel-" + std::to_string(codec.page) + ".txt");
        const auto renamed =
            TestFiles::TemporaryDirectory("single-byte-renamed-" + std::to_string(codec.page) + ".txt");
        TestFiles::WriteBytes(source, "unchanged");
        Require(frame->Open(TestFiles::Filename(source), FileEncoding::Utf8).status == OpenStatus::Opened,
                "loss fixture opens original independent source bytes");
        frame->Editor()->Send(SelectAll);
        frame->Editor()->Send(ReplaceSel, 0, reinterpret_cast<intptr_t>(rich.c_str()));
        TestEditor::Append(frame, "x");
        frame->Editor()->Send(Undo);
        frame->Editor()->Send(SetSel, rich.size(), 1);
        Require(frame->SelectEncoding(EncodingChoice(encoding)), "rich Unicode selects explicit legacy destination");
        const auto actions = frame->Editor()->Send(GetUndoActions);
        const auto anchor = frame->Editor()->Send(GetAnchor);
        const auto caret = frame->Editor()->Send(GetCurrentPos);
        const auto top = frame->Editor()->Send(GetFirstVisibleLine);
        const auto retained = [&] {
            return TestEditor::Text(frame) == rich && frame->DocumentEncoding() == encoding &&
                   frame->DocumentPath() == TestFiles::Filename(source) && frame->DocumentIsModified() &&
                   frame->Editor()->Send(CanUndo) && frame->Editor()->Send(CanRedo) &&
                   frame->Editor()->Send(GetUndoActions) == actions && frame->Editor()->Send(GetAnchor) == anchor &&
                   frame->Editor()->Send(GetCurrentPos) == caret && frame->Editor()->Send(GetFirstVisibleLine) == top &&
                   TestFiles::Bytes(source) == "unchanged";
        };
        {
            EncodingDialogs::LossPrompt driver;
            const auto result = frame->Save();
            driver.Stop();
            Require(driver.shown == 1 && result.status == SaveStatus::Cancelled && retained(),
                    "native loss Cancel preserves text, disk, source/current identity, save point, view and Undo/Redo");
        }
        Require(frame->SaveCopy(TestFiles::Filename(cancelled), [] { return EncodingLossChoice::Cancel; }).status ==
                        SaveStatus::Cancelled &&
                    TestFiles::Bytes(cancelled).empty() && retained(),
                "cancelled Save Copy retains original new-empty-destination reservation and complete live state");
        const auto accept = [] { return EncodingLossChoice::Replace; };
        const auto expected = TestFiles::Bytes(fixtures / ("cp" + std::to_string(codec.page) + ".loss.bin"));
        Require(frame->SaveCopy(TestFiles::Filename(copy), accept).status == SaveStatus::Saved &&
                    TestFiles::Bytes(copy) == expected && retained(),
                "accepted Save Copy writes independent original no-best-fit substitution bytes without live changes");
        Require(frame->SaveAs(TestFiles::Filename(TestFiles::TemporaryDirectory()), accept).status ==
                        SaveStatus::Failed &&
                    retained(),
                "failed transactional Save As preserves source bytes and complete rich document state");
        {
            EncodingDialogs::LossPrompt driver;
            driver.accept = true;
            const auto result = frame->SaveAs(TestFiles::Filename(renamed));
            driver.Stop();
            Require(driver.shown == 1 && result.status == SaveStatus::Saved && TestFiles::Bytes(renamed) == expected &&
                        TestEditor::Text(frame) == rich && frame->DocumentPath() == TestFiles::Filename(renamed) &&
                        !frame->DocumentIsModified() && frame->DocumentEncoding() == encoding &&
                        frame->Editor()->Send(CanUndo) && frame->Editor()->Send(CanRedo),
                    "native loss acceptance saves original placeholders while retaining rich text and Undo/Redo");
        }
        Require(frame->Save(accept, SaveTimeMode::Original).status == SaveStatus::Saved &&
                    TestFiles::Bytes(renamed) == expected,
                "Save with Original Time retains selected codec and exact substitution bytes");
        Require(frame->NewDocument(), "saved rich fixture closes");
        frame->SelectEncoding(EncodingChoice(encoding));
        const auto empty = TestFiles::TemporaryDirectory("single-byte-empty-" + std::to_string(codec.page) + ".txt");
        Require(frame->SaveFirst(TestFiles::Filename(empty)).status == SaveStatus::Saved &&
                    TestFiles::Bytes(empty).empty() && frame->DocumentEncoding() == encoding,
                "empty first Save preserves explicit legacy identity without signature bytes");
        const std::string controls("A\0B\r\nC\nD\r", 9);
#ifdef EBCDIC_CODECS
        const std::string controlBytes("\xc1\0\xc2\x0d\x25\xc3\x25\xc4\x0d", 9);
#else
        const auto& controlBytes = controls;
#endif
        TestEditor::Append(frame, controls + codec.text);
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(empty) == controlBytes + codec.bytes,
                "ASCII, NUL, mixed EOL and representative repertoire use the same actual Save codec");
    }
    std::puts("PASS: native loss Cancel/accept, original bytes, Save variants, empty/ASCII/NUL/mixed EOL and history");
}
#if defined(ISO_KOI8_CODECS) || defined(MAC_SINGLE_BYTE_CODECS)
void OriginalDeclarations() {
    const std::filesystem::path fixtures(SINGLE_BYTE_FIXTURES);
    SettingsStore configured;
    configured.values.warnLineEndings = false;
    configured.values.fileWatching.mode = FileWatchingMode::None;
    configured.values.encoding.defaultEncoding = 1252;
    auto* frame = new EditorFrame(&configured);
    const auto path = TestFiles::TemporaryDirectory("iso-original-declarations.txt");
#ifdef MAC_SINGLE_BYTE_CODECS
    for (const auto& codec : codecs) {
        const auto page = codec.page;
#else
    for (const auto page : {28592, 28593, 28594, 28595, 28596, 28597, 28598, 28599, 28603, 38598, 20866, 21866}) {
#endif
        const auto prefix = "cp" + std::to_string(page) + ".declaration";
        TestFiles::WriteBytes(path, TestFiles::Bytes(fixtures / (prefix + ".bin")));
        Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                    TestEditor::Text(frame) == TestFiles::Bytes(fixtures / (prefix + ".utf8")),
                "declared ISO repertoire and invalid bytes follow independently captured original CP1252-default load");
        Require(frame->Save().status == SaveStatus::Saved &&
                    TestFiles::Bytes(path) == TestFiles::Bytes(fixtures / (prefix + ".saved.bin")),
                "declared and fallback encodings save independently captured original disk bytes");
    }
    frame->Destroy();
    wxYield();
}
#endif
void Detection(EditorFrame* frame) {
    const auto path = TestFiles::TemporaryDirectory("single-byte-detection.txt");
#if defined(EBCDIC_CODECS)
    const std::array<std::vector<const char*>, 6> aliases = {{
        {"ebcdic-cp-us", "ebcdiccpus", "ebcdiccpca", "ebcdiccpwt", "ebcdiccpnl", "ibm037", "cp037"},
        {"x-ebcdic-cp-us-euro", "xebcdiccpuseuro", "ibm1140"},
        {"x-ebcdic-international", "xebcdicinternational", "ibm500", "cp500"},
        {"CP870", "cp870", "ebcdiccproece", "ebcdiccpyu", "csibm870", "ibm870"},
        {"x-EBCDIC-GreekModern", "xebcdicgreekmodern", "cp875"},
        {"CP1026", "cp1026", "csibm1026", "ibm1026"},
    }};
#elif defined(ISO_KOI8_CODECS)
    const auto& aliases = isoAliases;
#elif defined(MAC_SINGLE_BYTE_CODECS)
    const auto& aliases = macAliases;
#elif defined(MAC_CJK_CODECS)
    const auto& aliases = macCjkAliases;
#elif defined(OEM_DOS_CODECS)
    const std::array<std::vector<const char*>, 16> aliases = {{
        {"IBM850", "ibm850", "cp850"},
        {"IBM858", "ibm858", "ibm00858", "cp858"},
        {"IBM852", "ibm852", "cp852"},
        {"DOS-720", "dos720", "cp720"},
        {"IBM864", "ibm864", "cp864"},
        {"IBM775", "ibm775", "cp775"},
        {"IBM855", "ibm855", "cp855"},
        {"CP866", "cp866", "ibm866"},
        {"IBM863", "ibm863", "cp863"},
        {"IBM737", "ibm737", "cp737"},
        {"IBM869", "ibm869", "cp869"},
        {"DOS-862", "dos862", "cp862"},
        {"IBM861", "ibm861", "cp861"},
        {"IBM865", "ibm865", "cp865"},
        {"IBM860", "ibm860", "cp860"},
        {"IBM857", "ibm857", "cp857"},
    }};
#elif defined(REMAINING_WINDOWS_CODECS)
    const std::array<std::vector<const char*>, 7> aliases = {{
        {"Windows-1253", "windows1253", "cp1253"},
        {"Windows-1254", "windows1254", "cp1254"},
        {"Windows-1255", "windows1255", "cp1255"},
        {"Windows-1256", "windows1256", "cp1256"},
        {"Windows-1257", "windows1257", "cp1257"},
        {"Windows-1258", "windows1258", "cp1258"},
        {"Windows-874", "windows874", "dos874", "cp874", "iso885911", "tis620", "isoir166", "thai"},
    }};
#else
    const std::array<std::vector<const char*>, 4> aliases = {{
        {"Windows-1250", "windows1250", "xcp1250", "cp1250"},
        {"Windows-1251", "windows1251", "xcp1251", "cp1251"},
        {"ISO-8859-1", "iso88591", "cp819", "latin1", "ibm819", "isoir100", "l1", "latin"},
        {"ISO-8859-15", "iso885915", "latin9", "l9"},
    }};
#endif
    for (size_t index = 0; index < codecs.size(); ++index) {
        const auto& codec = codecs[index];
        const auto choice = DefaultEncodingChoice(codec.page);
        Require(choice && !choice->systemDefault && !choice->systemOem && EncodingSetting(*choice) == codec.page,
                "explicit original numeric identity remains distinct from native ANSI/OEM");
        for (const auto* alias : aliases[index]) {
            const auto explicitSource = MatchSourceEncoding(alias);
            TestFiles::WriteBytes(path, codec.bytes);
            Require(explicitSource.encoding == choice->encoding &&
                        frame->Open(TestFiles::Filename(path), explicitSource.encoding).status == OpenStatus::Opened &&
                        TestEditor::Text(frame) == codec.text && frame->DocumentEncoding() == choice->encoding,
                    "every original command-line alias selects the explicit codec, including ISO latin1");
            const std::string prefix = std::string("# coding: ") + alias + "\n";
            TestFiles::WriteBytes(path, prefix + codec.bytes);
#ifdef ISO_KOI8_CODECS
            const auto declaredEncoding = codec.page == 28599 ? FileEncoding::Windows1254 : choice->encoding;
#else
            const auto declaredEncoding = codec.page == 28591 ? FileEncoding::Windows1252 : choice->encoding;
#endif
#ifdef EBCDIC_CODECS
            const auto captured = TestFiles::Bytes(std::filesystem::path(SINGLE_BYTE_FIXTURES) /
                                                   ("cp" + std::to_string(codec.page) + ".utf8"));
            const auto mapping = wxString::FromUTF8(captured.data(), captured.size());
            wxString decodedDeclaration;
            for (const unsigned char byte : prefix + codec.bytes)
                decodedDeclaration += mapping[byte];
            const auto expectedDeclaration = decodedDeclaration.utf8_string();
#else
            const auto declaredText = codec.page == 28591 ? std::string("€£") : codec.text;
            const auto expectedDeclaration = prefix + declaredText;
#endif
            Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                        frame->DocumentEncoding() == declaredEncoding && TestEditor::Text(frame) == expectedDeclaration,
                    "declaration aliases decode real bytes and preserve original ISO-8859-1 to CP1252 rewrite");
            TestFiles::WriteBytes(path, prefix + codec.text);
            Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                        frame->DocumentEncoding() == FileEncoding::Utf8 &&
                        TestEditor::Text(frame) == prefix + codec.text,
                    "valid UTF-8 retains precedence over all new declarations");
            TestFiles::WriteBytes(path, "\xef\xbb\xbf" + prefix + codec.text);
            Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                        frame->DocumentEncoding() == FileEncoding::Utf8 && frame->DocumentHasBom() &&
                        TestEditor::Text(frame) == prefix + codec.text,
                    "UTF-8 BOM retains original declaration precedence");
        }
        TestFiles::WriteBytes(path, codec.bytes);
        Require(frame->Open(TestFiles::Filename(path), choice->encoding).status == OpenStatus::Opened,
                "weak reload starts with explicit source identity");
        Require(frame->ReloadCurrentFile().status == OpenStatus::Opened &&
                    frame->DocumentEncoding() == choice->encoding && TestEditor::Text(frame) == codec.text,
                "ordinary reload retains supported weak source choice without adding character-set guesses");
        SettingsStore configured;
        configured.values.warnLineEndings = false;
        configured.values.fileWatching.mode = FileWatchingMode::None;
        configured.values.encoding.defaultEncoding = codec.page;
        auto* other = new EditorFrame(&configured);
        Require(other->Open(TestFiles::Filename(path)).status == OpenStatus::Opened &&
                    other->DocumentEncoding() == choice->encoding && TestEditor::Text(other) == codec.text,
                "configured original numeric default actually decodes its repertoire");
        other->Destroy();
        wxYield();
    }
#if !defined(ISO_KOI8_CODECS) && !defined(OEM_DOS_CODECS) && !defined(EBCDIC_CODECS) &&                                \
    !defined(MAC_SINGLE_BYTE_CODECS) && !defined(MAC_CJK_CODECS)
    const auto cns = MatchSourceEncoding("x-Chinese-CNS");
    const auto iso2022Cn = MatchSourceEncoding("ISO-2022-CN");
    Require(cns.encoding == FileEncoding::ChineseCns && !cns.unsupportedCodePage &&
                iso2022Cn.encoding == FileEncoding::Iso2022CnTraditional && !iso2022Cn.unsupportedCodePage,
            "delivered CNS and ISO-2022-CN aliases retain their distinct supported numeric identities");
#endif
    std::puts(
        "PASS: all original aliases, explicit ISO identity, declaration rewrite, UTF-8/BOM precedence and defaults");
}
void Backups() {
    constexpr unsigned BackupPeriodMilliseconds = 125;
    constexpr unsigned BackupDeadlineMilliseconds = 2000;
    struct BackupRoot {
        std::filesystem::path path = TestFiles::TemporaryDirectory();
        BackupRoot() {
            path.replace_extension();
            path += "-single-byte-backup";
            Require(std::filesystem::create_directory(path), "creates owned dot-free backup fixture root");
        }
        ~BackupRoot() {
            std::error_code error;
            std::filesystem::remove_all(path, error);
        }
        BackupRoot(const BackupRoot&) = delete;
        BackupRoot& operator=(const BackupRoot&) = delete;
    } root;
    for (const auto& codec : codecs) {
        const auto encoding = DefaultEncodingChoice(codec.page)->encoding;
        const auto folder = root.path / std::to_string(codec.page);
        std::filesystem::create_directory(folder);
        const auto path = folder / "source.txt";
        TestFiles::WriteBytes(path, codec.bytes);
        SettingsStore settings;
        settings.values.warnLineEndings = false;
        settings.values.fileWatching.mode = FileWatchingMode::None;
        settings.values.autoSave.flags = AutoSaveOption::Periodic | AutoSaveOption::ManuallyDelete;
        settings.values.autoSave.periodMilliseconds = BackupPeriodMilliseconds;
        auto* frame = new EditorFrame(&settings);
        Require(frame->Open(TestFiles::Filename(path), encoding).status == OpenStatus::Opened,
                "backup opens explicit single-byte source");
        TestEditor::Append(frame, "!");
        const auto backups = [&] {
            std::vector<std::filesystem::path> result;
            for (const auto& item : std::filesystem::directory_iterator(folder))
                if (item.path() != path) result.push_back(item.path());
            return result;
        };
        wxStopWatch clock;
        while (backups().empty() && clock.Time() < BackupDeadlineMilliseconds) {
            wxYield();
            wxMilliSleep(5);
        }
        Require(backups().size() == 1 && TestFiles::Bytes(backups().front()) == codec.text + "!",
                "periodic explicit-legacy backup retains original UTF-8 buffer bytes");
        Command(frame, "&File", "Save Back&up");
        Require(backups().size() == 2, "manual Save Backup creates a second complete backup");
        for (const auto& backup : backups())
            Require(TestFiles::Bytes(backup) == codec.text + "!",
                    "manual and automatic backups preserve the same original UTF-8 buffer boundary");
        Require(TestFiles::Bytes(path) == codec.bytes && frame->DocumentPath() == TestFiles::Filename(path) &&
                    frame->DocumentEncoding() == encoding && frame->DocumentIsModified() &&
                    frame->Editor()->Send(Scintilla::Message::CanUndo) && TestEditor::Text(frame) == codec.text + "!",
                "backups retain original disk, encoding, live rich text, save point and Undo");
        frame->Destroy();
        wxYield();
    }
}
class SingleByteApp final : public wxApp {
public:
    bool OnInit() override {
        wxString language;
        if (wxGetEnv("WXNOTEPAD_SINGLE_BYTE_LANGUAGE", &language))
            AppLocalization::Initialize(static_cast<uint16_t>(wxAtoi(language)));
        settings_.values.warnLineEndings = false;
        settings_.values.fileWatching.mode = FileWatchingMode::None;
        auto* frame = new EditorFrame(&settings_);
        frame->Show();
        wxString mode;
        const bool native = wxGetEnv("WXNOTEPAD_SINGLE_BYTE_NATIVE_KEYS", &mode) && mode == "1";
        auto run = [this, frame, native](bool ready) {
            try {
                Require(ready, "owned single-byte test window is presented");
                OriginalBytes(frame);
                Pickers(frame, settings_, native);
#ifdef EBCDIC_CODECS
                EBCDICLineEndings(frame);
                EBCDICCandidates(frame);
#endif
                wxString language;
                if (!wxGetEnv("WXNOTEPAD_SINGLE_BYTE_LANGUAGE", &language)) {
                    Saves(frame);
                    Detection(frame);
#if defined(ISO_KOI8_CODECS) || defined(MAC_SINGLE_BYTE_CODECS)
                    OriginalDeclarations();
#endif
                    Backups();
                }
                std::puts("PASS: original single-byte file repertoires");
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
wxIMPLEMENT_APP(SingleByteApp);
