#include "document/document_session.h"
#include "document/backup_file.h"
#include "document/document_file.h"
#include "document/file_blocks.h"
#include <utility>
#include "editor/editor_control.h"
#include "editor/character_boundary.h"
#include "editor/editor_ids.h"
#include "syntax/syntax_scheme.h"
#include "document/encoding/document_codec.h"
#include "editor/platform/native_encoding.h"
#include "ScintillaTypes.h"
#include "ILoader.h"
#include <wx/translation.h>
#include <wx/file.h>
#include <wx/filename.h>
#include <wx/log.h>
#include <algorithm>
#include <array>
#include <expected>
#include <new>
#include <stdexcept>

namespace {
// Original MAX_NON_UTF8_SIZE bounds EditConvertText's native conversion.
constexpr intptr_t NativeConversionLimit = (intptr_t{1} << 30) - 16;

void MarkUnsavedAfterHistoryReset(EditorControl& editor) {
    using enum Scintilla::Message;
    // The saved version is unreachable and no retained action belongs to it.
    // Without the detach point Scintilla treats future edits as already saved.
    constexpr int UnreachableSavePoint = -1;
    editor.Send(SetUndoSavePoint, static_cast<uintptr_t>(UnreachableSavePoint));
    editor.Send(SetUndoDetach, 0);
}

// A BOM is the entire contents of an otherwise empty file. UTF-16LE and
// UTF-16BE have the same BOM length but different bytes.
bool SameEmptyFileBytes(const std::optional<EncodingChoice>& saved, EncodingChoice choice) {
    return saved && ((!saved->bom && !choice.bom) || *saved == choice);
}

// Keep allocation handling before publication or document replacement.
// User callbacks and changes to the live session stay outside this boundary.
template <typename Prepare> auto PrepareDocumentData(EditorControl& editor, Prepare prepare) -> decltype(prepare()) {
    try {
        return prepare();
    } catch (const std::bad_alloc&) {
        editor.Send(Scintilla::Message::SetStatus, std::to_underlying(Scintilla::Status::BadAlloc));
    } catch (const std::length_error&) {
        editor.Send(Scintilla::Message::SetStatus, std::to_underlying(Scintilla::Status::Failure));
    }
    // TRANSLATORS: Allocation or size limit failure while preparing the document for loading or saving.
    return std::unexpected(_("Could not allocate enough memory for the document."));
}

std::string ReadDocumentBytes(EditorControl& editor, size_t length) {
    std::string bytes(length + 1, '\0');
    editor.Send(Scintilla::Message::GetText, length, reinterpret_cast<intptr_t>(bytes.data()));
    bytes.resize(length);
    return bytes;
}

struct DocumentHistoryOptions {
    uintptr_t changes;
    uintptr_t selections;

