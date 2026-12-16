#include "diagnostics/print.h"
#include "editor/editor_core.h"
#include "editor/platform/clipboard.h"
#include "editor/platform/text_measurement.h"
#include "completion_allocation_fault.h"
#include "file_helpers.h"
#include "syntax/syntax_scheme.h"
#include <SciLexer.h>
#include "native_key_helpers.h"
#include "native_paint_helpers.h"
#include "native_renderer_helpers.h"
#include <wx/dcgraph.h>
#include <wx/dcmemory.h>
#include <array>
#include <chrono>
#include <cstdio>
#include <print>
#include <cstdlib>
#include <exception>
#include <new>
#include <utility>
#include <vector>

// Observe the production paint state without adding an application test API.
struct EditorCoreObservation {
    static bool ExternalDrop(EditorControl& editor, intptr_t offset, intptr_t virtualSpace, std::string_view text) {
        return editor.core_->DropTextAt({editor.DocumentRevision(), offset, virtualSpace}, text, false);
    }
    static bool DropSelection(EditorControl& editor, intptr_t offset = 0, intptr_t virtualSpace = 0, bool move = true) {
        auto& core = *editor.core_;
        core.dragSource_ = core.CaptureEditTarget();
        core.inDragDrop = decltype(core.inDragDrop)::dragging;
        const bool accepted = core.DropTextAt({editor.DocumentRevision(), offset, virtualSpace}, "offer", move);
        core.inDragDrop = decltype(core.inDragDrop)::none;
        core.dragSource_.reset();
        return accepted;
    }
    static bool Paste(EditorControl& editor, EditorClipboard::ReadResult& text, bool append) {
        using Placement = EditorControl::Core::PastePlacement;
        return editor.core_->RunNativeOperation([&] {
            editor.core_->PasteText(text, std::nullopt, append ? Placement::AppendWithNewlines : Placement::Selection);
        });
    }
    static bool ApplySwap(EditorControl& editor, const std::string& text) {
        return editor.core_->RunNativeOperation(
            [&] { editor.core_->ApplySwap(text, static_cast<intptr_t>(text.size())); });
    }
    static void SetRaw(EditorControl& editor, NativeByteSnapshot raw) {
        editor.core_->SetInitialNativeBytes(std::move(raw));
    }
    static bool PaintIdle(const EditorControl& editor) {
        return editor.core_->paintState == decltype(editor.core_->paintState)::notPainting;
    }
    static Scintilla::Internal::Document& Document(EditorControl& editor) { return *editor.core_->pdoc; }
    static const Scintilla::Internal::Selection& Selection(const EditorControl& editor) { return editor.core_->sel; }
    static void InvalidateStyles(EditorControl& editor) { editor.core_->stylesValid = false; }
    static std::unique_ptr<Scintilla::Internal::Surface> DrawingSurface(const EditorControl& editor, wxDC* dc) {
        return editor.core_->CreateDrawingSurface(dc, true);
    }
};

namespace {
namespace core = Scintilla::Internal;
using Scintilla::Message;
constexpr auto DefaultStyle = static_cast<uintptr_t>(std::to_underlying(Scintilla::StylesCommon::Default));
constexpr auto Ok = static_cast<uintptr_t>(std::to_underlying(Scintilla::Status::Ok));
constexpr auto BadAlloc = static_cast<intptr_t>(std::to_underlying(Scintilla::Status::BadAlloc));
constexpr std::string_view Sample = "native measurement retry";

void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}

void Initialize(core::Surface& surface, wxWindow& window, wxDC& borrowed, bool owned) {
    if (owned)
        surface.Init(&window);
    else
        surface.Init(&borrowed, &window);
}

void RequireMeasurement(core::Surface& surface, const core::Font& font, double expected) {
    Require(surface.Initialised(), "a retried surface has both drawing and measurement resources");
    std::array<double, Sample.size()> positions{};
    surface.MeasureWidthsUTF8(&font, Sample, positions.data());
    Require(surface.WidthTextUTF8(&font, Sample) == expected && positions.back() == expected,
            "retry preserves the native text width and final byte position");
}

void CheckInitialization(wxWindow& window, wxDC& borrowed, const core::Font& font, bool owned) {
    auto surface = core::Surface::Allocate(Scintilla::Technology::Default);
    Initialize(*surface, window, borrowed, owned);
    Require(surface->Initialised(), "the surface starts with a working native context");
    const double expected = surface->WidthTextUTF8(&font, Sample);
    Require(expected > 0, "the native measurement fixture has a positive width");

    // Exercise owned DC and measurement allocations separately. The borrowed
    // form first allocates TextMeasurement, then its private native snapshot.
    struct FailurePoint {
        size_t size;
        size_t skip;
    };
    constexpr std::array ownedPoints{FailurePoint{sizeof(wxClientDC), 0},
                                     FailurePoint{sizeof(core::TextMeasurement), 0}};
    constexpr std::array borrowedPoints{FailurePoint{0, 0}, FailurePoint{0, 1}};
    for (const auto& point : owned ? ownedPoints : borrowedPoints) {
        bool injected = false;
        {
            const CompletionAllocationFault::ScopedFailure failure(point.size, point.skip);
            Initialize(*surface, window, borrowed, owned);
            injected = failure.Injected();
        }
        Require(injected && !surface->Initialised(),
                "failed noexcept initialization releases its old context and publishes no partial state");
        surface->Release();
        surface->Release();
        Require(!surface->Initialised(), "release remains idempotent after failed initialization");
        Initialize(*surface, window, borrowed, owned);
        RequireMeasurement(*surface, font, expected);
    }

    // Switching ownership must discard the old clip before its drawing context.
    surface->SetClip(core::PRectangle(2, 2, 70, 50));
    Initialize(*surface, window, borrowed, !owned);
    Require(surface->Initialised(), "reinitialization can switch owned and borrowed native contexts");
    surface->Release();
    Require(borrowed.IsOk(), "releasing a surface preserves the caller's borrowed drawing context");
    std::puts(owned ? "PASS: owned surface allocation failure, release and retry"
                    : "PASS: borrowed surface object/data allocation failure, release and retry");
}

void CheckUnavailableContext(wxWindow& window, wxDC& borrowed, const core::Font& font) {
    auto surface = core::Surface::Allocate(Scintilla::Technology::Default);
    surface->Init(&borrowed, &window);
    Require(surface->Initialised(), "the unavailable-context fixture starts initialized");
    const double expected = surface->WidthTextUTF8(&font, Sample);
    surface->Init(static_cast<core::WindowID>(nullptr));
    Require(!surface->Initialised(), "a missing window cannot leave the previous surface initialized");
    surface->Init(static_cast<core::SurfaceID>(nullptr), &window);
    Require(!surface->Initialised(), "a missing borrowed context leaves an uninitialized surface");

    // wxGCDC explicitly supports a null graphics context and reports !IsOk()
    // on both supported backends; no OS resource exhaustion is required.
    wxGCDC unavailable(static_cast<wxGraphicsContext*>(nullptr));
    Require(!unavailable.IsOk(), "the native no-resource fixture has no graphics context");
    surface->Init(&unavailable, &window);
    Require(!surface->Initialised(), "an unavailable native context is rejected before use");
    surface->Init(&borrowed, &window);
    RequireMeasurement(*surface, font, expected);
    std::puts("PASS: missing and unavailable native contexts leave a reusable surface");
}

void CheckDrawingFactory(const EditorControl& editor, wxDC& borrowed, const core::Font& font) {
    bool injected = false;
    bool caught = false;
    {
        const CompletionAllocationFault::ScopedFailure failure(sizeof(core::TextMeasurement));
        try {
            const auto surface = EditorCoreObservation::DrawingSurface(editor, &borrowed);
        } catch (const std::bad_alloc&) {
            caught = true;
        }
        injected = failure.Injected();
    }
    Require(injected && caught, "the pinned drawing factory rejects incomplete measurement initialization");
    wxGCDC unavailable(static_cast<wxGraphicsContext*>(nullptr));
    caught = false;
    try {
        const auto surface = EditorCoreObservation::DrawingSurface(editor, &unavailable);
    } catch (const std::bad_alloc&) {
        caught = true;
    }
    Require(caught, "the pinned drawing factory rejects unavailable native resources");
    const auto retried = EditorCoreObservation::DrawingSurface(editor, &borrowed);
    Require(retried->Initialised() && retried->WidthTextUTF8(&font, Sample) > 0,
            "the pinned drawing factory returns a usable surface after retry");
    std::puts("PASS: the pinned borrowed-context drawing factory rejects failed initialization and retries");
}

void RequireClip(const wxDC& dc, const wxRect& expected) {
    wxRect actual;
    Require(dc.GetClippingBox(actual) && actual == expected,
            "failed clip allocation and cleanup preserve the caller's native clipping rectangle");
}

