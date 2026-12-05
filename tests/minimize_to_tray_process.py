"""Original tray preference restart and real hidden-window reuse through public commands."""

import argparse
import contextlib
import ctypes
import shutil
import subprocess
import sys
import tempfile
from ctypes import wintypes
from pathlib import Path

from localization_package import menu_id, menus, read_settings
from localization_process import Acceptance
from resource_process import wait_state
from window_routing_process import incoming, wait_for_x11_window


@contextlib.contextmanager
def fixture_directory(evidence):
    with tempfile.TemporaryDirectory(prefix="tray-process-") as name:
        try:
            yield Path(name).resolve()
        except BaseException as error:
            try:
                shutil.copytree(name, evidence / f"tray-failure-{Path(name).name}")
            except OSError as capture_error:
                error.add_note(f"Tray fixture capture failed: {capture_error!r}")
            raise


def exit_app(app):
    app.begin("menu", str(menu_id(app.state, "Exit")))
    assert app.process.wait(timeout=4) == 0


def native_publication(app):
    if sys.platform != "win32":
        result = subprocess.check_output(
            [
                "gdbus",
                "call",
                "--session",
                "--dest",
                "org.kde.StatusNotifierWatcher",
                "--object-path",
                "/StatusNotifierWatcher",
                "--method",
                "org.freedesktop.DBus.Properties.Get",
                "org.kde.StatusNotifierWatcher",
                "RegisteredStatusNotifierItems",
            ],
            text=True,
            timeout=2,
        )
        return "/StatusNotifierItem" in result
    user = ctypes.WinDLL("user32")
    shell = ctypes.WinDLL("shell32")

    class Identity(ctypes.Structure):
        _fields_ = [
            ("size", wintypes.DWORD),
            ("window", wintypes.HWND),
            ("id", wintypes.UINT),
            ("guid", ctypes.c_byte * 16),
        ]

    callback = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    user.EnumWindows.argtypes = [callback, wintypes.LPARAM]
    user.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
    shell.Shell_NotifyIconGetRect.argtypes = [ctypes.POINTER(Identity), ctypes.POINTER(wintypes.RECT)]
    shell.Shell_NotifyIconGetRect.restype = ctypes.c_long
    found = []

    @callback
    def visit(window, _):
        pid = wintypes.DWORD()
        user.GetWindowThreadProcessId(window, ctypes.byref(pid))
        if pid.value == app.process.pid:
            # Pinned wxWidgets taskbar.cpp uses notification identity 99.
            identity = Identity(ctypes.sizeof(Identity), window, 99)
            bounds = wintypes.RECT()
            if shell.Shell_NotifyIconGetRect(ctypes.byref(identity), ctypes.byref(bounds)) >= 0:
                found.append(bounds.right > bounds.left and bounds.bottom > bounds.top)
        return True

    user.EnumWindows(visit, 0)
    return any(found)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    args = parser.parse_args()
    args.evidence.mkdir(parents=True, exist_ok=True)
    with fixture_directory(args.evidence) as directory:
        fixture = Acceptance(args, directory)
        for save, explicit in ((True, False), (False, False), (False, True)):
            app = fixture.start(extra="MinimizeToTray=1\n", save=save)
            try:
                app.choose(menu_id(app.state, "Minimize to Tray"))
                if explicit:
                    app.choose(menu_id(app.state, "Save Settings Now"))
                exit_app(app)
            finally:
                app.stop()
            expected = not (save or explicit)
            assert read_settings(fixture.config).getboolean("Settings", "MinimizeToTray", fallback=False) == expected
            restarted = fixture.launch()
            try:
                assert menus(restarted.state)[menu_id(restarted.state, "Minimize to Tray")]["checked"] == str(
                    int(expected)
                )
                exit_app(restarted)
            finally:
                restarted.stop()
        print(
            "PASS: actual process restart imports tray preference, exit/explicit saving and disabled exit saving",
            flush=True,
        )
        target = fixture.working / "retained.txt"
        target.write_bytes(b"retained\r\nsecond\r\n")
        app = fixture.start(extra="MinimizeToTray=1\nEscFunction=1\n", startup=target)
        requester = None
        try:
            if app.state["backend"] == "GdkX11Display":
                wait_for_x11_window(app.process)
            fixture.dirty(app)
            before = dict(app.state)
            app.send("close")
            app.state = wait_state(app.folder, app.process, lambda state: state["shown"] == "0", timeout=4)
            assert native_publication(app), "Hidden actual process has a real native tray publication"
            requester = incoming(fixture, ("-ro", "-g", "2,1", str(target)))
            assert requester.process.wait(timeout=4) == 0
            app.state = wait_state(app.folder, app.process, lambda state: state["shown"] == "1", timeout=4)
            assert not native_publication(app), "Reuse restores and withdraws the actual native tray publication"
            app.send("snapshot")
            for field in ("length", "dirty", "document_path", "caret_position", "read_only", "can_undo"):
                assert app.state[field] == before[field], (field, before[field], app.state[field])
            app.choose(menu_id(app.state, "Undo"))
            assert app.state["dirty"] == "0" and app.state["can_redo"] == "1"
            assert target.read_bytes() == b"retained\r\nsecond\r\n"
            exit_app(app)
        finally:
            app.stop()
            if requester:
                requester.stop()
        print(
            "PASS: actual same-file requester restores hidden tray process with dirty document/history/caret retained",
            flush=True,
        )


if __name__ == "__main__":
    main()
