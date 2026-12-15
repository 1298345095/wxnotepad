#include "syntax_menu_helpers.h"
#include "diagnostics/print.h"
#include "editor/editor_control.h"
#include "app/editor_frame.h"
#include "file_helpers.h"
#include "native_search_helpers.h"
#include "native_fold_helpers.h"
#include "native_key_helpers.h"
#include <ScintillaTypes.h>
#include <wx/wx.h>
#include <cstdio>
#include <print>
#include <filesystem>
#include <fstream>
#include <functional>
#include <numeric>
#include <stdexcept>
#include <vector>
#include <utility>

namespace {
using Scintilla::Message;
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
using NativeFold::Paint;
void MarginClick(EditorControl* editor, int line) {
    NativeFold::MarginClick(editor, line, "C++ must expose a DPI-scaled fold margin");
}
void FoldStreamSelections(EditorControl* editor, const std::string& source) {
    using enum Scintilla::Message;
    const auto multiple = editor->Send(GetMultipleSelection);
    editor->Send(SetMultipleSelection, 1);
    const auto hidden = editor->Send(PositionFromLine, 2) + 4;
    const auto outside = editor->Send(PositionFromLine, 6);
    const auto end = editor->Send(GetLineEndPosition, 6);
    for (const int main : {0, 1}) {
        MarginClick(editor, 0);
        editor->Send(SetSel, outside + 3, outside);
        editor->Send(AddSelection, hidden, hidden + 2);
        editor->Send(SetMainSelection, main);
        MarginClick(editor, 0);
        Require(!editor->Send(GetLineVisible, 2) && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetMainSelection) == main && editor->Send(GetSelectionNCaret, 0) == outside &&
                    editor->Send(GetSelectionNAnchor, 0) == outside + 3 && !editor->Send(GetSelectionNCaret, 1) &&
                    !editor->Send(GetSelectionNAnchor, 1),
                "folding repairs either hidden range and preserves the visible reversed selection and main index");
    }
    MarginClick(editor, 0);
    editor->Send(SetSel, end, hidden);
    editor->Send(SetSelectionNAnchorVirtualSpace, 0, 3);
    Require(editor->Send(GetSelectionNAnchorVirtualSpace, 0) == 3, "visible anchor starts in virtual space");
    editor->Send(FoldAll, std::to_underlying(Scintilla::FoldAction::Contract));
    Require(editor->Send(GetCurrentPos) == outside && editor->Send(GetAnchor) == end &&
                editor->Send(GetSelectionNAnchorVirtualSpace, 0) == 3,
            "folding the beginning preserves the visible suffix and the anchor's virtual column");
    editor->Send(FoldAll, std::to_underlying(Scintilla::FoldAction::Expand));
    const auto headerEnd = editor->Send(GetLineEndPosition, 0);
    for (const bool reverse : {false, true}) {
        editor->Send(SetSel, reverse ? hidden : 4, reverse ? 4 : hidden);
        MarginClick(editor, 0);
        Require(editor->Send(GetAnchor) == (reverse ? headerEnd : 4) &&
                    editor->Send(GetCurrentPos) == (reverse ? 4 : headerEnd),
                "folding the end keeps the selected header suffix without selecting its prefix");
        MarginClick(editor, 0);
    }
    editor->Send(SetSel, hidden, hidden);
    editor->Send(AddSelection, outside, outside);
    editor->Send(AddSelection, hidden + 2, hidden + 2);
    MarginClick(editor, 0);
    Require(editor->Send(GetSelections) == 2 && !editor->Send(GetCurrentPos) &&
                editor->Send(GetSelectionNCaret, 1) == outside,
            "multiple hidden carets share one insertion point on the visible header");
    MarginClick(editor, 0);
    editor->Send(SetSel, 4, 0);
    editor->Send(AddSelection, hidden, hidden);
    MarginClick(editor, 0);
    Require(editor->Send(GetSelections) == 1 && !editor->Send(GetCurrentPos) && editor->Send(GetAnchor) == 4,
            "a hidden caret moving onto a selected header keeps the reversed selection without a second insertion");
    editor->Send(ClearSelections);
    editor->Send(SetMultipleSelection, multiple);
    Require(NativeSearch::Text(editor) == source && !editor->Send(GetModify) && !editor->Send(CanUndo),
            "folding stream selections preserves text and history");
}
void FoldColumnSelections(EditorControl* editor, const std::string& source) {
    using enum Scintilla::Message;
    editor->Send(FoldAll, std::to_underlying(Scintilla::FoldAction::Expand));
    const auto inside = editor->Send(PositionFromLine, 2) + 1;
    const auto tail = editor->Send(PositionFromLine, 4) + 1;
    const auto outside = editor->Send(PositionFromLine, 6) + 3;
    for (const bool reverse : {false, true}) {
        editor->Send(SetRectangularSelectionAnchor, reverse ? outside : inside);
        editor->Send(SetRectangularSelectionCaret, reverse ? inside : outside);
        Require(editor->Send(GetSelections) == 5, "rectangle spans five rows before folding");
        MarginClick(editor, 1);
        Require(!editor->Send(GetLineVisible, 2) && editor->Send(GetSelections) == 3 &&
                    editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Rectangle) &&
                    editor->Send(GetRectangularSelectionAnchor) == (reverse ? outside : tail) &&
                    editor->Send(GetRectangularSelectionCaret) == (reverse ? tail : outside),
                "folding either corner trims the rectangle to its original visible columns");
        MarginClick(editor, 1);
        Require(editor->Send(GetSelections) == 3, "reopening a fold does not resurrect hidden column selections");
    }
    const auto header = editor->Send(PositionFromLine, 1) + 1;
    editor->Send(SetRectangularSelectionAnchor, header);
    editor->Send(SetRectangularSelectionCaret, inside);
    editor->Send(ChangeSelectionMode, std::to_underlying(Scintilla::SelectionMode::Thin));
    MarginClick(editor, 1);
    Require(editor->Send(GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Thin) &&
                editor->Send(GetSelections) == 1 && editor->Send(GetCurrentPos) == header &&
                editor->Send(GetAnchor) == header,
            "a thin column ending inside a fold retains its visible insertion column");
    MarginClick(editor, 1);
    editor->Send(SetRectangularSelectionAnchor, tail + 2);
    editor->Send(SetRectangularSelectionCaret, inside);
    MarginClick(editor, 0);
    Require(!editor->Send(GetLineVisible, 2) && editor->Send(GetSelections) == 1 && editor->Send(GetSelectionEmpty) &&
                !editor->Send(GetCurrentPos),
            "a fully hidden rectangle leaves a single visible insertion point on the header");
    Require(NativeSearch::Text(editor) == source && !editor->Send(GetModify) && !editor->Send(CanUndo),
            "folding column selections preserves text and history");
}
std::function<wxColour(int, int)> PixelReader(EditorControl* editor) {
#ifdef __WXGTK__
    // Wayland does not support reading pixels back from a window DC. Ask the
    // actual native widget to paint its margin into an owned Cairo target.
    const int width =
        static_cast<int>(editor->Send(Message::GetMarginWidthN, 0) + editor->Send(Message::GetMarginWidthN, 1) +
                         editor->Send(Message::GetMarginWidthN, 2));
    const int height = editor->GetClientSize().y;
    auto* surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, width, height);
    auto* context = cairo_create(surface);
    gtk_widget_draw(editor->GetConnectWidget(), context);
    cairo_destroy(context);
    auto* pixels = gdk_pixbuf_get_from_surface(surface, 0, 0, width, height);
    cairo_surface_destroy(surface);
    Require(pixels != nullptr, "native widget margin must paint into its owned target");
    wxImage image(width, height);
    const auto* data = gdk_pixbuf_get_pixels(pixels);
    const int stride = gdk_pixbuf_get_rowstride(pixels);
    const int channels = gdk_pixbuf_get_n_channels(pixels);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto* pixel = data + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * channels;
            image.SetRGB(x, y, pixel[0], pixel[1], pixel[2]);
        }
    }
    g_object_unref(pixels);
    return [image](int x, int y) { return wxColour(image.GetRed(x, y), image.GetGreen(x, y), image.GetBlue(x, y)); };
