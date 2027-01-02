"""Position commands through a real application process and its INI file."""

import argparse
import ctypes as c
import ctypes.util
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from contextlib import ExitStack, contextmanager
from ctypes import wintypes as w
from pathlib import Path

from native_windows import read_unicode_clipboard
from resource_process import wait_state
from support.app_package import bundle_application, menu_id, menus, read_settings
from support.observed_app import Process, retain_startup_failure

# Pinned Notepad4/Scintilla and native platform protocol values.
CSIDL_LOCAL_APPDATA = 0x1C
MONITOR_DEFAULTTONEAREST = 2
SPI_GETWORKAREA = 0x30
CLIPBOARD_PEER_TIMEOUT_SECONDS = 5
FAILURE_QUERY_TIMEOUT_SECONDS = 2

CAPTIONS = {
    1033: ("Sticky Window Position", "Clear Position History", "Window Position", "Save Settings Now"),
    2052: ("固定窗口位置(S)", "清除位置记录(H)", "窗口位置(W)", "立即保存设置(N)"),
    1028: ("固定視窗位置(S)", "清除位置記錄(H)", "視窗位置(W)", "立即儲存設定(N)"),
}


def native_rectangle(app, *, deadline=None):
    """Query the owned native outer rectangle independently of the app observer."""
    if sys.platform == "win32":
        from reference_capture.capture_window_positions import Placement

        user = c.WinDLL("user32", use_last_error=True)
        user.GetWindowPlacement.argtypes = [w.HWND, c.POINTER(Placement)]
        placement = Placement(c.sizeof(Placement))
        assert user.GetWindowPlacement(int(app.state["frame_handle"]), c.byref(placement))
        normal = placement.normal
        return (normal.left, normal.top, normal.right - normal.left, normal.bottom - normal.top)
    identity = app.state["frame_x11_window"]
    if deadline is None:
        deadline = time.monotonic() + 4
    while True:
        extents = subprocess.check_output(["xprop", "-id", identity, "_NET_FRAME_EXTENTS"], text=True)
        if "=" in extents:
            info = subprocess.check_output(["xwininfo", "-id", identity], text=True)
            # Frame extents can arrive before MapNotify; only a viewable owned
            # window has the actual outer rectangle tested below.
            if "Map State: IsViewable" in info:
                break
        if time.monotonic() >= deadline:
            detail = subprocess.check_output(["xwininfo", "-id", identity, "-tree"], text=True)
            properties = subprocess.check_output(["xprop", "-id", identity], text=True)
            raise AssertionError(
                f"owned X11 frame not yet mapped with frame extents: {extents}\n{detail}\n{properties}"
            )
        time.sleep(0.01)

    def number(label):
        return int(re.search(rf"{label}:\s+(-?\d+)", info)[1])

    left, right, top, bottom = map(int, extents.split("=", 1)[1].split(","))
    return (
        number("Absolute upper-left X") - left,
        number("Absolute upper-left Y") - top,
        number("Width") + left + right,
        number("Height") + top + bottom,
    )


def prepare_geometry(app, expected_size=None):
    """Acknowledge this frame's startup within the existing native map budget."""
    if app.state["backend"] != "GdkX11Display":
        return
    deadline = time.monotonic() + 4
    native_rectangle(app, deadline=deadline)
    app.begin("snapshot")

    def ready(state):
        if state["sequence"] != str(app.sequence) or state["initial_position_pending"] != "0":
            return False
        # X11 may acknowledge an earlier natural-size Configure before GTK's
        # requested startup resize arrives. This scene must observe both views
        # at its exact expected size within the same native-map budget.
        return expected_size is None or (
            tuple(int(state[key]) for key in ("frame_width", "frame_height")) == expected_size
            and native_rectangle(app, deadline=deadline)[2:] == expected_size
        )

    app.state = wait_state(
        app.folder,
        app.process,
        ready,
        timeout=max(0, deadline - time.monotonic()),
    )
    assert app.state["result"] == "ok", app.state


def native_clipboard():
    if sys.platform == "win32":
        user, kernel = c.WinDLL("user32"), c.WinDLL("kernel32")
        return read_unicode_clipboard(user, kernel)
    gtk, glib, clipboard = gtk_clipboard()
    gtk.gtk_clipboard_wait_for_text.argtypes = [c.c_void_p]
    gtk.gtk_clipboard_wait_for_text.restype = c.c_void_p
    glib.g_free.argtypes = [c.c_void_p]
    pointer = gtk.gtk_clipboard_wait_for_text(clipboard)
    assert pointer
    try:
        return c.string_at(pointer).decode("utf-8")
    finally:
        glib.g_free(pointer)


