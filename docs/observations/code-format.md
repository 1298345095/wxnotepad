# CSS/JS/JSON Compress and Pretty

Tools → Web Tools exposes Compress followed by Pretty, as in Notepad4
`89b8b36e0ee2c23f73be922315f17261ccfbbe1a`. Availability follows the original
scheme's `LexerAttr_CodePretty`: JSON; JavaScript and JSX; CSS, SCSS, Less and
HSS. TypeScript and TSX share the JavaScript lexer but lack that capability in
the original and remain disabled. The active scheme controls availability.

The implementation reuses `Bridge.cpp::AddStyleSeparator`, `CodePretty` and
the compression branch of `EditFormatCode`, with the delivered original lexer
styles and scheme metadata. Compress removes default style bytes and comments,
retains string/escape styles, removes non-string line continuations and adds
the original separators at style transitions. These include adjacent word
characters, CSS dimensions/colors/custom properties, adjacent plus/minus
operators and spaces around CSS math operators. JavaScript compression keeps
line terminators that may affect automatic semicolon insertion, including
line breaks inside removed block comments. If deleting a selection inside
a block comment would join an unselected `*` and `/` into a closing
delimiter, Compress leaves the text and Undo history unchanged. When a
selection ends inside a JavaScript comment, Compress keeps a preceding
division operator separate from the comment's opening slash.
For partial block comments, Compress consumes each opening delimiter
before looking for its closing delimiter. In `/*/ note */` the first star
belongs to the opener. The comment ends only after `note`. Adjacent
comments can share a lexer style and still have independent boundaries.
When the selection stops at the start of an unpainted line, Compress
styles that line too so a continuing block comment keeps its opener.

Pretty uses the original brace stack and style-sensitive spacing, indentation,
comment-line and statement rules. In the original `Bridge.cpp`, punctuation
such as a comma or a property access dot can remove the newline after a
line comment. Pretty keeps this newline so that the punctuation and the
rest of its line stay outside the comment. It uses the current EOL mode and
tab width/use-tabs settings. It performs no syntax validation. Compress replaces
only when the output is shorter; Pretty replaces only when the byte lengths
differ. Thus equal-length Pretty output is intentionally discarded, even when
the candidate bytes would differ.

Both commands keep a unary sign separate from a prefix update in JavaScript
expressions such as `+ ++y` and `- --y`. When a Pretty selection starts
inside a template interpolation, the closing brace can have no matching
opener in the selected text. Pretty keeps the following literal on the
same line if it was there originally, including adjacent interpolations.

Pretty keeps JSX child expressions inline. In the original JSX capture,
Pretty adds a space before `{foo}` and a line break before the closing
tag. The replay accounts for the corrected child text and selection
positions without changing the capture. JavaScript inside the braces
still receives normal operator spacing.

The JavaScript lexer can miss a template opener after U+2028 or U+2029
in a line comment. Both commands preserve the separator and everything
after it verbatim, even across physical lines. A selection starting after
such a separator is left unchanged because later styles may still be
wrong. Separators in strings and block comments do not trigger this rule.

Both commands complete styling through the main selection's range end before
reading styles. Matching selection endpoints select the whole-document path;
an empty document does nothing. Otherwise, the original main-selection range
is replaced and reselected with its previous direction. Rectangles use the
original outer range; multiple selections follow the original main-selection
path. The original Scintilla edit operation provides one Undo/Redo operation.
Read-only protection remains in the editor core. The commands preserve the
document's encoding, BOM and file identity and do not add configuration keys.

`tests/reference_capture/capture_code_format.py` runs an independent portable
copy of the original binary on a private Windows desktop using public native
scheme/command and Scintilla messages. Its executable SHA-256 is
`1425c9a4b5ab2ea1fa3ba088f38dd987b763b7b8feff23dde6243f7855e86a78`.
`tests/data/code_format_reference.tsv` freezes 2,604 after/Undo/Redo observations,
covering all seven capable schemes plus disabled TypeScript/TSX, CRLF/CR/LF,
Unicode, escapes, templates, regexes, CSS selectors/colors, JSON nesting,
long comments/lines, empty and equal-length
cases, forward/reversed/partial selections, rectangles, multiple selections,
empty main selections, read-only and tabs. The receipt is adjacent to the TSV.

The captured media query loses the space between `and` and `(`, turning the
keyword into a function token. Both formatters retain this separator, including
at partial selection boundaries. Pretty also keeps the nested selector
`a:not([class]):hover` intact where the original inserts a space after the
first colon. The replay accounts for these two spaces and their effects on
selection offsets without changing the capture.

The menu regressions also check partial CSS selections. Compress keeps
adjacent values separate when removing the only gap or comment between
them. For example, `0/**/.5em` stays two values and `and/**/(` becomes
`and (`. A selector such as `h1/**/.card` remains `h1.card`.
Pretty preserves the difference between `&[hidden]` and `& [hidden]`,
even when the selection ends immediately after `&`. To distinguish a nested
pseudo-class from a declaration, both commands check the next rule boundary
across line breaks and ignore punctuation in comments and strings.
Inside selector functions such as `:is()` and `:not()`, both commands
keep a descendant space before a pseudo-class and keep the colon
attached to its name. Media conditions still use property spacing.
Type selectors also retain descendant spaces before escaped names,
before a type with a pseudo-class inside a selector function, and
before a leading namespace separator. For example, `section |a`
must stay distinct from `section|a`.
Both commands preserve escaped spaces and punctuation in CSS selectors,
including when a selection starts just before or after the escaped byte.
After a hexadecimal escape, the first space terminates the escape.
In `.\31  .child`, the second space selects a descendant and must remain.
The terminator can also be a tab, form feed or line break. CRLF counts
as a single terminator even when the selection starts between CR and LF.
In SCSS and Less, both commands keep a slash between values separate
from a following `//` comment, including at either selection boundary.

Pretty keeps CSS range comparisons and attribute matches intact, including
when a selection ends between the two characters of `>=` or `~=`. The JavaScript
cases split operators such as `=>`, `?.` and `>>>=` at every internal byte boundary.
When either selection edge falls inside an identifier escape such as
`\u{1D49C}`, Pretty uses the surrounding line to distinguish the braces from
a statement block. Only selected bytes are replaced.

The companion file fixture captures 46 original UTF-8/BOM, UTF-16LE/BE BOM,
GBK, Big5, Windows-1252, save/reopen and explicit equal-length no-op cases.
`original_code_format` replays both fixtures through native application menus;
`packaged_code_format_localization` checks the delivered English and two Chinese
menus and compares saved files from both commands with the same original
reference. Run these focused regressions through the standard Windows/private
X11/private Wayland entry points in `docs/ci.md`.
