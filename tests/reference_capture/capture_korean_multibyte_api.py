"""Independently measure the Windows conversion sequence used by pinned original Open/Save."""

import argparse
import ctypes as c
import json
from pathlib import Path

MB_ERR_INVALID_CHARS = 0x00000008
WC_NO_BEST_FIT_CHARS = 0x00000400


def capture(output):
    output.mkdir(parents=True, exist_ok=False)
    kernel = c.WinDLL("kernel32")
    kernel.MultiByteToWideChar.argtypes = [c.c_uint, c.c_ulong, c.c_char_p, c.c_int, c.c_void_p, c.c_int]
    kernel.WideCharToMultiByte.argtypes = [
        c.c_uint,
        c.c_ulong,
        c.c_wchar_p,
        c.c_int,
        c.c_void_p,
        c.c_int,
        c.c_void_p,
        c.c_void_p,
    ]
    rows = {}
    for page in (51949, 1361, 949):

        def decode(data, flags=0):
            destination = c.create_unicode_buffer(16)
            size = kernel.MultiByteToWideChar(page, flags, data, len(data), destination, 16)
            return destination[:size]

        def encode(text, flags=WC_NO_BEST_FIT_CHARS):
            destination = c.create_string_buffer(32)
            loss = c.c_int()
            size = kernel.WideCharToMultiByte(
                page, flags, text, len(text.encode("utf-16-le")) // 2, destination, 32, None, c.byref(loss)
            )
            return destination.raw[:size], bool(loss.value)

        samples = (
            b"\xb0\xa1",
            b"\x81\x41",
            b"\xf9\xd3",
            b"\x88\x61",
            b"\x88\x20",
            b"\xb0\x20",
            b"\x81\x20",
            b"\xa1\x41",
            b"\x80",
            b"\xff",
            b"\xc9\xa1",
            b"\xfe\xfe",
            b"A\x81\0B",
            b"A\xa1\0B",
        )
        rows[page] = {
            "valid": bool(kernel.IsValidCodePage(page)),
            "samples": {data.hex(): [decode(data), decode(data, MB_ERR_INVALID_CHARS)] for data in samples},
            "encode": {text: [encode(text)[0].hex(), encode(text)[1]] for text in ("가갂漢", "A€∞Ā中😀\ue000\r\n")},
            "leads": [value for value in range(256) if kernel.IsDBCSLeadByteEx(page, value)],
        }
        assert rows[page]["valid"]
        if page == 949:
            continue
        pairs, strict, reverse = [], [], []
        for value in range(65536):
            data = value.to_bytes(2, "big")
            pairs.append(decode(data))
            strict.append(bool(decode(data, MB_ERR_INVALID_CHARS)))
            if 0xD800 <= value <= 0xDFFF:
                reverse.append(None)
            else:
                encoded, loss = encode(chr(value))
                normal, _ = encode(chr(value), 0)
                reverse.append([encoded.hex(), loss, normal.hex()])
        data = {
            "single": [decode(bytes([value])) for value in range(256)],
            "single_strict": [bool(decode(bytes([value]), MB_ERR_INVALID_CHARS)) for value in range(256)],
            "pairs": pairs,
            "strict": strict,
            "encode": reverse,
        }
        (output / f"cp{page}.api.json").write_text(json.dumps(data), encoding="utf-8")
    (output / "api-summary.json").write_text(json.dumps(rows, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(rows, indent=2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    capture(parser.parse_args().output)
