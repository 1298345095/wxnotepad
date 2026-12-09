# Code structure and evolution plan

Status: implemented structure, with future extensions identified separately.
The restructuring follows the proposal committed at `6cd13eb`. Validation is
recorded in [the restructuring report](observations/architecture-refactor.md).
The subsequent ownership changes are recorded in the
[responsibility refactor](observations/responsibility-refactor.md).

The original-core + wxWidgets design is retained. Search semantics, document
transitions and language definitions now live in their respective modules.
`EditorFrame` composes them and presents native UI; it does not implement the
search algorithm or own the document's language choice.

## Current structure

| Location | Current responsibility | Assessment |
| --- | --- | --- |
| `src/app/main.cpp`, `startup_options.*`, `process_observer.*` | Application startup, command-line parsing and the opt-in process observation protocol | Observation uses the actual application's commands and exists only when requested. |
| `src/app/editor_frame.*`, `editor_frame_*commands.cpp`, `editor_frame_shortcuts.cpp`, `command_ids.h` | Window composition, feature-grouped menu bindings, keyboard dispatch, file-command coordination and title/status | Command identities remain shared by menus, toolbar and status actions. Each command group includes its own dependencies; native dialog construction lives under `app/dialogs`. |
| `src/app/dialogs/*` | Native file choices, settings prompts, search feedback and modeless search UI | Dialogs collect choices; the frame commits document/settings decisions at the existing points. |
| `src/app/editor_printing.h`, `editor_printing.cpp`, `editor_print_job.cpp`, `app/dialogs/print_page_setup_dialog.*` | Printing entry points, printer configuration, print jobs and Page Setup | Print and Page Setup share one public printing header. The Page Setup dialog owns its preview and margin-display interpretation; preview drawing retains its existing test interface. |
| `src/document/document_session.*` | Path, encoding/BOM, save/load decisions, save point and language choice | The session controls operation ordering and commits document identity after successful operations. |
| `src/document/document_file.*`, `backup_file.*`, `backup_schedule.*` | Safe-write transactions, file permissions/timestamps and backups | A save transaction owns its temporary sibling. The backup schedule owns the timer, revision tracking and rotation. The backup writer owns naming, exclusive writes and fallback. |
| `src/app/word_wrap_state.*` | Window wrapping preference, live file overrides, wrap symbols and accepted dialog choices | The frame delegates transitions and persistence capture; the dialog edits a focused `WordWrapOptions` value. |
| `src/document/encoding/*` | Whole-document conversion and individual codecs | `document_codec.*` decodes input and reports output bytes and conversion loss. The session owns loss confirmation and file writes. |
| `src/settings/original_settings.h`, `settings_store.*`, `ini_document.*`, `indentation_io.*`, `word_completion_io.*`, `search_settings.*`, `style_profile_io.*` | Original defaults, settings lifecycle, per-file INI persistence and settings format modules | `SettingsStore` owns file identity and saved snapshots. Indentation and word completion each own their INI read/write rules. `StyleProfileIO` owns style parsing, delta serialization and import/export; `IniDocument` owns the line-preserving representation. |
| `src/search/search_session.*` | Find/replace, match validity, zero-width progress, fold reveal and history grouping | The interface declares requests, options and structured outcomes together; it creates no widgets. |
| `src/syntax/*`, `src/syntax/generated/*` | Static catalog, automatic detection, lexer/style installation and generated data | `syntax_detection.*` applies filename/content precedence through the catalog interface. Menus and installation read the same catalog. Compiled lexer sources/registration remain explicit build inputs. |
| `src/syntax/scheme_favorites.*` | Original favorite-scheme configuration parsing and serialization | Detection, dialogs and native file filters share stable original identities, unavailable slots and the original capacity limits. The chooser supplies the edited order. |
| `src/editor/editor_control.*`, `editor_core.*` | wx window lifetime/event binding and its private original-core adapter | The private nested core owns native input, selection/scrolling, IME, notifications and fold repair. `typing_assistance.*` owns automatic-input policy and completion state; editing-command implementations remain separate. |
| `src/editor/word_completion.cpp`, `completion_keywords.*`, `completion_candidates.*` | Live completion context, language keyword policy and the completion candidate set | The collector reads the editor and scans document words. The keyword module selects ordinary, embedded-language and special-prefix word lists from explicit syntax/context inputs. The candidate module owns matching, deduplication, ordering, prefix fallback and serialization behind the same interface used by its contract tests. |
| `src/editor/comment_commands.*` | Comment-command availability, live syntax context and line/block dispatch | The module applies language rules and Assembly marker preferences before calling the existing editing operations. The frame supplies the document language and focused options, and presents rectangular-selection feedback. |
| `src/editor/go_to_location.*` | Original line, column and byte-position parsing and navigation | Separate from the host's keyboard-navigation mapping. |
| `src/editor/whitespace_commands.cpp`, `line_reflow.cpp`, `tab_conversion.cpp`, `strip_characters.cpp`, `pad_spaces.cpp`, `enclose_selection.cpp`, `line_comments.cpp`, `block_comments.cpp`, `align_lines.cpp` | Original text transformations behind public editor commands | Whitespace cleanup and physical line reflow are grouped by feature. Each operation preserves its original scope, rectangle, replacement and history rules through the live core. |
| `src/editor/platform/*` | Original platform interface, rendering/fonts/windows and portability primitives | Tightly coupled to the pinned core, behind the editor host. |
| `src/editor/platform/clipboard.*` | Native clipboard formats, transport and publication ownership | The host retains selection, paste shape and undo behavior. Native reads query live line-copy eligibility at the original platform-specific point. |
| `src/editor/platform/windows_ime.cpp` | Windows IMM composition and native caret geometry | The private core uses original tentative-input and IME-result operations; inline composition uses the normal text layout. |
| `src/editor/platform/gtk_drag_drop.*` | GTK drag/drop signals, asynchronous native transfer and ownership | The core retains selection, insertion/deletion, undo grouping and copy/move decisions. |
| `patches/`, `tools/build.py`, `tools/update_*_scheme.py` | Pinned source preparation, portability patch, reproducible lexer data | Keep the offline path, revision/hash checks and selective upstream reuse. |
| `.github/scripts/ci.py` bundling module | Development build output and matching symbol evidence from a configured native build | CI, packaged-localization checks and native fixtures use the same interface with explicit build inputs and output locations. |
| `tests/`, `tools/clipboard_*`, `tools/resources.py` | Real editor, native UI, disk-byte and independent-process checks | Existing native regressions remain. `feature_sessions.cpp` exercises the extracted interfaces without linking the app shell. |

