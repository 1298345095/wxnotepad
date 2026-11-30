# Original OEM/DOS encoding fixtures

Authority: Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`.
Original executable SHA-256:
`1425c9a4b5ab2ea1fa3ba088f38dd987b763b7b8feff23dde6243f7855e86a78`.

`tests/reference_capture/capture_oem_dos.py <original.exe> <fresh-output>`
uses an isolated portable copy on an owned private desktop, public original
editor messages and real Save commands. It leaves the host clipboard and input
untouched. Raw states, hashes, loss-warning Cancel/accept observations and
original declaration results are retained under
`F:/wxnotepad-evidence/iso-oem-codecs-2026-11-30/316/original-01`.

`all256.bin` contains each input byte. Each `cp*.utf8` is the observed original
editor buffer, including NUL and nominally undefined positions. `*.saved.bin`
is the actual disk Save output. All sixteen mappings round-trip every byte.
`*.loss.bin` is the actual accepted Save result for `A€∞Ā中😀` followed by
U+E000 and CRLF; the supplementary scalar produces two question marks.
Expected bytes are copied from the pinned application, never generated from
wxnotepad or a second codec implementation.

Independent converter inventories beside the raw captures establish Windows
NLS's exact agreement for all pages, with no additional lossless BMP encoding
mappings. Linux iconv supplies all exact CP names except CP720. The retained
CP864/869/857 differences comprise 7/9/3 positions respectively. CP720 uses its
captured high-byte table; the other pages reuse their platform mapping with only
the measured overrides. No similarly named converter is used as a substitute.

`capture_oem_dos_current.py` independently records real original F9/New Window
handoffs for both source/current directions; raw parent/child states and actual
Save bytes live in `316/original-current-01/observations.json`. A Unicode-current
child re-detects source bytes using default CP1252; a legacy-current child reloads
source bytes in that explicit page. The process cases preserve these distinct
paths, readonly state, and actual saved bytes through Restart and New Window.

Original Cancel first shows the loss warning then Save As; cancelling both
preserves text, selection, Undo/Redo, save point, readonly state, EOL and disk.
The approved shared wxnotepad rule returns Cancelled immediately after the
loss warning and retains the same live/disk state; see `docs/encoding.md`.
