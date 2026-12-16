#pragma once

#include <wx/string.h>
#include "document/backup_schedule.h"
#include "document/document_file.h"
#include <cstdint>
#include "ScintillaTypes.h"
#include "syntax/syntax_detection.h"
#include "syntax/csv_options.h"
#include "document/encoding/encoding_detection.h"
#include "document/file_variables.h"
#include "editor/native_byte_ranges.h"
#include <optional>
#include <functional>
#include <string>
#include <utility>
#include <variant>

class EditorControl;
enum class EncodingLossChoice { Cancel, Replace };
using EncodingLossDecision = std::function<EncodingLossChoice()>;
enum class EncodingChangeWarning { AnsiConversion, EmptyAnsiHistory };
using EncodingChangeDecision = std::function<bool(EncodingChangeWarning)>;
// The dialog adapter translates its native filter index into this semantic choice.
enum class SaveType : uint8_t { CurrentScheme, AllFiles };
using SaveFileType = std::variant<SaveType, SyntaxLanguage>;
struct SaveCleanupOptions {
    bool fixLineEndings = false;
    bool fixTrailingBlanks = false;
};

enum class SaveStatus { Saved, Cancelled, Failed };
enum class SaveTimeMode { Current, Original };
enum class FileNamePart { BaseName, FileName, FullPath };
struct SaveResult {
    SaveStatus status;
    wxString error;
    wxString savedPath{};
    DocumentFiles::FileVersion savedVersion{};
};
enum class OpenStatus { Opened, Cancelled, Failed };
namespace DocumentLoad {
// The public ANSI source alias follows the original legacy recode decision;
// it is distinct from selecting the editor's native current format.
struct NativeAnsiSource {};
// Automatic detection, an explicit codec or native identity, or a quick
// command's source. Detection supplies the loaded document's BOM.
using SourceDecoding =
    std::variant<std::monostate, FileEncoding, EncodingChoice, QuickReloadEncoding, NativeAnsiSource>;
enum class PathOrigin { Explicit, Chooser };
struct Open {
    std::optional<wxString> source;
    SourceDecoding decoding{};
    // Asked after a successful read. Omission means replacement is already approved.
    std::function<bool()> beforeReplace{};
    // FileLoad captures read-only mode and the title excerpt before the chooser supplies its path.
    PathOrigin origin = PathOrigin::Explicit;
};
struct Reload {};
// Re-detect with this load's file variables and encoding tags enabled.
struct ReloadWithFileVariables {
    // Capture path/view before asking to save, then read only after acceptance.
    std::function<bool()> beforeReplace{};
};
struct ReloadWithEncoding {
    FileEncoding encoding;
};
struct ReloadAsUtf8 {
    // Asked before reading, after the current path and view have been captured.
    std::function<bool()> beforeReplace{};
};
struct ReloadQuickEncoding {
    QuickReloadEncoding encoding;
    std::function<bool()> beforeReplace{};
};
struct ReloadLargeFileMode {
    // Explicit current-format decoding and style-free large storage. The menu
    // owns the original live-conversion fallback after a cancelled/failed read.
    std::function<bool()> beforeReplace{};
};
using Intent = std::variant<Open, Reload, ReloadWithFileVariables, ReloadWithEncoding, ReloadAsUtf8,
                            ReloadQuickEncoding, ReloadLargeFileMode>;
} // namespace DocumentLoad
struct LineEndingCounts {
    size_t crlf = 0;
    size_t cr = 0;
    size_t lf = 0;
    bool Mixed() const { return (crlf != 0 && (cr != 0 || lf != 0)) || (cr != 0 && lf != 0); }
};
struct OpenResult {
    OpenStatus status;
    wxString error;
    LineEndingCounts lineEndings;
    bool unknownLanguage = false;
    std::optional<DocumentFiles::FileVersion> sourceVersion;
    bool explicitSamePath = false;
};

