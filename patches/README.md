# Original-core source and portability patch

Upstream: https://github.com/zufuliu/notepad4

Pinned commit: `35f165be2a32f5942772b088b9b991f633bfd676`.

`tools/build.py` archives only `scintilla` and `License.txt` at that commit, checks
the archive against `source.sha256`, extracts into the build directory, normalizes
CRLF to LF in the existing patch targets, then checks/applies
`original-core.patch`. Its stamp records the archive, patch and preparation-script
digests, plus a digest of the prepared file names and contents. The generated
`original-core` directory is disposable. Keep local changes in the patch since
missing, changed or extra files trigger a rebuild in a temporary directory.
The previous prepared tree stays in place until the new patch applies
successfully. A patch conflict stops the build and preserves the previous tree.
Original checkout files are never modified. The archive includes the original vendored Boost regex;
no separate Boost package is needed.

## Updating the pinned core

1. Update `REVISION` in `tools/build.py` and the expected commit in
   `cmake/Dependencies.cmake` together. Regenerate `patches/source.sha256`
   from the exact LF-configured Git archive of `scintilla` and `License.txt`
   used by `prepare()`. Keep historical fixture revisions tied to the binary
   that produced them. Check separate data importers such as
   `tools/schemes/scheme_data.py` when refreshing schemes. Update the live measurement
   header in `tests/native_original_reference/viewport_reference.h` and build
   the independent Win32 reference against the same archive.
2. Run `python tools/build.py --source ../notepad4 --prepare-only` with the
   new commit available locally. Review each hunk of `original-core.patch`
   against the new upstream implementation, including hunks that apply cleanly.
   Remove redundant changes when upstream covers the same behavior. Rebuild
   the affected targets and run native validation via `.github/scripts/ci.py`
   and `.github/scripts/checks.py`.
3. The archive excludes Notepad4's application-level `src/`. When porting
   those commands manually, compare the local behavior below before replacing
   code in `src/editor/`. The tests include wxnotepad-specific regressions
   alongside captured original behavior.

| Upstream command area | Local behavior to preserve | Targeted CTest names |
| --- | --- | --- |
| `Notepad4.cpp` Recent and Favorites | Allow browsing and configuring empty history before asking to save. Keep [missing favorite handling](../docs/observations/file-favorites.md) and reject stale choices after an intervening edit. | `original_recent_files`, `original_recent_files_process`, `packaged_file_favorites` |
| `Edit.cpp` and `ScintillaBase.cxx` link detection | Use the upstream URL indicator even before the first paint. Keep [Markdown destinations](../docs/observations/open-path-link.md) with escaped punctuation, titles and local paths separate from ordinary URLs. | `original_open_targets` |
| `EditAutoC.cpp` block comments | Place standalone markers around the selected lines including their original separators. Only standalone delimiters can remove whole lines. Keep AutoIt text such as `#csharp` and `#ceiling`. Check [comment styles and nesting](../src/editor/block_comments.cpp) against the updated lexers. Line comments must not pair across rows. Nested markers and adjacent comments must retain their own delimiters. | `original_toggle_block_comment`, `original_all_scheme_comments` |
| `Edit.cpp` line and clipboard commands | Include the last empty row of a whole-line selection. A single selected empty row must not expand to the entire document when removing blanks, updating timestamps, appending clipboard text or exporting RTF. | `original_blank_lines`, `original_modify_lines`, `original_update_timestamps`, `original_editing_keys`, `native_bug_regression_rtf-text` |
| `EditAutoC.cpp` typing and completion | Count literal escapes, distinguish native trail bytes from syntax and protect native word prefixes. See [word completion](../docs/observations/word-completion.md). | `original_auto_insertion`, `original_complete_word`, `original_automatic_completion`, `original_latex_input_method` |
| `Edit.cpp` number commands | Preserve native character boundaries when detecting identifiers and [hexadecimal markers](../docs/observations/modify-number.md). | `original_number_radix`, `original_modify_number` |
| `Edit.cpp` range replacement, enclosure, Show Hex and line movement | Keep protected selection adjustments on [character and CRLF boundaries](../src/editor/character_boundary.h). Insert Tag Redo restores the completed enclosure selection. | `original_read_only_mode`, `original_number_radix`, `original_enclose_selection`, `original_insert_tag`, `original_character_information`, `original_move_lines` |
| `Edit.cpp` stripping, line comments and alignment | Removing the content between CR and LF can merge two line endings. Keep edits inside the selected lines, visit every remaining line during save cleanup and count native pairs as one column. | `original_strip_characters`, `original_strip_blanks`, `original_save_cleanup`, `original_toggle_line_comment`, `original_align_lines` |
| `Notepad4.cpp` Swap | Keep valid byte endpoints. When a multi-selection cut shifts a replacement and the old range would split a character, select the inserted text. | `original_clipboard_swap`, `original_clipboard_swap_default_encoding` |
| `Edit.cpp` file variables and `Dialogs.cpp` Tab Settings | Use the active scheme's tab width for zero indent-only directives. Preserve [independent edits and partial overrides](../docs/settings.md) across dialog confirmation and language changes. | `original_file_indentation`, `indentation_options`, `settings_unchanged_save_io` |
| `Helpers.cpp` AddBackslashW and `Edit.cpp` search history | Preserve [literal tabs, quoted regex controls and capture replacements](../docs/observations/search-backslashes.md) when recalling history. | `original_search_backslashes`, `original_search_settings` |
| `Edit.cpp` Find/Replace dialog | Keep [unsubmitted drafts](../docs/observations/search-continuation.md) separate from F3/F4 during mode switches, selection prefill and rejected Alt+F3. | `original_search_continuation`, `original_search_history`, `original_search_backslashes` |
| `Edit.cpp` Replace All and In Selection | Keep [consecutive line matches and same-line alternatives](../docs/observations/replace-selection-README.md) after consuming a line ending or deleting a prefix. | `replace_all_regular_expression`, `replace_in_selection` |
| `Bridge.cpp` formatting | Retain [CSS selector and JavaScript token boundaries](../docs/observations/code-format.md), including selections that split operators or identifier escapes. | `original_code_format` |

