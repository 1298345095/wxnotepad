#include "app/process_observer.h"
#include "app/status_fields.h"
#include "editor/editor_ids.h"
#include "app/editor_frame.h"
#include "editor/editor_control.h"
#include "diagnostics/print.h"
#include "diagnostics/trace.h"
#include <wx/app.h>
#include <wx/settings.h>
#include <wx/ffile.h>
#include <wx/textfile.h>
#include <wx/menu.h>
#include <wx/statusbr.h>
#include <wx/toolbar.h>
#include <wx/treectrl.h>
#include <wx/log.h>
#include <wx/weakref.h>
#include <wx/scopeguard.h>
#include <cstdio>
#include <limits>
#include <utility>
#ifdef __WXMSW__
#include <windows.h>
#endif
#ifdef __WXGTK__
#include <gtk/gtk.h>
#include <gdk/gdkwayland.h>
#include <gdk/gdkx.h>
#endif

namespace {
#ifdef __WXGTK__
bool NativeFramePresented(const EditorFrame* frame) {
    auto* widget = GTK_WIDGET(frame->GetHandle());
    if (!GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(widget))) return true;
    auto* window = gtk_widget_get_window(widget);
    auto* clock = window ? gdk_window_get_frame_clock(window) : nullptr;
    if (!clock) return false;
    // UpdateWindowUI can itself force native paint. Before the first Wayland
    // frame completes, that can leave the initial view uncommitted. The normal
    // GTK presentation path must finish before observation updates the view.
    const auto oldest = gdk_frame_clock_get_history_start(clock);
    for (auto counter = gdk_frame_clock_get_frame_counter(clock); counter >= oldest; --counter) {
        auto* timing = gdk_frame_clock_get_timings(clock, counter);
        if (timing && gdk_frame_timings_get_complete(timing)) return true;
    }
    return false;
}
#endif

#ifdef WXNOTEPAD_DIAGNOSTICS
unsigned long long DiagnosticRequest(const wxString& sequence) {
    unsigned long long value = 0;
    sequence.ToULongLong(&value);
    return value;
}
#endif

void DispatchObservedCommand(EditorFrame& frame, const wxString& operation, const wxString& source, wxString& result) {
    result = "failed";
    if (operation == "open" && !source.empty())
        result = frame.Open(source).status == OpenStatus::Opened ? "ok" : "failed";
    if (operation == "save") {
        const auto saved = source.empty() ? frame.Save() : frame.SaveAs(source);
        result = saved.status == SaveStatus::Saved ? "ok" : "failed";
        if (saved.status == SaveStatus::Failed)
            DiagnosticPrint::Print(stderr, "Observed save failed: {}\n", saved.error.utf8_string());
    }
    if (operation == "close") result = "ok";
    if (operation == "snapshot") result = "ok";
    if (operation == "menu") {
        long numericId = 0;
        int id = wxNOT_FOUND;
        if (source.Contains('\t'))
            id = frame.GetMenuBar()->FindMenuItem(source.BeforeFirst('\t'), source.AfterFirst('\t'));
        else if (source.ToLong(&numericId) && numericId >= std::numeric_limits<int>::min() &&
                 numericId <= std::numeric_limits<int>::max())
            id = static_cast<int>(numericId);
        const auto* item = id == wxNOT_FOUND ? nullptr : frame.GetMenuBar()->FindItem(id);
        if (item && !item->IsSeparator() && !item->GetSubMenu()) {
            wxCommandEvent event(wxEVT_MENU, id);
            result = frame.GetEventHandler()->ProcessEvent(event) ? "ok" : "failed";
        }
    }
}

void ObserveMenu(const wxMenu& menu, const wxString& path, wxString& state) {
    size_t index = 0;
    for (const auto* item : menu.GetMenuItems()) {
        const auto itemIndex = index++;
        if (item->IsSeparator()) continue;
        const auto itemPath = path + wxString::Format("/%zu", itemIndex);
        const auto key = wxString::Format("menu.%d.", item->GetId());
        state += key;
        state += wxS("path\t");
        state += itemPath;
        state += '\n';
        state += key;
        state += wxS("label\t");
        state += item->GetItemLabel();
        state += '\n';
        state += key;
        state += item->IsEnabled() ? wxS("enabled\t1\n") : wxS("enabled\t0\n");
        state += key;
        state += item->IsCheckable() && item->IsChecked() ? wxS("checked\t1\n") : wxS("checked\t0\n");
        if (const auto* children = item->GetSubMenu()) ObserveMenu(*children, itemPath, state);
    }
}
} // namespace

