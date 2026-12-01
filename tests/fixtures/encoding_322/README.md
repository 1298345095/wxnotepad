# Original EBCDIC file fixtures

Authority: Notepad4 89b8b36e0ee2c23f73be922315f17261ccfbbe1a.
Original executable SHA-256:
1425c9a4b5ab2ea1fa3ba088f38dd987b763b7b8feff23dde6243f7855e86a78.

tests/reference_capture/capture_ebcdic.py uses the existing original capture
flow: isolated portable copy, owned private desktop, public editor messages
and actual Save commands. Pass the original executable and a fresh output path.
Raw states, hashes, loss-warning Cancel/accept observations and declarations
are retained under F:/wxnotepad-evidence/mac-ebcdic-codecs-2026-11-30/322/original-01.
Expected files are copied from original observations; wxnotepad never generates them.

all256.bin contains every possible input byte. Each cp*.utf8 is the original
Unicode editor buffer including NUL and every undefined position.
*.saved.bin is actual Save output. CP875 bytes DC/E1/EC/ED/FC/FD decode as
U+001A and save as 3F; the other five pages round-trip every byte.
*.loss.bin is accepted Save for A€∞Ā中😀 followed by U+E000 and CRLF.
EBCDIC uses 6F for each unrepresentable UTF-16 unit, C1 for A and 0D25 for CRLF.
The Euro at 9F belongs to CP1140; CP37 retains U+00A4 there.

capture_ebcdic_controls.py observes NUL, TAB, space, mixed EBCDIC CRLF/LF/CR,
NEL (15) and raw byte 0A. controls.bin, *.controls.utf8,
*.controls.saved.bin, *.lf.utf8 and *.lf.saved.bin come from the
original file open, LF menu command and actual Save. NEL remains U+0085 and
raw 0A remains U+008E: newline conversion operates on decoded Unicode.
Raw observations live in 322/original-controls-01.

Independent NLS inventories agree with all six original decodes, accept every
byte with MB_ERR_INVALID_CHARS and find no additional lossless BMP encodes
outside the inverse repertoire. Linux supplies the exact IBM037 and CP1140,
CP500, CP870, CP875 and CP1026 converters. Twelve observed positions differ:
one CP870, nine CP875 and two CP1026 positions. Focused compatibility mappings
retain the original meanings rather than substituting another code page.

capture_ebcdic_current.py records original F9 and New Window source/current
handoffs. The process tests retain the original distinction: a Unicode-current
child re-detects the disk source using default CP1252, whereas a legacy-current
child reloads disk bytes with that explicit page. Restart uses the same paths.

Original loss Cancel shows Save As after the warning; cancelling both retains
text, selection, Undo/Redo, readonly state, save point, EOL and disk.
The approved shared wxnotepad rule returns immediately after loss Cancel and
preserves the same state; see docs/encoding.md.

capture_ebcdic_candidates.py independently opens all 256 bytes through configured
defaults and ASCII encoding declarations. The *.default.* and *.declaration.*
fixtures retain their original input, editor Unicode and actual Save output.
All CP875 undefined bytes are accepted in both strict candidate paths, matching
the separate NLS MB_ERR_INVALID_CHARS inventory. Original observations live in
322/original-candidates-01. Final nonASCII source/current observations are in
322/original-current-04; the earlier AB probes also record the original ASCII
shortcut, which is not substituted for the nonASCII process cases.

Both nonASCII source/current directions independently record original child
EOL mode 1 (CR), while parents use mode 0 (CRLF). For Unicode-current handoff,
source 0D25 becomes CP1252 CR + literal percent sign; for legacy-current
handoff the UTF-8 source's raw 0A becomes U+008E. Process expectations explicitly
assert this original EOL difference rather than dropping the EOL assertion.
