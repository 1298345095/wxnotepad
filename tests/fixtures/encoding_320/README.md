# Original Macintosh CJK file fixtures

Behavioral authority: Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`,
`EditEncoding.cpp`, `EditLoadFile`, and `EditSaveFile`. The independently built
original executable has SHA-256
`1425c9a4b5ab2ea1fa3ba088f38dd987b763b7b8feff23dde6243f7855e86a78`.
The original is launched on an owned private Windows desktop; captures use its
public command/editor messages and inspect real saved disk bytes.

`all-single-pairs.bin` contains each single byte followed by NUL, then each
big-endian two-byte value followed by NUL. The four `.utf8` files are the original
editor's actual Open buffers; `.saved.bin` files are its canonical Save output.
The `.loss.bin` files are its Save of `A€∞Ā中😀\uE000\r\n` after accepting loss.
`cp*.controls.*` independently retain NUL, CRLF/LF/CR, lone lead bytes, malformed
pairs, undefined positions and their actual original Save bytes.
`cp*.strict.bin` retains the Windows `MB_ERR_INVALID_CHARS` validity result for
the 256 single-byte inputs followed by all 65,536 two-byte inputs, in numeric order.

`current.json` records real original F9 and New Window observations in both
source/current directions. `.current.utf8` and `.current.saved.bin` retain the
legacy-current child buffer and its Save. A CP10008 legacy-current child can
consume the CR in a malformed pair and consequently select LF; this is captured
behavior, not a test-specific EOL override.

## Mapping and platform capability

All four Windows numeric NLS converters are installed on the observed Windows
host. wxWidgets name lookup is not used as evidence for codec support. The
observed Linux glibc iconv rejects every exact CP10008/10002/10001/10003 and
original Macintosh CJK alias tested. The portable implementation uses full,
independently captured Mac mappings on both platforms, without substituting GBK,
Big5, CP932 or CP949. Examples distinguishing the identities:

- CP10008 byte 81 is U+F8D8; bytes AA–AF are NUL. Its actual lead ranges are
  A1–A9 and B0–F7.
- CP10002 A1A1 is U+FE5B and FE is the trademark sign; its lead range is 81–FC.
- CP10001 A0 is NBSP, not CP932's U+F8F0; lead ranges remain 81–9F/E0–FC.
- CP10003 C9 is NUL and is not a lead byte. Actual ranges are A1–AC,
  B0–C8 and CA–FD.

The independent API inventory covers every BMP non-surrogate scalar, all
single-byte inputs and all pairs with a native lead byte, both strict and
non-strict. Each page's no-best-fit and zero-flag representable reverse mappings
are identical. The complete API decode sequence was compared byte-for-byte with
the original application's Open capture before generating production tables.

The original loss Cancel reaches its existing Save As path; cancelling that
dialog retains disk bytes, text, selection, Undo/Redo, EOL and read-only state.
The port retains the previously approved immediate cancellation rule. Accepting
loss writes one question mark per unrepresentable UTF-16 code unit, preserving
the original rich editor buffer and history.

## Reproduction and retained evidence

Use `tests/reference_capture/capture_mac_cjk.py`, `capture_mac_cjk_loss.py`,
`capture_mac_cjk_controls.py` and `capture_mac_cjk_current.py` through the
`docs/ci.md` native probe entry point. `tests/reference_capture/capture_mac_cjk_api.py` records the
independent NLS inventory; `tests/reference_capture/generate_mac_cjk_mappings.py CAPTURE OUTPUT`
reconstructs the committed mapping header from that inventory. The header records
each source capture's SHA-256. Regeneration was compared byte-for-byte.

Both utility outputs must resolve inside the invocation's current working
directory, including symlink destinations. The API capture requires a fresh
output directory. For an external evidence location, select its parent with the
native probe's `--cwd` option and pass a new relative output directory to
`capture_mac_cjk_api.py`. This check happens before creating that directory or
loading Windows NLS.

Run the generator from the repository root when updating the checked-in header:

```text
python tests/reference_capture/generate_mac_cjk_mappings.py F:/wxnotepad-evidence/cjk-multibyte-codecs-2026-12-01/320/api-03 src/document/encoding/mac_cjk_mappings.h
```

The explicit capture input may be outside the invocation directory. Each fixed
`cp10008.json`, `cp10002.json`, `cp10001.json` and `cp10003.json` input must
resolve inside that capture directory; a leaf symlink cannot escape it.

External evidence:
`F:/wxnotepad-evidence/cjk-multibyte-codecs-2026-12-01/320/`
contains `reference-01`, `api-02`, `loss-01`, `controls-01`, `current-01`, their
canonical probe run reports, and `linux-capabilities/iconv.json`. Native validation
reports are retained separately. Linux X11/Wayland application validation is run
against the final integration branch.