def gtk_clipboard():
    gtk, gdk, glib = [c.CDLL(ctypes.util.find_library(name)) for name in ("gtk-3", "gdk-3", "glib-2.0")]
    gtk.gtk_init_check.argtypes = [c.c_void_p, c.c_void_p]
    assert gtk.gtk_init_check(None, None)
    gdk.gdk_atom_intern_static_string.argtypes = [c.c_char_p]
    gdk.gdk_atom_intern_static_string.restype = c.c_void_p
    gtk.gtk_clipboard_get.argtypes = [c.c_void_p]
    gtk.gtk_clipboard_get.restype = c.c_void_p
    return gtk, glib, gtk.gtk_clipboard_get(gdk.gdk_atom_intern_static_string(b"CLIPBOARD"))


@contextmanager
def seed_clipboard(peer=None):
    if sys.platform == "win32":
        user = c.WinDLL("user32")
        assert user.OpenClipboard(None)
        try:
            assert user.EmptyClipboard()
        finally:
            user.CloseClipboard()
        yield
    else:
        # The owner must answer TARGETS while this driver waits for the app's
        # Copy acknowledgement. Reuse the independently pumping native peer.
        with tempfile.TemporaryDirectory(prefix="wxnotepad-position-clipboard-") as temporary:
            folder = Path(temporary)
            (folder / "offer.txt").write_bytes(b"owned window-position fixture seed")
            process = subprocess.Popen([str(peer), str(folder)], stdout=subprocess.DEVNULL, stderr=sys.stderr)

            def request(value):
                (folder / "response").unlink(missing_ok=True)
                packet = folder / "request.tmp"
                packet.write_text(value, encoding="utf-8")
                packet.replace(folder / "request")

            failure = None
            try:
                request("utility-offer")
                deadline = time.monotonic() + CLIPBOARD_PEER_TIMEOUT_SECONDS
                while not (folder / "response").exists():
                    assert process.poll() is None, ("Clipboard seed peer exited", process.returncode)
                    assert time.monotonic() < deadline, "Independent clipboard seed must become ready"
                    time.sleep(0.01)
                assert (folder / "response").read_text(encoding="utf-8") == "ready"
                yield
            except BaseException as error:
                failure = error
                raise
            finally:
                try:
                    try:
                        assert process.poll() is None, ("Clipboard seed peer exited before quit", process.returncode)
                        request("quit")
                        assert process.wait(timeout=CLIPBOARD_PEER_TIMEOUT_SECONDS) == 0, process.returncode
                    finally:
                        if process.poll() is None:
                            process.kill()
                            process.wait(timeout=CLIPBOARD_PEER_TIMEOUT_SECONDS)
                except Exception as cleanup_error:
                    if failure is None:
                        raise
                    failure.add_note(f"Clipboard seed peer cleanup failed: {cleanup_error!r}")


def native_work_area(app):
    if sys.platform == "win32":
        from reference_capture.capture_window_positions import Monitor

        user = c.WinDLL("user32")
        user.MonitorFromWindow.argtypes = [w.HWND, w.DWORD]
        user.MonitorFromWindow.restype = w.HANDLE
        user.GetMonitorInfoW.argtypes = [w.HANDLE, c.POINTER(Monitor)]
        monitor = Monitor(c.sizeof(Monitor))
        assert user.GetMonitorInfoW(
            user.MonitorFromWindow(int(app.state["frame_handle"]), MONITOR_DEFAULTTONEAREST), c.byref(monitor)
        )
        return monitor.work.left, monitor.work.top, monitor.work.right, monitor.work.bottom
    values = subprocess.check_output(["xprop", "-root", "_NET_WORKAREA"], text=True).split("=", 1)[1]
    x, y, width, height = [int(value) for value in values.split(",")[:4]]
    return x, y, x + width, y + height


def within_work_area(app):
    x, y, width, height = native_rectangle(app)
    left, top, right, bottom = native_work_area(app)
    try:
        assert left <= x and top <= y and x + width <= right and y + height <= bottom, (
            (x, y, width, height),
            (left, top, right, bottom),
        )
    except AssertionError as error:
        retain_position_failure(error, app)
        raise


