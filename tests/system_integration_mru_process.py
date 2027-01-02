"""Real dialog/config persistence and Windows Recent Items; isolated elevated VM only."""

import argparse
import ctypes
import json
import os
import subprocess
import sys
import time
from pathlib import Path

from localization_native import Dialogs
from support.app_package import menu_id, read_settings
from support.observed_app import Process

BM_GETCHECK = 0x00F0
GENERIC_READ = 0x80000000
FILE_SHARE_READ = 0x00000001
OPEN_EXISTING = 3
APPLICATION = "Enable Taskbar Jump List."


def main():
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("evidence", type=Path)
    parser.add_argument("mode", choices=("retry", "existing"))
    parser.add_argument("--pwsh", default="pwsh")
    args = parser.parse_args()
    assert sys.platform == "win32" and os.environ.get("WXNOTEPAD_INTEGRATION_TEST_VM") == "1"
    args.evidence.mkdir(parents=True, exist_ok=False)
    config = args.evidence / "wxnotepad.ini"
    config.write_text(
        "[Settings]\nWarnLineEndings=0\n[Flags]\nShellUseSystemMRU=0\n[Settings2]\nUILanguage=1033\n", encoding="utf-16"
    )
    app = Process(
        args.executable.resolve(), args.evidence / "app", dict(os.environ), arguments=("--config", str(config), "/n")
    )
    native = Dialogs(args.evidence)
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.CreateFileW.argtypes = [
        ctypes.c_wchar_p,
        ctypes.c_uint32,
        ctypes.c_uint32,
        ctypes.c_void_p,
        ctypes.c_uint32,
        ctypes.c_uint32,
        ctypes.c_void_p,
    ]
    kernel.CreateFileW.restype = ctypes.c_void_p
    kernel.CloseHandle.argtypes = [ctypes.c_void_p]
    lock = None
    try:
        app.begin("menu", str(menu_id(app.state, "System Integration...")))
        window = native.wait(app.process, "System Integration")
        controls = [child for child in native.children(window) if native.title(child) == APPLICATION]
        assert len(controls) == 1, native.texts(window)

        def selected():
            return native.user.SendMessageW(controls[0], BM_GETCHECK, 0, 0) == 1

        assert bool(selected()) == (args.mode == "existing"), "Prepare absent/existing registration for this executable"
        snapshots = {}

        def capture(name):
            snapshots[name] = {
                "texts": native.texts(window),
                "jump_list_selected": selected(),
                "system_mru": read_settings(config).getboolean("Flags", "ShellUseSystemMRU"),
            }
            (args.evidence / "states.json").write_text(json.dumps(snapshots, indent=2), encoding="utf-8")
            return snapshots[name]

        if args.mode == "retry":
            # An actual OS sharing lock permits IniDocument.Load but rejects replacement at Save.
            lock = kernel.CreateFileW(str(config), GENERIC_READ, FILE_SHARE_READ, None, OPEN_EXISTING, 0, None)
            assert lock not in (None, ctypes.c_void_p(-1).value), ctypes.get_last_error()
            native.click(window, APPLICATION)
            for attempt in ("first-failure", "retry-still-locked"):
                native.click(window, "Apply")
                state = capture(attempt)
                assert any("Could not save the system recent-files preference." in text for text in state["texts"]), (
                    state
                )
                assert not state["system_mru"], state
                assert state["jump_list_selected"], "Keep the user's selected Jump List choice after preference failure"
            assert kernel.CloseHandle(lock)
            lock = None
        native.click(window, "Apply")
        state = capture("saved")
        assert state["system_mru"], "A successful Apply must persist the selected Jump List's MRU preference"
        assert any("read back successfully" in text for text in state["texts"]), state
        native.click(window, "OK")
        app.finish()
        # This is the public open command in the SAME process: it catches a stale runtime MRU flag.
        document = args.evidence / ("mru-" + args.evidence.name + ".txt")
        document.write_text("Recent Items after preference retry\n", encoding="utf-8")
        recent = Path(os.environ["APPDATA"]) / "Microsoft/Windows/Recent"
        shortcut_pattern = document.stem + "*.lnk"
        assert not list(recent.glob(shortcut_pattern)), shortcut_pattern
        app.send("open", str(document))
        deadline = time.monotonic() + 10
        while not list(recent.glob(shortcut_pattern)) and time.monotonic() < deadline:
            time.sleep(0.05)
        shortcuts = list(recent.glob(shortcut_pattern))
        assert len(shortcuts) == 1, "Opening a file after successful Apply must publish a Windows Recent Items shortcut"
        shortcut = shortcuts[0]
        # Resolve the actual user-visible shortcut through Windows Shell, not app internals.
        resolver = args.evidence / "shortcut-target.ps1"
        resolver.write_text(
            "param([string]$Path)\n[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false)\n"
            "(New-Object -ComObject WScript.Shell).CreateShortcut($Path).TargetPath | ConvertTo-Json -Compress\n",
            encoding="utf-8",
        )
        result = subprocess.run(
            [args.pwsh, "-NoProfile", "-File", str(resolver), str(shortcut)],
            check=True,
            capture_output=True,
            encoding="utf-8",
        )
        target = json.loads(result.stdout)
        (args.evidence / "recent-item.json").write_text(
            json.dumps({"shortcut": str(shortcut), "target": target}, indent=2), encoding="utf-8"
        )
        assert Path(target).resolve() == document.resolve(), target
        app.send("close")
        assert app.process.wait(10) == 0
        assert read_settings(config).getboolean("Flags", "ShellUseSystemMRU"), (
            "The preference remains saved after close"
        )
    finally:
        if lock is not None:
            kernel.CloseHandle(lock)
        app.stop()
    print("PASS: actual MRU preference persistence and Recent Items", args.mode)


if __name__ == "__main__":
    main()
