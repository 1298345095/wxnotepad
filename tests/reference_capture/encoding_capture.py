"""Capture original code-page Open/Save bytes on an owned private desktop."""

import ctypes as c
import os
import shutil
from ctypes import wintypes as w
from hashlib import sha256

from original_host import user


def prepare_capture(source, output, desktop_prefix):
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
    desktop_name = desktop_prefix + str(os.getpid())
    desktop = user.CreateDesktopW(desktop_name, None, None, 0, 0x1FF, None)
    assert desktop, "owned original desktop was created"
    return executable, desktop, desktop_name


def capture_codepage(original, path, page, all_bytes, loss_sample, rows, *, write_loss_file):
    output = path.parent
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
    original.reset(loss_sample.encode())
    original.command(40004)
    rows[-1]["loss_text"] = loss_sample
    rows[-1]["loss_saved"] = path.read_bytes().hex()
    if write_loss_file:
        (output / f"cp{page}.loss.bin").write_bytes(path.read_bytes())
    path.write_bytes(all_bytes)
    print(f"Captured original CP{page}: input={len(all_bytes)} Unicode={len(text)} Save={len(saved)}", flush=True)
