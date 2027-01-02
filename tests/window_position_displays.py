"""Actual XRandR monitor movement, default positions and removed-monitor history."""

import ctypes as c
import ctypes.util
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from support.app_package import menu_id, read_settings
from support.observed_app import Process
from window_position_process import (
    gtk_clipboard,
    native_clipboard,
    native_rectangle,
    prepare_geometry,
    retain_position_failure,
    seed_clipboard,
)


def run(*arguments):
    subprocess.run(arguments, check=True, capture_output=True, text=True)


def rectangle(app, expected):
    deadline = time.monotonic() + 4
    while True:
        actual = native_rectangle(app, deadline=deadline)
        if actual == expected:
            return
        assert time.monotonic() < deadline, (actual, expected)
        time.sleep(0.01)


def primary_default():
    gtk_clipboard()  # Initialize an independent native GDK display connection.
    gdk = c.CDLL(ctypes.util.find_library("gdk-3"))
    gdk.gdk_display_get_default.restype = c.c_void_p
    gdk.gdk_display_get_primary_monitor.argtypes = [c.c_void_p]
    gdk.gdk_display_get_primary_monitor.restype = c.c_void_p
    display = gdk.gdk_display_get_default()
    monitor = gdk.gdk_display_get_primary_monitor(display)
    if not monitor:
        gdk.gdk_display_get_monitor.argtypes = [c.c_void_p, c.c_int]
        gdk.gdk_display_get_monitor.restype = c.c_void_p
        monitor = gdk.gdk_display_get_monitor(display, 0)

    class Rectangle(c.Structure):
        _fields_ = [("x", c.c_int), ("y", c.c_int), ("width", c.c_int), ("height", c.c_int)]

    work = Rectangle()
    gdk.gdk_monitor_get_workarea.argtypes = [c.c_void_p, c.POINTER(Rectangle)]
    gdk.gdk_monitor_get_workarea(monitor, c.byref(work))
    height = work.height - 32
    width = min(work.width - 32, height)
    return work.x + work.width - width - 16, work.y + 16, width, height


def main():
    if sys.platform != "linux" or os.environ.get("GDK_BACKEND") != "x11":
        print("XRandR monitor acceptance requires the private X11 backend.")
        return 77
    assert os.environ.get("DISPLAY") not in (None, ":0", ":0.0") and os.environ.get("XAUTHORITY")
    with tempfile.TemporaryDirectory(prefix="wxnotepad-position-displays-") as temporary:
        folder = Path(temporary)
        source = Path(sys.argv[1]).resolve()
        executable = folder / source.name
        shutil.copy2(source, executable)
        config = folder / "wxnotepad.ini"
        config.write_text("[Settings]\nSaveSettings=0\n[Settings2]\nUILanguage=1033\n", encoding="utf-16")
        environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
        # Xvfb retains its physical output. The added RandR logical monitors
        # exercise GDK monitor selection; both default rectangles also fit the
        # physical WM work area so placement is not clipped by a different bound.
        run("xrandr", "--setmonitor", "PositionLeft", "540/143x1000/265+0+0", "none")
        run("xrandr", "--setmonitor", "PositionRight", "1050/278x1000/265+540+0", "none")
        try:
            inventory = subprocess.check_output(["xrandr", "--listmonitors"], text=True)
            assert inventory.splitlines()[0] == "Monitors: 3", inventory
            expected_primary = primary_default()
            app = Process(executable, folder / "right", environment, arguments=("-pos", "850,40,640,480,0"))
            try:
                rectangle(app, (850, 40, 640, 480))
                app.choose(menu_id(app.state, "Save Settings Now"))
                stored = read_settings(config)
                group = stored["Window Position 1050x1000"]
                try:
                    assert tuple(
                        int(group[key]) for key in ("WindowPosX", "WindowPosY", "WindowSizeX", "WindowSizeY")
                    ) == (850, 40, 640, 480), dict(group)
                except AssertionError as error:
                    # Capture before cleanup removes the owned frame and settings.
                    retain_position_failure(error, app)
                    raise
                run("xdotool", "windowactivate", "--sync", app.state["frame_x11_window"])
                run("xdotool", "key", "--clearmodifiers", "ctrl+shift+p")
                rectangle(app, (606, 16, 968, 968))
                with seed_clipboard(source.with_name("clipboard_peer")):
                    app.choose(menu_id(app.state, "Window Position"))
                    assert native_clipboard() == "-pos 606,16,968,968,0"
                run("xdotool", "key", "--clearmodifiers", "ctrl+shift+p")
                rectangle(app, (556, 16, 968, 968))
                app.choose(menu_id(app.state, "Clear Position History"))
                app.close()
            finally:
                app.stop()
            app = Process(executable, folder / "cleared", environment)
            try:
                rectangle(app, expected_primary)
                app.close()
            finally:
                app.stop()
            app = Process(executable, folder / "saved-again", environment, arguments=("-pos", "850,40,640,480,0"))
            try:
                app.choose(menu_id(app.state, "Save Settings Now"))
                app.close()
            finally:
                app.stop()
            run("xrandr", "--delmonitor", "PositionRight")
            app = Process(executable, folder / "removed", environment)
            try:
                rectangle(app, expected_primary)
                app.close()
            finally:
                app.stop()
            # A removed equal-resolution monitor still selects an existing
            # group. Maximized history must retain the fitted normal rectangle.
            config.write_text(
                "[Settings]\nSaveSettings=0\nWindowPosX=100000\nWindowPosY=100000\n"
                "[Settings2]\nUILanguage=1033\n[Window Position 1600x1000]\n"
                "WindowPosX=100000\nWindowPosY=100000\nWindowSizeX=4000\nWindowSizeY=3000\nWindowMaximized=1\n",
                encoding="utf-16",
            )
            app = Process(executable, folder / "maximized-fitted", environment)
            try:
                prepare_geometry(app)
                assert app.state["maximized"] == "1", app.state
                with seed_clipboard(source.with_name("clipboard_peer")):
                    app.choose(menu_id(app.state, "Window Position"))
                    exported = native_clipboard()
                assert exported == "-pos 0,0,1600,1000,1", exported
                app.choose(menu_id(app.state, "Save Settings Now"))
                saved = read_settings(config)["Window Position 1600x1000"]
                assert tuple(
                    int(saved[key])
                    for key in ("WindowPosX", "WindowPosY", "WindowSizeX", "WindowSizeY", "WindowMaximized")
                ) == (0, 0, 1600, 1000, 1), dict(saved)
                app.close()
            finally:
                app.stop()
            print(
                "PASS: actual non-primary XRandR outer coordinates, right/left default, copy and removed-monitor history"
            )
        finally:
            monitors = subprocess.check_output(["xrandr", "--listmonitors"], text=True)
            for name in ("PositionRight", "PositionLeft"):
                if name in monitors:
                    run("xrandr", "--delmonitor", name)
    return 0


if __name__ == "__main__":
    sys.exit(main())
