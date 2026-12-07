#include "native_key_helpers.h"
#include "app/localization.h"
#include "app/status_fields.h"
#include "file_helpers.h"
#include "settings/settings_store.h"
#include <commctrl.h>
#include <imm.h>
#include <wx/statusbr.h>

namespace {
using Scintilla::Message;
using Clock = std::chrono::steady_clock;
constexpr auto PhaseTimeout = std::chrono::seconds(5);
constexpr int PollMilliseconds = 30;

std::string Composition(HIMC context, DWORD field) {
    const auto bytes = ImmGetCompositionStringW(context, field, nullptr, 0);
    if (bytes <= 0) return {};
    std::wstring text(static_cast<size_t>(bytes) / sizeof(wchar_t), L'\0');
    const auto copied = ImmGetCompositionStringW(context, field, text.data(), bytes);
    if (copied <= 0) return {};
    text.resize(static_cast<size_t>(copied) / sizeof(wchar_t));
    return wxString(text).utf8_string();
}

class ImeModeChangeApp final : public wxApp {
public:
    bool OnInit() override {
        wxLog::SetActiveTarget(new wxLogStderr);
        if (!wxGetenv("WXNOTEPAD_TEST_PINYIN")) {
            std::puts("SKIP: real Microsoft Pinyin mode changes require WXNOTEPAD_TEST_PINYIN=1");
            result_ = 77;
            return true;
        }
        const int count = GetKeyboardLayoutList(0, nullptr);
        std::vector<HKL> layouts(static_cast<size_t>(count));
        GetKeyboardLayoutList(count, layouts.data());
        HKL chinese = nullptr;
        for (const auto layout : layouts)
            if (LOWORD(reinterpret_cast<uintptr_t>(layout)) == MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED))
                chinese = layout;
        if (!chinese) {
            std::puts("SKIP: an installed Simplified Chinese input method is required");
            result_ = 77;
            return true;
        }
        previousLayout_ = ActivateKeyboardLayout(chinese, 0);
        technology_ = argc > 1 ? wxAtoi(argv[1]) : 0;
        initiallyInline_ = argc > 2 ? wxAtoi(argv[2]) != 0 : true;
        language_ = argc > 3 ? wxAtoi(argv[3]) : 1033;
        AppLocalization::Initialize(static_cast<uint16_t>(language_));
        const auto configuration = TestFiles::TemporaryDirectory() / "Notepad4.ini";
        std::ofstream(configuration) << "[Settings]" << std::endl
                                     << "SaveSettings=0" << std::endl
                                     << "UseInlineIME=" << initiallyInline_ << std::endl
                                     << "RenderingTechnology=" << technology_ << std::endl;
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(configuration));
        frame_ = new EditorFrame(settings_.get());
        frame_->SetTitle("wxnotepad real active IME mode change");
        frame_->SetSize(900, 480);
        editor_ = frame_->Editor();
        window_ = static_cast<HWND>(editor_->GetHandle());
        Require(SetWindowSubclass(window_, Observe, 1, reinterpret_cast<DWORD_PTR>(this)), "observe real IME messages");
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

private:
    enum class Phase {
        Prepare,
        WaitComposition,
        NavigateMenu,
        CheckAttempt,
        WaitOutcome,
        CheckRetry,
        WaitUndo,
        WaitRedo,
        WaitFinalUndo
    };
    struct MenuStep {
        HMENU menu;
        UINT position;
        bool root;
    };
    static void Require(bool value, const char* message) {
        if (!value) throw std::runtime_error(message);
    }
    static LRESULT CALLBACK Observe(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data) {
        auto& app = *reinterpret_cast<ImeModeChangeApp*>(data);
        if (message == WM_IME_COMPOSITION) {
            if (const auto context = ImmGetContext(window)) {
                if (lParam & GCS_COMPSTR) app.preedit_ = Composition(context, GCS_COMPSTR);
                if (lParam & GCS_RESULTSTR) app.committed_ = Composition(context, GCS_RESULTSTR);
                ImmReleaseContext(window, context);
            }
        } else if (message == WM_IME_ENDCOMPOSITION) {
            app.preedit_.clear();
            ++app.ended_;
        }
        return DefSubclassProc(window, message, wParam, lParam);
    }
    void Key(WORD key, bool control = false) {
        Require(GetForegroundWindow() == frame_->GetHandle() && GetFocus() == window_,
                "physical key targets owned editor focus");
        std::vector<INPUT> input;
        const auto add = [&input](WORD key, DWORD flags) {
            INPUT event{};
            event.type = INPUT_KEYBOARD;
            event.ki.wVk = key;
            event.ki.dwFlags = flags;
            input.push_back(event);
        };
        if (control) add(VK_CONTROL, 0);
        add(key, 0);
        add(key, KEYEVENTF_KEYUP);
        if (control) add(VK_CONTROL, KEYEVENTF_KEYUP);
        Require(SendInput(static_cast<UINT>(input.size()), input.data(), sizeof(INPUT)) == input.size(),
                "physical keys delivered");
    }
    void Pinyin() {
        preedit_.clear();
        committed_.clear();
        ended_ = 0;
        for (const char key : std::string_view("NIHAO"))
            Key(key);
        Next(Phase::WaitComposition);
    }
    static size_t Position(wxMenu& menu, int command) {
        for (size_t index = 0; index < menu.GetMenuItemCount(); ++index)
            if (menu.FindItemByPosition(index)->GetId() == command) return index;
        throw std::runtime_error("actual native menu command position");
    }
    void PrepareMenu() {
        auto* bar = frame_->GetMenuBar();
        const int advancedId = bar->FindMenuItem(wxGetTranslation("Sett&ings"), wxGetTranslation("A&dvanced Settings"));
        Require(advancedId != wxNOT_FOUND, "localized Advanced Settings exists");
        auto* item = bar->FindItem(advancedId);
        auto* settings = item->GetMenu();
        auto* advanced = item->GetSubMenu();
        modeCommand_ = advanced->FindItem(wxGetTranslation("Use &Inline Mode IME"));
        Require(modeCommand_ != wxNOT_FOUND, "localized IME mode command exists");
        size_t settingsIndex = 0;
        while (settingsIndex < bar->GetMenuCount() && bar->GetMenu(settingsIndex) != settings)
            ++settingsIndex;
        Require(settingsIndex < bar->GetMenuCount(), "actual parent Settings menu is attached");
        menus_ = {
            {{GetMenu(static_cast<HWND>(frame_->GetHandle())), static_cast<UINT>(settingsIndex), true},
             {static_cast<HMENU>(settings->GetHMenu()), static_cast<UINT>(Position(*settings, advancedId)), false},
             {static_cast<HMENU>(advanced->GetHMenu()), static_cast<UINT>(Position(*advanced, modeCommand_)), false}}};
    }
    bool ClickMenu(size_t step) {
        const auto& item = menus_[step];
        RECT bounds{};
        if (!GetMenuItemRect(item.root ? static_cast<HWND>(frame_->GetHandle()) : nullptr, item.menu, item.position,
                             &bounds))
            return false;
        if (bounds.right <= bounds.left || bounds.bottom <= bounds.top) return false;
        const POINT point{(bounds.left + bounds.right) / 2, (bounds.top + bounds.bottom) / 2};
        const auto receiver = WindowFromPoint(point);
        DWORD pid = 0;
        GetWindowThreadProcessId(receiver, &pid);
        wchar_t className[128]{};
        GetClassNameW(receiver, className, 128);
        GUITHREADINFO info{sizeof(info)};
        Require(GetGUIThreadInfo(GetCurrentThreadId(), &info), "native menu readiness is observable");
        const auto state = GetMenuState(item.menu, item.position, MF_BYPOSITION);
        const auto observation =
            wxString::Format("step=%zu root=%d class=%s pid=%lu flags=%lu state=%u rect=%ld,%ld,%ld,%ld", step,
                             item.root, className, pid, info.flags, state, bounds.left, bounds.top, bounds.right,
                             bounds.bottom)
                .utf8_string();
        if (observation != lastMenuObservation_) {
            std::printf("MENU %s\n", observation.c_str());
            lastMenuObservation_ = observation;
        }
        if (pid != GetCurrentProcessId()) return false;
        if (!item.root && (std::wstring_view(className) != L"#32768" || !(info.flags & GUI_INMENUMODE))) return false;
        Require(GetForegroundWindow() == frame_->GetHandle(), "physical menu belongs to owned foreground process");
        POINT cursor{};
        Require(GetCursorPos(&cursor), "actual native pointer position is observable");
        if (cursor.x != point.x || cursor.y != point.y) {
            Require(SetCursorPos(point.x, point.y), "pointer reaches the actual displayed native item");
            return false;
        }
        if (!item.root && !(state & MF_HILITE)) return false;
        INPUT input[2]{};
        for (auto& event : input)
            event.type = INPUT_MOUSE;
        input[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
        input[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
        Require(SendInput(2, input, sizeof(INPUT)) == 2, "physical native menu click delivered");
        return true;
    }
    void OpenMenu(Phase after) {
        PrepareMenu();
        menuStep_ = 0;
        afterMenu_ = after;
        Next(Phase::NavigateMenu);
    }
    bool MenuClosed() const {
        GUITHREADINFO info{sizeof(info)};
        Require(GetGUIThreadInfo(GetCurrentThreadId(), &info), "actual menu-loop state is observable");
        return !(info.flags & GUI_INMENUMODE) && info.hwndFocus == window_;
    }
    void CheckMode(bool inlineMode) {
        frame_->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(editor_->Send(Message::GetIMEInteraction) == static_cast<intptr_t>(inlineMode) &&
                    frame_->GetMenuBar()->IsChecked(modeCommand_) == inlineMode,
                "native menu check and actual IME mode agree");
    }
    void Next(Phase phase) {
        phase_ = phase;
        deadline_ = Clock::now() + PhaseTimeout;
    }
    void Finish(int result) {
        result_ = result;
        timer_.Stop();
        if (const auto context = ImmGetContext(window_)) {
            ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
            ImmReleaseContext(window_, context);
        }
        RemoveWindowSubclass(window_, Observe, 1);
        frame_->Destroy();
        if (previousLayout_) ActivateKeyboardLayout(previousLayout_, 0);
        ExitMainLoop();
    }
    void Step();
    std::unique_ptr<SettingsStore> settings_;
    EditorFrame* frame_ = nullptr;
    EditorControl* editor_ = nullptr;
    HWND window_ = nullptr;
    HKL previousLayout_ = nullptr;
    wxTimer timer_;
    Clock::time_point deadline_;
    Phase phase_ = Phase::Prepare;
    Phase afterMenu_ = Phase::CheckAttempt;
    std::array<MenuStep, 3> menus_{};
    size_t menuStep_ = 0;
    int modeCommand_ = wxNOT_FOUND;
    int technology_ = 0, language_ = 1033, cycle_ = 0, ended_ = 0, result_ = 1;
    bool initiallyInline_ = true, naturallyEnded_ = false;
    std::string preedit_, committed_, beforeMenu_, lastMenuObservation_;
};

void ImeModeChangeApp::Step() {
    try {
        Require(Clock::now() < deadline_, "real IME mode-change phase finishes within five seconds");
        switch (phase_) {
        case Phase::Prepare: {
            if (GetForegroundWindow() != frame_->GetHandle() || GetFocus() != window_) return;
            PrepareMenu();
            CheckMode(initiallyInline_);
            Require(editor_->Send(Message::GetTechnology) == technology_, "actual requested renderer is active");
            const auto context = ImmGetContext(window_);
            Require(context != nullptr, "owned editor has a real input context");
            ImmSetOpenStatus(context, TRUE);
            DWORD conversion = 0, sentence = 0;
            ImmGetConversionStatus(context, &conversion, &sentence);
            ImmSetConversionStatus(context, conversion | IME_CMODE_NATIVE, sentence);
            ImmReleaseContext(window_, context);
            Pinyin();
            break;
        }
        case Phase::WaitComposition: {
            auto spelling = preedit_;
            std::erase(spelling, '\'');
            if (spelling != "nihao") return;
            Require(editor_->InputMethodComposing(),
                    "real Microsoft Pinyin composition is active before opening menus");
            beforeMenu_ = TestEditor::Text(editor_);
            Require(beforeMenu_ == (initiallyInline_ ? preedit_ : std::string{}),
                    "selected interaction places real preedit in the document or system window");
            OpenMenu(Phase::CheckAttempt);
            break;
        }
        case Phase::NavigateMenu:
            if (!ClickMenu(menuStep_)) return;
            if (++menuStep_ == menus_.size()) Next(afterMenu_);
            break;
        case Phase::CheckAttempt: {
            if (!MenuClosed()) return;
            const auto actual = editor_->Send(Message::GetIMEInteraction);
            if (!editor_->InputMethodComposing()) {
                if (actual == static_cast<intptr_t>(initiallyInline_)) return;
                CheckMode(!initiallyInline_);
                Require(ended_ && !committed_.empty() && TestEditor::Text(editor_) == committed_,
                        "composition naturally ended during menu opening and the command switches normally");
                naturallyEnded_ = true;
                std::puts("PASS: actual system-ended composition permits immediate normal mode selection");
                Key('Z', true);
                Next(Phase::WaitUndo);
                break;
            }
            const char* expected = language_ == 2052 ? "请先提交或取消当前输入法组合串，再切换模式。"
                                   : language_ == 1028
                                       ? "請先提交或取消目前的輸入法組合字串，再切換模式。"
                                       : "Commit or cancel the current IME input before switching modes.";
            const auto feedback = frame_->GetStatusBar()->GetStatusText(StatusField::Feedback);
            if (actual == static_cast<intptr_t>(initiallyInline_) && feedback != wxString::FromUTF8(expected)) return;
            CheckMode(initiallyInline_);
            Require(!ended_ && TestEditor::Text(editor_) == beforeMenu_ && !preedit_.empty(),
                    "blocked selection preserves the actual active composition and document bytes");
            Require(feedback == wxString::FromUTF8(expected),
                    "status bar explicitly explains submit/cancel and retry in the selected language");
            std::printf("PASS: active composition preserved technology=%d inline=%d language=%d cycle=%d feedback=%s\n",
                        technology_, initiallyInline_, language_, cycle_, feedback.utf8_string().c_str());
            Key(cycle_ == 0 ? VK_SPACE : VK_ESCAPE);
            Next(Phase::WaitOutcome);
            break;
        }
        case Phase::WaitOutcome:
            if (!ended_ || editor_->InputMethodComposing()) return;
            CheckMode(initiallyInline_);
            if (cycle_ == 0) {
                Require(!committed_.empty() && TestEditor::Text(editor_) == committed_,
                        "user Space commits the real IME result without an automatic deferred mode change");
            } else {
                Require(TestEditor::Text(editor_).empty() && !editor_->Send(Message::GetModify) &&
                            !editor_->Send(Message::CanUndo),
                        "user Escape cancels the composition and preserves the clean empty document");
            }
            OpenMenu(Phase::CheckRetry);
            break;
        case Phase::CheckRetry:
            if (!MenuClosed() || editor_->Send(Message::GetIMEInteraction) == static_cast<intptr_t>(initiallyInline_))
                return;
            CheckMode(!initiallyInline_);
            Require(!editor_->InputMethodComposing() &&
                        TestEditor::Text(editor_) == (cycle_ == 0 ? committed_ : std::string{}),
                    "retry after explicit submit or cancel switches immediately without changing document bytes");
            std::puts(cycle_ == 0 ? "PASS: actual mode-menu retry after Space commit"
                                  : "PASS: actual mode-menu retry after Escape cancellation");
            if (cycle_ == 1) {
                Finish(0);
                return;
            }
            Key('Z', true);
            Next(Phase::WaitUndo);
            break;
        case Phase::WaitUndo:
            if (!TestEditor::Text(editor_).empty()) return;
            Require(!editor_->Send(Message::GetModify) && editor_->Send(Message::CanRedo),
                    "one real Undo restores the document before the committed word after mode selection");
            Key('Y', true);
            Next(Phase::WaitRedo);
            break;
        case Phase::WaitRedo:
            if (TestEditor::Text(editor_) != committed_) return;
            Require(editor_->Send(Message::GetModify) && editor_->Send(Message::CanUndo),
                    "one real Redo restores the actual IME result after mode selection");
            if (naturallyEnded_) {
                Finish(0);
                return;
            }
            Key('Z', true);
            Next(Phase::WaitFinalUndo);
            break;
        case Phase::WaitFinalUndo:
            if (!TestEditor::Text(editor_).empty()) return;
            timer_.Stop();
            NativeSearch::Command(frame_, modeCommand_);
            CheckMode(initiallyInline_);
            TestEditor::ResetStream(editor_, "", 0, 0);
            ++cycle_;
            Pinyin();
            timer_.Start(PollMilliseconds);
            break;
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr,
                     "FAIL phase=%d cycle=%d technology=%d initial_inline=%d actual_mode=%lld composing=%d ended=%d "
                     "document=%s preedit=%s: %s\n",
                     static_cast<int>(phase_), cycle_, technology_, initiallyInline_,
                     static_cast<long long>(editor_->Send(Message::GetIMEInteraction)), editor_->InputMethodComposing(),
                     ended_, TestEditor::Text(editor_).c_str(), preedit_.c_str(), error.what());
        Finish(1);
    }
}
} // namespace
wxIMPLEMENT_APP(ImeModeChangeApp);
