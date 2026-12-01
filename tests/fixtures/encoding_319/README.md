# Original EUC-KR and Johab file fixtures

Captured from Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`
using `tests/reference_capture/capture_korean_multibyte.py`. The independent
original executable SHA-256 is
`1425c9a4b5ab2ea1fa3ba088f38dd987b763b7b8feff23dde6243f7855e86a78`.

`all-single-pairs.bin` contains all 256 single-byte inputs followed by every
big-endian two-byte input, each separated by NUL. The `cp*.utf8` and
`cp*.saved.bin` files are the actual original editor buffer and actual Save
bytes. The `.loss.bin` files are original Save output for `가갂¥😀
`.
The complete original text was independently compared with the native Windows
API sequence used by the pinned original, with no differences for either page.

External capture receipts, raw native API observations (all BMP scalar encodings,
all single/pair decodings and strict validity), probe logs and reproduction scripts
are under `F:/wxnotepad-evidence/cjk-multibyte-codecs-2026-12-01/319`.
The source table generator retains both codec identities and canonical reverse
mappings; it does not substitute CP949 for either codec.

`source-current.json` retains the original F9/New Window parent/child states.
The `.current.utf8` and `.current.saved.bin` files retain the legacy-current
child's actual Unicode and actual Save bytes for the independent UTF-8 source
`가漢
`. CR is consumed in a malformed pair, so the child uses LF.
The opposite direction's literal CP1252 child text is retained by the packaged
process fixture. Existing workflow helpers retain selection, save-point, Undo/Redo,
read-only and on-disk assertions in both process handoff directions.
