#include "native_key_helpers.h"
#include "native_ime_helpers.h"
#include "file_helpers.h"
#include "settings/settings_store.h"
#include <commctrl.h>
#include <imm.h>
#include <array>
#include <fstream>
#include <memory>
#include <string_view>

namespace {
using Scintilla::Message;
using Clock = std::chrono::steady_clock;
constexpr auto PhaseTimeout = std::chrono::seconds(5);
constexpr int PollMilliseconds = 30;
constexpr int InsertionByte = 4;
constexpr UINT_PTR ObserverId = 326;
constexpr std::string_view Original = "abc \xd7\x90\xd7\x91\xd7\x92 123";

std::string Hex(std::string_view text) {
    constexpr char digits[] = "0123456789abcdef";
    std::string hex;
    for (const unsigned char value : text) {
        hex += digits[value >> 4];
        hex += digits[value & 15];
    }
    return hex;
}
std::string Insert(std::string_view text) {
    return std::string(Original.substr(0, InsertionByte)) + std::string(text) +
           std::string(Original.substr(InsertionByte));
}

// Observe IMM in the same process as the actual editor. A foreign-process
// ImmGetCompositionString call cannot replace these genuine message observations.
class ImeLifecycleApp final : public wxApp {
public:
    bool OnInit() override {
        wxLog::SetActiveTarget(new wxLogStderr);
        const auto layout = NativeIme::PreparePinyinLayout(
            result_, NativeIme::LayoutMatch::Last, "SKIP: real Pinyin requires WXNOTEPAD_TEST_PINYIN=1",
            "SKIP: an installed Simplified Chinese input method is required");
        if (!layout) return true;
        previousForeground_ = GetForegroundWindow();
        previousLayout_ = ActivateKeyboardLayout(layout, 0);
        NativeIme::Require(argc == 4, "renderer, interaction and owned evidence directory are required");
        technology_ = wxAtoi(argv[1]);
        inline_ = wxAtoi(argv[2]) != 0;
        directory_ = std::filesystem::path(argv[3].ToStdWstring());
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(directory_ / "wxnotepad.ini"));
        frame_ = new EditorFrame(settings_.get());
        frame_->SetTitle("wxnotepad real Pinyin editor direction lifecycle");
        frame_->SetSize(900, 480);
        editor_ = frame_->Editor();
        window_ = static_cast<HWND>(editor_->GetHandle());
        NativeIme::Require(frame_->Open(TestFiles::Filename(directory_ / "mixed.txt")).status == OpenStatus::Opened,
                           "open independent UTF-16LE BOM sample");
        NativeIme::Require(SetWindowSubclass(window_, Observe, ObserverId, reinterpret_cast<DWORD_PTR>(this)),
                           "observe actual native IME messages");
        frame_->Show();
        NativeFocus::Activate(static_cast<HWND>(frame_->GetHandle()), window_);
        timer_.SetOwner(this);
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Step(); }, timer_.GetId());
        Next(Phase::Prepare);
        timer_.Start(PollMilliseconds);
        return true;
    }
    int OnRun() override {
        if (result_ == 77) return result_;
        wxApp::OnRun();
        return result_;
    }
    int OnExit() override { return result_; }

