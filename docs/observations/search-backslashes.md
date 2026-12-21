# Original search backslash transforms

Compatibility source: Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`,
`src/EditEncoding.cpp::TransformBackslashes` and
`src/Edit.cpp::EditFindReplace::Prepare` / `EditFindReplaceDlgProc`.
The adapted code retains the BSD 3-Clause attribution in `licenses/Notepad4.txt`.

Transform Backslashes defaults to off. Checking it clears Regular Expression;
checking Regular Expression clears it. The checkbox remains enabled. Query
seeding and persistence use the same option supplied by the dialog lifecycle.

Selection prefill escapes raw text, including literal backslashes when the
selection contains controls. History entries for submitted expressions already
contain escapes. wxnotepad preserves these when encoding tabs and line endings
for the INI file so a recalled query still matches the same bytes. Wildcard
replacements also retain capture references such as `\0`. With backslash
transformation off, single-line literal entries keep actual tabs distinct
from the two characters `\t`. The capture formatter reads named escapes
such as `\n` but leaves `\xHH` unchanged, so history stores controls without
a named escape directly inside the quoted replacement.

When escaping regex queries, prefill and history encode literal backspace
and vertical tab as `\x08` and `\x0B`. This keeps them distinct from Boost's
word boundary and vertical whitespace expressions. Explicitly typed `\b`
and `\v` keep their regex meanings. History stores single-line Boost queries
containing `\Q`, `\c` or `(?` verbatim. A tab inside `\Q...\E` must stay a tab,
and extended mode can ignore a literal tab where `\t` would require one.
For multiline Boost patterns, history closes and reopens quoted spans around
escaped line breaks. A literal LF or CR used as the argument of `\c` becomes
`\cJ` or `\cM`, including inside a character class. Boost consumes just one
character after `\c`. In extended mode, ignored line breaks become spaces and
line comments end at a form feed, which Boost accepts as a separator. This
keeps each entry on one INI line without changing what the expression matches.

| Input | Prepared bytes |
| --- | --- |
| `\a`, `\b`, `\e`, `\f`, `\n`, `\r`, `\t`, `\v` | Bell, backspace, escape, form feed, LF, CR, tab, vertical tab |
| `\\` | One literal backslash |
| `\xHH` | One raw byte, including NUL and bytes above ASCII |
| `\uHHHH` | UTF-16 code unit converted to editor UTF-8; adjacent surrogate units retain the original pairing behavior |
| Unknown, incomplete, uppercase `\X` / `\U`, octal-looking forms | Retained literally |

Find, Previous, Find All, Replace, Replace All and In Selection prepare their
input through the same search-session path. The explicit byte lengths retain
embedded NUL and keep document positions in UTF-8 bytes independently of file
encoding. Literal transforms leave `$1` and `\1` literal; regex capture formatting
remains the original core's separate operation.

Literal hex searches respect complete UTF-8 characters even with Match Case
enabled. For example, `\xE4` can match an isolated byte but skips the first
byte of `中` (`E4 B8 AD`). This also applies to replacement and Find All.
In a single-byte ANSI document, a hex search without word filters can start
or end between the marked Windows-1252 bytes in `C3 A9`. The same bytes in
an ordinary Unicode `é` remain inseparable. Case folding still applies to
Unicode text but cannot turn marked `C3 89` into `C3 A9`.

In a legacy ANSI buffer, high bytes from `\xHH` in replacement text keep
their exact values on disk even when adjacent escapes form valid UTF-8.
For example, in GBK, `\xC3\xA9` saves as `C3 A9`, while `\u00E9` saves as
`A8 A6`. Wildcard replacements can combine these escapes with captured
text. A double-byte character stays together even if its second byte looks
like ASCII. For example, the `5C` in GBK `\x81\x5C` cannot escape the following
letter. Undo and Redo restore the byte ranges as well as the visible text.

Find, Find All and replacement skip matches whose start or end lies inside
a retained multibyte character, including zero-width insertions. In GBK,
searching for `@` skips the second byte of `\x81\x40`. The complete pair
can still be matched with backslash transformation enabled.
In GB18030, these checks also cover four-byte characters. A search for
`9` skips the digit inside `\x94\x39\xFC\x36`.
When a literal query begins or ends with a native pair that is invalid as
UTF-8, the adapter locates the pair at retained character boundaries. The
core checks the adjacent text with the requested case sensitivity. In GBK,
the adjacent pairs `E4 B8` and `AD 5A` remain independently searchable even
though their first three bytes also spell `中` in UTF-8. Replacing the last
pair leaves genuine Unicode text intact.

`tests/search_backslashes.cpp` uses the actual editor and native controls. It
checks multiline query positions, every control form, raw hex/NUL, Unicode and
surrogate forms, incomplete escapes, replacement bytes, selection ranges,
one-step Undo, unchanged/no-match history, Find All marks/bookmarks, and
independently read UTF-16LE disk bytes. The native dialog checks the default,
regex exclusion, literal mode and transformed replacement.

Implementation evidence is retained outside the source checkout at
`E:/NewNotepad4/wxnotepad-evidence/original-parity-implementation/issue-80/`.
`red-windows.log` records the missing transformed multiline query before the
implementation. Windows runs use the owned hidden desktop probe; Linux runs
use private X11 and Wayland sessions. No user desktop is switched.