ProcessObserver::ProcessObserver(EditorFrame& frame, wxString directory)
    : frame_(&frame), observation_(std::move(directory)), observer_(this), modalPublisher_(this) {
    frame_->Bind(wxEVT_DESTROY, &ProcessObserver::OnFrameDestroyed, this);
#ifdef __WXGTK__
    // A fully covered Wayland window may never receive presentation feedback.
    // The normal GTK draw handler still finishes its first paint; observe that
    // without forcing an early UpdateWindowUI/Update into the drawing cycle.
    g_signal_connect_after(GTK_WIDGET(frame_->GetHandle()), "draw",
                           G_CALLBACK(+[](GtkWidget*, cairo_t*, gpointer data) -> gboolean {
                               static_cast<ProcessObserver*>(data)->initialFramePainted_ = true;
                               return FALSE;
                           }),
                           this);
    // The wxFrame can survive native surface recreation between observer polls.
    g_signal_connect(GTK_WIDGET(frame_->GetHandle()), "unrealize", G_CALLBACK(+[](GtkWidget*, gpointer data) {
                         static_cast<ProcessObserver*>(data)->initialFramePainted_ = false;
                     }),
                     this);
#endif
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Observe(); }, observer_.GetId());
    // The command timer cannot re-enter its own native modal loop. A separate
    // timer publishes only the real scheme tree while that command is pending.
    Bind(
        wxEVT_TIMER,
        [this](wxTimerEvent&) {
            if (!frame_ || !dispatching_ || wxTheApp->IsScheduledForDestruction(frame_)) return;
            const auto* tree = wxDynamicCast(wxWindow::FindWindowByName("Syntax schemes", frame_), wxTreeCtrl);
            if (tree && tree->IsShownOnScreen()) Publish();
        },
        modalPublisher_.GetId());
    CallAfter([this] {
        if (frame_) {
            Publish();
            observer_.Start(10);
        }
    });
}

ProcessObserver::~ProcessObserver() {
    observer_.Stop();
    modalPublisher_.Stop();
    if (frame_) {
#ifdef __WXGTK__
        g_signal_handlers_disconnect_by_data(GTK_WIDGET(frame_->GetHandle()), this);
#endif
        frame_->Unbind(wxEVT_DESTROY, &ProcessObserver::OnFrameDestroyed, this);
    }
}

void ProcessObserver::OnFrameDestroyed(wxWindowDestroyEvent& event) {
    if (event.GetEventObject() == frame_) {
        observer_.Stop();
        modalPublisher_.Stop();
#ifdef __WXGTK__
        g_signal_handlers_disconnect_by_data(GTK_WIDGET(frame_->GetHandle()), this);
#endif
        frame_ = nullptr;
    }
    event.Skip();
}