// File identity belongs to the session; the original core owns text and history.
class DocumentSession final {
public:
    explicit DocumentSession(EditorControl& editor, EncodingOptions options = {}, SyntaxDetectionOptions detection = {},
                             AutoSaveOptions autoSave = {})
        : editor_(editor), encodingOptions_(options), detection_(std::move(detection)),
          backups_(editor, autoSave, [this](bool automatic) { return WriteBackup(automatic); }) {}
    const wxString& Path() const { return path_; }
    // File decisions apply to this version of the document, independent of its view.
    struct PromptTarget {
        uint64_t revision;
        wxString path;
        EncodingChoice encoding;
        bool operator==(const PromptTarget&) const = default;
    };
    PromptTarget CapturePromptTarget() const;
    wxString FileNameText(FileNamePart part) const;
    bool IsReadOnlyFile() const { return readOnlyFile_; }
    // Native read-only attribute / owner-write bit; non-owner Save protection
    // still follows effective access instead of another user's owner bit.
    bool ReadOnlyFileFlag() const { return readOnlyFileFlag_; }
    bool RefreshReadOnlyFile();
    const wxString& ReadOnlyFileChangeError() const { return readOnlyFileChangeError_; }
    wxString ToggleReadOnlyFile();
    // A chosen path represents the caller's approved destination; no path is Cancel.
    SaveResult SaveFirst(const std::optional<wxString>& destination, const EncodingLossDecision& decideLoss = {},
                         SaveFileType fileType = SaveType::CurrentScheme,
                         SaveTimeMode timeMode = SaveTimeMode::Current);
    SaveResult Save(const EncodingLossDecision& decideLoss = {}, SaveTimeMode timeMode = SaveTimeMode::Current,
                    DocumentFiles::SaveDisposition disposition = DocumentFiles::SaveDisposition::Replace);
    SaveResult SaveAs(const std::optional<wxString>& destination, const EncodingLossDecision& decideLoss = {},
                      SaveFileType fileType = SaveType::CurrentScheme, SaveTimeMode timeMode = SaveTimeMode::Current);
    SaveResult SaveCopy(const std::optional<wxString>& destination, const EncodingLossDecision& decideLoss = {});
    bool HasTentativeInput() const;
    void SaveBackup(bool automatic = false) { backups_.Save(automatic); }
    void ConfigureAutoSave(AutoSaveOptions options) { backups_.Configure(options); }
    void DocumentChanged() { backups_.DocumentChanged(); }
    [[nodiscard]] auto ProtectLoadSource(const wxString& path) { return backups_.ProtectLoadSource(path); }
    void DiscardBackups() { backups_.Reset(BackupSchedule::Retention::CleanManaged); }
    std::optional<DocumentFiles::WriteTimeUpdate> UpdateFileTime();
    // Reload intents obtain their path and any current-encoding hint from this
    // session. Loaded settings are applied before restoring the same-path view.
    OpenResult Load(const DocumentLoad::Intent& intent, const std::function<void()>& configureLoadedDocument = {});
    // Original /ro is consumed by the next successful file load, even when the
    // command starts without a file. New and unsuccessful loads do not consume it.
    void SetReadOnlyOnNextLoad(bool readOnly) { pendingReadOnly_ = readOnly; }
    OpenResult New();
    void SetEncodingOptions(EncodingOptions options) { encodingOptions_ = options; }
    SaveCleanupOptions SaveCleanup() const { return saveCleanup_; }
    void SetSaveCleanup(SaveCleanupOptions options) { saveCleanup_ = options; }
    void SetDefaultEolMode(Scintilla::EndOfLine mode) { defaultEolMode_ = mode; }
    bool HasUtf8Bom() const { return currentEncoding_.encoding == FileEncoding::Utf8 && currentEncoding_.bom; }
    FileEncoding Encoding() const { return currentEncoding_.encoding; }
    bool HasBom() const { return currentEncoding_.bom; }
    bool IsDefaultEncoding() const { return currentEncoding_.systemDefault; }
    // An ANSI reload can use a legacy code page even on a UTF-8 system.
    std::optional<unsigned> NativeBufferCodePage() const {
        if (!IsDefaultEncoding()) return std::nullopt;
        return FindFileEncodingInfo(Encoding()).codePage;
    }
    bool IsOemEncoding() const { return currentEncoding_.systemOem; }
    EncodingChoice CurrentEncoding() const { return currentEncoding_; }
    // Last successful disk read/write format; unlike the save point this
    // survives current-format changes and native ANSI text conversion.
    std::optional<EncodingChoice> DiskSourceEncoding() const { return diskSourceEncoding_; }
    bool IsModified() const;
    bool IsLargeFileMode() const;
    // One-way core storage conversion, without disk I/O. Resets original
    // history/view state while retaining unsaved text dirtiness and formats.
    bool ConvertToLargeFileMode();
    // An omitted decision retains noninteractive selection. At most one decision
    // is requested; acceptance is followed by a fresh state read.
    bool SelectEncoding(EncodingChoice choice, const EncodingChangeDecision& decide = {});
    const OriginalFileVariables& FileVariables() const { return fileVariables_; }
    // The selected scheme supplies styles, settings and file-filter identity.
    SyntaxLanguage Language() const { return languageOverride_.value_or(automaticLanguage_); }
    // Original status/menu dialect may differ after a Web/XML header sniff.
    SyntaxLanguage EffectiveLanguage() const { return markupDialect_.value_or(Language()); }
    std::optional<SyntaxLanguage> LanguageOverride() const {
        return languageOverride_ ? std::optional(EffectiveLanguage()) : std::nullopt;
    }
    void SelectLanguage(std::optional<SyntaxLanguage> language, bool namedScheme = false);
    uint32_t CsvOptions() const { return csvOptions_; }
    void SetCsvOptions(uint32_t options);
    void SetSyntaxDetectionOptions(SyntaxDetectionOptions options) { detection_ = std::move(options); }

private:
    std::optional<DocumentBackups::CreatedBackup> WriteBackup(bool automatic);
    EditorControl& editor_;
    wxString path_;
    void SetCurrentEncoding(EncodingChoice choice);
    EncodingChoice currentEncoding_{FileEncoding::Utf8};
    bool readOnlyFile_ = false;
    bool readOnlyFileFlag_ = false;
    bool pendingReadOnly_ = false;
    wxString readOnlyFileChangeError_;
    SaveCleanupOptions saveCleanup_;
    Scintilla::EndOfLine defaultEolMode_ = Scintilla::EndOfLine::CrLf;
    EncodingOptions encodingOptions_;
    std::optional<EncodingChoice> originalEncoding_ = EncodingChoice(FileEncoding::Utf8);
    std::optional<EncodingChoice> diskSourceEncoding_;
    OriginalFileVariables fileVariables_;
    std::optional<SyntaxLanguage> languageOverride_;
    // Original pLexCurrent selects settings/styles/filter; np2LexLangIndex can
    // independently name a document-type dialect for canonical Web/XML choices.
    std::optional<SyntaxLanguage> markupDialect_;
    SyntaxDetectionOptions detection_;
    uint32_t csvOptions_ = CsvOption::Default;
    SyntaxLanguage automaticLanguage_ = SyntaxLanguage::PlainText;
    BackupSchedule backups_;
    bool DetectAutomaticLanguage();
    void ApplyEmptySchemeDefaults(bool overrideEncoding);
    void ApplySaveCleanup();
    void CommitSaveState(const wxString& destination, std::optional<SaveFileType> fileType);
    SaveResult SaveTo(wxString destination, const EncodingLossDecision& decideLoss,
                      std::optional<SaveFileType> fileType = std::nullopt, bool copy = false,
                      SaveTimeMode timeMode = SaveTimeMode::Current,
                      DocumentFiles::SaveDisposition disposition = DocumentFiles::SaveDisposition::Replace);
    OpenResult Replace(const std::string& bytes, const wxString& path, EncodingChoice encoding,
                       bool keepLanguage = false, NativeByteRanges raw = {}, bool largeFileMode = false,
                       OriginalFileVariables variables = {});
};