private:
    enum class Phase {
        Prepare,
        Position,
        Preedit,
        Menu,
        AfterMenuClick,
        Leaf,
        Space,
        SaveCommit,
        Undo,
        SaveOriginal,
        SecondPreedit,
        Cancel,
        SaveCancelled
    };
    struct MenuStep {
        HMENU menu;
        UINT position;
    };
    static void Require(bool value, const char* message) { NativeIme::Require(value, message); }
    static LRESULT CALLBACK Observe(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data) {
        auto& app = *reinterpret_cast<ImeLifecycleApp*>(data);
        NativeIme::ObserveComposition(window, message, lParam, app.preedit_, app.committed_, app.ended_);
        return DefSubclassProc(window, message, wParam, lParam);
    }
    void Next(Phase phase) {
        phase_ = phase;
        deadline_ = Clock::now() + PhaseTimeout;
    }
    bool Focused() const { return GetForegroundWindow() == frame_->GetHandle() && GetFocus() == window_; }
    bool ClickTitleBar() {
        const auto frame = static_cast<HWND>(frame_->GetHandle());
        if (!IsWindowVisible(frame) || !IsWindowEnabled(frame) || IsIconic(frame)) return false;
        TITLEBARINFO title{sizeof(title)};
        Require(GetTitleBarInfo(frame, &title), "read the actual owned title bar bounds");
        const auto& bounds = title.rcTitleBar;
        if (bounds.right <= bounds.left || bounds.bottom <= bounds.top) return false;
        const POINT point{(bounds.left + bounds.right) / 2, (bounds.top + bounds.bottom) / 2};
        if (WindowFromPoint(point) != frame) return false;
        DWORD process = 0;
        GetWindowThreadProcessId(frame, &process);
        Require(process == GetCurrentProcessId(), "activation pointer targets this fixture's owned frame");
        Require(SendMessageW(frame, WM_NCHITTEST, 0, MAKELPARAM(point.x, point.y)) == HTCAPTION,
                "activation click targets the title bar rather than an editor or caption button");
        activationCaret_ = editor_->Send(Message::GetCurrentPos);
        activationAnchor_ = editor_->Send(Message::GetAnchor);
        Require(SetCursorPos(point.x, point.y), "move to the actual owned title bar");
        // Shell_TrayWnd held foreground after the first serial subject. One
        // real title-bar click activates this frame without editing the sample.
        // Use the same physical press/release packet as the native menu driver.
        INPUT input[2]{};
        for (auto& event : input)
            event.type = INPUT_MOUSE;
        input[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
        input[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
        Require(SendInput(2, input, sizeof(INPUT)) == 2, "deliver one real owned title-bar activation click");
        std::printf("PREPARE owned title-bar click frame=%p point=%ld,%ld\n", static_cast<void*>(frame), point.x,
                    point.y);
        std::fflush(stdout);
        return true;
    }
    void Key(WORD key, bool control = false) {
        Require(Focused(), "physical keyboard targets the owned editor");
        std::vector<INPUT> input;
        const auto add = [&input](WORD code, DWORD flags) {
            INPUT event{};
            event.type = INPUT_KEYBOARD;
            event.ki.wVk = code;
            event.ki.wScan = static_cast<WORD>(MapVirtualKeyW(code, MAPVK_VK_TO_VSC));
            if (code == VK_HOME || code == VK_RIGHT) flags |= KEYEVENTF_EXTENDEDKEY;
            event.ki.dwFlags = flags;
            input.push_back(event);
        };
        if (control) add(VK_CONTROL, 0);
        add(key, 0);
        add(key, KEYEVENTF_KEYUP);
        if (control) add(VK_CONTROL, KEYEVENTF_KEYUP);
        Require(SendInput(static_cast<UINT>(input.size()), input.data(), sizeof(INPUT)) == input.size(),
                "physical keyboard input is delivered");
    }
    void Pinyin() {
        Require(Focused(), "real Pinyin input targets the owned focused editor");
        preedit_.clear();
        committed_.clear();
        ended_ = 0;
        Key('N');
        Key('I');
    }
    bool Spelling() const {
        auto spelling = preedit_;
        std::erase(spelling, '\'');
        return spelling == "ni";
    }
    void SameContext() const {
        Require(window_ == editor_->GetHandle() && IsWindow(window_), "direction keeps the original editor HWND");
        Require(frame_->DocumentEncoding() == FileEncoding::Utf16Le && frame_->DocumentHasBom(),
                "direction preserves the document encoding and BOM");
        Require(editor_->Send(Message::GetTechnology) == technology_, "direction preserves the selected renderer");
        const auto context = ImmGetContext(window_);
        Require(context && context == context_, "direction keeps this editor's original native HIMC");
        ImmReleaseContext(window_, context);
        Require(GetKeyboardLayout(0) == keyboard_, "direction keeps the actual Pinyin keyboard layout");
    }
    void Snapshot(const char* name) {
        SameContext();
        const auto context = ImmGetContext(window_);
        const auto current = NativeIme::Composition(context, GCS_COMPSTR);
        ImmReleaseContext(window_, context);
        std::ofstream out(directory_ / (std::string(name) + ".json"), std::ios::binary);
        out << "{\"stage\":\"" << name << "\",\"hwnd\":" << reinterpret_cast<uintptr_t>(window_)
            << ",\"himc\":" << reinterpret_cast<uintptr_t>(context_)
            << ",\"keyboard_layout\":" << reinterpret_cast<uintptr_t>(keyboard_)
            << ",\"composing\":" << editor_->InputMethodComposing() << ",\"preedit_hex\":\"" << Hex(preedit_)
            << "\",\"imm_preedit_hex\":\"" << Hex(current) << "\",\"committed_hex\":\"" << Hex(committed_)
            << "\",\"ended\":" << ended_ << ",\"document_hex\":\"" << Hex(TestEditor::Text(editor_))
            << "\",\"dirty\":" << editor_->Send(Message::GetModify)
            << ",\"can_undo\":" << editor_->Send(Message::CanUndo)
            << ",\"can_redo\":" << editor_->Send(Message::CanRedo)
            << ",\"technology\":" << editor_->Send(Message::GetTechnology)
            << ",\"bidirectional\":" << editor_->Send(Message::GetBidirectional)
            << ",\"ime_interaction\":" << editor_->Send(Message::GetIMEInteraction)
            << ",\"editor_exstyle\":" << GetWindowLongPtrW(window_, GWL_EXSTYLE) << "}\n";
        Require(out.good(), "retain UTF-8 native lifecycle evidence");
        std::printf("CHECKPOINT %s composing=%d ended=%d text=%s preedit=%s\n", name, editor_->InputMethodComposing(),
                    ended_, Hex(TestEditor::Text(editor_)).c_str(), Hex(preedit_).c_str());
        std::fflush(stdout);
    }
    bool FindMenu(HMENU menu, UINT id) {
        for (int index = 0; index < GetMenuItemCount(menu); ++index) {
            const auto child = GetSubMenu(menu, index);
            steps_.push_back({menu, static_cast<UINT>(index)});
            if ((!child && GetMenuItemID(menu, index) == id) || (child && FindMenu(child, id))) return true;
            steps_.pop_back();
        }
        return false;
    }
    bool Presented(size_t step, RECT& bounds) const {
        const auto& item = steps_[step];
        if (!GetMenuItemRect(step == 0 ? static_cast<HWND>(frame_->GetHandle()) : nullptr, item.menu, item.position,
                             &bounds) ||
            bounds.right <= bounds.left || bounds.bottom <= bounds.top)
            return false;
        const POINT point{(bounds.left + bounds.right) / 2, (bounds.top + bounds.bottom) / 2};
        const auto receiver = WindowFromPoint(point);
        DWORD pid = 0;
        GetWindowThreadProcessId(receiver, &pid);
        wchar_t name[64]{};
        GetClassNameW(receiver, name, 64);
        return pid == GetCurrentProcessId() && (step == 0 || std::wstring_view(name) == L"#32768");
    }
    bool ClickMenu() {
        RECT bounds{};
        if (!Presented(menuStep_, bounds)) return false;
        Require(GetForegroundWindow() == frame_->GetHandle(), "menu input stays in the owned foreground frame");
        const auto& item = steps_[menuStep_];
        MENUITEMINFOW information{sizeof(information)};
        information.fMask = MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_SUBMENU;
        Require(GetMenuItemInfoW(item.menu, item.position, TRUE, &information), "read actual native menu item fields");
        // GetMenuState's popup high byte is a child count, not item type flags.
        // Read fType/fState separately, as in the packaged Native menu driver.
        Require(!(information.fType & MFT_SEPARATOR) && !(information.fState & MFS_DISABLED),
                "actual direction menu target is available");
        const POINT point{(bounds.left + bounds.right) / 2, (bounds.top + bounds.bottom) / 2};
        POINT cursor{};
        Require(GetCursorPos(&cursor), "observe native pointer readiness");
        if (point.x != cursor.x || point.y != cursor.y) {
            Require(SetCursorPos(point.x, point.y), "move to the displayed native menu item");
            return false;
        }
        if (menuStep_ && !(information.fState & MFS_HILITE)) return false;
        if (menuStep_ + 1 == steps_.size())
            Require(!information.hSubMenu && information.wID == nativeCommand_,
                    "physical leaf click activates the exact direction command");
        INPUT input[2]{};
        for (auto& event : input)
            event.type = INPUT_MOUSE;
        input[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
        input[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
        Require(SendInput(2, input, sizeof(INPUT)) == 2, "deliver physical native direction menu click");
        return true;
    }
    bool MenuClosed() const {
        GUITHREADINFO info{sizeof(info)};
        Require(GetGUIThreadInfo(GetCurrentThreadId(), &info), "observe actual native menu-loop closure");
        return !(info.flags & GUI_INMENUMODE) && Focused();
    }
    bool BytesEqual(const char* file) const {
        return TestFiles::Bytes(directory_ / "mixed.txt") == TestFiles::Bytes(directory_ / file);
    }
    void Save() { Key('S', true); }
    void CaptureFocusFailure() const {
        const auto frame = static_cast<HWND>(frame_->GetHandle());
        const auto foreground = GetForegroundWindow();
        DWORD foregroundPid = 0;
        const auto foregroundThread = GetWindowThreadProcessId(foreground, &foregroundPid);
        wchar_t foregroundClass[128]{};
        GetClassNameW(foreground, foregroundClass, static_cast<int>(std::size(foregroundClass)));
        GUITHREADINFO thread{sizeof(thread)};
        const bool read = GetGUIThreadInfo(GetCurrentThreadId(), &thread) != FALSE;
        const auto error = read ? ERROR_SUCCESS : GetLastError();
        std::ofstream out(directory_ / "failure-native-focus.json", std::ios::binary);
        out << "{\"phase\":" << static_cast<int>(phase_) << ",\"menu_step\":" << menuStep_
            << ",\"frame\":" << reinterpret_cast<uintptr_t>(frame)
            << ",\"editor\":" << reinterpret_cast<uintptr_t>(window_)
            << ",\"foreground\":" << reinterpret_cast<uintptr_t>(foreground) << ",\"foreground_pid\":" << foregroundPid
            << ",\"foreground_thread\":" << foregroundThread << ",\"foreground_class_utf8_hex\":\""
            << Hex(wxString(foregroundClass).utf8_string())
            << "\",\"local_active\":" << reinterpret_cast<uintptr_t>(GetActiveWindow())
            << ",\"local_focus\":" << reinterpret_cast<uintptr_t>(GetFocus()) << ",\"gui_thread_read\":" << read
            << ",\"gui_thread_error\":" << error << ",\"gui_active\":" << reinterpret_cast<uintptr_t>(thread.hwndActive)
            << ",\"gui_focus\":" << reinterpret_cast<uintptr_t>(thread.hwndFocus)
            << ",\"gui_caret\":" << reinterpret_cast<uintptr_t>(thread.hwndCaret)
            << ",\"gui_menu_owner\":" << reinterpret_cast<uintptr_t>(thread.hwndMenuOwner)
            << ",\"gui_flags\":" << thread.flags << ",\"frame_visible\":" << (IsWindowVisible(frame) != FALSE)
            << ",\"frame_enabled\":" << (IsWindowEnabled(frame) != FALSE)
            << ",\"frame_iconic\":" << (IsIconic(frame) != FALSE)
            << ",\"editor_exists\":" << (IsWindow(window_) != FALSE)
            << ",\"editor_visible\":" << (IsWindowVisible(window_) != FALSE)
            << ",\"editor_enabled\":" << (IsWindowEnabled(window_) != FALSE) << "}\n";
        if (!out.good()) std::fputs("CAPTURE: could not retain native focus failure\n", stderr);
    }
    void Finish(int result) {
        result_ = result;
        timer_.Stop();
        RemoveWindowSubclass(window_, Observe, ObserverId);
        if (previousLayout_) ActivateKeyboardLayout(previousLayout_, 0);
        if (result == 0)
            frame_->Close();
        else
            frame_->Destroy();
        if (IsWindow(previousForeground_)) SetForegroundWindow(previousForeground_);
    }
    void Step();
    std::filesystem::path directory_;
    std::unique_ptr<SettingsStore> settings_;
    EditorFrame* frame_ = nullptr;
    EditorControl* editor_ = nullptr;
    HWND window_ = nullptr, previousForeground_ = nullptr;
    HIMC context_ = nullptr;
    HKL keyboard_ = nullptr, previousLayout_ = nullptr;
    wxTimer timer_;
    Clock::time_point deadline_;
    Phase phase_ = Phase::Prepare;
    std::vector<MenuStep> steps_;
    size_t menuStep_ = 0;
    UINT nativeCommand_ = 0;
    int technology_ = 0, ended_ = 0, result_ = 1;
    bool inline_ = true;
    bool activationClickSent_ = false;
    intptr_t activationCaret_ = 0, activationAnchor_ = 0;
    std::string preedit_, committed_, beforeLeaf_, beforeLeafPreedit_, resultText_;
    int beforeLeafEnded_ = 0;
};

void ImeLifecycleApp::Step() {
    try {
        Require(Clock::now() < deadline_, "real Pinyin lifecycle phase completes within five seconds");
        switch (phase_) {
        case Phase::Prepare: {
            if (!activationClickSent_) {
                activationClickSent_ = ClickTitleBar();
                return;
            }
            if (!Focused()) return;
            Require(editor_->Send(Message::GetCurrentPos) == activationCaret_ &&
                        editor_->Send(Message::GetAnchor) == activationAnchor_,
                    "title-bar activation preserves the original caret and selection before the initial checkpoint");
            Require(editor_->Send(Message::GetTechnology) == technology_ &&
                        editor_->Send(Message::GetIMEInteraction) == static_cast<intptr_t>(inline_),
                    "imported renderer and real interaction mode are active");
            Require(TestEditor::Text(editor_) == Original && !editor_->Send(Message::CanUndo),
                    "independently loaded sample starts clean with empty history");
            context_ = ImmGetContext(window_);
            Require(context_ != nullptr, "focused editor has a native input context");
            Require(ImmSetOpenStatus(context_, TRUE), "open installed Pinyin for this editor");
            DWORD conversion = 0, sentence = 0;
            Require(ImmGetConversionStatus(context_, &conversion, &sentence), "read native IME conversion mode");
            // As in the existing Pinyin fixtures, genuine ni preedit below
            // establishes that native input preparation succeeded.
            ImmSetConversionStatus(context_, conversion | IME_CMODE_NATIVE, sentence);
            ImmReleaseContext(window_, context_);
            keyboard_ = GetKeyboardLayout(0);
            Snapshot("initial");
            // Ctrl+Home plus the four known Latin-prefix positions: actual native navigation,
            // not a selection setter or a simulated composition message.
            Key(VK_HOME, true);
            for (int index = 0; index < InsertionByte; ++index)
                Key(VK_RIGHT);
            Next(Phase::Position);
            break;
        }
        case Phase::Position:
            if (editor_->Send(Message::GetCurrentPos) != InsertionByte) return;
            Pinyin();
            Next(Phase::Preedit);
            break;
        case Phase::Preedit: {
            if (!Spelling() || !editor_->InputMethodComposing()) return;
            Require(TestEditor::Text(editor_) == (inline_ ? Insert("ni") : std::string(Original)),
                    "genuine preedit is tentative inline text or external Windowed text");
            Snapshot("before-menu");
            const auto label = technology_ == 0 ? "Edit Window" : "Right to Left";
            const int command = frame_->GetMenuBar()->FindMenuItem("Settings", label);
            Require(command != wxNOT_FOUND, "actual canonical direction leaf exists");
            nativeCommand_ = static_cast<UINT>(static_cast<unsigned short>(command));
            Require(FindMenu(GetMenu(static_cast<HWND>(frame_->GetHandle())), nativeCommand_) && steps_.size() == 4,
                    "direction uses Settings / Advanced Settings / backend group / leaf");
            Next(Phase::Menu);
            break;
        }
        case Phase::Menu:
            if (!ClickMenu()) return;
            Next(menuStep_ + 1 == steps_.size() ? Phase::Leaf : Phase::AfterMenuClick);
            break;
        case Phase::AfterMenuClick: {
            RECT bounds{};
            if (!Presented(menuStep_ + 1, bounds)) return;
            if (menuStep_ == 0) Snapshot("after-settings-open");
            if (menuStep_ == 1) {
                Snapshot("after-common-navigation");
                Require(TestEditor::Text(editor_) == Insert("ni"), "common menu navigation retains logical ni bytes");
                Require(inline_ ? editor_->InputMethodComposing() && Spelling() && !ended_
                                : !editor_->InputMethodComposing() && ended_ && committed_ == "ni",
                        "original Inline stays live; Windowed naturally commits ni before the direction command");
            }
            if (menuStep_ == 2) {
                Snapshot("before-direction-leaf");
                beforeLeaf_ = TestEditor::Text(editor_);
                beforeLeafPreedit_ = preedit_;
                beforeLeafEnded_ = ended_;
            }
            ++menuStep_;
            Next(Phase::Menu);
            break;
        }
        case Phase::Leaf:
            if (!MenuClosed()) return;
            if (technology_ == 0) {
                if (!(GetWindowLongPtrW(window_, GWL_EXSTYLE) & WS_EX_LAYOUTRTL)) return;
                Require(editor_->Send(Message::GetBidirectional) == 0, "GDI keeps core bidi disabled");
            } else {
                if (editor_->Send(Message::GetBidirectional) != 2) return;
                Require(!(GetWindowLongPtrW(window_, GWL_EXSTYLE) & WS_EX_LAYOUTRTL),
                        "DirectWrite RTL uses bidi rather than GDI viewport mirroring");
            }
            Snapshot("after-direction-leaf");
            Require(TestEditor::Text(editor_) == beforeLeaf_ && preedit_ == beforeLeafPreedit_ &&
                        ended_ == beforeLeafEnded_,
                    "direction leaf itself neither commits nor cancels the active native composition");
            Require(editor_->InputMethodComposing() == inline_,
                    "direction preserves post-navigation composition state");
            Key(VK_SPACE);
            resultText_ = inline_ ? Insert("\xe4\xbd\xa0") : Insert("ni ");
            Next(Phase::Space);
            break;
        case Phase::Space:
            if (TestEditor::Text(editor_) != resultText_ || editor_->InputMethodComposing()) return;
            Snapshot("after-space");
            Require(editor_->Send(Message::CanUndo), "real Space result has normal Undo history");
            Save();
            Next(Phase::SaveCommit);
            break;
        case Phase::SaveCommit:
            if (!BytesEqual("expected-commit.bin")) return;
            std::filesystem::copy_file(directory_ / "mixed.txt", directory_ / "saved-commit.bin");
            Key('Z', true);
            Next(Phase::Undo);
            break;
        case Phase::Undo:
            if (TestEditor::Text(editor_) != Original) return;
            Snapshot("after-one-undo");
            Require(!editor_->Send(Message::CanUndo) && editor_->Send(Message::CanRedo),
                    "one native Undo removes only the genuine commit plus ordinary Windowed Space");
            Save();
            Next(Phase::SaveOriginal);
            break;
        case Phase::SaveOriginal:
            if (!BytesEqual("expected-original.bin") || editor_->Send(Message::GetModify)) return;
            std::filesystem::copy_file(directory_ / "mixed.txt", directory_ / "saved-undo.bin");
            Pinyin();
            Next(Phase::SecondPreedit);
            break;
        case Phase::SecondPreedit:
            if (!Spelling() || !editor_->InputMethodComposing()) return;
            Snapshot("second-active-preedit");
            Key(VK_ESCAPE);
            Next(Phase::Cancel);
            break;
        case Phase::Cancel:
            if (!ended_ || editor_->InputMethodComposing()) return;
            Snapshot("after-escape");
            Require(TestEditor::Text(editor_) == Original && !editor_->Send(Message::GetModify) &&
                        !editor_->Send(Message::CanUndo),
                    "Escape cancels only the second preedit without a document edit");
            Save();
            Next(Phase::SaveCancelled);
            break;
        case Phase::SaveCancelled:
            if (!BytesEqual("expected-original.bin")) return;
            std::filesystem::copy_file(directory_ / "mixed.txt", directory_ / "saved-cancel.bin");
            Snapshot("final");
            std::puts(
                "PASS: genuine Pinyin direction lifecycle, original HWND/HIMC, commit/Undo/cancel and saved bytes");
            Finish(0);
            break;
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL renderer=%d inline=%d phase=%d: %s\n", technology_, inline_,
                     static_cast<int>(phase_), error.what());
        try {
            CaptureFocusFailure();
        } catch (const std::exception& capture) {
            std::fprintf(stderr, "CAPTURE: native focus failure: %s\n", capture.what());
        }
        if (context_) {
            try {
                Snapshot("failure-before-cleanup");
            } catch (const std::exception& capture) {
                std::fprintf(stderr, "CAPTURE: %s\n", capture.what());
            }
        }
        Finish(1);
    }
}
} // namespace
wxIMPLEMENT_APP(ImeLifecycleApp);
