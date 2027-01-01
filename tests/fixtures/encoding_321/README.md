# Original Chinese CNS (CP20000) fixtures

The independent original is Notepad4
`89b8b36e0ee2c23f73be922315f17261ccfbbe1a`; its executable SHA-256 is
`1425c9a4b5ab2ea1fa3ba088f38dd987b763b7b8feff23dde6243f7855e86a78`.
`tests/reference_capture/capture_chinese_cns.py` runs that application on an
owned private Windows desktop, using its original alias `x-Chinese-CNS`.
The production codec is never used to generate these expected files.

`all-sequences.bin` concatenates every single byte, every big-endian byte pair,
and 8F followed by every big-endian pair, placing NUL after each sequence.
Its SHA-256 is
`f6c8f3825df6144fd11aa7837cac6a3a2c8c2f55fe78d51b26ad9f106feffc99`.
`cp20000.utf8` and `.saved.bin` are the actual original Open and Save outputs.
The `.bmp` files contain every BMP non-surrogate scalar and its original Save
after accepting substitution. `.loss.bin` is the original Save of
`一丁€∞Ā中😀` followed by U+E000 and CRLF.
The original loss Cancel leaves the input file, rich text, selection, Undo/Redo
and save point intact; it reaches the original Save As dialog, which is also
cancelled. Accept preserves the rich editor buffer while writing replacement
bytes. Both decisions and editor states are recorded in the external report.

`capture_chinese_cns_controls.py` supplies `41 00 42 0D 0A 43 0A 44 0D A1 00
45 A1 20 AA AF C9 FF`; the `.controls` files record the original Open and Save.
`capture_chinese_cns_current.py` independently observes F9 and New Window with
CNS source/UTF-8 current, and UTF-8 source/CNS current. The `.child` files retain
the resulting editor text and actual saved bytes. The workflow tests also
exercise Restart through the same public handoff, retaining read-only state.

Windows 11 build 26200 provides CP20000. It is distinct from both Big5 and
EUC-TW: CNS C4 A1 is U+4E00, while Big5 C4 A1 is U+7E82. CNS A1 21 is U+4E42,
which EUC-TW encodes as 8E A2 A1 A1; CP20000 decodes those four EUC-TW bytes as
U+008E U+32A3 U+003F instead. CP20000 uses A1–FE lead bytes and both low and high
trails, including 8,778 valid low-trail mappings. Invalid pairs consume both
bytes and produce `?`, except that a NUL after a lead remains a separate scalar.
FF permissively maps to U+F8F1 but fails strict validation. Loss substitutes
once per UTF-16 unit, including two question marks for a supplementary scalar.

Linux glibc 2.43 has no CP20000, WINDOWS-20000 or X-CHINESE-CNS converter;
its EUC-TW and Big5 converters differ as above. The Linux implementation uses
the separately captured NLS single/pair and reverse tables, preserving the
original CNS framing and canonical mappings without another dependency.
`tests/reference_capture/capture_chinese_cns_api.py` reuses the independent NLS inventory helper,
and `tests/reference_capture/generate_chinese_cns_mappings.py` reproduces the portable header from
`tests/fixtures/chinese_cns_generator/cp20000.json`. All 17,464 encodable BMP
scalars produce identical flags-zero and no-best-fit bytes. Every strict
single/pair validity result is retained in `cp20000.strict.bin`.

External evidence lives under
`F:/wxnotepad-evidence/cns-stateful-codecs-2026-12-01/321/`: `original-01`,
`original-controls-01`, `original-current-02`, `api-01`,
`capability.json` and `linux-converters.json`. The entire original Open corpus
was independently cross-checked against NLS before generating production data.
