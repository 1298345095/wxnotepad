"""Approved separate actual disk source and ISO-2022-JP current Save handoff."""

import argparse
from pathlib import Path

from cjk_current_process_helpers import CurrentEncodingCase, run_current_handoffs
from iso2022_jp_process import OBSERVATIONS


def run(args):
    def cases():
        for row in OBSERVATIONS:
            if row["kind"] != "unicode-current":
                continue
            text = bytes.fromhex(row["parent"]["hex"])
            saved = bytes.fromhex(row["source"])
            yield CurrentEncodingCase(row["page"], text, saved, text, saved, "0")

    run_current_handoffs(
        args,
        cases(),
        temporary_prefix="iso2022-jp-current-",
        configuration="DefaultEncoding=1252\nFileWatchingMode=0\n",
        cleanup_message="Owned ISO-2022-JP separate source/current cleanup",
        success_message="PASS: CP{page} {transition} actual UTF-8 source, ISO current, read-only and exact saved bytes",
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    run(parser.parse_args())