// Opt-in external observation of this actual, shown application. No alternate
// editor host or hidden operation path: Open/Save are the frame's commands.
namespace {
wxString ObservePosition(const EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto caret = editor->Send(GetCurrentPos);
    const auto line = editor->Send(LineFromPosition, caret);
    wxString text = wxString::Format(_("Ln %llu, Col %llu"), static_cast<unsigned long long>(line + 1),
                                     static_cast<unsigned long long>(editor->Send(GetColumn, caret) + 1));
    if (const auto selected = editor->SelectionCharacterCount())
        text += wxString::Format(_(" | Sel %lld"), static_cast<long long>(selected));
    return text;
}
wxString ObserveMetadata(const EditorFrame* frame) {
    const auto* status = frame->GetStatusBar();
    auto eol = status->GetStatusText(StatusField::Eol);
    eol.Replace("+", "");
    return status->GetStatusText(StatusField::Encoding) + " | " + status->GetStatusText(StatusField::Scheme) +
           " | EOL: " + eol;
}
wxString ObserveFoldHeaders(EditorControl& editor) {
    using enum Scintilla::Message;
    wxString state;
    for (Scintilla::Line line = 0; line < editor.Send(GetLineCount); ++line) {
        if (editor.Send(GetFoldLevel, static_cast<uintptr_t>(line)) &
            std::to_underlying(Scintilla::FoldLevel::HeaderFlag))
            state += wxString::Format("%lld:%d;", static_cast<long long>(line),
                                      editor.Send(GetFoldExpanded, static_cast<uintptr_t>(line)) != 0);
    }
    return state;
}
void ObserveSchemeTree(const EditorFrame* frame, wxString& contents) {
    // Observe the real modal tree for external native-key drivers. This seam
    // provides no selection command and never applies a language itself.
    if (const auto* tree = wxDynamicCast(wxWindow::FindWindowByName("Syntax schemes", frame), wxTreeCtrl);
        tree && tree->IsShownOnScreen()) {
        size_t row = 0;
        const auto visit = [tree, &contents, &row](auto&& self, wxTreeItemId parent) -> void {
            wxTreeItemIdValue cookie;
            for (auto item = tree->GetFirstChild(parent, cookie); item.IsOk();
                 item = tree->GetNextChild(parent, cookie)) {
                contents += wxString::Format("scheme_tree.%zu.label\t", row) + tree->GetItemText(item) + "\n";
                if (item == tree->GetSelection()) contents += wxString::Format("scheme_tree_selected\t%zu\n", row);
                ++row;
                if (tree->IsExpanded(item)) self(self, item);
            }
        };
        visit(visit, tree->GetRootItem());
    }
}
} // namespace

void ProcessObserver::Publish() {
    if (!frame_ || publicationQueued_) return;
    publicationQueued_ = true;
    const wxWeakRef<ProcessObserver> alive(this);
    frame_->Editor()->CallAfter([alive] {
        if (!alive || !alive->frame_) return;
        // A native edit or command can have queued state notifications behind
        // this first callback while the observer timer was already ready.
        // Rejoin the editor's queue so those notifications precede capture.
        alive->frame_->Editor()->CallAfter([alive] {
            if (!alive || !alive->frame_) return;
            alive->PublishNow();
            if (alive) alive->publicationQueued_ = false;
        });
    });
}

