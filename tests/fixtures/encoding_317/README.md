# Original Macintosh single-byte encoding fixtures

Authority: Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`.
Original executable SHA-256:
`1425c9a4b5ab2ea1fa3ba088f38dd987b763b7b8feff23dde6243f7855e86a78`.

`tests/reference_capture/capture_mac_single_byte.py <original.exe> <fresh-output>`
reuses the existing owned private-desktop original application capture. Public
editor messages and actual Save commands capture all twelve pages without host
input or clipboard. Raw states, hashes, loss-warning Cancel/accept observations
and declarations are retained under
`F:/wxnotepad-evidence/mac-ebcdic-codecs-2026-11-30/317/original-01`.

`all256.bin` contains each input byte. Each `cp*.utf8` is the observed original
editor buffer, including NUL and undefined private-use positions. `*.saved.bin`
is the actual disk Save output. `*.loss.bin` is the actual accepted Save result
for `A€∞Ā中😀` followed by U+E000 and CRLF; supplementary Unicode produces two
question marks. Expected files come from the pinned original application.

Mac Hebrew CB and DE decode to the same Unicode character; Save chooses DE.
Mac Thai includes duplicate tone marks and NUL mappings; Save chooses the
original canonical bytes, including 00 for its undefined NUL positions.
The original strict converter rejects the captured private-use positions in
weak/default/declaration source candidates, while explicit Open retains them.

Independent converter inventories establish exact Windows numeric NLS mappings
and no extra lossless BMP encodings outside the captured repertoire. Linux
iconv lacks eleven exact CP names; CP10007 is available but differs at FF
(original U+00A4 versus converter U+20AC). The codec uses the captured high-byte
tables and original canonical saves on both platforms. No similarly named
Macintosh converter substitutes for an unavailable page.

`capture_mac_single_byte_current.py` independently records original F9/New Window
handoffs in both source/current directions for all twelve pages. Raw parent and
child states and actual Save bytes live in `317/original-current-01`.
A Unicode-current child re-detects source bytes using default CP1252; a
Macintosh-current child reloads source bytes in that explicit Macintosh page.
Process cases retain this distinction, read-only state and disk bytes through
Restart and New Window.

Original loss Cancel first shows the loss warning then Save As; cancelling both
preserves text, selection, Undo/Redo, save point, read-only state, EOL and disk.
The approved shared wxnotepad rule returns Cancelled immediately after the loss
warning and retains that live/disk state; see `docs/encoding.md`.

`capture_mac_single_byte_invalid.py` captures declarations containing original
strictly rejected slots for all eight affected pages, alongside valid declaration
controls for the other four pages. It also captures NUL and mixed CRLF/LF/CR
Open and actual Save for every page. Raw states and native ANSI metadata live
in `317/original-invalid-01`; `*.declaration.*` and `*.controls.*` are copied
from those observations. When the original rejects a declaration and uses a
native ANSI editor buffer (code page 0), the capture retains its raw editor
bytes separately and obtains their displayed Unicode through that native
Windows converter before writing the UTF-8 fixture.
