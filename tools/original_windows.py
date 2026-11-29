"""Find the pinned original's Windows controls and capture command/history observations."""

import ctypes as c
import time
from ctypes import wintypes as w


def find_frames(user, process, callback, timeout=10):
    windows = []

    def window(hwnd, _):
        pid = w.DWORD()
        user.GetWindowThreadProcessId(hwnd, c.byref(pid))
        if pid.value == process.pid:
            name = c.create_unicode_buffer(128)
            user.GetClassNameW(hwnd, name, 128)
            if name.value == "Notepad4":
                windows.append(hwnd)
        return True

    deadline = time.monotonic() + timeout
    while not windows and time.monotonic() < deadline:
        user.EnumWindows(callback(window), 0)
        time.sleep(0.05)
    return windows


def find_editors(user, frame, callback):
    children = []

    def child(hwnd, _):
        name = c.create_unicode_buffer(128)
        user.GetClassNameW(hwnd, name, 128)
        if name.value == "Scintilla":
            children.append(hwnd)
        return True

    user.EnumChildWindows(frame, callback(child), 0)
    return children


def find_editor_windows(user, process, callback):
    top = find_frames(user, process, callback)
    if not top:
        raise RuntimeError("original Notepad4 window was not found")
    children = find_editors(user, top[0], callback)
    return top[0], children[0]


def capture_commands(user, frame, send, text, state, samples, commands):
    results = []
    for name, command in commands:
        for sample in samples:
            for reverse in [False, True]:
                text(sample)
                size = send(2006)
                send(2160, size if reverse else 0, 0 if reverse else size)
                user.SendMessageW(frame, 0x111, command, 0)
                result = {"command": name, "before": sample, "reverse": reverse, "after": state()}
                send(2176)
                result["undo"] = state()
                send(2011)
                result["redo"] = state()
                results.append(result)
    return results