The wx adapter also interprets retained ANSI byte ranges in a UTF-8 document.
When updating Scintilla, compare these paths even if the patch applies cleanly.

| Scintilla implementation | wx adapter | Targeted CTest names |
| --- | --- | --- |
| `Document::BraceMatch` | [Brace matching](../src/editor/matching_brace.cpp) skips trail bytes while preserving nesting, scan offsets and lexer styles. | `original_matching_brace_commands`, `original_visual_brace_matching`, `original_auto_insertion` |
| `Document::NextWordStart`, `NextWordEnd`, `WordPartLeft`, `WordPartRight`, `ExtendWordSelect`, `IsWordAt` and `Editor::DelWordOrLine` | [Word navigation, selection and deletion](../src/editor/native_word_deletion.cpp) use the DBCS classifier for marked spans. Keep ASCII-looking trail bytes inside non-ASCII word parts. Automatic whole-word highlighting checks both edges of each candidate. | `original_delete_menu_1033`, `native_undo_selection_command_boundary`, `live_position_selection_status`, `original_occurrence_marking` |
| `Editor::HorizontalMove` and `Document::MovePositionOutsideChar` | [Character navigation](../src/editor/native_columns.cpp) keeps native pairs intact and steps over individual single-byte characters even when the bytes form valid UTF-8. Check rectangle corners after zoom and Undo. A nonempty range projected onto an intermediate row must include both bytes of a selected GBK character. | `live_position_selection_status`, `original_selection_preferences`, `original_delete_menu_1033`, `original_strip_characters` |
| `Editor::CursorUpOrDown`, `PageMove` and `MoveCaretInsideView` | [Vertical movement](../src/editor/editor_core.cpp) keeps the preferred display column when a caret hits a native trail byte. Check that extending in either direction selects the whole pair and that single-line scrolling keeps its requested viewport. | `original_delete_menu_1033`, `original_navigation_bindings` |
| `Editor::StartEndDisplayLine`, `VCHomeWrapPosition` and `LineEndWrapPosition` | [Wrapped Home and End](../src/editor/native_columns.cpp) stop at a complete character on the visual row. A repeated key must still reach the logical boundary with or without Shift. | `original_navigation_bindings` |
| `Editor::ButtonDownWithModifiers`, `ButtonMoveWithModifiers` and `ButtonUpWithModifiers` | Check [mouse selection](../src/editor/editor_core.cpp) at a GBK trail byte. A click leaves an empty caret after the character. Shift+click includes both bytes in either direction. | `live_position_selection_status` |
| `Editor::SPositionFromLocation`, `SetDragPosition` and `DropAt` | [Hit testing](../src/editor/editor_core.cpp) returns the lead byte for character queries and the end of the pair for insertion. Keep drop feedback and the actual move or copy at that same boundary. Check virtual columns both inside and beyond a selection ending at the same byte. | `live_position_selection_status`, `native_stream_drag`, `native_surface_initialization_failures` |
| `Editor::ClearSelection`, `LineSelectionRange` and `LineCut` | Compare [clipboard transfers](../docs/observations/original-clipboard-transfer.md) with the final deletion range after filtering secondary selections. Preserve protected separators and trailing blank rows. When cutting explicitly selected rows between CR and a blank LF row, publish the complete separator and retain an LF to finish the CRLF. | `system_clipboard`, `original_line_clipboard_commands`, `original_clipboard_shapes`, `original_clipboard_swap`, `original_editing_keys`, `original_delete_menu_1033` |
| `Editor::ThinRectangularRange`, `SetRectangularRange` and `SelectionIsRectangle` | After clearing a column, [check the selection mode](../src/editor/selection_scope.h) before using the range between the outer carets. Sorting and padding must keep each caret empty even when a corner lands on a short row. | `original_sort_lines`, `original_pad_spaces`, `replace_in_selection`, `original_code_format`, `original_shell_appearance` |
| `Editor::Clear`, `DelCharBack`, `DelWordOrLine`, `LineDelete` and `Duplicate` | Check [column and line deletion](../src/editor/editor_core.cpp) with CR and LF on adjacent rows. Delete and Delete Line Right must skip virtual columns, including short rows inside a nonempty rectangle. Duplicating rows with a virtual bottom corner must exclude the following row. After Delete Line, only the remaining selected rows may be cleared. | `original_delete_menu_1033`, `original_duplicate_transpose`, `original_editing_keys` |
| `Document::ConvertLineEnds`, `Selection::MovePositions` and `Editor::SetSelection` | [Converting line endings](../tests/eol_conversion.cpp) must keep selected empty rows, column corners and virtual space after a final CR. Check the corners again after stripping blanks on save. | `convert_line_endings`, `original_strip_blanks`, `original_save_cleanup` |
| `Editor::InsertCharacter`, `DelCharBack` and `ThinRectangularRange` | When tabs have different widths across a selection, [typing and deletion](../tests/editing_keys.cpp) must leave each caret at its own edit. Only store a column if all carets can be restored from its corners. | `original_editing_keys`, `original_delete_menu_1033`, `original_auto_insertion` |
| `Editor::NewLine` and `NotifyChar` | Enter splits only the main row of a rectangle. With independent carets, the core inserts all separators before notifying in selection order. [Indent each new row](../src/editor/indentation.cpp) once, including in CRLF mode. | `original_newline_autoindent`, `original_editing_keys`, `native_undo_selection_command_boundary` |
| `Editor::InsertPaste`, `InsertPasteShape`, `ClearSelectionRange` and `Selection::ToString` | Plain text pasted into a rectangle replaces each row once. Check [column paste](../tests/editing_keys.cpp) over mixed separators. A tagged line inserted above the main row keeps all original carets, including those at column zero. Redo must restore nonadjacent carets after multiline paste. | `original_editing_keys`, `original_clipboard_shapes`, `original_current_line_clipboard`, `original_clipboard_swap` |
| `Editor::MoveSelectedLines`, `Duplicate` and `ReplaceSel` | [Line moves](../src/editor/move_lines.cpp) preserve neighboring text and separate mixed line endings. Check virtual columns and character boundaries after edits and Redo. | `original_move_lines`, `original_duplicate_transpose`, `original_date_time_insertion`, `native_byte_load_roundtrip` |
| `Document::FindColumn`, `GetColumn`, `CountCharactersAndColumns`, `CountCharacters` | [Column measurement](../src/editor/native_columns.cpp) keeps byte positions distinct from display columns and character counts. | `go_to_logical_line`, `live_position_selection_status`, `original_block_navigation` |
| `Editor::LinesSplit` | Compare [SplitNativeLines](../src/editor/native_columns.cpp) with the new layout loop. Keep measured breaks outside double-byte characters even when one character exceeds the available width. Check LF, CR and CRLF through Undo, Redo and Save. | `live_position_selection_status`, `original_line_wrap` |