void CheckClipFailures(wxWindow& window, wxDC& borrowed) {
    const wxRect original(3, 4, 100, 70);
    const wxRect outer(10, 11, 70, 49);
    borrowed.SetClippingRegion(original);
    unsigned injectedCount = 0;
    bool completed = false;
    for (size_t skip = 0; skip < 64; ++skip) {
        auto surface = core::Surface::Allocate(Scintilla::Technology::Default);
        surface->Init(&borrowed, &window);
        Require(surface->Initialised(), "the clip fixture has a complete borrowed surface");
        surface->SetClip(core::PRectangle(10, 11, 80, 60));
        RequireClip(borrowed, outer);
        bool injected = false;
        bool caught = false;
        {
            const CompletionAllocationFault::ScopedFailure failure(0, skip);
            try {
                surface->SetClip(core::PRectangle(20, 22, 40, 41));
            } catch (const std::bad_alloc&) {
                caught = true;
            }
            injected = failure.Injected();
        }
        if (!injected) {
            surface->PopClip();
            RequireClip(borrowed, outer);
            surface->Release();
            RequireClip(borrowed, original);
            completed = true;
            break;
        }
        ++injectedCount;
        Require(caught, "clip allocation failure propagates through the surface contract");
        RequireClip(borrowed, outer);
        surface->SetClip(core::PRectangle(20, 22, 40, 41));
        surface->PopClip();
        RequireClip(borrowed, outer);
        surface->SetClip(core::PRectangle(20, 22, 40, 41));
        surface->Release();
        RequireClip(borrowed, original);
    }
    Require(completed && injectedCount >= 2, "clip fault injection covers storage and clip-object allocations");
    borrowed.DestroyClippingRegion();
    std::puts("PASS: clip allocation failures unwind, retain native clipping and permit retry");
}

struct DocumentState {
    std::string text;
    intptr_t anchor;
    intptr_t caret;
    intptr_t canUndo;
    intptr_t canRedo;
    intptr_t modified;

    explicit DocumentState(EditorControl* editor)
        : text(TestEditor::Text(editor)), anchor(editor->Send(Message::GetAnchor)),
          caret(editor->Send(Message::GetCurrentPos)), canUndo(editor->Send(Message::CanUndo)),
          canRedo(editor->Send(Message::CanRedo)), modified(editor->Send(Message::GetModify)) {}

    void RequireUnchanged(EditorControl* editor) const {
        using enum Scintilla::Message;
        Require(TestEditor::Text(editor) == text && editor->Send(GetAnchor) == anchor &&
                    editor->Send(GetCurrentPos) == caret && editor->Send(CanUndo) == canUndo &&
                    editor->Send(CanRedo) == canRedo && editor->Send(GetModify) == modified,
                "surface failure and repaint preserve text, selection, Undo/Redo and modified state");
    }
};

class PaintFailure final : public wxEvtHandler {
public:
    explicit PaintFailure(EditorControl* editor) : editor_(editor) { editor_->PushEventHandler(this); }
    ~PaintFailure() override { editor_->PopEventHandler(false); }

    void Complete() {
        // Stay at the head of the native handler chain: another pushed
        // observer would restrict this handler to processing its own table,
        // ending the failure scope before the production paint handler runs.
        editor_->Refresh(false);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (!completed_ && std::chrono::steady_clock::now() < deadline) {
            editor_->Update();
            wxYield();
            if (!completed_) wxMilliSleep(1);
        }
        Require(completed_, "the native allocation-failure paint dispatch completes");
    }

    bool ProcessEvent(wxEvent& event) override {
        if (event.GetEventType() != wxEVT_PAINT || called) return wxEvtHandler::ProcessEvent(event);
        called = true;
        // Arm only inside the native paint dispatch, after Refresh/Update and
        // event-loop bookkeeping. Forward to the actual production handler.
        bool handled = false;
        {
            const CompletionAllocationFault::ScopedFailure failure(sizeof(core::TextMeasurement));
            handled = wxEvtHandler::ProcessEvent(event);
            injected = failure.Injected();
        }
        recovered = editor_->Send(Message::GetStatus) == BadAlloc && EditorCoreObservation::PaintIdle(*editor_);
        completed_ = true;
        return handled;
    }

    bool Recovered() const { return called && injected && recovered; }

private:
    bool called = false;
    bool injected = false;
    bool recovered = false;
    EditorControl* editor_;
    bool completed_ = false;
};

enum class DocumentFailurePoint { Insertion, Undo, BeforeInsertion, Disarmed };

class CommittedModificationFailure final : public core::DocWatcher {
public:
    explicit CommittedModificationFailure(EditorControl& editor,
                                          DocumentFailurePoint point = DocumentFailurePoint::Insertion, size_t skip = 0)
        : editor_(editor), point_(point), skip_(skip) {
        Require(EditorCoreObservation::Document(editor_).AddWatcher(this, nullptr),
                "the document registers its post-commit failure observer");
    }
    ~CommittedModificationFailure() override {
        failure_.reset();
        EditorCoreObservation::Document(editor_).RemoveWatcher(this, nullptr);
    }
    CommittedModificationFailure(const CommittedModificationFailure&) = delete;
    CommittedModificationFailure& operator=(const CommittedModificationFailure&) = delete;
    CommittedModificationFailure(CommittedModificationFailure&&) = delete;
    CommittedModificationFailure& operator=(CommittedModificationFailure&&) = delete;

    bool Injected() const noexcept { return failure_ && failure_->Injected(); }
    void NotifySavePoint(core::Document*, void*, bool atSavePoint) noexcept override {
        if (!atSavePoint && point_ == DocumentFailurePoint::Insertion) {
            // InsertString has already committed its bytes before this
            // notification. Its ensuing visual update must finish the edit
            // even when refreshing styles cannot create a surface.
            Arm();
        }
    }
    size_t ModifyAttempts() const noexcept { return attempts_; }
    void NotifyModifyAttempt(core::Document*, void*) noexcept override { ++attempts_; }
    void NotifyModified(core::Document*, core::DocModification modification, void*) override {
        if (point_ == DocumentFailurePoint::BeforeInsertion &&
            Scintilla::FlagSet(modification.modificationType, Scintilla::ModificationFlags::BeforeInsert)) {
            if (!skip_) {
                point_ = DocumentFailurePoint::Disarmed;
                throw std::bad_alloc();
            }
            --skip_;
        }
        if (point_ == DocumentFailurePoint::Undo &&
            Scintilla::FlagSet(modification.modificationType, Scintilla::ModificationFlags::Undo) &&
            Scintilla::FlagSet(modification.modificationType, Scintilla::ModificationFlags::BeforeDelete))
            Arm();
    }
    void NotifyDeleted(core::Document*, void*) noexcept override {
        // This scoped observer is removed while the editor's document is still alive.
    }
    void NotifyStyleNeeded(core::Document*, void*, Sci::Position) override {
        // The editor owns styling; this observer arms resource failures at edit notifications.
    }
    void NotifyErrorOccurred(core::Document*, void*, Scintilla::Status) noexcept override {
        // The checks read the editor's error status after the operation completes.
    }
    void NotifyGroupCompleted(core::Document*, void*) noexcept override {
        // The selected save-point or BeforeDelete notification already controls each group's injection.
    }

private:
    void Arm() noexcept {
        if (!failure_) {
            EditorCoreObservation::InvalidateStyles(editor_);
            failure_.emplace(sizeof(wxClientDC), skip_);
        }
    }
    EditorControl& editor_;
    DocumentFailurePoint point_;
    size_t attempts_ = 0;
    size_t skip_;
    std::optional<CompletionAllocationFault::ScopedFailure> failure_;
};

void CheckProtectedReflow(EditorControl* editor) {
    using enum Scintilla::Message;
    const std::string text = "a\n" + std::string(8192, 'x');
    TestEditor::ResetStream(editor, text.c_str(), text.size(), 0);
    editor->Send(SetReadOnly, 1);
    const CommittedModificationFailure observer(*editor, DocumentFailurePoint::Disarmed);
    editor->JoinLines();
    editor->SplitLines();
    editor->Send(SetReadOnly, 0);
    Require(observer.ModifyAttempts() == 0 && TestEditor::Text(editor) == text && !editor->Send(CanUndo),
            "protected Join and Split avoid repeated rejected edits");
    TestEditor::RequireSelection(editor, text.size(), 0, "protected reflow preserves the selection");
}

