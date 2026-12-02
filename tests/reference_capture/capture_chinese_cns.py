"""Capture original CP20000 file bytes and independently inventory Windows NLS."""

import ctypes as c
import json
import sys
from hashlib import sha256
from pathlib import Path

from encoding_capture import prepare_capture
from original_host import Original, user

MB_ERR_INVALID_CHARS = 0x00000008
WC_NO_BEST_FIT_CHARS = 0x00000400


def nls_inventory(output):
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
    decoded = []
    for value in range(256):
        decoded.append(bytes([value]))
    decoded += [value.to_bytes(2, "big") for value in range(65536)]
    decoded += [b"\x8f" + value.to_bytes(2, "big") for value in range(65536)]
    target = c.create_unicode_buffer(8)
    rows = []
    for data in decoded:
        count = kernel.MultiByteToWideChar(20000, 0, data, len(data), target, len(target))
        text = target[:count]
        strict = kernel.MultiByteToWideChar(20000, MB_ERR_INVALID_CHARS, data, len(data), target, len(target))
        rows.append([data.hex(), text, bool(strict)])
    (output / "nls-decode.json").write_text(json.dumps(rows, ensure_ascii=True), encoding="utf8")
    rows = []
    target_bytes = c.create_string_buffer(8)
    for scalar in range(65536):
        if 0xD800 <= scalar <= 0xDFFF:
            continue
        loss = c.c_int()
        text = chr(scalar)
        count = kernel.WideCharToMultiByte(
            20000, WC_NO_BEST_FIT_CHARS, text, 1, target_bytes, len(target_bytes), None, c.byref(loss)
        )
        if not loss.value:
            count = kernel.WideCharToMultiByte(20000, 0, text, 1, target_bytes, len(target_bytes), None, None)
        rows.append([scalar, target_bytes.raw[:count].hex(), bool(loss.value)])
    (output / "nls-encode.json").write_text(json.dumps(rows), encoding="utf8")


def main():
    source, output = (Path(item).resolve() for item in sys.argv[1:3])
    executable, desktop, desktop_name = prepare_capture(source, output, "chinese-cns-reference-")
    nls_inventory(output)
    # NUL separates single/pair inputs and 8F control plus pair boundaries.
    data = b"".join(bytes([value]) + b"\0" for value in range(256))
    data += b"".join(value.to_bytes(2, "big") + b"\0" for value in range(65536))
    data += b"".join(b"\x8f" + value.to_bytes(2, "big") + b"\0" for value in range(65536))
    (output / "all-sequences.bin").write_bytes(data)
    path = output / "cp20000.input.bin"
    path.write_bytes(data)
    original = None
    report = {
        "revision": "89b8b36e0ee2c23f73be922315f17261ccfbbe1a",
        "executable_sha256": sha256(executable.read_bytes()).hexdigest(),
    }
    try:
        original = Original(path, executable, desktop, desktop_name, "x-Chinese-CNS")
        text = original.text()
        (output / "cp20000.utf8").write_bytes(text)
        assert original.state()["codepage"] == 65001
        original.command(40004)
        saved = path.read_bytes()
        (output / "cp20000.saved.bin").write_bytes(saved)
        path.write_bytes(data)
        report["exhaustive"] = {
            "input_sha256": sha256(data).hexdigest(),
            "utf8_sha256": sha256(text).hexdigest(),
            "saved_sha256": sha256(saved).hexdigest(),
        }
        sample = "一丁€∞Ā中😀\r\n"
        original.reset(sample.encode())
        before = original.state()
        # Explicitly unsuppress the original data-loss message for both decisions.
        ini = executable.parent / "Notepad4.ini"
        contents = ini.read_text(encoding="utf-16").replace("MsgConv3=1", "MsgConv3=0")
        ini.write_text(contents, encoding="utf-16")
        # Suppression is loaded at startup, so restart for real prompt observations.
        original.close()
        original = Original(path, executable, desktop, desktop_name, "x-Chinese-CNS")
        for accept in (False, True):
            original.reset(sample.encode())
            before = original.state()
            dialogs = original.command_dialogs(
                40004, desktop, lambda hwnd: (0x111, 1 if accept else 2, 0), "original CP20000 loss prompt finished"
            )
            after = original.state()
            report["accept" if accept else "cancel"] = {
                "dialogs": len(dialogs),
                "before": before,
                "after": after,
                "disk": path.read_bytes().hex() if accept else sha256(path.read_bytes()).hexdigest(),
            }
            assert dialogs, "original data loss prompt appeared"
            if not accept:
                assert path.read_bytes() == data
            else:
                (output / "cp20000.loss.bin").write_bytes(path.read_bytes())
        bmp = "".join(chr(value) for value in range(65536) if not 0xD800 <= value <= 0xDFFF).encode()
        original.reset(bmp)
        (output / "cp20000.bmp.utf8").write_bytes(original.text())
        original.command_dialogs(40004, desktop, lambda hwnd: (0x111, 1, 0), "original BMP Save finished")
        (output / "cp20000.bmp.bin").write_bytes(path.read_bytes())
    finally:
        if original:
            original.close()
        user.CloseDesktop(desktop)
        (output / "original.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf8")


if __name__ == "__main__":
    main()
