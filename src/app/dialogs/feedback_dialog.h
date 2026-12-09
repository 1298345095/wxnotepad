#pragma once

#include <wx/dialog.h>

class wxCheckBox;

namespace Feedback {
enum class Style { SearchNotice, SearchConfirmation, EncodingConversion, EncodingLoss };
struct Message {
    const char* key;
    Style style;
    bool IsSearch() const { return style == Style::SearchNotice || style == Style::SearchConfirmation; }
};

inline constexpr Message WrapForward{"MsgFindWrap1", Style::SearchConfirmation};
inline constexpr Message WrapBackward{"MsgFindWrap2", Style::SearchConfirmation};
inline constexpr Message NotFound{"MsgNotFound", Style::SearchNotice};
inline constexpr Message ReplaceCount{"MsgReplaceCount", Style::SearchNotice};
inline constexpr Message ConvertAnsi{"MsgConv1", Style::EncodingConversion};
inline constexpr Message ConvertEmptyAnsi{"MsgConv2", Style::EncodingConversion};
inline constexpr Message DestinationLoss{"MsgConv3", Style::EncodingLoss};
} // namespace Feedback

struct FeedbackChoice {
    bool accepted;
    bool suppress;
};

class FeedbackDialog final : public wxDialog {
public:
    FeedbackDialog(wxWindow* parent, Feedback::Message type, const wxString& message, bool allowSuppression);
    FeedbackChoice Choose();

private:
    wxCheckBox* suppress_;
};