void CheckCommittedModificationRecovery(EditorControl* editor) {
    using enum Scintilla::Message;
    TestEditor::ResetStream(editor, "alpha\nbeta\n", 5, 5);
    NativePaint::Complete(editor);
    const auto revision = editor->DocumentRevision();
    editor->Send(SetStatus, Ok);
    editor->Send(BeginUndoAction);
    bool injected = false;
    {
        CommittedModificationFailure failure(*editor);
        editor->Send(AddText, 1, reinterpret_cast<intptr_t>("x"));
        injected = failure.Injected();
    }
    editor->Send(EndUndoAction);
    Require(injected && editor->Send(GetStatus) == BadAlloc,
            "a committed insertion reaches the failing visual surface refresh");
    Require(TestEditor::Text(editor) == "alphax\nbeta\n" && editor->DocumentRevision() > revision &&
                editor->Send(GetCurrentPos) == 6 && editor->Send(GetModify),
            "a failed post-commit visual update completes document and selection notifications");
    editor->Send(SetStatus, Ok);
    editor->Send(BeginUndoAction);
    editor->Send(AddText, 1, reinterpret_cast<intptr_t>("y"));
    editor->Send(EndUndoAction);
    Require(TestEditor::Text(editor) == "alphaxy\nbeta\n",
            "the document mutation guard permits another insertion after visual recovery");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "alphax\nbeta\n", "Undo removes the subsequent insertion");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "alpha\nbeta\n" && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                editor->Send(CanRedo),
            "Undo of the failed-refresh insertion restores the original save point");
    editor->Send(Redo);
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == "alphaxy\nbeta\n" && editor->Send(GetModify) && !editor->Send(CanRedo),
            "both original insertions remain available for Redo after visual recovery");
    NativePaint::Complete(editor);
    std::puts("PASS: post-commit surface failure completes notifications and preserves subsequent editing");
}

void CheckUndoRecovery(EditorControl* editor) {
    constexpr char Original[] = "alpha\nbeta\n";
    constexpr char Inserted[] = "alphax\ny\nbeta\n";
    unsigned injectedCount = 0;
    size_t skip = 0;
    for (;; ++skip) {
        TestEditor::ResetStream(editor, Original, 5, 5);
        editor->Send(Message::AddText, 3, reinterpret_cast<intptr_t>("x\ny"));
        NativePaint::Complete(editor);
        const auto revision = editor->DocumentRevision();
        editor->Send(Message::SetStatus, Ok);
        bool injected = false;
        {
            CommittedModificationFailure failure(*editor, DocumentFailurePoint::Undo, skip);
            editor->Send(Message::Undo);
            injected = failure.Injected();
        }
        Require(TestEditor::Text(editor) == Original && editor->DocumentRevision() > revision &&
                    !editor->Send(Message::GetModify) && !editor->Send(Message::CanUndo) &&
                    editor->Send(Message::CanRedo),
                "Undo completes its text, revision and save-point notifications after visual allocation failure");
        TestEditor::RequireSelection(editor, 5, 5, "Undo restores the original caret despite visual resource failure");
        if (injected) {
            ++injectedCount;
            Require(editor->Send(Message::GetStatus) == BadAlloc, "Undo retains the visual allocation failure status");
        }
        editor->Send(Message::SetStatus, Ok);
        editor->Send(Message::Redo);
        Require(TestEditor::Text(editor) == Inserted && !editor->Send(Message::CanRedo),
                "Redo remains usable after a surface failure during Undo");
        editor->Send(Message::BeginUndoAction);
        editor->Send(Message::AddText, 1, reinterpret_cast<intptr_t>("z"));
        editor->Send(Message::EndUndoAction);
        Require(TestEditor::Text(editor) == "alphax\nyz\nbeta\n",
                "later insertion is not blocked by the completed Undo notification");
        editor->Send(Message::Undo);
        Require(TestEditor::Text(editor) == Inserted, "the later insertion retains a separate Undo action");
        if (!injected) break;
    }
    Require(injectedCount >= 2, "Undo fault injection reaches both style refresh and later visual surface creation");
    std::println("PASS: every Undo visual surface allocation preserves text, selection and future editing "
                 "(injected={:d}; first uninjected skip={:d})",
                 injectedCount, skip);
}

struct RectangleSelectionState {
    size_t main;
    core::SelectionRange rectangle;
    std::vector<core::SelectionRange> ranges;

    explicit RectangleSelectionState(const EditorControl& editor) {
        const auto& selection = EditorCoreObservation::Selection(editor);
        main = selection.Main();
        rectangle = selection.RectangularCopy();
        for (size_t range = 0; range < selection.Count(); ++range)
            ranges.push_back(selection.Range(range));
    }

    void RequireUnchanged(const EditorControl& editor) const {
        const auto& selection = EditorCoreObservation::Selection(editor);
        if (selection.Main() != main)
            std::println(stderr, "Rectangular main selection: {:d}; expected {:d}", selection.Main(), main);
        Require(selection.IsRectangular() && selection.Main() == main && selection.Count() == ranges.size() &&
                    selection.RectangularCopy() == rectangle,
                "Undo and visual retry preserve the rectangular endpoints, range count and original main row");
        for (size_t range = 0; range < ranges.size(); ++range)
            Require(selection.Range(range) == ranges[range],
                    "Undo and visual retry preserve every rectangular anchor, caret and virtual-space offset");
    }
};

void CheckRectangularUndoRecovery(EditorControl* editor) {
    constexpr char Original[] = "alpha\nbeta\nomega\n";
    unsigned injectedCount = 0;
    size_t skip = 0;
    editor->Send(Message::SetUndoSelectionHistory, 3);
    for (;; ++skip) {
        TestEditor::ResetStream(editor, Original);
        editor->Send(Message::SetRectangularSelectionAnchor, 1);
        editor->Send(Message::SetRectangularSelectionCaret, 14);
        NativePaint::Complete(editor);
        Require(editor->Send(Message::GetSelections) == 3, "the rectangular fixture covers three native text lines");
        // The range-building loop naturally leaves the final line as main.
        // Preserve a different main row through both Undo and a later repaint.
        editor->Send(Message::SetMainSelection, 0);
        const RectangleSelectionState before(*editor);
        editor->Send(Message::BeginUndoAction);
        editor->Send(Message::AddText, 1, reinterpret_cast<intptr_t>("x"));
        editor->Send(Message::EndUndoAction);
        NativePaint::Complete(editor);
        const DocumentState inserted(editor);
        const auto revision = editor->DocumentRevision();
        editor->Send(Message::SetStatus, Ok);
        bool injected = false;
        {
            CommittedModificationFailure failure(*editor, DocumentFailurePoint::Undo, skip);
            editor->Send(Message::Undo);
            injected = failure.Injected();
        }
        before.RequireUnchanged(*editor);
        Require(TestEditor::Text(editor) == Original && editor->DocumentRevision() > revision &&
                    !editor->Send(Message::GetModify) && !editor->Send(Message::CanUndo) &&
                    editor->Send(Message::CanRedo),
                "rectangular Undo completes text, revision, save-point and history updates after resource failure");
        if (injected) {
            ++injectedCount;
            Require(editor->Send(Message::GetStatus) == BadAlloc,
                    "rectangular Undo reports its failed visual resource");
        }
        editor->Send(Message::SetStatus, Ok);
        NativePaint::Complete(editor);
        before.RequireUnchanged(*editor);
        editor->Send(Message::Redo);
        inserted.RequireUnchanged(editor);
        editor->Send(Message::Undo);
        before.RequireUnchanged(*editor);
        Require(TestEditor::Text(editor) == Original && !editor->Send(Message::GetModify) &&
                    !editor->Send(Message::CanUndo) && editor->Send(Message::CanRedo),
                "another Undo still restores the complete original rectangular selection and save point");
        if (!injected) break;
    }
    Require(injectedCount >= 3,
            "rectangular Undo fault injection reaches style refresh, range reconstruction and caret measurement");
    std::println("PASS: rectangular Undo resource failures preserve every range and main row across repaint and Redo "
                 "(injected={:d}; first uninjected skip={:d})",
                 injectedCount, skip);
}