    void Restore(EditorControl& editor) const {
        using enum Scintilla::Message;
        editor.Send(SetChangeHistory, changes);
        editor.Send(SetUndoSelectionHistory, selections);
    }
};

DocumentHistoryOptions PauseDocumentHistory(EditorControl& editor) {
    using enum Scintilla::Message;
    const DocumentHistoryOptions options{static_cast<uintptr_t>(editor.Send(GetChangeHistory)),
                                         static_cast<uintptr_t>(editor.Send(GetUndoSelectionHistory))};
    editor.Send(SetChangeHistory, 0);
    editor.Send(SetUndoSelectionHistory, 0);
    return options;
}

std::optional<DocumentHistoryOptions> ClearForReplacement(EditorControl& editor, bool cancel = false) {
    using enum Scintilla::Message;
    const auto readOnly = editor.Send(GetReadOnly);
    const auto collecting = editor.Send(GetUndoCollection);
    editor.Send(SetReadOnly, 0);
    if (cancel) editor.Send(Cancel);
    // Each operation resumes undo collection at its own save-point boundary.
    editor.Send(SetUndoCollection, 0);
    editor.Send(ClearAll);
    // Disabling either history destroys its records. Wait until the old text
    // is gone so a rejected deletion retains markers and undo selections.
    if (!editor.Send(GetLength)) return PauseDocumentHistory(editor);

    // A failed pre-edit allocation leaves the original text in place.
    // Keep its undo buffer and never append the incoming file to it.
    editor.Send(SetUndoCollection, collecting);
    editor.Send(SetReadOnly, readOnly);
    return std::nullopt;
}

void ReplaceEditorDocument(EditorControl& editor, intptr_t document) {
    using enum Scintilla::Message;
    // Original EditReplaceDocument plus fvCurFile.Apply: these preferences
    // belong to the core document and would otherwise revert to its defaults.
    constexpr std::array properties = {std::pair{GetCodePage, SetCodePage},
                                       std::pair{GetEOLMode, SetEOLMode},
                                       std::pair{GetTabWidth, SetTabWidth},
                                       std::pair{GetIndent, SetIndent},
                                       std::pair{GetUseTabs, SetUseTabs},
                                       std::pair{GetTabIndents, SetTabIndents},
                                       std::pair{GetBackSpaceUnIndents, SetBackSpaceUnIndents}};
    std::array<intptr_t, properties.size()> values{};
    for (size_t index = 0; index < properties.size(); ++index)
        values[index] = editor.Send(properties[index].first);
    editor.Send(SetDocPointer, 0, document);
    editor.Send(ReleaseDocument, 0, document);
    for (size_t index = 0; index < properties.size(); ++index)
        editor.Send(properties[index].second, static_cast<uintptr_t>(values[index]));
    editor.Send(SetUndoCollection, 0);
}

std::optional<DocumentHistoryOptions> InstallDocument(EditorControl& editor, std::string_view text, intptr_t options,
                                                      bool cancel) {
    using enum Scintilla::Message;
    if (text.empty() && editor.Send(GetDocumentOptions) == options) return ClearForReplacement(editor, cancel);

    // Prepare text, styles and line storage without modifying the live buffer.
    // ConvertToDocument transfers the loader's reference to the editable document.
    auto* loader = reinterpret_cast<Scintilla::ILoader*>(editor.Send(CreateLoader, text.size() + 1, options));
    if (!loader) return std::nullopt;
    const auto status = loader->AddData(text.data(), static_cast<Scintilla::Position>(text.size()));
    if (status != std::to_underlying(Scintilla::Status::Ok)) {
        loader->Release();
        editor.Send(SetStatus, status);
        return std::nullopt;
    }
    const auto document = reinterpret_cast<intptr_t>(loader->ConvertToDocument());
    const auto history = ClearForReplacement(editor, cancel);
    if (history)
        ReplaceEditorDocument(editor, document);
    else
        editor.Send(ReleaseDocument, 0, document);
    return history;
}

LineEndingCounts CountLineEndings(std::string_view bytes) {
    LineEndingCounts counts;
    for (size_t i = 0; i < bytes.size(); ++i) {
        if (bytes[i] == '\r') {
            if (i + 1 < bytes.size() && bytes[i + 1] == '\n') {
                ++counts.crlf;
                ++i;
            } else
                ++counts.cr;
        } else if (bytes[i] == '\n')
            ++counts.lf;
    }
    return counts;
}

Scintilla::EndOfLine SelectEol(const LineEndingCounts& counts, Scintilla::EndOfLine configured) {
    using enum Scintilla::EndOfLine;
    // Notepad4 89b8b36 EditDetectEOLMode: retain the configured mode when tied,
    // otherwise choose the largest count, preferring CRLF and then LF.
    const size_t maximum = std::max({counts.crlf, counts.cr, counts.lf});
    auto preferred = counts.cr;
    if (configured == CrLf)
        preferred = counts.crlf;
    else if (configured == Lf)
        preferred = counts.lf;
    if (preferred == maximum) return configured;
    if (counts.crlf == maximum) return CrLf;
    return counts.lf == maximum ? Lf : Cr;
}

void EnsureConsistentLineEndings(EditorControl& editor) {
    using enum Scintilla::Message;
    constexpr uintptr_t maxSmallFileSize = (1U << 31) - 16;
    const auto lines = static_cast<uintptr_t>(editor.Send(GetLineCount));
    const auto actions = static_cast<uintptr_t>(editor.Send(GetUndoActions));
    const auto mode = static_cast<uintptr_t>(editor.Send(GetEOLMode));
    const bool large = editor.Send(GetDocumentOptions) &
                       static_cast<intptr_t>(std::to_underlying(Scintilla::DocumentOption::TextLarge));
    if (lines >= 2 && lines + actions < maxSmallFileSize &&
        (mode != static_cast<uintptr_t>(std::to_underlying(Scintilla::EndOfLine::CrLf)) || large ||
         static_cast<uintptr_t>(editor.Send(GetLength)) + lines < maxSmallFileSize)) {
        editor.Send(ConvertEOLs, mode);
    }
}

struct ReadCandidate {
    LoadedDocument document;
    std::optional<DocumentFiles::FileVersion> version;
};

// Preparing a candidate never changes the live document. The caller can repeat
// this read if the discard/save decision rewrites the selected source.
std::expected<ReadCandidate, wxString>
ReadDocument(const wxFileName& path, const DocumentLoad::SourceDecoding& decoding, const EncodingOptions& options,
             std::optional<EncodingChoice> weakEncoding, std::optional<unsigned> currentNativeCodePage) {
    if (!path.FileExists()) return std::unexpected(_("Choose an existing file to open."));
    wxFile file(path.GetFullPath(), wxFile::read);
    if (!file.IsOpened()) return std::unexpected(_("Could not open the file for reading."));
    // The path may be replaced while decoding or waiting for a discard
    // decision. Keep the identity of the file supplying these bytes.
    const auto version = DocumentFiles::ReadVersion(file);
    const auto length = file.Length();
    if (!std::in_range<size_t>(length)) return std::unexpected(_("Could not determine the file size."));
    LoadedDocument loaded;
    auto& bytes = loaded.text;
    bytes.assign(static_cast<size_t>(length), '\0');
    const bool complete = DocumentFiles::TransferFileBlocks(bytes.size(), [&](size_t offset, size_t count) {
        return file.Read(bytes.data() + offset, count) == static_cast<wxFileOffset>(count);
    });
    if (!complete || !file.Close()) return std::unexpected(_("Could not read the complete file."));
    std::optional<FileEncoding> encoding;
    const auto* sourceEncoding = std::get_if<EncodingChoice>(&decoding);
    if (sourceEncoding)
        encoding = sourceEncoding->encoding;
    else if (const auto* codec = std::get_if<FileEncoding>(&decoding))
        encoding = *codec;
    const auto* quick = std::get_if<QuickReloadEncoding>(&decoding);
    const auto detected = std::holds_alternative<DocumentLoad::NativeAnsiSource>(decoding)
                              ? DetectAnsiSourceEncoding(bytes)
                          : quick ? DetectQuickReloadEncoding(bytes, *quick, options)
                                  : DetectEncoding(path.GetFullPath(), bytes, encoding, options, weakEncoding);
    if (!detected.encoding)
        return std::unexpected(
            wxString::Format(_("The selected encoding (code page %u) is not migrated. The document was not changed."),
                             *detected.unsupportedCodePage));
    loaded.encoding = *detected.encoding;
    loaded.systemDefault = sourceEncoding ? sourceEncoding->systemDefault : detected.systemDefault;
    loaded.systemOem = sourceEncoding ? sourceEncoding->systemOem : detected.systemOem;
    // ANSI and OEM treat EF BB BF as content even when their code page is UTF-8.
    loaded.bom = detected.bom && !loaded.systemDefault && !loaded.systemOem;
    const auto error = DecodeLoadedDocument(
        loaded, options, currentNativeCodePage.has_value() ? currentNativeCodePage : detected.nativeAnsiCodePage,
        detected.utf8Validated);
    if (!error.empty()) return std::unexpected(error);
    return ReadCandidate{std::move(loaded), version};
}

enum class LoadDecisionTiming { AfterRead, BeforeRead };
struct LoadPlan {
    std::optional<wxString> source;
    DocumentLoad::SourceDecoding decoding;
    std::optional<EncodingChoice> weakEncoding;
    const std::function<bool()>* beforeReplace = nullptr;
    LoadDecisionTiming decisionTiming = LoadDecisionTiming::AfterRead;
    bool largeFileMode = false;
    std::optional<unsigned> currentNativeCodePage;

