# Original manual word completion

Issue #191 restores Edit > Special > Complete Word and Alt+/ (including keypad
Divide). An empty document disables the command. A missing prefix or result
retains the original no-op behavior; a sole longer candidate inserts immediately.
The original Scintilla document owns completion, selection and Undo state.

`word_completion.cpp` adapts pinned Notepad4
`89b8b36e0ee2c23f73be922315f17261ccfbbe1a` `EditAutoC.cpp`'s word-list tree,
prefix boundaries, number/CJK cases, bounded document scan, keyword attributes,
style exclusions and special-prefix fallbacks. It consumes the shared full scheme
tables and `completion_styles.cpp` cache. CSS/VBScript embedded completion
groups use the same `update_schemes.py` importer. The imported original PHP
table is retained, but the delivered HTML lexer treats `<?...?>` as an XML
processing instruction and emits no PHP styles; the original no-PHP-candidate
result is frozen separately. Additional Doxygen/XML groups
come from the pinned `EditAutoC_Data0.h`.

The native host follows wxWidgets 3.3.3 `src/stc/PlatWX.cpp`'s nonactivating popup
and nonfocusable virtual list. Item sizing uses actual font/DPI metrics, including
two separately rounded border margins. Positioning fits the current monitor's
work area. Keyboard, native mouse confirmation and wheel routing feed the
original core contract; opening or using the list retains editor keyboard focus.
`completion_selection.cpp` retains the original selected-function caret/braces
handling and fill-up keys. Its optional LaTeX lookup compiles the unchanged
pinned algorithm and tables.

## Local input and encoding rules

When a single candidate is inserted directly, the adapter checks the
range Scintilla will edit. Case-sensitive insertion appends just the
suffix. Case-insensitive insertion replaces the typed prefix. Both paths
respect protected text and reuse adjacent call delimiters as the popup
does, while retaining direct insertion's original caret placement.
For a single caret, completing `fo` in `fo 1)` with `foobar()` also
reuses the closing parenthesis after the argument. The same brace
match as popup confirmation leaves nested pairs and an outer call's
closing parenthesis alone. Removing the redundant inserted delimiter
and completing the name share one Undo action.

The pinned core accepts a sole candidate in `AutoCompleteStart` without
sending `AutoCSelection`. wxnotepad validates the prefix at `SCI_AUTOCSHOW`
before that shortcut runs. In `SC_MULTIAUTOC_EACH` mode the core inserts
at each range start, so every prefix must fit on its own line and respect
character boundaries and protected text before any range is edited.
When the core replaces the typed prefixes, overlapping ranges would let
one deletion cut into a previous insertion. The adapter rejects the
whole operation in that case. Adjacent prefixes remain valid.
Both direct insertion and the popup strip only the final type suffix.
An empty label dismisses completion without removing the typed prefix.
Direct completion also leaves the save point and Redo history intact
when the label already matches every targeted prefix. An exact match
at the main caret alone does not suppress case changes at other carets.

The collector skips a caret inside a character or CRLF before a single
choice can insert a partial suffix. A caret in virtual space has no
adjacent word prefix, even though its byte offset is at the line end.
Moving there also invalidates a pending nonempty prefix.
Popup confirmation checks both ends
again because the caret can move while the list is open. Typing and
Backspace update the end of the prefix. Confirmation dismisses a stale
list if the caret moved independently, the range crosses a line ending,
or another command edited text before the end of the prefix. Typing or
pressing Backspace after such a change dismisses the old list before
the key can update its prefix. An edit after the prefix leaves the list
usable.

Completion scope applies before special sources such as Doxygen commands
can supply candidates. Retrying a shorter suffix of a hyphenated word
keeps the Only words in document setting. For example, `site-backgro`
can use a matching document word without offering built-in CSS properties.
Document searches for the original prefix and its shorter suffixes share
one scan timeout. The collector checks it between searches and styling
chunks. An individual core search can still run past the deadline.

Quote pairing and word completion count consecutive literal escape characters.
An odd count escapes the next character. A backslash inside a native GBK pair
cannot start a LaTeX command or escape a quote. Deleting the lead byte makes
the remaining backslash available for both operations.

The collector decodes native spans in document candidates before passing them
to the UTF-8 popup. Candidates and typed prefixes cannot start inside a native
character. Both manual and automatic completion accept standalone ASCII after
a lead byte is deleted, but skip non-ASCII prefixes overlapping a marked native
span. Scintilla uses one byte length to match and replace that prefix, and
decoding can change its length and meaning.
For example, GBK `C3 A9` represents 茅 while UTF-8 `C3 A9` represents é.

