#pragma once

#include "document/document_session.h"
#include "settings/file_watching_options.h"
#include <wx/dialog.h>
#include <wx/filedlg.h>

class wxCheckBox;
class wxChoice;

struct ChosenSaveFile {
    wxString path;
    SaveFileType type;
};
struct SaveFileLocation {
    wxString directory;
    wxString filename;
};

class OpenFileDialog final : public wxFileDialog {
public:
    explicit OpenFileDialog(wxWindow* parent, SyntaxLanguage current = SyntaxLanguage::PlainText,
                            const wxString& path = {}, const wxString& favorites = {},
                            const SyntaxExtensions& extensions = {});
    std::optional<wxString> Choose();
};

enum class MissingFileResult { Created, Declined, Cancelled, Failed };
MissingFileResult ConfirmCreateMissingFile(wxWindow* parent, const wxString& path, bool quietCreate = false);

std::optional<ChosenSaveFile> ChooseSaveFile(wxWindow* parent, const wxString& title, SyntaxLanguage currentLanguage,
                                             const wxString& path, const SaveFileLocation& initial = {},
                                             const wxString& favorites = {}, const SyntaxExtensions& extensions = {});
std::optional<FileEncoding> ChooseReloadEncoding(wxWindow* parent, std::optional<FileEncoding> initial);
std::optional<EncodingChoice> ChooseCurrentEncoding(wxWindow* parent, std::optional<EncodingChoice> initial,
                                                    bool defaultSelection = false, bool windowLayoutRTL = false);
void ChooseDefaultEncoding(wxWindow* parent, EncodingOptions& options, bool windowLayoutRTL = false);
std::optional<FileWatchingOptions> ChooseFileWatchingOptions(wxWindow* parent, const FileWatchingOptions& initial);

struct LineEndingOptions {
    int defaultMode;
    bool warn;
    SaveCleanupOptions cleanup;
};

class LineEndingOptionsDialog final : public wxDialog {
public:
    LineEndingOptionsDialog(wxWindow* parent, const LineEndingOptions& options);
    std::optional<LineEndingOptions> Choose();

private:
    wxChoice* mode_;
    wxCheckBox* warn_;
    wxCheckBox* fix_;
    wxCheckBox* strip_;
};

struct LineEndingConversionChoice {
    bool convert;
    bool warn;
    Scintilla::EndOfLine mode;
};

class LineEndingConversionDialog final : public wxDialog {
public:
    LineEndingConversionDialog(wxWindow* parent, const LineEndingCounts& counts, Scintilla::EndOfLine current,
                               bool warn, bool defaultNo);
    LineEndingConversionChoice Choose();

private:
    wxChoice* mode_;
    wxCheckBox* always_;
};