The former `editor_control` application library is split into `editor_runtime`,
`editor_features` and `app_shell`. `notepad4_core` is an object target incorporated
into the runtime archive. The port uses wx facilities; the core is not a
toolkit-independent engine in this build.

Two useful properties already hold:

- The original core owns live UTF-8 text, history, the save point, selections,
  styling and fold state. There is no second wx text model.
- File operations return explicit success/cancellation/failure. Decoding happens
  before document replacement; disk writes finish before path/save-point updates.

`EditorControl::Send()` has a short C++ signature but a large interface: callers
must understand message ordering, byte positions, temporary-buffer lifetime,
regex capture validity and undo grouping. The goal is to concentrate those
protocols in feature implementations, rather than wrap every message individually.

## Module arrangement

Arrows below denote calls/dependencies, not copies of document state. Document
mutations, editor commands and wx GUI operations remain on the GUI thread. The
original core's parallel layout workers use native-only text measurement behind
`platform/text_measurement.h`: immutable font snapshots are captured on the GUI
thread, and separate GDI or Pango/Cairo resources protect mutable measurement
state. Workers never select fonts into a drawing wxDC or change wxFont references.
The core retains its original hardware concurrency and joins layout workers
before graphics or fonts are replaced.

```mermaid
flowchart TD
    App[App startup and observation] --> UI[EditorFrame and native dialogs]
    UI --> Document[DocumentSession]
    UI --> Search[SearchSession]
    UI --> Editor[EditorControl]
    Document --> Syntax[Syntax catalog and scheme installation]
    Document --> Files[File I/O and codecs]
    Document --> Editor
    Search --> Editor
    Syntax --> Editor
    Editor --> Runtime[Original core with wx platform implementation]
```

The frame remains the composition point. A separate all-purpose application
controller would mostly relocate its current responsibilities. Native menu
bindings can stay in the frame once feature algorithms and dialog construction
have their own modules.

Commands shared by menus, toolbar buttons and status fields use wx stock IDs or
the small `AppCommand` catalog. The toolbar maps the original persisted button
identities to these command IDs, then reads the actual menu item's label, help,
kind and state. Status actions dispatch the same IDs; the scheme popup finds its
owning menu through the scheme command. Menu captions, accelerators and top-level
ordering can therefore change without changing action routing.

