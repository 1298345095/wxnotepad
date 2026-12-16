# Original CSS dialects and SQL

The standalone CSS, SCSS, Less and HSS entries use the pinned original
`LexCSS.cxx`, with `lexer.lang` values 0–3. SQL uses `LexSQL.cxx` with its
original default options: backtick identifiers, number-sign comments and
backslash escapes. Explicitly installing SQL's default is necessary because
the shared scheme installer clears the previous dialect property first.

All four CSS variants share the existing imported CSS keyword/style tables,
original `CSS Style Sheet` configuration section, and independent two-space
tab/indent defaults. SQL imports all six original keyword groups, their flags,
styles, editing metadata, extensions and `SQL Query` settings identity through
`tools/update_schemes.py`. Unknown original attributes fail the shared importer.
The generated headers record Notepad4
`35f165be2a32f5942772b088b9b991f633bfd676`, the original file hashes and
the BSD notice. HTML/XML continue to use `LexHTML.cxx` and
the offset embedded CSS styles, with their existing markup dialect options.
The shared importer also preserves original scheme identities 27 (CSS) and
28 (SQL), independent of host enum ordering, for favorites and scheme choosers.
The catalog also owns Scheme-menu families, membership and ordering. New
records enter the menu through their catalog placement, including the combined
C#, Java and Kotlin entries. The four CSS variants use the original canonical
`CSS Style Sheet` file-dialog filter while preserving an explicitly selected
dialect. The real syntax chooser is exercised for CSS and SQL, including stale
dialect-property cleanup after switching back from SQL.

`tests/reference_capture/capture_css_sql.py` runs an isolated copy of the
pinned original executable on an owned Windows desktop. Its independently
captured byte styles/fold levels and completion results are frozen under
`tests/data/css_sql*_reference.tsv`. The manual and automatic completion
lists were recaptured from an x64 Release build of `35f165be` (executable SHA-256
`28993e705e72ab94ae3e3e581e3b2046213c697df2428a23e0dd4e3ef56ba1af`).
Only the `col` lists changed in the four CSS dialects. The style and fold
data matched the existing `89b8b36` capture byte for byte.

The lexer oracle contains twenty states:
baseline, Delete, Undo and Redo for each of the five entries. Inputs cover CSS
selectors, custom properties, functions, strings/comments; dialect variables,
nesting/interpolation; SQL keyword groups, quoted identifiers, escaped/quoted
strings and incomplete syntax. Expected bytes come from the original process,
not the imported tables or the application's lexer.

`syntax_css_sql` opens actual files, compares all original style/fold bytes,
uses real Scheme/comment/fold/completion menus and native candidate selection,
and verifies naming, BOM/mixed EOL preservation and exact saved disk bytes.
It observes settled native paints before comparing incremental styles on
Wayland. CSS dialect switching and the shared persistent indentation identity
are exercised in the same document. `css_sql_process.py` additionally launches
the shown app in English, Simplified Chinese and Traditional Chinese, edits
through native input, saves, and verifies the same file after process restart.
The existing color CallTip fixture exercises preview pixels, native color
choices and exact Undo/Redo in each delivered scheme, alongside its original
plain-text typing/priority checks.

Fifteen further independent native typing cases cover automatic completion
lists and confirmation, paired parentheses/quotes, SQL character prefixes and
their original Undo/Redo boundaries. The Linux key driver names the apostrophe
keysym explicitly and recognizes its shifted double-quote release, keeping
the same owned-editor input acknowledgement and deadline.
Windows replays complete keydown/character/keyup sequences, following wxMSW's
character-event contract after a handled completion Enter.

External evidence is retained at
`F:/wxnotepad-evidence/original-controls-implementation-2026-11-22/256/`, including
the independent original JSON, importer/native red runs and subsequent native
backend results. The file recognition tracer fails on the unmodified base;
the SQL differential tracer also caught a real missing default-option adaptation.

Final integrated Windows/MSVC and Linux/GCC builds pass. The affected native
batch passes all eleven cases on Windows and X11; Wayland also passes all
eleven with the original eleven private sessions. The full CSS/SQL oracle,
real chooser, canonical file filters, completion and localized app workflows
pass on each backend. A shared markup fixture correction preserves its original
independent oracle host and gives favorite file filters a separate frame;
its original 44 oracle states, assertions, frozen data and deadlines remain unchanged.
Canonical formatting, importer reproducibility, release translations and
targeted native clang-tidy pass. Remaining analyzer diagnostics are in existing
unchanged lines and remain in the evidence; no checks were suppressed.
