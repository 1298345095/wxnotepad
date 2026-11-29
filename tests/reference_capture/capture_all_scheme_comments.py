"""Observe exact original comment contexts and newline-boundary operations."""

import argparse
import ctypes as c
import hashlib
import json
import shutil
from ctypes import wintypes as w
from pathlib import Path

from capture_all_schemes import EXECUTABLE_SHA256, REVISION, reset

CASES = [
    (name, "alpha", 0, 5, 2, True, False, True)
    for name in ["LaTeX File", "Texinfo File", "AutoIt3 Script", "Rebol Script", "MATLAB Code"]
]
CASES += [
    ("Inno Setup Script", "[Code]\nvalue\n", 7, 12, 2, False, False, False),
    ("Inno Setup Script", "[Setup]\nvalue\n", 8, 13, 2, False, False, False),
    ("Inno Setup Script", "[Code]\nvalue\n", 7, 12, 2, True, False, False),
    ("Vim Script", "vim9script\nvar value = 1\n", 11, 24, 2, False, False, False),
    ("Vim Script", "let value = 1\n", 0, 13, 2, False, False, False),
    ("PHP Script", "<?php\n$value = 1;\n", 6, 17, 2, False, False, False),
    ("PHP Script", "<?php\n$value = 1;\n", 6, 17, 2, True, False, False),
    ("AutoIt3 Script", "abcdef", 2, 4, 2, True, False, False),
    ("AutoIt3 Script", "abcdef", 4, 2, 1, True, False, False),
    ("AutoIt3 Script", "abcdef", 2, 4, 0, True, False, False),
    ("AutoIt3 Script", "", 0, 0, 2, True, False, False),
    ("AutoIt3 Script", "alpha", 2, 2, 2, True, False, False),
    ("AutoIt3 Script", "  #cs\nalpha\n #ce\nnext", 6, 11, 2, True, False, False),
    ("AutoIt3 Script", "alpha", 0, 5, 2, True, True, False),
]


def capture(args):
    import original_host as host

    assert hashlib.sha256(args.exe.read_bytes()).hexdigest() == EXECUTABLE_SHA256
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    executable = output / "Notepad4.exe"
    shutil.copy2(args.exe, executable)
    (output / "Notepad4.ini").write_text("[Settings]\nSaveSettings=0\nDetectIndentation=0\n", encoding="utf-16")
    user = host.user
    user.CreateDesktopW.argtypes = [w.LPCWSTR, w.LPCWSTR, c.c_void_p, w.DWORD, w.DWORD, c.c_void_p]
    user.CreateDesktopW.restype = w.HANDLE
    user.CloseDesktop.argtypes = [w.HANDLE]
    desktop_name = "wxnotepad-original-comment-contexts"
    desktop = user.CreateDesktopW(desktop_name, None, None, 0, 0x10000000, None)
    assert desktop
    rows = []
    try:
        for name, text, anchor, caret, eol, block, readonly, twice in CASES:
            app = host.Original(None, executable, desktop, desktop_name, arguments=("/s", name))
            try:
                reset(app, text.encode(), anchor, caret)
                app.send(2031, eol)
                app.send(2171, int(readonly))
                app.send(4003, 0, -1)
                row = {
                    "scheme": name,
                    "block": block,
                    "before": app.state(),
                    "styles_before": bytes(app.send(2038, n) & 255 for n in range(app.send(2006))).hex(),
                    "line_states_before": [app.send(2093, n) for n in range(app.send(2154))],
                }
                app.command(40355 if block else 40354)
                row["first"] = app.state()
                if twice:
                    app.send(4003, 0, -1)
                    app.command(40355 if block else 40354)
                    row["second"] = app.state()
                app.send(2176)
                row["undo"] = app.state()
                app.send(2011)
                row["redo"] = app.state()
                rows.append(row)
                print(name, block, repr(text), "=>", repr(bytes.fromhex(row["first"]["hex"]).decode()), flush=True)
            finally:
                app.close()
    finally:
        user.CloseDesktop(desktop)
    (output / "all_scheme_comments_reference.json").write_text(
        json.dumps(
            {
                "revision": REVISION,
                "executable": str(args.exe.resolve()),
                "executable_sha256": EXECUTABLE_SHA256,
                "capture_sha256": hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
                "cases": rows,
            },
            indent=2,
        )
        + "\n",
        encoding="utf-8",
        newline="\n",
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    capture(parser.parse_args())
