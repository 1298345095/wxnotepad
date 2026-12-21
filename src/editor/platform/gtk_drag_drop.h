#pragma once

#include <wx/defs.h>

#ifdef __WXGTK__
#include <wx/dnd.h>
#include "editor/platform/text_drop_position.h"
#include <optional>
#include <functional>
#include <memory>
#include <string_view>

class wxWindow;

class GtkTextDragDrop final {
public:
    struct Callbacks {
        std::function<bool()> readOnly;
        std::function<std::optional<TextDropPosition>(int, int)> captureDrop;
        std::function<bool(int, int)> showFeedback;
        std::function<void()> clearFeedback;
        std::function<bool(TextDropPosition, std::string_view, bool)> dropText;
        std::function<void(const wxString&)> dropFile;
    };

    GtkTextDragDrop(wxWindow& window, Callbacks callbacks);
    ~GtkTextDragDrop();
    GtkTextDragDrop(const GtkTextDragDrop&) = delete;
    GtkTextDragDrop& operator=(const GtkTextDragDrop&) = delete;
    wxDragResult Start(std::string_view text);

private:
    struct Transfer;
    wxWindow& window_;
    Callbacks callbacks_;
    std::weak_ptr<Transfer> transfer_;
};
#endif
