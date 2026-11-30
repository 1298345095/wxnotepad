"""Twelve Macintosh packaged config, CLI and source/current process lifecycles."""

import argparse
from pathlib import Path

import remaining_windows_current_process as current
import single_byte_encoding_process as lifecycle

# Literal bytes and Unicode independently observed from the pinned original.
CODECS = (
    (10000, "Macintosh", b"\x80\x81\r\n", "ÄÅ\r\n", "€\u0081\r\n"),
    (10029, "maclatin2", b"\x80\x81\r\n", "ÄĀ\r\n", "€\u0081\r\n"),
    (10004, "x-mac-arabic", b"\x80\x81\r\n", "Ä\xa0\r\n", "€\u0081\r\n"),
    (10082, "x-mac-croatian", b"\x80\x81\r\n", "ÄÅ\r\n", "€\u0081\r\n"),
    (10007, "x-mac-cyrillic", b"\x80\x81\r\n", "АБ\r\n", "€\u0081\r\n"),
    (10006, "x-mac-greek", b"\x80\x81\r\n", "Ä¹\r\n", "€\u0081\r\n"),
    (10005, "x-mac-hebrew", b"\x80\x81\r\n", "ÄÅ\r\n", "€\u0081\r\n"),
    (10079, "x-mac-icelandic", b"\x80\x81\r\n", "ÄÅ\r\n", "€\u0081\r\n"),
    (10021, "x-mac-thai", b"\x80\x81\r\n", "«»\r\n", "€\u0081\r\n"),
    (10081, "x-mac-turkish", b"\x80\x81\r\n", "ÄÅ\r\n", "€\u0081\r\n"),
    (10010, "x-mac-romanian", b"\x80\x81\r\n", "ÄÅ\r\n", "€\u0081\r\n"),
    (10017, "x-mac-ukrainian", b"\x80\x81\r\n", "АБ\r\n", "€\u0081\r\n"),
)
PAGES_PER_GROUP = 4


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    parser.add_argument("--group", required=True, type=int, choices=range(3))
    parser.add_argument("--current", action="store_true")
    args = parser.parse_args()
    start = args.group * PAGES_PER_GROUP
    codecs = CODECS[start : start + PAGES_PER_GROUP]
    if args.current:
        current.run(args, codecs=codecs, fixtures=Path(__file__).parent / "fixtures/encoding_317")
    else:
        lifecycle.CODECS = codecs
        lifecycle.run(args)
