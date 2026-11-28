"""Capture CP1250/CP1251/ISO-8859-1/ISO-8859-15 Open and Save bytes from an owned original application."""

import ctypes as c
import json
import os
import shutil
import sys
from ctypes import wintypes as w
from hashlib import sha256
from pathlib import Path

from original_host import Original, user


def main():
    source, output = (Path(item).resolve() for item in sys.argv[1:3])
    portable = output / "original-portable"
    portable.mkdir(parents=True)
    executable = portable / "Notepad4.exe"
    shutil.copy2(source, executable)
    (portable / "Notepad4.ini").write_text(
        "[Settings]\nSaveSettings=0\nFileWatchingMode=0\nAutoSaveOption=0\nWarnLineEndings=0\n"
        "FixLineEndings=0\nFixTrailingBlanks=0\nLoadASCIIasUTF8=0\nLoadANSIasUTF8=0\n"
        "[Suppressed Messages]\nMsgConv3=1\n",
        encoding="utf-16",
    )
    user.CreateDesktopW.argtypes = [w.LPCWSTR, w.LPCWSTR, c.c_void_p, w.DWORD, w.DWORD, c.c_void_p]
    user.CreateDesktopW.restype = w.HANDLE
    user.CloseDesktop.argtypes = [w.HANDLE]
    desktop_name = "single-byte-reference-" + str(os.getpid())
    desktop = user.CreateDesktopW(desktop_name, None, None, 0, 0x1FF, None)
    assert desktop, "owned original desktop was created"
    rows = []
    all_bytes = bytes(range(256))
    (output / "all256.bin").write_bytes(all_bytes)
    try:
        for page, alias in ((1250, "cp1250"), (1251, "cp1251"), (28591, "latin1"), (28605, "latin9")):
            path = output / f"cp{page}.input.bin"
            path.write_bytes(all_bytes)
            original = Original(path, executable, desktop, desktop_name, alias)
            try:
                before = original.state()
                assert before["codepage"] == 65001, "explicit non-ANSI source uses original Unicode editor buffer"
                text = original.text()
                (output / f"cp{page}.utf8").write_bytes(text)
                original.command(40004)  # IDM_FILE_SAVE
                saved = path.read_bytes()
                (output / f"cp{page}.saved.bin").write_bytes(saved)
                path.write_bytes(all_bytes)
                rows.append(
                    {
                        "page": page,
                        "before": before,
                        "after": original.state(),
                        "input_sha256": sha256(all_bytes).hexdigest(),
                        "utf8_sha256": sha256(text).hexdigest(),
                        "saved_sha256": sha256(saved).hexdigest(),
                    }
                )
                sample = "A€∞Ā中😀" + chr(0xE000) + chr(13) + chr(10)
                original.reset(sample.encode())
                original.command(40004)
                rows[-1]["loss_text"] = sample
                rows[-1]["loss_saved"] = path.read_bytes().hex()
                (output / f"cp{page}.loss.bin").write_bytes(path.read_bytes())
                path.write_bytes(all_bytes)
                print(
                    f"Captured original CP{page}: input={len(all_bytes)} Unicode={len(text)} Save={len(saved)}",
                    flush=True,
                )
            finally:
                original.close()
        declarations = []
        for alias in ("Windows-1250", "Windows-1251", "ISO-8859-1", "latin1", "ISO-8859-15", "latin9"):
            path = output / (alias + ".declaration.txt")
            source_bytes = ("# coding: " + alias + "\n").encode() + bytes([0x80, 0xA4])
            path.write_bytes(source_bytes)
            # An unknown command-line name is CPI_NONE in the pinned original;
            # the file goes through ordinary detection and declaration parsing.
            original = Original(path, executable, desktop, desktop_name, "automatic")
            try:
                text = original.text()
                original.command(40004)
                declarations.append({"alias": alias, "utf8": text.hex(), "saved": path.read_bytes().hex()})
            finally:
                original.close()
        (output / "declarations.json").write_text(json.dumps(declarations, indent=2) + "\n", encoding="utf-8")
    finally:
        user.CloseDesktop(desktop)
        (output / "original.json").write_text(
            json.dumps(
                {
                    "revision": "89b8b36e0ee2c23f73be922315f17261ccfbbe1a",
                    "desktop": desktop_name,
                    "input": "owned private desktop; direct owned-window messages only; no host input or clipboard",
                    "executable_sha256": sha256(executable.read_bytes()).hexdigest(),
                    "cases": rows,
                },
                ensure_ascii=True,
                indent=2,
            )
            + "\n",
            encoding="utf-8",
        )


if __name__ == "__main__":
    main()