Indentation guides use the syntax catalog's original look-forward metadata and
the pinned core's guide drawing. `syntax_scheme.cpp` installs the original
guide/edge default colors while preserving the native font. The live editor
edge column holds the current file's long-line boundary; Long Line Settings
updates it and the global preference together. Column Wrap reads that boundary
until its separate accepted-value recall is set. Both numeric dialogs reuse
the original unsigned decimal conversion in `app/dialogs/column_input.h` and
retain their distinct bounds. The frame applies imported preferences and file
variables at the existing startup, New, Open and save lifecycle points.

The enclosure and Modify Lines dialogs apply editor commands during their native
OK handlers, preserving the original ordering where rectangle feedback appears
while the custom dialog remains open. Recalled text and the Modify Lines
Skip Empty Lines choice belong to the frame. Modify Lines keeps its original
numbered-prefix/suffix parser and line/selection accounting in
`src/editor/modify_lines.cpp`.

The alignment dialog commits its radio choice on OK and closes before the frame
applies `EditorControl::AlignLines`. The frame retains the accepted mode, initially
Left. The editor preserves the original UTF-16 word lengths, 1024-column rejection
and selection repair; the frame presents rectangular-selection and long-line feedback.

Current source layout:

```text
src/
  app/
    main.cpp
    editor_frame.{h,cpp}
    editor_frame_commands.cpp
    process_observer.{h,cpp}
    windows.rc
    dialogs/
      document_dialogs.{h,cpp}
      feedback_dialog.{h,cpp}
      find_replace_dialog.{h,cpp}
      go_to_line_dialog.{h,cpp}
      tab_settings_dialog.{h,cpp}
  document/
    document_session.{h,cpp}
    encoding/
      gbk_codec.{h,cpp}
      utf16_codec.{h,cpp}
  search/
    search_session.{h,cpp}
  syntax/
    syntax_catalog.{h,cpp}
    syntax_scheme.{h,cpp}
    generated/
      cpp_scheme_data.h
      python_scheme_data.h
      json_scheme_data.h
  editor/
    editor_control.{h,cpp}
    editor_core.{h,cpp}         # private nested core implementation
    go_to_location.{h,cpp}
    platform/
      clipboard.{h,cpp}
      gtk_drag_drop.{h,cpp}
      wx_platform.cpp
      core_headers.h
      conversion_port.h
      intrinsics_port.h
      parallel_port.h
patches/                        # pinned core changes and source provenance
tools/                          # build, generation and measurement entry points
tests/                          # gradual organization by tested behavior
```

Directories describe responsibility, not one abstract base class or library per
directory. `DocumentSession` coordinates saves while `document_file.*` owns their
filesystem transaction and `backup_file.*` owns backup publication. Clipboard
transport, publication ownership and GTK drag/drop transfers live in private
platform modules. Native IME and editing-side drag/drop decisions remain in the
host's private core adapter.

## State ownership and lifetime

| State | Owner | Lifetime/rule |
| --- | --- | --- |
| Text, undo/redo, dirty/save point, EOL insertion, selection, fold visibility | Original core | One core document per existing editor window; read state through the editor. |
| Path, disk encoding, BOM, automatic/manual language choice | `DocumentSession` | Current document. New/different-path Open reset to Automatic; same-path reopen retains the choice and effective scheme. Successful first Save/Save As apply the semantic selected file type; ordinary Save retains the choice. |
| Effective language | Session override or the automatic result selected through the syntax catalog | Automatic selection reads the path and original first-line prefix on different-path Open, explicit Automatic and filename-based Save As. It remains stable during edits and same-path reopen. The UI reads the session. |
| Find query, replacement, options and wrap preference | `SearchSession` | Existing window/application session; survive New/Open as they do today. The dialog edits this state rather than owning the only copy. |
| Regex captures | Original core | Each replacement re-runs the original matcher at the current selection to refresh captures before using them. |
| Fonts, rendered geometry, native handles, clipboard publication lifetime | Editor/platform implementation | Editor/window or native ownership lifetime. Presentation uses the same layout geometry as input and hit testing. |
| Dialog visibility/focus, menu widgets, status text | App/UI | Presentation state; never authoritative text or dirty state. |

wx parent-child ownership continues to own windows. Sessions borrow the editor;
their callbacks must be disconnected before the referenced window is destroyed.
Extracted observers stop their timer on frame destruction, preserving today's
lifecycle. Future tabs or multiple views would need a separate ownership decision;
the current structure retains the one-document window.

## Feature interfaces

### SearchSession and FindReplaceDialog

`SearchSession` contains Find, ReplaceOne and ReplaceAll, extracted from
`editor_frame.cpp`. It operates on the real
`EditorControl`, uses the original matcher/formatter and returns structured
outcomes. It does not create widgets or set status-bar strings.

The interface has a small set of operations:

