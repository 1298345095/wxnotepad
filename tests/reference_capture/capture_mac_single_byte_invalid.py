"""Observe original strict Macintosh declarations and NUL/mixed-EOL file saves."""

import ctypes as c
import json
import sys
from pathlib import Path

from capture_mac_single_byte import ALIASES, PAGES
from encoding_capture import prepare_capture
from original_host import Original, kernel, user

IDM_FILE_SAVE = 40004
CP_UTF8 = 65001
CP_ACP = 0

# Independent Windows NLS strict-converter inventory identifies these rejected slots.
INVALID = (0xF0, None, 0xA0, 0xD8, None, 0xFF, 0xA0, 0xF0, None, 0xF0, 0xF0, None)

if __name__ == "__main__":
    source, output = (Path(item).resolve() for item in sys.argv[1:3])
    executable, desktop, desktop_name = prepare_capture(source, output, "mac-single-byte-invalid-")
    config = executable.parent / "Notepad4.ini"
    config.write_text(
        config.read_text(encoding="utf-16").replace("[Settings]", "[Settings]\nDefaultEncoding=1252"), encoding="utf-16"
    )
    observations = []
    try:
        for page, alias, invalid in zip(PAGES, ALIASES, INVALID, strict=True):
            prefix = f"cp{page}"
            data = f"# coding: {alias}\n".encode() + bytes([0x80, invalid if invalid is not None else 0x81])
            path = output / f"{prefix}.declaration.bin"
            path.write_bytes(data)
            original = Original(path, executable, desktop, desktop_name, "automatic")
            try:
                before = original.state()
                raw = original.text()
                (output / f"{prefix}.declaration.editor.bin").write_bytes(raw)
                if before["codepage"] != CP_UTF8:
                    assert before["codepage"] == CP_ACP
                    buffer = c.create_unicode_buffer(len(raw) + 1)
                    count = kernel.MultiByteToWideChar(CP_ACP, 0, raw, len(raw), buffer, len(buffer))
                    assert count
                    raw = buffer[:count].encode("utf-8")
                (output / f"{prefix}.declaration.utf8").write_bytes(raw)
                original.command(IDM_FILE_SAVE)
                (output / f"{prefix}.declaration.saved.bin").write_bytes(path.read_bytes())
                observations.append(
                    {
                        "page": page,
                        "source": data.hex(),
                        "before": before,
                        "native_ansi": kernel.GetACP(),
                        "saved": path.read_bytes().hex(),
                    }
                )
                path.write_bytes(data)
            finally:
                original.close()
            data = b"A\0B\r\nC\nD\r\x80\x81"
            path = output / f"{prefix}.controls.bin"
            path.write_bytes(data)
            original = Original(path, executable, desktop, desktop_name, alias)
            try:
                (output / f"{prefix}.controls.utf8").write_bytes(original.text())
                original.command(IDM_FILE_SAVE)
                (output / f"{prefix}.controls.saved.bin").write_bytes(path.read_bytes())
                assert path.read_bytes() == data
            finally:
                original.close()
    finally:
        user.CloseDesktop(desktop)
        (output / "observations.json").write_text(json.dumps(observations, indent=2), encoding="utf-8")