## Review of the 89b8b36e to 35f165be upgrade

The upgrade touched ten of the nineteen paths then in `original-core.patch`.
The following table groups those ten paths by the upstream change. The
remaining nine paths had no upstream diff, including the wx-only regex traits
file. The application commands above live outside the archived core.

The upgrade brought in upstream's `LexHTML.cxx` fixes. Keep
`original_markup_schemes` covering unquoted numeric attributes and division
after postfix `++` or `--` in embedded JavaScript, including partial recoloring.

Both upstream revisions match embedded end tags by prefix. The subsequent
wxnotepad change shares `MatchHtmlEndTagName` in `DocUtils.h` between
`LexHTML.cxx` and `LexPHP.cxx`. Keep the delimiter check until both lexers
leave longer names such as `</scripture` and `</style-preview>` in the embedded
language. `original_markup_schemes` covers partial coloring and editing a
prefix into a complete end tag through Undo and Redo.

| Changed upstream paths | What the new core provides | What wxnotepad still needs |
| --- | --- | --- |
| `Document.cxx`, `Document.h`, `Editor.cxx`, `Editor.h`, `Selection.cxx` | Scintilla 5.7.0 moves smart Backspace into the document, adds `BackSpaceVirtual` and passes selection positions to `RealizeVirtualSpace`. | Share the edit plan with rectangular deletion, check the full protected range and use the host's native byte boundaries. Keep right-to-left edits and the primary caret when selections coincide. |
| `EditView.cxx`, `EditModel.cxx`, `Platform.h`, `SurfaceD2D.cxx` | Font parameters and DirectWrite font creation changed. The locale termination fix comes from the unmodified `UniConversion.cxx`. | Preserve paragraph direction, shaped drawing and hit testing on the same layout. Keep absolute continuation offsets when printing wrapped rows. |
| `LexMarkdown.cxx` | Lexer accessor changes leave the `INT_MIN` mask in use. | Include `<climits>` explicitly, as in `LexTypst.cxx`. Neither lexer has local tokenization changes. |

