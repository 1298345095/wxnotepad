"""Record Windows Macintosh CJK conversion tables independently of wxnotepad."""

import ctypes as c
import json
import sys
from pathlib import Path

MB_ERR_INVALID_CHARS = 0x8
WC_NO_BEST_FIT_CHARS = 0x400


def main():
    output = Path(sys.argv[1])
    output.mkdir(parents=True)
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
    summary = []
    for page in (10008, 10002, 10001, 10003):
        leads = [value for value in range(256) if kernel.IsDBCSLeadByteEx(page, value)]
        text = c.create_unicode_buffer(8)
        encoded = c.create_string_buffer(16)

        def decode(data, strict=False):
            size = kernel.MultiByteToWideChar(
                page, MB_ERR_INVALID_CHARS if strict else 0, data, len(data), text, len(text)
            )
            return text[:size] if size else None

        singles = [decode(bytes([value])) for value in range(256)]
        strict_singles = [decode(bytes([value]), True) for value in range(256)]
        pairs = {}
        strict_pairs = {}
        for lead in leads:
            for trail in range(256):
                key = lead * 256 + trail
                pairs[key] = decode(bytes([lead, trail]))
                strict_pairs[key] = decode(bytes([lead, trail]), True)
        reverse = {}
        no_best_fit = {}
        for value in range(65536):
            if 0xD800 <= value < 0xE000:
                continue
            scalar = chr(value)
            used = c.c_int()
            size = kernel.WideCharToMultiByte(
                page, WC_NO_BEST_FIT_CHARS, scalar, 1, encoded, len(encoded), None, c.byref(used)
            )
            if not used.value and size:
                no_best_fit[value] = encoded.raw[:size].hex()
                size = kernel.WideCharToMultiByte(page, 0, scalar, 1, encoded, len(encoded), None, None)
                reverse[value] = encoded.raw[:size].hex()
        row = {
            "page": page,
            "available": bool(kernel.IsValidCodePage(page)),
            "leads": leads,
            "single": singles,
            "strict_single": strict_singles,
            "pair": pairs,
            "strict_pair": strict_pairs,
            "encode": reverse,
            "no_best_fit": no_best_fit,
        }
        (output / f"cp{page}.json").write_text(json.dumps(row, ensure_ascii=True), encoding="utf-8")
        strict_validity = bytes(value is not None for value in strict_singles)
        strict_validity += bytes(decode(value.to_bytes(2, "big"), True) is not None for value in range(65536))
        (output / f"cp{page}.strict.bin").write_bytes(strict_validity)
        summary.append(
            {
                "page": page,
                "available": row["available"],
                "leads": leads,
                "single_80_ff": singles[128:],
                "pair_lengths": sorted({len(s) for s in pairs.values() if s}),
                "invalid_pair_outputs": sorted({s for k, s in pairs.items() if strict_pairs[k] is None}),
                "encode_count": len(reverse),
                "zero_flag_differences": [value for value in reverse if reverse[value] != no_best_fit[value]],
            }
        )
    (output / "summary.json").write_text(json.dumps(summary, ensure_ascii=True, indent=2), encoding="utf-8")
    print(json.dumps(summary, ensure_ascii=True, indent=2))


if __name__ == "__main__":
    main()
