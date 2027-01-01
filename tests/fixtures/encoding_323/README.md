# UTF-7 and HZ file observations

Authority: Notepad4 commit 89b8b36e0ee2c23f73be922315f17261ccfbbe1a,
independent original executable SHA256
1425c9a4b5ab2ea1fa3ba088f38dd987b763b7b8feff23dde6243f7855e86a78.
All original captures use owned private Windows desktops, public editor/command
messages and actual saved disk bytes. No production codec generated expectations.

original.json retains original Open/Save/editor state for shifts, escapes,
truncated segments, invalid sequences, NUL, supplementary characters and mixed
CRLF/LF/CR. cp65000.bmp.bin is the original Save of every BMP non-surrogate
scalar. UTF-7 preserves original persisted setting **8**, numeric code page
65000, UTF-7/utf7 aliases and Unicode grouping.

cp52936.bmp.bin instead retains the independent native numeric converter's
zero-flag Save of the same BMP input, under the approved correction below.
cp*.decode.tsv contains native decoding inputs and independently recorded
Unicode outputs, including all 256 single bytes, all 65,536 pairs both outside
and inside HZ state, and longer state/NUL boundaries. It also includes original
seven-bit Open observations. Lone UTF-16 surrogates become U+FFFD at the Unicode
editor boundary, matching original RecodeAsUTF8. cp*.files.tsv is the independent
native Open/Save counterpart of every original file sample, plus empty/ASCII.
hz.encode.tsv retains numeric native state, tilde, mixed EOL, NUL and lossy
conversion bytes.

## Approved original defects corrected

The user approved both corrections on 2026-12-01, via the root task after
reviewing 323/HZ-POLICY.md in external evidence:

* Original HZ ordinary Save writes NUL-only data. For example, opening ~{VP~}
  produces 中, then Save writes four NULs. Edit.h:578 omits CP52936 from
  IsZeroFlagsCodePage; Edit.cpp:1234 calls the unsupported
  WC_NO_BEST_FIT_CHARS, gets zero, then passes zero output capacity to the valid
  flags-zero call. The latter only measures the required length, leaving the
  earlier zeroed buffer unchanged. This port writes actual CP52936 flags-zero
  bytes and uses the existing loss confirmation/cancel flow for
  unrepresentable text. Cancel preserves original source bytes and editor state;
  the existing Save Copy flow can leave a newly created empty destination.
* Original /e utf7 and /e hz fall back to native ANSI when high-bit bytes
  occur, losing the requested source identity. Explicit source choices in this
  port retain their true numeric identity and use actual converter semantics,
  including malformed high-bit data. No automatic detection rule was added.

The user separately approved preserving actual disk source and selected current
Save format across internal Restart/New Window. Thus UTF-8 literal shift text
stays literal when current encoding is UTF-7 or HZ; a seven-bit source with
current UTF-8 still decodes as its actual source. This corrects the original
current-as-source handoff; it does not transfer unsaved text. The new process
case checks both directions, read-only state, Undo/save points and disk bytes.

HZ's native output may leave a final Chinese shift open, consumes unusual
high-bit pairs, and has CP20936 private/control mappings. The implementation
retains these measured numeric semantics. It does not substitute GBK, EUC-CN or
a similarly named HZ converter. Unrepresentability includes native output that
fails to round-trip; accepting loss still writes the exact numeric native bytes.

## Platform capabilities and reconstruction

The host installs native numeric CP65000, CP52936 and CP20936. Linux glibc2.43
offers UTF-7 and GB2312 names but rejects CP65000, CP52936, HZ, HZ-GB-2312 and
CP20936 names. wx's UTF-7 decoder rejects truncated segments that native Windows
accepts. Portable state machines and the independently captured CP20936 mapping
therefore provide the same tested bytes on both platforms.

Use tests/reference_capture/capture_utf7_hz.py for original Open/Save/BMP,
capture_utf7_hz_current.py for original F9/New Window observations, and
capture_utf7_hz_defaults.py for actual no-/e default startup. The latter records
both UTF-7 settings8/65000 and HZ52936 with LoadASCIIasUTF8 off/on: off decodes,
on retains ASCII UTF-8. Original and native capture entry points use the
docs/ci.md probe wrapper.

tests/reference_capture/capture_utf7_hz_api.py records the numeric NLS inventory independently;
tests/reference_capture/generate_hz_mappings.py CAPTURE OUTPUT generates the checked-in mapping
header and records source capture hashes. tests/reference_capture/prepare_utf7_hz_fixtures.py
ORIGINAL NATIVE DESTINATION materializes the conversion fixtures;
tests/reference_capture/capture_utf7_hz_files_api.py ORIGINAL DESTINATION records corresponding
native file samples. manifest.json retains source-capture and fixture hashes.

External evidence root:
F:/wxnotepad-evidence/cns-stateful-codecs-2026-12-01/323/.
Key directories: original-01, api-04, files-api-01, current-01, defaults-01 and
their distinct canonical probe reports. linux-capability.json records actual
iconv_open results. Native red/green and process reports are listed in REPORT.md.
