// Independent stock-widget application: it does not link the editor or core.
#include <wx/wx.h>
#include <print>
#include <wx/ffile.h>
#include <wx/filename.h>
#include <wx/timer.h>
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <chrono>
#include <cstring>
#include <memory>
#include <string_view>
#include "native_focus_helpers.h"
#include "clipboard_protocol_probe.h"
#ifdef __WXMSW__
#include <richedit.h>
class NativePasteReservation final {
public:
    NativePasteReservation(HWND window, std::chrono::steady_clock::time_point deadline) {
        for (;;) {
            if (::OpenClipboard(window)) {
                acquired_ = true;
                break;
            }
            if (std::chrono::steady_clock::now() >= deadline) break;
            ::Sleep(RetryDelayMilliseconds);
        }
    }
    ~NativePasteReservation() {
        if (acquired_) ::CloseClipboard();
    }
    NativePasteReservation(const NativePasteReservation&) = delete;
    NativePasteReservation& operator=(const NativePasteReservation&) = delete;
    bool Acquired() const { return acquired_; }

private:
    static constexpr DWORD RetryDelayMilliseconds = 1;
    bool acquired_ = false;
};
class NativePasteText final : public wxTextCtrl {
public:
    using wxTextCtrl::wxTextCtrl;
    void PreparePaste(std::chrono::steady_clock::time_point deadline) {
        deadline_ = deadline;
        clipboardReady_ = false;
    }
    bool ClipboardReady() const { return clipboardReady_; }

protected:
    WXLRESULT MSWDefWindowProc(WXUINT message, WXWPARAM word, WXLPARAM parameter) override {
        if (message != WM_PASTE) return wxTextCtrl::MSWDefWindowProc(message, word, parameter);
        // wx first probes the clipboard to adjust the EDIT capacity. Reserve
        // access only afterward, immediately before its one native Paste.
        const NativePasteReservation clipboard(static_cast<HWND>(GetHandle()), deadline_);
        clipboardReady_ = clipboard.Acquired();
        if (!clipboardReady_) return 0;
        return wxTextCtrl::MSWDefWindowProc(message, word, parameter);
    }

private:
    std::chrono::steady_clock::time_point deadline_;
    bool clipboardReady_ = false;
};
#endif
#ifdef __WXGTK__
#include <gtk/gtk.h>
#ifdef GDK_WINDOWING_WAYLAND
#include <gdk/gdkwayland.h>
#endif
#endif

class PeerApp final : public wxApp {
public:
    bool OnInit() override {
        wxLog::SetActiveTarget(new wxLogStderr);
#ifdef __WXMSW__
        if (argc != 2 && argc != 3) return false;
        if (argc == 3 && (!wxString(argv[2]).ToULong(&foregroundRecipient_) || foregroundRecipient_ == 0 ||
                          foregroundRecipient_ == ASFW_ANY))
            return false;
#else
        if (argc != 2) return false;
#endif
        directory_ = argv[1];
        RecordStage("starting");
        frame_ = new wxFrame(nullptr, wxID_ANY, "wxnotepad clipboard test peer");
#ifdef __WXMSW__
        text_ = new NativePasteText(frame_, wxID_ANY, {}, wxDefaultPosition, wxSize(400, 180), wxTE_MULTILINE);
        // wx's optional length probe can fail while another process holds the
        // clipboard. Keep the stock EDIT able to receive every fixture size.
        text_->SetMaxLength(0);
#else
        text_ = new wxTextCtrl(frame_, wxID_ANY, {}, wxDefaultPosition, wxSize(400, 180), wxTE_MULTILINE);
#endif
        text_->Bind(wxEVT_KEY_UP, [this](wxKeyEvent& event) {
            ProbeKey("peer.key-up", event);
            if (event.GetKeyCode() == WXK_SHIFT) gestureReceived_ = true;
            event.Skip();
        });
        if (ClipboardProtocolProbe::Enabled()) {
            text_->Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& event) {
                ProbeKey("peer.key-down", event);
                event.Skip();
            });
        }
