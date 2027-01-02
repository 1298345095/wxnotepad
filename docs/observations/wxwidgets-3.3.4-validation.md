# wxWidgets 3.3.4 validation observations

The first PR284 coverage run failed `original_run_command` and
`original_default_fonts` on both Linux backends:

https://github.com/1298345095/wxnotepad/actions/runs/45932713653

PR285's independent X11 map-readiness fix was then merged into the upgrade
branch at `6d4db037`, starting run
https://github.com/1298345095/wxnotepad/actions/runs/45936197133 .
Local controls at that revision still failed both cases on 3.3.4, while the
unchanged 3.3.3 cases passed on the same host and both backends.

## Accelerator observation

Upstream commit
[1043551376](https://github.com/wxWidgets/wxWidgets/commit/10435513765b6e7804c2d4a0b5b23d45c063a483)
deliberately changes wxGTK's default accelerator priority. In the pinned 3.3.4
`src/gtk/window.cpp`, wx sends `CHAR_HOOK`, lets GTK activate a matching menu
accelerator, and sends `KEY_DOWN` only if the key was not handled.

Tagged observation of the same real Alt+F12 recorded `CHAR_HOOK` with `wxMOD_ALT`
on both deps builds. Only 3.3.3 also emitted `KEY_DOWN`. On 3.3.4 the correct native font
chooser had already appeared and its initial values were correct when the
old `KEY_DOWN`-specific observer failed.

The font fixture observes the real F12 key and exact Alt modifier at `CHAR_HOOK`
before accelerator dispatch. It retains the complete native chooser, cancel,
font-setting, Shift+F12, completion and document/history checks. The earlier
modifier-loss regression remains covered by the chooser's rejection of the
incorrect bare-F12 Select Scheme dialog as well as the exact modifier check.

## Modal-exit observation

3.3.4 changes wxGTK `IsModal()` to test whether `m_modalLoop` exists.
`EndModal()` hides the dialog and requests loop exit; the loop object is
destroyed after the executing callback returns. Changes include
[ee3afacf15](https://github.com/wxWidgets/wxWidgets/commit/ee3afacf157574c2a180c1b45a43c040481b6875),
[1f3403d587](https://github.com/wxWidgets/wxWidgets/commit/1f3403d5872559a9ed4c2d468896a7ea0e534db1)
and [c25ca728cc](https://github.com/wxWidgets/wxWidgets/commit/c25ca728cc3ce457cc82f1a8cf81a4a7a94ab14a).

For the literal `$HOME` executable sample, both deps builds reported a hidden dialog,
`wxID_OK` and no launch feedback after clicking Run. At that callback boundary,
`IsModal()` was false on 3.3.3 and true on 3.3.4. The latter was incorrectly
interpreted as a failed launch.

The callback checks that successful launch hides the window. The existing
`IsModal()==false` requirement is checked at `wxModalDialogHook::Exit`, where the
modal loop has actually finished. This also checks the hidden state, OK return
code and receipt of the exit callback. All literal executable-name, actual-child
argv, working-directory and disk-byte assertions remain unchanged. An exit-check
failure preserves any earlier action error.

## Windows IME-consumed Escape

The comparison run at `6d4db037` failed `original_extra_escape` on Windows.
Same-host unchanged 3.3.3 passed the complete case in 3.53 seconds. On 3.3.4,
the physical initial keydown and retrieved VK_PROCESSKEY press/release pair
were observed, but the old expected Escape CHAR_HOOK was absent. The preceding
no-minimize, composing text, selection and undo checks passed.

Upstream
[058ce47c60](https://github.com/wxWidgets/wxWidgets/commit/058ce47c60e773f60e70b9e3e9c0fdf524205ecd)
intentionally moves Escape character-hook generation from WH_KEYBOARD to
`wxGUIEventLoop::PreProcessMessage` to fix IME cancellation problems, including
[#27145](https://github.com/wxWidgets/wxWidgets/issues/27145). The retained native
replay transforms the consumed Escape into VK_PROCESSKEY at WH_GETMESSAGE;
3.3.4 correctly emits no Escape character hook for that message.

The user approved checking exactly zero Escape character hooks while retaining
the physical non-repeat keydown, complete VK_PROCESSKEY pair, no minimize,
document/Undo, next independent Escape minimize, restore and working Undo.
The complete candidate case passed in 3.35 seconds and its configuration
lifecycle case passed in 22.56 seconds. Product Escape handling is unchanged.

## Base64 timeout evidence

The same hosted Windows comparison timed out `original_base64_conversion` at
its unchanged 60-second guard without flushed output. Same-host 3.3.4 complete
checks passed once in 17.75 seconds and three monitored runs passed in
15.81–16.40 seconds; the 3.3.3 control passed in 17.27 seconds. These are
correctness checks, not benchmark results. They do not establish a timeout fix.

A separate owned copy used Windows 11's per-process `activeCodePage=en-US`
manifest setting while retaining the original manifest's other entries.
The fixture confirmed GetACP=1252 (matching hosted Windows) and passed the
complete original case. The ordinary host uses CP936. This excludes the code
page difference alone as a local reproducer; no application manifest setting
is changed by the PR.

The fixture now flushes its major phases and reuses the existing external
Windows hang monitor to capture at 45 seconds before the original timeout.
The hosted artifact retains the dump and matching executable. All 498 captured
samples, command/selection/history, native ANSI and character-information
assertions remain unchanged.

Controlled native clipboard contention at the real Character Info copy exposed
a concrete hang path. The original assertion failed, but wxLogGui opened a
second `Base64_conversion Error` modal dialog and the complete fixture timed
out at 60 seconds. The 45-second dump's GUI thread was in
`user32!DialogBoxIndirectParamW`; the matching visible-window receipt and
binary are retained under `clipboard-busy-before/`.

The fixture now uses wxLogStderr on Windows, following the existing Character
Info fixture. The same complete contention replay retains the clipboard errors
and failing assertion, and exits with code 1 in 17.33 seconds instead of
hanging. This corrects failure reporting, not the failed clipboard operation.

The maintained `native_base64_clipboard_error` case holds the native clipboard
on another thread at that same copy boundary, with a three-second maximum
hold and automatic release. It requires the actual clipboard error, original
assertion message and child exit 1. Before the log-target fix it fails the
ten-second child deadline in the extra modal dialog. Its separate 20-second
CTest guard and Windows-only registration leave all existing test positions,
Linux shard assignments, original samples and original timeouts intact.
With the fix, this new regression passes in 1.52 seconds; the final complete
Base64 and Escape cases pass in 16.57 and 3.38 seconds. Native Windows
clang-tidy completed with the project's blocking checks preserved.

The first hosted timeout did not retain a dump, so its exact cause remains
unconfirmed. This controlled replay fixes a proven matching timeout path;
passing reruns alone are not treated as proof of the first timeout's cause.

## Periodic-backup interval-reset observation

Final-state run
[45945472851](https://github.com/1298345095/wxnotepad/actions/runs/45945472851)
passes Windows, ordinary Linux and X11 coverage, plus Quality, CodeQL and Fuzz.
Only Wayland coverage fails `original_periodic_backup` at the interval-reset
no-backup assertion; Sonar is consequently blocked before analysis.

The old fixture sets a 500 ms period, waits 350 ms, changes it through the real
settings dialog to 300 ms, and pumps another 200 ms before requiring no backup.
Native dialog/event dispatch can consume its remaining 150/100 ms margins.
A controlled 150 ms delay after the settings return reproduces the same
assertion despite a correct timer: native receipts show the new timer starting
at 345457973 ms, the backup at 345458276 ms (303 ms later), and the assertion
after 345458328 ms. The hosted run lacks these receipts, so its exact delayed
boundary is not established by the original log alone.

The user approved scaling this fixture's periods/waits to
5,000/3,000 ms and 3,500/2,000 ms. The sequence still crosses the old deadline
before the no-backup observation and remains before the restarted deadline,
with wider native scheduling margins. Failure output records actual settings
and subsequent wait durations. All functional assertions, other inputs
(including real 125 ms periodic/continuous-edit/rotation checks), the existing
two-second eventual-backup wait, 90-second case guard and default concurrency
are retained. Product timer code is unchanged; wxGTK's timer implementation
also has no 3.3.3-to-3.3.4 change.

The complete candidate passes Windows/X11/Wayland in 15.49/14.33/18.07 seconds.
The same injected 150 ms delay passes in 18.04 seconds. Deliberately suppressing
only the new interval's reset still fails the original no-backup assertion in
9.12 seconds; restoring correct product code and rebuilding passes in
18.05 seconds. All temporary delay, timer receipts and product fault injection
are removed. The exact approved proposal, patch and controls are retained under
`ci-284/periodic/` in the local evidence root below.

## Approval and validation

The user explicitly approved the modal, accelerator and Escape observation
changes after reviewing the exact candidates and old/new evidence. Neither
product behavior nor samples were changed. The existing 90-second Run Command,
60-second font/Escape/Base64 and 120-second Escape lifecycle limits, inner
waits, default concurrency and 80%/3% quality gates remain.

Both complete cases passed with the candidate on 3.3.3 and 3.3.4, under X11 and
Wayland: eight Linux case executions. Both Windows 3.3.4 cases also passed.
Canonical clang-format passed for all 574 maintained files. Hosted final-state
checks remain required separately.

The final Windows follow-up with the registered Base64 monitor and approved
Escape observation passed both complete cases (15.82 and 3.51 seconds).

Local evidence and the approved proposal are retained under
`F:/wxnotepad-evidence/wxwidgets-3.3.4-upgrade-2026-11-26/ci-284/`, with native
controls under `<linux-work-root>/wxnotepad-wxwidgets-3.3.4-2026-11-26/ci-followup/`.