void ProcessObserver::PublishNow() {
    using enum Scintilla::Message;
    // Restart can schedule destruction between the two editor callbacks.
    // Stop before menu refresh can enter a native loop on the closing frame.
    if (!frame_ || capturing_ || wxTheApp->IsScheduledForDestruction(frame_)) return;
    // Menu refresh can enter the native loop. Keep new IPC commands pending
    // until this snapshot's menu, document state and acknowledgement agree.
    capturing_ = true;
    wxON_BLOCK_EXIT_SET(capturing_, false);
#ifdef __WXGTK__
    // Wait for normal GTK painting before observation can force another update.
    // Completed presentation also proves painting if it preceded this observer.
    // Retain either proof until the native surface is unrealized.
    if (!initialFramePainted_) initialFramePainted_ = NativeFramePresented(frame_);
    // A command can leave every tracked UI state unchanged. Keep its deferred
    // acknowledgement pending so the normal timer retries initial painting.
    // Tray startup can hide before this observer sees a draw or completed
    // presentation. Hidden windows have no paint to await; keep the guard for
    // their next Show instead of withholding all hidden-state publications.
    if (!initialFramePainted_ && frame_->IsShown()) {
        publishPending_ = true;
        return;
    }
#endif
    // Modal drivers may read the actual tree while a menu command is pending.
    // Do not pump native UI callbacks from that read-only publication.
    if (!dispatching_) {
        frame_->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        frame_->Update();
        frame_->Editor()->Update();
    }
    lastDirty_ = frame_->Editor()->Send(GetModify) != 0;
    lastActive_ = frame_->IsActive();
    lastShown_ = frame_->IsShown() && !frame_->IsIconized();
    lastDocumentRevision_ = frame_->Editor()->DocumentRevision();
    lastSelectionRevision_ = frame_->Editor()->SelectionRevision();
    lastReadOnly_ = frame_->Editor()->Send(GetReadOnly) != 0;
    lastPositionStatus_ = ObservePosition(frame_);
    wxString backend = "Windows";
#ifdef __WXGTK__
    backend = G_OBJECT_TYPE_NAME(gdk_display_get_default());
#endif
    const char* encoding = FindFileEncodingInfo(frame_->DocumentEncoding()).observationName;
    wxString contents =
        wxString::Format(
            "sequence\t%s\nresult\t%s\nlength\t%lld\ndirty\t%d\nshown\t%d\nfocus\t%d\nactive\t%d\nbackend\t%s\neditor_"
            "handle\t%llu\nwrap_mode\t%lld\nwrap_rows\t%lld\nclient_width\t%d\nline_numbers\t%d\nwhitespace\t%lld\neol_"
            "mode\t%lld\nzoom\t%lld\n"
            "encoding\t%s\nbom\t%d\n"
            "tab_width\t%lld\nindent_width\t%lld\nuse_tabs\t%lld\ntab_indents\t%lld\nbackspace_unindents\t%lld\nauto_"
            "indent\t%d\n",
            sequence_, result_, static_cast<long long>(frame_->Editor()->Send(GetLength)), lastDirty_, lastShown_,
            wxWindow::FindFocus() == frame_->Editor(), lastActive_, backend,
            static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(frame_->Editor()->GetHandle())),
            static_cast<long long>(frame_->Editor()->Send(GetWrapMode)),
            static_cast<long long>(frame_->Editor()->Send(WrapCount, 0)), frame_->Editor()->GetClientSize().x,
            frame_->Editor()->LineNumbersVisible(), static_cast<long long>(frame_->Editor()->Send(GetViewWS)),
            static_cast<long long>(frame_->Editor()->Send(GetEOLMode)),
            static_cast<long long>(frame_->Editor()->Send(GetZoom)), encoding, frame_->DocumentHasBom(),
            static_cast<long long>(frame_->Editor()->Send(GetTabWidth)),
            static_cast<long long>(frame_->Editor()->Send(GetIndent)),
            static_cast<long long>(frame_->Editor()->Send(GetUseTabs)),
            static_cast<long long>(frame_->Editor()->Send(GetTabIndents)),
            static_cast<long long>(frame_->Editor()->Send(GetBackSpaceUnIndents)),
            frame_->Editor()->AutoIndentEnabled()) +
        "document_status\t" + ObserveMetadata(frame_) + "\n" +
        wxString::Format(
            "line_selection\t%d\ncurrent_line_mode\t%d\ncurrent_line_subline\t%lld\n"
            "caret_style\t%lld\ncaret_width\t%lld\ncaret_period\t%lld\n"
            "mark_occurrences\t%d\ncode_folding\t%d\nmatch_braces\t%d\ncurrent_block\t%d\nfold_margin\t%lld\n",
            std::to_underlying(frame_->Editor()->GetLineSelectionMode()),
            std::to_underlying(frame_->Editor()->GetCurrentLineHighlightMode()),
            static_cast<long long>(frame_->Editor()->Send(GetCaretLineHighlightSubLine)),
            static_cast<long long>(frame_->Editor()->Send(GetCaretStyle)),
            static_cast<long long>(frame_->Editor()->Send(GetCaretWidth)),
            static_cast<long long>(frame_->Editor()->Send(GetCaretPeriod)), frame_->Editor()->Occurrences().Options(),
            frame_->Editor()->CodeFoldingVisible(), frame_->Editor()->VisualBraceMatching(),
            frame_->Editor()->CurrentBlockHighlighted(),
            static_cast<long long>(frame_->Editor()->Send(GetMarginWidthN, EditorMargin::Folding))) +
        wxString::Format("bookmark_margin\t%d\nchange_history\t%lld\nauto_shrink_scroll_width\t%d\n",
                         frame_->Editor()->BookmarkMarginVisible(),
                         static_cast<long long>(frame_->Editor()->Send(GetChangeHistory)),
                         frame_->Editor()->AutoShrinkScrollWidth()) +
        wxString::Format("file_watching_mode\t%d\nfile_check_interval\t%d\nauto_reload_timeout\t%d\n",
                         std::to_underlying(frame_->FileWatching().mode), frame_->FileWatching().checkInterval,
                         frame_->FileWatching().autoReloadDelay) +
        wxString::Format("file_watching_option\t%d\nreset_file_watching\t%d\n", frame_->FileWatching().flags,
                         frame_->FileWatching().resetOnNewFile);
    contents += "title\t" + frame_->GetTitle() + "\n" + "document_path\t" + frame_->DocumentPath() + "\n";
    contents += wxString::Format("caret_position\t%lld\nread_only\t%lld\nclient_height\t%d\nframe_handle\t%llu\n",
                                 static_cast<long long>(frame_->Editor()->Send(GetCurrentPos)),
                                 static_cast<long long>(frame_->Editor()->Send(GetReadOnly)), frame_->GetClientSize().y,
                                 static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(frame_->GetHandle())));