## Independent reference and tests

`tests/reference_capture/capture_word_completion.py ORIGINAL_EXE OUTPUT_DIR`
creates a separate portable original host and captures command results plus each
candidate through the original public completion API and native Down/Enter
messages. It does not use the clipboard. Reviewed literals are frozen in
`tests/completion_reference.h`: 31 Plain Text, C/C++, Python, Bash, JSON,
JavaScript/TypeScript, Rust/Go/Lua, Web Source Code and XML/XSD/XSLT cases,
including embedded CSS/JavaScript, case matching, numbers, CJK and prefix
fallbacks. Final review added the original Markdown HTML candidates: `<di` and
`</di` offer `dialog`, `dir`, `div`, and `contented` completes to
`contenteditable`. The shared original HTML tag/attribute/value groups apply to
all three delivered Markdown dialects. Fresh private original-process captures
are retained under `review-fixes/spec-original-cases/` in the batch evidence.

`tests/reference_capture/capture_completion_behaviors.py ORIGINAL_EXE OUTPUT_DIR GROUP`
captures the additional document, string, interior-caret, embedded-language,
scope and fallback groups on an owned private desktop. The 76 reviewed cases in
`tests/completion_behavior_reference.h` check the real Complete Word menu with
the shared settings store. They include multi-part document words, long roots,
raw/escaped strings, Doxygen/JSDoc, CSS at-rules and pseudo selectors, VBScript,
numeric prefixes and language/scanning scopes. Each case preserves the original
command/confirmation bytes, caret, save point and Undo/Redo states; the native
popup also retains keyboard focus. A caret inside a styled region is tested
separately from the same prefix at end of document, where its style can be zero.
Raw captures are under `review-fixes-followup/` in the batch evidence.

The public application/native regressions are:

- `original_complete_word`: command/default state, sole candidate and Undo,
  physical Linux Alt+/ and keypad Divide, frozen candidate lists and native
  Down/Enter results, function caret inside parentheses.
- `original_completion_popup`: native double-click confirmation and Undo,
  unchanged keyboard focus, Escape, scrolled monitor-edge placement, wheel
  routing to the list, and native focus-loss cancellation. Wayland uses an owned
  fullscreen window for edge placement because clients cannot move top-level
  windows.
- `original_completion_settings`: independent-process default/import/bound
  checks, live Ignore Case cancellation, explicit/exit-save behavior and
  preservation of unknown settings and unrelated sections while removing
  duplicate known keys. The automatic-completion regression also checks that
  the Ignore Case menu immediately changes subsequent typing candidates.

These targets passed native Windows (150% DPI) and isolated X11/Wayland at
`GDK_SCALE=1` and `2`. Windows native message/accelerator tests ran on an owned
private desktop. Native clang-tidy 23 (Windows) and 18 (Linux) checked the ten
modified production/test translation units. Logs and frozen raw captures are in
`E:/NewNotepad4/wxnotepad-evidence/completion-languages-2026-11-10/issue-191/`.

Human visual/IME checks remain part of the root's final integrated validation;
Linux IME is deferred. Automatic triggers and the full settings controls belong
to #192.

## LaTeX input method setting

Issue #311 exposes Settings > Enable LaTeX Input Method immediately after
Auto Completion Ignore Case, matching the pinned `IDM_SET_LATEX_INPUT_METHOD`.
The checked state reads the current editor's completion settings. Toggling updates
the existing completion policy and dismisses its current candidate list without
editing text or selection. The original `LaTeXInputMethod` preference retains its
existing import, Save Settings Now, Save Settings On Exit and restart lifecycle.
English, Simplified Chinese and Traditional Chinese use the existing gettext
catalogs and the original command captions.

If Tab both accepts a candidate and converts the resulting LaTeX command,
one Undo restores the prefix that was present before Tab. In virtual space,
Tab keeps its normal indentation behavior and leaves the preceding command
unchanged.

`original_latex_input_method` covers native command typing, enabled LaTeX Tab
conversion and disabled literal Tab, caret/selection, single Undo, ordinary word
completion in both states, and opening the actual native Settings menu without
text or configuration writes. `original_latex_input_settings_process` and its
`_zh_CN` / `_zh_TW` variants cover actual localized menu state and position,
import/defaults, explicit/exit saves and independent restarted processes.
The existing Linux real-IME acceptance remains deferred.
