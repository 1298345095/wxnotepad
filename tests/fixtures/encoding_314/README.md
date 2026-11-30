# Original remaining Windows encoding fixtures

Source authority: Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`.
Original executable SHA-256:
`1425c9a4b5ab2ea1fa3ba088f38dd987b763b7b8feff23dde6243f7855e86a78`.

`capture_remaining_windows.py <original.exe> <fresh-output>` uses an owned
private desktop and original public editor messages and real Save commands.
Raw provenance and repeated all-256 observations are retained under
`F:/wxnotepad-evidence/native-controls-codecs-2026-11-30/314/original-06`.
These literal fixture files are copied from those observations, never produced
by wxnotepad or a second codec implementation.

`all256.bin` supplies every byte. Each `cp*.utf8` is the independently observed
original editor buffer, including NUL and undefined positions; `*.saved.bin`
is the independently read Save result. All seven round-trip every input byte.
`*.loss.bin` records accepted original Save bytes for `A€∞Ā中😀` followed by
U+E000 and CRLF, including per-UTF-16-unit question marks and CP1257's Ā.

Actual Windows converters reproduce each original decode mapping and expose
no additional lossless BMP mappings outside its inverse. Linux iconv exposes
all seven exact CP names but rejects 17/7/23/0/12/9/31 positions respectively
for 1253/1254/1255/1256/1257/1258/874. The converter comparison reports live
beside the captures as `windows-converters.json` and `linux-converters.json`.
Differences comprise undefined C1 positions, the original private-use
positions and CP1255 CA (U+05BA); no similarly named codec substitutes for a
missing CP converter.

The complete original capture also verifies real loss Cancel -> native Save As
Cancel preserves text, reverse selection, both Undo/Redo directions, save
point, read-only, EOL and source disk. Accepted loss Save preserves rich buffer
and history while writing the independently retained placeholder bytes.
`declarations.json` records original automatic declaration loads and Saves.

`capture_remaining_windows_current.py` separately exercises real F9 choices and
New Window for all seven codecs in both source/current directions. Independent
original observations and child Save bytes live in
`314/original-current-01/observations.json` beside the raw captures above. The
Unicode-current child re-detects disk bytes with default CP1252; a legacy-current
child explicitly reloads disk bytes in that legacy codec. Process tests preserve
these distinct original paths, including a UTF-8 disk source interpreted anew
with the selected legacy current codec.

On 2026-11-30 the user approved retaining wxnotepad's existing immediate
Cancelled result after the loss warning, with the original extra Save As stage
recorded explicitly in `docs/encoding.md`. The original capture still asserts
both original dialogs; the port tests retain the shared immediate Cancel and
complete editor/disk preservation assertions. The user also approved replacing
only the former CP1253 unsupported representatives with ISO-8859-2/28592 and
CP850/850, preserving the independent unsupported cases, error text and retained
state checks. These decisions are recorded in this round's external
`314/save-cancel-proposal.md` and exact `314/proposal.patch`.