#ifdef __WXGTK__
    auto* nativeFrame = gtk_widget_get_window(GTK_WIDGET(frame_->GetHandle()));
    if (nativeFrame) {
        const bool x11Window = GDK_IS_X11_WINDOW(nativeFrame);
        if (x11Window)
            contents += wxString::Format("frame_x11_window\t%llu\n",
                                         static_cast<unsigned long long>(gdk_x11_window_get_xid(nativeFrame)));
    }
#endif
    const auto position = frame_->GetPosition();
    const auto size = frame_->GetSize();
    lastFrameSize_ = size;
    lastInitialWindowPositionPending_ = frame_->InitialWindowPositionPending();
    contents += wxString::Format("initial_position_pending\t%d\n", lastInitialWindowPositionPending_);
    contents +=
        wxString::Format("frame_x\t%d\nframe_y\t%d\nframe_width\t%d\nframe_height\t%d\nmaximized\t%d\ndpi\t%d\n",
                         position.x, position.y, size.x, size.y, frame_->IsMaximized(), frame_->GetDPI().x);
    contents += "position_status\t" + ObservePosition(frame_) + "\n";
    contents += wxString::Format("selection_start\t%lld\nselection_end\t%lld\n",
                                 static_cast<long long>(frame_->Editor()->Send(GetSelectionStart)),
                                 static_cast<long long>(frame_->Editor()->Send(GetSelectionEnd)));
    contents += wxString::Format(
        "first_visible_line\t%lld\ncaret_visible_line\t%lld\nlines_on_screen\t%lld\nx_offset\t%lld\n",
        static_cast<long long>(frame_->Editor()->Send(GetFirstVisibleLine)),
        static_cast<long long>(frame_->Editor()->Send(
            VisibleFromDocLine, frame_->Editor()->Send(LineFromPosition, frame_->Editor()->Send(GetCurrentPos)))),
        static_cast<long long>(frame_->Editor()->Send(LinesOnScreen)),
        static_cast<long long>(frame_->Editor()->Send(GetXOffset)));
    contents += wxString::Format("can_undo\t%d\ncan_redo\t%d\n", frame_->Editor()->Send(CanUndo) != 0,
                                 frame_->Editor()->Send(CanRedo) != 0);
    contents += wxString::Format(
        "technology\t%lld\nbidirectional\t%lld\nmargin_left\t%lld\nmargin_right\t%lld\nmargin_count\t%lld\n",
        static_cast<long long>(frame_->Editor()->Send(GetTechnology)),
        static_cast<long long>(frame_->Editor()->Send(GetBidirectional)),
        static_cast<long long>(frame_->Editor()->Send(GetMarginLeft)),
        static_cast<long long>(frame_->Editor()->Send(GetMarginRight)),
        static_cast<long long>(frame_->Editor()->Send(GetMargins)));
    for (intptr_t margin = 0; margin < frame_->Editor()->Send(GetMargins); ++margin)
        contents += wxString::Format("margin.%lld.width\t%lld\n", static_cast<long long>(margin),
                                     static_cast<long long>(frame_->Editor()->Send(GetMarginWidthN, margin)));
    contents += "editor_layout_direction\t";
    contents += frame_->Editor()->GetLayoutDirection() == wxLayout_RightToLeft ? "rtl\n" : "ltr\n";
    contents += "fold_headers\t" + ObserveFoldHeaders(*frame_->Editor()) + "\n";
    const auto scheme = frame_->DocumentLanguageOverride();
    contents += "scheme_override\t" + (scheme ? LanguageName(*scheme) : wxString()) + "\n";
    ObserveSchemeTree(frame_, contents);
    std::array<char, 256> font{};
    constexpr auto defaultStyle = static_cast<uintptr_t>(std::to_underlying(Scintilla::StylesCommon::Default));
    frame_->Editor()->Send(StyleGetFont, defaultStyle, reinterpret_cast<intptr_t>(font.data()));
    contents += "font_name\t" + wxString::FromUTF8(font.data()) + "\n";
    const auto caretStyle = frame_->Editor()->Send(GetStyleIndexAt, frame_->Editor()->Send(GetCurrentPos));
    std::array<char, 256> caretFont{};
    frame_->Editor()->Send(StyleGetFont, caretStyle, reinterpret_cast<intptr_t>(caretFont.data()));
    contents += "font_name_at_caret\t" + wxString::FromUTF8(caretFont.data()) + "\n";
    contents += wxString::Format("font_size_fractional_at_caret\t%lld\n",
                                 static_cast<long long>(frame_->Editor()->Send(StyleGetSizeFractional, caretStyle)));
    contents +=
        wxString::Format("lexer\t%lld\nstyle_at_caret\t%lld\nstyle_foreground_at_caret\t%lld\n"
                         "style_background_at_caret\t%lld\nstyled_to\t%lld\n",
                         static_cast<long long>(frame_->Editor()->Send(GetLexer)), static_cast<long long>(caretStyle),
                         static_cast<long long>(frame_->Editor()->Send(StyleGetFore, caretStyle)),
                         static_cast<long long>(frame_->Editor()->Send(StyleGetBack, caretStyle)),
                         static_cast<long long>(frame_->Editor()->Send(GetEndStyled)));
    contents += wxString::Format("font_size_fractional\t%lld\nline_height\t%lld\ntoolbar_shown\t%d\n",
                                 static_cast<long long>(frame_->Editor()->Send(StyleGetSizeFractional, defaultStyle)),
                                 static_cast<long long>(frame_->Editor()->Send(TextHeight, 0)),
                                 frame_->GetToolBar()->IsShown());
    for (int field = 0; field < StatusField::Count; ++field)
        contents += wxString::Format("status.%d.text\t", field) + frame_->GetStatusBar()->GetStatusText(field) + "\n";
    contents += wxString::Format("native_dark\t%d\n", wxSystemSettings::GetAppearance().IsDark());
    contents += wxString::Format("native_window_foreground\t%u\nnative_window_background\t%u\n",
                                 static_cast<unsigned>(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT).GetRGB()),
                                 static_cast<unsigned>(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW).GetRGB()));
    const auto* menuBar = frame_->GetMenuBar();
    for (size_t index = 0; index < menuBar->GetMenuCount(); ++index) {
        contents += wxString::Format("menu_top.%zu.label\t", index) + menuBar->GetMenuLabel(index) + "\n";
        ObserveMenu(*menuBar->GetMenu(index), wxString::Format("%zu", index), contents);
    }
    // A reader can temporarily deny replacement on Windows. IPC errors must
    // stay out of wxLogGui: its deferred modal dialog can outlive the frame.
    const wxLogNull noGuiLog;
    wxFFile state(observation_ + "/state.tmp", "wb");
    const bool written = state.IsOpened() && state.Write(contents);
    const bool closed = state.IsOpened() && state.Close();
    bool published = false;
    if (written && closed) {
        // wxRenameFile can fall back to copying over an open destination. Readers
        // must see a complete old or new snapshot, so retry a failed rename.
#ifdef __WXMSW__
        published = MoveFileExW((observation_ + "/state.tmp").wc_str(), (observation_ + "/state").wc_str(),
                                MOVEFILE_REPLACE_EXISTING) != 0;
#else
        published = ::rename((observation_ + "/state.tmp").utf8_str(), (observation_ + "/state").utf8_str()) == 0;
#endif
    }
    if (!published && !publishPending_) {
        const unsigned long error = wxSysErrorCode();
        const char* stage = !written ? "write" : !closed ? "close" : "rename";
        DiagnosticPrint::Print(
            stderr,
            "Observation publication failed: stage={} error={:d} sequence={} result={} directory={}; retry pending\n",
            stage, error, sequence_.utf8_str().data(), result_.utf8_str().data(), observation_.utf8_str().data());
        std::fflush(stderr);
    }
    publishPending_ = !published;
}

