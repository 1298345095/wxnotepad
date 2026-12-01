"""Original Mac CJK configuration, CLI source and current encoding handoffs."""

import argparse
import json
from pathlib import Path

import single_byte_encoding_process as lifecycle
from cjk_current_process_helpers import CurrentEncodingCase, run_current_handoffs

# Literal pinned-original Open and CP1252-default Unicode-current child observations.
CODECS = (
    (10008, "x-mac-chinesesimp", b"\xb0\xa1\xb0\xa2\r\n", "啊阿\r\n", "°¡°¢\r\n"),
    (10002, "x-mac-chinesetrad", b"\xa4\xa2\xa4\xa3\r\n", "丐不\r\n", "¤¢¤£\r\n"),
    (10001, "x-mac-japanese", b"\x82\xa0\x82\xa2\r\n", "あい\r\n", "‚\xa0‚¢\r\n"),
    (10003, "x-mac-korean", b"\xb0\xa1\xb0\xa2\r\n", "가각\r\n", "°¡°¢\r\n"),
)


def current(args):
    fixtures = Path(__file__).parent / "fixtures/encoding_320"
    observations = json.loads((fixtures / "current.json").read_text(encoding="utf-8"))

    def cases():
        for page, _, original_bytes, text, _ in CODECS:
            original = next(row for row in observations if row["page"] == page and row["kind"] == "legacy-current")
            yield CurrentEncodingCase(
                page=page,
                source=text.encode(),
                parent_saved=original_bytes,
                child_utf8=(fixtures / f"cp{page}.current.utf8").read_bytes(),
                child_saved=(fixtures / f"cp{page}.current.saved.bin").read_bytes(),
                child_eol_mode=str(original["child"]["eol"]),
            )

    run_current_handoffs(
        args,
        cases(),
        temporary_prefix="mac-cjk-current-",
        configuration="DefaultEncoding=1252\nFileWatchingMode=0\n",
        cleanup_message="Owned Mac CJK current cleanup",
        success_message="PASS: CP{page} {transition} original current/source decoding and real Save bytes",
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    parser.add_argument("--current", action="store_true")
    args = parser.parse_args()
    if args.current:
        current(args)
    else:
        lifecycle.CODECS = CODECS
        lifecycle.run(args)
