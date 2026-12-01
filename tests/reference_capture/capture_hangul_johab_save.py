"""Capture the pinned original's actual Johab loss cancellation/replacement saves."""

import ctypes as c
import hashlib
import json
import os
import shutil
import sys
from ctypes import wintypes as w
from pathlib import Path

from original_host import Original, user

SAVE = 40004
HANGUL_DECOMPOSITION = 40221


def run(executable, output):
    output.mkdir(parents=True)
    host = output / "original-portable"
    host.mkdir()
    owned = host / "Notepad4.exe"
    shutil.copy2(executable, owned)
    (host / "Notepad4.ini").write_text(
        "[Settings]\nSaveSettings=0\nWarnLineEndings=0\n[Settings2]\nUILanguage=1033\n", encoding="utf-16"
    )
    source = host / "johab.txt"
    initial = bytes.fromhex("f7d3f1ae0d0ad0658b690d0a")
    source.write_bytes(initial)
    user.CreateDesktopW.argtypes = [w.LPCWSTR, w.LPCWSTR, c.c_void_p, w.DWORD, w.DWORD, c.c_void_p]
    user.CreateDesktopW.restype = w.HANDLE
    user.CloseDesktop.argtypes = [w.HANDLE]
    user.GetDlgItem.argtypes = [w.HWND, c.c_int]
    user.GetDlgItem.restype = w.HWND
    name = f"wxnotepad-hangul-johab-{os.getpid()}"
    desktop = user.CreateDesktopW(name, None, None, 0, 0x1FF, None)
    assert desktop
    original = None
    try:
        original = Original(source, owned, desktop, name, encoding="johab")
        original.send(2160, 0, original.send(2006))
        before = original.state()
        original.command(HANGUL_DECOMPOSITION)
        after = original.state()
        result = dict(
            revision="89b8b36e0ee2c23f73be922315f17261ccfbbe1a",
            executable_sha256=hashlib.sha256(owned.read_bytes()).hexdigest(),
            input_hex=initial.hex(),
            before=before,
            after=after,
        )

        def response(button):
            def answer(hwnd):
                if user.IsWindowVisible(hwnd) and user.GetDlgItem(hwnd, button):
                    return 0x111, button, 0
                return None

            return answer

        result["cancel_dialogs"] = original.command_dialogs(
            SAVE, desktop, response(2), "original Johab cancel completes"
        )
        result["cancel_saved_hex"] = source.read_bytes().hex()
        result["after_cancel"] = original.state()
        result["replace_dialogs"] = original.command_dialogs(
            SAVE, desktop, response(1), "original Johab replace completes"
        )
        result["replace_saved_hex"] = source.read_bytes().hex()
        result["after_replace"] = original.state()
        assert result["cancel_dialogs"] and result["replace_dialogs"], "actual original data-loss choices appeared"
        assert result["cancel_saved_hex"] == initial.hex()
        (output / "original.json").write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        print(json.dumps(result, ensure_ascii=False, indent=2), flush=True)
    finally:
        if original:
            original.close()
        user.CloseDesktop(desktop)


if __name__ == "__main__":
    run(*map(Path, sys.argv[1:3]))
