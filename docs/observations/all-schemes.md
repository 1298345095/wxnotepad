# Complete Notepad4 scheme oracle

The reference data covers the 56 previously missing enabled `pLexArray` identities,
plus the Apache Config, Octave, Scilab and VBA / VB 6.0 menu choices. Each of these
60 choices has human-authored complete and incomplete Unicode input, then an edit,
Undo and Redo: 480 exact text/style/fold/line-state observations in total.

The independent source is untouched Notepad4 revision
`89b8b36e0ee2c23f73be922315f17261ccfbbe1a`, executable SHA-256
`c4ae363348fe833b39c9d9b77f1f0b85565f140f7c5e52c51a0b91cf896227d9`.
The executable was recovered from the existing pinned reference at
`F:/wxnotepad-evidence/launch-format-implementation-2026-11-26/280/original-01/original-portable/Notepad4.exe`.
The completed capture, portable executable copy and provenance remain under
`F:/wxnotepad-evidence/all-notepad4-schemes-2026-11-29/original-04/`.
Earlier attempts remain in `original-01` through `original-03`; the fixture
integrity check exposed an invalid ASCII edit position in ANSI Art before the
corrected fourth capture passed.

`tests/reference_capture/capture_all_schemes.py` creates an owned private desktop
and launches the original once per scheme, reusing that editor for its samples
and operations. `/s` selects the exact original base name; the original menu
command selects each additional dialect. Thus ambiguous suffixes do not choose
the reference lexer. The provenance records those selections, original scheme
IDs, observed lexer IDs, script hashes and fixture hashes. Only remote editor
messages and owned native windows are used; the capture never reads or writes
the host clipboard or switches its foreground desktop.

The 644 editing observations retain actual completion candidate order and
confirmation, insertion and newline bytes, line/block comment behavior, selection,
read-only and rectangular-selection state, feedback count, Undo and Redo. They
include original punctuation completion prefixes and the existing Bash/C Shell,
CMake, Lua and SQL indentation branches affected by the expanded shared logic.
Newline-only block comments include a second toggle of the independently captured
first result. LaTeX and Texinfo nest their comment markers on this second toggle;
AutoIt3, Rebol and MATLAB/Octave remove them. The fixtures preserve these observed
differences.

`capture_all_scheme_comments.py` additionally freezes 19 exact LF/CR/CRLF,
partial-line, indented-removal, read-only and Inno/Vim/PHP context cases in
`tests/data/all_scheme_comments_reference.json`. These independently substantiate
the native literal expectations in `all_scheme_comments.cpp`. Their owned
executable and raw capture remain in `original-comments-01/` beside the principal
capture evidence.

`tests/syntax_all_schemes.cpp` replays these observations through the existing
public editor, Scheme commands, native completion and native paint helpers.
Six logical groups share the executable and keep the existing 60-second case
deadline. Each group checks 80 style/fold states and its exact operation count.
`tests/test_all_schemes_reference.py` also checks complete identity/sample/stage
coverage, original byte edits, all style/fold/line-state lengths and fixture hashes.

The all-scheme driver issues the same public `SCI_DELETERANGE` as the capture.
Moving the caret first would add a fold-highlight margin repaint absent from
that capture. Before requesting an observation repaint it acknowledges the
document revision's actual pending native paint. This preserves the original
partial-damage styling boundary. The production host retains requested damage
even when GTK broadens its paint clip, while drawing every native damaged pixel.
Its high-priority core work queue is separate from background styling/wrapping.
Background work uses the original 10-millisecond low-priority timer, so a lexer
that retains an EOF remainder does not spin through immediate idle requests.

CoffeeScript's original lexer leaves `GetEndStyled` one byte before EOF for
these newline-terminated inputs: 51 for a 52-byte complete sample, and 50 after
its one-byte edit. Both natural original paint and `SCI_COLOURISE` retain this
extent, while every captured style byte and fold remains stable. The new driver
therefore acknowledges real paints and compares all bytes/folds/line states;
it does not apply the older shared helper's full-extent assumption. That shared
helper and its existing callers retain their checks.
The new replay also supplies a native command-and-paint callback for scheme
selection, completion, comments, Undo and Redo. Existing language fixtures keep
the same default command callback and its original sequence. This avoids
repeating the older EOF-marker poll inside commands for each new operation.

Recreate the frozen data with the repository's existing local Python environment:

```text
E:/NewNotepad4/wxnotepad/.ci/quality-venv/Scripts/python.exe tests/reference_capture/capture_all_schemes.py --exe F:/wxnotepad-evidence/launch-format-implementation-2026-11-26/280/original-01/original-portable/Notepad4.exe --output F:/wxnotepad-evidence/all-notepad4-schemes-2026-11-29/original-next
```

The output directory must be new. Copy its `all_schemes_*.tsv` and
`all_schemes_provenance.json` into `tests/data/` after capture; expectations are
never generated by production wxnotepad lexers or catalog code.
