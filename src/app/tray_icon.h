#pragma once

#include <wx/string.h>
#include <functional>
#include <memory>

// Owns one native notification-area publication. Destruction withdraws it.
class ApplicationTrayIcon final {
public:
    ApplicationTrayIcon(std::function<void()> restore, std::function<void()> exit);
    ~ApplicationTrayIcon();
    void Publish(const wxString& title, std::function<void(bool)> completed);
    void UpdateTitle(const wxString& title);

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};
