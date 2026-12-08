#pragma once

#include "settings/print_options.h"

class EditorControl;
class wxPrintData;
class wxString;
class wxWindow;

namespace EditorPrinting {
int InitializeMargins(PrintOptions& options);
wxPrintData CopyPrinterData(const wxPrintData& original);
void PageSetup(wxWindow& parent, PrintOptions& options, wxPrintData& driver);
void Print(wxWindow& parent, EditorControl& editor, const wxString& title, PrintOptions& options, wxPrintData& driver);
#ifdef __WXMSW__
bool IsPrinterAvailable(const wxString& printer);
bool PrintStartup(wxWindow& parent, EditorControl& editor, const wxString& title, PrintOptions& options,
                  const wxString& printer);
#endif
} // namespace EditorPrinting