void CheckNativeRecovery(EditorControl* editor) {
    using enum Scintilla::Message;
    TestRenderer::Select(editor);
    TestEditor::ResetStream(editor, "alpha\nbeta\n", 5, 5);
    for (const char* insertion : {"x", "y"}) {
        editor->Send(BeginUndoAction);
        editor->Send(AddText, 1, reinterpret_cast<intptr_t>(insertion));
        editor->Send(EndUndoAction);
    }
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "alphax\nbeta\n" && editor->Send(CanUndo) && editor->Send(CanRedo) &&
                editor->Send(GetModify),
            "the native failure fixture retains independent Undo and Redo actions");
    NativePaint::Complete(editor);
    const DocumentState before(editor);

    editor->Send(SetStatus, Ok);
    bool injected = false;
    intptr_t width = -1;
    {
        const CompletionAllocationFault::ScopedFailure failure(sizeof(wxClientDC));
        width = editor->Send(TextWidth, DefaultStyle, reinterpret_cast<intptr_t>(Sample.data()));
        injected = failure.Injected();
    }
    Require(injected && width == 0 && editor->Send(GetStatus) == BadAlloc,
            "measurement initialization failure returns through the original message status boundary");
    before.RequireUnchanged(editor);
    editor->Send(SetStatus, Ok);
    Require(editor->Send(TextWidth, DefaultStyle, reinterpret_cast<intptr_t>(Sample.data())) > 0 &&
                editor->Send(GetStatus) == static_cast<intptr_t>(std::to_underlying(Scintilla::Status::Ok)),
            "the original text-width message can retry after initialization failure");

    {
        PaintFailure failure(editor);
        failure.Complete();
        Require(failure.Recovered(),
                "actual native paint contains allocation failure and restores its idle paint state");
    }
    before.RequireUnchanged(editor);
    editor->Send(SetStatus, Ok);
    NativePaint::Complete(editor);
    Require(editor->Send(GetStatus) == static_cast<intptr_t>(std::to_underlying(Scintilla::Status::Ok)) &&
                EditorCoreObservation::PaintIdle(*editor),
            "actual native painting succeeds again after resource recovery");
    before.RequireUnchanged(editor);

    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "alpha\nbeta\n" && !editor->Send(CanUndo) && editor->Send(CanRedo) &&
                !editor->Send(GetModify),
            "Undo still returns to the original document and save point after rendering failures");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == "alphax\nbeta\n", "the first Redo action survives rendering failures");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == "alphaxy\nbeta\n" && !editor->Send(CanRedo),
            "the original pending Redo action survives rendering failures");
    std::puts("PASS: native measurement/paint failures recover without changing document history");
}

void CheckPartialReplacements(EditorFrame* frame) {
    using enum Scintilla::Message;
    for (const int prefix : {0, 1}) {
        EditorControl editor(frame);
        TestEditor::ResetStream(&editor, "ab\ncd", 0, 0, Scintilla::EndOfLine::Lf);
        editor.Send(SetRectangularSelectionAnchor, 1);
        editor.Send(SetRectangularSelectionCaret, 4);
        editor.Send(AutoCSetChooseSingle, 0);
        editor.Send(AutoCShow, prefix, reinterpret_cast<intptr_t>("code"));
        Require(editor.Send(AutoCActive), "open a completion at a zero-width column");
        {
            CommittedModificationFailure failure(editor, DocumentFailurePoint::BeforeInsertion);
            editor.Send(AutoCComplete);
        }
        Require(editor.Send(GetStatus) == BadAlloc && !editor.Send(AutoCActive) && !editor.Send(GetUndoSequence),
                "a failed completion closes the popup and undo group");
        if (prefix) {
            Require(TestEditor::Text(&editor) == "ab\nd" && editor.Send(GetCurrentPos) == 3 &&
                        editor.Send(GetAnchor) == 3 && editor.Send(GetSelections) == 1,
                    "failed insertion after prefix deletion does not restore stale offsets");
            editor.Send(Undo);
        }
        Require(!editor.Send(CanUndo) && !editor.Send(GetModify) && TestEditor::Text(&editor) == "ab\ncd",
                "rejected or undone completion preserves the document");
        Require(editor.Send(SelectionIsRectangle) && editor.Send(GetRectangularSelectionAnchor) == 1 &&
                    editor.Send(GetRectangularSelectionCaret) == 4 && editor.Send(GetSelections) == 2,
                "rejected or undone completion restores the original column");
    }
    bool stopped = true;
    for (const bool sort : {false, true}) {
        EditorControl editor(frame);
        // The suffix after a failed completion has a matching brace at
        // the proposed insertion offset. Its contents must survive.
        const char* original = sort ? "z\na\ntail" : "foabc(Q)";
        // Sorting preserves row starts and replaces bodies from the bottom
        // up. The first failed insertion leaves only the second body empty.
        const char* partial = sort ? "z\n\ntail" : "abc(Q)";
        const auto caretAfterDeletion = sort ? 2 : 0;
        TestEditor::ResetStream(&editor, original, sort ? 0 : 2, sort ? 3 : 2, Scintilla::EndOfLine::Lf);
        editor.Send(SetStatus, Ok);
        {
            CommittedModificationFailure failure(editor, DocumentFailurePoint::BeforeInsertion);
            if (sort) {
                editor.SortLines();
            } else {
                Scintilla::NotificationData notification{};
                notification.listCompletionMethod = Scintilla::CompletionMethods::Command;
                notification.position = 0;
                notification.text = "foo()";
                AcceptWordCompletion(editor, editor.GetCompletionSettings(), notification);
            }
        }
        if (editor.Send(GetStatus) != BadAlloc || TestEditor::Text(&editor) != partial || editor.Send(GetAnchor) ||
            editor.Send(GetCurrentPos) != caretAfterDeletion || editor.Send(GetUndoSequence)) {
            std::println(stderr, "{} after partial replacement: '{}' ({}, {})", sort ? "sort" : "completion",
                         TestEditor::Text(&editor), editor.Send(GetAnchor), editor.Send(GetCurrentPos));
            stopped = false;
        }
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == original && !editor.Send(CanUndo), "Undo restores a partial replacement");
    }
    Require(stopped, "failed replacements do not modify or select the suffix");
}

void CheckSwapFailure(EditorFrame* frame) {
    using enum Scintilla::Message;
    for (const bool reversed : {false, true}) {
        EditorControl editor(frame);
        TestEditor::ResetStream(&editor, "Aoldtail", reversed ? 4 : 1, reversed ? 1 : 4);
        editor.Send(SetStatus, Ok);
        bool rejected = false;
        {
            CommittedModificationFailure failure(editor, DocumentFailurePoint::BeforeInsertion);
            rejected = !EditorCoreObservation::ApplySwap(editor, "new");
        }
        Require(editor.Send(GetStatus) == BadAlloc && TestEditor::Text(&editor) == "Atail",
                "Swap reports failed insertion after deleting the original selection");
        Require(rejected && editor.Send(GetAnchor) == 1 && editor.Send(GetCurrentPos) == 1,
                "failed Swap must not select unrelated text after the deletion");
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == "Aoldtail" && !editor.Send(CanUndo), "one Undo restores the partial Swap");
    }
}

void CheckAppendFailure(EditorFrame* frame) {
    using enum Scintilla::Message;
    bool stopped = true;
    // Fail the initial separator, the payload or the final newline.
    constexpr std::array<std::string_view, 3> partial{"seed", "seed\n", "seed\ntext"};
    for (size_t index = 0; index < partial.size(); ++index) {
        EditorControl editor(frame);
        TestEditor::ResetStream(&editor, "seed", 2, 0, Scintilla::EndOfLine::Lf);
        editor.SetAutoIndent(true);
        editor.Send(SetStatus, Ok);
        EditorClipboard::ReadResult text{"text"};
        bool rejected = false;
        {
            CommittedModificationFailure failure(editor, DocumentFailurePoint::BeforeInsertion, index);
            rejected = !EditorCoreObservation::Paste(editor, text, true);
        }
        if (!rejected || editor.Send(GetStatus) != BadAlloc || TestEditor::Text(&editor) != partial[index] ||
            !editor.AutoIndentEnabled() || (editor.Send(CanUndo) != 0) != (index != 0)) {
            std::println(stderr, "Append step {} rejected={} bytes={}", index, rejected, editor.Send(GetLength));
            stopped = false;
        }
        if (editor.Send(CanUndo)) editor.Send(Undo);
        Require(TestEditor::Text(&editor) == "seed" && !editor.Send(CanUndo), "one Undo restores a partial append");
    }
    Require(stopped, "append stops and reports failures including both separator edits");

    EditorControl editor(frame);
    editor.Send(CopyText, 4, reinterpret_cast<intptr_t>("text"));
    for (const bool board : {false, true}) {
        TestEditor::ResetStream(&editor, "seed", 3, 1, Scintilla::EndOfLine::Lf);
        editor.Send(SetStatus, Ok);
        StartupClipboardResult result;
        {
            CommittedModificationFailure failure(editor, DocumentFailurePoint::BeforeInsertion, 0);
            result = board ? editor.CapturePasteBoardClipboard() : editor.ImportStartupClipboard();
        }
        Require(result == StartupClipboardResult::EditFailed && editor.Send(GetStatus) == BadAlloc &&
                    TestEditor::Text(&editor) == "seed" && !editor.Send(CanUndo) && !editor.Send(GetModify),
                "failure before the first separator leaves clipboard import uncommitted");
        TestEditor::RequireSelection(&editor, 3, 1, "a rejected clipboard append restores the original selection");
        editor.Send(SetStatus, Ok);
        result = board ? editor.CapturePasteBoardClipboard() : editor.ImportStartupClipboard();
        Require(result == StartupClipboardResult::Imported && TestEditor::Text(&editor) == "seed\ntext\n",
                "retry appends the clipboard once with both separators");
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == "seed" && !editor.Send(CanUndo),
                "one Undo removes the entire retried append");
    }
}

