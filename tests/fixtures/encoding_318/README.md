# Original CP20932 file fixtures

Captured from a separate owned Notepad4 application pinned to
`89b8b36e0ee2c23f73be922315f17261ccfbbe1a`. The executable SHA-256 is
`1425c9a4b5ab2ea1fa3ba088f38dd987b763b7b8feff23dde6243f7855e86a78`.
`tests/reference_capture/capture_euc_jp.py` reproduces the observations.

`all-sequences.bin` contains every single byte, every big-endian pair, and
8F followed by every big-endian pair, with a NUL separator after each input.
Its SHA-256 is `f6c8f3825df6144fd11aa7837cac6a3a2c8c2f55fe78d51b26ad9f106feffc99`.
The input can be regenerated independently from that definition. `.utf8` and
`.saved.bin` retain the actual original editor buffer and actual Save output,
including malformed replacements, canonical duplicates and control bytes.
The BMP files retain the original UTF-8 buffer containing every non-surrogate
BMP scalar and the actual Save output after accepting character loss.
The small `.loss.bin` is the original Save of `日本ｶ˘¥～😀

`.

CP20932 is not GNU EUC-JP, CP51932 or CP932. In particular 8F is a retained
U+008F control, not an SS3 introducer. 8F A1 A1 decodes as U+008F U+3000,
while 8F A2 AF decodes as U+008F U+30FB and fails strict validation.
JIS X 0212 uses two bytes for both input and Save, without SS3 and with a seven-bit trail:
U+02D8 becomes A2 2F and U+4E02 becomes B0 21. Those conversions report no loss.
The source/current child captures independently establish the resulting
re-interpretation and canonicalization instead of assuming byte round trips.

Windows NLS was separately inventoried for every input above (strict and
permissive) and every BMP non-surrogate scalar (original no-best-fit then
zero-flags Save sequence). Linux glibc iconv has no CP20932/CP51932 converter;
EUC-JP and EUC-JP-MS consume SS3 and differ. The shared JIS repertoires are
reused only with the measured CP20932 compatibility mappings and framing.

External evidence: `F:/wxnotepad-evidence/cjk-multibyte-codecs-2026-12-01/318/`:
`original-02/original.json`, `original-current-01/observations.json`,
`original-02/nls-decode.json`, `original-02/nls-encode.json`, and
`iconv-comparison.json`.
