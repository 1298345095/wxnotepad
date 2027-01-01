"""Generate original CP50225/50227/50229 scalar mappings from independent NLS capture."""

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.common.report_paths import report_path  # noqa: E402 -- Initialize the repository root path first.


def scalar_mappings(data, designation):
    rows = []
    for scalar, encoded in data:
        value = bytes.fromhex(encoded)
        if value == b"?":
            continue
        if len(value) == 7:
            assert value[:5] in (
                bytes([0x1B, 0x24, 0x29, designation, 0x0E]),
                bytes([0x1B, 0x24, 0x2A, 0x48, 0x0E]),
            )
            packed = 0x8000 | int.from_bytes(value[5:], "big")
            if value[2] == 0x2A:
                packed |= 0x10000
        else:
            assert len(value) == 1
            packed = value[0]
        rows.append((scalar, packed))
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    output = report_path(args.output, Path.cwd().resolve())
    lines = [
        "// Independent zero-flags Windows NLS observations; see encoding_325/README.md.",
        "// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.",
        "struct Iso2022ScalarMapping { unsigned scalar; unsigned encoded; };",
    ]
    for page, designation in ((50225, 0x43), (50227, 0x41), (50229, 0x47)):
        data = json.loads((args.capture / f"cp{page}.encode.json").read_text(encoding="utf8"))
        rows = scalar_mappings(data, designation)
        lines.append(f"constexpr std::array<Iso2022ScalarMapping, {len(rows)}> iso2022Page{page} = {{{{")
        for index in range(0, len(rows), 6):
            lines.append(
                "    "
                + ", ".join(f"{{0x{scalar:04x}, 0x{value:04x}}}" for scalar, value in rows[index : index + 6])
                + ","
            )
        lines.append("}};")
    output.write_text("\n".join(lines) + "\n", encoding="utf8")


if __name__ == "__main__":
    main()