    bool ConfirmReplacement() const { return !beforeReplace || !*beforeReplace || (*beforeReplace)(); }
};

// Resolve each command once, before a decision can change the live session.
struct PlanDocumentLoad {
    const DocumentSession& document;

    std::optional<wxString> CurrentPath() const {
        return document.Path().empty() ? std::nullopt : std::optional(document.Path());
    }
    LoadPlan operator()(const DocumentLoad::Open& intent) const {
        return {intent.source, intent.decoding, {}, &intent.beforeReplace};
    }
    LoadPlan operator()(DocumentLoad::Reload) const { return {CurrentPath(), {}, document.CurrentEncoding()}; }
    LoadPlan operator()(const DocumentLoad::ReloadWithFileVariables& intent) const {
        return {CurrentPath(), {}, {}, &intent.beforeReplace, LoadDecisionTiming::BeforeRead};
    }
    LoadPlan operator()(DocumentLoad::ReloadWithEncoding intent) const { return {CurrentPath(), intent.encoding, {}}; }
    LoadPlan operator()(const DocumentLoad::ReloadAsUtf8& intent) const {
        return {CurrentPath(), FileEncoding::Utf8, {}, &intent.beforeReplace, LoadDecisionTiming::BeforeRead};
    }
    LoadPlan operator()(const DocumentLoad::ReloadQuickEncoding& intent) const {
        return {CurrentPath(), intent.encoding, {}, &intent.beforeReplace, LoadDecisionTiming::BeforeRead};
    }
    LoadPlan operator()(const DocumentLoad::ReloadLargeFileMode& intent) const {
        const auto current = document.CurrentEncoding();
        // Current native UTF-8 owns arbitrary bytes too. Supply its actual
        // current codec only for LargeReload; the legacy ANSI source alias
        // has separate recoding semantics and explicit UTF-8 stays strict.
        const auto native = document.NativeBufferCodePage();
        return {CurrentPath(), current, {}, &intent.beforeReplace, LoadDecisionTiming::BeforeRead, true, native};
    }
};

struct ReloadView {
    intptr_t caret;
    intptr_t anchor;
    intptr_t line;
    intptr_t column;
    intptr_t documentTop;
    intptr_t subLine;
    intptr_t xOffset;
    intptr_t scrollWidth;
    bool wrapped;
};

ReloadView CaptureReloadView(EditorControl& editor) {
    using enum Scintilla::Message;
    const auto caret = editor.Send(GetCurrentPos);
    const auto anchor = editor.Send(GetAnchor);
    const auto line = editor.Send(LineFromPosition, caret);
    const auto column = editor.Send(GetColumn, caret, line);
    const auto visibleTop = editor.Send(GetFirstVisibleLine);
    // Immediately after wrapping is disabled the core can still report old
    // row heights until paint. Unfolded plain rows already use document lines.
    const bool wrapped = editor.Send(GetWrapMode) != 0;
    const bool mapped = wrapped || !editor.Send(GetAllLinesVisible);
    const auto documentTop = mapped ? editor.Send(DocLineFromVisible, visibleTop) : visibleTop;
    const auto subLine = mapped ? visibleTop - editor.Send(VisibleFromDocLine, documentTop) : 0;
    const auto width = editor.Send(GetScrollWidth);
    return {caret, anchor, line, column, documentTop, subLine, editor.Send(GetXOffset), width, wrapped};
}

void RestoreReloadView(EditorControl& editor, const ReloadView& view, bool largeModeReload) {
    using enum Scintilla::Message;
    // ClearAll resets width tracking. Restore the current file's measured range
    // before its view, so native layout cannot clamp the saved offset before paint.
    editor.Send(SetScrollWidth, static_cast<uintptr_t>(view.scrollWidth));
    editor.Send(SetSel, view.anchor, view.caret);
    // Reload in Large File Mode keeps the original byte view even when the
    // current format reinterprets the source. Ordinary reloads align to text.
    if (!largeModeReload) FixSelectionBoundaries(editor);
    // Original FileLoad compares the saved one-based line against the restored
    // zero-based line, then uses EditJumpTo/EditSelectEx.
    constexpr intptr_t ReloadLineDisplacementTolerance = 5;
    const auto displacement = view.line + 1 - editor.Send(LineFromPosition, editor.Send(GetCurrentPos));
    if (displacement > ReloadLineDisplacementTolerance || displacement < -ReloadLineDisplacementTolerance) {
        const auto position = view.line >= editor.Send(GetLineCount) ? editor.Send(GetLength)
                                                                     : editor.Send(FindColumn, view.line, view.column);
        editor.JumpToPosition(position);
    } else {
        // Reload can expand folds and reflow earlier lines. Restore the row
        // within the saved document line, clipped to the new layout.
        const auto top = std::min(view.documentTop, editor.Send(GetLineCount) - 1);
        editor.Send(EnsureVisible, top);
        editor.Send(ScrollVertical, top, view.subLine);
        // A changed truncate-lines directive resets the horizontal origin just like toggling Word Wrap.
        const bool wrapped = editor.Send(GetWrapMode) != 0;
        editor.Send(SetXOffset, wrapped == view.wrapped ? view.xOffset : 0);
    }
}
} // namespace

wxString DocumentSession::FileNameText(FileNamePart part) const {
    wxString text = path_.empty()                    ? _("Untitled")
                    : part == FileNamePart::FullPath ? path_
                                                     : wxFileName(path_).GetFullName();
    if (part == FileNamePart::BaseName) {
        // Pinned Notepad4 uses PathRemoveExtension, including leading dots and
        // its reset at a space or backslash; wxFileName::GetName differs.
        const auto dot = text.find_last_of('.');
        const auto boundary = text.find_last_of(" \\");
        if (dot != wxString::npos && (boundary == wxString::npos || dot > boundary)) text.Truncate(dot);
    }
    return text;
}

