# DefaultDirectory and native file choosers

Reference: Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`.
`Notepad4.cpp::LoadFlags` reads `[Settings2] DefaultDirectory` into a
260-WCHAR buffer. `SetupInitialOpenSaveDir` serves both `OpenFileDlg` and
`SaveFileDlg` with this priority:

1. An explicit initial directory supplied by the calling workflow.
2. The current document's parent directory.
3. Nonempty `DefaultDirectory`, after environment expansion and resolution of
   relative paths against the executable directory.
4. The first recent file's parent directory.
5. The caller's working directory captured at launch.

`Helpers.cpp::FileDialog::Show` additionally gives a supplied filename's parent
precedence over the initial directory. This preserves Save Copy's remembered
location and its existing filename construction.

A pinned-original Windows capture independently observed Open, first Save and
Save As with absolute, relative, environment-variable, empty, recent-file and
caller-directory settings, plus a current document. Missing directories,
paths naming a regular file and unresolved environment variables did not fall
through to the recent-file directory. The shell retained its own dialog-history
folder when the requested initial folder could not be set. The implementation
therefore passes unavailable native paths to the chooser instead of inventing
an application fallback. Native fallback may depend on shell/desktop history.
The affected fixture checks that these dialogs remain usable and cancellation
preserves the document; it does not assert a host's incidental history path.

Windows expands `%NAME%` using the original Windows environment API. Linux
reuses the application's native environment/tilde normalization and additionally
expands the imported `%NAME%` form with its own process environment. A Windows
drive, UNC or relative backslash path without a Linux mapping is skipped in favor of the
remaining priorities. It is retained verbatim in the INI. A mounted drive must
be configured with its native Linux path; no drive-to-mount mapping is guessed.
Absolute POSIX directory names retain legal backslash characters.

The setting is load-only. Explicit and exit settings saves preserve the existing
field, including its relative/environment form, and do not create a missing
field. Moving a portable executable therefore changes the base of a relative
DefaultDirectory; selecting a system-user or custom INI does not change that
base to the configuration directory.

Native regression coverage is registered as `original_default_directory`: English
owns the complete priority, missing/file/unresolved-variable and permission-error
matrix. `original_default_directory_2052` and `_1028` exercise concise native Open,
first Save, Save As, Save Copy, cancellation, initial directories and independently
read disk bytes in Simplified and Traditional Chinese. The configuration case
covers quoted relative paths, portable relocation, selected user configuration,
missing-key preservation and Linux installed XDG configuration. This keeps the
complete path/error matrix in one case instead of repeating it per UI language.

For a Linux directory denied by filesystem permissions, GTK displays its native
"Could not read the contents" error with an OK button before completing the
chooser interaction. The fixture records and acknowledges these native errors
using a GLib timer; wx timers do not dispatch inside that native error loop.
The original 90-second case guard remains in force.
