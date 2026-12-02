"""Independently observe pinned Notepad4 native whole-window alpha and activation."""

import argparse
import ctypes as c
import hashlib
import json
import shutil
import time
from ctypes import wintypes as w
from pathlib import Path

from original_host import Original, kernel, user

GWL_EXSTYLE = -20
WS_EX_LAYERED = 0x80000
WM_INITMENU = 0x116
SW_RESTORE = 9
SW_MINIMIZE = 6
HWND_TOPMOST = -1
HWND_NOTOPMOST = -2
SWP_NOSIZE = 0x0001
SWP_NOMOVE = 0x0002
SWP_NOZORDER = 0x0004
SWP_NOACTIVATE = 0x0010
MOUSEEVENTF_LEFTDOWN = 0x0002
MOUSEEVENTF_LEFTUP = 0x0004


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    user.GetThreadDesktop.argtypes = [w.DWORD]
    user.GetThreadDesktop.restype = w.HANDLE
    kernel.GetCurrentThreadId.restype = w.DWORD
    desktop = user.GetThreadDesktop(kernel.GetCurrentThreadId())
    user.GetLayeredWindowAttributes.argtypes = [w.HWND, c.POINTER(w.DWORD), c.POINTER(c.c_ubyte), c.POINTER(w.DWORD)]
    user.GetWindowLongW.argtypes = [w.HWND, c.c_int]
    user.GetForegroundWindow.restype = w.HWND
    user.SetForegroundWindow.argtypes = [w.HWND]
    user.ShowWindow.argtypes = [w.HWND, c.c_int]
    user.SetWindowPos.argtypes = [w.HWND, w.HWND, c.c_int, c.c_int, c.c_int, c.c_int, w.UINT]
    user.GetWindowRect.argtypes = [w.HWND, c.POINTER(w.RECT)]
    user.SetCursorPos.argtypes = [c.c_int, c.c_int]
    user.mouse_event.argtypes = [w.DWORD, w.DWORD, w.DWORD, w.DWORD, c.c_size_t]
    result = {
        "revision": "89b8b36e0ee2c23f73be922315f17261ccfbbe1a",
        "sha256": hashlib.sha256(args.executable.read_bytes()).hexdigest(),
        "cases": [],
    }

    def launch(name, mode, opacity):
        directory = args.output / name
        directory.mkdir()
        executable = directory / "Notepad4.exe"
        shutil.copy2(args.executable, executable)
        (directory / "Notepad4.ini").write_text(
            f"[Settings]\nSaveSettings=1\nTransparentMode={mode}\n[Settings2]\nOpacityLevel={opacity}\n",
            encoding="utf-16",
        )
        return Original(None, executable, desktop, "WinSta0\\Default")

    def focus(app):
        user.ShowWindow(app.hwnd, SW_RESTORE)
        user.SetForegroundWindow(app.hwnd)
        if user.GetForegroundWindow() != app.hwnd:
            user.SetWindowPos(app.hwnd, w.HWND(HWND_TOPMOST), 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE)
            rect = w.RECT()
            assert user.GetWindowRect(app.hwnd, c.byref(rect))
            assert user.SetCursorPos(rect.left + 80, rect.top + 12)
            user.mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0)
            user.mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0)
            user.SetWindowPos(app.hwnd, w.HWND(HWND_NOTOPMOST), 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE)
        deadline = time.monotonic() + 3
        while time.monotonic() < deadline and user.GetForegroundWindow() != app.hwnd:
            time.sleep(0.01)
        assert user.GetForegroundWindow() == app.hwnd, "real foreground activation"
        time.sleep(0.05)

    def record(app, name, before):
        alpha = c.c_ubyte()
        color, flags = w.DWORD(), w.DWORD()
        layered = bool(user.GetWindowLongW(app.hwnd, GWL_EXSTYLE) & WS_EX_LAYERED)
        got = bool(user.GetLayeredWindowAttributes(app.hwnd, c.byref(color), c.byref(alpha), c.byref(flags)))
        user.SendMessageW(app.hwnd, WM_INITMENU, user.GetMenu(app.hwnd), 0)
        row = {
            "name": name,
            "layered": layered,
            "alpha": alpha.value if got else None,
            "flags": flags.value if got else None,
            "foreground": user.GetForegroundWindow() == app.hwnd,
            "state": app.state(),
        }
        assert before == row["state"], name + " preserves editor bytes, selection and history"
        result["cases"].append(row)
        (args.output / "observations.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")

    peer = launch("peer", 0, 75)
    user.SetWindowPos(peer.hwnd, None, 680, 40, 500, 500, SWP_NOZORDER | SWP_NOACTIVATE)
    try:
        for opacity in (0, 1, 50, 75, 100, -1, 101):
            app = launch(f"opacity-{opacity}", 1, opacity)
            user.SetWindowPos(app.hwnd, None, 20, 40, 500, 500, SWP_NOZORDER | SWP_NOACTIVATE)
            try:
                app.reset(b"opaque alpha beta\n", 12, 2)
                state = app.state()
                focus(app)
                record(app, f"always-{opacity}-active", state)
                focus(peer)
                record(app, f"always-{opacity}-inactive", state)
                app.command(40427)
                record(app, f"off-{opacity}", state)
                if opacity == 75:
                    focus(app)
                    app.command(40428)
                    record(app, "inactive-mode-active", state)
                    focus(peer)
                    record(app, "inactive-mode-inactive", state)
                    focus(app)
                    record(app, "inactive-mode-reactivated", state)
                    app.command(40428)
                    record(app, "inactive-mode-toggle-off", state)
                    app.command(40427)
                    app.command(40428)
                    record(app, "switch-always-to-inactive", state)
                    user.ShowWindow(app.hwnd, SW_MINIMIZE)
                    time.sleep(0.1)
                    record(app, "inactive-minimized", state)
                    focus(app)
                    record(app, "inactive-restored", state)
                    app.command(40428)
                    app.command(40427)
                    app.command(40425)
                    record(app, "always-topmost", state)
                    app.command(40468)
                    record(app, "always-fullscreen", state)
                    app.command(40468)
            finally:
                app.close()
    finally:
        peer.close()


if __name__ == "__main__":
    main()