void CheckClipboardAppendSelection(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    editor.Send(CopyText, 4, reinterpret_cast<intptr_t>("text"));
    constexpr auto original = "one\ntwo\nthree";
    constexpr auto appended = "one\ntwo\nthree\ntext\n";
    bool preserved = true;
    for (const bool board : {false, true}) {
        for (const auto mode : {Scintilla::SelectionMode::Lines, Scintilla::SelectionMode::Rectangle,
                                Scintilla::SelectionMode::Thin, Scintilla::SelectionMode::Stream}) {
            TestEditor::ResetStream(&editor, original, 1, 5, Scintilla::EndOfLine::Lf);
            if (mode == Scintilla::SelectionMode::Lines)
                editor.SelectLines();
            else
                editor.Send(SetSelectionMode, std::to_underlying(mode));
            const auto result = board ? editor.CapturePasteBoardClipboard() : editor.ImportStartupClipboard();
            if (result != StartupClipboardResult::Imported || TestEditor::Text(&editor) != appended) {
                std::println(stderr, "Append board={} selection={} gave [{}]", board, std::to_underlying(mode),
                             TestEditor::Text(&editor));
                preserved = false;
            }
            editor.Send(Undo);
            Require(TestEditor::Text(&editor) == original && !editor.Send(CanUndo),
                    "one Undo restores pre-import bytes");
        }
    }
    Require(preserved, "clipboard appends must not extend the current selection and replace existing text");
}

void CheckPasteBoundaries(EditorFrame* frame) {
    using enum Scintilla::Message;
    using enum Scintilla::EndOfLine;
    EditorControl editor(frame);
    editor.Send(SetPasteConvertEndings, 1);
    const auto check = [&](const char* before, intptr_t pos, Scintilla::EndOfLine mode, const char* bytes, bool line,
                           const char* after, intptr_t caret) {
        TestEditor::ResetStream(&editor, before, pos, pos, mode);
        EditorClipboard::ReadResult text{bytes, false, line};
        Require(EditorCoreObservation::Paste(editor, text, false), "paste next to a mixed line ending");
        Require(TestEditor::Text(&editor) == after, "line paste leaves neighboring empty lines intact");
        TestEditor::RequireSelection(&editor, caret, caret, "paste keeps caret outside CRLF");
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == before && !editor.Send(CanUndo), "one Undo restores pre-paste bytes");
        editor.Send(Redo);
        TestEditor::RequireSelection(&editor, caret, caret, "Redo keeps paste caret outside CRLF");
    };
    check("a\nb", 1, Cr, "x\n", false, "ax\r\nb", 4);
    check("\nb", 0, Cr, "x", true, "x\r\n\nb", 3);
    check("\nb", 0, Cr, "x\n", true, "x\r\n\nb", 3);
    check("a\rb", 2, Lf, "\n", true, "a\r\r\nb", 4);
}

void CheckPasteAllocation(EditorFrame* frame) {
    using enum Scintilla::Message;
    bool preserved = true;
    for (const std::string_view operation : {"convert", "append", "ranges"}) {
        EditorControl editor(frame);
        const std::string original = "é é é é é é";
        TestEditor::ResetStream(&editor, original.c_str(), 2, 0);
        editor.Send(SetPasteConvertEndings, 1);
        editor.SetAutoIndent(true);
        editor.Send(SetStatus, Ok);
        const bool append = operation == "append";
        const bool ranges = operation == "ranges";
        EditorClipboard::ReadResult text{ranges ? "X" : std::string(1000, 'x')};
        // Use the same string growth policy as TransformLineEnds.
        const auto converted = core::Document::TransformLineEnds(text.text, Scintilla::EndOfLine::CrLf);
        auto bytes = converted.capacity() + 1;
        if (ranges) {
            const NativeByteRanges raw{{0, 2}, {3, 5}, {6, 8}, {9, 11}, {12, 14}, {15, 17}};
            EditorCoreObservation::SetRaw(editor, std::make_shared<const NativeByteRanges>(raw));
            bytes = CompletionAllocationFault::ByteVectorAllocationSize(raw.size() * sizeof(NativeByteRange));
        }
        const auto before = editor.RawNativeBytes();
        bool rejected = false;
        {
            const CompletionAllocationFault::ScopedFailure failure(bytes);
            rejected = !EditorCoreObservation::Paste(editor, text, append) && failure.Injected();
        }
        if (!rejected || editor.Send(GetStatus) != BadAlloc || TestEditor::Text(&editor) != original ||
            *editor.RawNativeBytes() != *before || editor.Send(CanUndo) || editor.Send(GetModify) ||
            editor.Send(GetAnchor) != 2 || editor.Send(GetCurrentPos) || !editor.AutoIndentEnabled()) {
            std::println(stderr, "Paste {}: rejected={} length={} indent={}", operation, rejected,
                         editor.Send(GetLength), editor.AutoIndentEnabled());
            preserved = false;
        }
    }
    Require(preserved, "failed paste preparation retains text, selection, history and indentation");
}

void CheckMoveAllocation(EditorFrame* frame) {
    using enum Scintilla::Message;
    const std::string original = "é é é é é é tail";
    const NativeByteRanges raw{{0, 2}, {3, 5}, {6, 8}, {9, 11}, {12, 14}, {15, 17}};
    const auto bytes = CompletionAllocationFault::ByteVectorAllocationSize((raw.size() + 1) * sizeof(NativeByteRange));
    bool preserved = true;
    for (const bool marked : {false, true}) {
        EditorControl editor(frame);
        const auto start = marked ? 15 : 18;
        const auto end = marked ? 17 : 22;
        TestEditor::ResetStream(&editor, original.c_str(), end, start);
        EditorCoreObservation::SetRaw(editor, std::make_shared<const NativeByteRanges>(raw));
        editor.Send(SetStatus, Ok);
        bool rejected;
        {
            const CompletionAllocationFault::ScopedFailure failure(bytes);
            rejected = !EditorCoreObservation::DropSelection(editor) && failure.Injected();
        }
        if (!rejected || editor.Send(GetStatus) != BadAlloc || TestEditor::Text(&editor) != original ||
            *editor.RawNativeBytes() != raw || editor.Send(CanUndo) || editor.Send(GetModify) ||
            editor.Send(GetAnchor) != end || editor.Send(GetCurrentPos) != start) {
            std::println(stderr, "Drop marked={} rejected={} length={} selection={}..{}", marked, rejected,
                         editor.Send(GetLength), editor.Send(GetAnchor), editor.Send(GetCurrentPos));
            preserved = false;
            continue;
        }
        editor.Send(SetStatus, Ok);
        Require(EditorCoreObservation::DropSelection(editor), "retry the rejected native move");
        const auto expected = original.substr(start, end - start) + original.substr(0, start) + original.substr(end);
        const auto ranges = marked ? NativeByteRanges{{0, 4}, {5, 7}, {8, 10}, {11, 13}, {14, 16}}
                                   : NativeByteRanges{{4, 6}, {7, 9}, {10, 12}, {13, 15}, {16, 18}, {19, 21}};
        Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == ranges,
                "retry moves exactly the original selected bytes and native ranges");
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
                "one Undo restores the retried move and provenance");
        editor.Send(Redo);
        Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == ranges,
                "Redo replays the successful move and native ranges");
    }
    Require(preserved, "failed drag insertion preparation preserves selected text and native ranges");
}

