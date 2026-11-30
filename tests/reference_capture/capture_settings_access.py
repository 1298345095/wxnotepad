"""Capture pinned Ctrl+F7 disk writes before the original save-question lifecycle."""

import argparse
import ctypes as c
import hashlib
import json
import shutil
from ctypes import wintypes as w
from pathlib import Path

from original_host import Original, user

OPEN_INI = 40583
WORD_WRAP = 40404
DESKTOP_READOBJECTS = 1
HWND_TOPMOST = -1
SWP_NOSIZE = 1
SWP_NOMOVE = 2
SWP_NOACTIVATE = 16


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--current-desktop", action="store_true", required=True)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    user.OpenInputDesktop.argtypes = [w.DWORD, w.BOOL, w.DWORD]
    user.OpenInputDesktop.restype = w.HANDLE
    user.CloseDesktop.argtypes = [w.HANDLE]
    user.GetDlgItem.argtypes = [w.HWND, c.c_int]
    user.GetDlgItem.restype = w.HWND
    user.GetWindowTextW.argtypes = [w.HWND, w.LPWSTR, c.c_int]
    user.SetWindowPos.argtypes = [w.HWND, w.HWND, c.c_int, c.c_int, c.c_int, c.c_int, w.UINT]
    desktop = user.OpenInputDesktop(0, False, DESKTOP_READOBJECTS)
    assert desktop
    results = {"executable_sha256": hashlib.sha256(args.executable.read_bytes()).hexdigest(), "cases": []}
    try:
        for save in (0, 1):
            for missing, dirty, answer in ((False, True, 2), (False, True, 7), (False, False, 2), (True, False, 2)):
                name = f"save-{save}-missing-{int(missing)}-dirty-{int(dirty)}-answer-{answer}"
                directory = args.output / name
                directory.mkdir()
                executable = directory / "Notepad4.exe"
                shutil.copy2(args.executable, executable)
                ini = directory / "Notepad4.ini"
                ini.write_text(
                    f"; keep comment\n[Settings]\nSaveSettings={save}\nWordWrap=0\nCustom=retained\n"
                    "[Settings2]\nUILanguage=1033\n",
                    encoding="utf-16",
                )
                document = directory / "current.txt"
                document.write_bytes(b"original document\r\n")
                original = Original(document, executable, desktop, None)
                try:
                    assert user.SetWindowPos(
                        original.hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE
                    )
                    original.command(WORD_WRAP)
                    if dirty:
                        original.send(2001, 5, original.put(b"dirty"))
                    if missing:
                        ini.unlink()

                    def snapshot(stage):
                        data = ini.read_bytes() if ini.exists() else None
                        if data is not None:
                            (directory / f"{stage}.ini").write_bytes(data)
                        title = c.create_unicode_buffer(2048)
                        user.GetWindowTextW(original.hwnd, title, len(title))
                        return {
                            "path": str(ini.resolve()),
                            "ini_hex": data.hex() if data is not None else None,
                            "title": title.value,
                            "document": original.state(),
                        }

                    result = {"name": name, "before": snapshot("before"), "prompts": []}

                    def response(hwnd):
                        title = c.create_unicode_buffer(2048)
                        user.GetWindowTextW(hwnd, title, len(title))
                        result["prompts"].append({"title": title.value, "pending": snapshot("pending")})
                        # Original TaskDialog uses Yes/No/Cancel IDs. Missing-file
                        # or error prompts use the existing visible Cancel/OK.
                        button = answer if user.GetDlgItem(hwnd, answer) else (2 if user.GetDlgItem(hwnd, 2) else 1)
                        return 0x111, button, 0

                    original.command_dialogs(OPEN_INI, desktop, response, "original Ctrl+F7 lifecycle completes")
                    result["after"] = snapshot("after")
                    results["cases"].append(result)
                    (args.output / "capture.json").write_text(json.dumps(results, indent=2), encoding="utf-8")
                finally:
                    original.close()
    finally:
        user.CloseDesktop(desktop)
    print(json.dumps(results, indent=2))


if __name__ == "__main__":
    main()
