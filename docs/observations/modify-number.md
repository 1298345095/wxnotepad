# Increase and Decrease Number

Reference: Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`,
`Edit.cpp::EditModifyNumber`, `Notepad4.rc::CMD_INCREASENUM/CMD_DECREASENUM`.
Original runtime fixtures are captured by `tests/reference_capture/capture_modify_number.py` from an
owned original Windows process using its public Scintilla messages and original
commands. `tests/modify_number_fixtures.h` retains the independently captured text,
selection endpoints, modified flag, Undo/Redo availability and selection count
before/after Undo/Redo.

The original shortcuts are Ctrl+Alt with main-keyboard OEM plus/equal or minus,
or keypad Add/Subtract. Shift is not part of these gestures. No menu is added.
The Ctrl-only zoom shortcuts retain their meaning.

Only nonempty selections shorter than 32 bytes are parsed. A rectangular
selection warns before the length check; an empty rectangle returns silently.
Parsing accepts initial ASCII whitespace, an optional sign and a numeric prefix,
ignoring the suffix. Any `x` or `X` anywhere in the selection chooses hexadecimal;
the first such letter chooses output case. This includes a suffix such as `12X`.
The original Windows unsigned long has 32 bits. An out-of-range magnitude becomes
UINT32_MAX, including negative input. In-range negative input uses unsigned
negation. Increase and decrease saturate at the corresponding unsigned boundary.

The pinned command scans encoded bytes for the marker. wxnotepad checks
decoded characters so the second byte of GBK `81 58` or `81 78` cannot
select hexadecimal arithmetic or change the case of a later literal marker.
Both bytes still count toward the width. Increasing `19` followed by either
GBK pair therefore produces `0020`.

Decimal minimum width is the complete selected string length, including signs,
spaces and ignored suffixes. Hexadecimal minimum width subtracts two from that
length, and includes the alternate-form prefix. Zero suppresses the hexadecimal
prefix. Leading zeroes can therefore shrink on a hexadecimal replacement.
The public text selection message substitutes spaces for embedded NUL bytes.

In writable documents, successful parsing replaces the main selection even when
the resulting bytes are unchanged at zero or UINT32_MAX. This creates one Undo action, leaves
the save point and discards pending Redo. Failed parsing and the length limit
leave history untouched. Replacement preserves selection direction; Undo restores
the original range and save point, while Redo collapses the selection to its start.
Multiple selections are concatenated by the core before parsing, then only the
main selection is replaced and the selection set collapses to one. Undo restores
the secondary ranges and main-selection identity; Redo retains those secondary
ranges while collapsing the main range. Read-only
replacement is rejected by the core, with the resulting endpoints clamped to the
unchanged document.

The packaged native check requests the observer's public `snapshot` command for
zoom: view-only changes do not trigger its document/selection publication rule.
It retains complete native key packets and the original 15-second effect wait.
An independent untouched-baseline control of a fast first Ctrl+keypad Add failed
the strict 110% expectation with fresh zoom 100% and a modified document. Its
cause remains undiagnosed; this change does not claim to fix that earlier case.