#ifdef __WXGTK__
        wxString deferRender;
        if (wxGetEnv("WXNOTEPAD_CLIPBOARD_DEFER_PEER_RENDER", &deferRender)) {
            // Let the ready-request timer run before the first GTK paint/map.
            // Native keyboard events and their original deadlines remain live.
            renderReadyAt_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
            g_idle_add_full(
                G_PRIORITY_DEFAULT,
                +[](gpointer owner) -> gboolean {
                    const auto* self = static_cast<PeerApp*>(owner);
                    return std::chrono::steady_clock::now() < self->renderReadyAt_ ? G_SOURCE_CONTINUE
                                                                                   : G_SOURCE_REMOVE;
                },
                this, nullptr);
        }
#endif
        frame_->Show();
        timer_.SetOwner(this);
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Poll(); });
        timer_.Start(20);
        started_ = std::chrono::steady_clock::now();
        return true;
    }

private:
    wxString directory_;
    wxFrame* frame_ = nullptr;
    wxTextCtrl* text_ = nullptr;
    wxTimer timer_;
    std::chrono::steady_clock::time_point started_;
    bool pendingPaste_ = false;
    wxString pendingCommand_;
    std::chrono::steady_clock::time_point activationStarted_;
    bool gestureRequested_ = false;
    bool gestureReceived_ = false;
    unsigned int pollDepth_ = 0;
#ifdef __WXMSW__
    DWORD foregroundRecipient_ = 0;
#endif
#ifdef __WXGTK__
    std::chrono::steady_clock::time_point renderReadyAt_;
