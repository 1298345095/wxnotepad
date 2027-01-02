# Original settings lifecycle

## Contents

- [Store lifecycle and paths](#store-lifecycle-and-paths)
- [Appearance, window, and UI language](#appearance-window-and-ui-language)
- [Date, time, and timestamp templates](#date-time-and-timestamp-templates)
- [View, read-only, and language-detection flags](#view-read-only-and-language-detection-flags)
- [Save cleanup, zoom, and visual markers](#save-cleanup-zoom-and-visual-markers)
- [Find, Replace, and occurrence marking](#find-replace-and-occurrence-marking)
- [Selection options and INI persistence](#selection-options-and-ini-persistence)
- [Rendering technology and bidirectional layout](#rendering-technology-and-bidirectional-layout)
- [Auto-insertion, tag closure, and tab defaults](#auto-insertion-tag-closure-and-tab-defaults)
- [Syntax schemes, favorites, and per-scheme indentation](#syntax-schemes-favorites-and-per-scheme-indentation)
- [Configuration file discovery and provenance](#configuration-file-discovery-and-provenance)
- [Suppressed messages, line endings, and encoding defaults](#suppressed-messages-line-endings-and-encoding-defaults)
- [Manual word completion](#manual-word-completion)

## Store lifecycle and paths

The application owns one `SettingsStore` for its lifetime. It loads once before
creating the frame and applies the stored values to the existing editor. Feature
modules do not read configuration files. Later settings work adds original fields
to this same store and applies them through the responsible feature module.

The wxnotepad `--config <path>` option selects a configuration before settings
are loaded. Relative paths resolve from the caller's working directory. The
instance uses that same resolved path for settings writes and passes it to
New Window, Open in New Window and Restart. A missing selected file uses
built-in defaults without creating a file during configuration selection.

`[Settings2] DefaultDirectory` supplies the original load-only default for Open,
first Save and Save As. An explicit workflow location and the current file's
parent take precedence; an empty default uses the first recent file's parent,
then the launch working directory. Environment variables expand when a chooser
opens, and relative paths resolve from the executable directory in portable,
system-user and custom configuration modes. Settings saves retain the original
field without rewriting it. Native unavailable-path fallback and Linux handling
of imported Windows paths are documented in
[DefaultDirectory observations](observations/default-directory.md).

On Linux, a recent file name containing a line break is stored as an absolute
local file URL so it occupies one INI line. The Open With and Favorites
directories use the same format for line breaks, quotes, trailing whitespace
and literal `$` or `%` characters. These URLs bypass environment expansion.
Other paths retain their normal portable or absolute spelling.

## Appearance, window, and UI language

`[Settings2] ToolbarImage` is the original load-only external toolbar BMP path.
Environment variables use `%NAME%`; relative paths resolve beside the active INI,
including a custom `--config` file. Imported backslashes are adapted on Linux.
A horizontal strip supplies square cells whose side is the bitmap height; cell
zero is original button identity 1, regardless of custom order, repeats or
separators. Palette and RGB BMPs use their upper-left colour as a transparent
mask. A nonzero 32-bit alpha channel takes precedence; all-zero alpha uses the
RGB mask. Auto Scale off keeps the source cell size; Auto Scale and Use Large
Toolbar otherwise retain the original DPI size cycle. Disabled and selected
rendering comes from the platform's native toolbar, as for original external art.
Missing, corrupt or unusable artwork falls back to built-in images. In the
approved compatibility adjustment, a strip is unusable when it lacks a cell
required by the current layout; shorter sufficient custom strips and harmless
trailing pixels remain accepted. The original could leave these missing cells
blank. Settings saves retain the original field and unrelated preferences.

`[Settings] AlwaysOnTop` defaults to `0`. Settings > Window Options > Always On
Top, Alt+Shift+T and optional toolbar identity 26 toggle the same native frame.
The preference follows Save Settings Now and Save Settings On Exit; default `0`
is omitted on save. Original `o`/`o0`/`o-`/`oo` startup switches temporarily force
the new window on/off without changing this preference. A manual toggle clears
the override and changes the preference. New Window and Restart load the saved
preference independently. Unsupported GTK backends retain it on disk while the
localized menu/button remain disabled and unchecked. See
[native stacking evidence](observations/always-on-top.md).

`[Settings2] UILanguage` retains the original LANGID integer, default `1024`
(System Language). Explicit UI-language changes save this field independently
of Save Settings On Exit; ordinary saves preserve the latest value on disk.
The accepted original numeric identities remain configured even when their
catalog is unavailable. `[Settings] SaveBeforeRunningTools` defaults to `0`
and controls the original Restart save policy. See [UI localization](localization.md)
for the language-change outcomes, fallback and restart behavior.

`[Settings] FullScreenMode` retains On Startup (`1`) and Hide Title (`2`). The
default is `2`, so a missing setting opens a normal window and hides the title
when entering full screen. Settings > Appearance > Full Screen Mode changes
these options; Save Settings Now and enabled exit saving write the preference
and omit the default. F11 and Esc change the current window without setting On
Startup. Hide Title applies immediately on Windows. Linux window managers and
compositors choose the decorations of a native fullscreen window. `ShowMenu`
and `ShowStatusbar` retain their own values in either mode.

## Date, time, and timestamp templates

`[Settings2] DateTimeShort` and `DateTimeLong` are original load-only `wcsftime`
templates for Time/Date (Short Form) and Time/Date (Long Form). Missing or empty
values use the host-local time without seconds, one space, and the host short or
long date. Quoted values retain their contents. The original 256-WCHAR input
buffer admits at most 255 UTF-16 code units, including on Linux; explicit and
exit saves preserve the original fields in place. They do not create missing
template keys. See [date/time insertion](observations/original-date-time.md) for
the platform locale contract and verification.

`[Settings2] TimeStamp` is the original load-only template for Edit > Special >
Update Timestamps (Shift+F5). It is read at invocation, limited to 255 UTF-16
units and split at its first `|` into a legacy regular expression and local-time
format. ASCII spaces are trimmed from each part. A missing key uses
`\$Date:[^\$]+\$ | $Date: %Y/%m/%d %H:%M:%S $`; an empty key, absent separator
or empty part does nothing. Explicit and exit settings saves preserve the raw
key without creating a missing one. See [date/time behavior](observations/original-date-time.md)
for native-format differences and the approved no-op/history rules.

## View, read-only, and language-detection flags

The first slice restores `[Settings]` fields `ShowLineNumbers` (default `1`),
`WordWrap` (default `1`), `ViewWhiteSpace` (default `0`) and `SaveSettings`
(default `1`). Missing or invalid boolean values use the built-in default;
Notepad4's boolean parser accepts a leading `0` or `1`. There is no second
configuration overlay. An existing INI takes precedence over a distribution's
`wxnotepad.ini-default`, which seeds a missing INI; built-in defaults fill missing
fields. This is a partial original-settings implementation, not complete settings
or appearance import.

`[Settings2] ReadOnlyMode` defaults to `0` and uses the original boolean parser.
When enabled, each successful file load starts in Read Only Mode; New remains
writable. F10 changes only the current document. Reload or another file load
reapplies the configured default. The original `/ro` switch instead protects one
successful file load; without a startup file it waits for the first file, leaving
the untitled document writable. Failed or cancelled loads retain the document's
text, format, history and live protection. This preference is load-only: explicit
and exit saves preserve its original field and never create a missing key.
See [read-only load observations](observations/read-only-default.md).

View → Show CallTip uses `[Settings] ShowCallTip`: `0` or absent is Off,
`1` is RGBA, `2` is ARGB, `3` is BGRA, and `4` is ABGR. The mode changes the
editor's dwell setting immediately and is written by Save Settings Now or
by Save Settings On Exit when enabled. Off removes the default-valued entry.

Automatic language selection also loads `[Styles] AutoSelect` (default `1`) and
`[Settings2] NoCGIGuess` (default `0`). AutoSelect controls filename selection and
first-line interpreter guessing; NoCGIGuess disables the interpreter guess while
retaining known extension selection. They use the same original boolean parser
and store lifecycle. Save Settings Now and enabled exit saving persist AutoSelect
in `[Styles]`; NoCGIGuess remains an original load-only flag, preserved in place.
`[Settings2] NoAutoDetection` defaults to `0` and uses the same leading-`0`/`1`
boolean semantics. It is load-only: saving settings preserves its existing
spelling/value and unrelated INI content, and does not create an absent key.
Portable/default-file import and installed user configuration use the same
loader. The preference takes effect when selecting syntax, without changing
source decoding, the current encoding, BOM, document text or disk bytes.

With AutoSelect enabled, filename associations, ambiguous suffixes, CGI
interpreter handling, and the early HTML/XML/shebang stage run first. An
unselected scheme can then use a `mode:` file variable, followed by the
original DOS-437 ANSI Art fallback. NoAutoDetection controls only the final
bounded C++/Config/Shell/JSON/INI/YAML content scan. With that scan disabled,
an unmatched dotfile still selects Config when filename selection identified
it as a dotfile. Other unmatched files use DefaultScheme. AutoSelect disabled
skips filename and early prefix selection; file mode, DOS-437 fallback and the
independently enabled final scan still run. NoHTMLGuess and NoCGIGuess retain
their narrower meanings. NoFileVariables gates file mode independently of
encoding-tag detection.

Manual and startup explicit schemes retain precedence. Same-path reload keeps
the current scheme; choosing Automatic rechecks current text and loaded file
variables. New clears document overrides. Save As with the current/specific
scheme retains that choice; All Files applies these automatic stages to the new
path. See [content detection observations](observations/content-detection.md).

## Save cleanup, zoom, and visual markers

`FixLineEndings` and `FixTrailingBlanks` both default to `0`. Their original
options are in File → Line Endings → Default: Ensure consistent line endings when saving,
then Strip trailing blanks when saving. A normal writable Save/Save As first
normalizes to the current EOL mode, then removes only trailing spaces and tabs
throughout the document, ignoring the selection. The operations retain the EOL
mode, do not append a final newline and remain separate undo actions. Read-only
documents bypass cleanup. A cancelled filename dialog or failed destination
preparation does not edit text; cancellation at the encoding warning or a later
write failure retains the cleanup edits and undo history. Safe replacement still
protects existing destination bytes. The same settings lifecycle loads and saves
both fields and omits their default values.

`ZoomLevel` uses the original percentage default of `100`, clamped to `10` through
`500` when loaded. Decimal prefixes (for example `175%`) follow the original
integer parser. Zoom extends this same settings lifecycle: disabled exit saving
retains the stored value, Save Settings Now writes the current value, and the
default `100` is omitted. It scales the existing native point-size font through
the original core and does not replace the base font size or DPI handling.

`HighlightCurrentLine` defaults to `12`: Outline Frame with Highlight Subline.
The original integer-prefix parser takes `value % 10`, clamped to 0–2,
for No Highlight, Background Color and Outline Frame; values at least 10 enable
the independent subline option. Save packs mode + 10 * subline and omits 12.
The View submenu and Ctrl+Shift+I/F select background/frame without changing
the subline choice. Current-line styling uses the original default colors and
alpha under the text, with frame width scaled by window DPI and zoom. It follows
the existing explicit/exit-save lifecycle and survives document/language changes.

`[Settings] ShowBookmarkMargin` defaults to `0`; View > Bookmark Margin and
Ctrl+Shift+M switch shared manual/Find All bookmarks between the original vertical
green symbol and alpha-40 green line background. `ChangeHistoryMarker` defaults
to `0` and retains the original integer-prefix value on import and save. The
native toggle selects `3` (enabled plus margin markers) or `0`. Enabling from
disabled requires the original `CanUndo == false` gate and preserves pending
Undo/Redo actions. Both preferences use the existing explicit/exit-save lifecycle
and omit defaults. See [bookmark and change-history evidence](observations/bookmark-history.md).

`[Settings] ShowIndentGuides` and `MarkLongLines` default to `0`. View exposes
Indentation Guides (Ctrl+Shift+G), Long Line Marker (Ctrl+Shift+L), and Long Line
Settings. Guides follow the original language metadata: Plain Text and Python
use look-forward guides; C/C++ and JSON use look-both. The advanced load-only
`[Settings2] SimpleIndentGuides` flag defaults to `0`; enabling it selects real
indentation guides for every language. Saves preserve that flag in place.

`[Settings] LongLinesLimit` defaults to `80`, bounded to `0..4096` on load.
`LongLineMode` defaults to `1` (edge line), bounded to `1..2` (background).
The original guide foreground is orange; the edge-line foreground is yellow.
Background mode uses the native system 3D-light color. The existing native font,
zoom and DPI behavior remain in use.

New initializes the live boundary from the global limit. Open applies the
original `fill-column` file-variable override. Accepting Long Line Settings
updates both the live and global limit, remembers the mode, and enables the
marker. Cancel retains the previous state. Language changes retain the live
boundary; reopening reparses the file variables. Saving persists the global
limit through the existing explicit/exit lifecycle, omitting default values.

Column Wrap uses this live boundary for its initial Boundary. Its accepted value
is separately bounded to `1..512` and recalled until New or a successful Open
replaces the document. This session recall does not change the marker limit.

## Find, Replace, and occurrence marking

Find/Replace extends this store with the original `[Settings]` fields:

| Field | Built-in default | Behavior |
| --- | --- | --- |
| `SelectOption` | `15` | Bit `1` enables multiple selection; bit `2` enables selection seeding; bit `4` enables clipboard fallback; bit `8` enables selection and viewport restoration on Undo/Redo. Raw bits are retained. |
| `SaveFindReplace` | `0` | Loads/saves submitted query and replacement histories and packed search flags. |
| `FindReplaceOption` | `3` | Original option identities; this port defaults to Boost plus transparent-on-blur. Explicit imported choices retain their engine identity. |
| `FindReplaceFlag` | `0` | Original search flags and search-option bits; used only with SaveFindReplace enabled. |
| `MarkOccurrences` | `1` | Bit `1` enables automatic occurrence marking, `2` matches case, `4` requires a whole-word selection and `8` bookmarks matched lines. Raw integer bits are retained. |

The View menu exposes Mark Occurrences with Off, Match Case, Match Whole Word Only
and Bookmark Matched Line. Off toggles the enable bit and retains the other options.
Automatic occurrences and Find All share indicator 8 and bookmark marker 0, including
the original clearing and ownership transitions. Single-line nonempty selections
seed automatic marking without changing the Find/Replace query or history. Work
continues in the original measured 1 MiB chunks with a 100 ms time slot.

Settings → Other Settings exposes Remember Search Options. Settings → Select and
Edit Options exposes Copy Selection As Find Text and Copy Paste Buffer As Find
Text. Submitted searches retain their query/options through
New and Open. Closing the dialog discards unsubmitted edits; Ctrl+F/Ctrl+H switches
retain edited text, restore submitted options, and apply original seeding again.
Repeating the command for an already-open dialog retains its query control.
The explicit Switch to Find/Replace link retains edited text without selection
or clipboard seeding and focuses the query, including when switching to Replace.

Selection seeding accepts at most 1 MiB of selected document bytes and preserves
regex punctuation. Original `AddBackslashW` control escaping enables Transform
Backslashes for a non-regex query; a plain backslash stays unchanged when no
control character is present. A new dialog or Ctrl+F/Ctrl+H switch may use the
clipboard only when no usable selected text was imported and its option is on.
Clipboard line endings first follow the document's insertion EOL mode. Replace
focuses the replacement field when selected text was imported; clipboard and
stored-query fallback focus the query.

`[Recent Find]` and `[Recent Replace]` retain original quoted, numbered entries,
with exact comparison and at most 32 entries. A submitted nonempty value enters
history only below 2048 UTF-16 code units. Empty replacement retains the original
Last Replace Empty flag and suppresses replacement-history fallback. MRUs merge
on application exit when SaveFindReplace is enabled, independently of SaveSettings;
Save Settings Now writes flags/options but leaves MRU saving to that exit path.

Literal multiline entries use a wxnotepad extension to the numbered key, for
example `01.multiline="a\nb"`. Only these keys decode `\r`, `\n` and `\\` on
load. Ordinary numbered entries keep literal backslashes, so an existing
single-line query can coexist with a query containing an actual line break.

The dialog's native history selectors use those same lists. Clear History affects
only the chosen list and keeps the current query/replacement text. With
SaveFindReplace enabled it also immediately clears that stored history section;
with the preference disabled it leaves the stored section intact.

`FindReplaceOption` bits `16` and `32` retain the independent Close after find and
Close after replace preferences. The visible checkbox follows the current dialog
mode and is committed when an operation is submitted. Closing happens before the
operation's feedback. In Replace mode, forward Find Next retains the dialog even
when Close after replace is selected; other applicable actions use that preference.
The original mode-switch handling of committed versus edited checkbox state is
retained.

The engine checkbox preference is `FindReplaceOption` bit `1` and changes
immediately. Submitted matching flags remain separate in `FindReplaceFlag`:
word-start is `0x10`, DotAll is `0x100`, and regular expressions use `0x60`
(REGEXP plus POSIX) or `0xA0` (REGEXP plus the original Boost route). Toggling
the engine and closing without another search can therefore retain a different
submitted engine. Saving preserves unrelated bits. The built-in default `3`
keeps the port's existing Boost behavior; an imported explicit low-bit-off value
selects POSIX. Save Find Text clears the active regex flags, including DotAll,
and keeps the separate engine preference.

**Upgrading older wxnotepad search settings.** Older versions always ran regex
searches with Boost, but did not consistently encode that engine in the original
INI fields. An ordinary default save omitted `FindReplaceOption`, so a default
configuration with no saved POSIX search flags continues to use Boost. Other
supported old configurations can change behavior:

| Old wxnotepad choice, with actual Boost matching | Saved field | Interpretation after upgrading |
| --- | --- | --- |
| Bookmark matched line enabled | `FindReplaceOption=10` | POSIX preference |
| Wrap around disabled | `FindReplaceOption=66` | POSIX preference |
| Both options changed | `FindReplaceOption=74` | POSIX preference |
| Remembered submitted regex with the engine bit off | Regex bits `0x60` in `FindReplaceFlag` | POSIX submitted matcher |

The same fields can represent an intentional POSIX choice from Notepad4. There
is no reliable engine-origin/version marker in these older files. The upgraded
reader therefore follows the original field meanings for both imported and
existing configurations. This explicitly accepted legacy difference can change
regex matches or replacement results; it does not change the new-configuration
Boost default. For example, the Boost query `(a|b)` matches `b`, while the original
POSIX path does not.

To keep the old wxnotepad Boost behavior, open Find, enable Regular expression
and Use Boost Regex, submit a search once, then use Save Settings Now (F7).
Submitting updates the active matcher as well as the separate engine preference;
merely toggling the engine and closing can leave old submitted flags in place.
Keep Remember Search Options enabled if submitted query/flags should survive
restart. Existing bookmark, wrap and unrelated preferences are retained. No
automatic origin guess or one-time migration prompt is applied.

Dialog appearance uses `FindReplaceOption` bits `2` (transparent when inactive)
and `4` (monospaced input and history controls). `[Settings2] FindReplaceOpacityLevel`
is load-only: `0..100`, default/fallback `75`; a settings save retains the original
raw key, including an invalid value. Main-window opacity settings are independent.
The monospaced font uses the global code face and the active global Code/Text base
size, with normal weight/slant and no editor zoom.

The selected `Window Position WIDTHxHEIGHT` record can also contain
`FindReplaceDlgPosX`, `FindReplaceDlgPosY` and `FindReplaceDlgSizeX`. Explicit Save
Position captures parent-relative offsets in native screen units (Windows device
pixels; X11 GDK logical units). Width uses native dialog units and is captured on
dialog close, close-after-action or application exit. Reset Position clears the
offsets and retains width. Clear Position History clears these shared records and
pending dialog records; Sticky Window Position freezes persistence of the shared
record. Wayland retains imported offsets while exposing only supported width
behavior and identifying desktop-managed positioning.

## Selection options and INI persistence

`LineSelection` restores the original four modes: `0` None, `1` Visual Studio
(the built-in default), `2` Normal and `3` Old Visual Studio. It uses the original
integer-prefix parser without an added range clamp. Settings → Select and Edit
Options → Line Selection Mode changes the
same value, and Save Settings Now/enabled exit saving persist it while omitting
the default. None keeps empty-selection Copy/Cut as no-ops. The enabled modes
copy or cut the current line; Visual Studio modes tag it for insertion at the
destination line start, while Normal publishes stream text. Cut keeps the
expanded caret column on the next line, or the previous line in Old Visual
Studio mode. Explicit Ctrl+Shift+C/X line commands use the same tag option.

Settings → Select and Edit Options → Enable Multiple Selection and Undo Redo
Remember Selection update `SelectOption` bits `1` and `8` immediately. Both
default to enabled. Other bits survive toggling and the existing explicit/exit
save lifecycle. Disabling multiple selection retains any active additional
ranges until the next operation applies the original core's selection rules.
Disabling selection memory drops stored selection snapshots, while preserving
the text undo stack and save point; enabling it again does not recover the old
snapshots. Frames without a settings store keep both preferences in memory.

Save Settings On Exit is enabled by default. A disabled exit save writes only
`SaveSettings=0`, retaining the previously stored view choices. Save Settings Now (F7)
writes current choices even while exit saving is disabled. Default-valued fields
are omitted, as in the original. Other keys, sections and comments survive. Writes
use the original Unicode INI format (UTF-16LE with BOM); the reader also accepts
existing text INI files through the platform text converter.
If an existing INI cannot be read completely, settings writes fail without replacing it.

Settings > Advanced Settings > Open wxnotepad.ini (Ctrl+F7) opens the current
instance's resolved configuration through the ordinary document-opening flow.
It asks about unsaved document changes, preserves the current document on
Cancel or read failure, and reports a missing configuration as an ordinary
open error. Opening never saves settings first; F7 explicitly creates or saves
the configuration. This is the approved adjustment to the pinned Notepad4
behavior, which saves settings before asking about the current document.
Configuration editing retains normal encoding, read-only, save and history behavior.

## Rendering technology and bidirectional layout

Windows restores `[Settings] RenderingTechnology`, defaulting to `1` (DirectWrite).
Settings > Advanced Settings > Rendering Technology retains the original labels
Legacy GDI (`0`) and Direct2D (`1`). The radio state reports the actual renderer.
Import retains the original integer-prefix parsing and `0..4` clamp. Only `0`
and `1` are supported: unavailable or unsupported requests leave the usable
renderer unchanged. Startup constructs GDI before applying the imported request.
Explicit/enabled exit saves persist the actual renderer, omitting default `1`;
disabled exit saving retains the stored choice. Switching does not choose a
renderer based on the file or change document contents or history.

Linux retains native Pango/Cairo rendering and exposes no Windows rendering
choices. Its normal settings saves preserve the Windows `RenderingTechnology`
entry, allowing portable configuration to retain that preference. For Windows
`FontQuality` mappings and lifecycle, see [Windows font quality](windows-font-quality.md).

**Editor direction and older INI files.** Settings > Advanced Settings >
Bidirectional offers None (`Bidirectional=0`), Left to Right (`1`) and Right to
Left (`2`). None keeps the legacy editor geometry; the other choices force the
paragraph's base direction on Windows Direct2D and Linux Pango. Right to Left
uses a true RTL base direction, including when importing an existing value `2`.
Direction changes retain logical text order, the current encoding, saved file
bytes and edit history. Copy continues to use logical selection order.

Windows keeps two independent preferences:

| Renderer | Active editor direction preference | Retained inactive preference |
| --- | --- | --- |
| Legacy GDI | RTL Layout (GDI) > Edit Window (`EditLayoutRTL=0/1`) mirrors the editor viewport | `Bidirectional`; actual core bidi is None |
| Direct2D | `Bidirectional=0/1/2` | `EditLayoutRTL`; the viewport mirror is inactive |

Switching back to a renderer restores its preference. A disabled direction item
shows the retained preference for its renderer; the Rendering Technology radio
shows the actual renderer. The selected renderer and both preferences follow the
normal Save Settings Now / Save Settings On Exit policy above. With exit saving
disabled, Restart reads the stored choices unless they were explicitly saved.
Other Window (`WindowLayoutRTL`) remains independent of editor direction.

This also changes how an older INI is interpreted. With Direct2D available,
`EditLayoutRTL=1`, `RenderingTechnology=1`, `Bidirectional=2` now starts Direct2D
with true RTL paragraphs and keeps the GDI mirror preference inactive. The pinned
original Notepad4 instead forced GDI for that combination. To keep that INI's GDI
viewport behavior, select Legacy GDI and save settings. An unavailable renderer
continues to use the existing capability fallback; a retained mirror preference
does not force an available Direct2D renderer back to GDI. The same rule applies
to old and newly written INI files without guessing which application wrote them.

On Linux, Pango uses `Bidirectional`; imported `EditLayoutRTL` is inactive.
Saving Linux preferences preserves an existing Windows `EditLayoutRTL` row and
value without applying an editor viewport mirror. The normal save lifecycle can
still rewrite other settings and the INI encoding.

## Auto-insertion, tag closure, and tab defaults

`[Settings] AutoInsertMask` defaults to `511` and uses the original integer-prefix
parser. Settings > Auto Completion Settings edits the original independent bits:
parentheses `1`, braces `2`, square brackets `4`, angle brackets `8`, double quotes
`16`, single quotes `32`, backticks `64`, space after comma `128`, and space after
comment `256`. Typed insertion uses the pinned language/style, escape, character
literal, generic-type and matching-delimiter rules. Tentative IME input and
multiple-selection notifications retain the original suppression. The maintained
core handles selection enclosure and overwrite typing. Toggle Line Comment reads
the same bit `256`. OK commits these controls and Auto Indent; Cancel commits
nothing. Other option bits remain intact. The complete mask is retained through reloads,
Save Settings Now and enabled exit saving; the default `511` is omitted on Save.

`[Settings] AutoCompleteOption` defaults to `7`. Its original bit `1` controls
**Auto close HTML and XML tags** in the same dialog. OK applies the change to live
typing and the shared completion settings; Cancel preserves it. Other completion
bits and automatic-insertion choices survive. Typing `>` uses the original
511-byte tag scan, HTML void-element exceptions (with `<p>` still closed), XML
family differences, and language/style exclusions. See the
[tag closure observations](observations/auto-close-tags.md) for frozen malformed
markup, JSX/TSX, selection/history and encoded-file results.

Tab settings use this same store. `[Settings]` defaults are `TabWidth=4`,
`IndentWidth=4`, `TabsAsSpaces=0`, `TabIndents=1`, `BackspaceUnindents=2`, and
`DetectIndentation=1`.
Tab widths range from 1 to 256; indentation widths range from 0 to 256, with 0
using the tab width. Backspace's original bit 1 unindents the line; bit 2 deletes
spaces to the previous indentation stop. Both choices are exposed in Tab Settings.

## Syntax schemes, favorites, and per-scheme indentation

Scheme → Syntax Scheme (F12) selects a delivered base scheme; the existing family
menus retain dialect choices. The native tree shows Text File, ordered Favorite
Schemes, then case-insensitive alphabetic groups. Selecting a group does not
change the document language. Cancel preserves the current scheme and temporary
default/automatic-selection preferences.

`[Styles] DefaultScheme` uses the original resource identity relative to
`NP2LEX_TEXTFILE`: for example Text File `0`, C/C++ `1`, Python `32`, and Rust `67`.
It governs new documents and files without a detected scheme. `AutoSelect=1`
enables filename/content recognition; `0` uses the default for future opens.
Explicit choices apply to the current document and remain distinct from those
preferences. An unavailable default falls back to Text File at runtime while its
stored identity remains intact. Scheme identity metadata is imported with the
original scheme data, independently of internal enum order and dialect identity.

Favorite Schemes uses the same native chooser in management mode. OK commits its
temporary default and automatic-selection preferences without changing the current
document language. `[Styles] FavoriteSchemes` stores original scheme identities in
order. Text File remains fixed; unavailable entries do not become another language
because of an internal enum position. These fields follow Save Settings On Exit
and Save Settings Now, retaining unrelated INI fields.
Checking appends a scheme; unchecking removes it. Drag a scheme onto an expanded
Favorite Schemes group to place it first, or onto a favorite to place it after
that entry. The original limits are 31 stored identities and 127 configuration
characters, including retained unavailable entries. An edit that exceeds either
limit remains unchecked rather than disappearing after reopening.

Native Open filters list All Files first, then the current base scheme, Text File,
and ordered favorites. Save lists those schemes first and All Files last, omitting
duplicate current schemes. A shared base filter retains the current dialect when
accepted. The fixed Scheme menu retains its family/dialect groups and order;
favorites govern the chooser and file filters. All delivered bases remain
selectable through F12 and can be added to favorites.

The original scheme sections are `[Text File]`, `[C/C++ Source]`,
`[Python Script]`, `[JSON Document]`, `[Shell Script]`, `[JavaScript]` and `[TypeScript]`. Bash, C Shell and m4
share the Shell Script section. All support `TabWidth`, `IndentWidth`,
`TabsAsSpaces`, and `UseGlobalTabSettings`. The first three default to 4/4, tabs,
and global inheritance, as does Shell Script. JSON, JavaScript and TypeScript default to 2/2, spaces,
and independent settings. JSX uses `[JavaScript]`; TSX uses `[TypeScript]`.
Tab Settings edits global, current scheme and current file settings. Scheme
inheritance takes precedence over stored scheme widths; current file overrides
take precedence over the effective scheme. The Tabs as Spaces command overrides
only that file option, so later language changes still apply scheme widths.
New resets file overrides. Successful Open initializes them from original file
variables and indentation detection. Language changes, first Save and
Save As apply the effective scheme while retaining file overrides. Preferences
do not rewrite whitespace or change selection, modification state or Undo/Redo.
Accepting Tab Settings immediately saves the current scheme section, as the
original dialog does, including when Save Settings On Exit is disabled. Global
preferences still follow the normal explicit/exit save rule. Cancelling the
dialog retains all prior values. Disabling inheritance restores the values from
before the dialog opened. Editing a parent group keeps independent edits in
the other groups. Accepting global inheritance preserves the stored scheme
values for later use.
Detect Indentation is exposed in Tab Settings and follows the same global
explicit/exit-save lifecycle. It applies on the next Open. The original first/last
512-byte file-variable windows, case-sensitive names, Emacs boolean/numeric
grammar, `enable-local-variables`, `NoFileVariables` and `NoEncodingTags` gates
are shared with encoding detection. Supported tab variables are `tab-width`,
`*basic-indent`/`*basic-offset`, `indent-tabs-mode` and `*tab-always-indent`.
One width supplies the other. Any recognized beginning variable prevents tail
fallback, including original non-tab variables and enabled encoding tags.

A complete tab/indent width and tabs/spaces set bypasses detection. Otherwise
the original detector samples up to 1 MiB, counts indentation deltas of 1–8 spaces
and leading tabs, and corrects the alignment space before Javadoc stars. The
lowest category wins ties; an ambiguous winner retains the original fallback.
A space winner overrides both widths and tab choice, including partial variables;
a tab winner overrides only the choice. Unset fields fall back to the effective
global/scheme settings. Language switches preserve file overrides; unrelated
Open and New do not inherit them. Detection changes neither text nor history.

`[Settings] AutoIndent` defaults to `1` and follows the same explicit/exit save
rules. Settings > Auto Indent and Auto Completion Settings share the option. Enter preserves the original
leading whitespace and applies the pinned delimiter, colon and block-comment
opener rules using the active file tab settings. These rules are shared by the
delivered schemes; they do not add Python keyword completion or comment-prefix
continuation. The port adapts `EditAutoC.cpp::EditAutoIndent` and the
`Notepad4.cpp::SCN_CHARADDED` gate from the pinned original revision.

## Configuration file discovery and provenance

Windows keeps the pinned original discovery rule: a resolved executable path beginning
with `C:\Program Files`, or containing `WinGet` or `hocolatey`, uses
`FOLDERID_LocalAppData/wxnotepad/wxnotepad.ini`. Other locations use
`wxnotepad.ini` next to the executable. If the known-folder lookup fails, it falls
back to the executable directory.

Linux maps native installation prefixes `/usr/`, `/bin/`, `/opt/`, `/app/` and
`/snap/` to `$XDG_CONFIG_HOME/wxnotepad/wxnotepad.ini`, falling back to
`$HOME/.config/wxnotepad/wxnotepad.ini` when XDG_CONFIG_HOME is unset or relative.
Other executable locations retain the portable directory rule. Paths use Linux
separators; original section and setting names stay unchanged. No mode switch or
additional configuration format is introduced.

The pinned `FindIniFile` has no INI redirection or configuration-file command-line
override. Its `/f` positioning option means full area, not configuration selection.
This slice adds no settings command-line switch.

The behavior and field names come from pinned Notepad4 revision
`89b8b36e0ee2c23f73be922315f17261ccfbbe1a`, `src/Notepad4.cpp`:
`FindIniFile`, `LoadSettings`, `SaveSettings`, and `SaveSettingsNow`, together with
`IniSectionParser::GetBoolImpl` in `src/Helpers.cpp`. The portable parser adapts
those rules without pulling Windows profile APIs into the editor runtime. The
upstream license remains in `licenses/Notepad4.txt`.

## Suppressed messages, line endings, and encoding defaults

Search feedback reads the original `[Suppressed Messages]` keys `MsgFindWrap1`,
`MsgFindWrap2` and `MsgNotFound` when presenting a message. Their default is `0`:
show the message with its suppression checkbox enabled. Value `1` returns OK
without showing it; `2` shows it with the checkbox disabled. Choosing suppression
writes `1` immediately, including when Cancel is selected or exit saving is
disabled. These writes preserve the other settings and sections.

`DefaultEOLMode` defaults to `0` (CRLF); `1` selects LF and `2` selects CR.
Values are clamped to that range, matching the original settings order, which
differs from Scintilla's numeric EOL order. Open counts CRLF pairs separately
from standalone CR and LF. It retains the configured default when that mode
ties for the largest count, including files with no line endings. Otherwise it
chooses the largest count, preferring CRLF and then LF on a tie.

`WarnLineEndings` defaults to `1`. Mixed endings show the original counts,
CRLF/LF/CR selector, Yes/No choices and Always Show preference after the file has
opened. No retains the mixed bytes and loaded save point. Yes converts through
the original core, retaining the selected insertion mode while making one
undoable edit. Save writes the current bytes; it does not normalize them again.
These fields use the same settings load/save lifecycle described above.

The warning defaults to No for a newly loaded unknown language when the encoding
detector classified the file as native ANSI. Recognized Plain Text and same-path
reopens retain the original Yes default. The original actual-Diff-lexer branch
remains outside the delivered language catalog.

Encoding selection adds the original `[Settings]` fields `DefaultEncoding`
(built-in UTF-8, omitted on Save), `SkipUnicodeDetection=1`, `LoadANSIasUTF8=1`,
`LoadASCIIasUTF8=1`, `LoadNFOasOEM=1` and `NoEncodingTags=0`. The original INI
encoding-number mapping is retained, including `936` for CP936 and the special
0–8 values; an explicit UTF-8 default is normalized to the omitted built-in
default. `[Settings2] NoFileVariables=0` controls the file-variable gate and is
retained in place. The same SettingsStore loads these options before the frame
creates its document session. See [encoding selection](encoding.md) for the
precedence and remaining codec catalog.

## Manual word completion

Edit > Special > Complete Word (Alt+/ or Alt+keypad Divide) uses the original
matching and document scan. Settings > Auto Completion Ignore Case cancels any
open completion popup when toggled. These fields use the existing explicit and
exit save lifecycle, omit defaults, and preserve unrelated INI text:

| `[Settings]` key | Default | Import rule |
| --- | --- | --- |
| `AutoCompleteOption` | `7` | Original option bits, including document scan and document-only mode. |
| `AutoCompleteScope` | `255` | Low four bits select completion scopes; upper bits select document scan scopes. |
| `AutoCScanWordsTimeout` | `500` | At least 50 milliseconds. |
| `AutoCIgnoreCase` | `0` | Original boolean parsing. |
| `LaTeXInputMethod` | `0` | Original boolean parsing; enables the original sequence candidates. |
| `AutoCVisibleItemCount` | `16` | At least 8 rows. |
| `AutoCMinWordLength` | `1` | At least 1 byte. |
| `AutoCMinNumberLength` | `3` | At least 0; zero excludes numbers. |
| `AutoCFillUpMask` | `15` | Enter, Tab, Space and punctuation bits. |
| `AutoCFillUpPunctuation` | `;,()[]{}\/` | First 31 characters, retaining ASCII punctuation. |

Automatic triggers and the remaining completion settings controls are tracked in
#192. See [manual completion evidence](observations/word-completion.md).
