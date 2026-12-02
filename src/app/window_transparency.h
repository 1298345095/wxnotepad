#pragma once

class wxTopLevelWindow;

// Whole native windows, including native children and decorations. GTK's
// widget-only Wayland opacity does not satisfy this capability.
bool SupportsNativeWindowTransparency(const wxTopLevelWindow& window);
bool ApplyNativeWindowTransparency(wxTopLevelWindow& window, bool transparent, int opacityPercent);
