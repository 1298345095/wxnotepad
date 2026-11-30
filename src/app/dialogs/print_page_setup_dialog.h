#pragma once

#include <optional>
#include <array>
#include <wx/cmndata.h>
#include <wx/gdicmn.h>

class wxDC;
class wxWindow;
struct PrintOptions;

struct PrintMarginDisplay {
    int unitsPerDisplayUnit;
    unsigned decimalPlaces;
    bool metric;
};

// Draw the current paper and printable area into the supplied logical bounds.
// Interpret margins in the same metric/inch display units as the real dialog.
void DrawPrintPagePreview(wxDC& dc, const wxRect& bounds, const wxPrintData& data,
                          const std::array<double, 4>& displayMargins, const PrintMarginDisplay& units);

std::optional<wxPrintData> ShowPrintPageSetupDialog(wxWindow& parent, PrintOptions& options, const wxPrintData& driver,
                                                    PrintMarginDisplay units);
