"""A real medium-integrity application cannot acknowledge an elevated handoff."""

import argparse
import ctypes
import subprocess
import tempfile
import uuid
from ctypes import wintypes
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    shell = ctypes.WinDLL("shell32", use_last_error=True)
    if shell.IsUserAnAdmin():
        print("SKIP: this case needs a real medium token; it never simulates one")
        return 77
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.CreateEventW.argtypes = [ctypes.c_void_p, wintypes.BOOL, wintypes.BOOL, wintypes.LPCWSTR]
    kernel.CreateEventW.restype = wintypes.HANDLE
    kernel.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel.WaitForSingleObject.restype = wintypes.DWORD
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    name = "Local\\wxnotepad-elevation-acceptance-" + str(uuid.uuid4())
    event = kernel.CreateEventW(None, True, False, name)
    if not event:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        with tempfile.TemporaryDirectory(prefix="run-admin-medium-") as directory:
            config = Path(directory) / "settings.ini"
            config.write_text("[Settings]\nSaveSettings=0\n[Settings2]\nUILanguage=1033\n", encoding="utf-16")
            result = subprocess.run(
                [str(args.executable.resolve()), "-n", "--config", str(config), "--elevation-ready", name],
                timeout=15,
                check=False,
                capture_output=True,
            )
            assert result.returncode != 0, ("medium child rejects elevated startup", result)
            wait_timeout = 258
            assert kernel.WaitForSingleObject(event, 0) == wait_timeout, "medium child never publishes elevated ready"
        print("PASS: actual medium-token application refuses elevated startup acknowledgement")
        return 0
    finally:
        kernel.CloseHandle(event)


if __name__ == "__main__":
    raise SystemExit(main())