bool DocumentSession::RefreshReadOnlyFile() {
    const auto state = DocumentFiles::ReadReadOnlyState(path_);
    readOnlyFile_ = state.readOnly;
    readOnlyFileFlag_ = state.flag;
    readOnlyFileChangeError_ = state.changeError;
    return readOnlyFile_;
}

wxString DocumentSession::ToggleReadOnlyFile() {
    const auto error = DocumentFiles::ToggleReadOnly(path_);
    RefreshReadOnlyFile();
    // Original IDM_FILE_READONLY_FILE releases F10 when the disk file becomes writable.
    if (!readOnlyFile_ && readOnlyFileChangeError_.empty()) editor_.Send(Scintilla::Message::SetReadOnly, 0);
    return error;
}

SaveResult DocumentSession::SaveFirst(const std::optional<wxString>& destination,
                                      const EncodingLossDecision& decideLoss, SaveFileType fileType,
                                      SaveTimeMode timeMode) {
    using enum SaveStatus;
    if (!destination) return {Cancelled, {}};
    if (!path_.empty()) return {Failed, _("This document already has a file name.")};
    if (destination->empty()) return {Failed, _("Choose a file name before saving.")};
    return SaveTo(*destination, decideLoss, fileType, false, timeMode);
}

SaveResult DocumentSession::Save(const EncodingLossDecision& decideLoss, SaveTimeMode timeMode,
                                 DocumentFiles::SaveDisposition disposition) {
    if (path_.empty()) return {SaveStatus::Failed, _("Choose a file name before saving.")};
    return SaveTo(path_, decideLoss, std::nullopt, false, timeMode, disposition);
}

SaveResult DocumentSession::SaveAs(const std::optional<wxString>& destination, const EncodingLossDecision& decideLoss,
                                   SaveFileType fileType, SaveTimeMode timeMode) {
    if (!destination) return {SaveStatus::Cancelled, {}};
    if (destination->empty()) return {SaveStatus::Failed, _("Choose a file name before saving.")};
    return SaveTo(*destination, decideLoss, fileType, false, timeMode);
}

SaveResult DocumentSession::SaveCopy(const std::optional<wxString>& destination,
                                     const EncodingLossDecision& decideLoss) {
    if (!destination) return {SaveStatus::Cancelled, {}};
    if (destination->empty()) return {SaveStatus::Failed, _("Choose a file name before saving.")};
    return SaveTo(*destination, decideLoss, std::nullopt, true);
}

bool DocumentSession::HasTentativeInput() const {
    // Only inline previews put uncommitted bytes in the document. The
    // tentative point is an action index, including zero for a fresh preview.
    return editor_.Send(Scintilla::Message::GetUndoTentative) >= 0;
}

std::optional<DocumentBackups::CreatedBackup> DocumentSession::WriteBackup(bool automatic) {
    using enum Scintilla::Message;
    if (HasTentativeInput()) return {};
    const auto length = static_cast<size_t>(editor_.Send(GetLength));
    if (!length || (automatic && !IsModified())) return {};
    // In Notepad4 an ANSI document is held in its native code page. Recover
    // that buffer using the editor's preserved native bytes and current text.
    const auto bufferEncoding = currentEncoding_.systemDefault ? currentEncoding_.encoding : FileEncoding::Utf8;
    const auto codePage = FindFileEncodingInfo(bufferEncoding).codePage;
    const auto bytes = PrepareDocumentData(editor_, [&]() -> std::expected<std::string, wxString> {
        auto text = ReadDocumentBytes(editor_, length);
        if (bufferEncoding != FileEncoding::Utf8)
            return NativeBytesFromRanges(text, 0, *editor_.RawNativeBytes(), codePage);
        return text;
    });
    if (!bytes) return {};
    return DocumentBackups::Write(path_, *bytes, automatic, codePage,
                                  static_cast<Scintilla::EndOfLine>(editor_.Send(GetEOLMode)));
}

SaveResult DocumentSession::SaveTo(wxString destination, const EncodingLossDecision& decideLoss,
                                   std::optional<SaveFileType> fileType, bool copy, SaveTimeMode timeMode,
                                   DocumentFiles::SaveDisposition disposition) {
    // Cleanup and encoding must see the same committed text that will
    // receive the save point. Leave a live composition untouched.
    if (HasTentativeInput()) return {SaveStatus::Failed, _("Commit or cancel the current IME input before saving.")};
    // Capture the caller's directory before opening a modal confirmation.
    // Keep literal environment names and links in the document identity.
#ifdef __WXMSW__
    wxFileName path(destination);
    if (path.IsRelative()) {
        if (!path.Normalize(wxPATH_NORM_ABSOLUTE) || !path.IsAbsolute())
            return {SaveStatus::Failed, _("Could not open the destination for writing.")};
        destination = path.GetFullPath();
    }
#else
    destination = DocumentFiles::AbsoluteDocumentPath(destination);
    if (destination.empty()) return {SaveStatus::Failed, _("Could not open the destination for writing.")};
#endif
    if (copy) {
        const auto error = DocumentFiles::PrepareSaveCopy(destination);
        if (!error.empty()) return {SaveStatus::Failed, error};
    }
    DocumentFiles::SaveTransaction transaction(timeMode == SaveTimeMode::Original);
    if (timeMode == SaveTimeMode::Original) {
        const auto error = transaction.Prepare(destination);
        if (!error.empty()) return {SaveStatus::Failed, error};
    }
    // Original EditSaveFile opens the destination before changing text. Prepare
    // the safe-write sibling at that point, without truncating the destination.
    if ((saveCleanup_.fixLineEndings || saveCleanup_.fixTrailingBlanks) &&
        !editor_.Send(Scintilla::Message::GetReadOnly)) {
        const auto error = transaction.Prepare(destination);
        if (!error.empty()) return {SaveStatus::Failed, error};
        editor_.Send(Scintilla::Message::SetStatus, std::to_underlying(Scintilla::Status::Ok));
        ApplySaveCleanup();
        if (editor_.Send(Scintilla::Message::GetStatus) != std::to_underlying(Scintilla::Status::Ok)) {
            // TRANSLATORS: Line ending conversion or trailing space removal failed before writing the document.
            return {SaveStatus::Failed, _("Could not finish cleaning up the document before saving.")};
        }
    }
    const auto length = static_cast<size_t>(editor_.Send(Scintilla::Message::GetLength));
    const auto encoding = CurrentEncoding();
    const auto encoded = PrepareDocumentData(editor_, [&] {
        const auto raw = editor_.RawNativeBytes();
        return EncodeDocument(ReadDocumentBytes(editor_, length), encoding, *raw);
    });
    if (!encoded) return {SaveStatus::Failed, encoded.error()};
    std::optional<DocumentFiles::FileVersion> expected;
    if (encoded->loss) {
        const auto revision = editor_.DocumentRevision();
        const auto source = path_;
        const auto target = DocumentFiles::ResolveSaveDestination(destination);
        expected = DocumentFiles::ReadVersion(destination);
        if (!decideLoss || decideLoss() != EncodingLossChoice::Replace) return {SaveStatus::Cancelled, {}};
        // Distinct missing link targets have the same file version.
        if (revision != editor_.DocumentRevision() || encoding != CurrentEncoding() || source != path_ || !target ||
            target != DocumentFiles::ResolveSaveDestination(destination) || !expected ||
            expected != DocumentFiles::ReadVersion(destination))
            return {SaveStatus::Failed, _("The document changed during save confirmation. Please save again.")};
        // Keep checking the approved version through the sibling write and
        // Windows sharing retries. Publish an absent target exclusively.
        if (!expected->exists) disposition = DocumentFiles::SaveDisposition::CreateNew;
    }
    const auto error = transaction.Commit(destination, encoded->bytes, disposition, expected);
    if (!error.empty()) return {SaveStatus::Failed, error};
    // Original EditSaveFile/FileSave leave the live identity, scheme and save
    // point alone for Save Copy; optional cleanup above remains in its history.
    const auto saved = transaction.CommittedVersion();
    if (!copy)
        CommitSaveState(destination, fileType);
    else if (diskSourceEncoding_ != encoding && DocumentFiles::CopyReplacedSource(path_, destination, saved))
        diskSourceEncoding_ = encoding;
    DiscardBackups();
    return {SaveStatus::Saved, {}, std::move(destination), saved};
}

