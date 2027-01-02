# Selected paths, links and containing folders

The reference is Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`:
`EditGetStringAroundCaret`, `EditOpenSelectionCheckFile`, `EditOpenSelection`,
`Style_CanOpenFile`, and `OpenContainingFolder`. Their notices remain in
`licenses/Notepad4.txt`.

The core update to `35f165be` follows the revised `EditGetStringAroundCaret`.
A selection stops at its first CR, LF or tab. With an empty selection, a
complete inline destination keeps its own syntax. For ordinary URLs the
editor uses the link indicator before token delimiters, preserving internal
commas and balanced parentheses and brackets while excluding surrounding
punctuation. At the end of a line or immediately before a space or tab,
the editor checks the preceding character on the same line for a link
or hotspot. This keeps the whole address available after pasting it.
The `www.` prefix is matched without regard to ASCII case. The original
spelling is preserved when adding `http://`, even when the path or query
contains another address.
When the caret is inside an address embedded in a protocol-relative URL
or a `mailto:` URI, use the enclosing target. Explicitly selecting the
embedded address still opens just that selection.
Incomplete Markdown destinations require `](` so a
folder name such as `logs(test` stays intact. A hotspot
keeps spaces within the styled text but stops at the current line boundaries.
A comma between the two numbers in `(line,column)` stays inside the token
when the caret is on either number. Scanning continues past the closing
parenthesis to preserve literal names such as `log42(2,4).txt`.
The left and right scans share the same character boundaries. A pipe
or backtick inside a retained GBK character cannot split a filename,
anchor or enclosing address.
An inline Markdown destination can be a sibling file or a local fragment
without a slash. A closing parenthesis on a later line cannot extend a URL.
For single-line inline links, the destination retains commas and semicolons.
The same rule applies to highlighted Markdown links and to a single stream
selection covering exactly the destination. A partial selection still opens
only the chosen text.
Surrounding spaces, tabs and a separate quoted or parenthesized link title are
excluded from the target. Angle brackets keep a filename with spaces together
as in `[label](<selected target.txt>)`. A backslash can escape angle
brackets in a bracketed destination or parentheses in a bare destination.
When a destination contains a literal `](`, the enclosing link still owns
the full destination on both sides of that sequence.
Other path separators and doubled backslashes are preserved.
Outside these brackets, a filename with
spaces needs an explicit selection or a hotspot. Existing
filenames and exact local fragments take precedence over trimming leading and
trailing punctuation. After checking the raw selection, the command tries
the text without surrounding whitespace, then the contents of matching
quotes, backticks or angle brackets. Unrecognized targets are a no-op.
Local anchors search `name=` before `id=` and select the complete matching
attribute. With the HTML, XML or PHP lexer active, only attribute names
recognized by the lexer qualify. This skips examples in comments, scripts
and other attribute values. In these schemes, a single-line quoted local
`href` keeps spaces, commas and semicolons in the fragment when the caret
is inside it or the entire destination is selected. Partial selections
still use just the selected text.
Attribute names are case-insensitive and fragment values are case-sensitive.
On Windows, attribute values are compared after decoding retained native
bytes in the document's code page. Literal fragments take precedence over percent
decoding. Values with spaces or angle brackets require quotes, and a quote
inside the value requires the opposite delimiter.
After checking for an existing file, a leading `#` keeps the
fragment local even when its value contains `:`, `@` or an entire highlighted
URL. This holds with the caret on the hash or inside the URL. The isolated original
Windows probe confirms the selected and caret-local `#target` cases both
select bytes 33–46 of the frozen fixture.

The raw filesystem name is checked before interpreting a location suffix. A
relative name already present in the process working directory keeps that
original preference; otherwise the current document directory is tried. Leading
Windows `%VARIABLE%`, or Linux `$VARIABLE`/`~`, use native filesystem notation.
External URIs keep their percent escapes. For local Markdown destinations,
literal names take precedence over a single UTF-8 percent decoding pass.
An explicit location such as `selected%20target.txt:2:4` survives decoding
the filename. Encoded punctuation cannot introduce a location suffix.
Colon and parenthesized line/column suffixes
are committed only if the resulting filesystem target exists. The filename
can be quoted separately, as in `"file name.txt"(2,4)` or `"file name.txt":2:4`.
Existing full names and URI ports retain their original classification. Filenames
ending in a period take precedence over stripping sentence punctuation.
Existing names and location-suffixed files are resolved before stripping
punctuation from a possible URI scheme. This preserves selected relative names
such as `目标, selected file.txt:2:4` instead of truncating them to `file.txt:2:4`.

