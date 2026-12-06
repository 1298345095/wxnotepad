#pragma once

#include <wx/gdicmn.h>

// Original WindowInfo: outer rectangle, not editor/client dimensions. Windows
// uses WINDOWPLACEMENT workspace pixels; X11 uses GDK logical screen units.
struct WindowPosition {
    wxRect normal;
    bool maximized = false;
    bool coordinates = true;
    wxSize screen;
};

// Original shared resolution record: parent-relative native screen offsets
// (Windows device pixels, X11 GDK logical units) and client width in native
// dialog units (not outer pixels or editor zoom).
struct FindReplacePosition {
    wxPoint offset{0, 0};
    int clientWidthDialogUnits = 0;
    bool operator==(const FindReplacePosition&) const = default;
};
