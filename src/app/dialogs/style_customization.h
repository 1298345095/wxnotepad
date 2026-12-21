#pragma once
#include "syntax/syntax_catalog.h"
#include <functional>
class wxWindow;
class wxFont;
class SettingsStore;
struct OriginalSettings;
wxFont FontChooserInitialFont(wxWindow& parent, const wxFont& requested);
void CustomizeSyntaxStyles(wxWindow* parent, SyntaxLanguage current, OriginalSettings& settings, SettingsStore* store,
                           const std::function<void()>& preview);
