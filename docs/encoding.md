# Original encoding selection

Reload → [With File Variables](observations/reload-file-variables.md) / Alt+F8
temporarily applies encoding declarations and file variables without changing
the saved disable preferences. Its save-cancellation boundary is shared with
ordinary Save; Revert/F5 and source selection/F8 retain their separate flows.

The Japanese catalog also delivers the three separate original ISO-2022-JP
identities: CP50220 (no halfwidth Katakana), CP50221 (ESC(I one-byte Kana), and
CP50222 (SO/SI Kana). Their numeric settings, original aliases, labels and
identifiers remain distinct. CP50220 expands halfwidth kana to fullwidth JIS;
CP50221 and CP50222 emit their independently captured designation/shift bytes.
All three preserve the original JIS X 0212 repertoire and zero-flags Save
behavior: unrepresentable characters silently substitute without a loss prompt.
No ISO-2022 detection heuristic is added; explicit source selection and the
existing default/ASCII preferences control decoding.

Windows uses each actual numeric NLS code page. Linux uses independently
captured mappings and measured state handling because its generic ISO-2022-JP
converters do not supply these three Windows variants. Undesignated high-bit
fragments remain literal raw bytes on Linux, including byte sequences that
happen to form valid UTF-8; Windows retains its original host-ACP fallback.
External explicit selection keeps the chosen ISO identity for high-bit input,
an approved correction to the original ANSI fallback. Internal New Window and
Restart carry the actual last disk source separately from the selected current
Save format for the new seven-bit codecs. This preserves source/current
differences without decoding the file using an unsaved destination choice.
Independent original fixtures and approved-policy differences are recorded in
`tests/fixtures/encoding_324/README.md`.

File > Encoding changes the live document's destination format. The delivered
direct choices retain the original order: ANSI (when its native codec is
delivered), UTF-8, UTF-8 BOM, UTF-16LE BOM and UTF-16BE BOM. More (F9) offers those formats,
BOM-less UTF-16LE/UTF-16BE, UTF-7, GBK, GB18030, Big5, Chinese CNS, HZ,
all six ISO-2022 variants listed below,
Windows-1250–1258 and Windows-874, DOS-437 and the explicit OEM/DOS pages listed
below, CP932, CP949, EUC-JP, EUC-KR, Johab, ISO-8859-1–10, -13–16,
ISO-8859-6-I/-8-I, KOI8-R/U and the sixteen Macintosh pages below in their original catalog groups and
names. It selects the current identity and retains it on cancellation. F9
neither reloads nor saves the file; F8 below continues to select the source
codec for a disk reload.

An encoding-only change participates in the title, Save, lifecycle prompts and
file-watching decisions independently of the original core's text save point.
Non-ANSI changes retain text, selection, language, EOL bytes and Undo/Redo;
returning to the original format clears encoding-only modification. Empty
Untitled documents adopt a choice without becoming modified. For a named file
with no text, adding, removing or changing the BOM counts as a modification.
Switching between BOM-less formats leaves a saved empty file clean.
Clearing a named document keeps the saved encoding as
the reference for Undo. A native code page conversion that resets Undo still
leaves the deletion pending until the file is saved.
Save, first Save, Save As and Save with Original Time write the selected codec
and BOM and commit the original identity only on success. Save Copy writes the
selected format while retaining the current identity and pending modification.

Crossing native ANSI follows pinned `EditSetNewEncoding`/`EditConvertText`:
confirm for nonempty text or an empty buffer with history; cancellation retains
all state. A native conversion clears read-only mode, markers and Undo/Redo,
and invalidates the original encoding for nonempty text. The original core in
this port always owns UTF-8 text, so the native adapter round-trips through the
system codec instead of changing the core code page. UTF-8 native locales
retain the original same-code-page early return. A native mapping outside the
delivered catalog remains unavailable and reports an encoding error.

`DocumentSession::SelectEncoding` owns the confirmation condition and the ensuing
transition. Its optional decision callback receives either a nonempty ANSI
conversion warning or an empty-document history warning. The frame supplies the
native dialog and original MsgConv1/2 suppression behavior. Acceptance rechecks
the current identity and reads live conversion state after the callback, preserving
changes made during the modal event loop. A rejected decision leaves those changes
in place without applying the requested selection. Calls without a decision keep
the existing noninteractive behavior used when restoring a restarted document.

File > Encoding > Default opens the original default-format options. Its
nested picker uses the same delivered catalog as More/F9, with the configured
default selected. Accepting that picker changes the default immediately, even
if the outer dialog is then cancelled. The five checkboxes commit only on outer
OK: skip statistical UTF-16 detection, open unknown ANSI as UTF-8, open ASCII as
UTF-8, open NFO/DIZ as DOS-437, and ignore encoding tags. These preferences use
the existing SettingsStore and its Save Settings Now / Save Settings On Exit
rules. Opening or accepting the dialog leaves the live document unchanged.

New begins with the configured default and retains its BOM. Fresh empty
documents with no edit history apply the original scheme defaults: Shell Script
uses UTF-8/LF; other delivered schemes use the configured EOL. A manual switch
to a different scheme also applies the separate ASCII-as-UTF-8 gate. New/Open
retain the initially selected format for those schemes. An existing BOM survives these adjustments. Empty buffers
with Undo or Redo history retain their format. Switching schemes preserves
any pending change to the saved BOM. Detection preferences
take effect on the next Open/reload through the decision order below.

## Automatic source detection

The migrated codecs include UTF-8, UTF-16LE, UTF-16BE, UTF-7, Windows CP936 (GBK),
CP54936 (GB18030), CP950 (Big5), CP20000 (Chinese CNS), HZ, all six ISO-2022
variants listed below, CP932, CP949,
EUC-JP, EUC-KR, Johab, Windows-1250–1258 and Windows-874, DOS-437 and
the sixteen explicit OEM/DOS pages below, ISO-8859-1–10, -13–16, ISO-8859-6-I/-8-I, KOI8-R/U and the sixteen Macintosh pages below, with
UTF-8/UTF-16 BOM metadata retained by Save. `DocumentSession::Load` applies
Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`'s
`EditDetermineEncoding` decision order. Explicit Open As is authoritative.
The `DocumentLoad::Reload` intent takes its weak choice from the current session;
ordinary same-path Open does not invent a weak choice. It carries the loaded codec, BOM and native-ANSI
and native-OEM identities, so an empty reload retains the original BOM choice,
a weak native ANSI choice retains the original conversion gate, and OEM stays
distinct from its resolved codec and explicit DOS-437. OEM uses the native OEM
input on Windows and the documented native locale mapping on Linux.

Open intents distinguish an explicit source codec from a full native source
identity. The explicit codec keeps the detector's native flags, including the
existing large-file fallback; the full identity retains its ANSI/OEM flags for
restart decoding. Both use the file's detected BOM rather than the requested
identity's BOM. Startup Unicode/ANSI choices that select the current encoding
after loading retain that separate, later step.

For nonempty files below the original conversion-size limit, automatic Open
checks even-sized UTF-16 BOMs, UTF-8 BOMs and Latin UTF-16 without a BOM before
the ASCII and multibyte branches. ASCII uses weak choice, filename preference,
declaration, ASCII-as-UTF-8 and configured default in that order. A weak UTF-16
choice does not reinterpret ASCII. Valid multibyte UTF-8 wins over weak choices
and declarations. Other multibyte data tries valid weak, filename, declared and
configured legacy codecs, then the native ANSI input. The original binary and
file-variable gates control the final Unicode guess. `SkipUnicodeDetection`
only gates that final guess; it does not disable BOM or Latin UTF-16 detection.

Filename preferences retain `.nfo`/`.diz` CP437, `.bat`/`.cmd` native ANSI,
lowercase `.sh` or `#!/` UTF-8, and `.vhd`/`.vhdl` Windows-1252.
Windows-1252 and DOS-437 preferences are delivered. Other undelivered native
mappings continue to produce an explicit unsupported encoding error.

Declaration keys are case-sensitive `encoding`, `charset`, `coding`,
`fileencoding` and `/*!40101 SET NAMES `. Names use the original catalog aliases
(case-insensitive with hyphens/underscores ignored). The original first/last
512-byte windows, token boundaries, file-variable mask and
`enable-local-variables` gate are retained. A first-window file variable suppresses
the last-window search. UTF-16 declarations are ignored as encoding choices.
UTF-8 BOMs suppress encoding declarations. CSS `@charset "UTF-8"` is not a
recognized declaration in the original parser.

Windows uses `GetACP`, `GetOEMCP` and the original legacy locale inputs when
Windows has a UTF-8 system code page. Linux maps its native locale encoding name
through the same catalog; it has no fixed CP936 fallback. CP936 can be selected
by a declaration or the original `DefaultEncoding=936` field. The final Unicode
guess uses native `IsTextUnicode` on Windows. Its control, illegal-character,
byte-variation and native DBCS predicates are implemented directly on Linux,
including the original NUL-window gate and leading sample limit. No additional
encoding-guessing library is used.

Decoding errors and unsupported selections leave the editor, undo history,
path and loaded format unchanged. UTF-8, UTF-16LE and GBK retain their strict
decoders. UTF-16BE follows the original FileLoad conversion: ignore an incomplete
final byte, replace isolated surrogate code units with U+FFFD, preserve pairs,
embedded NULs and EOL code units. Its adapter swaps byte order and reuses the LE
converter. The original `_swab`/`WideCharToMultiByte(CP_UTF8, 0)` sequence cannot
be reused directly on Linux, whose `wchar_t` and native conversion APIs differ;
the adapter prepares valid UTF-16LE for the shared strict wx converter.
Explicit CP54936/CP950 loads use the original Windows replacement behavior,
including question marks for truncated lead sequences. The detector's existing
legacy-candidate validation remains strict; successful conversion alone never
adds an encoding guess.
Cancellation after detection also preserves that state. Saving retains
the selected codec and BOM; the #59 legacy-loss and #60 reopen rules remain in
the same session flow.

File > Reload > With Encoding (F8) offers UTF-8, UTF-16LE, UTF-16BE, UTF-7, GBK,
GB18030, Big5, Chinese CNS, HZ, all six ISO-2022 variants, EUC-JP, EUC-KR, Johab,
Windows-1252, DOS-437, Windows-932, Windows-949, Windows-1250,
Windows-1251, Windows-1253–1258, Windows-874, ISO-8859-1–10, -13–16,
ISO-8859-6-I/-8-I, KOI8-R/U and the sixteen Macintosh pages below as explicit
source codecs. Its initial selection normalizes loaded BOM variants to their
source codec; a native ANSI identity starts without an explicit source choice.
A native OEM identity also starts without an explicit source choice.
A modified document first receives the original discard warning;
then the encoding picker can be accepted or cancelled. Reloading reads disk
without saving live text. As UTF-8 (Shift+F8) instead uses the ordinary
Save/Discard/Cancel decision before reading the source. Save writes first and
the reload decodes those newly saved bytes, restoring the view captured before
Save cleanup. As ANSI (Ctrl+Shift+A), As OEM (Ctrl+Shift+O), and Default
Encoding (Ctrl+Alt+F) use that same decision and target the current named file.
ANSI and OEM select the native mappings. A leading UTF-8 signature is data
when read as native ANSI or OEM. Under the original ASCII load options, a
quick ANSI reload of ASCII bytes can result in the explicit native codec
identity. When Windows uses UTF-8 as its system ANSI code page, quick ANSI
reload tries the legacy ANSI code page for non-ASCII input below the original
legacy conversion size limit. A successful conversion records that explicit codec;
if strict conversion fails, the document retains native ANSI identity and Save
preserves the original bytes. ASCII remains explicit UTF-8. An unsupported native
code page reports a reload error.

Default Encoding selects the configured encoding as the source. A configured
UTF-8, UTF-16LE, or UTF-16BE BOM variant selects its underlying codec, and the
bytes on disk determine whether the loaded document has a BOM. None of these
commands changes the configured default. All reloads retain the same-file
scheme, selection, viewport and read-only rules, reapply file variables and
indentation, refresh encoding/BOM metadata and file watching, and are disabled
for Untitled documents.

The decision/parser/catalog ports retain upstream provenance and
[Notepad4's license](../licenses/Notepad4.txt). Native Unicode predicates were
checked against the Windows API's returned flags, including cases where its
boolean return is false but the original consumes a Unicode flag.

## Original Chinese repertoires

GB18030 is the original CP54936 identity, with two-byte and four-byte forms,
supplementary characters and its original Windows private-use mappings. It is
distinct from CP936. Big5 uses Windows CP950 even though its original catalog
label mentions Big5-HKSCS; the adapter never substitutes the HKSCS repertoire.
Original aliases include `GB18030` and `BIG5`, `cnbig5`, `csbig5`, `xxbig5`,
`cp950`, and `ms950`. Original numeric `DefaultEncoding=54936` and `950` resolve
to these explicit catalog identities independently of native ANSI.

Windows retains the pinned load/save API boundaries. Linux uses the existing
wx conversion facilities for GB18030 and CP950, with measured compatibility
adjustments: three CP950 private-use ranges (5,809 two-byte mappings), its
single-byte 0x80/0xFF mappings, and 19 original GB18030 two/four-byte mapping
swaps against newer glibc tables. Four duplicate CP950 box characters use the
original Windows F9 extension bytes rather than glibc's A2 aliases.
No additional dependency is required. Invalid
GB18030 prefixes consume the original invalid byte; invalid CP950 lead pairs
consume the pair. The original replacement results are retained, including
embedded NUL and mixed EOL data.

Big5 Save uses the original no-best-fit loss result. Cancel retains disk bytes,
current format and live history; accepting writes default placeholders while
retaining the rich UTF-8 editor text and establishing its save point. A
supplementary character unrepresentable in CP950 produces two `?` bytes.
CP54936 uses the original zero-flags conversion and represents the complete
Unicode scalar stream. Both codecs use the existing transactional Save, Save
As, first Save, Save Copy and Save with Original Time paths.

GBK uses the original Windows CP936 identity (`EditEncoding.cpp` defines GBK as
CP936), with explicit-length strict decoding and encoding including embedded NUL
and mixed EOL bytes. `src/document/encoding/gbk_codec.cpp` reuses wxWidgets'
CP936 conversion and carries a bidirectional compatibility delta of 2,149
Windows-only PUA assignments compressed into 54 contiguous byte/codepoint ranges
missing from Unix iconv's CP936 table. Those ranges were established by
exhaustive strict two-byte decoding (65,536 entries) and BMP encoding
comparisons between Win32 CP936 and Ubuntu iconv CP936 (verified against
wxWidgets 3.3.3#1 / MSVC 19.51 vs. GCC 13 with no reverse collisions). Windows
also encodes `U+F8F5` as `0xFF` while rejecting `0xFF` on strict decode; this
host intentionally treats `U+F8F5` as lossy so saved GBK remains strictly
reopenable. Measured original Win32 `WC_NO_BEST_FIT_CHARS` behavior maps Euro to
`0x80`, unrepresentable BMP scalars (such as yen/snowman) to one `0x3F`, and
unrepresentable supplementary scalars to two `0x3F` bytes.

## Original Japanese and Korean repertoires

Japanese Shift-JIS is the original Windows CP932 identity, including half-width
katakana, Windows extension kanji, private-use assignments and the Windows
backslash/yen and wave-dash mappings. Korean Unified Hangul Code is Windows
CP949, including extended Hangul beyond EUC-KR. Their explicit numeric defaults
are `932` and `949`; native ANSI/OEM identities remain distinct even when they
resolve to those same pages. Both are available in F8 source reload, F9 current
encoding, Default Encoding, status and Encoding Identifier. Original identifiers
are `Shift-JIS` and `Windows-949`; all pinned catalog aliases are retained.
No additional Japanese or Korean detection guess is introduced.

Windows uses the original conversion API sequence. Linux reuses wx/iconv CP932
and CP949 with only independently measured differences: CP932's 0x80 and four
single-byte private-use mappings, and CP949's 0x80/0xFF plus its 188 private-use
characters in the C9 and FE rows. Invalid/truncated CP932 sequences become
U+30FB; CP949 uses `?`. Invalid lead pairs consume their non-NUL trail together,
and an embedded NUL remains a separate code unit. Strict detector validation
retains Windows' stricter treatment of the private-use single bytes.

Save retains the original no-best-fit pass and loss confirmation. A best-fit-only
yen sign therefore prompts and becomes `?` after acceptance; an unrepresentable
supplementary scalar becomes two question marks. Cancellation retains rich
text, selection, Undo/Redo, current encoding and the original disk bytes.
Save Copy retains its existing original behavior of creating an empty new
destination before loss confirmation. Save Backup and periodic backups retain
the original UTF-8 editor-buffer boundary for explicit legacy encodings, without
converting through the selected file codec. Default settings and Restart use the
same encoding identities and file conversion paths.

The independent original application fixtures in
`tests/cjk_codecs/fixtures/cp932_cp949` cover every single-byte and two-byte input, its
complete decoded Unicode and actual Save output. They were cross-checked with
independent Windows API observations of the pinned conversion sequence; those
observations also compared all BMP scalar encodes against glibc. Smaller real
file tests cover empty/ASCII, malformed/truncated data, embedded NUL, mixed EOL,
F8/F9 and native loss cancellation, save variants, backups and save-point history.

## Original codec catalog

Catalog metadata is retained in
`src/document/encoding/original_encoding_catalog.h`, preserving the pinned
original names, aliases and numeric settings. All explicit encodings in that
pinned catalog are now delivered on Windows and Linux. The final groups are:

| Group | Encodings / code pages | Status |
| --- | --- | --- |
| Unicode | UTF-7 (65000; persisted setting 8) | Delivered |
| Asian | EUC-JP 20932, Chinese CNS 20000 | Delivered |
| Macintosh | 10008, 10002, 10001, 10003 | Delivered |
| Stateful | HZ 52936 | Delivered |
| Stateful | ISO-2022 Japanese 50220, 50221, 50222 | Delivered as distinct variants |
| Stateful | ISO-2022 Korean 50225, Chinese 50227 and 50229 | Delivered as distinct variants |

ANSI and OEM catalog entries resolve through the native inputs. They are usable
only when the resulting codec is delivered; an unknown native mapping still
reports an encoding error. UTF-32 is outside this pinned original catalog.
Invalid input to strict codecs still fails without replacing the live document,
its path, encoding, selection or Undo/Redo history.

## Chinese CNS and seven-bit stateful codecs

Chinese CNS preserves CP20000, its `x-Chinese-CNS` and `xchinesecns` aliases,
its identifier and its Chinese picker position independently of Big5 and
EUC-TW. Windows uses numeric CP20000 NLS. Linux has no matching converter and
uses independently captured original single/pair and reverse mappings. For
example, CNS C4 A1 is U+4E00, while Big5 C4 A1 is U+7E82; CNS A1 21 is U+4E42,
which EUC-TW encodes as 8E A2 A1 A1. Malformed pairs consume their non-NUL trail
and produce `?`; a NUL remains separate. Save substitution is per UTF-16 unit.
The [CNS fixtures](../tests/fixtures/encoding_321/README.md) retain original
Open, canonical Save, malformed/NUL/mixed-EOL, loss, and source/current captures.

UTF-7 preserves code page 65000, original persisted setting 8, `UTF-7`/`utf7`
aliases and Unicode grouping. HZ preserves CP52936, `HZ-GB-2312`/`hzgb2312`/`hz`
aliases and its separate Simplified Chinese identity. Their portable converters
preserve measured Windows state, escape, shift, truncated-input and NUL behavior;
HZ uses the independently captured CP20936 repertoire rather than a GBK alias.
The [UTF-7/HZ fixtures](../tests/fixtures/encoding_323/README.md) distinguish
independent original observations from numeric native conversion samples.

Two original defects are intentionally corrected with user approval. Original
HZ Save can write only NULs because its no-best-fit flag is invalid for CP52936;
this port writes the actual numeric flags-zero conversion bytes and retains
the existing loss confirmation/cancel flow. Cancel preserves source bytes and
editor state; Save Copy retains its existing empty-destination boundary.
Explicit UTF-7/HZ and ISO-2022 source selection also retains the requested
identity for malformed high-bit input instead of falling back to native ANSI.
Neither change adds an automatic encoding guess.

Internal Restart/New Window handoff now carries the last successful disk
read/write encoding separately when either that source or the current Save
format is UTF-7, HZ or one of the six ISO-2022 variants. It decodes with that
source, then applies the current encoding as the Save format. When Save Copy
replaces the open file, it updates this disk encoding without moving the
editor's save point. A copy to a separate file leaves it unchanged. Handoffs involving
neither a seven-bit source nor a seven-bit
current encoding retain their documented original behavior, including the
earlier multibyte cases. Public `-e` continues to select only the source encoding.

On Linux, undesignated high-bit ISO-2022 fragments remain original raw bytes,
including fragments that resemble valid UTF-8. Existing byte provenance carries
them through edits and Undo/Redo; Save, Save As, Save Copy and backups preserve
their literal values. They are not reinterpreted as CP936 or passed to the
Unicode encoder. This user-approved platform choice leaves Windows native
NLS/ACP behavior unchanged.

## Remaining Windows single-byte codecs

Windows-1253, Windows-1254, Windows-1255, Windows-1256, Windows-1257,
Windows-1258 and Windows-874 retain numeric settings 1253–1258 and 874 and
all pinned command-line aliases. Windows-874 uses the original short display
name TIS-620 and catalog identifier Windows-874. F8 reloads source bytes;
F9 and Default select the current/default identity. The current picker uses
the original Greek, Turkish, Hebrew, Arabic, Baltic and Northern European,
and Southeast Asia categories. Unicode and Western European remain first;
the other categories sort by their translated names as in the original.

All seven use the existing single-byte file lifecycle and warning flow.
The independent original all-256 captures in `tests/fixtures/encoding_314`
include NUL, every undefined byte and mixed controls. The Windows converters
map all 256 bytes exactly. Linux provides each named CP converter, with
focused compatibility mappings for Windows C1 controls and private-use
positions; CP1255 CA maps to U+05BA. CP1256 needs no compatibility mapping.
Every input byte round-trips, including the original private-use positions.
The existing inverse mapping implements no-best-fit saving and one question
mark per unsupported UTF-16 unit after confirmation, with no new detection
heuristics or converter dependencies.

The approved Cancel interaction for these codecs follows the existing shared
wxnotepad Save flow: Cancel in the loss warning returns immediately, preserving
text, history, format and disk. The pinned original instead opens Save As after
this Cancel; cancelling that second dialog has the same retained-state result.
The original capture verifies both stages independently. This specific dialog
difference is retained without changing the shared save behavior.

## Single-byte conversion and warnings

Windows-1250, Windows-1251, ISO-8859-1 and ISO-8859-15 retain their original
numeric settings identities 1250, 1251, 28591 and 28605, catalog aliases and
declaration precedence. Explicit ISO-8859-1 uses its complete ISO byte mapping,
including U+0080–U+009F. A sniffed ISO-8859-1/latin1 declaration still selects
Windows-1252 according to the original rule. Explicit command-line source
selection and numeric default settings preserve the ISO identity. ISO-8859-15
uses the original Latin-9 repertoire, with Euro at A4. Supporting the codecs
does not add new character-set guesses.

The existing single-byte converter supplies these repertoires. The original
all-256 application captures in `tests/fixtures/encoding_303` and independent
glibc comparison establish only six additional compatibility mappings:
CP1250 bytes 81, 83, 88, 90 and 98 and CP1251 byte 98 map to their same-valued
C1 controls. All 256 original input bytes round-trip in each of the four
encodings. Save inverts that repertoire and preserves the existing
no-best-fit loss warning and substitution per UTF-16 unit. Native ANSI remains
a separate format identity with its existing conversion/history rules.
Manual and periodic backups retain the original UTF-8 editor-buffer boundary
for explicit encodings, while ordinary Save, Save As, Save Copy and Restart
use the selected file codec.

New Window and Restart retain the original relaunch rules. When a Unicode
current encoding was selected after an explicit legacy source, the child
automatically detects the disk source again and then applies that Unicode
current encoding; it does not replay the parent's earlier `-e` argument.
For example, with default CP1252, a CP1250 source containing bytes 8A E8
opens as Šč in the parent, while selecting UTF-8 and opening a new window
loads those disk bytes as Šè before applying UTF-8. The parent text, format,
selection, history and original disk bytes remain unchanged by the handoff.

Windows-1252 and DOS-437 retain the original numeric settings identities 1252
and 437, aliases and declaration precedence. A sniffed ISO-8859-1 declaration
selects Windows-1252 as in the original. Native OEM retains settings identity 5.
The platform converter supplies the byte repertoire; the five nominally undefined
CP1252 bytes map to C1 controls as on Windows. Literal all-256 original fixtures
verify both complete mappings, including NUL, Euro, NBSP and box drawing.

Non-ANSI destinations retain the original warning at Save, substituting one
question mark per unsupported UTF-16 code unit only after acceptance. Save Copy
and failed/cancelled saves retain the live text, history and current identity.
Native ANSI uses its existing immediate conversion and history reset instead.
The shared original `MsgConv1`, `MsgConv2` and `MsgConv3` suppression keys persist
immediately, including when Cancel/No is chosen or SaveSettings is off. Value 1
accepts without showing the warning; value 2 disables its suppression checkbox.
The existing suppressible wx dialog supplies native buttons and checkboxes for
both search feedback and encoding warnings; ANSI keeps Yes/No and destination
loss keeps OK/Cancel.

## ISO and KOI8 byte identities

ISO-8859-2/3/4/5/6/7/8/9/10/13/14/16, Arabic logical 38596,
Hebrew logical 38598, KOI8-R 20866 and KOI8-U 21866 retain the original
numeric configuration, aliases, catalog identifiers and picker groups.
Ordinary and logical Arabic/Hebrew remain distinct identities, including
source/current restoration. Codec availability does not enable RTL layout.
The existing Open/reload/Save/Save As/Save Copy/backup and child-launch paths
use these identities without adding encoding guesses. ISO-8859-9 declarations
keep the original rewrite to Windows-1254; explicit ISO-8859-9 stays distinct.

For the twelve codecs available to the pinned original, independent all-byte
file captures preserve historical Windows mappings and undefined private-use
positions. Linux iconv differs at Greek, Hebrew and KOI8-U positions; the
shared codec corrects those exact observed positions. Automatic source
candidate validation retains the original rejection of undefined ISO bytes;
explicit source loads preserve their original private-use representations.

The user approved four extensions on 2026-11-30: Windows does not provide
28600/28604/28606/38596 converters on the observed host, and actual original
CLI/config paths fall back to ANSI. This port delivers ISO-8859-10/14/16 from
the Unicode Consortium mappings and Arabic logical 38596 from the original
ISO-8859-6 byte mapping, preserving its separate logical identity on both
platforms. The mapping sources, original-versus-platform evidence and the
extension decision are documented in
[the ISO/KOI8 fixtures](../tests/fixtures/encoding_315/README.md).
Unicode mapping data is distributed under
[the Unicode data license](../licenses/Unicode-Data.txt).

## Explicit OEM and DOS codecs

The original pages 850, 858, 852, 720, 864, 775, 855, 866, 863, 737, 869,
862, 861, 865, 860 and 857 are delivered with their original numeric settings,
command-line aliases, identifiers, labels and category groups. Explicit DOS
choices retain their own identity even when the system OEM input resolves to
the same page. OEM quick reload uses that system input; the original NFO/DIZ
filename preference remains DOS-437. Explicit source selection takes precedence.
No character-set detection heuristic is added.

Windows uses the pinned original's numeric NLS byte conversion. wxWidgets'
named-converter lookup does not supply most DOS pages on Windows and can
silently fall back to another encoding. Linux uses each exact CP converter
where available. CP720 is absent from iconv, so its original high-byte mapping
is supplied directly. Nineteen original positions override Linux differences:
CP864's percent sign, three C1 controls and three private-use positions;
CP869's nine C1 controls; and CP857's three private-use positions. No similarly
named Arabic, Greek or Turkish codec substitutes for a missing mapping.

Independent original Open/Save observations in `tests/fixtures/encoding_316`
retain all 256 bytes, their decoded UTF-8 and the actual reverse-save bytes.
Independent NLS checks found no additional lossless BMP mappings outside each
inverse repertoire. Save therefore reuses the shared inverse mapping and loss
confirmation, including one placeholder per unsupported UTF-16 code unit.
The existing immediate loss Cancel rule, source/current distinction, UTF-8
backup boundary, save-point and history rules apply. Packaged process cases
cover all three interface languages and both source/current directions across
Restart and New Window, checking actual disk bytes after Save.

## Macintosh single-byte codecs

The original Macintosh pages 10000, 10029, 10004, 10082, 10007, 10006,
10005, 10079, 10021, 10081, 10010 and 10017 retain their numeric settings,
aliases, identifiers, names and original category positions. The same source,
current and default encoding paths supply Open, F8/F9, Save variants, backups
and process restoration. No detection heuristic or macOS platform target is
added.

Independent original all-byte captures define the exact mappings, including
undefined private-use positions. Windows numeric NLS matches them. Linux iconv
lacks eleven exact CP names, and CP10007 differs at FF; the shared codec uses
the observed Macintosh high-byte mappings. Mac Hebrew and Mac Thai Save retain
the original canonical bytes for duplicate characters and NUL positions.
Strict weak/default/declaration candidates reject the original private-use
slots; explicit source selection preserves those characters. The existing
loss confirmation and one-placeholder-per-UTF-16-unit behavior remain in force.
See [the Macintosh fixtures](../tests/fixtures/encoding_317/README.md).

## EBCDIC file bytes and Unicode text

The six original EBCDIC identities are 37, 1140, 500, 870, 875 and 1026.
Their numeric defaults, original aliases, source/current identities, status
labels and identifiers use the existing file lifecycle. The IBM EBCDIC picker
group stays last, with the original six-entry order in all three interface
languages. No EBCDIC detection guess is added.

Windows uses each numeric NLS converter. Linux provides the exact IBM037,
CP1140, CP500, CP870, CP875 and CP1026 converters, with twelve independently
observed compatibility positions in CP870, CP875 and CP1026. CP37 and CP1140
differ at byte 9F: currency sign versus Euro. CP875's six undefined positions
decode as U+001A and save as 3F. Original strict default/declaration validation
accepts every byte in all six pages, including these CP875 positions.

All control bytes decode before editor newline handling. EBCDIC CRLF is 0D25,
LF is 25, TAB is 05 and space is 40. Byte 15 remains U+0085 and byte 0A remains
U+008E; newline conversion changes the decoded CR/LF characters and then
encodes the result. Loss confirmation replaces each unsupported UTF-16 unit
with the EBCDIC question mark at 6F, preserving rich editor text and history.
Save variants use the current encoding; explicit-legacy backups retain the
original UTF-8 editor-buffer boundary.

Independent original captures in tests/fixtures/encoding_322 cover every byte,
undefined positions, NUL, mixed controls, newline conversion, loss acceptance
and cancellation, and configured-default/declaration loading. The existing
packaged child-process flows preserve the separate source/current choices
through Restart and New Window.

For EBCDIC source bytes C1 9F 0D 25 and UTF-8 current encoding, a child using
default CP1252 loads ÁŸ followed by CR and a literal percent sign. Its EOL mode
is therefore CR, while the parent's decoded EBCDIC text uses CRLF. A legacy
current child also derives EOL mode from the newly decoded source. Independent
original parent/child captures specify this distinction; the process fixtures
assert the child's exact mode as well as its Save bytes and retained parent state.

## Macintosh CJK codecs

Mac Simplified Chinese 10008, Traditional Chinese 10002, Japanese 10001 and
Korean 10003 retain their original aliases, numeric settings, identifiers,
status names and category positions. Explicit source, current and default
choices use the existing Open, F8/F9, Save, Save As, Save Copy, backup and
process restoration workflows. No encoding-detection guess is added.

All four Windows converters are available on the measured host. Linux iconv
lacks the exact Macintosh CJK converters; both platforms use complete captured
Mac mappings. They preserve distinctions from GBK/Big5/CP932/CP949, including
Mac Japanese A0 as NBSP and Mac Korean C9 as NUL. Malformed pairs consume both
bytes except for a following NUL, and Japanese replacement uses U+30FB. Strict
candidate validation preserves the independently observed original rejected
positions. Canonical Save bytes and per-UTF-16-unit loss substitution come from
the original conversion behavior.

Source and current encodings remain independent across Restart and New Window.
An original CP10008 current-encoding child reinterpreting UTF-8 source can consume
the CR in a malformed pair and select LF; the retained original child buffer,
EOL mode and actual Save bytes specify that behavior. Ordinary explicit-legacy
backups retain the original UTF-8 editor-buffer boundary. See
[the Macintosh CJK fixtures](../tests/fixtures/encoding_320/README.md) for capture
provenance, platform capabilities and reproducible mapping generation.

## EUC-KR and Johab

EUC-KR (51949) and Johab (1361) retain separate original numeric settings,
identifiers, aliases and Korean picker entries. The original Korean order is
Unified Hangul Code, Johab, EUC Korean; the Simplified/Traditional Chinese
EUC labels are `EUC 韩语` and `EUC 韓語`. The existing source, current and default
encoding workflows supply explicit Open, command-line aliases, F8/F9, status,
Encoding Identifier, every Save variant, backup and process restoration.
No additional detection guess is introduced. Original CP949 aliases, including
`korean`, `ksx1001` and `ksc56011987`, keep selecting CP949; explicit `euc-kr`,
`euckr`, `cseuckr`, `Johab`, `johab`, `cp1361` and `ms1361` retain their own identities.

The pinned original's Windows converters provide both numeric pages. Linux
iconv supplies EUC-KR and CP1361/JOHAB, but no CP51949 name; measured undefined
and malformed inputs differ. Both platforms therefore use independently captured
original single-byte, valid-pair and canonical reverse mappings. For example,
EUC-KR `81 41` is U+0081 followed by A, while CP949 reads 갂. Johab represents
가 as `88 61`, versus EUC-KR/CP949 `B0 A1`. EUC-KR `C9 A1` produces NUL followed
by `?`, and `FE FE` produces U+F8EA twice. Strict weak/default/declaration
validation preserves the original validity rules; explicit Open retains the
original replacement and private-use behavior. A malformed lead consumes a
non-NUL trail; a following NUL remains a separate code unit.

The independent [original fixtures](../tests/fixtures/encoding_319/README.md)
retain all single-byte/two-byte Open and actual Save outputs, loss substitutions,
and real original source/current New Window observations. The generator uses
separate native API observations of all BMP encodes and all single/pair decodes,
checked against those original application captures. Save uses original canonical
bytes and one question mark per unrepresentable UTF-16 unit; cancellation remains
immediate and preserves disk, rich text, selection and history. Explicit-legacy
backups retain the existing UTF-8 buffer boundary.

When a UTF-8 source containing 가漢 plus CRLF is reopened using either Korean
current encoding, the original consumes CR as part of a malformed pair and the
child uses LF. Tests retain the independently captured child Unicode, LF mode
and canonical Save bytes (`EA B0 80 E6 BC 3F 0A`) for Restart and New Window,
while preserving the parent's current/source distinction and read-only state.


## Original EUC-JP (CP20932)

EUC Japanese retains the original numeric identity 20932, `euc-jp`, `eucjp`
and `ujis` aliases, Japanese picker position after Shift-JIS, identifier and
separate source/current choices. Explicit Open, F8, F9, numeric defaults,
Save variants, backups and process restoration share the existing lifecycle.
No additional automatic-detection heuristic is used.

Windows uses the original numeric NLS converter. Linux iconv does not provide
CP20932 or CP51932; generic EUC-JP and EUC-JP-MS have different byte framing.
The Linux codec reuses the common JIS repertoires with the independently
measured Windows extensions, private-use positions, canonical bytes and
undefined slots. The complete original single-byte, pair and SS3 input file,
its actual Open/Save output and every BMP scalar's actual Save bytes are
retained in [the CP20932 fixtures](../tests/fixtures/encoding_318/README.md).

CP20932 supports SS2 halfwidth characters at 8E A1–DF, but treats 8F as a
standalone U+008F control, not an SS3 introducer. 8F A1 A1 therefore decodes
as U+008F U+3000. 8F A2 AF becomes U+008F U+30FB and fails strict validation.
Its JIS X 0212 representation uses a lead A1–FE and a seven-bit trail 21–7E:
U+02D8 uses A2 2F and U+4E02 uses B0 21 in both directions. GNU EUC-JP uses
8F-prefixed triples instead. CP20932 also leaves A2 37 and A2 71 undefined,
where GNU EUC-JP assigns fullwidth tilde and numero sign. No similarly named
codec substitutes for these original semantics.

Malformed pairs consume their non-NUL trail together and decode as U+30FB;
a NUL trail remains a separate character. Explicit decoding preserves original
C1/private-use positions even when they cannot be saved without replacement.
Loss confirmation retains the existing immediate Cancel behavior and one
question mark per unsupported UTF-16 code unit. JIS X 0212 output itself does
not trigger loss confirmation. Rich editor text, selection, Undo/Redo and save
points retain the existing behavior. Explicit-legacy backups store the original
UTF-8 editor buffer.

Original New Window captures distinguish source and current codecs. An EUC-JP
source with UTF-8 current is re-detected with the child's defaults before that
current choice is restored. A UTF-8 source with EUC-JP current is reinterpreted
as CP20932 in the child. Its malformed/control characters can require loss
confirmation and canonicalize on Save; tests assert the original child's real
bytes instead of assuming a round trip.

## Original ISO-2022 Korean and Chinese variants

ISO 2022 Korean (50225), Simplified Chinese ISO 2022 (50227), and Traditional
Chinese ISO 2022 (50229) preserve separate numeric settings, original aliases,
encoding identifiers, picker groups and status identities. They share the
existing explicit Open, F8/F9, default, Save/As/Copy, backup and process flows.
No additional detection heuristic is introduced. ASCII-as-UTF-8 preferences
continue to apply to automatically opened seven-bit files.

Windows uses each original numeric NLS converter, including its actual native
ANSI fallback for raw high-bit input. Linux uses the captured original state
and repertoire mappings, rather than aliasing GNU ISO-2022-CN or KR. Korean,
GB, both CNS planes and original Japanese designations retain state across
lines; original malformed and embedded-NUL behavior is covered by independent
[original file observations](../tests/fixtures/encoding_325/README.md).

On Linux, bytes outside designated character sets remain literal raw bytes.
Existing editor byte provenance follows those fragments through edits and Undo,
and Save, Save As, Save Copy and backups preserve their actual values. This
also covers raw fragments that happen to look like valid UTF-8. They are never
passed to the Unicode encoder. This platform distinction avoids imposing one
Windows machine's ANSI codepage on Linux. Windows retains true NLS behavior.

These original zero-flags encodings silently substitute unsupported characters;
they do not show a loss confirmation. Supplementary characters use two question
marks. Canonical Save retains each variant's own designation and shift bytes,
including CP50229's distinct CNS plane transitions and the original absence of
a final shift-in byte. Internal Restart/New Window carries actual disk source
separately from the current Save format for the newly delivered seven-bit codecs.