void DocumentSession::CommitSaveState(const wxString& destination, std::optional<SaveFileType> fileType) {
    const auto previousLanguage = Language();
    const auto previousDialect = EffectiveLanguage();
    const auto previousCsvOptions = csvOptions_;
    if (fileType) {
        const auto* selected = std::get_if<SyntaxLanguage>(&*fileType);
        if (selected) {
            languageOverride_ = *selected;
            // Original Save As keeps np2LexLangIndex when its selected lexer
            // equals pLexCurrent (Notepad4.cpp::FileSave).
            if (*selected != previousLanguage) markupDialect_.reset();
        } else if (std::get<SaveType>(*fileType) == SaveType::CurrentScheme)
            languageOverride_ = previousLanguage;
        else {
            languageOverride_.reset();
            markupDialect_.reset();
        }
        // The supported default scheme is Plain Text. Original first-save semantics
        // use the filename when default, current and selected schemes are all Plain.
        if (path_.empty() && previousLanguage == SyntaxLanguage::PlainText &&
            languageOverride_ == SyntaxLanguage::PlainText)
            languageOverride_.reset();
    }
    path_ = destination;
    originalEncoding_ = CurrentEncoding();
    diskSourceEncoding_ = CurrentEncoding();
    RefreshReadOnlyFile();
    if (fileType && !languageOverride_) DetectAutomaticLanguage();
    // Original EditSaveFile saves the conversion without changing editor text or history.
    editor_.Send(Scintilla::Message::SetSavePoint);
    if (previousLanguage != Language() || previousDialect != EffectiveLanguage() ||
        (Language() == SyntaxLanguage::Csv && previousCsvOptions != csvOptions_)) {
        ApplyEmptySchemeDefaults(false);
        ApplySyntaxLanguage(editor_, Language(), markupDialect_, csvOptions_);
    }
}

std::optional<DocumentFiles::WriteTimeUpdate> DocumentSession::UpdateFileTime() {
    return DocumentFiles::UpdateWriteTime(path_);
}

void DocumentSession::ApplySaveCleanup() {
    // Adapted from pinned Notepad4 EditEnsureConsistentLineEndings,
    // EditFixPositions and EditStripTrailingBlanks(true), in their save order.
    // See licenses/Notepad4.txt.
    if (saveCleanup_.fixLineEndings) EnsureConsistentLineEndings(editor_);
    if (saveCleanup_.fixTrailingBlanks &&
        editor_.Send(Scintilla::Message::GetStatus) == std::to_underlying(Scintilla::Status::Ok))
        editor_.StripTrailingBlanks(true);
}