#endif
    void Probe(const char* event, const wxString& detail = {}) const {
        if (!ClipboardProtocolProbe::Enabled()) return;
        ClipboardProtocolProbe::Record(
            event, wxString::Format("%s pending=%s gesture_requested=%d gesture_received=%d active=%d focus=%d "
                                    "focus_target=%p text_target=%p poll_depth=%u",
                                    detail, pendingCommand_, gestureRequested_, gestureReceived_,
                                    frame_ && frame_->IsActive(), text_ && text_->HasFocus(),
                                    static_cast<void*>(wxWindow::FindFocus()), static_cast<void*>(text_), pollDepth_));
    }
    void ProbeKey(const char* event, const wxKeyEvent& key) const {
        Probe(event, wxString::Format("key=%d modifiers=%d target=%p", key.GetKeyCode(), key.GetModifiers(),
                                      static_cast<void*>(key.GetEventObject())));
    }
    void RecordStage(const char* stage) const {
        Probe("peer.stage-begin", wxString::FromUTF8(stage));
        // wxMSW's asynchronous child does not inherit the caller's stderr.
        // Keep only protocol stages so a timeout can report where it stopped.
        wxFFile file(directory_ + "/peer-stage", "wb");
        if (file.IsOpened()) file.Write(wxString::FromUTF8(stage), wxConvUTF8);
        Probe("peer.stage-written", wxString::Format("%s opened=%d", stage, file.IsOpened()));
    }
    void Respond(const wxString& value) {
        Probe("peer.respond", wxString::Format("bytes=%zu", value.length()));
#ifdef __WXMSW__
        if (foregroundRecipient_) {
            const bool granted = NativeFocus::GrantTo(static_cast<HWND>(frame_->GetHandle()), foregroundRecipient_);
            wxFFile receipt(directory_ + "/peer-foreground", "wb");
            if (receipt.IsOpened())
                receipt.Write(wxString::Format("sender=%lu recipient=%lu granted=%d foreground=%p",
                                               GetCurrentProcessId(), foregroundRecipient_, granted,
                                               static_cast<void*>(GetForegroundWindow())),
                              wxConvUTF8);
        }
#endif
        RecordStage("writing-response");
        {
            wxFFile file(directory_ + "/response.tmp", "wb");
            file.Write(value, wxConvUTF8);
        }
        const bool published = wxRenameFile(directory_ + "/response.tmp", directory_ + "/response", true);
        RecordStage(published ? "response-published" : "response-rename-failed");
    }
    void ContinuePendingCommand() {
        wxString focusFile;
        const bool privateFocus = wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &focusFile);
        bool acknowledged = true;
        if (privateFocus && !gestureRequested_) {
            wxString pending;
            wxFFile file(focusFile, "rb");
            file.ReadAll(&pending);
            acknowledged = pending.empty();
        }
        // Raising this window can deliver native focus before the driver
        // claims its request. Keep that request until it is acknowledged so
        // a late claim cannot replace the following gesture with an empty file.
        if (!acknowledged || !HasNativeFocus()) {
            if (std::chrono::steady_clock::now() - activationStarted_ > std::chrono::seconds(3)) {
                Probe("peer.focus-expired", wxString::Format("acknowledged=%d", acknowledged));
                ClipboardProtocolProbe::Failure("endpoint=peer phase=focus command=" + pendingCommand_);
                pendingCommand_.clear();
                Respond("native focus unavailable");
            }
            return;
        }
        if (privateFocus) {
            // Focus can arrive before the compositor delivers a key serial.
            // Match the editor fixture: receive a native gesture before
            // changing Wayland clipboard ownership in this process too.
            if (!gestureRequested_) {
                gestureRequested_ = true;
                activationStarted_ = std::chrono::steady_clock::now();
                wxFFile file(focusFile, "wb");
                file.Write("gesture");
                Probe("peer.gesture-published");
                return;
            }
            if (!gestureReceived_) {
                if (std::chrono::steady_clock::now() - activationStarted_ > std::chrono::seconds(3)) {
                    Probe("peer.gesture-expired");
                    ClipboardProtocolProbe::Failure("endpoint=peer phase=gesture command=" + pendingCommand_);
                    pendingCommand_.clear();
                    Respond("native gesture unavailable");
                }
                return;
            }
            wxFFile file(focusFile, "wb");
        }
        const auto command = pendingCommand_;
        pendingCommand_.clear();
        frame_->SetTitle("wxnotepad clipboard test peer");
        Probe("peer.perform-begin", command);
        Perform(command);
        Probe("peer.perform-returned", command);
        return;
    }
    bool HasNativeFocus() const {
#ifdef __WXMSW__
        if (GetForegroundWindow() != static_cast<HWND>(frame_->GetHandle())) return false;
#endif
        return frame_->IsActive() && text_->HasFocus();
    }
    void Poll() {
        struct PollScope {
            unsigned int& depth;
            explicit PollScope(unsigned int& value) : depth(value) { ++depth; }
            ~PollScope() { --depth; }
        } pollScope(pollDepth_);
        if (pollDepth_ > 1) Probe("peer.poll-reentered");
        if (std::chrono::steady_clock::now() - started_ > std::chrono::seconds(180)) {
            Probe("peer.lifetime-expired");
            frame_->Destroy();
            ExitMainLoop();
            return;
        }
#if defined(__WXGTK__) && defined(GDK_WINDOWING_WAYLAND)
        if (pendingCommand_ == "ready") {
            if (!gtk_widget_has_focus(text_->GetConnectWidget())) return;
            pendingCommand_.clear();
            Respond("ready");
            return;
        }
#endif
        if (!pendingCommand_.empty()) {
            ContinuePendingCommand();
            return;
        }
        // GTK delivers the native clipboard request asynchronously.
        if (pendingPaste_ && !text_->GetValue().empty()) {
            pendingPaste_ = false;
            Respond(text_->GetValue());
            return;
        }
        const auto request = directory_ + "/request";
        if (!wxFileExists(request)) return;
        RecordStage("reading-request");
        wxString command;
        {
            wxFFile file(request, "rb");
            file.ReadAll(&command, wxConvUTF8);
        }
        // A failed paste must remain failed, but must not strand the owned
        // peer when its caller unwinds and asks it to quit.
        if (pendingPaste_ && command != "quit") return;
        wxRemoveFile(request);
        Probe("peer.request-claimed", command);
        RecordStage("request-claimed");
        if (command == "copy" || command == "wxcopy" || command == "nontext" || command == "paste" ||
            command.StartsWith("rtf-") || command.StartsWith("shape") || command.StartsWith("utility-")) {
            frame_->SetTitle(wxString::Format("wxnotepad clipboard focus: peer [%lu]", wxGetProcessId()));
            wxString focusFile;
            if (wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &focusFile)) {
                wxFFile file(focusFile, "wb");
                wxString deferClaim;
                file.Write(wxGetEnv("WXNOTEPAD_CLIPBOARD_DEFER_PEER_FOCUS_CLAIM", &deferClaim) ? "peer-deferred"
                                                                                               : "peer");
            }
            RecordStage("raising-peer");
            frame_->Raise();
            text_->SetFocus();
            activationStarted_ = std::chrono::steady_clock::now();
            gestureRequested_ = false;
            gestureReceived_ = false;
            pendingCommand_ = command;
            RecordStage("waiting-for-focus");
            return;
        }
        Perform(command);
    }
    void UtilityFormats() {
#ifdef __WXMSW__
        if (!::OpenClipboard(static_cast<HWND>(frame_->GetHandle()))) {
            Respond("failed");
            return;
        }
        const bool any = ::CountClipboardFormats() != 0;
        ::CloseClipboard();
#elif defined(__WXGTK__)
        GdkAtom* targets = nullptr;
        gint count = 0;
        const bool any =
            gtk_clipboard_wait_for_targets(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), &targets, &count) && count > 0;
        g_free(static_cast<void*>(targets));