## Portability patch

The patch has these narrowly scoped purposes:

- `AutoComplete::ItemLabel` separates the image number at the last type
  marker. Sorting, prefix lookup, the wx popup and single-choice insertion
  must agree on the visible label. Both upstream revisions use the first
  marker for sorting and single-choice insertion. Keep the literal marker
  cases for automatic and custom ordering in `original_completion_popup`.
- `AutoComplete::Select` resolves custom-order ties among all matching
  prefixes when ignoring case. With `RespectCase`, restrict the choice to
  exact-case prefixes only when one exists. Both upstream revisions require
  exact case even for ties without that preference. Check `original_completion_popup`.
- `CellBuffer` tells `ChangeHistory` when temporary IME edits begin and end.
  Cancelling a preview restores the affected reversion markers and cannot
  start a reversion merely because the preview has no reachable save point.
  `ChangeLog::SaveRange` records each affected run even when saved and
  unsaved text are adjacent. Redo ends reversion upon reaching the save
  point. When an edit replaces the redo branch, its undo restores the
  previous markers without adding a new reversion. Insertions and deletions
  shared with the saved branch retain their saved markers on redo. Check
  `windows_ime_geometry` alongside `original_bookmark_history`.
- `Document::ModifiedAt` restarts styling at the preceding character when
  deleting through EOF. Direct deletion, Undo, Redo and IME cancellation
  must all restyle the final token. Check trailing URL punctuation in
  `original_markup_schemes` and `windows_ime_geometry`.
- `Document::HighlightUrl` in `ScintillaBase.cxx` counts the 2–32 bytes of
  the scheme before the colon. Both pinned revisions included the separator
  in length checks and could mark a suffix of a long scheme as a different
  protocol. Track square brackets alongside parentheses to keep the closing
  bracket of an IPv6 host and stop at an outer delimiter. Match `www.`
  without regard to ASCII case in both the vector scan and the scalar
  check, in sync with `IsBareWebAddress` in `src/app/open_targets.cpp`. Check
  `original_markup_schemes` and `original_open_targets` for both the indicator
  range and the address passed to a desktop handler.