OpenResult DocumentSession::Load(const DocumentLoad::Intent& intent,
                                 const std::function<void()>& configureLoadedDocument) {
    const auto plan = std::visit(PlanDocumentLoad{*this}, intent);
    if (!plan.source) return {OpenStatus::Cancelled, {}};
    // Notepad4 FileLoad compares the supplied spelling before canonicalizing the
    // load path. Do not turn distinct spellings or file-system aliases into reloads.
    const bool samePath = !path_.empty() && DocumentFiles::ComparePathNames(*plan.source, path_) == 0;
    const auto view = CaptureReloadView(editor_);
    const auto* open = std::get_if<DocumentLoad::Open>(&intent);
    const bool explicitSamePath = samePath && (!open || open->origin == DocumentLoad::PathOrigin::Explicit);
    // FileLoad sets Current before reading; a failed same-path load keeps it
    // pending even if F10 is subsequently released before opening another file.
    pendingReadOnly_ |= explicitSamePath && editor_.Send(Scintilla::Message::GetReadOnly);
    const wxFileName loadPath(DocumentFiles::AbsoluteDocumentPath(*plan.source));
    wxLogNull quiet;
    const auto sourceGuard = ProtectLoadSource(loadPath.GetFullPath());
    const auto readDocument = [&] {
        auto options = encodingOptions_;
        if (std::holds_alternative<DocumentLoad::ReloadWithFileVariables>(intent)) {
            // Approved #366 behavior: enable metadata for this read without
            // changing preferences, including while a native dialog is running.
            options.noFileVariables = false;
            options.noEncodingTags = false;
        }
        return PrepareDocumentData(editor_, [&] {
            return ReadDocument(loadPath, plan.decoding, options, plan.weakEncoding, plan.currentNativeCodePage);
        });
    };
    const bool wasModified = IsModified();
    if (plan.decisionTiming == LoadDecisionTiming::BeforeRead && !plan.ConfirmReplacement())
        return {OpenStatus::Cancelled, {}};
    auto candidate = readDocument();
    if (!candidate) return {OpenStatus::Failed, candidate.error()};
    if (plan.decisionTiming == LoadDecisionTiming::AfterRead && !plan.ConfirmReplacement())
        return {OpenStatus::Cancelled, {}};
    // Save may have rewritten the selected source (including a newly chosen
    // first-save destination). Read it again after that explicit Save succeeds.
    if (plan.decisionTiming == LoadDecisionTiming::AfterRead && wasModified && !IsModified()) {
        // Release the old decoded text before allocating another whole-file read.
        candidate = std::unexpected(wxString{});
        candidate = readDocument();
        if (!candidate) return {OpenStatus::Failed, candidate.error()};
    }
    auto& [loaded, version] = *candidate;
    auto result = Replace(loaded.text, loadPath.GetFullPath(),
                          EncodingChoice(loaded.encoding, loaded.bom, loaded.systemDefault, loaded.systemOem), samePath,
                          std::move(loaded.raw), plan.largeFileMode, std::move(loaded.variables));
    if (result.status != OpenStatus::Opened) return result;
    result.sourceVersion = version;
    result.explicitSamePath = explicitSamePath;
    originalEncoding_ = CurrentEncoding();
    diskSourceEncoding_ = EncodingChoice(loaded.encoding, loaded.bom, loaded.systemDefault, loaded.systemOem);
    // FileLoad applies the loaded file's indentation before restoring its view
    // or resolving a saved visual column against the new tab width.
    if (configureLoadedDocument) configureLoadedDocument();
    if (pendingReadOnly_ || IsReadOnlyFile()) editor_.Send(Scintilla::Message::SetReadOnly, 1);
    pendingReadOnly_ = false;
    if (samePath) RestoreReloadView(editor_, view, plan.largeFileMode);
    backups_.Reset(samePath ? BackupSchedule::Retention::CleanManaged : BackupSchedule::Retention::KeepFiles);
    return result;
}

OpenResult DocumentSession::Replace(const std::string& bytes, const wxString& path, EncodingChoice encoding,
                                    bool keepLanguage, NativeByteRanges raw, bool largeFileMode,
                                    OriginalFileVariables variables) {
    using enum Scintilla::Message;
    const auto lineEndings = CountLineEndings(bytes);
    // Pinned EditSetNewText includes the extra CR per line needed by a later
    // CRLF conversion when choosing between 32-bit and 64-bit document storage.
    constexpr uint64_t MaxSmallDocumentUnits = (uint64_t{1} << 31) - 16;
    const auto lineCount = lineEndings.crlf + lineEndings.cr + lineEndings.lf + 1;
    NativeByteSnapshot initial;
    if (!raw.empty()) {
        try {
            initial = std::make_shared<const NativeByteRanges>(std::move(raw));
        } catch (const std::bad_alloc&) {
            editor_.Send(SetStatus, std::to_underlying(Scintilla::Status::BadAlloc));
            return {OpenStatus::Failed, _("Could not replace the current document.")};
        }
    }
    constexpr auto largeMask =
        std::to_underlying(Scintilla::DocumentOption::TextLarge | Scintilla::DocumentOption::StylesNone);
    auto options = editor_.Send(GetDocumentOptions);
    const bool large = largeFileMode || IsLargeFileMode() || bytes.size() + lineCount >= MaxSmallDocumentUnits;
    if (large) options |= largeMask;
    const auto history = InstallDocument(editor_, bytes, options, false);
    if (!history) {
        if (large) return {OpenStatus::Failed, _("Could not create large-file storage.")};
        // TRANSLATORS: The editor could not clear the previous document for Open or New.
        return {OpenStatus::Failed, _("Could not replace the current document.")};
    }
    if (initial) editor_.SetInitialNativeBytes(std::move(initial));
    editor_.Send(MarkerDeleteAll, EditorMarker::Bookmark);
    editor_.Send(SetEOLMode, static_cast<uintptr_t>(std::to_underlying(SelectEol(lineEndings, defaultEolMode_))));
    editor_.Send(SetUndoCollection, 1);
    editor_.Send(EmptyUndoBuffer);
    editor_.Send(GotoPos, 0);
    editor_.Send(SetXOffset, 0);
    editor_.Send(SetSavePoint);
    history->Restore(editor_);
    path_ = path;
    fileVariables_ = std::move(variables);
    RefreshReadOnlyFile();
    SetCurrentEncoding(encoding);
    bool unknownLanguage = false;
    if (!keepLanguage) {
        languageOverride_.reset();
        markupDialect_.reset();
        unknownLanguage = !DetectAutomaticLanguage();
        ApplyEmptySchemeDefaults(false);
    }
    // A normal reload needs the retained scheme on the new document.
    // Reload in large-file mode deliberately keeps the new storage unstyled.
    if (!keepLanguage || (!large && !bytes.empty()))
        ApplySyntaxLanguage(editor_, Language(), markupDialect_, csvOptions_);
    return {OpenStatus::Opened, {}, lineEndings, unknownLanguage};
}

OpenResult DocumentSession::New() {
    const auto encoding =
        DefaultEncodingChoice(encodingOptions_.defaultEncoding).value_or(EncodingChoice(FileEncoding::Utf8));
    auto result = Replace({}, {}, encoding);
    if (result.status != OpenStatus::Opened) return result;
    backups_.Reset(BackupSchedule::Retention::KeepFiles);
    originalEncoding_ = CurrentEncoding();
    fileVariables_ = {};
    diskSourceEncoding_.reset();
    return result;
}