void CheckVirtualDrop(EditorFrame* frame) {
    using enum Scintilla::Message;
    const std::string original = "A\né é é é é é tail";
    const NativeByteRanges raw{{2, 4}, {5, 7}, {8, 10}, {11, 13}, {14, 16}, {17, 19}};
    constexpr intptr_t padding = 2047;
    const auto bytes = CompletionAllocationFault::ByteVectorAllocationSize(std::string(padding, ' ').capacity() + 1);
    bool preserved = true;
    for (const bool marked : {false, true}) {
        EditorControl editor(frame);
        const auto start = marked ? 17 : 20;
        const auto end = marked ? 19 : 24;
        TestEditor::ResetStream(&editor, original.c_str(), start, end);
        EditorCoreObservation::SetRaw(editor, std::make_shared<const NativeByteRanges>(raw));
        editor.Send(SetStatus, Ok);
        bool rejected;
        {
            const CompletionAllocationFault::ScopedFailure failure(bytes);
            rejected = !EditorCoreObservation::DropSelection(editor, 1, padding) && failure.Injected();
        }
        if (!rejected || editor.Send(GetStatus) != BadAlloc || TestEditor::Text(&editor) != original ||
            *editor.RawNativeBytes() != raw || editor.Send(CanUndo) || editor.Send(GetModify) ||
            editor.Send(GetAnchor) != start || editor.Send(GetCurrentPos) != end) {
            std::println(stderr, "Virtual drop marked={} rejected={} length={}", marked, rejected,
                         editor.Send(GetLength));
            preserved = false;
            continue;
        }
        editor.Send(SetStatus, Ok);
        Require(EditorCoreObservation::DropSelection(editor, 1, 3), "retry drop beyond a nonempty line");
        const auto expected =
            "A   " + original.substr(start, end - start) + original.substr(1, start - 1) + original.substr(end);
        const auto ranges = marked ? NativeByteRanges{{4, 6}, {7, 9}, {10, 12}, {13, 15}, {16, 18}, {19, 21}}
                                   : NativeByteRanges{{9, 11}, {12, 14}, {15, 17}, {18, 20}, {21, 23}, {24, 26}};
        const auto check = [&] {
            Require(TestEditor::Text(&editor) == expected && *editor.RawNativeBytes() == ranges &&
                        editor.Send(GetAnchor) == 4 && editor.Send(GetCurrentPos) == 4 + end - start,
                    "virtual drop selects only the moved text and adjusts its native ranges");
        };
        check();
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
                "one Undo restores both the padding and the drag source");
        editor.Send(Redo);
        check();
    }
    Require(preserved, "failed padding preparation preserves the drag source");
    for (const bool tabs : {false, true}) {
        EditorControl editor(frame);
        TestEditor::ResetStream(&editor, "abc\n\nlast", 0, 2);
        editor.Send(SetTabWidth, 4);
        editor.Send(SetUseTabs, tabs);
        Require(EditorCoreObservation::DropSelection(editor, 4, 6), "move to virtual space on an empty line");
        const auto anchor = tabs ? 5 : 8;
        Require(TestEditor::Text(&editor) == (tabs ? "c\n\t  ab\nlast" : "c\n      ab\nlast") &&
                    editor.Send(GetAnchor) == anchor && editor.Send(GetCurrentPos) == anchor + 2,
                "virtual drop honors indentation tabs and selects just the source after deletion");
    }
}

void CheckIndentedDrop(EditorFrame* frame) {
    using enum Scintilla::Message;
    constexpr intptr_t indent = 3;
    constexpr intptr_t tabWidth = 4;
    constexpr intptr_t bufferLength = 2047;
    const auto bytes =
        CompletionAllocationFault::ByteVectorAllocationSize(std::string(bufferLength, ' ').capacity() + 1);
    for (const bool tabs : {false, true}) {
        EditorControl editor(frame);
        TestEditor::ResetStream(&editor, "   \nabc", 4, 6);
        editor.Send(SetTabWidth, tabWidth);
        editor.Send(SetUseTabs, tabs);
        editor.Send(SetStatus, Ok);
        const auto virtualSpace = bufferLength * (tabs ? tabWidth : 1) - indent;
        bool rejected;
        {
            const CompletionAllocationFault::ScopedFailure failure(bytes);
            rejected = !EditorCoreObservation::DropSelection(editor, indent, virtualSpace) && failure.Injected();
        }
        Require(rejected && editor.Send(GetStatus) == BadAlloc && TestEditor::Text(&editor) == "   \nabc" &&
                    !editor.Send(CanUndo) && !editor.Send(GetModify) && editor.Send(GetAnchor) == 4 &&
                    editor.Send(GetCurrentPos) == 6,
                "failed indentation allocation must retain dragged text");
        editor.Send(SetStatus, Ok);
        Require(EditorCoreObservation::DropSelection(editor, indent, 3), "retry the indented drop");
        const auto check = [&] {
            const auto anchor = tabs ? 3 : 6;
            Require(TestEditor::Text(&editor) == (tabs ? "\t  ab\nc" : "      ab\nc") &&
                        editor.Send(GetAnchor) == anchor && editor.Send(GetCurrentPos) == anchor + 2,
                    "a virtual move rewrites indentation with the configured tab stops");
        };
        check();
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == "   \nabc" && !editor.Send(CanUndo) && !editor.Send(GetModify),
                "one Undo restores indentation and dragged text");
        editor.Send(Redo);
        check();
    }
    EditorControl editor(frame);
    editor.Send(SetTabWidth, tabWidth);
    editor.Send(SetUseTabs, 1);
    editor.Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::Lf));
    TestEditor::ResetStream(&editor, "xx  \nlast", 0, 2);
    Require(EditorCoreObservation::DropSelection(editor, 4, 3) && TestEditor::Text(&editor) == "\t xx\nlast" &&
                editor.Send(GetAnchor) == 2 && editor.Send(GetCurrentPos) == 4,
            "moving the last nonblank text leaves indentation to normalize");
    TestEditor::ResetStream(&editor, "Axx\n  \nlast", 1, 4);
    Require(EditorCoreObservation::DropSelection(editor, 6, 3) && TestEditor::Text(&editor) == "A     xx\n\nlast" &&
                editor.Send(GetAnchor) == 6 && editor.Send(GetCurrentPos) == 9,
            "joining a nonblank prefix retains existing spaces at the destination");
}

void CheckVirtualCopy(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    const std::string original = "A\né é é é é é";
    const NativeByteRanges raw{{2, 4}, {5, 7}, {8, 10}, {11, 13}, {14, 16}, {17, 19}};
    TestEditor::ResetStream(&editor, original.c_str(), 17, 19);
    EditorCoreObservation::SetRaw(editor, std::make_shared<const NativeByteRanges>(raw));
    const auto bytes = CompletionAllocationFault::ByteVectorAllocationSize((raw.size() + 2) * sizeof(NativeByteRange));
    editor.Send(SetStatus, Ok);
    bool rejected;
    {
        const CompletionAllocationFault::ScopedFailure failure(bytes);
        rejected = !EditorCoreObservation::DropSelection(editor, 1, 3, false) && failure.Injected();
    }
    if (TestEditor::Text(&editor) != original)
        std::println(stderr, "Virtual copy left [{}]", TestEditor::Text(&editor));
    Require(rejected && editor.Send(GetStatus) == BadAlloc && TestEditor::Text(&editor) == original &&
                *editor.RawNativeBytes() == raw && !editor.Send(CanUndo) && !editor.Send(GetModify) &&
                editor.Send(GetAnchor) == 17 && editor.Send(GetCurrentPos) == 19,
            "a rejected virtual copy leaves no padding or changes to the source");
    editor.Send(SetStatus, Ok);
    Require(EditorCoreObservation::DropSelection(editor, 1, 3, false), "retry virtual copy");
    const NativeByteRanges copied{{4, 6}, {7, 9}, {10, 12}, {13, 15}, {16, 18}, {19, 21}, {22, 24}};
    const auto check = [&] {
        Require(TestEditor::Text(&editor) == "A   é\né é é é é é" && *editor.RawNativeBytes() == copied &&
                    editor.Send(GetAnchor) == 4 && editor.Send(GetCurrentPos) == 6,
                "virtual copy selects the new text and keeps both native ranges");
    };
    check();
    editor.Send(Undo);
    Require(TestEditor::Text(&editor) == original && *editor.RawNativeBytes() == raw && !editor.Send(CanUndo),
            "one Undo removes the copy and padding");
    editor.Send(Redo);
    check();

    EditorControl external(frame);
    TestEditor::ResetStream(&external, "   \nlast", 0, 5);
    external.Send(SetTabWidth, 4);
    external.Send(SetUseTabs, 1);
    external.Send(SetEOLMode, std::to_underlying(Scintilla::EndOfLine::CrLf));
    Require(EditorCoreObservation::ExternalDrop(external, 3, 3, "X\nY") &&
                TestEditor::Text(&external) == "\t  X\r\nY\nlast" && external.Send(GetAnchor) == 3 &&
                external.Send(GetCurrentPos) == 7,
            "external drop converts line endings, ignores the old selection and excludes new indentation");
    external.Send(Undo);
    Require(TestEditor::Text(&external) == "   \nlast" && !external.Send(CanUndo),
            "one Undo restores the original indentation after an external drop");
}

