# ISO and KOI8 file fixtures

The fixed original authority is Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`.
Executable SHA-256: `1425c9a4b5ab2ea1fa3ba088f38dd987b763b7b8feff23dde6243f7855e86a78`.

`tests/reference_capture/capture_iso_koi8.py <original.exe> <fresh-output>` captures twelve available original codecs on an owned private desktop, using original editor messages and actual Open/Save. No host input/clipboard is used. Raw all-byte, original rich-text loss Cancel/accept and declaration observations are retained at `F:/wxnotepad-evidence/iso-oem-codecs-2026-11-30/315/original-04`. Every available-page fixture has the same bytes as the earlier independent `original-01` capture. The declaration default is explicitly CP1252 to make fallback independent of the host ACP.

`all256.bin` contains every byte. The `.utf8`, `.saved.bin` and `.loss.bin` files freeze original decoded text, actual saved disk bytes and accepted no-best-fit loss bytes for `A€∞Ā中😀` + U+E000 + CRLF. All twelve round-trip every input byte, including NUL, CR/LF and undefined-byte private-use mappings. Windows NLS exhaustive BMP encoding exposes no extra lossless mappings outside these inverses (`windows-extra-encode-mappings.json`). The original Cancel path displays loss Cancel then Save As Cancel; the port preserves the previously approved immediate Cancel behavior and all editor/disk-state assertions.

The platform audit (`linux-converters.json`, `windows-strict-mappings.json`) shows the required corrections to Linux iconv: ISO3/6/7/8 undefined positions; historical Greek A1/A2/A4/A5/AA, Hebrew AF/FD/FE, and KOI8-U AE/BE. Explicit loads retain original private-use mappings; automatic weak/default/declaration candidates reject undefined ISO positions under the original strict validation rule. `.declaration.*` freezes independent original automatic Open/Save bytes, including ISO9 -> Windows1254 rewriting and invalid ISO7 -> configured CP1252 fallback.

## Four approved extensions

The pinned original has no Windows converters for 28600, 28604, 28606 or 38596 on the observed host. Numeric NLS calls fail with error 87; actual CLI aliases and numeric default config fall back to ANSI/ACP936 (`unavailable-02/observations.json`). F9 items exist, can be selected and keep OK enabled; Cancel retains state. Source `EditEncoding.cpp::Encoding_GetFromTreeView` rejects their acceptance; the attempted warning capture timed out, so the warning UI is a source-based conclusion, not a successful observation.

On 2026-11-30 the user explicitly approved supporting these four on Windows and Linux as an extension. ISO-8859-10/14/16 use the authoritative Unicode Consortium tables below, also verified byte-for-byte against Linux iconv. Full unmodified mapping source files are retained here; compiled tables retain their copyright and `licenses/Unicode-Data.txt`, automatically shipped by the existing license packaging/install path. Expected fixtures are frozen from these sources independently of the product.
- https://www.unicode.org/Public/MAPPINGS/ISO8859/8859-10.TXT — SHA-256 `3441c37377c6721586255282ef4302c0ca61796674361959b3a2591f823a0e67`.
- https://www.unicode.org/Public/MAPPINGS/ISO8859/8859-14.TXT — SHA-256 `5e72e1c79b2907504111c0965953261c4584cb984465cd88d616452c12fd3782`.
- https://www.unicode.org/Public/MAPPINGS/ISO8859/8859-16.TXT — SHA-256 `9164ce844b2bf3f56805c2e9ab8453cc53868757e7f75c4b8dcee7376894d55c`.

Arabic logical 38596 uses the independently captured original CP28596 byte repertoire and loss/strict-validation behavior. Hebrew 38598 uses the original CP28598 repertoire. Both logical identities keep separate enum values, numeric config, aliases, picker entries, status and identifiers; supporting a codec does not enable RTL layout.

The new process cases split sixteen pages into groups of four without changing existing deadlines or concurrency. They use frozen original CP1252 and per-page mappings to check original source/current child reinterpretation and actual disk exports, plus default config, three UI languages, Restart, New Window, read-only and history.

The pinned Simplified and Traditional Chinese resources both mislabel ISO-8859-9 as Latin-9/ISO-8859-15. The port uses the correct distinct Latin-5/ISO-8859-9 label from the pinned English resource and numeric catalog, as confirmed in the integration chat; the other translations retain the original language resources.

`capture_iso_koi8_current.py` independently replays actual original F9 and New Window in both source/current directions for all twelve available pages. The frozen raw observations are in `315/original-current-01/observations.json`. These observations confirm the shared CP1252 re-detection versus explicit legacy-current reload rules used by the process tests. The four extensions use the same approved public flows with their independent mapping fixtures.
