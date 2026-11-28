# Fullwidth, halfwidth and Japanese kana conversion

The four commands use the pinned Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`
`EditMapTextCase` flags and its existing `CustomCaseMapping` selection/history
path. Tools → Text Transliteration follows the original width, Chinese, kana
ordering, between Base64 and Web Tools. No clipboard or external service enters
conversion.

Windows calls `LCMapStringEx(LOCALE_NAME_USER_DEFAULT, flags, ...)` with the
original flags, length-aware UTF-16 and two-pass allocation. The original
`StrIsEmpty`/`wcscmp` gate still rejects an output that begins with NUL or compares
equal before the first NUL. A changed prefix permits conversion after embedded
NUL. Core replacement trimming continues to control selection repair, read-only
attempts, modified/save-point state and Undo/Redo.

Linux uses captured Windows NLS facts embedded in the executable. The capture
host is Windows 11 build 26200, locale zh-SG; NLS/defined version 394498,
effective locale ID 4100. Python 3.14.10's Unicode 16.0.0 metadata supplies only
candidate inputs. The generating tool records its precise platform string,
NLS version and flag values in the external JSON. It scans every
Unicode scalar for each of the four original flags and every BMP scalar before
the six Japanese combining, spacing and halfwidth voicing marks. Unicode metadata
from Python is used only to discover additional composition candidates; each
stored output is measured independently through NLS. Modern Hangul composition
roles are also measured, and every relevant lead/vowel and syllable/trail
combination is checked against NLS before the compact arithmetic is used.

Fullwidth conversion is neither an ASCII offset nor a whole-string Unicode
normalization. For example the original maps `e + U+0301` to `é`, but preserves
`é + U+0323` after that adjacent composition. Thus `e + acute + dot` becomes
`é + dot`, whereas NFC would produce `ẹ + acute`. Circled digits, Roman numerals
and ligatures in the fixed sample retain their original forms. Mathematical
alphanumerics have the measured NLS behavior. Backslash stays backslash, and a
fullwidth reverse solidus stays fullwidth in the reference locale; this asymmetry
is retained. Kana conversion preserves halfwidth kana, while width conversion
composes/decomposes the exact measured voiced and semi-voiced forms.

Candidate comparison exposed these differences before the tables were frozen:

| Input | Original Windows output | Initial Linux candidate | Cause and correction |
| --- | --- | --- | --- |
| `U+00CA U+0323` (Ê + dot below) | `U+1EC6` (Ệ) | `U+00CA U+0323` | Canonical decomposition candidates omitted nonpreferred adjacent accent orders; broader NLS pair capture includes this exact result. |
| `U+3143 U+FFD5` | `U+C004` | `U+3143 U+315E` | Modern-Jamo-only composition omitted compatibility/halfwidth Hangul inputs; measured Hangul composition roles include them. |

Both differences were corrected to the original output. No semantic exception or
acceptance change was made. The final candidate matched 100,000 deterministic
adversarial strings against native NLS, with no remaining byte differences in
that corpus. The native application fixtures independently cover the selected
user-visible inputs and history behavior.

The tables contain observed mappings, not copied Windows implementation code or
Unicode normalization data. They introduce no third-party library or additional
runtime/packaged resource file. The capture utility uses Python's standard
library during development only. Adapted command IDs, menu wording and behavior
retain the original BSD notices in `licenses/Notepad4.txt`; the measured factual
tables and capture/runtime implementation are maintained project source.

Independent reference capture: `tests/reference_capture/capture_width_kana.py`
runs a separately copied pinned original executable on an owned private Windows
desktop. Raw JSON records exact UTF-8 bytes, endpoints, dirty/undo/redo state,
selection mode, codepage and EOL before/after/Undo/Redo. Reviewed literal TSV data
is replayed through public editor messages, with packaged English, Simplified
Chinese and Traditional Chinese menu execution and independently read saved
bytes. Evidence root:
`F:/wxnotepad-evidence/native-parity-implementation-2026-11-28/301/`.

The data consists of 16,527 fixed numeric mapping records and 179 Hangul role
records: 265,864 bytes of table storage under the supported 64-bit ABI. They
contain no pointers, dynamic initializers or table-pointer relocations. Windows
does not compile the tables. Actual linked/package and process resource deltas
are measured with the final integration build; the table-storage count alone
does not claim an idle working-set or package-size delta.

The reference replay checks captured before/after/Undo/Redo state. It dispatches
normal GUI events between the seed edit and Undo, matching the independently
running original process. Disjoint selection boundaries count Unicode scalars;
LF inside CRLF remains a separate captured scalar, whereas Scintilla's
`PositionBefore` treats the complete CRLF as one traversal unit. Frozen expected
states were retained while correcting those fixture setup differences.
