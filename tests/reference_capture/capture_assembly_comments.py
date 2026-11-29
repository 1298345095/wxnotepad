"""Capture persisted Assembly markers on an owned original private desktop."""

import argparse
import ctypes as c
import hashlib
import json
import shutil
from ctypes import wintypes as w
from pathlib import Path

from capture_all_schemes import EXECUTABLE_SHA256, REVISION, reset
from script_language_capture import command


def capture(args):
    import original_host as host

    assert hashlib.sha256(args.exe.read_bytes()).hexdigest() == EXECUTABLE_SHA256, "exact pinned original binary"
    args.output.mkdir(parents=True, exist_ok=False)
    portable = args.output / "original-portable"
    portable.mkdir()
    executable = portable / "Notepad4.exe"
    shutil.copy2(args.exe, executable)
    user = host.user
    user.CreateDesktopW.argtypes = [w.LPCWSTR, w.LPCWSTR, c.c_void_p, w.DWORD, w.DWORD, c.c_void_p]
    user.CreateDesktopW.restype = w.HANDLE
    user.CloseDesktop.argtypes = [w.HANDLE]
    desktop_name = "wxnotepad-original-assembly-preference"
    desktop = user.CreateDesktopW(desktop_name, None, None, 0, 0x10000000, None)
    assert desktop
    records = []
    try:
        for preference in [None, -4, 0, 1, 2, 3, 9]:
            for space in [False, True]:
                ini = "[Settings]\nSaveSettings=0\nWordWrap=0\nDetectIndentation=0\n"
                ini += f"AutoInsertMask={511 if space else 255}\n"
                if preference is not None:
                    ini += f"AsmLineCommentChar={preference}\n"
                (portable / "Notepad4.ini").write_text(ini, encoding="utf-16")
                app = host.Original(None, executable, desktop, desktop_name, arguments=("/s", "Assembler Source"))
                try:
                    assert app.send(4002) == 34, "original Assembly lexer selected"
                    for mode in ["stream", "readonly", "rectangle"]:
                        reset(app, b"alpha\nbeta", 5, 0)
                        if mode == "readonly":
                            app.send(2171, 1)
                        if mode == "rectangle":
                            app.send(2422, 1)
                            app.send(2590, 0)
                            app.send(2588, 7)
                        before = app.state()
                        notices = command(host, app, 40354, mode == "rectangle", desktop)
                        changed = app.state()
                        app.send(2176)
                        undo = app.state()
                        app.send(2011)
                        redo = app.state()
                        records.append(
                            dict(
                                preference=preference,
                                space=space,
                                mode=mode,
                                notices=notices,
                                before=before,
                                changed=changed,
                                undo=undo,
                                redo=redo,
                            )
                        )
                finally:
                    app.close()
    finally:
        user.CloseDesktop(desktop)
    result = dict(revision=REVISION, executable_sha256=EXECUTABLE_SHA256, records=records)
    (args.output / "assembly_comments.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(f"Captured {len(records)} original Assembly preference operations", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    capture(parser.parse_args())
