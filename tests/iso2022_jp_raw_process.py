"""Approved Linux literal-byte policy through all three ISO-JP process handoffs."""

import argparse
from pathlib import Path

from iso2022_jp_process import ALIASES, OBSERVATIONS
from iso2022_raw_process_helpers import RawIsoCase, run_raw_handoffs


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    args = parser.parse_args()
    raw = bytes.fromhex("80c2a3ff")
    cases = [
        RawIsoCase(
            row["page"],
            ALIASES[row["page"]],
            bytes.fromhex(row["source"]) + raw,
            bytes.fromhex(row["parent"]["hex"]) + raw,
            bytes.fromhex(row["source"]) + raw,
        )
        for row in OBSERVATIONS
        if row["kind"] == "unicode-current"
    ]
    run_raw_handoffs(args, cases)
