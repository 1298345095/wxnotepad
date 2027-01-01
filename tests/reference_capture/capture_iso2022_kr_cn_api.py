"""Independently capture Windows ISO-2022 NLS mappings and state examples."""

import ctypes as c
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.common.report_paths import report_path  # noqa: E402 -- Initialize the repository root path first.


def capture_shifted_tables(output, decode):
    for name, prefix in (("kr", b"\x1b$)C"), ("gb", b"\x1b$)A"), ("cns1", b"\x1b$)G"), ("cns2", b"\x1b$*H")):
        # The sentinel consumes the designation's leading shift-control phase.
        sentinel = decode(prefix + b"0!")
        rows = []
        for value in range(65536):
            text = decode(prefix + b"0!" + value.to_bytes(2, "big"))
            rows.append(text[len(sentinel) :] if text is not None and text.startswith(sentinel) else None)
        report_path(output / f"{name}.pairs.json", output).write_text(
            json.dumps(rows, ensure_ascii=True), encoding="utf8"
        )
        singles = [decode(prefix + b"0!" + bytes([value])) for value in range(256)]
        singles = [
            text[len(sentinel) :] if text is not None and text.startswith(sentinel) else None for text in singles
        ]
        report_path(output / f"{name}.singles.json", output).write_text(
            json.dumps(singles, ensure_ascii=True), encoding="utf8"
        )


def capture_decode_tables(output, kernel, decode):
    for name, prefix in (("ascii", b""), ("kana", b"\x1b(I")):
        rows = [decode(prefix + bytes([value])) for value in range(256)]
        report_path(output / f"{name}.singles.json", output).write_text(
            json.dumps(rows, ensure_ascii=True), encoding="utf8"
        )
    for page in (20936, 20000):
        leads = [value for value in range(256) if kernel.IsDBCSLeadByteEx(page, value)]
        rows = {
            "page": page,
            "leads": leads,
            "single": [decode(bytes([value]), page) for value in range(256)],
            "pair": [
                [lead * 256 + trail, decode(bytes([lead, trail]), page)] for lead in leads for trail in range(256)
            ],
        }
        report_path(output / f"cp{page}.decode.json", output).write_text(
            json.dumps(rows, ensure_ascii=True), encoding="utf8"
        )


def capture_encode_tables(output, kernel):
    byte_target = c.create_string_buffer(64)
    for page in (50225, 50227, 50229):
        rows = []
        for value in range(65536):
            if 0xD800 <= value <= 0xDFFF:
                continue
            text = chr(value)
            count = kernel.WideCharToMultiByte(page, 0, text, 1, byte_target, len(byte_target), None, None)
            rows.append([value, byte_target.raw[:count].hex()])
        report_path(output / f"cp{page}.encode.json", output).write_text(json.dumps(rows), encoding="utf8")


def capture_escapes(output, decode):
    # Inventory every short escape shape instead of assuming IANA names match.
    rows = []
    for middle in (b"", b"(", b")", b"$", b"$(", b"$)", b"$*", b"$+"):
        for last in range(0x20, 0x7F):
            data = b"\x1b" + middle + bytes([last]) + b"0!"
            text = decode(data)
            if text != data.decode("ascii"):
                rows.append([data.hex(), text])
    report_path(output / "escapes.json", output).write_text(
        json.dumps(rows, ensure_ascii=True, indent=2), encoding="utf8"
    )


def capture_converter_cases(output, kernel, decode, cases):
    for page in (50225, 50227, 50229):
        rows = []
        source = (cases / f"cp{page}.cases.txt").resolve()
        if not source.is_relative_to(cases):
            raise ValueError(f"Case file must stay within the cases directory: {source}")
        for line in source.read_text(encoding="ascii").splitlines():
            encoded, _, _ = line.split("\t")
            data = bytes.fromhex(encoded)
            text = decode(data, page) or ""
            saved = c.create_string_buffer(max(16, len(text) * 8))
            count = (
                kernel.WideCharToMultiByte(
                    page, 0, text, len(text.encode("utf-16le")) // 2, saved, len(saved), None, None
                )
                if text
                else 0
            )
            rows.append("\t".join((encoded, text.encode().hex(), saved.raw[:count].hex())))
        report_path(output / f"cp{page}.converter-cases.txt", output).write_text(
            "\n".join(rows) + "\n", encoding="ascii"
        )


def main():
    output = report_path(Path(sys.argv[1]), Path.cwd().resolve())
    output.mkdir(parents=True, exist_ok=True)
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
    target = c.create_unicode_buffer(256)

    def decode(data, page=50225):
        c.set_last_error(0)
        count = kernel.MultiByteToWideChar(page, 0, data, len(data), target, len(target))
        return target[:count] if count else None

    capture_shifted_tables(output, decode)
    capture_decode_tables(output, kernel, decode)
    capture_encode_tables(output, kernel)
    capture_escapes(output, decode)
    if len(sys.argv) > 2:
        cases = Path(sys.argv[2]).resolve()
        capture_converter_cases(output, kernel, decode, cases)
    print("Captured original NLS ISO-2022 mappings and escape inventory", flush=True)


if __name__ == "__main__":
    main()