| Operation | Caller supplies | Caller receives |
| --- | --- | --- |
| Configure search | Query, replacement, options, wrap setting | Updated session; relevant match state invalidated |
| Find | Direction and optional extended selection | Found/no match/invalid pattern/empty query/cancelled, matched byte range and wrap status |
| Find all | Current configured search and bookmark option | Whole-document match count or error; original occurrence indicators and optional line bookmarks |
| Select all matches | Current configured search and bookmark option | Match count or error; actual original-compatible multiselections |
| Replace one | Current configured search | Whether a replacement occurred and the following search outcome |
| Replace all | Current configured search | Replacement count, whether bytes changed, or an error |
| Replace in selection | Current configured search and live editor selection | Replacement count, whether bytes changed, or an error/rectangular-selection outcome |

Replace One and batch replacement share the same target-replacement evaluator.
A deferred undo scope starts at the first byte-changing replacement and ends
before selection-end repair, including error returns. Match progression remains
in the existing operation-specific loops. Find All retains its original
240-range cache with named start/length pairs; range painting and bookmark
coverage are a private operation.

The module performs match selection and fold reveal as part of Find. Callers
should not repeat the sequence of setting core targets, validating a match,
expanding folds and scrolling the caret. Byte offsets remain UTF-8 offsets; GUI
string indices do not become document positions.

The frame supplies the native wrap-confirmation callback. The session invokes it
only after the original directional boundary conditions are met; Cancel retains
the selection/view and returns a distinct outcome without not-found feedback.
Extended-selection searches never wrap. The frame owns native not-found messages
and the original suppression choices; `SettingsStore` reads and immediately writes
their `[Suppressed Messages]` fields.

Find All uses the original forward matcher and `EditMarkAll` count/progress rules.
Its indicator/count state is tied to the editor document revision and cleared on
query/options changes or edits. Find All bookmarks survive ordinary mark
invalidation and are replaced by the next Find All request. Document replacement
also clears bookmarks, including transitions between two empty documents.

Select All uses this same incremental scan in selection mode. It keeps individual
nonempty match ranges instead of aggregating adjacent indicator ranges and uses
the original first-batch and main-selection rules. Empty matches still contribute
to the original count/progress rules. The scan owns selection generation; callers
do not repeat the search or copy document text into another matching model.

Regex search uses the pinned target-local context and backward line-by-line
path. Find resumes directly at the selection endpoint, including an empty match.
Replace revalidates captures from selection start to document end; Replace All
uses the original EOF and pattern-leading `^` progress rules. Preserve
full-document replacement, no-op history semantics and one undo group for a
text-changing Replace All. The [regex behavior record](observations/original-regex-README.md)
explains the restored original expectations.
Replace in Selection shares that loop and its matcher/formatter. It searches from
the original stream selection start to document end, rejects the first match
whose end crosses the live selection end, and retains the original core's endpoint
adjustments plus final replacement-end repair. Its structured rectangular-selection
outcome is presented as a native warning by the dialog.

`FindReplaceDialog` owns its widgets and forwards requests to this same session.
F3, Shift+F3, menu items and dialog buttons share the operations. The frame formats
outcomes for the status bar and presents search feedback; the dialog formats replacement counts. Do not build
a second search engine or copy the document into a searchable application model.

History selectors share the session's find/replacement MRUs while the text controls
retain full-length query input. Clearing a list goes through the session and a
frame-supplied persistence callback. Close-after-action preferences are carried in
the request and serialized through the existing search-settings mapping; the dialog
performs the original close/focus transition before dispatching the shared action.

The submitted matcher and immediate Boost preference are separate request fields,
matching the two original INI identities. Search flags select the pinned core's
actual Boost/POSIX paths; the session keeps replacement formatting and progress
with that selected engine. Forward DotAll can span lines; the original backward
regex path remains line bounded.

`find_replace_appearance.cpp` owns the dialog's font, blur opacity and geometry
lifecycle. Main-window and search-dialog opacity share the native implementation
in `window_transparency.*` while retaining independent preferences. The frame
supplies the settings/history callbacks and captures pending width at exit;
`SettingsStore` merges dialog fields into the selected resolution record without
replacing the main-window fields.

### DocumentSession as the document transition owner

Keep existing `OpenResult`/`SaveResult` meanings and the existing prompt callbacks.
Native choosers, overwrite confirmation and Save/Discard/Cancel presentation stay
in the app. File reads, decoding, save decisions and save-point transitions stay
in the session. `DocumentFiles::SaveTransaction` prepares a temporary sibling,
writes and replaces the destination, restores original timestamps when selected,
and cleans up uncommitted files. The session chooses when to prepare: Save Copy
creates its destination first, while save cleanup and Original-time saves check
write access before modifying editor text. `Prepare` and `Commit` receive the
destination at their existing decision points, retaining path changes during
modal encoding confirmation. Real temporary files exercise this interface in
`feature_session_contracts`.

