# Chinese document conversion

Tools → Text Transliteration converts selected document text. It is independent
of UI Language. Both commands reuse the original CustomCaseMapping selection
and Undo/Redo path. They do not save the document or replace the clipboard.

## Platform rules

Windows follows pinned Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`:
try the local Windows ELS HANT→HANS or HANS→HANT service, then use
`LCMapStringEx` with `LCMAP_SIMPLIFIED_CHINESE` or
`LCMAP_TRADITIONAL_CHINESE` when ELS cannot supply an output buffer. Failed
conversion retains the document and history. The original NUL-sensitive
no-change gate is retained after length-aware mapping.

Linux uses the **original NLS fallback** rules, approved for #302 on 2026-11-28
([decision](https://github.com/1298345095/wxnotepad/issues/302#issuecomment-7245051011)).
The embedded data is local and requires no new library, external program,
browser, network access or installed dictionary. It provides character mapping;
it does not implement Windows ELS contextual disambiguation or regional words.
Conversion is not necessarily reversible.

For example, Simplified→Traditional ELS maps `头发 软件` to `頭髮 軟體`,
whereas the original NLS fallback and Linux map it to `頭發 軟件`.
ELS maps `头发 理发 发财 发展 后台 皇后 干净 干活 干杯 面条 里面 重庆 重复`
to `頭髮 理髮 發財 發展 後臺 皇后 乾淨 幹活 乾杯 麵條 裡面 重慶 重複`;
NLS/Linux produce
`頭發 理發 發財 發展 后臺 皇后 干凈 干活 干杯 面條 里面 重慶 重復`.
These are intentional platform capability boundaries under the approved policy.

## Data provenance and licensing

`src/editor/platform/chinese_nls_data.h` records factual scalar input/output
observations of the Windows NLS API. `tests/reference_capture/capture_chinese_api.py`
regenerates the table by querying every Unicode scalar in both directions,
retaining nonidentity mappings. Reference host: Windows 11 build 26200.9457,
user locale zh-SG, captured 2026-11-28. The complete capture metadata and
independent original outputs are retained under
`F:/wxnotepad-evidence/native-parity-implementation-2026-11-28/302/` for this run.
The generated table contains 2,619 Traditional→Simplified mappings and 2,191
Simplified→Traditional mappings: 4,810 pairs, each two 32-bit integers.

No Windows implementation or proprietary dictionary file was copied. This is
the factual API-output capture approach already used by `windows_case_data.h`.
The conversion control flow is adapted from the pinned Notepad4 source under
its BSD-3-Clause license; see `licenses/Notepad4.txt`. There is no added
third-party conversion engine or conversion-data package to license or bundle.

OpenCC 1.1.9 (Apache-2.0, source commit
`556ed22496d650bd0b13b6c163be9814637970ae`) was evaluated outside the deps and
application. Its Taiwan phrase profiles matched common ELS words but also
changed already-Traditional `鼠標` to `滑鼠` and already-Simplified `程序` to
`进程` in measured mixed-script samples where ELS retained them. The selected
policy does not depend on OpenCC or include its data.

## Independent verification

`tests/reference_capture/capture_chinese_conversion.py` runs an owned copy of
the pinned original executable on a named private desktop through the existing
CreateProcessW host. It records both ELS and actual NLS fallback behavior; the
fallback experiment forces `MappingGetServices` to fail only inside the owned
process and restores its code page before cleanup. The original executable on
disk, host DLL and other processes are unchanged.

`tests/data/chinese_reference.tsv` freezes the resulting body bytes, primary and
additional selection endpoints, modified flag, Undo/Redo, selection mode,
code page, EOL and read-only state for forward, reverse, empty, read-only,
multiple and rectangular selections. Both Windows capability paths remain
separate; Linux checks the original fallback rows under the approved policy.

`tests/reference_capture/capture_chinese_files.py` captures the original mapped
bodies used by `tests/data/chinese_files_reference.tsv`. Standard Python codecs
independently encode the expected UTF-8, UTF-16LE/BE, GBK, GB18030 and Big5 file
bytes, including explicit Big5 loss replacements. The application fixture checks
actual disk bytes, BOM/EOL and encoding identity, loss cancellation/replacement,
native ANSI identity, Undo/Redo and clipboard text plus opaque formats. The
packaged fixture repeats both commands in English, Simplified and Traditional
UI before and after restart, using the selected platform's frozen capability.

The constant table's payload is 38,480 bytes. It is compiled into the Linux
application; Windows uses system APIs and does not include the table.
Source size, executable/package deltas and runtime measurements are retained in
the #302 implementation evidence alongside the actual built artifacts.