DocumentSession::PromptTarget DocumentSession::CapturePromptTarget() const {
    return {editor_.DocumentRevision(), path_, CurrentEncoding()};
}

bool DocumentSession::IsModified() const {
    return editor_.Send(Scintilla::Message::GetModify) || originalEncoding_ != CurrentEncoding();
}

bool DocumentSession::IsLargeFileMode() const {
    return (editor_.Send(Scintilla::Message::GetDocumentOptions) &
            std::to_underlying(Scintilla::DocumentOption::TextLarge)) != 0;
}

bool DocumentSession::ConvertToLargeFileMode() {
    using enum Scintilla::Message;
    if (IsLargeFileMode()) return true;
    // Installing a copy resets the undo history that owns the IME preview.
    if (HasTentativeInput()) return false;
    const bool textModified = editor_.Send(GetModify) != 0;
    const auto length = editor_.Send(GetLength);
    const auto options = editor_.Send(GetDocumentOptions) | std::to_underlying(Scintilla::DocumentOption::TextLarge);
    const auto text = PrepareDocumentData(editor_, [&]() -> std::expected<std::string, wxString> {
        return ReadDocumentBytes(editor_, static_cast<size_t>(length));
    });
    if (!text) return false;
    const auto raw = editor_.RawNativeBytes();
    const auto xOffset = editor_.Send(GetXOffset);
    const auto scrollWidth = editor_.Send(GetScrollWidth);
    const auto history = InstallDocument(editor_, *text, options, true);
    if (!history) return false;
    if (!raw->empty()) editor_.SetInitialNativeBytes(raw);
    editor_.Send(SetUndoCollection, 1);
    editor_.Send(EmptyUndoBuffer);
    editor_.Send(SetSavePoint);
    // User-approved #313 defect correction: original conversion loses unsaved
    // edits on New/Close by marking them clean. Keep an unreachable savepoint
    // after resetting history; current/source encoding identities stay intact.
    if (textModified) MarkUnsavedAfterHistoryReset(editor_);
    history->Restore(editor_);
    ApplySyntaxLanguage(editor_, Language(), markupDialect_, csvOptions_);
    // The wx ClearAll adapter resets width tracking. Original conversion keeps
    // its horizontal view while clearing the vertical view and selection.
    editor_.Send(SetScrollWidth, static_cast<uintptr_t>(scrollWidth));
    editor_.Send(SetXOffset, static_cast<uintptr_t>(xOffset));
    return true;
}

void DocumentSession::SetCurrentEncoding(EncodingChoice choice) {
    currentEncoding_ = choice;
    editor_.nativeBufferCodePage_ = NativeBufferCodePage();
}

bool DocumentSession::SelectEncoding(EncodingChoice choice, const EncodingChangeDecision& decide) {
    using enum Scintilla::Message;
    // Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
    if (choice == CurrentEncoding() || HasTentativeInput()) return false;
    // A legacy ANSI fallback and a native UTF-8 buffer both carry the
    // default flag, but changing between them also converts the buffer.
    const auto changesAnsi = [&] {
        return choice.systemDefault != currentEncoding_.systemDefault ||
               (choice.systemDefault && choice.encoding != currentEncoding_.encoding);
    };
    if (decide && changesAnsi()) {
        const auto length = editor_.Send(GetLength);
        if ((length || editor_.Send(GetUndoActions)) &&
            !decide(length ? EncodingChangeWarning::AnsiConversion : EncodingChangeWarning::EmptyAnsiHistory))
            return false;
    }
    // Confirmation can run a modal event loop. Apply the choice to the live
    // document, including changes to its encoding, text or history while waiting.
    if (choice == CurrentEncoding() || HasTentativeInput()) return false;
    const bool crossesAnsi = changesAnsi();
    const auto length = editor_.Send(GetLength);
    const bool cleared = !length && !path_.empty() && editor_.Send(GetModify);
    // Pinned EditConvertText preserves history when source and destination
    // use the same buffer code page. Explicit formats always edit in UTF-8.
    const auto source = currentEncoding_.systemDefault ? currentEncoding_.encoding : FileEncoding::Utf8;
    const auto target = choice.systemDefault ? choice.encoding : FileEncoding::Utf8;
    if (source != target) {
        // The original skips conversion at this size. Changing the buffer
        // code page anyway would reinterpret retained bytes on the next save.
        if (length >= NativeConversionLimit) {
            editor_.Send(SetStatus, std::to_underlying(Scintilla::Status::Failure));
            return false;
        }
        const auto prepared = PrepareDocumentData(editor_, [&]() -> std::expected<std::string, wxString> {
            auto text = ReadDocumentBytes(editor_, static_cast<size_t>(length));
            if (source != FileEncoding::Utf8) {
                const auto raw = editor_.RawNativeBytes();
                if (!raw->empty() || !IsUtf8(text)) {
                    // Binary edits may also introduce unmarked native bytes.
                    const auto page = FindFileEncodingInfo(source).codePage;
                    auto decoded = NativeBufferToUnicode(text, *raw, page);
                    if (!decoded || !IsUtf8(*decoded)) return std::unexpected(wxString{});
                    text = std::move(*decoded);
                }
            }
            if (target != FileEncoding::Utf8) {
                auto converted = NativeDefaultEncodingRoundTrip(text, FindFileEncodingInfo(target).codePage);
                if (!converted) return std::unexpected(wxString{});
                text = std::move(*converted);
            }
            return text;
        });
        if (!prepared) return false;
        const auto& text = *prepared;
        const bool restoreLexer = !text.empty() && editor_.Send(GetLexer);
        const auto history = InstallDocument(editor_, text, editor_.Send(GetDocumentOptions), true);
        if (!history) return false;
        editor_.Send(MarkerDeleteAll, static_cast<uintptr_t>(-1));
        editor_.Send(EmptyUndoBuffer);
        editor_.Send(SetUndoCollection, 1);
        // EmptyUndoBuffer resets the save point too. An erased file still
        // needs saving even if the user switches back to its original format.
        if (cleared) MarkUnsavedAfterHistoryReset(editor_);
        if (!length && path_.empty()) editor_.Send(SetSavePoint);
        history->Restore(editor_);
        if (restoreLexer) ApplySyntaxLanguage(editor_, Language(), markupDialect_, csvOptions_);
    }
    // Undoing a deletion still needs the saved encoding.
    if (!length && !cleared && (path_.empty() || SameEmptyFileBytes(originalEncoding_, choice)))
        originalEncoding_ = choice;
    if (length && crossesAnsi) originalEncoding_.reset();
    SetCurrentEncoding(choice);
    return true;
}

