"""Native numeric conversion counterparts for original file samples and approved fixes."""

import ctypes as c
import json
import sys
from pathlib import Path


def main():
    original, output = map(Path, sys.argv[1:3])
    output.mkdir(parents=True, exist_ok=False)
    kernel = c.WinDLL("kernel32")
    kernel.MultiByteToWideChar.argtypes = [c.c_uint, c.c_uint, c.c_void_p, c.c_int, c.c_void_p, c.c_int]
    kernel.WideCharToMultiByte.argtypes = [
        c.c_uint,
        c.c_uint,
        c.c_void_p,
        c.c_int,
        c.c_void_p,
        c.c_int,
        c.c_void_p,
        c.c_void_p,
    ]
    wide = c.create_unicode_buffer(1000)
    encoded = c.create_string_buffer(10000)
    report = json.loads((original / "original.json").read_text(encoding="utf8"))
    for page in report["pages"]:
        numeric = page["page"]
        rows = []
        for data in [b"", b"ASCII", *(bytes.fromhex(row["input"]) for row in page["samples"])]:
            count = kernel.MultiByteToWideChar(numeric, 0, data, len(data), wide, len(wide)) if data else 0
            text = wide[:count].encode("utf-16le", "surrogatepass").decode("utf-16le", "replace")
            units = text.encode("utf-16le")
            size = (
                kernel.WideCharToMultiByte(numeric, 0, units, len(units) // 2, encoded, len(encoded), None, None)
                if units
                else 0
            )
            rows.append(data.hex() + "\t" + text.encode().hex() + "\t" + c.string_at(encoded, size).hex())
        (output / f"cp{numeric}.files.tsv").write_text("\n".join(rows) + "\n", encoding="utf8", newline="\n")
    print("Captured exact numeric native file Open/Save counterparts for approved differences", flush=True)


if __name__ == "__main__":
    main()
