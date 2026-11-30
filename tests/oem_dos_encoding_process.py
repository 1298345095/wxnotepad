"""Sixteen OEM/DOS packaged config, CLI and source/current process lifecycles."""

import argparse
from pathlib import Path

import remaining_windows_current_process as current
import single_byte_encoding_process as lifecycle

# Literal byte and child-text observations from the pinned original capture.
CODECS = (
    (850, "IBM850", b"\x80\x82\r\n", "Çé\r\n", "€‚\r\n"),
    (858, "IBM858", b"\x80\x82\r\n", "Çé\r\n", "€‚\r\n"),
    (852, "IBM852", b"\x80\x82\r\n", "Çé\r\n", "€‚\r\n"),
    (720, "DOS-720", b"\xa0\xa1\r\n", "بة\r\n", "\xa0¡\r\n"),
    (864, "IBM864", b"\xc7\xc8\r\n", "ﺍﺑ\r\n", "ÇÈ\r\n"),
    (775, "IBM775", b"\x80\x82\r\n", "Ćé\r\n", "€‚\r\n"),
    (855, "IBM855", b"\x80\x82\r\n", "ђѓ\r\n", "€‚\r\n"),
    (866, "CP866", b"\x80\x82\r\n", "АВ\r\n", "€‚\r\n"),
    (863, "IBM863", b"\x80\x82\r\n", "Çé\r\n", "€‚\r\n"),
    (737, "IBM737", b"\x80\x82\r\n", "ΑΓ\r\n", "€‚\r\n"),
    (869, "IBM869", b"\x86\x9b\r\n", "Άά\r\n", "†›\r\n"),
    (862, "DOS-862", b"\x80\x82\r\n", "אג\r\n", "€‚\r\n"),
    (861, "IBM861", b"\x80\x82\r\n", "Çé\r\n", "€‚\r\n"),
    (865, "IBM865", b"\x80\x82\r\n", "Çé\r\n", "€‚\r\n"),
    (860, "IBM860", b"\x80\x82\r\n", "Çé\r\n", "€‚\r\n"),
    (857, "IBM857", b"\x80\x82\r\n", "Çé\r\n", "€‚\r\n"),
)
PAGES_PER_GROUP = 4


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    parser.add_argument("--group", required=True, type=int, choices=range(4))
    parser.add_argument("--current", action="store_true")
    args = parser.parse_args()
    start = args.group * PAGES_PER_GROUP
    codecs = CODECS[start : start + PAGES_PER_GROUP]
    if args.current:
        current.run(args, codecs=codecs, fixtures=Path(__file__).parent / "fixtures/encoding_316")
    else:
        lifecycle.CODECS = codecs
        lifecycle.run(args)