- `DocWatcher::IsNativeContinuation` lets the URL scanner consult the
  adapter's existing character boundaries for retained native bytes. An
  ASCII-looking trail byte belongs to the non-ASCII character in the
  scheme scan, the `www.` prefix check and the link body. Keep the GBK
  range cases in `original_markdown_dialects` when updating the scanner.
- `Document::FillIndicator` passes the target indicator directly to
  `DecorationList::FillRange`. Link colouring and IME composition can then
  update their own ranges without changing the indicator and value selected
  by the container, including during change notifications. Keep the next
  fill covered by `original_markup_schemes` and composition and cancellation
  covered by `windows_ime_geometry`.
- `Document.h` exposes the existing marker table to the Windows IME adapter.
  `PerLine.h` saves the marker sets affected by temporary row removal,
  including their handles. After cancelling a multi-line or whole-document
  preview, `windows_ime_geometry` verifies each original handle and line.
- `Document::CountCharacters` and `CountCharactersAndColumns` clamp both
  ends to the current document, as does [native column measurement](../src/editor/native_columns.cpp).
  A stale range must stop at EOF and preserve any accumulated counts. Check
  `live_position_selection_status` for UTF-8 and GBK.
- `Document::NextPositionUTF16` shares one step between code-unit counts and
  relative offsets. A supplementary character has a valid midpoint for this
  API. `Editor::WndProc` clips relative messages at document boundaries,
  retaining the internal invalid-position result for callers that need it.
  Check `live_position_selection_status` and `windows_ime_geometry`.
- `CellBuffer.h` and `Document.h` expose an undo history swap for Windows IME
  preedit. The [Windows adapter](../src/editor/platform/windows_ime.cpp) keeps
  tentative writes separate from committed history, including the saved
  position and pending Redo. Check `windows_ime_geometry` after changes to
  tentative edits, undo action indices or selection history.
- `VectorISA.h` and `UniqueString.h`: supply GCC x64 intrinsics and explicit
  `<cstring>` inclusion. `src/editor/platform/intrinsics_port.h` retains the original
  32-bit bit-operation semantics even though Linux `long` is 64-bit.
- `ParallelSupport.h`: keep the native implementation on Windows; select the
  Linux heap, shared mutex, asynchronous-task and deadline equivalents from
  `src/editor/platform/parallel_port.h` elsewhere.
- `Editor.cxx` and `EditView.cxx`: route wx wrapping/layout batches through
  `src/editor/platform/parallel_tasks.h`. Finish every started task before
  propagating its exception, including partial startup failure; capture native
  Windows callback exceptions until work has been joined and closed.
- `EditView::DrawFoldDisplayText` and `DrawEOLAnnotationText`: subtract `xStart`
  and round up before calling `UpdateMaxWidth`. Passing viewport coordinates
  drops the fold box or annotation width while horizontally scrolled, causing a
  later horizontal scrollbar clamp to clip the decoration off the right edge.
  Check `original_boxed_fold_ellipsis` and `original_boxed_fold_ellipsis_hidpi`
  after zooming a scrolled collapsed header.
- `Editor.cxx`: reject incomplete wx drawing/default-measurement surfaces,
  preserving the targetless DirectWrite measurement contract. Contain failures
  in individual visual operations during document notifications and selection
  restoration so committed edits and Undo/Redo finish their model/history work.
  Preserve a restored rectangular selection's main row across style rebuilds
  and subsequent visual retries.
- `Editor.h` and `Editor.cxx` pass copied document ranges through the wx host
  when duplicating selections or lines, moving lines, transposing or reversing
  lines. The host carries native ANSI byte ranges with the text during insertion
  so Save, Undo and Redo preserve their original encoding.
- `Editor::DropAt` checks the virtual column for a single stream selection
  before calling `Core::PrepareDrop`. The host clears the virtual column
  when it includes the padding in the inserted bytes, so the core does
  not add it twice.
