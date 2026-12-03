# Read-only file loading preference

The reference is Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`.
`Settings2 / ReadOnlyMode` is an exact-case boolean key, default false. Its
original parser accepts a leading `0` or `1`; `2`, `-1` and `true` use false.
The setting is loaded once and is preserved in place by settings saves.

The configured default protects each successfully loaded file, including reload
and a file selected through Open. It does not protect New. F10 does not change
the default. File attributes keep their existing title priority and Save policy;
turning the attribute off also releases current editor protection. A later load
can reapply the default. Loading preferences do not change file permissions.

The original separates the persistent AllFile flag from the transient Current
flag. Fileless `/ro` leaves the untitled document writable and protects the next
successful file load. New and unsuccessful loads do not consume that flag.
An explicit same-path load or F5 captures current editor protection before
reading. If the read fails, that transient flag survives even when F10 is
subsequently released, so the next successfully loaded file starts protected.
Incoming instance requests consume the transient flag when their handler ends,
including failed or cancelled loads; the configured default remains intact.

File Open and Open As choose their path after the original captures current
protection. With no configured default or pending transient flag, selecting the
current file through either chooser starts writable. Supplying the current path
explicitly and reloading retain current protection. The port keeps this
read-only distinction without changing its existing view-restoration policy.

Independent original observations and raw failed observer attempts are retained
under `F:/wxnotepad-evidence/edit-load-preferences-361-365-2026-12-02/364/`.
`original-05/observations.json` records the boolean cases, F10, New, same-path
chooser, F5, attribute changes, explicit settings save, fileless `/ro` and a
failed protected reload. Its startup title was sampled before the final title
update in some rows; subsequent synchronous command states retain the complete
title and menu observations. Earlier attempts failed in the observer's chooser
or Save Settings confirmation handling and are retained as harness failures.

The new `original_read_only_default` case checks actual typing, F10, dirty
replacement Cancel, protected Save, the native Save As chooser, Undo/Redo, New
and another file load. Separate fileless, failed-reload, failed incoming-request
and same-path chooser cases check the transient boundaries with native input.
The existing read-only mode/file, feature-session and packaged `/ro` cases keep
their previous fixtures and assertions.

`original_read_only_default_settings` reads each original boolean identity,
checks actual translated menus and input, saves through explicit/exit/disabled
settings paths and launches fresh processes against the saved configuration.
The complete boolean table runs in English; focused Simplified and Traditional
Chinese cases cover native editing and settings saves. Portable mode always
runs. `WXNOTEPAD_INSTALLED_TEST_DIR` additionally checks actual installed-path
discovery: XDG user configuration on Linux, or native LocalAppData on Windows.
The Windows branch requires an isolated profile without a pre-existing user INI.
