# Other Window RTL layout

Settings > Advanced Settings > RTL Layout (GDI) > Other Window restores the
pinned Notepad4 `WindowLayoutRTL` preference. The reference is Notepad4 commit
`89b8b36e0ee2c23f73be922315f17261ccfbbe1a`. Linux calls the group RTL Layout
because this preference does not select a Windows rendering backend.
English, Simplified Chinese and Traditional Chinese use the existing catalogs.

## Scope and lifecycle

The original Boolean lives in `[Settings] WindowLayoutRTL`, defaults to false,
and is independent of editor RTL and UI language. Changing the checkbox changes
the preference immediately. Applicable controls and native messages created
subsequently use the new value; already open controls retain their layout.

The mirrored controls are the current/default encoding trees, syntax scheme
and style trees, Recent Files and Favorites file lists, and the existing Open
Document With program list. Their dialog containers and ordinary action buttons
retain the platform's LTR arrangement. The main window, menu bar, status bar and
editor also remain LTR. This does not reverse document bytes or logical selection,
change encoding, clear undo history, or change the selected UI language.

Windows stock application message dialogs fully mirror, including their
title/icon and button arrangement. This matches the original's observed native
behavior even though its source names the message flag `MB_RTLREADING`. GTK
mirrors the native message widget subtree and reverses native button order;
window decorations remain toolkit/window-manager controlled. Ordinary dialogs,
including an ordinary dialog sharing a message caption, remain LTR.

Import, explicit Save Settings Now, Save Settings On Exit and Tools > Restart
use the existing settings lifecycle. An explicit save works with exit saving
disabled. Saving false removes the original false-default field. Independent
process checks cover enabled and disabled exit saving, explicit persistence,
restart, reloading true/false and preservation of unrelated settings.

## Native platform differences

| Surface | Windows | X11 and Wayland (GTK) |
| --- | --- | --- |
| Trees | Native mirrored hierarchy and real pointer selection | Native GTK mirrored hierarchy and real pointer selection |
| File lists | Native right-anchored label and pointer selection | The generic wx list's existing input/drawing children receive the same direction, so physical hit testing matches the visible row |
| Open Document With | Existing list box, scrollbar on the left | Existing list box, scrollbar on the left |
| Ordinary dialog buttons | OK precedes Cancel from left to right | Cancel precedes OK from left to right, retaining GTK convention |
| Stock save question | RTL order is Cancel, Discard, Save from left to right; Save retains focus | Native LTR order Discard, Cancel, Save reverses to Save, Cancel, Discard; Save retains its default action |

The SDK is wxWidgets 3.3.4, source tag commit
`6a42a4b999b127cf28a8b5fe686da6b8ca93a9b8`. Its stock Windows TaskDialog API
has no independent per-message RTL setter. A frame-owned modal hook scopes a
one-shot thread CBT adapter to the owned native dialog creation and sets the
actual HWND extended layout style before its children are created. Updating
only `CREATESTRUCT.dwExStyle` was observed to leave the actual HWND LTR.
The GTK adapter mirrors the owned `GtkMessageDialog` subtree at native map.
Neither path changes the frame or application default direction.

The scope ends after the native match, modal exit, destruction or a generation
checked deferred cleanup. Modal-depth validation also rejects a creation after
another modal hook preempts the message before wx creates its normal exit guard.
The fixture checks a same-owner, same-caption ordinary dialog created before
yielding after that preemption, and a nested owned stock message cancelled back
to an ordinary LTR modal dialog.

## Evidence and validation status

Evidence is retained under
`F:/wxnotepad-evidence/rtl-layout-327-326-2026-12-07/`.
The original Windows application was inspected in all three UI languages at
144 DPI. `vm/original327-messages-01` records its full native message mirroring.
The controls checkpoint `7216ac07` passed the Windows native flow in 2.03 seconds.
The separate process fixture at `bdebd911` passed Windows lifecycle and both
Chinese locales, plus X11 and Wayland lifecycle/localized cases.

The message WIP passed English, Simplified Chinese, Traditional Chinese and
scale-2 native cases on both X11 and Wayland; `impl327/native-languages-x11-02`
and `impl327/native-languages-wayland-01` retain those checkpoint results.
`impl327/message-nesting-x11-01` additionally passes nested message cancellation.
The Windows single-message probe `vm/msgdiagactual327-01` confirms the actual
RTL root style, reversed physical buttons and retained Save focus. Its deliberate
direct-button-ID diagnostic exits 1 because stock TaskDialog buttons are nested
with ID 0. The subsequent complete English native fixture
`vm/messagephysical327-01` passes in 2.093 seconds, including preemption, nested
cancellation, RTL-off layout and retained Save focus. Both runs exited normally.

Final integrated-source affected checks, Windows full native/locale checks,
resizing/screenshots and the additional 96-DPI phase are recorded separately
when completed. These checkpoint receipts do not claim that final matrix passed.
The only changed old expectations are the separately approved exact complete-menu
and IME submenu-position patch, commit `06761b15`; all other existing samples,
assertions, deadlines and concurrency remain unchanged. New registrations are
in appended subdirectories, preserving the original ordered CTest prefix.