- `Editor::PasteRectangular` inserts each row's counted text in one operation.
  Per-byte edits can leave an incomplete UTF-8 character if the host fails
  to reserve native byte ranges. A local insertion position keeps skipped
  rows out of the selection at the first edit and after a failed paste.
  Check embedded NULs, blank rows, padding and Undo with
  `original_editing_keys`, `original_clipboard_shapes`
  and `native_byte_allocation_failures` on upgrades.
- `Selection::RemoveDuplicates` transfers the primary selection to the
  surviving caret when the two coincide. Check nonadjacent selection
  indices with `original_navigation_bindings` and `indentation_options`.
- `Editor::DelCharBack` processes stream carets from right to left so
  earlier edits cannot shift a later tab stop. It records virtual moves
  before any deletion clears their columns and applies them at surviving
  line ends, including rebuilt blank indentation. `Document::PlanBackSpace`
  uses the host's display column to choose the edit. The editor checks the
  entire indentation or space run for protected styles before writing.
  Rectangular deletion uses the same plan to prevent CR/LF joins. Check
  `indentation_options` and `original_delete_menu_1033` on upgrades.
- `Document::SetLineIndentation` writes new indentation before deleting the
  old prefix when that prefix fills the entire document. Clearing the buffer
  would reset the only row's bookmarks. Check Tab, BackTab, line indentation
  and virtual columns with `indentation_options` and
  `native_undo_selection_command_boundary` on upgrades.
- `Editor::Indent` extends the indentation when several Tab replacements
  reach the same prefix. The host processes these ranges in document order
  so a later stop retains the earlier caret even with literal tabs enabled.
  BackTab uses the host's column queries. A virtual
  caret follows the new line end when another caret rewrites the indentation,
  so the same row is dedented only once. Check short rectangular rows, blank
  lines and retained GBK pairs with `indentation_options` on upgrades.
- `Editor::RealizeVirtualSpace` appends spaces after protected indentation.
  The wx host's `Core::InsertCharacter` groups padding with keyboard and IME
  input. Both `DelCharBack` and the host's multi-caret word shortcut call
  `SelectionRange::BackSpaceVirtual` to move both endpoints together. Check
  `original_editing_keys` and `original_delete_menu_1033` on upgrades.
- `Editor::PositionFromLineX` is virtual so rectangle paste can advance
  past a retained DBCS pair before inserting the next row. Check this
  projection with `live_position_selection_status` on upgrades.
- `Editor::Clear`, `DelCharBack` and overtype in `InsertCharacter` call
  `Core::DeleteCharacterAt`. The host deletes one character from a retained
  ANSI range and returns its start for overtype. A protected character
  returns `Sci::invalidPosition` so overtype also skips insertion at that
  caret. Ordinary text still uses
  `Document::DelChar` or `DelCharBack`. Check `original_delete_menu_1033`,
  `original_auto_insertion` and `native_undo_selection_command_boundary`
  when updating these calls.
- `Platform.h`: permit the wx clip operation to propagate allocation failure to
  the host recovery boundary. Other platform signatures retain their original
  exception contract.
- `Debugging.h`: declare the wx host's aborting `Platform::Assert` as `[[noreturn]]`
  at its first declaration. The `__WX__` condition preserves the original Windows
  assertion dialog's returning Ignore/Retry paths and non-trace implementation.
- `ScintillaTypes.h` and `Document.cxx` expose Boost's `match_not_bol` for
  a single forward search after a replacement exposes a line start. Check that
  `FindOption::RegexNotBol` still has a free bit when updating the core. The
  option is internal to the replacement loop and never saved in settings.
- `Document.h` and `Document.cxx`: use wx conversion in place of the Windows conversion function
  on Linux, and pass native 32-bit `wchar_t` characters to the vendored regex
  matcher. The replacement formatter can report source and output offsets for
  each expanded backreference so the host can preserve native bytes. The adapter
  currently exposes UTF-8 only. Regex matching otherwise
  retains the pinned target-local context and original backward line search;
  the former document-base and application forward-scan adaptations were removed
  for issue #76. See [the original regex behavior record](../docs/observations/original-regex-README.md).
- Vendored Boost regex traits: preserve the original matcher and formatter, use
  the existing Windows traits on Windows, and derive Linux wide-character traits
  from the same masks using `std::locale`.
