"""Six EBCDIC packaged config, CLI and source/current process lifecycles."""

import argparse
from pathlib import Path

import remaining_windows_current_process as current
import single_byte_encoding_process as lifecycle

# Literal byte and child-text observations from the pinned original capture.
CODECS = (
    (37, "ebcdiccpca", b"\xc1\x9f\x0d\x25", "A¤\r\n", "ÁŸ\r%"),
    (1140, "ibm1140", b"\xc1\x9f\x0d\x25", "A€\r\n", "ÁŸ\r%"),
    (500, "ibm500", b"\xc1\x9f\x0d\x25", "A¤\r\n", "ÁŸ\r%"),
    (870, "ebcdiccproece", b"\xc1\x9f\x0d\x25", "A¤\r\n", "ÁŸ\r%"),
    (875, "xebcdicgreekmodern", b"\xc1\x9f\x0d\x25", "Aμ\r\n", "ÁŸ\r%"),
    (1026, "csibm1026", b"\xc1\x9f\x0d\x25", "A¤\r\n", "ÁŸ\r%"),
)
PAGES_PER_GROUP = 3
ORIGINAL_CHILD_EOL_MODE = "1"  # Scintilla CR; independent original parent/child captures.


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    parser.add_argument("--group", required=True, type=int, choices=range(2))
    parser.add_argument("--current", action="store_true")
    args = parser.parse_args()
    start = args.group * PAGES_PER_GROUP
    codecs = CODECS[start : start + PAGES_PER_GROUP]
    if args.current:
        current.run(
            args,
            codecs=codecs,
            fixtures=Path(__file__).parent / "fixtures/encoding_322",
            child_eol_mode=ORIGINAL_CHILD_EOL_MODE,
        )
    else:
        lifecycle.CODECS = codecs
        # Original 0D25 bytes become CR + literal % when the child re-detects
        # the EBCDIC source as default CP1252 before applying UTF-8 current.
        lifecycle.run(args, source_current_child_eol=ORIGINAL_CHILD_EOL_MODE)
