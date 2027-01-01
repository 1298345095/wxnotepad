"""Record Windows Macintosh CJK conversion tables independently of wxnotepad."""

import ctypes as c
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.common.report_paths import report_path  # noqa: E402 -- Initialize the repository root path first.

MB_ERR_INVALID_CHARS = 0x8
WC_NO_BEST_FIT_CHARS = 0x400


def windows_converter():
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
    return kernel


class WindowsCodePage:
    def __init__(self, kernel, page):
        self.kernel = kernel
        self.page = page
        self.text = c.create_unicode_buffer(8)
        self.encoded = c.create_string_buffer(16)

    def decode(self, data, strict=False):
        size = self.kernel.MultiByteToWideChar(
            self.page, MB_ERR_INVALID_CHARS if strict else 0, data, len(data), self.text, len(self.text)
        )
        return self.text[:size] if size else None

    def encode(self, scalar, flags, used=None):
        size = self.kernel.WideCharToMultiByte(self.page, flags, scalar, 1, self.encoded, len(self.encoded), None, used)
        return self.encoded.raw[:size].hex()


def capture_decoding(codec):
    leads = [value for value in range(256) if codec.kernel.IsDBCSLeadByteEx(codec.page, value)]
    singles = [codec.decode(bytes([value])) for value in range(256)]
    strict_singles = [codec.decode(bytes([value]), True) for value in range(256)]
    pairs = {}
    strict_pairs = {}
    for lead in leads:
        for trail in range(256):
            key = lead * 256 + trail
            pairs[key] = codec.decode(bytes([lead, trail]))
            strict_pairs[key] = codec.decode(bytes([lead, trail]), True)
    return leads, singles, strict_singles, pairs, strict_pairs


def capture_encoding(codec):
    reverse = {}
    no_best_fit = {}
    for value in range(65536):
        if 0xD800 <= value < 0xE000:
            continue
        used = c.c_int()
        encoded = codec.encode(chr(value), WC_NO_BEST_FIT_CHARS, c.byref(used))
        if not used.value and encoded:
            no_best_fit[value] = encoded
            reverse[value] = codec.encode(chr(value), 0)
    return reverse, no_best_fit


def capture_page(codec):
    leads, singles, strict_singles, pairs, strict_pairs = capture_decoding(codec)
    reverse, no_best_fit = capture_encoding(codec)
    return {
        "page": codec.page,
        "available": bool(codec.kernel.IsValidCodePage(codec.page)),
        "leads": leads,
        "single": singles,
        "strict_single": strict_singles,
        "pair": pairs,
        "strict_pair": strict_pairs,
        "encode": reverse,
        "no_best_fit": no_best_fit,
    }


def page_summary(row):
    return {
        "page": row["page"],
        "available": row["available"],
        "leads": row["leads"],
        "single_80_ff": row["single"][128:],
        "pair_lengths": sorted({len(s) for s in row["pair"].values() if s}),
        "invalid_pair_outputs": sorted({s for k, s in row["pair"].items() if row["strict_pair"][k] is None}),
        "encode_count": len(row["encode"]),
        "zero_flag_differences": [
            value for value in row["encode"] if row["encode"][value] != row["no_best_fit"][value]
        ],
    }


def main():
    output = report_path(Path(sys.argv[1]), Path.cwd().resolve())
    output.mkdir(parents=True)
    kernel = windows_converter()
    summary = []
    for page in (10008, 10002, 10001, 10003):
        codec = WindowsCodePage(kernel, page)
        row = capture_page(codec)
        report_path(output / f"cp{page}.json", output).write_text(json.dumps(row, ensure_ascii=True), encoding="utf-8")
        strict_validity = bytes(value is not None for value in row["strict_single"])
        strict_validity += bytes(codec.decode(value.to_bytes(2, "big"), True) is not None for value in range(65536))
        report_path(output / f"cp{page}.strict.bin", output).write_bytes(strict_validity)
        summary.append(page_summary(row))
    report_path(output / "summary.json", output).write_text(
        json.dumps(summary, ensure_ascii=True, indent=2), encoding="utf-8"
    )
    print(json.dumps(summary, ensure_ascii=True, indent=2))


if __name__ == "__main__":
    main()
