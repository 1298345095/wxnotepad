# Original selection-shape clipboard transfer

Issue #71 retains the clipboard decisions of Notepad4 revision
`89b8b36e0ee2c23f73be922315f17261ccfbbe1a`, specifically
`scintilla/win32/ScintillaWin.cxx` (`CopyToClipboard`, `Paste`) and
`scintilla/src/Editor.cxx` (`CopySelectionRange`, `InsertPasteShape`).
The original core still owns general selection extraction, rectangle insertion, line
insertion, EOL conversion, multiple selections and undo groups.

For a single nonempty whole-line selection, wxnotepad includes the actual final
line ending in Copy, Cut and Swap. The pinned core's displayed selection stops
before that ending, while ClearSelection deletes it. Copying the deletion range
preserves a trailing blank row when the user pastes the lines back. A final
line without a terminator still has none on the clipboard. Explicit Cut Line
uses the same physical rows as Copy Line in whole-line mode, without expanding
the exclusive end into the following row.

For a tagged Cut Line, the pinned core copies only the main range before
clearing the selection. In a three-row rectangle containing `b`, `d` and
`f`, this can put only `f` on the clipboard while removing all three
characters. When additional ranges also lose text, wxnotepad publishes
the complete rectangle or combined stream using the usual selection
separator. Empty secondary carets and ranges filtered out before deletion
leave the line tag intact.

Clipboard callbacks can change which ranges participate without moving
any endpoints. For example, enabling additional selection typing while
publishing a tagged Cut Line could delete a second range absent from
the offer. wxnotepad cancels a pending multi-range stream edit if that
setting changes. A delayed Paste also checks that its Once/Each mode
is unchanged. `system_clipboard` exercises both settings during native
clipboard reads and ownership changes.

Windows publishes `CF_UNICODETEXT` together with the original tags:

| Meaning | Formats |
| --- | --- |
| Rectangle | `MSDEVColumnSelect`, `Borland IDE Block Type` with the single byte `02` |
| Line | `MSDEVLineSelect`, `VisualStudioEditorOperationsLineCutCopyClipboardTag` |

Paste accepts either line tag and the column tag or the exact Borland byte.
Rectangle meaning wins over line meaning. A line offer inserts at the current
logical line start only when the selection is empty; a selected range consumes
that offer as stream text. A line lacking its final EOL gains the document's EOL.
The core's conversion and multi-paste settings continue to control insertion.
At a line start the pinned core can collapse multiple carets to one or leave
a secondary caret in the pasted text. wxnotepad keeps each retained caret
on its original row, including virtual columns on blank rows.
Failed publication does not delete a Cut or LineCut range. Read-only documents
permit Copy and reject byte changes from Cut/Paste. Successful edits retain the original undo group.

The original `IDR_MAINWND` Ctrl+V accelerator uses the native Paste menu's
availability. When editor protection disables Paste, Windows consumes Ctrl+V
without invoking the command or changing the selection. The wx host applies the
same application-key eligibility before the core key map on every backend.
Direct `SCI_PASTE` keeps the original command-level selection repair: a protected
reversed selection `(anchor=4, caret=1)` becomes `(1,1)`, while native Ctrl+V
retains `(4,1)`. Independent original resource-accelerator capture includes a
writable positive control that invokes the real original Paste command.

The original `Editor::CanPaste` checks every selected range for protected text.
With Paste Once and additional selection typing off, `ClearSelection` discards
secondary ranges before editing a nonrectangular selection. wxnotepad checks
only the main range in that case, both for menu availability and when pasting.
Paste Each, additional selection typing and rectangles retain protection checks
for all ranges that can be cleared. `original_editing_keys` covers the four
combinations of paste mode and additional selection typing.

GTK publishes ordinary native text targets. Rectangles use ScintillaGTK's existing
UTF-8 convention: a final LF and a terminating NUL included in
the selection length. This is the convention in the locally pinned wxWidgets
3.3.3 Scintilla GTK adapter, `GetGtkSelectionText` and `GetSelection`.
The original core omits a final separator when extracting a rectangle, so the
GTK adapter supplies the final LF needed to carry that native marker. The raw
UTF-8 target is read before wx text conversion can discard the marker.
GTK line offers additionally carry the two original line tag names as native
custom targets. These targets retain line meaning between supporting peers.

