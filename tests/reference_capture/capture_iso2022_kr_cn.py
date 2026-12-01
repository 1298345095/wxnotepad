"""Independently capture fixed original Korean/Chinese ISO-2022 file behavior."""

import argparse
import ctypes as c
import json
from hashlib import sha256
from pathlib import Path


def original_capture(source, output):
    from encoding_capture import prepare_capture
    from original_host import Original, user

    executable, desktop, desktop_name = prepare_capture(source, output, "iso2022-kr-cn-original-")
    ini = executable.parent / "Notepad4.ini"
    ini.write_text(ini.read_text(encoding="utf-16").replace("MsgConv3=1", "MsgConv3=0"), encoding="utf-16")
    aliases = {50225: "iso2022kr", 50227: "xcp50227", 50229: "iso2022cn"}
    inputs = [
        b"",
        b"ASCII\r\n",
        b"A\0B\rC\nD\r\n",
        b"\x1b$)C\x0e0!3*\x0fA",
        b"\x1b$)A\x0eVPND\x0fA",
        b"\x1b$)G\x0eDcEF\x0fA",
        b"\x1b$*H0!\x0fA",
        b"\x1b$)C0!\x1b$)AVP\x1b$)GDc\x0fA",
        b"\x1b$)C0!\r\n3*",
        b"\x1b$)C0!\x0f\r\n\x0e3*",
        b"\x1b$)AVP\x0f\r\n\x0eND",
        b"\x1b$)GDc\x0f\n\x0eEF",
        b"\x1b$)C0\0",
        b"\x1b$)C0\0A",
        b"\x1b$)C0!\0A",
        b"\x1b$)C0",
        b"\x1b$)C! ",
        b"\x1b$)C\x7f\x7f",
        b"\x1b$)C0!\x0e3*",
        b"\x1b$)C0!\x1bX3*",
        b"\x1b",
        b"\x1b$)",
        b"\x1b$)H0!",
        b"\x1b$+I0!",
        b"\x80\x1b\xa0\xff",
        b"\x1b$B0!\x1b$(D0!\x1b(I6^\x1b(B",
        b"\x0e0!\x0fA",
    ]
    report = {
        "revision": "89b8b36e0ee2c23f73be922315f17261ccfbbe1a",
        "executable_sha256": sha256(executable.read_bytes()).hexdigest(),
        "native_acp": c.WinDLL("kernel32").GetACP(),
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
    parser.add_argument("original", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    original_capture(args.original, args.output)
