"""Materialize public conversion cases from independent original/native captures."""

import json
import shutil
import sys
from pathlib import Path

ORIGINAL_CAPTURE = "original.json"
HZ_ENCODE_CASES = "hz.encode-cases.json"


def scalar_utf8(text):
    return text.encode("utf-16le", "surrogatepass").decode("utf-16le", "replace").encode().hex()


def native_decode_rows(native, page):
    rows = []
    for value, text in json.loads((native / f"cp{page}.singles.json").read_text(encoding="utf8")):
        rows.append((bytes([value]).hex(), scalar_utf8(text)))
    if page == 52936:
        for mode, prefix in (("ascii", ""), ("shifted", "7e7b")):
            for value, text in json.loads((native / f"hz.{mode}.pairs.json").read_text(encoding="utf8")):
                rows.append((prefix + value.to_bytes(2, "big").hex(), scalar_utf8(text)))
    boundary = "utf7.boundaries.json" if page == 65000 else "hz.boundaries.json"
    for data, text in json.loads((native / boundary).read_text(encoding="utf8")):
        rows.append((data, scalar_utf8(text)))
    return rows


def main():
    original, native, destination = map(Path, sys.argv[1:4])
    destination.mkdir(parents=True, exist_ok=True)
    report = json.loads((original / ORIGINAL_CAPTURE).read_text(encoding="utf8"))
    (destination / ORIGINAL_CAPTURE).write_text(
        (original / ORIGINAL_CAPTURE).read_text(encoding="utf8"), encoding="utf8", newline="\n"
    )
    for page in (65000, 52936):
        rows = native_decode_rows(native, page)
        for data in next(row for row in report["pages"] if row["page"] == page)["samples"]:
            if data["before"]["codepage"] == 65001:
                rows.append((data["input"], data["before"]["hex"]))
        (destination / f"cp{page}.decode.tsv").write_text(
            "\n".join(data + "\t" + text for data, text in rows) + "\n", encoding="utf8", newline="\n"
        )
        shutil.copy2(original / f"cp{page}.bmp.utf8", destination / f"cp{page}.bmp.utf8")
        shutil.copy2((original if page == 65000 else native) / f"cp{page}.bmp.bin", destination / f"cp{page}.bmp.bin")
    (destination / HZ_ENCODE_CASES).write_text(
        (native / HZ_ENCODE_CASES).read_text(encoding="utf8"), encoding="utf8", newline="\n"
    )
    rows = json.loads((native / HZ_ENCODE_CASES).read_text(encoding="utf8"))
    (destination / "hz.encode.tsv").write_text(
        "\n".join(text.encode().hex() + "\t" + data for text, data in rows) + "\n", encoding="utf8", newline="\n"
    )


if __name__ == "__main__":
    main()