The private `ReadDocument` operation returns a complete decoded candidate or a
read/decode error. `DocumentSession::Load` accepts a `DocumentLoad::Intent` and
owns the discard/save decision, any necessary re-read, document replacement and
loaded-settings callback. The intents expose the actual loading operations:

| Intent | Session-owned loading rules |
| --- | --- |
| `Open` | Read the chosen source, then ask the replacement decision. Re-read the same captured source if the document was modified before the decision and is clean afterwards. |
| `Reload` | Capture the current path and use the full current encoding as a weak detection hint. |
| `ReloadWithEncoding` | Capture the current path and decode using the selected source codec. The app has already completed its discard warning and picker. |
| `ReloadAsUtf8` | Capture the current path and view, ask the save/discard decision, then read using UTF-8. |
| `ReloadQuickEncoding` | Use the same quick reload decision and view rules with a native ANSI/OEM source or the configured default source. The resolver separates native format identity from the codec and determines BOM identity from the file. |

An omitted decision means replacement is already approved. A cancelled source
selection or a reload of an untitled document returns `Cancelled` without asking
for a decision. `Open` source decoding is a choice between automatic detection,
an explicit codec and a codec with native ANSI/OEM identity. The latter preserves
its native identity; the file's detection result supplies the BOM. Ordinary
explicit codecs continue to retain the detector's native flags, including its
large-file fallback. Callers cannot combine strong and weak choices or select an
independent decision timing. The private loading plan resolves those details once.

The supplied path is compared before normalization to decide whether to retain
the current language, view and read-only state. A modal decision can change the
live document: the target path and view remain the captured values, the language
remains live, and a repeated read uses the current detection preferences. Failed
or cancelled loading keeps changes already made by the decision callback.
A separate reload-view value
captures and restores the original selection/scroll protocol after indentation
has been applied. Re-reading releases the first candidate's text before another
whole-file read. Encoding preference, empty-file, ASCII and legacy-candidate
selection are named private operations; their original priority remains explicit
in `DetectEncoding`.

The frame passes the same intent into the session and derives successful
reset-on-new-file monitoring from the `Open` alternative. This keeps a same-path
Open distinct from Reload: both can preserve the document view, while only Open
resets monitoring when configured. The frame still owns native dialogs, recent
files, mixed-EOL confirmation and UI updates. Restart continues to apply any
post-load current-encoding selection after this frame work; its source-decoding
choice is part of the Open intent.

The document-load contracts in `feature_session_contracts` test this interface
with a real editor and temporary files, using the existing session-test host
independently of the application shell. The existing reopen, recoding,
watcher and restart fixtures retain coverage of native adapters and their ordering.

The document-local language choice belongs to the session. It exposes a
language selection operation and read-only effective-language/override state.
Successful New and different-path Open reset to Automatic; reopening the current supplied path retains the effective scheme and document language choice. First Save and Save As carry a semantic
`SaveFileType`: a specific `SyntaxLanguage` forces that document language, while
`SaveType::AllFiles` clears the override and classifies the resulting filename.
Path-only calls default to `SaveType::CurrentScheme`, resolving the effective
current language. An untitled document with default/current/selected Plain Text
uses Automatic filename classification, even after manually selecting Plain Text.
Named documents have no such exception. The frame builds catalog filters with the
current scheme first (including its current extension), other schemes deduplicated,
and All Files last; it initially selects the current type and translates the native
filter index before calling the session. Native indices never enter the session.
The same rules apply to identical paths/extensions. Ordinary Save retains the current choice
and fold/view state. Failed or cancelled operations retain the previous choice.
Syntax installation itself remains in the syntax module.

The resulting operation sequence is explicit:

1. **Open:** choose path; read/decode candidate; obtain the existing discard/save
   decision; re-read if saving changed the source; replace the document; commit
   metadata and language; invalidate old search matches; update UI.
2. **Save As:** choose destination and semantic file type; obtain any encoding-loss decision; complete
   disk replacement; retain editor text/history, commit file metadata and
   save point; apply the selected type or filename exception and install any changed
   language; update menu/status. First Save follows the same rule. Cancellation or
   write failure commits neither path nor type and cannot leak a pending selection.
3. **Choose language:** update the document choice and install its effective
   scheme; preserve bytes, selection, encoding and edit history.
