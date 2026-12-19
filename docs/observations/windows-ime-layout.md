# Windows inline IME and horizontal viewport

The Windows adapter now uses the pinned Notepad4 `ScintillaWin` inline
composition algorithm. The user explicitly selected inline composition as the
Windows default. `SetIMEInteraction(Windowed)` remains available to API callers.
The IMM implementation lives in `src/editor/platform/windows_ime.cpp`.

On Windows, Settings > Advanced Settings > Use Inline Mode IME selects the
actual editor interaction. The original `[Settings] UseInlineIME` key imports
`0` as Windowed and `1` as Inline; an absent key retains this application's
Inline default. The setting follows Save Settings On Exit and Save Settings Now,
including an actual Tools > Restart. Linux does not expose this Windows command
and preserves an imported Windows key without rewriting it.

The approved mode-change rule (2026-12-07) checks composition when the menu
command executes. An active composition keeps its current mode and text, with
status-bar guidance to commit or cancel and then retry. After Space or Escape,
choosing the command again switches immediately. If Windows already ended the
composition while opening its native menu, the command switches normally.
There is no deferred mode change. This corrects the pinned original's
Inline-to-Windowed path where Space could discard the uncommitted composition.

Preedit characters use the core's tentative document text, normal styles and
wrapping. The system composition window is suppressed in inline mode; native
candidate positioning follows the original Chinese/Japanese/Korean rules.
The Windows adapter starts tentative editing before replacing the selection
or padding virtual columns. Every update restores the original selections,
including their order and direction. Cancelling restores marker handles on
the original rows even when the preview replaced the entire document.
Committing a word uses the same range
and indentation handling as typing, preserves the IME character source and
groups the entire result into one undo action.

While an inline preview is present, Save and Save Copy ask the user to
confirm or cancel the input before retrying. The check precedes cleanup and
opening a write transaction. Save Backup is disabled during that interval,
and periodic backup leaves the revision eligible for its next timer tick.
Windowed input with no tentative document bytes can still save normally.

Windowed composition font height now comes from the current style's zoomed
point size and window DPI. The previous adapter used the complete line height,
including leading: at 144 DPI it requested -28 pixels instead of -24.

New/replaced documents start tracked horizontal width at one pixel instead of
the core's 2000-pixel initial estimate. Native horizontal page size uses the
text viewport, excluding margins. Wrapped views expose no horizontal range.

The requested View > Auto-Shrink Horizontal Scrollbar option is off by default,
retaining original deletion behavior. Enabling the option or deleting text
requests a new measurement on the next unwrapped paint, using the core's
visible-line widths and clamping stale horizontal offsets. Subsequent paints
retain that width, avoiding a visibility/viewport feedback loop at the bottom edge.
Offscreen long lines expand the range when displayed, as in original width
tracking. This avoids scanning the full document after every edit. The choice
is saved as `AutoShrinkScrollWidth` in the separate `[wxnotepad]` INI section,
with the existing Save Settings On Exit / Save Settings Now rules.

## Verification

`windows_ime_geometry` also calls the Windows adapter directly with preedit
and result strings. It checks shared virtual columns, bookmarks between CR
and LF, cancellation of a selection replacement and Undo/Redo. It verifies
that protected destinations reject a whole word before any caret edits text,
marks a character or clears pending Redo. With undo recording disabled, only
confirmed text enters the document. Preview updates and cancellation preserve
pending Redo, its selection and native byte ranges, even when Redo reaches
the save point. Carets stay inside each preview and snap to the start of
a supplementary character when the reported UTF-16 offset splits its
surrogate pair. These checks do not switch keyboard layouts.

The new `windows_inline_ime_input` test uses actual native Pinyin keyboard
input and observes the OS composition/result messages. It checks that preedit
belongs to the editor text and wraps, Esc preserves the save point/history,
and committing a word supports one Undo followed by Redo. It requires
`WXNOTEPAD_TEST_PINYIN=1`, a Simplified Chinese Pinyin input method and access
to the input desktop; it returns CTest skip code 77 without opt-in or when no
Simplified Chinese layout is installed.
It verifies ownership/focus before injecting keys and does not use the clipboard.
Directed native mouse-down and focus-loss checks verify completion at the
original insertion point before moving the selection, followed by public Undo.

Before the inline port the native preedit/text assertion failed. Afterward the
complete composition/cancel/commit/Undo/Redo sequence passed. The user confirmed
matching font size and baseline, normal wrapping without covering line numbers,
and correct Undo with Microsoft Pinyin at 150% scaling.

`windows_ime_geometry` also checks the actual IMM font height. `word_wrap_view`
checks empty, long, replaced-short and wrapped native scroll ranges on Windows,
X11 and Wayland. The Wayland test waits for presentation and the observable
scroll range instead of assuming that the first paint has already completed.
The input and search-wrap fixtures likewise wait for the actual scroll range
before sending or snapshotting offsets, preserving their original assertions.
It also checks default width retention, the shrink toggle, deletion and a
remaining long line, offset repair and Undo/Redo. Independent application
processes verify the setting's default, save/restart, disabled exit-save and
explicit-save behavior without losing unrelated INI entries.

Raw logs, the unviewed user screenshot and original public-API scroll captures
are retained under
`E:/NewNotepad4/wxnotepad-evidence/windows-ime-layout-2026-11-07`.
Linux human IME validation remains deferred.

`windows_ime_mode_change_*` exercises the approved rule through actual native
menu pointer input and real Microsoft Pinyin. Four renderer/initial-mode cases
cover retained active input, explicit Space/Escape followed by retry, truthful
menu state and normal selection after a system-ended composition. Two GDI
Inline cases additionally verify the exact Simplified and Traditional Chinese
status-bar guidance. These cases require the same Pinyin opt-in as the existing
input checks and retain a 60-second case deadline. The existing four ordinary
interaction cases keep their named phases, inputs, assertions and budgets.
The independent original observations, user decision, genuine RED and focused
GREEN evidence are retained under
`F:/wxnotepad-evidence/ime-reload-328-366-2026-12-07/328` and the sibling `vm`
directory.
