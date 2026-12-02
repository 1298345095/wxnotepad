# Original ISO-2022-JP variants

All three variants were independently captured from Notepad4
`89b8b36e0ee2c23f73be922315f17261ccfbbe1a` on Windows (ACP936).
Executable SHA-256: `1425c9a4b5ab2ea1fa3ba088f38dd987b763b7b8feff23dde6243f7855e86a78`.
`tests/reference_capture/capture_iso2022_jp.py --original <executable>`
reproduces the application captures. Its default mode inventories numeric
Windows NLS separately; no expected bytes come from the codec under test.

For each CP50220/50221/50222:

- `.cases.txt`: 23 actual Open/Save observations, tab-separated input hex,
  original UTF-8 buffer hex, actual saved hex. Empty, ASCII, embedded NUL,
  mixed newlines, ESC, SO/SI, cross-line state, malformed and truncated
  designations/pairs remain separate inputs.
- `.bmp.utf8` and `.bmp.bin`: actual original buffer containing every
  non-surrogate BMP scalar and the actual original saved file.
- `.loss.utf8` and `.loss.bin`: actual original unrepresentable-character
  buffer and Save output. `original.json` records **zero dialogs** with
  MsgConv3 unsuppressed and unchanged rich text/selection. The original
  zero-flags code-page path intentionally skips best-fit/loss confirmation.
- `.explicit.txt`: separate numeric NLS observations for high-bit inputs.
  The approved external explicit-source correction retains the selected
  seven-bit codec instead of the original ANSI fallback. Original `.cases`
  evidence remains intact; the tests use these NLS expectations for that
  approved input class.

`current.json` retains actual original source/current New Window buffers and
saved files; `default.json` records numeric defaults with ASCII-as-UTF8 off/on.
The latter preference controls automatic seven-bit decoding; no new detection
heuristic is introduced. Internal source/current handoff policy is documented
separately in the delivery report.

The encoder inventory covers every BMP scalar independently for each numeric
page. Only identical non-kana mappings are shared; CP50220 expands halfwidth
kana to fullwidth JIS, CP50221 designates ESC(I, and CP50222 designates ESC(J
and SO with its measured designation lifetime. All three include the captured
JIS X 0212 ESC$(D repertoire and the original two question marks per unsupported
supplementary character.

The Linux platform probe found no CP50220, CP50221 or CP50222 iconv converter.
Generic ISO-2022-JP rejects halfwidth kana, while JP-2/JP-3 happen to share one
sample's output and differ elsewhere. The implementation uses the independent
Windows mappings and measured state scanner rather than aliases for those
converters.

Approved platform policy: Windows retains its actual numeric NLS decoder,
including host-ACP fallback for raw high-bit fragments. Linux preserves those
undesignated raw bytes literally with the existing native byte provenance and
copies them on Save. `.linux-explicit.txt` records the corresponding literal
expectations; designated JIS/kana conversion still uses the captured mappings.
Valid-looking UTF-8 byte runs also retain their raw provenance.

Approved internal handoff correction: New Window/Restart carry the actual last
disk source separately before restoring the selected current Save format when
either side is one of the eight new seven-bit codecs. This intentionally differs
from the original current-only handoffs retained in `current.json`. Save Copy,
backups, failed/cancelled Save and current-format changes leave the main disk
source alone; successful Save/Save As and reload update it.

Raw evidence and inventory:
`F:/wxnotepad-evidence/cns-stateful-codecs-2026-12-01/324/`.