The native test `original_clipboard_shapes` uses an independent clipboard peer
process, public editor commands, peer-saved UTF-8 bytes and application Save As
followed by an independent binary read. It covers both line tags, rectangle
precedence, tabs and non-ASCII text, EOL conversion enabled/disabled,
MultiPaste Once/Each, read-only behavior and single-step Undo/Redo. Windows also
covers the Borland byte and publication failure while the peer holds the clipboard.
`system_clipboard` retains stock text-widget Unicode interoperability coverage.
The shape test preserves `clipboard-shape-peer.txt` and
`clipboard-shape-editor.txt` in its CTest working directory.

The observed stock wx/GTK text widget offers ordinary Unicode without either
line tag or the rectangle marker. It therefore transfers stream text. This
observation does not establish line metadata support in other native editors.
The empty-selection current-line Copy/Cut preference belongs to issue #72;
this slice preserves the existing explicit LineCopy/LineCut command parameters.

Issue #140 retains the original bulk clipboard commands. Copy All publishes the
whole buffer as stream text while retaining selection and document state. Copy
Add appends two CRLF sequences and selected text to existing Unicode text; its
direct caret-only handler uses the whole buffer. Its native menu and Ctrl+E
remain selection-gated. Without Unicode text, it calls the underlying core Copy,
which leaves a caret-only clipboard unchanged for every current-line preference.
Only the Unicode-append branch rejects a nonempty rectangular selection.

The original SelectionText extraction replaces NUL with spaces for Copy All and
selected Copy Add. Whole-buffer Copy Add and existing clipboard text stop at the
first NUL. Successful append discards previous transfer-kind tags. Clear Clipboard
accepts non-text formats and leaves no native formats. GTK takes a zero-target
offer before releasing ownership, clearing both foreign ownership and clipboard
manager caches on the supported X11/Wayland backends.

GTK rectangle offers additionally expose `application/x-wxnotepad-plain-text`
containing original UTF-8 bytes before the LF/NUL shape carrier. Copy Add reads
that target when available, retaining both ordinary rectangles and genuine empty
final rows. Existing native text targets and Paste's shape interpretation remain
unchanged. The independent peer tests in `original_clipboard_utilities` cover
these commands, native menu/shortcut availability, original NUL boundaries,
rectangular feedback and unchanged encoded Save/Undo/Redo bytes.

Issue #141 restores Swap and Ctrl+K from `src/Notepad4.cpp::IDM_EDIT_SWAP`.
Its menu is enabled by a nonempty selection or native CanPaste. With a selection,
it reads plain native Unicode first, stops at NUL, normalizes every CR/LF/CRLF to
the document EOL mode, and uses the original Cut and ReplaceSel messages inside
one undo action. The replacement length counts UTF-8 document bytes. The original
anchor/caret direction determines the resulting selected endpoints, including
rectangles and read-only endpoint clamping. Outgoing selection extraction and
transfer-kind tags remain the delivered Cut rules.

The pinned command computes the selection from the old endpoints. When a
rectangle or earlier range is cut, those offsets can select unrelated text.
For example, the forward three-row rectangle in the native test inserts
`Q\r\nR` at bytes 11 through 14 but originally selected bytes 1 through 4.
On writable documents wxnotepad uses the end of the actual insertion and
its byte length, retaining the original direction. Read-only endpoint
clamping is unchanged.

With an empty selection, the original Swap uses ordinary Paste, selects the
old-to-resulting caret span, then clears every native clipboard format.
That span can include the original line prefix after a tagged line paste or
text preceding a later caret with Paste Each. wxnotepad selects the newly
inserted lines including their final separator, or the text inserted at
the main stream caret. A virtual caret includes the padding before the
pasted text. A tab that also represents existing indentation stays outside
the selection. With an empty column, Paste Once selects the text inserted
at the top and Paste Each selects the main row's insertion. A rectangular
offer leaves the caret at the first insertion to avoid selecting the
original text between the two corners. Direct empty
commands clear non-text or read-only offers even when native availability disables
the menu. Document Undo/Redo does not restore the earlier clipboard offer.

The focused `original_clipboard_swap` native test uses independent clipboard
processes, actual menu/Ctrl+K, literal original Windows outcomes, and independent
UTF-8/BOM/UTF-16LE/GBK disk reads through Save/Undo/Redo. Reference source is
`89b8b36e0ee2c23f73be922315f17261ccfbbe1a`; root-coordinated Windows observations
and the corrected shape/GBK capture are retained in the external #141 evidence
directory. The existing baseline executable build log omitted its source revision.