void CheckDropBeyondSelection(EditorFrame* frame) {
    using enum Scintilla::Message;
    bool placed = true;
    for (const bool move : {false, true}) {
        EditorControl editor(frame);
        editor.Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
        editor.Send(SetUseTabs, 0);
        TestEditor::ResetStream(&editor, "Axx\nlast", 1, 3);
        const auto expected = move ? "A   xx\nlast" : "Axx   xx\nlast";
        const auto start = move ? 4 : 6;
        const bool accepted = EditorCoreObservation::DropSelection(editor, 3, 3, move);
        if (!accepted || TestEditor::Text(&editor) != expected || editor.Send(GetAnchor) != start ||
            editor.Send(GetCurrentPos) != start + 2) {
            std::println(stderr, "Beyond selection move={} accepted={} text=[{}]", move, accepted,
                         TestEditor::Text(&editor));
            placed = false;
            continue;
        }
        editor.Send(Undo);
        Require(TestEditor::Text(&editor) == "Axx\nlast" && !editor.Send(CanUndo), "undo virtual drop at line end");
        editor.Send(Redo);
        Require(TestEditor::Text(&editor) == expected && editor.Send(GetAnchor) == start &&
                    editor.Send(GetCurrentPos) == start + 2,
                "redo virtual drop at line end");
    }
    Require(placed, "a drop beyond a selected line end is outside the source");
    EditorControl editor(frame);
    editor.Send(SetUseTabs, 1);
    editor.Send(SetTabWidth, 4);
    TestEditor::ResetStream(&editor, "  xx\nlast", 4, 2);
    Require(EditorCoreObservation::DropSelection(editor, 4, 3) && TestEditor::Text(&editor) == "\t xx\nlast" &&
                editor.Send(GetAnchor) == 2 && editor.Send(GetCurrentPos) == 4,
            "when the source ends at the drop offset, only surviving indentation counts");
    TestEditor::ResetStream(&editor, "Axx\nlast", 1, 3);
    editor.Send(SetSelectionNCaretVirtualSpace, 0, 4);
    Require(EditorCoreObservation::DropSelection(editor, 3, 3) && TestEditor::Text(&editor) == "Axx\nlast" &&
                !editor.Send(CanUndo) && editor.Send(GetSelectionNCaretVirtualSpace, 0) == 3,
            "a virtual column still inside the source remains a self-drop");
}

void CheckPartialDrag(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    for (const std::string unit : {"中", "😀", "\r\n"}) {
        const auto before = "a" + unit + "bc";
        const auto end = static_cast<intptr_t>(1 + unit.size());
        for (const bool move : {false, true}) {
            for (const auto edge : {intptr_t{1}, end}) {
                TestEditor::ResetStream(&editor, before.c_str(), edge, 2, Scintilla::EndOfLine::CrLf);
                Require(EditorCoreObservation::DropSelection(editor, before.size(), 0, move),
                        "drop a partially selected character at EOF");
                const auto after = (move ? "abc" : before) + unit;
                Require(TestEditor::Text(&editor) == after, "moving or copying cannot split a character or CRLF");
                TestEditor::RequireSelection(&editor, after.size() - unit.size(), after.size(),
                                             "drop selects the full character");
                editor.Send(Undo);
                Require(TestEditor::Text(&editor) == before && !editor.Send(CanUndo),
                        "one Undo restores the original drag source");
                TestEditor::RequireSelection(&editor, edge, 2, "Undo restores the original byte selection");
                editor.Send(Redo);
                Require(TestEditor::Text(&editor) == after, "Redo repeats the whole-character drop");
            }
        }
    }
}

void CheckProtectedDrop(EditorFrame* frame) {
    using enum Scintilla::Message;
    constexpr int protectedStyle = 60;
    bool preserved = true;
    for (const std::string_view operation : {"move", "indent", "external"}) {
        EditorControl editor(frame);
        editor.Send(SetLexer, SCLEX_CONTAINER);
        editor.Send(StyleSetChangeable, protectedStyle, 0);
        editor.Send(TextHeight);
        editor.Send(SetUseTabs, 1);
        editor.Send(SetTabWidth, 4);
        TestEditor::ResetStream(&editor, "   \nabc", 4, 6);
        const auto position = operation == "move" ? 5 : 1;
        editor.Send(StartStyling, position);
        editor.Send(SetStyling, 1, protectedStyle);
        Require(editor.Send(GetStyleIndexAt, position) == protectedStyle, "apply protection to the drop fixture");
        const bool accepted = operation == "external"
                                  ? EditorCoreObservation::ExternalDrop(editor, 3, 3, "X")
                                  : EditorCoreObservation::DropSelection(editor, 3, operation == "move" ? 0 : 3);
        if (accepted || TestEditor::Text(&editor) != "   \nabc" || editor.Send(GetModify) || editor.Send(CanUndo) ||
            editor.Send(GetAnchor) != 4 || editor.Send(GetCurrentPos) != 6) {
            std::println(stderr, "Protected {} accepted={} text=[{}]", operation, accepted, TestEditor::Text(&editor));
            preserved = false;
        }
        if (operation == "move" && !accepted) {
            Require(EditorCoreObservation::DropSelection(editor, 3, 0, false) &&
                        TestEditor::Text(&editor) == "   ab\nabc",
                    "a protected source can still be copied to a writable location");
        }
    }
    Require(preserved, "dragging cannot duplicate protected source text or replace protected indentation");
    for (const std::string_view operation : {"copy", "move", "external", "at caret"}) {
        EditorControl target(frame);
        target.Send(SetLexer, SCLEX_CONTAINER);
        target.Send(StyleSetChangeable, protectedStyle, 0);
        target.Send(TextHeight);
        for (const int pos : {3, 4, 5}) {
            const int anchor = operation == "at caret" ? pos : 2;
            const int caret = operation == "at caret" ? pos : 0;
            TestEditor::ResetStream(&target, "ab XX!", anchor, caret);
            target.Send(StartStyling, 3);
            target.Send(SetStyling, 2, protectedStyle);
            const bool accepted = operation == "external" || operation == "at caret"
                                      ? EditorCoreObservation::ExternalDrop(target, pos, 0, "ab")
                                      : EditorCoreObservation::DropSelection(target, pos, 0, operation == "move");
            if (pos == 4) {
                if (accepted || TestEditor::Text(&target) != "ab XX!" || target.Send(CanUndo) ||
                    target.Send(GetModify) || target.Send(GetAnchor) != anchor || target.Send(GetCurrentPos) != caret) {
                    std::println(stderr, "Protected drop target accepted {}: <{}>", operation,
                                 TestEditor::Text(&target));
                    preserved = false;
                }
            } else {
                std::string expected = "ab XX!";
                expected.insert(pos, "ab");
                if (operation == "move") expected.erase(0, 2);
                Require(accepted && TestEditor::Text(&target) == expected && target.Send(CanUndo),
                        "a drop at either edge of protected text remains available");
                target.Send(Undo);
                Require(TestEditor::Text(&target) == "ab XX!" && !target.Send(CanUndo), "undo a boundary drop");
            }
        }
    }
    Require(preserved, "a protected drop target rejects moves and copies without deleting their source");
    EditorControl editor(frame);
    editor.Send(SetLexer, SCLEX_CONTAINER);
    editor.Send(StyleSetChangeable, protectedStyle, 0);
    editor.Send(TextHeight);
    TestEditor::ResetStream(&editor, "a中bc", 1, 2);
    editor.Send(StartStyling, 3);
    editor.Send(SetStyling, 1, protectedStyle);
    Require(!EditorCoreObservation::DropSelection(editor, 6) && TestEditor::Text(&editor) == "a中bc" &&
                !editor.Send(CanUndo),
            "a move cannot consume a protected byte beyond the selected prefix");
    TestEditor::RequireSelection(&editor, 1, 2, "a blocked move preserves the partial selection");
    Require(EditorCoreObservation::DropSelection(editor, 6, 0, false) && TestEditor::Text(&editor) == "a中bc中",
            "a protected partial selection can still be copied intact");
}

void CheckLineCutAllocation(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    editor.SetLineSelectionMode(LineSelectionMode::VisualStudio);
    editor.Occurrences().SetOptions(0);
    const std::string line(2047, 'x');
    const auto allocation = CompletionAllocationFault::ByteVectorAllocationSize(line.capacity() + 1);
    bool preserved = true;
    for (const bool explicitLine : {false, true}) {
        TestEditor::ResetStream(&editor, line.c_str(), 15, explicitLine ? 4 : 15);
        editor.Send(SetStatus, Ok);
        bool injected = false;
        bool escaped = false;
        {
            const CompletionAllocationFault::ScopedFailure failure(allocation);
            try {
                if (explicitLine)
                    editor.CutLine();
                else
                    editor.Cut();
            } catch (const std::bad_alloc&) {
                escaped = true;
            }
            injected = failure.Injected();
        }
        if (!injected || escaped || editor.Send(GetStatus) != BadAlloc || TestEditor::Text(&editor) != line ||
            editor.Send(GetModify) || editor.Send(CanUndo)) {
            std::println(stderr, "Cut Line explicit={} injected={} escaped={}", explicitLine, injected, escaped);
            preserved = false;
        }
    }
    Require(preserved, "a rejected whole-line copy reports the error before deleting any bytes");
}

