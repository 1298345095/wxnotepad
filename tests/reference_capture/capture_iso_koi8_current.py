"""Capture available original ISO/KOI8 source/current identities through F9 and New Window."""

import sys
from pathlib import Path

from capture_remaining_windows_current import main

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from iso_koi8_encoding_process import CODECS  # noqa: E402 -- Literal samples from the shared fixture.

INDICES = {
    28592: 24,
    28593: 25,
    28594: 26,
    28595: 27,
    28596: 28,
    28597: 29,
    28598: 30,
    28599: 31,
    28603: 33,
    38598: 44,
    20866: 38,
    21866: 39,
}


if __name__ == "__main__":
    main(
        tuple((page, alias, legacy, text, INDICES[page]) for page, alias, legacy, text, _ in CODECS if page in INDICES),
        desktop_prefix="iso-koi8-current-",
    )