#endif
        Respond(any ? "data" : "empty");
    }
    void UtilityEmpty() {
#ifdef __WXMSW__
        if (!::OpenClipboard(static_cast<HWND>(frame_->GetHandle()))) {
            Respond("failed");
            return;
        }
        const bool cleared = ::EmptyClipboard() != 0;
        ::CloseClipboard();
#elif defined(__WXGTK__)
        auto* clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
        const GtkTargetEntry targets{};
        const bool cleared = gtk_clipboard_set_with_data(
            clipboard, &targets, 0,
            [](GtkClipboard*, GtkSelectionData*, guint, gpointer) {
                // A zero-target offer has no payload to provide.
            },
            nullptr, nullptr);
        gtk_clipboard_clear(clipboard);
#endif
        Respond(cleared ? "ready" : "failed");
    }
    void ReadRichText() {
        RecordStage("reading-native-rtf");
        std::string rtf;
#ifdef __WXMSW__
        if (!::OpenClipboard(static_cast<HWND>(frame_->GetHandle()))) {
            Respond("failed");
            return;
        }
        const auto format = ::RegisterClipboardFormatW(L"Rich Text Format");
        const bool onlyRtf = ::CountClipboardFormats() == 1 && ::EnumClipboardFormats(0) == format;
        const auto memory = onlyRtf ? ::GetClipboardData(format) : nullptr;
        if (const auto* bytes = static_cast<const char*>(::GlobalLock(memory))) {
            const auto* terminator = static_cast<const char*>(std::memchr(bytes, 0, ::GlobalSize(memory)));
            if (terminator) rtf.assign(bytes, terminator);
            ::GlobalUnlock(memory);
        }
        ::CloseClipboard();
#elif defined(__WXGTK__)
        auto* clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
        GdkAtom* targets = nullptr;
        gint count = 0;
        bool onlyRtf = gtk_clipboard_wait_for_targets(clipboard, &targets, &count);
        for (gint index = 0; onlyRtf && index < count; ++index) {
            const std::unique_ptr<char, decltype(&g_free)> name(gdk_atom_name(targets[index]), &g_free);
            const std::string_view target(name.get());
            onlyRtf = target == "text/rtf" || target == "TIMESTAMP" || target == "TARGETS" || target == "MULTIPLE" ||
                      target == "SAVE_TARGETS";
        }
        g_free(static_cast<void*>(targets));
        if (onlyRtf) {
            const auto target = gdk_atom_intern_static_string("text/rtf");
            auto* data = gtk_clipboard_wait_for_contents(clipboard, target);
            if (data) {
                const auto length = gtk_selection_data_get_length(data);
                if (length > 0) rtf.assign(reinterpret_cast<const char*>(gtk_selection_data_get_data(data)), length);
                gtk_selection_data_free(data);
            }
        }
#endif
        if (rtf.empty()) {
            Respond("missing or additional native formats");
            return;
        }
        wxFFile file(directory_ + "/received.txt", "wb");
        if (file.Write(rtf.data(), rtf.size()) != rtf.size() || !file.Close()) {
            Respond("failed");
            return;
        }
        Respond("rtf");
    }