void CheckSelectionAllocation(EditorFrame* frame) {
    using enum Scintilla::Message;
    EditorControl editor(frame);
    // RangeText, the combined ranges and SelectionText each allocate this size.
    // Reject the next copy made for the caller, including the string terminator.
    constexpr size_t bufferSize = 128;
    const std::string text(bufferSize - 1, '1');
    bool preserved = true;
    for (const std::string_view operation : {"radix", "mark", "text", "utf8", "native"}) {
        editor.Occurrences().SetOptions(0);
        TestEditor::ResetStream(&editor, text.c_str(), text.size(), 0);
        editor.Send(SetStatus, Ok);
        bool injected = false;
        bool escaped = false;
        std::string copied;
        try {
            const bool native = operation == "native";
            const CompletionAllocationFault::ScopedFailure failure(native ? 0 : bufferSize, native ? 0 : 3);
            if (native)
                copied = editor.NativeSelectedBytes();
            else if (operation == "radix")
                editor.ConvertNumberRadix(16);
            else if (operation == "mark")
                editor.Occurrences().SetOptions(MarkOccurrenceOption_Enabled);
            else if (operation == "text")
                copied = editor.SelectedBytes(std::nullopt, SelectionFormat::Text);
            else
                copied = editor.SelectionUtf8();
            injected = failure.Injected();
        } catch (const std::bad_alloc&) {
            escaped = true;
        }
        if (!injected || escaped || !copied.empty() || editor.Send(GetStatus) != BadAlloc ||
            TestEditor::Text(&editor) != text || editor.Send(GetModify) || editor.Send(CanUndo) ||
            editor.Send(GetAnchor) != static_cast<intptr_t>(text.size()) || editor.Send(GetCurrentPos) ||
            editor.Occurrences().MatchCount() || editor.Occurrences().Pending()) {
            std::println(stderr, "Rejected {} copy: injected={} escaped={} length={} status={}", operation, injected,
                         escaped, editor.Send(GetLength), editor.Send(GetStatus));
            preserved = false;
        }
    }
    Require(preserved, "failure to copy the selection leaves the text and history intact");
}

void CheckDocumentAllocation(EditorFrame* frame) {
    using enum Scintilla::Message;
    const auto path = TestFiles::TemporaryDirectory("incoming.txt");
    const std::string text(8192, 'a');
    TestFiles::WriteBytes(path, text);
    // The loader asks for a spare byte, and SplitVector adds a zero sentinel.
    const auto requested = text.size() + 1 + sizeof(int);
    const auto bytes = CompletionAllocationFault::ByteVectorAllocationSize(requested);
    bool preserved = true;
    for (const bool convert : {false, true}) {
        // The second equal-sized allocation holds the style bytes.
        for (const size_t skip : {0u, 1u}) {
            EditorControl editor(frame);
            DocumentSession document(editor);
            document.New();
            document.SelectLanguage(SyntaxLanguage::Cpp);
            const auto lexer = editor.Send(GetLexer);
            const std::string previous = convert ? text : "unsaved edits";
            editor.Send(AddText, previous.size(), reinterpret_cast<intptr_t>(previous.data()));
            editor.Send(SetSel, 3, 1);
            const auto current = document.CurrentEncoding();
            const auto replace = [&] {
                if (convert) return document.SelectEncoding(EncodingChoice(FileEncoding::Windows1252, false, true));
                return document.Load(DocumentLoad::Open{TestFiles::Filename(path), FileEncoding::Utf8}).status ==
                       OpenStatus::Opened;
            };
            bool accepted = false;
            bool injected = false;
            {
                const CompletionAllocationFault::ScopedFailure failure(bytes, skip);
                accepted = replace();
                injected = failure.Injected();
            }
            if (!injected || accepted || editor.Send(GetStatus) != BadAlloc || TestEditor::Text(&editor) != previous ||
                !document.Path().empty() || document.CurrentEncoding() != current || !document.IsModified() ||
                !editor.Send(CanUndo) || editor.Send(GetAnchor) != 3 || editor.Send(GetCurrentPos) != 1) {
                std::println(stderr, "Rejected allocation: convert={} injected={} accepted={} length={} status={}",
                             convert, injected, accepted, editor.Send(GetLength), editor.Send(GetStatus));
                preserved = false;
                continue;
            }
            editor.Send(SetStatus, Ok);
            Require(replace() && TestEditor::Text(&editor) == text && !editor.Send(CanUndo),
                    "retry installs the complete incoming document");
            if (convert) Require(editor.Send(GetLexer) == lexer, "encoding conversion retains the current lexer");
        }
    }
    std::filesystem::remove(path);
    Require(preserved, "document storage must be available before clearing unsaved text");
}

void CheckBufferGrowth(EditorControl& editor) {
    core::SplitVector<char> bytes;
    bytes.ReAllocate(8);
    bytes.InsertFromArray(0, "abcd", 4);
    const auto gap = bytes.GapLength();
    bool rejected = false;
    {
        const CompletionAllocationFault::ScopedFailure failure;
        try {
            bytes.ReAllocate(1024);
        } catch (const std::bad_alloc&) {
            rejected = failure.Injected();
        }
    }
    Require(rejected, "reject a text buffer expansion");
    const bool unchanged = bytes.GapLength() == gap && bytes.Length() == 4;
    if (!unchanged) std::println(stderr, "Failed reserve changed the gap from {} to {}", gap, bytes.GapLength());

    core::SplitVector<char> full;
    full.ReAllocate(4);
    full.InsertFromArray(0, "abcd", 4);
    for (const char value : std::string_view("XYZ")) {
        full.ReAllocate(static_cast<size_t>(full.Length()) + 1);
        Require(full.GapLength() == 1, "each one-byte expansion creates one usable byte");
        full.Insert(2, value);
    }
    Require(unchanged, "a rejected expansion leaves the original gap intact");
    bytes.ReAllocate(1024);
    bytes.Insert(2, 'X');
    Require(std::string_view(bytes.BufferPointer()) == "abXcd" && std::string_view(full.BufferPointer()) == "abZYXcd",
            "both a retried expansion and one-byte expansions support insertion inside the buffer");

    using enum Scintilla::Message;
    editor.Send(SetText, 0, reinterpret_cast<intptr_t>("abc"));
    editor.Send(ClearAll);
    const auto* empty = reinterpret_cast<const char*>(editor.Send(GetCharacterPointer));
    Require(empty && *empty == '\0', "a cleared document exposes a terminated empty character buffer");
}

void CheckSurfaces(EditorFrame* frame, bool presented) {
    Require(presented, "the native compositor presents the surface failure fixture");
    wxBitmap bitmap;
    Require(bitmap.Create(160, 100), "the borrowed-context fixture owns a native bitmap");
    wxMemoryDC borrowed(bitmap);
    const auto font = core::Font::Allocate(core::FontParameters(
        core::Platform::DefaultFont(), 12, Scintilla::FontWeight::Normal, Scintilla::FontStretch::Normal, false,
        Scintilla::FontQuality::QualityDefault, Scintilla::Technology::Default, Scintilla::CharacterSet::Default));
    CheckInitialization(*frame, borrowed, *font, true);
    CheckInitialization(*frame, borrowed, *font, false);
    CheckUnavailableContext(*frame, borrowed, *font);
    CheckDrawingFactory(*frame->Editor(), borrowed, *font);
    CheckClipFailures(*frame, borrowed);
    CheckNativeRecovery(frame->Editor());
    CheckCommittedModificationRecovery(frame->Editor());
    CheckUndoRecovery(frame->Editor());
    CheckRectangularUndoRecovery(frame->Editor());
    CheckBufferGrowth(*frame->Editor());
    CheckDocumentAllocation(frame);
    CheckSelectionAllocation(frame);
    CheckLineCutAllocation(frame);
    CheckPasteBoundaries(frame);
    CheckPasteAllocation(frame);
    CheckMoveAllocation(frame);
    CheckVirtualDrop(frame);
    CheckIndentedDrop(frame);
    CheckVirtualCopy(frame);
    CheckProtectedDrop(frame);
    CheckPartialDrag(frame);
    CheckDropBeyondSelection(frame);
    CheckAppendFailure(frame);
    CheckClipboardAppendSelection(frame);
    CheckSwapFailure(frame);
    CheckPartialReplacements(frame);
    CheckProtectedReflow(frame->Editor());
}

class SurfaceInitializationApp final : public wxApp {
public:
    bool OnInit() override {
        std::set_terminate([] { std::_Exit(86); });
        auto* frame = new EditorFrame;
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                CheckSurfaces(frame, presented);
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
wxIMPLEMENT_APP(SurfaceInitializationApp);
