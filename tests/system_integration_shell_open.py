"""Open a real sample through registered Shell verbs or actual Notepad IFEO."""

import argparse
import ctypes as c
import os
import subprocess
import sys
from ctypes import wintypes as w
from pathlib import Path

from localization_package import wait_child

COINIT_APARTMENTTHREADED = 0x2
COINIT_DISABLE_OLE1DDE = 0x4
SEE_MASK_NOCLOSEPROCESS = 0x40
PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
PROCESS_NAME_WIN32 = 0
SW_SHOWNORMAL = 1
MAXIMUM_PROCESS_IMAGE_CHARACTERS = 32768


class ShellExecuteInfo(c.Structure):
    _fields_ = [
        ("size", w.DWORD),
        ("mask", w.ULONG),
        ("window", w.HWND),
        ("verb", w.LPCWSTR),
        ("file", w.LPCWSTR),
        ("parameters", w.LPCWSTR),
        ("directory", w.LPCWSTR),
        ("show", c.c_int),
        ("instance", w.HINSTANCE),
        ("id_list", c.c_void_p),
        ("class_name", w.LPCWSTR),
        ("class_key", w.HKEY),
        ("hotkey", w.DWORD),
        ("icon", w.HANDLE),
        ("process", w.HANDLE),
    ]


def main():
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("evidence", type=Path)
    parser.add_argument("mode", choices=("context", "notepad"))
    args = parser.parse_args()
    assert sys.platform == "win32" and os.environ.get("WXNOTEPAD_INTEGRATION_TEST_VM") == "1"
    args.evidence.mkdir(parents=True, exist_ok=False)
    sample = args.evidence / "真实打开 含空格 繁體.txt"
    expected = "Actual registered Shell launch opens these bytes.\r\n简体 繁體 🎨\r\n".encode()
    sample.write_bytes(expected)
    root = args.evidence / "shell-children"
    root.mkdir()
    os.environ["WXNOTEPAD_OBSERVE_ROOT"] = str(root)
    ole = c.OleDLL("ole32")
    ole.CoInitializeEx.argtypes = [c.c_void_p, w.DWORD]
    ole.CoInitializeEx.restype = c.c_long
    # Shell handlers can require an STA; the SDK specifies this initialization.
    ole.CoInitializeEx(None, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)
    shell = c.WinDLL("shell32", use_last_error=True)
    kernel = c.WinDLL("kernel32", use_last_error=True)
    kernel.CloseHandle.argtypes = [w.HANDLE]
    kernel.OpenProcess.argtypes = [w.DWORD, w.BOOL, w.DWORD]
    kernel.OpenProcess.restype = w.HANDLE
    kernel.QueryFullProcessImageNameW.argtypes = [w.HANDLE, w.DWORD, w.LPWSTR, c.POINTER(w.DWORD)]
    launcher = None
    info = None
    if args.mode == "notepad":
        launcher = subprocess.Popen([str(Path(os.environ["WINDIR"]) / "System32/notepad.exe"), str(sample)])
    else:
        shell.ShellExecuteExW.argtypes = [c.POINTER(ShellExecuteInfo)]
        shell.ShellExecuteExW.restype = w.BOOL
        info = ShellExecuteInfo(
            size=c.sizeof(ShellExecuteInfo),
            mask=SEE_MASK_NOCLOSEPROCESS,
            verb="wxnotepad",
            file=str(sample),
            show=SW_SHOWNORMAL,
        )
        assert shell.ShellExecuteExW(c.byref(info)), c.WinError(c.get_last_error())
    app = None
    try:
        app = wait_child(root)
        process = kernel.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, app.process.pid)
        assert process, c.WinError(c.get_last_error())
        try:
            image = c.create_unicode_buffer(MAXIMUM_PROCESS_IMAGE_CHARACTERS)
            size = w.DWORD(len(image))
            assert kernel.QueryFullProcessImageNameW(process, PROCESS_NAME_WIN32, image, c.byref(size))
            assert Path(image.value).samefile(args.executable), (image.value, args.executable)
        finally:
            kernel.CloseHandle(process)
        assert Path(app.state["document_path"]).samefile(sample), app.state
        assert app.state["length"] == str(len(expected)) and app.state["dirty"] == "0", app.state
        copy = args.evidence / "actual-document-readback.txt"
        app.send("save", str(copy))
        assert copy.read_bytes() == expected
        app.send("close")
        assert app.process.wait(10) == 0
    finally:
        if app is not None:
            app.stop()
        if info is not None and info.process:
            kernel.CloseHandle(info.process)
        if launcher is not None and launcher.poll() is None:
            launcher.terminate()
            launcher.wait(10)
    ole.CoUninitialize()
    print("PASS: actual", args.mode, "launch, native executable identity, Unicode document and exact readback bytes")


if __name__ == "__main__":
    main()
