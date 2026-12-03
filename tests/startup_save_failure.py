"""Read owned Windows dialog state and a thread dump after a failed Save Copy."""

import argparse
import ctypes as c
import json
import msvcrt
from ctypes import wintypes as w
from pathlib import Path

from windows_failure_capture import capture

TEXT_CAPACITY = 4096
TEXT_QUERY_MILLISECONDS = 100
SMTO_BLOCK_ABORTIFHUNG = 0x0003
MINIDUMP_WITH_THREAD_INFO = 0x1000
PROCESS_QUERY_INFORMATION_VM_READ = 0x0410


def dialog_state(pid):
    user = c.WinDLL("user32", use_last_error=True)
    user.GetClassNameW.argtypes = [w.HWND, w.LPWSTR, c.c_int]
    user.GetWindowThreadProcessId.argtypes = [w.HWND, c.POINTER(w.DWORD)]
    user.IsWindowEnabled.argtypes = user.IsWindowVisible.argtypes = [w.HWND]
    user.SendMessageTimeoutW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM, w.UINT, w.UINT, c.POINTER(c.c_size_t)]
    callback = c.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
    user.EnumWindows.argtypes = [callback, w.LPARAM]
    user.EnumChildWindows.argtypes = [w.HWND, callback, w.LPARAM]
    records = []

    def record(window):
        kind = c.create_unicode_buffer(256)
        user.GetClassNameW(window, kind, len(kind))
        item = {
            "handle": window,
            "class": kind.value,
            "visible": bool(user.IsWindowVisible(window)),
            "enabled": bool(user.IsWindowEnabled(window)),
        }
        if item["visible"] and kind.value in ("#32770", "Edit", "Button", "Static", "ComboBox"):
            text = c.create_unicode_buffer(TEXT_CAPACITY)
            result = c.c_size_t()
            ok = user.SendMessageTimeoutW(
                window,
                0x000D,
                len(text),
                c.cast(text, c.c_void_p).value,
                SMTO_BLOCK_ABORTIFHUNG,
                TEXT_QUERY_MILLISECONDS,
                c.byref(result),
            )  # WM_GETTEXT; no native input or activation.
            item["text"] = text.value if ok else None
            item["text_query_completed"] = bool(ok)
        return item

    @callback
    def visit(window, unused):
        owner = w.DWORD()
        thread = user.GetWindowThreadProcessId(window, c.byref(owner))
        if owner.value != pid:
            return True
        item = record(window)
        item["thread"] = thread
        item["children"] = []

        @callback
        def child(control, unused):
            item["children"].append(record(control))
            return True

        user.EnumChildWindows(window, child, 0)
        records.append(item)
        return True

    user.EnumWindows(visit, 0)
    return records


def thread_dump(pid, destination):
    kernel = c.WinDLL("kernel32", use_last_error=True)
    kernel.OpenProcess.argtypes = [w.DWORD, w.BOOL, w.DWORD]
    kernel.OpenProcess.restype = w.HANDLE
    kernel.CloseHandle.argtypes = [w.HANDLE]
    helper = c.WinDLL("dbghelp", use_last_error=True)
    helper.MiniDumpWriteDump.argtypes = [w.HANDLE, w.DWORD, w.HANDLE, w.DWORD, c.c_void_p, c.c_void_p, c.c_void_p]
    process = kernel.OpenProcess(PROCESS_QUERY_INFORMATION_VM_READ, False, pid)
    if not process:
        raise c.WinError(c.get_last_error())
    try:
        with destination.open("wb") as output:
            if not helper.MiniDumpWriteDump(
                process, pid, msvcrt.get_osfhandle(output.fileno()), MINIDUMP_WITH_THREAD_INFO, None, None, None
            ):
                raise c.WinError(c.get_last_error())
    finally:
        kernel.CloseHandle(process)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pid", type=int, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--before-foreground", type=int)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    errors = {}
    for name, operation in (
        (
            "dialog_state",
            lambda: (args.output / "dialogs.json").write_text(
                json.dumps(dialog_state(args.pid), ensure_ascii=False, indent=2), encoding="utf-8"
            ),
        ),
        ("thread_dump", lambda: thread_dump(args.pid, args.output / "save-copy.dmp")),
        ("screenshots", lambda: capture([args.pid], args.output, {"foreground": args.before_foreground})),
    ):
        try:
            operation()
        except Exception as error:
            errors[name] = repr(error)
    (args.output / "capture-errors.json").write_text(json.dumps(errors, indent=2), encoding="utf-8")
    return int(bool(errors))


if __name__ == "__main__":
    raise SystemExit(main())