void ProcessObserver::CommandFailure(const char* stage, unsigned long error) {
    if (!commandPending_) {
        DiagnosticPrint::Print(
            stderr, "Observation command failed: stage={} error={:d} last_ack={} directory={}; retry pending\n", stage,
            error, sequence_.utf8_str().data(), observation_.utf8_str().data());
        std::fflush(stderr);
    }
    commandPending_ = true;
}

std::optional<ProcessObserver::Command> ProcessObserver::ConsumeCommand(const wxString& path) {
    // Keep the logging guard with file consumption; it ends before editor dispatch.
    const wxLogNull noGuiLog;
    wxTextFile command(path);
    if (!command.Open()) {
        CommandFailure("open", wxSysErrorCode());
        return std::nullopt;
    }
    if (command.GetLineCount() < 2) {
        CommandFailure("packet", 0);
        return std::nullopt;
    }
    Command packet{command[0], command[1], command.GetLineCount() > 2 ? command[2] : wxString()};
    if (!command.Close()) {
        CommandFailure("close", wxSysErrorCode());
        return std::nullopt;
    }
    if (!wxRemoveFile(path)) {
        CommandFailure("remove", wxSysErrorCode());
        return std::nullopt;
    }
    return packet;
}

void ProcessObserver::Observe() {
    if (!frame_ || dispatching_ || capturing_ || wxTheApp->IsScheduledForDestruction(frame_)) return;
    const wxString path = observation_ + "/command";
    if (closePending_) {
        // A reader can deny the final snapshot's replacement. Keep the frame
        // and its observer timer alive until that Close acknowledgement exists.
        if (publishPending_) Publish();
    } else if (wxFileExists(path)) {
        const auto command = ConsumeCommand(path);
        if (!command) return;
        commandPending_ = false;
        WXNOTE_TRACE("observer.request", "\ttarget=%p\trequest=%llu", static_cast<void*>(frame_),
                     DiagnosticRequest(command->sequence));
        const auto& operation = command->operation;
        dispatching_ = true;
        modalPublisher_.Start(observer_.GetInterval());
        DispatchObservedCommand(*frame_, operation, command->source, result_);
        modalPublisher_.Stop();
        dispatching_ = false;
        // Keep the previous acknowledgement during nested modal event loops.
        // The new sequence confirms completion of the entire command callback.
        sequence_ = command->sequence;
        // Restart can defer frame destruction until the next idle event.
        // Publish refreshes its menus, which must stop once shutdown begins.
        if (!frame_ || wxTheApp->IsScheduledForDestruction(frame_)) return;
        closePending_ = operation == "close";
        Publish();
        WXNOTE_TRACE("observer.ack", "\ttarget=%p\trequest=%llu\tok=%d", static_cast<void*>(frame_),
                     DiagnosticRequest(sequence_), result_ == "ok");
    } else {
        using enum Scintilla::Message;
        commandPending_ = false;
        // Automatic reloads can preserve the caret, clean save point and
        // even byte length while changing the document and its metadata.
        if (publishPending_ || frame_->Editor()->DocumentRevision() != lastDocumentRevision_ ||
            (frame_->Editor()->Send(GetModify) != 0) != lastDirty_ ||
            frame_->Editor()->SelectionRevision() != lastSelectionRevision_ ||
            (frame_->Editor()->Send(GetReadOnly) != 0) != lastReadOnly_ ||
            ObservePosition(frame_) != lastPositionStatus_ || frame_->IsActive() != lastActive_ ||
            (frame_->IsShown() && !frame_->IsIconized()) != lastShown_ || frame_->GetSize() != lastFrameSize_ ||
            frame_->InitialWindowPositionPending() != lastInitialWindowPositionPending_)
            Publish();
    }
    if (closePending_ && !publishPending_ && !publicationQueued_) {
        closePending_ = false;
        frame_->Close();
    }
}