def retain_position_failure(error, app):
    """Retain X11 evidence after the original assertion, before owned-app cleanup."""
    destination = os.environ.get("WXNOTEPAD_DISPLAY_LOG_DIR")
    if not destination or app.state.get("backend") != "GdkX11Display":
        return
    try:
        report = Path(destination) / f"window-position-{app.process.pid}"
        report.mkdir(parents=True, exist_ok=True)
        (report / "geometry-failure.json").write_text(
            json.dumps({"assertion": error.args, "observed_state": app.state}, indent=2), encoding="utf-8"
        )
        retain_startup_failure(error, report, [(app.folder, app.process)], Path(app.log.name))
        identity = app.state["frame_x11_window"]
        queries = {
            "window-properties": [
                "xprop",
                "-id",
                identity,
                "WM_NORMAL_HINTS",
                "WM_HINTS",
                "_NET_FRAME_EXTENTS",
                "_NET_WM_STATE",
                "_NET_WM_PID",
                "_GTK_FRAME_EXTENTS",
            ],
            "window-tree": ["xwininfo", "-id", identity, "-stats", "-tree"],
            "root-properties": [
                "xprop",
                "-root",
                "_NET_WORKAREA",
                "_NET_CURRENT_DESKTOP",
                "_NET_DESKTOP_GEOMETRY",
                "_NET_DESKTOP_VIEWPORT",
                "_NET_SUPPORTING_WM_CHECK",
                "_NET_CLIENT_LIST_STACKING",
            ],
            "monitors": ["xrandr", "--listmonitors"],
            "display": ["xrandr", "--current"],
        }
        for name, arguments in queries.items():
            try:
                with (report / f"{name}.log").open("wb") as output:
                    result = subprocess.run(
                        arguments,
                        stdout=output,
                        stderr=subprocess.STDOUT,
                        timeout=FAILURE_QUERY_TIMEOUT_SECONDS,
                        check=False,
                    )
                if result.returncode:
                    error.add_note(f"Window-position {name} query exited {result.returncode}")
            except Exception as capture_error:
                error.add_note(f"Window-position {name} capture: {capture_error!r}")
        error.add_note(f"Window-position failure evidence: {report}")
    except Exception as capture_error:
        error.add_note(f"Window-position failure capture: {capture_error!r}")


def secondary_windows_positions():
    from reference_capture.capture_window_positions import Monitor

    user = c.WinDLL("user32")
    callback = c.WINFUNCTYPE(w.BOOL, w.HANDLE, w.HDC, c.POINTER(w.RECT), w.LPARAM)
    user.EnumDisplayMonitors.argtypes = [w.HDC, c.POINTER(w.RECT), callback, w.LPARAM]
    user.GetMonitorInfoW.argtypes = [w.HANDLE, c.POINTER(Monitor)]
    result = []

    def monitor(handle, _dc, _rect, _data):
        info = Monitor(c.sizeof(Monitor))
        assert user.GetMonitorInfoW(handle, c.byref(info))
        if not info.flags & 1:  # MONITORINFOF_PRIMARY.
            result.append(
                (
                    info.screen.left + 40,
                    info.screen.top + 40,
                    min(640, info.work.right - info.work.left - 80),
                    min(480, info.work.bottom - info.work.top - 80),
                )
            )
        return True

    assert user.EnumDisplayMonitors(None, None, callback(monitor), 0)
    return result