4. **Choose encoding:** the session decides whether an ANSI identity change
   needs confirmation from live text and Undo/Redo history, invokes the supplied
   decision at most once, then applies the choice using the current document.
   The frame presents the semantic warning and retains the original MsgConv1/2
   suppression behavior. An omitted decision retains noninteractive selection
   for restart restoration and existing direct session callers.

`SelectEncoding` returns whether this invocation changes the current encoding.
Its decision callback can run a modal event loop. After acceptance the session
checks the current identity again and re-reads conversion state, including the
text length; callback changes remain in place on cancellation. It continues
with the requested choice after document changes, preserving the existing modal
ordering. The frame refreshes its UI after a changed selection or an accepted
decision, including when the callback has already selected the requested identity.
`feature_session_contracts` exercises these decisions and transitions through the
same interface without linking the application shell. The existing current-encoding
and suppression fixtures exercise the real native dialog adapter.

Search commands read the current core document and selection on every request;
Open/New need no application match-confirmation state. Search algorithms and
language transition rules remain outside the frame.

### Static syntax catalog

A descriptor for each delivered language provides its ID/name, extension set,
lexer ID, consumed keyword lists and attributes, lexer properties, style data and
fold capability. Comment delimiters and the original inclusive comment-style
marker live in the same descriptor. Block-comment removal reads current styles
and searches original inner delimiters; insertion reuses selection enclosure.
Iterate these descriptors for the Scheme menu, extension
selection and scheme installation. Keep Automatic as a session choice, distinct
from Plain Text, which is an actual scheme.

Keep the table and generated data static. Preserve per-list attributes, grouped
style IDs and language-specific properties; their differences are meaningful.
The catalog should use the existing pinned sources and generation helpers.
Completion-only lists remain a separate future input.

Shell Script compiles the pinned `LexBash.cxx`. `update_bash_scheme.py` imports
the two consumed keyword lists and style groups from `stlBash.cpp`; completion-only
variables are omitted. Bash, C Shell and m4 share these data and the original
`Shell Script` settings section, and install `lexer.lang` values 0, 1 and 2.
Dialect properties, comments and shebangs live in the existing static descriptors.
The document session applies the original UTF-8/LF shell defaults only to empty
documents with zero Undo actions at language/load/save transitions, retaining BOMs.

The build still needs an explicit delivered-lexer source list and upstream lexer
registration. Document those together and verify agreement when adding a language;
runtime metadata alone cannot change what is compiled. A plugin loader or a new
code-generation framework is not needed for this catalog.

### Automatic typing and wrapping state

`TypingAssistance` owns automatic indentation, paired-character insertion, tag
closure and completion notification policy, together with the completion callback,
settings, current candidate state and language styles. The private Core records
notification changes first, forwards typing notifications, then performs its
ordinary UI notification. Completion acceptance still consumes its notification.
The existing Core exception handler covers these calls. Typing state is constructed
before Core and destroyed after it, so shutdown notifications see live state.

`WordWrapState` separates the window preference from a file's `truncate-lines`
override. Before a document transition it remembers the live preference only
when the old file has no override. A successful load applies the new file's
optional value; New restores the window preference. Capturing settings while a
file override is active retains the window preference. Explicit toggles and
accepted wrap choices update that preference. The editor continues to own the
preferred nonzero wrap mode and layout. The native dialog edits only
`WordWrapOptions`; Cancel leaves both live state and persisted values intact.

### Completion candidates

`CompletionCandidates` is an in-process module behind the word-completion
collector. Construction establishes its root and case policy. Keyword lists and
document words enter through semantic operations; the collector reads the root,
candidate count and whether a completion is useful, then serializes the ordered
list for the existing native popup.

The AA tree, cached sort keys, insertion path, arena growth and serialized byte
count remain private implementation details. Prefix fallback is an operation on
an empty candidate set, so the caller cannot change the ordering context of an
existing tree. The root borrows the collector's live text buffer; that buffer
outlives the candidate set. Short prefix matching reads only the supplied bytes
and requires no extra padding from callers.

This seam uses one concrete implementation and needs no adapter. Its locality
keeps keyword tokenization, qualified subwords, case-sensitive deduplication and
the original candidate order together. Its leverage is shared by the collector
and direct contract tests: both cross the same interface, without including a
production `.cpp` file or inspecting tree/storage fields.

The direct candidate contract checks exact serialized candidates and recovery
after allocation failure. The existing native completion fixture retains its
seven targeted failure points, typed-character/Undo/Redo assertions and popup
recovery. Native failures are targeted before popup construction; a general
allocation sweep through toolkit callbacks would exercise unrelated `noexcept`
code. Candidate-only allocation sweeps stay within the in-process module.

