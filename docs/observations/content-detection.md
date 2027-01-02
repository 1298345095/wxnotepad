# Original NoAutoDetection syntax preference

Issue #365 follows Notepad4
`89b8b36e0ee2c23f73be922315f17261ccfbbe1a`, specifically
`Notepad4.cpp::LoadFlags`, `Styles.cpp::Style_SetLexerFromFile`,
`Style_GetLexerFromFile`, `Style_MatchLexer`, `Style_AutoDetect`,
`Edit.cpp::EditFileVars::Init`, and `EditEncoding.cpp::Encoding_Init`.
The existing original BSD license remains in `licenses/Notepad4.txt`.

`Settings2/NoAutoDetection` is false by default. A leading `0` or `1`
determines its boolean value; missing, invalid and other numeric prefixes use
the default. It is an original load-only flag. The settings writer leaves its
original text and unrelated fields in place, including through default-file
import, explicit saves, enabled exit saving and Restart.

The preference gates the final 3999-byte content scan. The separate 255-byte
filename/interpreter/markup stages, file-variable mode, DOS-437 ANSI Art
fallback, and configured default retain their original priority. In particular:

- Known extensions and `.m`/`.r` association disambiguation survive the flag.
- HTML/XML and first-line interpreter handling survive it, subject to their
  existing narrower switches.
- Unknown JSON, C++, INI and YAML content falls back to the configured default
  when the final scan is disabled.
- An unmatched dotfile falls back to Config while filename processing is
  enabled. AutoSelect disabled leaves the original dotfile flag unset.
- AutoSelect disabled still permits file mode and the final content scan.
  File mode can select an extension or an original scheme-name prefix before
  content scanning, and remains subject to NoFileVariables.

The independently captured executable SHA-256 is
`c4ae363348fe833b39c9d9b77f1f0b85565f140f7c5e52c51a0b91cf896227d9`.
`tests/reference_capture/capture_content_detection.py` observes an owned original
desktop and records document bytes, history, actual native status, lexer and all
style bytes through public Scintilla messages. The reviewed 32-sample
`tests/data/content_detection_reference.tsv` retains those input/style bytes and the
established port display names. Capture provenance and failed attempts remain
outside the repository under
`F:/wxnotepad-evidence/edit-load-preferences-361-365-2026-12-02/365`.
The initial capture's obsolete style-query ID and outer timeout are explicitly
recorded there; its style arrays are not fixture inputs.

`original_content_detection_native_lifecycle` checks every captured style byte,
selected scheme, clean text/history, manual selection through the real F12
chooser, Automatic/New/Open/Reload, and native current/All Files Save As.
The process cases exercise the same real application with preference
combinations, explicit DOS-437 source decoding, original boolean semantics,
default import, settings save/restart and all three delivered UI languages.
The installed Linux case uses the existing owned `/opt` test prefix and actual
XDG configuration discovery, preserving its adjacent portable decoy.

Windows automatic installed-mode configuration retains the existing
LocalAppData behavior and isolated-user/VM validation policy. The process
fixture's `--scenario installed --windows-installed --prebuilt-package` route
consumes a frozen artifact in that disposable Windows user, verifies its
initially absent user INI, and launches an owned WinGet path to exercise actual
installed discovery. It checks the real Open wxnotepad.ini menu path, import,
save/relaunch and the adjacent decoy, retains a copy of its created INI as
evidence, then removes that owned INI. A prebuilt package needs Python 3.14,
the repository's tests/tools Python modules and the artifact's ordinary native
runtime dependencies; no deps or synthetic CMake cache is used.
This ticket adds no host account override or platform exception. Private X11 and Wayland use the
existing CI session entry points; no test assertions, deadlines, concurrency
settings or quality gates are relaxed.
