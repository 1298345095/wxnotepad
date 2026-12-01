# Mac CJK generator CLI fixture

These are reduced original Windows NLS observations from the retained
`encoding_320` CP10008/10002/10001/10003 capture. Each file retains the complete
256 single-byte and strict-single arrays, original lead bytes, two valid pairs,
an invalid pair with a NUL trail, an invalid non-NUL pair, and four reverse
mappings (NUL, ASCII A, ideographic space and ideographic comma).

The source is `320/api-03` in the batch evidence rooted at
`F:/wxnotepad-evidence/cjk-multibyte-codecs-2026-12-01/`. The original application
baseline is Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`.
Rows intentionally appear out of order so the public generator CLI must produce
sorted C++ pairs. Tests check literal original code points, byte values, array
positions, formatting and fixed capture hashes. These small files exercise
serialization; the production codec tests retain the complete original data.