#ifdef __WXMSW__
    bool PasteRichText() {
        wxTextCtrl rich(frame_, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize, wxTE_MULTILINE | wxTE_RICH2);
        const auto hwnd = static_cast<HWND>(rich.GetHandle());
        const auto format = ::RegisterClipboardFormatW(L"Rich Text Format");
        if (!::SendMessageW(hwnd, EM_CANPASTE, format, 0)) return false;
        ::SendMessageW(hwnd, EM_PASTESPECIAL, format, 0);
        wxTextAttr style;
        const auto text = rich.GetValue();
        return text.StartsWith("int value = 42;") && text.Contains(wxString::FromUTF8("中文 😀")) &&
               rich.GetStyle(0, style) && style.GetTextColour() == wxColour(0, 0, 255);
    }
#endif
    void ReadShape(const wxString& command) {
        RecordStage("reading-clipboard-shape");
        wxString shape = "stream";
        wxString text;
#ifdef __WXMSW__
        if (!::OpenClipboard(static_cast<HWND>(frame_->GetHandle()))) {
            Respond("failed");
            return;
        }
        // Observe the native payload before wxTextDataObject normalizes EOLs.
        RecordStage("reading-native-text");
        const auto memory = ::GetClipboardData(CF_UNICODETEXT);
        RecordStage("native-text-received");
        const auto* bytes = static_cast<const wchar_t*>(::GlobalLock(memory));
        if (!bytes) {
            ::CloseClipboard();
            Respond("failed");
            return;
        }
        const auto capacity = ::GlobalSize(memory) / sizeof(wchar_t);
        size_t length = 0;
        if (command == "utility-raw") {
            length = capacity;
            while (length && bytes[length - 1] == L'\0')
                --length;
        } else {
            while (length < capacity && bytes[length] != L'\0')
                ++length;
        }
        text = wxString(bytes, length);
        ::GlobalUnlock(memory);
        if (::IsClipboardFormatAvailable(::RegisterClipboardFormatW(L"MSDEVLineSelect")) &&
            ::IsClipboardFormatAvailable(
                ::RegisterClipboardFormatW(L"VisualStudioEditorOperationsLineCutCopyClipboardTag")))
            shape = "line";
        if (::IsClipboardFormatAvailable(::RegisterClipboardFormatW(L"MSDEVColumnSelect"))) {
            const auto memory = ::GetClipboardData(::RegisterClipboardFormatW(L"Borland IDE Block Type"));
            const auto* bytes = static_cast<const unsigned char*>(::GlobalLock(memory));
            if (bytes && ::GlobalSize(memory) == 1 && bytes[0] == 2) shape = "rectangle";
            if (bytes) ::GlobalUnlock(memory);
        }
        ::CloseClipboard();
#elif defined(__WXGTK__)
        auto* clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
        Probe("peer.utf8-wait-begin", command);
        auto* data = gtk_clipboard_wait_for_contents(clipboard, gdk_atom_intern_static_string("UTF8_STRING"));
        Probe("peer.utf8-wait-returned", wxString::Format("received=%d", data != nullptr));
        if (!data) {
            Respond("failed");
            return;
        }
        int length = gtk_selection_data_get_length(data);
        const auto* bytes = reinterpret_cast<const char*>(gtk_selection_data_get_data(data));
        std::println(stderr, "Native peer UTF8_STRING length={:d} tail={:d},{:d}", length,
                     length >= 2 ? bytes[length - 2] : -1, length >= 1 ? bytes[length - 1] : -1);
        if (length >= 2 && bytes[length - 1] == '\0' && bytes[length - 2] == '\n') {
            shape = "rectangle";
            --length;
        }
        if (command == "utility-read") {
            const auto* end = static_cast<const char*>(std::memchr(bytes, '\0', length));
            if (end) length = static_cast<int>(end - bytes);
        }
        text = wxString::FromUTF8(bytes, length);
        gtk_selection_data_free(data);
        Probe("peer.shape-targets-begin", command);
        if (shape != "rectangle" &&
            gtk_clipboard_wait_is_target_available(clipboard, gdk_atom_intern_static_string("MSDEVLineSelect")) &&
            gtk_clipboard_wait_is_target_available(
                clipboard, gdk_atom_intern_static_string("VisualStudioEditorOperationsLineCutCopyClipboardTag")))
            shape = "line";
        Probe("peer.shape-targets-returned", shape);
#endif
        wxFFile file(directory_ + "/received.txt", "wb");
        if (!file.Write(text, wxConvUTF8)) {
            Respond("failed");
            return;
        }
        file.Close();
        Respond(shape);
    }
    void OfferShape(const wxString& command) {
        const bool rectangle = command == "shape-rectangle" || command == "shape-both" ||
                               command == "utility-offer-rectangle" || command == "utility-offer-both";
        const bool line = command == "shape-line" || command == "shape-both" || command == "utility-offer-line" ||
                          command == "utility-offer-both";
        const bool vsLine = command == "shape-vsline" || command == "utility-offer-vsline";
        wxString text = wxString::FromUTF8(rectangle ? "中文\tX\n日本\tY\n" : "中文\tX\n日本\tY");
        if (command.StartsWith("utility-offer")) {
            wxFFile file(directory_ + "/offer.txt", "rb");
            if (!file.IsOpened()) {
                Respond("failed");
                return;
            }
            std::string bytes(static_cast<size_t>(file.Length()), '\0');
            if (file.Read(bytes.data(), bytes.size()) != bytes.size()) {
                Respond("failed");
                return;
            }
            text = wxString::FromUTF8(bytes.data(), bytes.size());
        }
        PublishShape(command, text, rectangle, line, vsLine);
    }
    void PublishShape([[maybe_unused]] const wxString& command, const wxString& text, bool rectangle, bool line,
                      bool vsLine) {
#ifdef __WXMSW__
        if (!::OpenClipboard(static_cast<HWND>(frame_->GetHandle()))) {
            Respond("failed");
            return;
        }
        const auto value = text.ToStdWstring();
        auto memory = ::GlobalAlloc(GMEM_MOVEABLE, (value.size() + 1) * sizeof(wchar_t));
        auto* bytes = ::GlobalLock(memory);
        if (!bytes) {
            if (memory) ::GlobalFree(memory);
            ::CloseClipboard();
            Respond("failed");
            return;
        }
        std::memcpy(bytes, value.c_str(), (value.size() + 1) * sizeof(wchar_t));
        ::GlobalUnlock(memory);
        if (!::EmptyClipboard() || !::SetClipboardData(CF_UNICODETEXT, memory)) {
            ::GlobalFree(memory);
            ::CloseClipboard();
            Respond("failed");
            return;
        }
        const auto tag = [](const wchar_t* name) { ::SetClipboardData(::RegisterClipboardFormatW(name), nullptr); };
        if (rectangle) tag(L"MSDEVColumnSelect");
        if (line) tag(L"MSDEVLineSelect");
        if (vsLine) tag(L"VisualStudioEditorOperationsLineCutCopyClipboardTag");
        if (command == "shape-borland" || command == "shape-malformed") {
            memory = ::GlobalAlloc(GMEM_MOVEABLE, 1);
            auto* marker = static_cast<unsigned char*>(::GlobalLock(memory));
            if (marker) {
                *marker = command == "shape-borland" ? 2 : 1;
                ::GlobalUnlock(memory);
                if (!::SetClipboardData(::RegisterClipboardFormatW(L"Borland IDE Block Type"), memory))
                    ::GlobalFree(memory);
            } else if (memory) {
                ::GlobalFree(memory);
            }
        }
        ::CloseClipboard();
#elif defined(__WXGTK__)
        const auto utf8 = text.ToUTF8();
        auto value = std::make_unique<std::string>(utf8.data(), utf8.length());
        if (rectangle) value->push_back('\0');
        auto* list = gtk_target_list_new(nullptr, 0);
        gtk_target_list_add_text_targets(list, 0);
        if (line) gtk_target_list_add(list, gdk_atom_intern_static_string("MSDEVLineSelect"), 0, 1);
        if (vsLine)
            gtk_target_list_add(
                list, gdk_atom_intern_static_string("VisualStudioEditorOperationsLineCutCopyClipboardTag"), 0, 1);
        gint count = 0;
        auto* targets = gtk_target_table_new_from_list(list, &count);
        const bool copied = gtk_clipboard_set_with_data(
            gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), targets, count,
            [](GtkClipboard*, GtkSelectionData* data, guint info, gpointer owner) {
                const auto* value = static_cast<const std::string*>(owner);
                if (info)
                    gtk_selection_data_set(data, gtk_selection_data_get_target(data), 8, nullptr, 0);
                else
                    gtk_selection_data_set_text(data, value->data(), static_cast<int>(value->size()));
            },
            [](GtkClipboard*, gpointer owner) {
                const std::unique_ptr<std::string> released(static_cast<std::string*>(owner));
            },
            value.get());
        gtk_target_table_free(targets, count);
        gtk_target_list_unref(list);
        if (!copied) {
            Respond("failed");
            return;
        }
        value.release(); // GTK releases the payload through its clear callback.
