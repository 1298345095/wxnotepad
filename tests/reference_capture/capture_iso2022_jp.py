"""Independently capture the three original Windows ISO-2022-JP code pages."""

import argparse
import ctypes as c
import json
from hashlib import sha256
from pathlib import Path


def inventory(output):
    output.mkdir(parents=True, exist_ok=True)
    kernel = c.WinDLL("kernel32", use_last_error=True)
    kernel.MultiByteToWideChar.argtypes = [c.c_uint, c.c_uint, c.c_char_p, c.c_int, c.c_wchar_p, c.c_int]
    kernel.WideCharToMultiByte.argtypes = [
        c.c_uint,
        c.c_uint,
        c.c_wchar_p,
        c.c_int,
        c.c_char_p,
        c.c_int,
        c.c_char_p,
        c.POINTER(c.c_int),
    ]
    samples = ["A日本ｶﾞB", "ｶ\r\nｷ\nｸ\rｹ", "¥‾～\\~😀\0日", "日本\r\n日本", "ｶ日ｷ本ｸ"]
    inputs = [
        "1b",
        "1b24",
        "1b2442",
        "1b2442467c4b5c",
        "1b2849360e370f38",
        "0e360f41",
        "1b284a5c7e",
        "1b28425c7e",
        "1b2442467c0d0a4b5c",
        "1b244246004b5c",
        "1b244221",
        "1b24422120",
        "1b24427f7f",
        "1b24428080",
        "1b2458",
        "1b2849b6",
        "1b24401b2842",
        "1b2849360d0a37",
        "1b2442461b284241",
        "1b26401b2442467c",
        "1b242844467c",
        "801ba0ff",
    ]
    report = {}
    for page in (50220, 50221, 50222):

        def decode(data):
            target = c.create_unicode_buffer(max(8, len(data) * 2))
            size = kernel.MultiByteToWideChar(page, 0, data, len(data), target, len(target))
            return target[:size]

        def encode(text):
            target = c.create_string_buffer(max(16, len(text) * 8))
            size = kernel.WideCharToMultiByte(
                page, 0, text, len(text.encode("utf-16-le")) // 2, target, len(target), None, None
            )
            return target.raw[:size]

        report[page] = {
            "encode": [[text, encode(text).hex()] for text in samples],
            "decode": [[data, decode(bytes.fromhex(data))] for data in inputs],
        }
        explicit = [
            bytes.fromhex("801ba0ff"),
            "日本ｶ\r\n".encode(),
            bytes.fromhex("1b2849b6"),
            bytes.fromhex("1b24428080"),
            bytes.fromhex("c2a3"),
        ]
        rows = [[data.hex(), decode(data).encode().hex(), encode(decode(data)).hex()] for data in explicit]
        (output / f"cp{page}.explicit.txt").write_bytes(("\n".join("\t".join(row) for row in rows) + "\n").encode())
        rows = [[scalar, encode(chr(scalar)).hex()] for scalar in range(65536) if not 0xD800 <= scalar <= 0xDFFF]
        (output / f"cp{page}.encode.json").write_text(json.dumps(rows), encoding="utf8")
        for name, prefix in (("jis", b"\x1b$B"), ("jis212", b"\x1b$(D")):
            rows = [[value, decode(prefix + value.to_bytes(2, "big"))] for value in range(65536)]
            (output / f"cp{page}.{name}.json").write_text(json.dumps(rows, ensure_ascii=True), encoding="utf8")
        rows = [[value, decode(bytes([value]))] for value in range(256)]
        (output / f"cp{page}.single.json").write_text(json.dumps(rows, ensure_ascii=True), encoding="utf8")
    (output / "nls-samples.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf8")
    print(json.dumps(report, ensure_ascii=True, indent=2))


def original_capture(source, output):
    from encoding_capture import prepare_capture
    from original_host import Original, user

    executable, desktop, desktop_name = prepare_capture(source, output, "iso2022-jp-original-")
    ini = executable.parent / "Notepad4.ini"
    ini.write_text(ini.read_text(encoding="utf-16").replace("MsgConv3=1", "MsgConv3=0"), encoding="utf-16")
    aliases = {50220: "iso2022jp", 50221: "csiso2022jp", 50222: "iso2022jpsio"}
    inputs = [
        b"",
        b"ASCII\r\n",
        b"A\0B\rC\nD\r\n",
        b"\x1b$BF|K\\\x1b(B\r\n",
        b"\x1b(I6^\x1b(B",
        b"\x1b(J\x0e6^\x0fA",
        b"\x0e6\x0fA",
        b"\x1b$BF|\r\nK\\",
        b"\x1b(I6\r\n7",
        b"\x1b$BF\0K\\",
        b"\x1b$BF\0",
        b"\x1b",
        b"\x1b$",
        b"\x1b$B!",
        b"\x1b$B! ",
        b"\x1b$B\x7f\x7f",
        b"\x1b$BF\x1b(BA",
        b"\x1b$X",
        b"\x1b&@\x1b$BF|",
        b"\x1b$(DF|",
        b"\x80\x1b\xa0\xff",
        b"\x1b(J\\~",
        b"\x1b$B!!\x0e6\x0fA",
    ]
    report = {
        "revision": "89b8b36e0ee2c23f73be922315f17261ccfbbe1a",
        "executable_sha256": sha256(executable.read_bytes()).hexdigest(),
        "pages": {},
    }
    try:
        for page, alias in aliases.items():
            rows = []
            original = None
            try:
                for index, data in enumerate(inputs):
                    path = output / f"cp{page}.input.bin"
                    path.write_bytes(data)
                    original = Original(path, executable, desktop, desktop_name, alias)
                    text = original.text()
                    original.command(40004)
                    rows.append([data.hex(), text.hex(), path.read_bytes().hex()])
                    original.close()
                    original = None
                (output / f"cp{page}.cases.txt").write_text(
                    "\n".join("\t".join(row) for row in rows) + "\n", encoding="ascii"
                )
                original = Original(path, executable, desktop, desktop_name, alias)
                # Original zero-flags Save silently substitutes; a modal handler
                # records any unexpected prompt without hanging the capture.
                sample = "A日本ｶﾞB¥‾～😀\0\r\n"
                original.reset(sample.encode())
                before = original.state()
                dialogs = original.command_dialogs(40004, desktop, lambda hwnd: (0x111, 2, 0), "silent original Save")
                after = original.state()
                assert not dialogs
                (output / f"cp{page}.loss.utf8").write_bytes(sample.encode())
                (output / f"cp{page}.loss.bin").write_bytes(path.read_bytes())
                bmp = "".join(chr(value) for value in range(65536) if not 0xD800 <= value <= 0xDFFF).encode()
                original.reset(bmp)
                (output / f"cp{page}.bmp.utf8").write_bytes(original.text())
                original.command(40004)
                (output / f"cp{page}.bmp.bin").write_bytes(path.read_bytes())
                report["pages"][page] = {
                    "case_count": len(rows),
                    "loss_dialogs": len(dialogs),
                    "before": before,
                    "after": after,
                }
                print(f"Captured original CP{page}: cases, silent substitution, all BMP Save", flush=True)
            finally:
                if original:
                    original.close()
    finally:
        user.CloseDesktop(desktop)
        (output / "original.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--original", type=Path)
    args = parser.parse_args()
    if args.original:
        original_capture(args.original, args.output)
    else:
        inventory(args.output)
