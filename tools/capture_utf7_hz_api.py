"""Independently inventory exact Windows CP65000/52936 native conversion."""

import ctypes as c
import json
import sys
from pathlib import Path


def main():
    output = Path(sys.argv[1]).resolve()
    output.mkdir(parents=True, exist_ok=False)
    kernel = c.WinDLL("kernel32", use_last_error=True)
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
    target = c.create_unicode_buffer(100)
    encoded = c.create_string_buffer(1000000)

    def decode(page, data):
        size = kernel.MultiByteToWideChar(page, 0, data, len(data), target, len(target))
        return target[:size]

    for page in (65000, 52936, 20936):
        rows = []
        for scalar in range(65536):
            if 0xD800 <= scalar <= 0xDFFF:
                continue
            data = chr(scalar).encode("utf-16le")
            size = kernel.WideCharToMultiByte(page, 0, data, 1, encoded, len(encoded), None, None)
            rows.append([scalar, c.string_at(encoded, size).hex()])
        (output / f"cp{page}.encode.json").write_text(json.dumps(rows), encoding="utf8")
        rows = [[value, decode(page, bytes([value]))] for value in range(256)]
        (output / f"cp{page}.singles.json").write_text(json.dumps(rows), encoding="utf8")
        bmp = "".join(chr(value) for value in range(65536) if not 0xD800 <= value <= 0xDFFF)
        data = bmp.encode("utf-16le")
        size = kernel.WideCharToMultiByte(page, 0, data, len(data) // 2, encoded, len(encoded), None, None)
        (output / f"cp{page}.bmp.bin").write_bytes(c.string_at(encoded, size))
        if page == 52936:
            rows = []
            for text in (
                "中文\r\n",
                "A+~中😀\r\nA\0B\nC\r",
                "中\u0080文",
                "中\u0080A",
                "\u0080",
                "\u0080X",
                "中~文",
                "中+文",
                "中😀文",
                "中\0文",
                "中\n文",
            ):
                data = text.encode("utf-16le")
                size = kernel.WideCharToMultiByte(page, 0, data, len(data) // 2, encoded, len(encoded), None, None)
                rows.append([text, c.string_at(encoded, size).hex()])
            (output / "hz.encode-cases.json").write_text(json.dumps(rows), encoding="utf8")
    for mode, prefix in (("ascii", b""), ("shifted", b"~{")):
        rows = [[value, decode(52936, prefix + value.to_bytes(2, "big"))] for value in range(65536)]
        (output / f"hz.{mode}.pairs.json").write_text(json.dumps(rows), encoding="utf8")
    rows = [[value, decode(20936, value.to_bytes(2, "big"))] for value in range(65536)]
    (output / "gb2312.pairs.json").write_text(json.dumps(rows), encoding="utf8")
    samples = []
    for first in (0, 1, 10, 13, 32, 33, 65, 86, 126, 127, 128, 129, 161, 255):
        for second in (0, 1, 10, 13, 32, 33, 65, 80, 126, 127, 128, 161, 255):
            data = b"~{" + bytes([first, second]) + b"VP~}Z"
            samples.append([data.hex(), decode(52936, data)])
    (output / "hz.boundaries.json").write_text(json.dumps(samples), encoding="utf8")
    samples = []
    for data in (
        b"\xff\x80+//8-",
        b"+A",
        b"+AA",
        b"+AAA",
        b"+AAB",
        b"+AABA",
        b"+AABA!",
        b"+2AA-",
        b"+3gA-",
        b"+2D3eAA-",
        b"+AEE\0X",
        b"+!",
        b"++-",
        b"+--",
    ):
        samples.append([data.hex(), decode(65000, data)])
    (output / "utf7.boundaries.json").write_text(json.dumps(samples), encoding="utf8")
    print("Captured native CP65000/52936 singles, BMP reverse maps and complete HZ pairs", flush=True)


if __name__ == "__main__":
    main()