#endif
        Respond("ready");
    }
    void OfferNonText() {
        wxClipboardLocker lock;
        if (!lock) {
            Respond("failed");
            return;
        }
        auto object = std::make_unique<wxCustomDataObject>(wxDataFormat("application/x-wxnotepad-test"));
        object->SetData(5, "owned");
#ifdef __WXMSW__
        // wxMSW adopts the object only after OleSetClipboard succeeds.
        const bool copied = wxTheClipboard->SetData(object.get());
        if (copied) object.release();
#else
        // wxGTK adopts the object before claiming the native selection.
        const bool copied = wxTheClipboard->SetData(object.release());
#endif
        Respond(copied ? "ready" : "failed");
    }
    void Perform(const wxString& command) {
        if (command == "utility-formats") {
            UtilityFormats();
        } else if (command == "utility-empty") {
            UtilityEmpty();
        } else if (command == "rtf-read") {
            ReadRichText();
#ifdef __WXMSW__
        } else if (command == "rtf-paste") {
            Respond(PasteRichText() ? "rtf-pasted" : "formatted paste differs");
#endif
        } else if (command == "shape-read" || command == "utility-read" || command == "utility-raw") {
            ReadShape(command);
        } else if (command.StartsWith("shape-") || command.StartsWith("utility-offer")) {
            OfferShape(command);
        } else if (command == "ready") {
#if defined(__WXGTK__) && defined(GDK_WINDOWING_WAYLAND)
            // A Wayland peer can answer IPC before its first map takes focus.
            // Finish that takeover before the parent activates the editor.
            if (GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(text_->GetConnectWidget())) &&
                !gtk_widget_has_focus(text_->GetConnectWidget())) {
                pendingCommand_ = command;
                return;
            }
#endif
            Respond("ready");
        } else if (command == "wxcopy") {
            wxClipboardLocker lock;
            Respond(!(!lock) && wxTheClipboard->SetData(
                                    new wxTextDataObject(wxString::FromUTF8("peer English 中文 😀\n第二行\nlast")))
                        ? "ready"
                        : "failed");
        } else if (command == "nontext") {
            OfferNonText();
        } else if (command == "copy") {
            text_->SetValue(wxString::FromUTF8("peer English 中文 😀\n第二行\nlast"));
            text_->SelectAll();
            text_->Copy();
            Respond("ready");
        } else if (command == "paste") {
            text_->Clear();
            pendingPaste_ = true;
            RecordStage("pasting-native-text");
#ifdef __WXMSW__
            auto* nativeText = static_cast<NativePasteText*>(text_);
            nativeText->PreparePaste(activationStarted_ + std::chrono::seconds(3));
#endif
            text_->Paste();
            RecordStage("native-paste-returned");
#ifdef __WXMSW__
            if (!nativeText->ClipboardReady()) {
                pendingPaste_ = false;
                Respond("native clipboard unavailable");
            }
#endif
#ifdef __WXMSW__
        } else if (command == "hold") {
            Respond(::OpenClipboard(static_cast<HWND>(frame_->GetHandle())) ? "held" : "failed");
        } else if (command == "release") {
            ::CloseClipboard();
            Respond("released");
#endif
        } else if (command == "quit") {
            Probe("peer.quit-begin");
            Respond("bye");
            frame_->Destroy();
            ExitMainLoop();
            Probe("peer.quit-returned");
        }
    }
};
wxIMPLEMENT_APP(PeerApp);
