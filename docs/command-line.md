# Opening files from the command line

## Contents

- [Option syntax and reference](#option-syntax-and-reference)
- [Windows replacement printing](#windows-replacement-printing)
- [Position jumps and option precedence](#position-jumps-and-option-precedence)
- [Source encoding and current format switches](#source-encoding-and-current-format-switches)
- [Startup search](#startup-search)
- [Syntax scheme switches](#syntax-scheme-switches)
- [Quoting and window title excerpt](#quoting-and-window-title-excerpt)
- [Window position and Always On Top](#window-position-and-always-on-top)
- [Missing files, directory targets, and file monitoring](#missing-files-directory-targets-and-file-monitoring)
- [Window reuse and routing](#window-reuse-and-routing)
- [Paste Board and one-shot clipboard import](#paste-board-and-one-shot-clipboard-import)
- [Multi-file lists and `MultiFileArg`](#multi-file-lists-and-multifilearg)
- [Parameter validation, ANSI source, and internal relaunch](#parameter-validation-ansi-source-and-internal-relaunch)

Run `wxnotepad [options] [file]`. A relative file path is resolved from the
caller's working directory. Quote paths containing spaces. File paths can contain
Unicode characters, including supplementary characters.

`--config <path>` selects this instance's configuration file. This wxnotepad
option accepts a relative path from the caller's working directory. New Window,
Open in New Window and Restart retain the resolved path. A missing selected
configuration uses built-in defaults until settings are explicitly saved with F7
or ordinary enabled exit saving. Selecting it does not copy the portable INI.

## Option syntax and reference

Windows accepts `/e`, `-e` and `--e` (and the corresponding prefixes for the other
options below). Linux accepts `-e` and `--e`; a leading `/` always belongs to an
absolute path. A standalone `-` or `--` ends option processing: the remaining
arguments form one file path. For example:

```text
wxnotepad "notes 中文.txt"
wxnotepad --e windows-1252 --s json "data.txt"
wxnotepad --g 12,5 --ro "source.cpp"
wxnotepad -- --leading-name.txt
wxnotepad -e windows-1252 -s json -ro -g 2,2 + "first.txt" "second 中文😀.txt"
wxnotepad -e windows-1252 -utf16be -lf -m "café" "legacy.txt"
wxnotepad -r -q -l -t "Working notes" "new notes.txt"
```

| Option | Meaning |
| --- | --- |
| `e encoding` | Source encoding used to interpret existing file bytes. All pinned original catalog aliases are delivered and ignore ASCII case, hyphens and underscores: for example `utf-8`, `utf-7`, `windows-1252`, `gb2312`, `x-Chinese-CNS`, `hz`, `iso-2022-jp`, `csISO2022JP`, `iso2022jpsio`, `iso-2022-kr`, `x-cp50227`, `iso-2022-cn`, `ansi` and `oem`. An unavailable resolved native codec reports an error. Omit this option for automatic detection; an unknown name retains the original automatic-detection behavior. |
| `s scheme` | Select a delivered syntax scheme by its configured extension, for example `cpp`, `py` or `json`. Original scheme-name prefixes of at least three characters are also accepted. An unmatched scheme uses normal file detection. |
| `d`, `h`, `x` | Quick syntax selection: Text File, HTML or XML, respectively. |
| `t excerpt` | Set a temporary window title excerpt, bounded to 127 UTF-16 units including an overflow ellipsis. |
| `m text` | Find text after loading and any requested position jump. |
| `mr pattern` | Find a regular expression using the existing search engine preference. |
| `mb text` | Find text with backslash escapes. |
| `m- text`, `mr- pattern`, `mb- text` | Search upward with the corresponding search form. |
| `a`, `ansi`, `mbcs` | Select the native ANSI current encoding for subsequent saves. |
| `w`, `unicode`, `utf16` | Select UTF-16LE with BOM as the current encoding. Unicode/UTF16 spellings also accept LE/BE and BOM/SIG/SIGNATURE suffixes, for example `unicode-be` and `utf-16-be-signature`. |
| `utf8` | Select UTF-8 without BOM. Append BOM, SIG or SIGNATURE to include a BOM, for example `utf8bom` or `utf-8-signature`. |
| `cr`, `lf`, `crlf`, `cr-lf` | Convert document line endings to CR, LF or CRLF. |
| `q` | Create a missing file without the creation question. |
| `l` | Enable automatic reload after a successful file load. |
| `l0`, `l-`, `lo` | Disable file change notifications after a successful file load. |
| `g line[,character[,bytes]]` | Jump to a one-based line and character. An odd third value counts bytes instead of characters; a byte offset inside a Unicode character resolves to its beginning. |
| `G line[,column[,tab-width]]` | Jump using one-based display columns. The optional tab width affects this jump without changing the document's tab settings. |
| `ro` | Enable the editor's read-only mode. Disk permissions remain unchanged. |
| `c` | Import clipboard text once, after opening the optional file, in a new window. |
| `b` | Start an independent Paste Board window and append subsequent clipboard text on Windows and X11. |
| `pos x,y,width,height,maximized` | Set the normal outer window rectangle and maximized state (`0` or `1`). Width and height must be positive. Copy Window Position (Ctrl+Shift+K) produces this public five-field argument; it can be passed to another real application launch. |
| `o` | Request Always On Top for this launch without changing the saved preference. |
| `o0`, `o-`, `oo` | Disable Always On Top for this launch without changing the saved preference. |
| `n` | Open a new window. |
| `ns` | Match an existing window only for the same file. |
| `r` | Reuse an available window. |
| `rs` | Reuse without a file; otherwise match only the same file. |
| `z notepad.exe` | Windows Notepad replacement compatibility: consume the debugged executable, then open the remaining single filename, or print with `/p <file>` to the default queue or `/pt <file> <printer>` to the named queue. `/pt` also accepts exactly four operands, consuming the final two as opaque compatibility metadata; either may be empty. Ordinary placement switches outside `/z` keep their existing meanings. |
| `?` | Show help in the configured interface language. |

## Windows replacement printing

Replacement printing requires an existing, readable file; a readable empty file
is valid. It reads disk content in an independent instance, regardless of `/r`,
Reuse Window or Single File Instance, and does not receive ordinary open requests.
Missing operands, exactly three or more than four `/pt` operands, and an unknown
queue end the request with localized feedback, without a default-queue fallback
or guessing which operand names the file or queue. `/pt` submits directly without
a printer-selection dialog; the printer's own output prompt may still appear.

Successful printing closes the print instance. Cancelling a printer-selection
dialog can close that instance; cancelling the PDF driver's Save dialog can
instead cause a print-job start failure, showing the existing Print error and retaining
the loaded window. See [native printing](observations/native-printing.md#windows-replacement-startup-printing)
for source-format options, saved print settings and the detailed contract.

## Position jumps and option precedence

`g` and `G` are case sensitive. Zero means the first line; a negative line or a
line beyond the document jumps to the end. A negative column counts characters
without expanding tabs for either option. Omitted columns start at the beginning
of the selected line. Positions beyond a line stop at its end. The cursor and
selection remain empty at the destination, which is unfolded and scrolled into
view.

Search forms, title, quick schemes, current-format and monitoring switches are
case insensitive. The last search, title, current-encoding, line-ending and
monitoring option wins within its category. UTF spellings accept optional
hyphens, including `utf-8-bom` and `utf-16-be`. UTF-16 current-format switches
always select a BOM; plain `utf8` selects no BOM.

## Source encoding and current format switches

Source decoding and current format are separate: `-e windows-1252 -utf16be -lf`
reads CP1252 bytes, selects UTF-16BE with BOM for saving, and converts the loaded
text to LF. Their relative argument order does not combine these operations.
The format switches also apply to a new empty document. Selecting native ANSI
uses the platform's native codec and can recode characters immediately, following
the original startup behavior; on Linux its native ANSI codec is UTF-8. This is
different from `-e ANSI`, which controls reading. Selecting a different current
encoding can mark the document as needing a save without adding a text undo
step; EOL conversion can modify text and add an undo step. These switches do not
save the source automatically. Normal Save, Save As and Save Copy use the selected
current format and their existing loss-confirmation rules; recovery backups keep
their existing raw editor-byte format.

## Startup search

Search runs after source decoding, syntax selection, current-format changes and
the requested jump, regardless of the order of those options on the command
line. In a new process the jump precedes the current-format changes; in a reused
receiver current-format changes precede the jump. Without a jump, downward
search starts at the beginning and upward search starts at the end. With a jump,
search starts from that destination. A hit becomes the visible selection. Empty
queries and empty documents do nothing; no match and an invalid startup regular
expression use ordinary not-found feedback. Search updates the current query for
Find/Find Next without adding a startup entry to Recent Find, changing file bytes,
or creating an edit undo step. `mr` enables regular expressions and clears
wildcard search and backslash transformation, just like the Find dialog.
The non-regex forms disable regex and dot-all matching and retain wildcard
search. `mb` enables backslash transformation, while plain `m` retains the
existing backslash-transformation setting. Other
settings such as case sensitivity retain their existing values.

## Syntax scheme switches

A quick scheme switch clears an earlier `s` operand. A later `s` resolves its
extension/name after parsing. The original new-process lexer equality rule is
retained: a shortcut matching the initial lexer takes precedence over that later
named scheme. For example, with the default Text File lexer, `-d -s html` opens
as Text File in a new process; after a successful reused-window load it selects
HTML. A shortcut selecting another lexer and named `s` selection use the existing
file detection/file-variable rules; unrelated variables such as tab width remain
effective.

## Quoting and window title excerpt

Title and search operands use the arguments decoded by the invoking shell.
Embedded double quotes that reach wxnotepad remain literal text in both operands;
they do not start a second application-level quoting or pathname parse. Use your
shell's quoting syntax to pass each operand as one argument. This corrects the
pinned original's embedded-quote parsing defect.

`t` trims only leading/trailing ASCII spaces; tabs and internal whitespace remain.
An empty or all-space operand sets no startup excerpt. A nonempty excerpt retains
the localized title quotation marks, application name, modification marker and
read-only indicator. Its 127-unit cap counts UTF-16 units on Windows and Linux:
a supplementary character such as 😀 occupies two units. Only actual overflow
adds one U+2026 ellipsis (`…`), included in the cap, and truncation keeps complete
Unicode scalars. Thus 125 `A`s plus 😀 fits unchanged; 126 `A`s plus 😀 becomes
126 `A`s plus `…`; 125 `A`s plus 😀 plus `TAIL` becomes 125 `A`s plus `…`.
The cap excludes title decorations. This startup rule does not change the manual
Text Excerpt command's selection normalization or cutoff behavior.

The excerpt survives edits, Undo/Redo, Save and Reload. New, opening a different
file, Save As or choosing a manual title mode follows the existing title-reset
rules. Restart and Open in New Window retain the document's scheme but do not
inherit the startup excerpt; it is not a persisted title preference.

## Window position and Always On Top

Window positions use native zero-based coordinates. Windows `/pos` uses physical
outer pixels and workspace coordinates from `WINDOWPLACEMENT`; startup accounts
for the monitor work-area offset. X11 `-pos` uses GDK logical outer coordinates.
An available monitor's work area bounds absolute placement. Wayland applies size
and maximized state while the compositor chooses location; coordinate export and
Ctrl+Shift+P default positioning are unavailable. Other advanced original
position switches are not supported. See [window position behavior](observations/window-positions.md).

Always On Top uses the supported native window-stacking interface. Unsupported
GTK backends, including Wayland, retain the stored preference but disable the
operation and show a localized explanation. Manually toggling the command on a
supported desktop clears the temporary startup override and updates the preference.
New Window and Restart load the stored preference without inheriting that override.

## Missing files, directory targets, and file monitoring

Opening a missing path asks whether to create an empty file. Yes creates the file,
No keeps an empty document, and Cancel exits. A read failure reports an error and
keeps an empty document; it does not rewrite the target.

`q` replaces only that missing-file creation question with Yes and creates an
actual zero-byte file. It does not create absent parent directories or suppress
create/read errors. Existing files are loaded normally. A directory target opens
the native file chooser at that directory, including with `q`; choosing a file
loads that file. In a reused window the chooser appears before any Save/Discard
confirmation for the current document. Cancelling the chooser keeps that document.

Monitoring overrides apply only after a specified file loads successfully. `l`
selects automatic reload; `l0`, `l-` and `lo` select no notifications. They retain
the existing watch options and timer values, set reset-on-next-file, and use the
ordinary file-monitor lifecycle. Reload retains the override; New, opening another
file and Save As reset its mode. A fileless new window or a failed/cancelled load
does not apply the override. Normal enabled settings saving and Save Settings Now
can persist the mode/reset flag; with SaveSettings off and no explicit save,
the stored preference stays unchanged. The next process honors reset-on-next-file.

## Window reuse and routing

Window reuse follows `n`/`ns`/`r`/`rs` or the stored routing preferences. A same-file
activation selected by `ns` or `rs`, and a fileless activation, ignore creation,
monitoring, current-format, title and scheme changes. When a search request is
present, these activations apply its optional jump and search; jump-only activation
retains existing behavior. An ordinary `r file` replacement reloads even the current file.
After a successful replacement it applies the requested monitor, current format,
title, scheme, jump and search. Failed loading or cancelling Save/Discard/Open
retains the current document and skips those load-gated effects and search;
the original post-cancel position jump still applies. A receiver-handled failure
or cancellation is acknowledged once and the sending process exits zero, so use
the visible load/error result rather than that exit code to determine success.

## Paste Board and one-shot clipboard import

`b` starts a separate Paste Board window, including with `r`, `ns` or `rs`.
Ordinary window reuse never replaces a Paste Board document. Its initial
clipboard is ignored; `b` with `c` still performs the one-shot import first.
Windows uses native clipboard notifications and X11 uses native selection-owner
notifications. Like the pinned original, capture checks every 100 ms after a
publication has settled for more than 200 ms. Rapid publications coalesce to
the latest offer; separate publications of identical text each append again.
The window's own Copy does not trigger capture. Nontext offers are ignored.

Each capture moves to the document end, inserts a newline if the document is
nonempty, pastes through the existing native paste path, and adds a final newline
only if the document does not already end in CR or LF. An empty text offer can
therefore add the separator alone. Auto Indent is temporarily disabled and
restored, and each capture is a single Undo action. Read-only mode consumes
notifications without changing the document; releasing it does not replay old
offers. New and Open change the capture destination. Minimized windows keep
capturing; cancelling Close keeps the session, and actual exit removes its native
listener. Captures never save automatically or create a clipboard history store.

Wayland restricts clipboard offers to a surface with native keyboard focus.
It cannot provide this desktop-wide background capture flow. A `b` window shows
the translated **Paste Board unavailable on Wayland** title annotation and an
explanation in the status bar. It remains editable; ordinary Paste and the
activation-based one-shot `c` import remain available. Missing background content
is not reported as a successful capture.

`c` always starts a separate editor, including with `r`, `ns` or `rs`; existing
documents are untouched. It moves to the document end, adds a newline when the
document is nonempty, pastes using the ordinary native clipboard path, and adds
a final newline. A document already ending in a newline still gets the extra
leading newline. The whole import is one Undo action. Auto Indent is temporarily
disabled for the import and then restored. Clipboard text formats containing an
empty string still add the newlines; a clipboard without text and a read-only
document produce no import. Repeated `c` flags do not repeat the operation.

The requested `g`/`G` jump is applied again after import. Current encoding and
EOL conversion follow import; startup search follows those format changes.
Neither the source file nor settings are saved automatically. This is a one-shot
operation; later clipboard changes do not capture more text. With multiple files,
each independent child imports once. On Wayland the editor first receives native
activation so the compositor can deliver its clipboard offer, then completes the
import before publishing startup readiness.

For a missing target, Yes imports after successful creation/loading; No imports
into an untitled blank document. Cancel exits immediately. A file read error
keeps the existing clean blank fallback and skips import. These last two choices
are approved compatibility differences: the pinned original imports into a blank
fallback after a read error; its missing-file Cancel queues an exit, imports
first, and then asks whether to save the imported untitled document. wxnotepad
preserves its cancellation and file-load failure boundary.

## Multi-file lists and `MultiFileArg`

A standalone `+` starts a multi-file list. Each following argument is one path,
including names that resemble options. Quote each path containing spaces. The
first 32 paths are collected; additional paths are ignored, matching the pinned
original. A list with no paths opens the usual empty window. One path follows
ordinary single-file startup and its configured window routing. Two or more
paths launch independent editor processes and the dispatcher exits without an
extra blank window.

Set `[Settings2] MultiFileArg=1` in the selected portable or installed INI to use
multi-file collection without `+` (default `0`). A standalone `-` or `--` still
forces the remaining arguments to form one path, including unquoted spaces.
wxnotepad reads this default before parsing paths. This fixes the pinned
original's startup-order defect: it reads `MultiFileArg` after parsing, leaving
the setting ineffective unless `+` was already present. The working default is
an explicitly approved compatibility correction.

Options before a multi-file list apply to every target. Each dispatched child
receives a final new-window override, so even Reuse Window, Single File Instance,
or an explicit `-rs` does not replace an existing document. Duplicate targets
open independently. These temporary overrides do not change saved window
preferences. Paths resolve from the original caller's working directory, and
arguments pass directly to the process launcher without an additional shell.
Missing-file confirmations, cancellation, directory targets and reading errors
are handled independently in each child; another target's failure leaves the
other documents intact. Internal Restart and New Window arguments retain their
single-document meaning even when `MultiFileArg` is enabled.

## Parameter validation, ANSI source, and internal relaunch

The `e`, `s`, `t`, `g`, `G` and all six `m` search forms require a following
parameter. A missing parameter shows a localized error and exits unsuccessfully
without opening or creating a file. This fixes the original parser's defect of interpreting a
missing-parameter option as a pathname. The original adjacent rule is retained:
a nonnumeric `g` or `G` operand makes the remaining command line a single
pathname, including the option prefix. Numeric prefixes still use the original
position parser.

`e ANSI` selects the native source interpretation. ASCII input adopts the
explicit system codec; other bytes retain native ANSI identity on a legacy
native code page. On a UTF-8 native Windows system, the original legacy ANSI
recode rule applies. Native bytes that cannot be recoded remain available for
an unchanged save. This source option is separate from public current-format
switches and internal restoration of the current document format.

Internal Restart and New Window preserve the last successful disk read/write
encoding separately when either the source or current format is UTF-7, HZ or
one of the six original ISO-2022 variants.
The child decodes the existing file with that source, then restores the current
Save format. This approved relaunch correction leaves public `-e` source-only;
it does not add another public option. Other handoffs retain their documented
original behavior.

The named `--startup-*`, `--window-position`, `--read-only` and `--observe`
arguments remain reserved for application relaunch and acceptance observation.
