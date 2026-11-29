#pragma once

#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <memory>

namespace NativeClipboard {
// The caller holds the clipboard lock. wxGTK takes ownership on entry;
// wxMSW takes it only after OleSetClipboard succeeds.
inline bool Publish(std::unique_ptr<wxDataObject> data) {
#ifdef __WXGTK__
    return wxTheClipboard->SetData(data.release());
#else
    if (!wxTheClipboard->SetData(data.get())) return false;
    data.release();
    return true;
#endif
}
} // namespace NativeClipboard
