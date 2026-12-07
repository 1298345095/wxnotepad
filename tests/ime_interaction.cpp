#include "native_key_helpers.h"
#include "settings/settings_store.h"
#include "file_helpers.h"
#include <wx/wx.h>
#include <imm.h>
#include <commctrl.h>
#include <chrono>
#include <array>
#include <vector>

namespace {
using Scintilla::Message;
using Clock = std::chrono::steady_clock;

std::string Composition(HIMC context, DWORD field) {
    const LONG bytes = ImmGetCompositionStringW(context, field, nullptr, 0);
    if (bytes <= 0) return {};
    std::wstring text(static_cast<size_t>(bytes) / sizeof(wchar_t), L'\0');
    const LONG copied = ImmGetCompositionStringW(context, field, text.data(), static_cast<DWORD>(bytes));
    if (copied <= 0) return {};
    text.resize(static_cast<size_t>(copied) / sizeof(wchar_t));
    return wxString(text).utf8_string();
}

class ImeInteractionApp final : public wxApp {
public:
    bool OnInit() override {
        wxLog::SetActiveTarget(new wxLogStderr);
        if (!wxGetenv("WXNOTEPAD_TEST_PINYIN")) {
            std::puts("SKIP: set WXNOTEPAD_TEST_PINYIN=1 with native Pinyin and an available input desktop");
            result_ = 77;
            return true;
        }
        const int count = GetKeyboardLayoutList(0, nullptr);
        std::vector<HKL> layouts(static_cast<size_t>(count));
        GetKeyboardLayoutList(count, layouts.data());
        HKL chinese = nullptr;
        for (const auto layout : layouts) {
            if (LOWORD(reinterpret_cast<uintptr_t>(layout)) == MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED)) {
                chinese = layout;
                break;
            }
        }
        if (!chinese) {
            std::puts("SKIP: native composition requires an installed Simplified Chinese input method");
            result_ = 77;
            return true;
        }
        previous_ = GetForegroundWindow();
        previousLayout_ = ActivateKeyboardLayout(chinese, 0);
        requestedTechnology_ = argc > 1 ? wxAtoi(argv[1]) : 0;
        inlineMode_ = argc > 2 ? wxAtoi(argv[2]) != 0 : true;
        const auto configuration = TestFiles::TemporaryDirectory() / "Notepad4.ini";
        std::ofstream(configuration) << "[Settings]" << std::endl
                                     << "SaveSettings=0" << std::endl
                                     << "UseInlineIME=" << inlineMode_ << std::endl
                                     << "RenderingTechnology=" << requestedTechnology_ << std::endl
                                     << "EscFunction=0" << std::endl;
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(configuration));
        frame_ = new EditorFrame(settings_.get());
        frame_->SetTitle("wxnotepad real Pinyin interaction modes");
        frame_->SetSize(440, 300);
        editor_ = frame_->Editor();
        focusFrame_ = new wxFrame(frame_, wxID_ANY, "Owned IME focus peer", wxDefaultPosition, wxSize(220, 100));
        focusTarget_ = new wxButton(focusFrame_, wxID_ANY, "IME focus target");
        window_ = static_cast<HWND>(editor_->GetHandle());
        if (!SetWindowSubclass(window_, Observe, 1, reinterpret_cast<DWORD_PTR>(this))) return false;
        frame_->Show();
        frame_->Raise();
        NativeFocus::Activate(static_cast<HWND>(frame_->GetHandle()), window_);
        timer_.SetOwner(this);
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Step(); }, timer_.GetId());
        deadline_ = Clock::now() + std::chrono::seconds(5);
        timer_.Start(30);
        return true;
    }
    int OnRun() override {
        if (result_ == 77) return result_;
        wxApp::OnRun();
        return result_;
    }
    int OnExit() override { return result_; }

