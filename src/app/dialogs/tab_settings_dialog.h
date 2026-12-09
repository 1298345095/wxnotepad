#pragma once

#include "editor/indentation_settings.h"
class wxWindow;
bool ShowTabSettingsDialog(wxWindow* parent, IndentationPreferences& preferences, SyntaxLanguage language,
                           IndentationSettings& indentation);
