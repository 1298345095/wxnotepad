# Original Swift and Zig schemes

Issue [#304](https://github.com/1298345095/wxnotepad/issues/304) adds the
Swift Source and Zig Source schemes from Notepad4
`89b8b36e0ee2c23f73be922315f17261ccfbbe1a`. The source baseline and language
compiler requirements do not change. The shared offline importer generates every
original keyword group, attribute, style, extension and scalar metadata field;
its existing parser already supports both tables. Generated headers retain the
original file hashes and `licenses/Notepad4.txt` provenance.

Original scheme IDs are 75 and 82. They are independent of `SyntaxLanguage`
ordinals. The existing shared chooser, favorites, file filters, style profiles,
settings, comments, indentation and fold commands consume the added catalog
records. Swift uses its original raw-string and generic-type completion masks,
including its `@` attribute and `#` directive groups. Zig uses its original
multiline-string mask and `@` builtin group. Its block-comment command remains
disabled because the original metadata and syntax provide no block comments.

## Independent original observations

`tests/reference_capture/capture_swift_zig.py` runs an owned portable copy of the
untouched original application on a named private Windows desktop. Original
executable SHA-256:
`1425c9a4b5ab2ea1fa3ba088f38dd987b763b7b8feff23dde6243f7855e86a78`.
It reads the original editor's public messages; it does not use the new catalog
or lexer output as an oracle.

The frozen TSV files contain 16 complete/incomplete Swift and Zig document
states (base, deletion, Undo, Redo), with every UTF-8 style byte, fold level and
incremental line state. Swift covers nested comments, interpolation, delimited
and multiline strings, regex, attributes/directives, generics, functions and
types. Zig covers documentation comments, multiline strings, character escapes,
builtins, types, numbers and formatting placeholders. Another 34 observations
record manual/automatic completion, pairing, Enter indentation, line/block
comments, read-only protection and rectangular-selection feedback, including
exact bytes, selection and Undo/Redo states.

The existing native fold-command replay also retains all 78 previous transitions
and adds 56 independent Swift/Zig observations: Default, All, Current Block,
Current Level and numeric levels 1–10, each collapsing and expanding.

Original F12/default/favorite observations confirm the S/T/Z groups and favorite
order Swift, Zig, Java. Independent native Open/Save filter observations retain
that same favorite order, with the established omission of the undelivered
original 2nd Text File. Evidence is under
`F:/wxnotepad-evidence/native-parity-implementation-2026-11-28/batch304/`.

## Red/green seams

The importer CLI first rejected Swift as an unsupported scheme, then reproduced
both complete generated tables after adding the two aliases. An owned packaged
main `0f1c4eaa` baseline opened `.swift` with Plain Text lexer 1 instead of Swift
218. The intervening changes through integration base `8d215259` affect geometry,
observation and test helpers, with delivered syntax sources unchanged.

Native replay uses actual editor frames, menus, F12 and native dialogs. The
packaged process matrix uses English, Simplified Chinese and Traditional Chinese
interfaces, public application commands and independently read disk/config bytes.
It covers custom font/extension/tab settings, edits, save history, restart, unknown
extension fallback and retention of undelivered Fortran configuration/identity.
Existing menu, chooser, favorite filter and native style-import/export regressions
include the added schemes. Source files above 32 MiB retain the selected lexer.

## Build and package measurements

The generated keyword/style/metadata headers add 8,568 source bytes, and the
shared default-profile header adds 3,867 bytes. Pinned lexer sources total
30,194 bytes; Release MSVC object files total 121,384 bytes. The validated native
package's application is 7,005,696 bytes, 18,944 bytes larger than the supplied
main `0f1c4eaa` comparison application. Catalogs add 771 bytes. These observed
cross-revision measurements include the intervening geometry fixes and merged
#300 expression work. The total artifact difference of 277,344 bytes includes a
257,629-byte QuickJS-ng copyright file present in the existing SDK and absent
from the older comparison package. No SDK or dependency version is changed here.
All source icon payloads remain embedded according to the normal binary-size
inventory. Exact reports, source/archive provenance and build logs are retained
with the evidence.

## Local verification

All 18 selected Windows cases have passing final receipts: six Swift/Zig
scheme/renderer/DPI/packaged-process cases, the 134-transition original fold
replay, menu hierarchy, chooser and three localized layouts, favorite file
filters, and five style-customization cases. The merged #300 Web Tools command
required adding its expected entry to the existing exact menu assertion; that
single failed case then passed its focused replay. No previous assertion,
fixture, timeout, concurrency or quality gate was removed or relaxed.

The full Python helper run completed 216 cases with 24 platform skips and one
unchanged timeout-probe cleanup sharing error. Its isolated eight-case replay
passed with one platform skip. The four style-profile and two scheme-helper
cases pass. Full canonical clang-format, Ruff formatting/lint, Python compilation
and the complete Swift/Zig scheme/default/Dark-profile reproducibility CLI pass.
Linux X11/Wayland execution and final full CI are coordinated on the integration
branch; these local Windows receipts do not claim those runs.