## Where later features belong

| Future work | Appropriate home and design direction |
| --- | --- |
| More languages | Add a catalog descriptor, pinned data/provenance, compiled lexer/registration and representative behavior checks. Keep window code unchanged. |
| Editing commands such as indentation, line transforms, case conversion | Add cohesive operations near the editor features; reuse original core/Notepad4 routines where suitable. Menus invoke operations that own selection and undo semantics. |
| Settings and Notepad4 import | `settings/settings_store.*` owns original INI discovery and the shared load/save lifecycle. The first slice applies Line Numbers, Word Wrap and Show Whitespace; later fields extend this store and apply through their responsible modules. Complete import and appearance migration remain future work. |
| Themes and configurable fonts | Separate lexer selection from appearance application. One appearance operation should update text styles, selection/caret/fold colors and font-dependent geometry consistently. Keep point-size and DPI behavior established by the existing tests. |
| Completion and calltips | Use original completion/word data selectively. Complete and test the native popup/list/calltip implementation before exposing the feature; current platform stubs are not a finished capability. |
| Large-file behavior | Make a measured load/styling decision in the document-opening flow, then apply it through syntax/editor operations. Keep the user's language choice distinct from any reduced-styling mode. |
| File association, external changes and shell integration | Add narrowly scoped native implementations when needed. Keep their policy and UI out of the core/platform drawing code. |

Settings load once before frame creation from the original `Notepad4.ini`, using
the original Windows installed/portable discovery and a documented Linux native
directory mapping. A missing file can be seeded by `Notepad4.ini-default`; missing
fields use original built-in defaults. Save Settings Now and Save Settings On
Exit share this lifecycle and preserve unrelated fields. See
[the limited settings slice](settings.md) for names and platform mapping.

`IniDocument` owns one configuration path and its parsed lines, including the
original scalar/history parsing and UTF-16LE/BOM/CRLF save format.
`SettingsStore` keeps its primary document for ordinary preferences and history.
Theme loading, import, export and dark-profile saving use separate local
documents; style readers and writers receive the intended document explicitly.
The main configuration retains its identity and pending edits throughout those
operations. Default-value handling, unknown fields and the existing settings
save decisions stay with their established owners.

Stream-text drag/drop uses the existing native text transfer protocols: wx/OLE
on Windows and GTK text targets on Linux. The pinned original core owns drag
thresholds, insertion feedback and scrolling, self-drop rules, EOL conversion,
source position adjustment and undo grouping. An external source deletion commits
only after the native transfer reports a completed move. The GTK host keeps its
source alive through native completion rather than wxGTK's early pointer-event
exit, and records the operation at drop time before later modifier changes.

Additional payloads remain an explicit follow-up: rectangular/line selection tags,
files, shell objects and application-specific formats are not migrated by the
stream-text slice. Linux IME also remains deferred.

Color CallTips use Scintilla's dwell, CallTip layout, painting and click
notification. The wx popup shares the editor's nonactivating window behavior
with completion and paints directly into the popup's native device context at
its current scale. The editor owns color scanning and replacement, and the
application frame owns the View command and settings lifecycle.

`WxSurface::Layout` still returns null and original-core popup-menu methods
are stubs. Future work should complete the relevant existing interface instead
of inferring support from the compiled core.

## Portability, build and lightweight constraints

Keep `Scintilla::Internal` implementation knowledge inside the editor port. The
existing GBK codec's private use of upstream `UniConversion.h` is a narrow utility
dependency worth retaining; do not replace proven Unicode code merely to draw a
cleaner diagram. Core public messages/types remain available to feature modules
and tests. Native IME and GTK clipboard helpers can be extracted behind small
private functions with their current lifetime and reentrancy behavior intact.

The build uses three static targets:

- **Editor runtime:** original core plus wx host/platform implementation.
- **Editor features:** document, codecs, search and syntax.
- **App shell:** frame/dialogs/observation, shared by the executable and native UI tests.

`notepad4_core` supplies object files and compile requirements to `editor_runtime`.
Core and host/platform symbols share the runtime archive, avoiding a static
archive link-order cycle. `editor_features` depends on that runtime; `app_shell`
depends on features. The direct feature test links only features/runtime. Existing
native UI tests link the shell. Source preparation still uses `tools/build.py`.

Keep wx types where useful; a toolkit-free rewrite of every session value is not
needed. Use concrete modules and functions for the current in-process code.
Introduce a substitutable interface only for a real variation with actual callers
or tests. No service container, generic event bus, universal command framework or
duplicate text/undo model is required by the current feature set.

