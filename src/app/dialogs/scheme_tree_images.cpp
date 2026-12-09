#include "app/dialogs/scheme_tree_images.h"
#include "settings/original_settings.h"
#include "syntax_dialog_artwork.h"
#include <wx/artprov.h>
#include <wx/iconbndl.h>
#include <wx/imagbmp.h>
#include <wx/mstream.h>
#include <wx/treectrl.h>
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#include <shellapi.h>
#endif

namespace {
constexpr int TreeIconDip = 16;
wxBitmapBundle FileIcon(const wxString& filename, bool folder) {
#ifdef __WXMSW__
    // Pinned Styles.cpp uses the same extension-based Shell lookup. Owning a
    // private copy avoids modifying or destroying the Shell's shared image list.
    wxVector<wxBitmap> bitmaps;
    for (const UINT size : {SHGFI_SMALLICON, SHGFI_LARGEICON}) {
        SHFILEINFOW info{};
        if (!SHGetFileInfoW(filename.wc_str(), folder ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &info,
                            sizeof(info), SHGFI_ICON | SHGFI_USEFILEATTRIBUTES | size))
            continue;
        wxIcon icon;
        icon.CreateFromHICON(info.hIcon); // wxIcon now owns this copied HICON.
        wxBitmap bitmap(icon);
        bitmap.SetScaleFactor(static_cast<double>(bitmap.GetWidth()) / TreeIconDip);
        bitmaps.push_back(bitmap);
    }
    if (!bitmaps.empty()) return wxBitmapBundle::FromBitmaps(bitmaps);
#endif
    return wxArtProvider::GetBitmapBundle(folder ? wxART_FOLDER : wxART_NORMAL_FILE, wxART_OTHER,
                                          wxSize(TreeIconDip, TreeIconDip));
}
template <size_t Size> wxBitmap ReadBitmap(const unsigned char (&bytes)[Size]) {
    wxMemoryInputStream input(bytes, Size);
    wxImage image(input, wxBITMAP_TYPE_BMP);
    image.SetMaskColour(255, 255, 255);
    return wxBitmap(image);
}
} // namespace

SchemeTreeImages::SchemeTreeImages(const OriginalSettings& settings) : settings_(settings) {
    images_.push_back(FileIcon("Icon", true));
}
int SchemeTreeImages::Scheme(SyntaxLanguage language) {
    auto extension = SyntaxExtensionsFor(language, settings_.schemeExtensions).BeforeFirst(';').Trim().Trim(false);
    if (extension.empty()) extension = "txt";
    if (const auto found = extensions_.find(extension); found != extensions_.end()) return found->second;
    const auto index = static_cast<int>(images_.size());
    images_.push_back(FileIcon("*." + extension, false));
    extensions_.try_emplace(extension, index);
    return index;
}
void SchemeTreeImages::Install(wxTreeCtrl& tree) const {
    tree.SetImages(images_);
}
wxBitmapBundle StyleInformationIcon() {
    if (!wxImage::FindHandler(wxBITMAP_TYPE_ICO)) wxImage::AddHandler(new wxICOHandler);
    wxMemoryInputStream input(StyleIconData, sizeof(StyleIconData));
    const wxIconBundle icons(input, wxBITMAP_TYPE_ICO);
    // The complete original ICO retains its separately drawn DPI variants.
    return wxBitmapBundle::FromIconBundle(icons);
}
wxBitmapBundle StyleNavigationIcon(bool next) {
    if (next)
        return wxBitmapBundle::FromBitmaps({ReadBitmap(Next16Data), ReadBitmap(Next24Data), ReadBitmap(Next32Data),
                                            ReadBitmap(Next40Data), ReadBitmap(Next48Data)});
    return wxBitmapBundle::FromBitmaps({ReadBitmap(Prev16Data), ReadBitmap(Prev24Data), ReadBitmap(Prev32Data),
                                        ReadBitmap(Prev40Data), ReadBitmap(Prev48Data)});
}