- `Document.cxx` restores the modification counter when an edit watcher
  rejects a transaction. `SplitVector.h` publishes the new gap only after
  allocation succeeds and returns a valid empty buffer. Check
  `native_byte_allocation_failures` on Windows and
  `native_surface_initialization_failures` on all platforms.
- `Editor.cxx` leaves the active view intact when creating detached documents
  and returns the `ILoader` interface for a loader. Check
  `original_occurrence_marking` when updating these messages.

The build uses the original `LexerModule.cxx` registry. The linked lexer
sources are listed in [Targets.cmake](../cmake/Targets.cmake).

The C/C++ lexer is the unmodified `scintilla/lexers/LexCPP.cxx` in this same
archive. `src/syntax/generated/cpp_scheme_data.h` contains its 13 lexer-consumed keyword lists and
the expanded style groups from `src/EditLexers/stlCPP.cpp` at the same pinned
commit. Completion-only lists 13–15 are excluded. The upstream NoAutoComp
attributes on lists 2, 3, 11 and 12 do not reach the lexer; no consumed list has
PreSorted or MakeLower attributes. C/C++ uses the upstream `lexer.lang=0` dialect.
Application-only lexer attributes (completion, indentation and encoding defaults)
are not imported. Existing document and native font settings remain in effect.

Regenerate the checked-in data offline with
`python tools/schemes/update_schemes.py --source /path/to/notepad4 --schemes CPP`. The command reads
the pinned Git object without changing the source checkout and records the
original file's SHA-256 in the generated header. Builds use that checked-in
header and the verified source archive, so no additional download is needed.
The selected data carries the original BSD 3-Clause attribution in
`licenses/Notepad4.txt`.

JSON uses the unmodified `scintilla/lexers/LexJSON.cxx` from that archive.
`src/syntax/generated/json_scheme_data.h` contains the keyword list and expanded default style
groups from pinned `src/EditLexers/stlJSON.cpp`, including the list's
`KeywordAttr_PreSorted` attribute. Regenerate it offline with
`python tools/schemes/update_schemes.py --source /path/to/notepad4 --schemes JSON`; the header
records the source SHA-256 and uses the same license notice. JSON selects only
`.json` automatically. The lexer also colors JSON5 constructs; no parser or
schema validation is added, and document indentation/encoding defaults stay in
effect.

The wx surface and portability primitives reuse and adapt the exercised code in
the separate prototype (`codex/prototype-original-core`, `2f44bb9`). The formal
app, control boundary, build preparation and GUI tests were written on the
main-based implementation branch. The prototype app, file/encoding/search probes,
input/IME host and measurement code are not merged into this host.

The platform adapter currently implements basic LTR rendering, native window
invalidation and font metrics. Complex shaping, completion/calltip/popup UI,
accessibility, drag-and-drop, full DPI behavior and input/IME are not established
by this slice. Unused abstract platform operations remain minimal adapters until
their ticket needs the behavior.

## Windows DirectWrite renderer

Windows builds also run tools/prepare_directwrite.py against this same verified
prepared source. The generated directwrite/original_directwrite.inc retains
the original SurfaceD2D.cxx copyright and license notice. Preparation removes
final from SurfaceD2D so the wx host can adapt native initialization, and
omits the original Font/Surface allocation entry points supplied by the wx host.
Native factory loading, font formats, Unicode byte-position mapping, shaping,
drawing and compatible pixmap algorithms remain the pinned original code.

The production adapter selects GDI or DirectWrite per editor through the public
SetTechnology/GetTechnology messages. DirectWrite HWND targets are retained
across paints and discarded with compatible graphics on a technology switch or
target loss. The normal Windows runtime always includes both backends; Linux
continues its Pango/Cairo implementation. Prototype collectors, diagnostic caps
and native-message transports are not part of these targets.

The native_directwrite_original_metrics_and_raster test retains the original
numeric, four-worker/64-iteration and exact direct/buffered raster comparisons.
The native_directwrite_original_resize_viewport test freezes thirteen observations
from the unmodified pinned application in the retained
original-directwrite-comparison-2026-11-14/measure-02/results.json evidence.
It uses the same complete TOML fixture and physical font/viewport scene through
the real editor commands. Existing caret, completion, insertion and both
80-resize-loop checks also run with the selected DirectWrite renderer.