private:
    enum Phase {
        PrepareInteraction,
        CancelWithHeldEscape,
        VerifyHeldEscapeCancellation,
        CommitWithSpace,
        VerifySpaceCommit,
        VerifyCommitUndo,
        VerifyCommitRedo,
        CompleteWithMouse,
        VerifyMouseCommit,
        VerifyMouseUndo,
        CompleteWithFocusLoss,
        VerifyFocusCommit,
        VerifyFocusUndo,
        CancelWithCompletion,
        VerifyCompletionCoexistence,
    };
    static LRESULT CALLBACK Observe(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data) {
        auto* app = reinterpret_cast<ImeInteractionApp*>(data);
        if (message == WM_IME_COMPOSITION) {
            const auto context = ImmGetContext(window);
            const auto flags = static_cast<uintptr_t>(lParam);
            if (flags & GCS_COMPSTR) app->preedit_ = Composition(context, GCS_COMPSTR);
            if (flags & GCS_RESULTSTR) app->committed_ = Composition(context, GCS_RESULTSTR);
            ImmReleaseContext(window, context);
        }
        if (message == WM_IME_ENDCOMPOSITION) {
            app->preedit_.clear();
            ++app->ended_;
        }
        return DefSubclassProc(window, message, wParam, lParam);
    }
    void Require(bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    }
    void Key(WORD code, bool control = false) {
        Require(GetForegroundWindow() == frame_->GetHandle() && GetFocus() == window_,
                "physical input remains confined to the owned focused editor");
        std::vector<INPUT> events;
        const auto add = [&events](WORD key, DWORD flags) {
            INPUT input{};
            input.type = INPUT_KEYBOARD;
            input.ki.wVk = key;
            input.ki.dwFlags = flags;
            events.push_back(input);
        };
        if (control) add(VK_CONTROL, 0);
        add(code, 0);
        add(code, KEYEVENTF_KEYUP);
        if (control) add(VK_CONTROL, KEYEVENTF_KEYUP);
        Require(SendInput(static_cast<UINT>(events.size()), events.data(), sizeof(INPUT)) == events.size(),
                "native keyboard input is delivered");
    }
    void Pinyin() {
        preedit_.clear();
        committed_.clear();
        constexpr WORD keys[] = {'N', 'I', 'H', 'A', 'O'};
        for (const WORD key : keys)
            Key(key);
    }
    void HeldEscape() {
        Require(GetForegroundWindow() == frame_->GetHandle() && GetFocus() == window_,
                "held Escape starts only in the owned focused editor");
        constexpr size_t RepeatedKeyDowns = 7;
        std::array<INPUT, RepeatedKeyDowns + 1> events{};
        for (auto& input : events) {
            input.type = INPUT_KEYBOARD;
            input.ki.wVk = VK_ESCAPE;
        }
        events.back().ki.dwFlags = KEYEVENTF_KEYUP;
        Require(SendInput(static_cast<UINT>(events.size()), events.data(), sizeof(INPUT)) == events.size(),
                "one held Escape sequence includes repeated keydowns and its real keyup");
        std::printf("ESCAPE action=None repeated_keydowns=%zu keyup=1 ended_before=%d\n", RepeatedKeyDowns, ended_);
    }
    void CandidateGeometry() {
        const auto position = static_cast<intptr_t>(prefix_.size());
        const auto x = editor_->Send(Message::PointXFromPosition, 0, position);
        const auto y = editor_->Send(Message::PointYFromPosition, 0, position);
        const auto context = ImmGetContext(window_);
        Require(context != nullptr, "real Pinyin owns an input context");
        CANDIDATEFORM candidate{};
        const bool read = ImmGetCandidateWindow(context, 0, &candidate);
        ImmReleaseContext(window_, context);
        Require(read && candidate.dwStyle == CFS_EXCLUDE && candidate.ptCurrentPos.x == x &&
                    candidate.rcArea.left == x && candidate.rcArea.top == y &&
                    candidate.rcArea.bottom > candidate.rcArea.top,
                "actual IMM candidate excludes the original insertion caret line in either mode");
        std::printf("CANDIDATE technology=%d inline=%d anchor=%lld,%lld requested=%ld,%ld exclude=%ld,%ld,%ld,%ld\n",
                    requestedTechnology_, inlineMode_, static_cast<long long>(x), static_cast<long long>(y),
                    candidate.ptCurrentPos.x, candidate.ptCurrentPos.y, candidate.rcArea.left, candidate.rcArea.top,
                    candidate.rcArea.right, candidate.rcArea.bottom);
    }
    void ResetPrefix() {
        const auto end = static_cast<intptr_t>(prefix_.size());
        TestEditor::ResetStream(editor_, prefix_.c_str(), end, end);
    }
    void Next() {
        ++phase_;
        deadline_ = Clock::now() + std::chrono::seconds(5);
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
        if (IsWindow(previous_)) SetForegroundWindow(previous_);
        ExitMainLoop();
    }
    void Step() {
        try {
            Require(Clock::now() < deadline_, "native IME phase completes within its deadline");
            switch (phase_) {
            case PrepareInteraction: {
                if (GetForegroundWindow() != frame_->GetHandle() || GetFocus() != window_) return;
                timer_.Stop();
                Require(editor_->Send(Message::GetTechnology) == requestedTechnology_ &&
                            editor_->Send(Message::GetIMEInteraction) == static_cast<intptr_t>(inlineMode_),
                        "original INI startup applies actual requested rendering and IME interaction");
                const int command = frame_->GetMenuBar()->FindMenuItem("Settings", "Use Inline Mode IME");
                Require(command != wxNOT_FOUND, "actual Advanced Settings mode command is available");
                NativeSearch::Command(frame_, command);
                NativeSearch::Command(frame_, command);
                Require(editor_->Send(Message::GetIMEInteraction) == static_cast<intptr_t>(inlineMode_),
                        "actual native menu round trip retains requested interaction before composition");
                timer_.Start(30);
                editor_->Send(Message::SetMarginTypeN, 0, static_cast<intptr_t>(Scintilla::MarginType::Number));
                editor_->Send(Message::SetMarginWidthN, 0, 60);
                editor_->Send(Message::SetWrapMode, static_cast<intptr_t>(Scintilla::Wrap::Word));
                const auto textStyle = editor_->Send(Message::GetStyleIndexAt, 0);
                const auto width = editor_->Send(Message::TextWidth, textStyle, reinterpret_cast<intptr_t>("x"));
                Require(width > 0, "the native editor measures the controlled prefix glyph");
                const auto left = editor_->Send(Message::PointXFromPosition, 0, 0);
                const auto available = editor_->GetClientSize().x - left - editor_->Send(Message::GetMarginRight);
                prefix_ = std::string(static_cast<size_t>(std::max<intptr_t>(1, available / width - 2)), 'x');
                ResetPrefix();
                editor_->Refresh(false);
                editor_->Update();
                std::printf("PREP technology=%d inline=%d style=%lld glyph=%lld available=%lld prefix=%zu wraps=%lld\n",
                            requestedTechnology_, inlineMode_, static_cast<long long>(textStyle),
                            static_cast<long long>(width), static_cast<long long>(available), prefix_.size(),
                            static_cast<long long>(editor_->Send(Message::WrapCount, 0)));
                Require(editor_->Send(Message::WrapCount, 0) == 1,
                        "the actual application font places the controlled prefix on one visual line before IME");
                const auto context = ImmGetContext(window_);
                ImmSetOpenStatus(context, TRUE);
                DWORD conversion = 0, sentence = 0;
                ImmGetConversionStatus(context, &conversion, &sentence);
                ImmSetConversionStatus(context, conversion | IME_CMODE_NATIVE, sentence);
                ImmReleaseContext(window_, context);
                Pinyin();
                Next();
                break;
            }
            case CancelWithHeldEscape:
            case CommitWithSpace:
            case CompleteWithMouse:
            case CompleteWithFocusLoss: {
                auto spelling = preedit_;
                std::erase(spelling, '\'');
                if (spelling != "nihao") return;
            }
                Require(editor_->InputMethodComposing() &&
                            TestEditor::Text(editor_) == (inlineMode_ ? prefix_ + preedit_ : prefix_),
                        "real Inline preedit belongs to editor text; Windowed preedit stays in the system window");
                frame_->UpdateWindowUI(wxUPDATE_UI_RECURSE);
                {
                    const auto actualMode = editor_->Send(Message::GetIMEInteraction);
                    const int command = frame_->GetMenuBar()->FindMenuItem("Settings", "Use Inline Mode IME");
                    const bool checked = frame_->GetMenuBar()->IsChecked(command);
                    std::printf("STATE phase=%d requested_inline=%d actual_mode=%lld menu_checked=%d "
                                "document_bytes=%zu preedit_bytes=%zu\n",
                                phase_, inlineMode_, static_cast<long long>(actualMode), checked,
                                TestEditor::Text(editor_).size(), preedit_.size());
                    Require(actualMode == static_cast<intptr_t>(inlineMode_) && checked == inlineMode_,
                            "every actual Pinyin phase retains the selected native mode and truthful menu check");
                }
                CandidateGeometry();
                editor_->Refresh(false);
                editor_->Update();
                Require(inlineMode_ ? editor_->Send(Message::WrapCount, 0) > 1
                                    : editor_->Send(Message::WrapCount, 0) == 1,
                        "only Inline preedit changes the normal document wrapping");
                std::puts("PASS: real native preedit uses the selected interaction and candidate anchor");
                if (phase_ == CompleteWithFocusLoss) {
                    focusFrame_->Show();
                    NativeFocus::Activate(static_cast<HWND>(focusFrame_->GetHandle()),
                                          static_cast<HWND>(focusTarget_->GetHandle()));
                } else if (phase_ == CompleteWithMouse) {
                    const int x = static_cast<int>(editor_->Send(Message::PointXFromPosition, 0, 0)) + 1;
                    const int y = static_cast<int>(editor_->Send(Message::PointYFromPosition, 0, 0) +
                                                   editor_->Send(Message::TextHeight, 0) / 2);
                    SendMessageW(window_, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
                    SendMessageW(window_, WM_LBUTTONUP, 0, MAKELPARAM(x, y));
                } else {
                    if (phase_ == CancelWithHeldEscape)
                        HeldEscape();
                    else
                        Key(VK_SPACE);
                }
                Next();
                break;
            case VerifyHeldEscapeCancellation:
                if (!ended_) return;
                Require(TestEditor::Text(editor_) == prefix_ && !editor_->Send(Message::GetModify) &&
                            !editor_->Send(Message::CanUndo),
                        "native cancellation restores text, save point and undo history");
                Require(!frame_->IsIconized() && GetFocus() == window_,
                        "default Escape action preserves native editor focus after held-key cancellation");
                std::printf("PASS: actual held Escape cancellation preserves history ended=%d\n", ended_);
                ended_ = 0;
                Pinyin();
                Next();
                break;
            case VerifySpaceCommit:
                if (committed_.empty() || !ended_) return;
                Require(TestEditor::Text(editor_) == prefix_ + committed_,
                        "native result is committed exactly once with original Unicode bytes");
                Key('Z', true);
                Next();
                break;
            case VerifyCommitUndo:
                if (TestEditor::Text(editor_) != prefix_) return;
                Require(!editor_->Send(Message::GetModify) && editor_->Send(Message::CanRedo),
                        "one native Undo restores the document before the committed word");
                Key('Y', true);
                Next();
                break;
            case VerifyCommitRedo:
                if (TestEditor::Text(editor_) != prefix_ + committed_) return;
                Require(editor_->Send(Message::GetCurrentPos) ==
                                static_cast<intptr_t>(prefix_.size() + committed_.size()) &&
                            editor_->Send(Message::GetAnchor) == editor_->Send(Message::GetCurrentPos),
                        "Redo restores the caret after the committed native word");
                std::puts("PASS: real native commit, single Undo and Redo");
                ResetPrefix();
                ended_ = 0;
                Pinyin();
                Next();
                break;
            case VerifyMouseCommit:
                if (committed_.empty() || !ended_) return;
                Require(TestEditor::Text(editor_) == prefix_ + committed_ &&
                            editor_->Send(Message::GetCurrentPos) == 0 && editor_->Send(Message::GetAnchor) == 0,
                        "native mouse down completes composition before moving the selection");
                // A directed mouse message bypasses TSF's physical-input path.
                // Clear its remaining keyboard state before the next scenario.
                Key(VK_ESCAPE);
                editor_->Send(Message::Undo);
                Next();
                break;
            case VerifyMouseUndo:
                if (TestEditor::Text(editor_) != prefix_) return;
                Require(!editor_->Send(Message::GetModify), "one Undo removes the mouse-completed IME word");
                std::puts("PASS: native mouse completion, click selection and single Undo");
                ResetPrefix();
                ended_ = 0;
                Pinyin();
                Next();
                break;
            case VerifyFocusCommit:
                if (committed_.empty() || !ended_) return;
                Require(TestEditor::Text(editor_) == prefix_ + committed_ && GetFocus() == focusTarget_->GetHandle(),
                        "native focus loss completes composition at its original position");
                focusFrame_->Hide();
                NativeFocus::Activate(static_cast<HWND>(frame_->GetHandle()), window_);
                Require(GetFocus() == window_, "actual editor focus is restored after the independent peer");
                editor_->Send(Message::Undo);
                Next();
                break;
            case VerifyFocusUndo:
                if (TestEditor::Text(editor_) != prefix_) return;
                Require(!editor_->Send(Message::GetModify), "one Undo removes the focus-completed IME word");
                std::puts("PASS: native focus completion and single Undo");
                prefix_ = "al";
                ResetPrefix();
                editor_->Send(Message::AutoCSetSeparator, ' ');
                editor_->Send(Message::AutoCShow, 2, reinterpret_cast<intptr_t>("alpha alpine"));
                Require(editor_->Send(Message::AutoCActive), "real completion is open before Pinyin starts");
                ended_ = 0;
                Pinyin();
                Next();
                break;
            case CancelWithCompletion: {
                auto spelling = preedit_;
                std::erase(spelling, '\'');
                if (spelling != "nihao") return;
                Require(TestEditor::Text(editor_) == (inlineMode_ ? prefix_ + preedit_ : prefix_),
                        "open completion does not replace actual Pinyin preedit with its candidate");
                Key(VK_ESCAPE);
                Next();
                break;
            }
            case VerifyCompletionCoexistence:
                if (!ended_) return;
                Require(TestEditor::Text(editor_) == "al" && !editor_->Send(Message::GetModify),
                        "Pinyin cancellation preserves the completion root and save point");
                editor_->Send(Message::AutoCCancel);
                editor_->Send(Message::AutoCSetSeparator, ' ');
                editor_->Send(Message::AutoCShow, 2, reinterpret_cast<intptr_t>("alpha alpine"));
                editor_->Send(Message::AutoCComplete);
                Require(TestEditor::Text(editor_) == "alpha",
                        "completion still inserts its word after Pinyin cancellation");
                editor_->Send(Message::Undo);
                Require(TestEditor::Text(editor_) == "al" && !editor_->Send(Message::GetModify),
                        "one public Undo restores the original completion root after IME coexistence");
                std::puts("PASS: real Pinyin and ordinary completion coexist with independent cancellation and Undo");
                Finish(0);
                break;
            }
        } catch (const std::exception& error) {
            std::fprintf(stderr, "FAIL: phase=%d preedit_bytes=%zu committed_bytes=%zu: %s\n", phase_, preedit_.size(),
                         committed_.size(), error.what());
            Finish(1);
        }
    }
    std::unique_ptr<SettingsStore> settings_;
    EditorFrame* frame_ = nullptr;
    wxFrame* focusFrame_ = nullptr;
    EditorControl* editor_ = nullptr;
    wxButton* focusTarget_ = nullptr;
    HWND window_ = nullptr;
    HWND previous_ = nullptr;
    HKL previousLayout_ = nullptr;
    int requestedTechnology_ = 0;
    bool inlineMode_ = true;
    wxTimer timer_;
    Clock::time_point deadline_;
    std::string prefix_, preedit_, committed_;
    int phase_ = PrepareInteraction, ended_ = 0, result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(ImeInteractionApp);