#else
    return [dc = std::make_shared<wxClientDC>(editor)](int x, int y) {
        wxColour pixel;
        Require(dc->GetPixel(x, y, &pixel), "native control must expose its painted margin pixels");
        return pixel;
    };
#endif
}
void MarginBackground(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto read = PixelReader(editor);
    const int left = static_cast<int>(editor->Send(GetMarginWidthN, 0) + editor->Send(GetMarginWidthN, 1));
    const auto width = static_cast<int>(editor->Send(GetMarginWidthN, 2));
    for (const int y : {150, editor->GetClientSize().y - 20}) {
        for (const int x : {left + 1, left + width - 2}) {
            const auto pixel = read(x, y);
            std::println("margin pixel {:d},{:d} = {:d},{:d},{:d}", x, y, pixel.Red(), pixel.Green(), pixel.Blue());
            Require(pixel == wxColour(255, 255, 255),
                    "fold background must cover the complete margin beyond one 8x8 tile");
        }
    }
}
std::vector<unsigned int> MarkerPixels(EditorControl* editor, int line) {
    using enum Scintilla::Message;
    const auto read = PixelReader(editor);
    const int left = static_cast<int>(editor->Send(GetMarginWidthN, 0) + editor->Send(GetMarginWidthN, 1));
    const auto width = static_cast<int>(editor->Send(GetMarginWidthN, 2));
    const auto position = editor->Send(PositionFromLine, line);
    const int top = static_cast<int>(editor->Send(PointYFromPosition, 0, position));
    const auto height = static_cast<int>(editor->Send(TextHeight, line));
    std::vector<unsigned int> pixels;
    for (int y = top + 1; y < top + height - 1; ++y) {
        for (int x = left + 2; x < left + width - 2; ++x) {
            const auto pixel = read(x, y);
            pixels.push_back(pixel.GetRGB());
        }
    }
    return pixels;
}
class FoldApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        frame->ShowWithoutActivating();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "native C++ fold view is presented before observing paint and margins");
                using enum Scintilla::Message;
                auto* editor = frame->Editor();
                const std::string source = "void outer() {\n  if (true) {\n    call();\n  }\n  tail();\n}\nafter();\n";
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>(source.c_str()));
                TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
                Paint(editor);
                editor->Send(EmptyUndoBuffer);
                editor->Send(SetSavePoint);
                editor->Send(GotoPos, 0);
                const auto openPixels = MarkerPixels(editor, 1);
                MarginClick(editor, 1);
                Require(!editor->Send(GetFoldExpanded, 1) && !editor->Send(GetLineVisible, 2) &&
                            editor->Send(GetLineVisible, 4),
                        "native header click must collapse only its lexer-defined block");
                const auto closedPixels = MarkerPixels(editor, 1);
                const auto differences = std::inner_product(openPixels.begin(), openPixels.end(), closedPixels.begin(),
                                                            size_t{0}, std::plus<>(), std::not_equal_to<>());
                std::println("native folder marker changed pixels: {:d}", differences);
                Require(differences > 0, "native folder marker must visibly change from minus to plus");
                Require(NativeSearch::Text(editor) == source && !editor->Send(GetModify) && !editor->Send(CanUndo),
                        "folding must preserve bytes, save point and history");
                std::puts("PASS: native C++ margin click folds lexer-defined block without editing");
                MarginClick(editor, 0);
                Require(!editor->Send(GetLineVisible, 1), "outer header must hide its descendants");
                MarginClick(editor, 0);
                Require(editor->Send(GetLineVisible, 1) && !editor->Send(GetLineVisible, 2) &&
                            !editor->Send(GetFoldExpanded, 1),
                        "reopening the parent must retain the collapsed nested block");
                MarginClick(editor, 4);
                Require(!editor->Send(GetFoldExpanded, 1) && editor->Send(GetFoldExpanded, 0),
                        "ordinary non-header margin click must leave related headers unchanged");
                MarginClick(editor, 1);
                const auto caret = editor->Send(PositionFromLine, 2) + 4;
                editor->Send(SetSel, caret + 2, caret);
                MarginClick(editor, 0);
                Require(editor->Send(GetLineVisible, editor->Send(LineFromPosition, editor->Send(GetCurrentPos))) &&
                            editor->Send(GetLineVisible, editor->Send(LineFromPosition, editor->Send(GetAnchor))),
                        "collapsing a block containing the selection must leave caret and anchor visible");
                Require(!editor->Send(GetFoldExpanded, 0) && NativeSearch::Text(editor) == source &&
                            !editor->Send(GetModify) && !editor->Send(CanUndo),
                        "caret repair must retain collapsed visibility, bytes, save point and history");
                std::puts(
                    "PASS: nested states and non-header clicks are stable; hidden selection moves to visible header");
                FoldStreamSelections(editor, source);
                FoldColumnSelections(editor, source);
                // Isolate pattern coverage from the native palette checked by
                // original_shell_appearance. Both colors still use the 8x8 path.
                constexpr intptr_t CoverageWhite = 0xFFFFFF;
                editor->Send(SetFoldMarginColour, 1, CoverageWhite);
                editor->Send(SetFoldMarginHiColour, 1, CoverageWhite);
                Paint(editor);
                MarginBackground(editor);
                editor->Send(SetBufferedDraw, 0);
                Paint(editor);
                MarginBackground(editor);
                std::puts("PASS: buffered and unbuffered native margin backgrounds cover the full control height");
                editor->Send(SetFoldMarginColour, 0);
                editor->Send(SetFoldMarginHiColour, 0);
                Paint(editor);
                MarginClick(editor, 0);
                MarginClick(editor, 0);
                const auto brace = source.find('{');
                editor->Send(SetTargetStart, brace);
                editor->Send(SetTargetEnd, brace + 1);
                editor->Send(ReplaceTarget, 0, reinterpret_cast<intptr_t>(""));
                Paint(editor);
                Require(editor->Send(GetLineVisible, 1) &&
                            !(static_cast<uintptr_t>(editor->Send(GetFoldLevel, 0)) &
                              static_cast<uintptr_t>(std::to_underlying(Scintilla::FoldLevel::HeaderFlag))),
                        "deleting a collapsed header must expose its former descendants and recalculate levels");
                NativeSearch::Command(frame, wxID_UNDO);
                Paint(editor);
                Require(NativeSearch::Text(editor) == source && !editor->Send(GetModify) &&
                            editor->Send(GetLineVisible, 1) &&
                            (static_cast<uintptr_t>(editor->Send(GetFoldLevel, 0)) &
                             static_cast<uintptr_t>(std::to_underlying(Scintilla::FoldLevel::HeaderFlag))),
                        "Undo must restore the header and save point with reachable text");
                NativeSearch::Command(frame, wxID_REDO);
                Paint(editor);
                Require(editor->Send(GetLineVisible, 1), "Redo of header deletion must retain reachable text");
                NativeSearch::Command(frame, wxID_UNDO);
                Paint(editor);
                std::puts("PASS: header deletion, Undo and Redo repair fold levels and visibility");
                MarginClick(editor, 0);
                const auto hidden = editor->Send(PositionFromLine, 2);
                editor->Send(SetTargetStart, hidden);
                editor->Send(SetTargetEnd, hidden);
                editor->Send(ReplaceTarget, 7, reinterpret_cast<intptr_t>("edit();"));
                Paint(editor);
                Require(editor->Send(GetLineVisible, 2), "editing hidden text must reveal its containing fold");
                NativeSearch::Command(frame, wxID_UNDO);
                Paint(editor);
                Require(NativeSearch::Text(editor) == source && !editor->Send(GetModify) &&
                            editor->Send(GetLineVisible, 2),
                        "Undo of hidden-text edit must restore bytes and reachable state");
                const auto directory = TestFiles::TemporaryDirectory("wxnotepad-fold");
                std::filesystem::create_directory(directory);
                const auto path = directory / "fold.cpp";
                const auto filename = TestFiles::Filename(path);
                Require(frame->SaveAs(filename).status == SaveStatus::Saved, "fold fixture must save");
                MarginClick(editor, 0);
                Require(frame->Save().status == SaveStatus::Saved && !editor->Send(GetFoldExpanded, 0),
                        "unchanged-language Save must preserve collapsed folds");
                TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
                Require(!editor->Send(GetFoldExpanded, 0), "repeated language selection must preserve folds");
                Require(frame->Open(std::nullopt).status == OpenStatus::Cancelled &&
                            frame->Open(filename + ".missing").status == OpenStatus::Failed &&
                            !editor->Send(GetFoldExpanded, 0),
                        "cancelled and failed Open must preserve folds");
                std::ifstream saved(path, std::ios::binary);
                Require(std::string(std::istreambuf_iterator<char>(saved), {}) == source,
                        "folding and Save must retain independent disk bytes");
                saved.close();
                TestSyntax::SelectScheme(frame, "Plain Text", NativeSearch::Command);
                Require(editor->Send(GetMarginWidthN, 2) > 0 && editor->Send(GetLineVisible, 2),
                        "Plain Text must retain the original folding margin and reveal old contracted text");
                TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
                Paint(editor);
                Require(editor->Send(GetFoldExpanded, 0) && editor->Send(GetLineVisible, 2),
                        "changing back to C++ must start expanded");
                MarginClick(editor, 0);
                Require(frame->Open(filename).status == OpenStatus::Opened, "same-language Open must succeed");
                Paint(editor);
                Require(editor->Send(GetFoldExpanded, 0) && editor->Send(GetLineVisible, 2),
                        "successful same-language Open must reset all contraction state");
                MarginClick(editor, 0);
                NativeSearch::Command(frame, wxID_NEW);
                Require(editor->Send(GetLength) == 0 && editor->Send(GetMarginWidthN, 2) > 0 &&
                            editor->Send(GetLineVisible, 0),
                        "New must reset folding and return to unnamed Plain Text");
                std::filesystem::remove_all(directory);
                std::puts("PASS: language changes and New/Open reset folds; Save and failed operations preserve them");
                std::string scrolled;
                for (int line = 0; line < 40; ++line)
                    scrolled += "prefix();\n";
                scrolled += source + source;
                for (int line = 0; line < 40; ++line)
                    scrolled += "suffix();\n";
                editor->Send(SetText, 0, reinterpret_cast<intptr_t>(scrolled.c_str()));
                TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
                editor->Send(SetFirstVisibleLine, 38);
                Paint(editor);
                MarginClick(editor, 41);
                MarginClick(editor, 40);
                Require(!editor->Send(GetLineVisible, 41), "scrolled parent click must hide its mapped children");
                frame->SetClientSize(frame->FromDIP(wxSize(540, 300)));
                Paint(editor);
                MarginClick(editor, 47);
                Require(!editor->Send(GetFoldExpanded, 47) && !editor->Send(GetLineVisible, 48) &&
                            !editor->Send(GetFoldExpanded, 40),
                        "resized and scrolled native click must find the later header after hidden display lines");
                MarginClick(editor, 40);
                Require(editor->Send(GetLineVisible, 41) && !editor->Send(GetLineVisible, 42) &&
                            !editor->Send(GetLineVisible, 48),
                        "reopening scrolled parent must preserve its nested state and unrelated sibling fold");
                std::puts("PASS: scrolling, contraction mapping and resizing preserve native margin hit positions");
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            }
            frame->Destroy();
            ExitMainLoop();
        });
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }

private:
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(FoldApp);