void DocumentSession::SetCsvOptions(uint32_t options) {
    if (csvOptions_ == options) return;
    csvOptions_ = options;
    if (Language() == SyntaxLanguage::Csv) ApplySyntaxLanguage(editor_, Language(), markupDialect_, csvOptions_);
}

void DocumentSession::SelectLanguage(std::optional<SyntaxLanguage> language, bool namedScheme) {
    const auto previous = Language();
    const auto previousDialect = EffectiveLanguage();
    const auto previousCsvOptions = csvOptions_;
    // Pinned Style_SetLexerFromName sniffs named CSV independently of the
    // filename's automatic TSV rule. Manual selection retains session options.
    if (namedScheme && language == SyntaxLanguage::Csv) csvOptions_ = SniffCsvOptions(editor_, csvOptions_, false);
    markupDialect_.reset();
    // Pinned Styles.cpp::Style_SelectLexer sniffs only the canonical Web/XML
    // choices; explicit dialect choices retain the user's selected language.
    if (language == SyntaxLanguage::Html || language == SyntaxLanguage::Xml) {
        std::array<char, SyntaxDetectionLimits::DocTypeBytes + 1> prefix{};
        editor_.Send(Scintilla::Message::GetText, prefix.size() - 1, reinterpret_cast<intptr_t>(prefix.data()));
        markupDialect_ = DetectMarkupDocType(prefix.data());
    }
    languageOverride_ = language;
    if (!language) DetectAutomaticLanguage();
    if (previous != Language() || previousDialect != EffectiveLanguage() ||
        (Language() == SyntaxLanguage::Csv && previousCsvOptions != csvOptions_)) {
        ApplyEmptySchemeDefaults(SyntaxSettingsLanguage(previous) != SyntaxSettingsLanguage(Language()));
        ApplySyntaxLanguage(editor_, Language(), markupDialect_, csvOptions_);
    }
}

void DocumentSession::ApplyEmptySchemeDefaults(bool overrideEncoding) {
    // Pinned Styles.cpp::Style_SetLexer / Notepad4.cpp::EditApplyDefaultEncoding.
    // Undo action count includes pending Redo; clean-but-edited empties retain
    // their current encoding/EOL. Scheme defaults preserve an existing BOM.
    using Scintilla::Message;
    if (editor_.Send(Message::GetLength) || editor_.Send(Message::GetUndoActions)) return;
    const bool shell = SyntaxSettingsLanguage(Language()) == SyntaxLanguage::Bash;
    editor_.Send(Message::SetEOLMode,
                 static_cast<uintptr_t>(std::to_underlying(shell ? Scintilla::EndOfLine::Lf : defaultEolMode_)));
    // Style_SetLexer's LexerChanged_Override bit is set by a user switch to a
    // different scheme, but not by FileLoad/New or automatic save detection.
    if (currentEncoding_.bom) return;
    std::optional<EncodingChoice> encoding = CurrentEncoding();
    if (shell || overrideEncoding)
        encoding = shell || encodingOptions_.loadASCIIasUTF8 ? std::optional(EncodingChoice(FileEncoding::Utf8))
                                                             : DefaultEncodingChoice(encodingOptions_.defaultEncoding);
    // EditApplyDefaultEncoding resolves CPI_DEFAULT through Encoding_GetAnsiIndex
    // even for New/FileLoad. Native UTF-8 is always explicit; either load flag
    // also promotes a supported legacy ACP to its explicit catalog identity.
    if (encoding && encoding->systemDefault &&
        (encoding->encoding == FileEncoding::Utf8 || encodingOptions_.loadANSIasUTF8 ||
         encodingOptions_.loadASCIIasUTF8))
        encoding = EncodingChoice(encoding->encoding);
    if (encoding && *encoding != CurrentEncoding()) {
        SetCurrentEncoding(*encoding);
        if (path_.empty() || SameEmptyFileBytes(originalEncoding_, *encoding)) originalEncoding_ = *encoding;
    }
}

bool DocumentSession::DetectAutomaticLanguage() {
    // The pinned core's GetText count excludes its terminating NUL.
    // Match original SciCall_GetText(255) with the original 256-byte buffer.
    // Style_GetDocTypeLanguage inspects a larger header than the 255-byte
    // filename/shebang/markup guess. DetectLanguage retains both limits.
    std::array<char, SyntaxDetectionLimits::DocTypeBytes + 1> prefix{};
    editor_.Send(Scintilla::Message::GetText, prefix.size() - 1, reinterpret_cast<intptr_t>(prefix.data()));
    const auto mode = fileVariables_.mode ? std::string_view(*fileVariables_.mode) : std::string_view{};
    // Pinned EditEncoding::Encoding_Init sets g_DOSEncoding to DOS-437, using
    // the native OEM identity only when its code page is also 437.
    const bool dosEncoding = currentEncoding_.encoding == FileEncoding::Dos437 && !currentEncoding_.systemDefault;
    const auto detected = DetectLanguage(path_, prefix.data(), detection_, mode, dosEncoding);
    automaticLanguage_ = detected ? detected->schemeLanguage : detection_.defaultLanguage;
    markupDialect_ = detected ? detected->markupDialect : std::nullopt;
    if (automaticLanguage_ == SyntaxLanguage::Csv) {
        auto path = path_;
        if (wxFileName(path).GetExt().CmpNoCase("in") == 0) path = path.BeforeLast('.');
        const bool tsv = wxFileName(path).GetExt().CmpNoCase("tsv") == 0;
        csvOptions_ = SniffCsvOptions(editor_, csvOptions_, tsv);
    }
    return detected.has_value();
}
