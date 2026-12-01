"""Generate the two exact NLS planes missing from existing portable codecs."""

import argparse
import json
from pathlib import Path


def array(lines, name, values, type_name):
    lines.append(f"constexpr std::array<{type_name}, {len(values)}> {name} = {{{{")
    for index in range(0, len(values), 16):
        lines.append("    " + ", ".join(f"0x{value:04x}" for value in values[index : index + 16]) + ",")
    lines.append("}};")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    lines = [
        "// Independent Windows NLS observations; see tests/fixtures/encoding_325/README.md.",
        "// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.",
    ]
    for page in (20936, 20000):
        data = json.loads((args.capture / f"cp{page}.decode.json").read_text(encoding="utf8"))
        array(lines, f"iso2022Page{page}Leads", [int(value in data["leads"]) for value in range(256)], "unsigned char")
        array(lines, f"iso2022Page{page}Singles", [ord(text) for text in data["single"]], "char16_t")
        pairs = [ord("?")] * (94 * 256)
        for value, text in data["pair"]:
            if value % 256:
                assert len(text) == 1
                pairs[value - 0xA100] = ord(text)
        array(lines, f"iso2022Page{page}Pairs", pairs, "char16_t")
    args.output.write_text("\n".join(lines) + "\n", encoding="utf8")


if __name__ == "__main__":
    main()