def primary_windows_default():
    user = c.WinDLL("user32")
    user.SystemParametersInfoW.argtypes = [w.UINT, w.UINT, w.LPVOID, w.UINT]
    work = w.RECT()
    assert user.SystemParametersInfoW(SPI_GETWORKAREA, 0, c.byref(work), 0)  # SPI_GETWORKAREA.
    height = work.bottom - work.top - 32
    width = min(work.right - work.left - 32, height)
    # Native placement is in primary workspace coordinates, excluding the
    # work-area offset which CreateWindow/SetSize need in screen coordinates.
    return work.right - work.left - width - 16, 16, width, height


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--installed-directory", type=Path)
    parser.add_argument("--cmake-dir", type=Path)
    parser.add_argument("--scenario", choices=("full", "startup-dpi"), default="full")
    args = parser.parse_args()
    if sys.platform == "win32":
        user = c.WinDLL("user32", use_last_error=True)
        user.SetProcessDpiAwarenessContext.argtypes = [w.HANDLE]
        assert user.SetProcessDpiAwarenessContext(w.HANDLE(-4)), "native measurements use physical PMv2 pixels"
    source = args.executable.resolve()
    with tempfile.TemporaryDirectory(prefix="wxnotepad-position-") as temporary, ExitStack() as fixtures:
        folder = Path(temporary)
        if args.cmake_dir:
            source = bundle_application(source, args.cmake_dir.resolve(), folder / "distribution")
        executable_folder = folder
        installed = None
        if args.installed_directory:
            installed = fixtures.enter_context(
                tempfile.TemporaryDirectory(prefix="wxnotepad-position-", dir=args.installed_directory)
            )
            executable_folder = Path(installed)
        executable = executable_folder / source.name
        shutil.copy2(source, executable)
        if (source.parent / "locale").exists():
            shutil.copytree(source.parent / "locale", executable_folder / "locale")
        config = folder / "wxnotepad.ini"
        environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
        if installed:
            if sys.platform == "win32":
                native = c.create_unicode_buffer(32768)
                assert c.windll.shell32.SHGetFolderPathW(None, CSIDL_LOCAL_APPDATA, None, 0, native) == 0
                config = Path(native.value) / "wxnotepad" / "wxnotepad.ini"
                assert not config.exists(), "Windows installed tests use the approved isolated VM with no user INI"
                fixtures.callback(config.unlink, missing_ok=True)
            else:
                environment["XDG_CONFIG_HOME"] = str(folder / "user-config")
                config = folder / "user-config" / "wxnotepad" / "wxnotepad.ini"
            config.parent.mkdir(parents=True, exist_ok=True)
        run = 0
        tested_dpi = set()

        def launch(arguments=(), *, expected_size=None):
            nonlocal run
            run += 1
            app = Process(executable, folder / f"observed-{run}", environment, arguments=arguments)
            if app.state["backend"] == "GdkX11Display":
                # The observer deliberately permits shown-before-map routing
                # tests. This geometry fixture needs its owned native map first.
                prepare_geometry(app, expected_size)
            tested_dpi.add(int(app.state["dpi"]))
            return app

        if args.scenario == "startup-dpi":
            config.write_text("[Settings]\nSaveSettings=0\n[Settings2]\nUILanguage=1033\n", encoding="utf-16")
            app = launch(("-pos", "100000,100000,640,480,0"), expected_size=(640, 480))
            try:
                actual = native_rectangle(app)
                print(f"Physical startup rectangle={actual}, DPI={app.state['dpi']}", flush=True)
                assert app.state["dpi"] == "96", "reproduction requires the user's secondary 100% monitor"
                assert actual[2:] == (640, 480), actual
                app.close()
            finally:
                app.stop()
            return

        for language, captions in CAPTIONS.items():
            config.write_text(f"[Settings]\nSaveSettings=0\n[Settings2]\nUILanguage={language}\n", encoding="utf-16")
            app = launch(("-n", "-pos", "100,120,640,480,0"), expected_size=(640, 480))
            wayland = app.state["backend"] == "GdkWaylandDisplay"
            try:
                sticky, clear, copy, save = [menu_id(app.state, label) for label in captions]
                entries = menus(app.state)
                assert entries[sticky]["path"].rsplit("/", 1)[0] == entries[clear]["path"].rsplit("/", 1)[0]
                assert entries[sticky]["checked"] == "0" and entries[clear]["enabled"] == "1"
                assert entries[copy]["enabled"] == str(int(not wayland))
                assert tuple(int(app.state[key]) for key in ("frame_width", "frame_height")) == (640, 480), app.state
                if not wayland:
                    actual = native_rectangle(app)
                    assert actual == (100, 120, 640, 480), (actual, (100, 120, 640, 480))
                    with seed_clipboard(args.executable.resolve().with_name("clipboard_peer")):
                        app.choose(copy)
                        copied = native_clipboard()
                    assert copied == ("/pos" if sys.platform == "win32" else "-pos") + " 100,120,640,480,0"
                app.choose(sticky)
                stored = read_settings(config)
                assert stored["Settings2"]["StickyWindowPosition"] == "1"
                assert menus(app.state)[clear]["enabled"] == "0"
                sections = [name for name in stored.sections() if name.startswith("Window Position ")]
                if wayland:
                    assert not sections
                    section = "wxnotepad Wayland Window"
                    assert "WindowPosX" not in stored[section] and "WindowPosY" not in stored[section]
                else:
                    assert len(sections) == 1
                    section = sections[0]
                assert stored[section]["WindowSizeX"] == "640" and stored[section]["WindowSizeY"] == "480"
                app.close()
            finally:
                app.stop()
            app = launch(expected_size=(640, 480))
            try:
                assert tuple(int(app.state[key]) for key in ("frame_width", "frame_height")) == (640, 480), app.state
                if not wayland:
                    actual = native_rectangle(app)
                    assert actual == (100, 120, 640, 480), (actual, (100, 120, 640, 480))
                app.choose(sticky)
                app.choose(clear)
                assert not any(name.startswith("Window Position") for name in read_settings(config).sections())
                app.close()
            finally:
                app.stop()
            if not wayland:
                app = launch(tuple(copied.split()), expected_size=(640, 480))
                try:
                    assert native_rectangle(app) == (100, 120, 640, 480), "copied public parameters round-trip"
                    app.close()
                finally:
                    app.stop()
        if not wayland:
            # Imported history from an absent monitor/resolution must use the
            # available desktop's no-history layout, without changing the INI.
            config.write_text(
                "[Settings]\nSaveSettings=0\nWindowPosX=100000\nWindowPosY=100000\n"
                "[Settings2]\nUILanguage=1033\n[Window Position 12345x6789]\n"
                "WindowPosX=100000\nWindowPosY=100000\nWindowSizeX=640\nWindowSizeY=480\n",
                encoding="utf-16",
            )
            original = read_settings(config)
            app = launch()
            try:
                within_work_area(app)
                no_history = native_rectangle(app)
                app.close()
                assert read_settings(config) == original
            finally:
                app.stop()
            app = launch(("-pos", "100000,100000,640,480,0"), expected_size=(640, 480))
            try:
                within_work_area(app)
                assert native_rectangle(app)[2:] == (640, 480), native_rectangle(app)
                app.close()
            finally:
                app.stop()
        # Reuse the actual resolution section recorded by the native frame.
        # The right edge cannot be represented, but Wayland only needs the size.
        config.write_text(
            "[Settings]\nSaveSettings=0\n[Settings2]\nUILanguage=1033\n"
            f"[{section}]\nWindowPosX=2147483647\nWindowPosY=120\nWindowSizeX=640\nWindowSizeY=480\n",
            encoding="utf-16",
        )
        original = read_settings(config)
        app = launch()
        try:
            if wayland:
                size = tuple(int(app.state[key]) for key in ("frame_width", "frame_height"))
                assert size == (640, 480), ("Wayland ignores stale position fields", size)
            else:
                actual = native_rectangle(app)
                assert actual == no_history, ("invalid history falls back to default placement", actual, no_history)
            app.close()
            assert read_settings(config) == original
        finally:
            app.stop()
        config.write_text("[Settings]\nSaveSettings=1\n[Settings2]\nUILanguage=1033\n", encoding="utf-16")
        app = launch(("-pos", "100,120,640,480,1"))
        try:
            assert app.state["maximized"] == "1", app.state
            app.close()
        finally:
            app.stop()
        stored = read_settings(config)
        position_sections = [
            name
            for name in stored.sections()
            if name.startswith("Window Position ") or name == "wxnotepad Wayland Window"
        ]
        assert len(position_sections) == 1
        record = stored[position_sections[0]]
        assert tuple(int(record[key]) for key in ("WindowSizeX", "WindowSizeY", "WindowMaximized")) == (640, 480, 1), (
            dict(record)
        )
        app = launch()
        try:
            assert app.state["maximized"] == "1", "ordinary restart restores saved maximized state"
            app.close()
        finally:
            app.stop()
        if sys.platform == "win32":
            for position in secondary_windows_positions():
                config.write_text("[Settings]\nSaveSettings=0\n[Settings2]\nUILanguage=1033\n", encoding="utf-16")
                argument = ",".join(map(str, (*position, 0)))
                app = launch(("-pos", argument))
                try:
                    assert native_rectangle(app) == position, (native_rectangle(app), position)
                    with seed_clipboard():
                        app.choose(menu_id(app.state, "Window Position"))
                        copied = native_clipboard()
                    assert copied == "/pos " + argument
                    app.choose(menu_id(app.state, "Save Settings Now"))
                    app.close()
                finally:
                    app.stop()
                app = launch(tuple(copied.split()))
                try:
                    assert native_rectangle(app) == position, (
                        "non-primary copied launch preserves physical normal rectangle"
                    )
                    app.choose(menu_id(app.state, "Clear Position History"))
                    app.close()
                finally:
                    app.stop()
                app = launch()
                try:
                    assert native_rectangle(app) == primary_windows_default(), (
                        "cleared non-primary history restarts with original primary-workspace default"
                    )
                    app.close()
                finally:
                    app.stop()
                app = launch(("--window-position", argument))
                try:
                    assert native_rectangle(app) == position, "internal startup retains physical secondary dimensions"
                    app.close()
                finally:
                    app.stop()
        print("PASS: English/Simplified/Traditional commands, real INI restore and copied public five-field launch")
        print(f"Observed native DPI: {sorted(tested_dpi)}")


if __name__ == "__main__":
    main()