The [phase 3 measurements](observations/syntax-README.md) observed approximately
106 MiB additional RSS for a 100 MiB C++ file when styling was enabled. Directory
and class extraction will not remove that cost. The original style buffer scales
with document bytes; opening/saving also uses whole-file temporary buffers today.
Keep temporary I/O buffers short-lived and avoid additional persistent copies.
Measure a large-file styling policy separately before choosing a threshold, a
streaming design or an upstream storage change. Switching an already-styled
document to Plain Text must not be assumed to release its allocated style buffer.
Native parallel measurement verification and its resource comparison are recorded
in [the measurement report](observations/parallel-measurement-README.md).

### Development build output

The bundling module in `.github/scripts/ci.py` exposes one operation:
`bundle(cmake_dir, executable, output_root, *, report_dir=None)`, returning the
packaged executable's `Path`. CI supplies its default paths; localization checks
supply the actual CTest executable and a private output directory. Both callers
cross this same seam with their real build inputs.

The configured build owns source and dependency selection. Its CMake cache
supplies `CMAKE_HOME_DIRECTORY`, `NOTEPAD4_SOURCE`, `VCPKG_INSTALLED_DIR` and
`VCPKG_TARGET_TRIPLET`. The module reads application licenses, language metadata
and the Git commit from that source checkout, and the original-core record from
the configured core source. The installed directory is used as configured,
including custom installation names. Runtime DLLs and catalogs come from the
executable's parent, allowing Windows configuration directories and separate
runtime output paths.

The output root owns `artifact/` and Linux `symbols/`; reports default to its
`reports/` directory. The module copies native runtime files, splits Linux symbols
only from distribution copies, and records the packaged executable checksum and
source provenance. Linux metadata also records the original executable checksum.
Filesystem and native-tool failures propagate to the caller. Real filesystem,
ELF and GDB fixtures exercise this interface. Localization retains independent
checks of catalog bytes and the shown application. Callers gain leverage over the
complete bundling operation; layout, provenance and symbol handling stay local
to the module. See [CI checks](ci.md#local-checks) for the CLI and artifact layout.

## Restructuring and verification

The restructuring followed this order; it did not add editor features:

| Step | Change | Completion evidence |
| --- | --- | --- |
| 1 | Extract `SearchSession` behind the existing UI | Literal/regex/folded-search results, progress and history regressions. |
| 2 | Extract `FindReplaceDialog` and the opt-in observer | Dialog controls, shortcuts, focus and independent-process observation protocol. |
| 3 | Introduce the catalog and move language choice to `DocumentSession` | Extension/manual/save/language-transition tests and byte-identical regenerated data. |
| 4 | Move sources and separate runtime/features/shell build targets | MSVC/GCC offline builds, native integration suites and direct feature-interface contracts. |

The existing native cases remain during this extraction. The direct feature test
checks structured results, request invalidation, no-op history and document
language transitions with an actual editor, without frame/dialog dependencies.
Further algorithmic cases can use this interface while native cases retain UI
wiring coverage. These tests still require wx initialization and a display.

Open and close scenarios share `tests/file_command_driver.h` for native modal
widget enumeration and file-picker progress. Each scenario retains its own
commands, expected dialog counts and document/disk assertions. The specialized
overwrite and encoding-loss drivers retain their distinct interactions.

Keep the three agreed verification surfaces: public editor/command state, file
operations plus independently read bytes, and independent application processes.
Retain private X11/Wayland displays and the separate native IME checks. Use the
existing test harness; adding GoogleTest is not a prerequisite for this work.

Every code-changing step gets the relevant regressions, clang-format and
clang-tidy. Run the complete integration suites after the restructuring, and
preserve logs before worktree cleanup. Resource measurements are warranted when
allocation, initialization or rendering paths change, not for every file move.

## Decisions still open

- [ADR 0001](adr/0001-wxwidgets-as-preferred-ui-toolkit.md) remains `proposed` and
  ends with prototype-era conditions. The implemented code now uses this route;
  that fact is not equivalent to validation of full text layout, accessibility,
  Linux IME or all original features. Record the eventual adoption decision with
  its remaining gaps when agreed, rather than silently changing the ADR status.
- [ADR 0002](adr/0002-preserve-editing-behavior-with-incremental-migration.md)
  supports incremental behavior compatibility and selective upstream reuse. This
  plan keeps those choices and the Windows/Linux scope.
- [ADR 0003](adr/0003-import-settings-and-support-portable-mode.md) accepts settings
  import and both configuration locations. Specific settings/schema and large-file
  policy are future product choices; this plan gives them a home without choosing
  their behavior prematurely.
