# Original Replace in Selection

Compatibility source: Notepad4 revision
`89b8b36e0ee2c23f73be922315f17261ccfbbe1a`, `src/Edit.cpp`,
`EditReplaceAllInSelection` (5864–5941), `UpdateFindReplaceDlgItem` (4699–4705),
and `src/Notepad4.rc` (`IDC_REPLACEINSEL`, `IDS_SELRECT`).

The Replace dialog exposes **In Selection** when find text is nonempty, including
an empty stream selection or a rectangular selection. Find view hides it. A
rectangular selection produces the original warning before pattern preparation.

The operation searches forward from the original selection start to document end
using the shared original matcher, options and capture formatter. It accepts a
match only if its end is at or before the live selection end, and stops at the
first crossing match. Thus assertions retain document context, consuming matches
cannot extend outside the selected range, and an empty match at the selection
end can insert text there. Growth/shrinkage follows core byte-position updates.
Replace All and In Selection share the same progress rules. The wx adapter
corrects a skip in the pinned commands when a pattern beginning with `^`
consumes a complete line ending. The next original line remains eligible,
even when deleting the match or replacing it with the same text. Deleting
only a prefix still visits each original line start once.

The pinned commands also stop when a line skip reaches the end of the file.
The wx adapter counts the final empty line after a trailing separator for a
zero-width `^` match. In both commands, replacing `^` with empty text in
`a\nb\n` counts three matches without creating an Undo action.

For a zero-width leading `^`, the Boost matcher recognizes form feed,
NEL (U+0085), line separator (U+2028) and paragraph separator (U+2029)
within an editor line. A line skip stops at the first such separator.
If an insertion ends at a new Boost line start inside an editor line,
the search advances past one original character to avoid matching the
insertion again. Extended-mode comments end at these separators too.

When a replacement joins two lines, the next Boost search also accepts the
original line start at the beginning of the remaining range. For that search,
`(?:^|\G)` replaces a multiline `^` in ordinary branches, named and numbered
captures, noncapturing groups, atomic groups and branch reset groups.
Capture numbers stay unchanged. The anchor can also follow a lookahead
or a prefix that matches zero characters, such as `a?` or `[ ]*`.
The adapter skips quoted spans, escapes, character classes and inline comments.
It recognizes common inline modifiers such as `(?i)` and `(?i:...)`.
In extended mode (`(?x)`), it ignores spacing and skips comments through
the end of the pattern line. Closing a group restores the enclosing mode.
An escaped `#` or a `#` inside a character class still matches a literal hash.
Where `(?-m)` disables multiline mode, `^` retains Boost's target-start
semantics. Line anchors resume when the mode is restored by `(?m)` or
the end of a scoped modifier. The adapter leaves the remaining pattern
unchanged if it encounters an unrecognized group prefix.

For Boost patterns with alternatives, skipping to the next line would miss
other matches on the same line. After a consuming match exposes a line start
without consuming a line ending, the next forward search suppresses `^` at
that position only. For example, deleting `^x|y` from `xxyy` leaves `x` after
three replacements. A following original line start remains eligible, and
ordinary Find commands do not inherit the temporary option.

After a Boost-only separator within an editor line, the matcher can still
see the previous character. Here `match_not_bol` has no effect, so `(?!\G)^`
excludes only the current target start. Matches consuming one of these
separators use the same joined-line rules as CR, LF and CRLF.

Selection endpoints follow the original core: insertion at the beginning of a
still-nonempty selection moves that endpoint past inserted bytes. After replacing
an entire selection or inserting at its end, final repair extends the correct
endpoint to the last replacement end. Direction is retained when nonempty.
Text-changing replacements form one Undo action; byte-identical replacements
count without clearing Redo or the save point.

`replace_in_selection` exercises actual editor commands and native dialog controls,
including the unsupported-selection warning. It covers literal/regex scope,
cross-boundary alternatives, multiline/Unicode ranges, both directions, empty
matches/ranges, growth/shrinkage, counts, invalid/no-match/no-op outcomes and
Undo/Redo. Independently read saved UTF-8 BOM/mixed-EOL bytes verify that both
growth and shrinkage preserve text outside the selected range.

Execution records are retained outside the repository at
`E:/NewNotepad4/wxnotepad-evidence/original-parity-implementation/issue-77/`.
