#pragma once

#include <wx/modalhook.h>
#include <memory>

class wxWindow;

// Keep stock native messages independent of the surrounding frame's layout.
class MessageLayout final : public wxModalDialogHook {
public:
    MessageLayout(wxWindow& owner, const bool& rightToLeft);
    ~MessageLayout() override;

private:
    struct NativeMessage;
    wxWindow& owner_;
    const bool& rightToLeft_;
    std::shared_ptr<NativeMessage> native_;
    int Enter(wxDialog* dialog) override;
    void Exit(wxDialog* dialog) override;
};
