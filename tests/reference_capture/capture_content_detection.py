"""Observe pinned NoAutoDetection stages through the original native editor."""

import argparse
import ctypes as c
import hashlib
import json
import shutil
from ctypes import wintypes as w
from enum import IntEnum
from pathlib import Path

from capture_startup_files import controls
from original_host import Original, user


class Message(IntEnum):
    COLOURISE = 4003
    GET_STYLE_INDEX_AT = 2038


DESKTOP_SPECIFIC_RIGHTS = 0x1FF

SAMPLES = (
    ("json.unknown", b'{\n  "key": 1\n}\n'),
    ("cpp.unknown", b"// comment\nint value;\n"),
    ("ini.unknown", b"[section]\nkey=value\n"),
    ("yaml.unknown", b"---\nkey: value\n"),
    (".unknown", b'{\n  "key": 1\n}\n'),
    ("known.py", b"#!/usr/bin/env python3\nreturn 42\n"),
    ("unknown", b"#!/usr/bin/env python3\nreturn 42\n"),
    ("unknown.cgi", b"#!/usr/bin/env python3\nreturn 42\n"),
    ("unknown.conf", b'<?xml version="1.0"?><root/>\n'),
    ("markup.unknown", b"<root/>\n"),
    ("html.unknown", b"<html/>\n"),
    ("mode.unknown", b"# mode: python\nreturn 42\n"),
    ("mode.txt", b"# mode: python\nreturn 42\n"),
    ("mode-comment.unknown", b"// mode: python\nint value;\n"),
    ("unknown.m", b"// Objective-C\nint value;\n"),
    ("example.sh", b'#!/bin/bash\nif true; then\n\techo "hello $HOME"\nfi\n'),
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--preference-index", type=int, action="append", choices=range(6))
    parser.add_argument("--sample", action="append", choices=[name for name, _ in SAMPLES])
    parser.add_argument("--encoding", default="utf-8")
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    executable = args.output / "Notepad4.exe"
    shutil.copy2(args.executable, executable)
    user.CreateDesktopW.argtypes = [w.LPCWSTR, w.LPCWSTR, c.c_void_p, w.DWORD, w.DWORD, c.c_void_p]
    user.CreateDesktopW.restype = w.HANDLE
    user.CloseDesktop.argtypes = [w.HANDLE]
    user.GetDlgItem.argtypes = [w.HWND, c.c_int]
    user.GetDlgItem.restype = w.HWND
    user.GetDlgItemTextW.argtypes = [w.HWND, c.c_int, w.LPWSTR, c.c_int]
    desktop_name = "wxnotepad-content-detection-reference"
    desktop = user.CreateDesktopW(desktop_name, None, None, 0, DESKTOP_SPECIFIC_RIGHTS, None)
    assert desktop
    result = {
        "revision": "89b8b36e0ee2c23f73be922315f17261ccfbbe1a",
        "executable_sha256": hashlib.sha256(executable.read_bytes()).hexdigest(),
        "cases": [],
    }
    try:
        for preference_index, preferences in enumerate(
            (
                "",
                "NoAutoDetection=1\n",
                "NoAutoDetection=1\nNoCGIGuess=1\nNoHTMLGuess=1\n",
                "NoAutoDetection=1\nNoFileVariables=1\n",
                "[Styles]\nAutoSelect=0\n",
                "NoAutoDetection=1\n[Styles]\nAutoSelect=0\n",
            )
        ):
            if args.preference_index and preference_index not in args.preference_index:
                continue
            (args.output / "Notepad4.ini").write_text(
                "[Settings]\nSaveSettings=0\nWarnLineEndings=0\nFileWatchingMode=0\n"
                "[Settings2]\nUILanguage=1033\n" + preferences,
                encoding="utf-16",
            )
            for filename, contents in SAMPLES:
                if args.sample and filename not in args.sample:
                    continue
                target = args.output / filename
                target.write_bytes(contents)
                app = Original(target, executable, desktop, desktop_name, args.encoding)
                try:
                    app.send(Message.COLOURISE, 0, -1)  # SCI_COLOURISE; observe real lexer output.
                    row = {
                        "preferences": preferences,
                        "filename": filename,
                        **app.state(),
                        **controls(app),
                        "styles": bytes(
                            app.send(Message.GET_STYLE_INDEX_AT, index) & 255 for index in range(len(contents))
                        ).hex(),
                    }
                    result["cases"].append(row)
                    assert bytes.fromhex(row["hex"]) == target.read_bytes()
                    (args.output / "reference.json").write_text(
                        json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
                    )
                    print(repr(preferences), filename, row["lexer"], row["styles"][:8], flush=True)
                finally:
                    app.close()
    finally:
        user.CloseDesktop(desktop)


if __name__ == "__main__":
    main()