If a location-suffixed name does not exist, its location colon cannot be used
to strip a directory or leading words and open a different file.

Windows checks raw candidates with `GetFileAttributesW`, as the original does,
and uses native `GetFullPathNameW` only after finding an existing target.
wxWidgets 3.3.3 `GetFullPath` normalizes DOS volumes: passing an unclassified relative `filename:line:column`
can interpret `filename` as a volume and stall. A standalone native deps probe
reproduced this ordering problem. Document-relative combinations and native
variable expansion therefore stay as strings until existence is established.

Recognized text filenames reuse the delivered syntax catalog. Extensionless and
dot filenames, CGI/FCGI and targets carrying a valid location retain the original
editor-opening rules. They start a separate process with ordinary
`--startup-file` and one-based `--startup-caret line,column` arguments. Existing
startup loading and the original core's `FindColumn` handle tabs and Unicode.
The source document, selection, dirty state and undo/redo history are retained.

Windows containing-folder actions request the item through
`SHOpenFolderAndSelectItems`. Linux uses
`org.freedesktop.FileManager1.ShowItems`; its actual desktop controls whether
item selection is supported. If the request is unavailable or rejected, the
parent directory opens through its native association. Directory targets use
the native file manager directly. Linux window placement belongs to its
compositor.

Hosted Windows Server controls exposed a cold-view delivery problem: both the
verbatim pinned helper and documented single-item API returned without a visible
selection, and a direct Explorer `/select,"path"` startup also lost selection.
The same single native selection request succeeds after the parent view is
ready. Windows therefore opens the parent first and observes its native
ReadyState/Busy/folder identity using a GUI-STA timer before sending that one
selection request. There is no selection retry, background worker or blocking
readiness loop. Separate explicit requests remain pending independently.
The frame owns the timer and COM state; closing it cancels pending requests and
queued failure reports. A successful asynchronous return means accepted, while
later failure retains the native association fallback and surviving-owner error.

`original_open_targets` exercises native menu commands, independently loaded
child files and positions, controlled local desktop handlers, containing-folder
requests, no-op shapes and failed executable startup. Its Linux file-manager
peer runs on the private session bus and also rejects a request to exercise the
association fallback. Windows registers a fresh per-run protocol and unsupported
extension for the owned recorder, checks that both names were newly created,
and removes those exact keys after the assertions. A process-local Classes
override is insufficient for the actual shell dispatcher: independent native
probes resolve its command through `AssocQueryString` but the real shell still
reports file not found. Existing protocols and protected `UserChoice` keys are
untouched by the ordinary host test. Explorer observations require a newly created HWND at the exact
owned temporary folder and inspect the selected item's full path before closing
only that window. Sequential cases wait for each HWND to finish closing before
the next request. The original four cases remain, with additional checks for a
Unicode/comma/space target, two requests queued together while callbacks remain
responsive, and owner destruction before a pending selection. The cancellation
case observes no selected item while the other frame's native loop continues.
The ordinary and diagnostic cases retain their original acknowledgement and
observation deadlines.

Both Linux backends record the standard explicit URL, protocol-relative, www
and email cases through their private desktop handlers. Windows exercises the
same common extraction path and native shell boundary with its fresh protocol,
including ports, percent escapes, parentheses and Markdown, plus the fresh
unsupported file extension. The explicit Windows `--desktop-standards ROOT`
fixture mode also runs every standard case when the three native protocol
commands already equal the exact owned recorder command; it refuses personal
handlers. This mode supports the separately authorized Windows VM supplement.

`original_open_target_startup` bundles the real application and checks English,
Simplified Chinese and Traditional Chinese captions, menu availability, a real
independent production process at line 2/column 6, independently saved bytes and
unchanged source state. Neither fixture uses a personal browser/mail association,
a network request or clipboard publication.
