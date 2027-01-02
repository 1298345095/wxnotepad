"""Advanced switches through ordinary startup, owned native geometry and settings."""

import argparse
import ctypes as c
import ctypes.util
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes as w
from pathlib import Path

from resource_process import wait_state
from support.app_package import environment, menu_id, read_settings
from support.observed_app import Process, wait_child
from window_position_process import (
    CAPTIONS,
    native_rectangle,
    native_work_area,
    prepare_geometry,
    retain_position_failure,
)

# Match the existing Process startup observation timeout; do not add another budget.
STARTUP_OBSERVATION_TIMEOUT_SECONDS = 15

FEEDBACK = {
    1033: "Wayland manages window position and alignment; only the size was requested.",
    2052: "Wayland 管理窗口位置和对齐方式；此处仅请求了窗口大小。",
    1028: "Wayland 管理視窗位置與對齊方式；此處僅要求了視窗大小。",
}
# The resulting layouts were independently captured from pinned Notepad4. These
# names describe expected results, rather than reimplementing its flag parser.
FORMS = (
    ("0", "system"),
    ("O", "system"),
    ("D", "default-right"),
    ("S", "default-right"),
    ("DL", "default-left"),
    ("SL", "default-left"),
    ("F", "full-area"),
    ("L", "left"),
    ("R", "right"),
    ("T", "top"),
    ("B", "bottom"),
    ("M", "full-margin"),
    ("FM", "full-margin"),
    ("LM", "left-margin"),
    ("RM", "margin"),
    ("TM", "top-margin"),
    ("BM", "bottom-margin"),
    ("LTM", "top-left-margin"),
    ("RBM", "bottom-right-margin"),
    ("LR", "right"),
    ("TB", "bottom"),
    ("LF", "full-area"),
    ("FL", "left"),
    ("MF", "full-margin"),
    ("ML", "left-margin"),
    ("LFM", "full-margin"),
    ("FLM", "left-margin"),
    ("MM", "full-margin"),
)


def expected_rectangle(layout, work):
    left, top, right, bottom = work
    width, height = right - left, bottom - top
    half_width, half_height = width // 2, height // 2
    default_width = min(width - 32, height - 32)
    # Worked expected outer rectangles from the original, parameterized by the
    # independently queried desktop work area (physical pixels on Windows).
    return {
        "system": None,
        "full-area": (left, top, width, height),
        "left": (left, top, half_width, height),
        "right": (half_width, top, half_width, height),
        "top": (left, top, width, half_height),
        "bottom": (left, half_height, width, half_height),
        "full-margin": (left + 8, top + 8, width - 16, height - 16),
        "left-margin": (left + 8, top + 8, half_width - 12, height - 16),
        "margin": (half_width + 4, top + 8, half_width - 12, height - 16),
        "top-margin": (left + 8, top + 8, width - 16, half_height - 12),
        "bottom-margin": (left + 8, half_height + 4, width - 16, half_height - 12),
        "top-left-margin": (left + 8, top + 8, half_width - 12, half_height - 12),
        "bottom-right-margin": (half_width + 4, half_height + 4, half_width - 12, half_height - 12),
        "default-left": (left + 16, top + 16, default_width, height - 32),
        "default-right": (right - default_width - 16, top + 16, default_width, height - 32),
        "numeric-colon": (100, 120, 640, 480),
    }[layout]


def outer_rectangle(app):
    if sys.platform != "win32":
        return native_rectangle(app)
    user = c.WinDLL("user32", use_last_error=True)
    user.GetWindowRect.argtypes = [w.HWND, c.POINTER(w.RECT)]
    rect = w.RECT()
    assert user.GetWindowRect(int(app.state["frame_handle"]), c.byref(rect))
    return rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top


def work_area(app):
    if sys.platform == "win32":
        return native_work_area(app)

    # Query the real backend's advertised monitor size without inventing a
    # global position or requiring an unrelated X11 window manager.
    class Rectangle(c.Structure):
        _fields_ = [(name, c.c_int) for name in ("x", "y", "width", "height")]

    gtk = c.CDLL(ctypes.util.find_library("gtk-3"))
    gdk = c.CDLL(ctypes.util.find_library("gdk-3"))
    gtk.gtk_init_check.argtypes = [c.c_void_p, c.c_void_p]
    assert gtk.gtk_init_check(None, None)
    gdk.gdk_display_get_default.restype = c.c_void_p
    gdk.gdk_display_get_primary_monitor.argtypes = [c.c_void_p]
    gdk.gdk_display_get_primary_monitor.restype = c.c_void_p
    gdk.gdk_display_get_monitor.argtypes = [c.c_void_p, c.c_int]
    gdk.gdk_display_get_monitor.restype = c.c_void_p
    gdk.gdk_monitor_get_workarea.argtypes = [c.c_void_p, c.POINTER(Rectangle)]
    display = gdk.gdk_display_get_default()
    monitor = gdk.gdk_display_get_primary_monitor(display) or gdk.gdk_display_get_monitor(display, 0)
    assert monitor, "GTK advertises an actual monitor"
    rectangle = Rectangle()
    gdk.gdk_monitor_get_workarea(monitor, c.byref(rectangle))
    if app.state["backend"] == "GdkWaylandDisplay":
        return 0, 0, rectangle.width, rectangle.height
    return rectangle.x, rectangle.y, rectangle.x + rectangle.width, rectangle.y + rectangle.height


class Fixture:
    def __init__(self, executable, root, language):
        self.root, self.language = root, language
        self.executable = root / executable.name
        shutil.copy2(executable, self.executable)
        if (executable.parent / "locale").exists():
            shutil.copytree(executable.parent / "locale", root / "locale")
        self.config = root / "wxnotepad.ini"
        self.configuration()
        self.sample = root / "document.txt"
        self.original = "placement preserves 文档😀\r\nsecond line\n".encode()
        self.sample.write_bytes(self.original)
        self.children = root / "children"
        self.children.mkdir()
        self.env = environment(self.executable, self.children)
        self.run = 0
        self.records = []

    def configuration(self):
        self.config.write_text(
            f"[Settings]\nSaveSettings=0\nWarnLineEndings=0\nUnrelatedSetting=keep\n"
            f"[Settings2]\nUILanguage={self.language}\n",
            encoding="utf-16",
        )

    def launch(self, arguments=()):
        self.run += 1
        return Process(
            self.executable,
            self.root / f"observed-{self.run}",
            self.env,
            arguments=("-n", *arguments, str(self.sample)),
        )

    def verify(self, app, layout, form, *, advanced=True, exact_position=True):
        prepare_geometry(app)
        assert app.state["menu_top.0.label"] == {1033: "&File", 2052: "文件(&F)", 1028: "檔案(&F)"}[self.language]
        assert app.state["length"] == str(len(self.original))
        assert app.state["dirty"] == "0" and app.state["focus"] == "1"
        assert app.state["maximized"] == "0"
        wayland = app.state["backend"] == "GdkWaylandDisplay"
        expected = expected_rectangle(layout, work_area(app))
        if not wayland:
            if expected is not None:
                prepare_geometry(app, expected[2:])
                actual = native_rectangle(app) if layout == "numeric-colon" else outer_rectangle(app)
                if exact_position:
                    assert actual == expected, (form, actual, expected)
                else:
                    assert actual[2:] == expected[2:], (form, actual, expected)
            else:
                assert native_rectangle(app)[2:] != (640, 480)
        elif advanced and layout not in ("system", "numeric-colon"):
            assert app.state["status.6.text"] == FEEDBACK[self.language]
            assert (int(app.state["frame_width"]), int(app.state["frame_height"])) == expected[2:]
        assert self.sample.read_bytes() == self.original
        self.records.append(
            {
                "form": form,
                "expected": expected,
                "native": None if wayland else outer_rectangle(app),
                "size": [app.state["frame_width"], app.state["frame_height"]],
                "dpi": app.state["dpi"],
                "backend": app.state["backend"],
            }
        )

    def cases(self, cases):
        prefix = "/" if sys.platform == "win32" else "-"
        for index, (suffix, layout) in enumerate(cases):
            # Both aliases, optional colon, and case-insensitive combinations.
            name = "p" if index % 2 else "pos"
            colon = ":" if index % 3 else ""
            form = prefix + name + colon + suffix
            app = self.launch((form,))
            try:
                self.verify(app, layout, form)
                app.close()
            finally:
                app.stop()
        # The delivered strict five-number syntax remains valid with a colon.
        for form in (prefix + "pos:", prefix + "p:"):
            app = self.launch((form, "100,120,640,480,0"))
            try:
                self.verify(app, "numeric-colon", form)
                app.close()
            finally:
                app.stop()
        if len(cases) == len(FORMS):
            for arguments, layout in (
                ((prefix + "posf", prefix + "p:rm"), "margin"),
                ((prefix + "p:rm", prefix + "posf"), "full-area"),
                ((prefix + "pos", "100,120,640,480,1", prefix + "posdl"), "default-left"),
                ((prefix + "posf", prefix + "pos", "100,120,640,480,0"), "numeric-colon"),
            ):
                app = self.launch(arguments)
                try:
                    self.verify(app, layout, " ".join(arguments))
                    app.close()
                finally:
                    app.stop()

    def lifecycle(self):
        sticky, _, _, save = CAPTIONS[self.language]
        app = self.launch(("-pos", "100,120,640,480,1"))
        try:
            app.choose(menu_id(app.state, sticky))
            frozen = read_settings(self.config)
            groups = {
                name: dict(frozen[name]) for name in frozen if name.startswith(("Window Position", "wxnotepad Wayland"))
            }
            if app.state["backend"] == "GdkWaylandDisplay":
                assert "WindowPosX" not in frozen["wxnotepad Wayland Window"]
                assert "WindowPosY" not in frozen["wxnotepad Wayland Window"]
            assert groups and frozen["Settings2"]["StickyWindowPosition"] == "1"
            app.close()
        finally:
            app.stop()

        app = self.launch(("-posRBM",))
        try:
            self.verify(app, "bottom-right-margin", "sticky override")
            app.choose(menu_id(app.state, save))
            stored = read_settings(self.config)
            assert {name: dict(stored[name]) for name in groups} == groups
            assert stored["Settings"]["UnrelatedSetting"] == "keep"
            before = set(self.children.iterdir()) if self.children.exists() else set()
            restart = {1033: "Restart", 2052: "重新启动(T)", 1028: "重新啟動(R)"}[self.language]
            app.begin("menu", str(menu_id(app.state, restart)))
            app.process.wait(timeout=10)
            assert app.process.returncode == 0
            child = wait_child(self.children, {path.name for path in before})
            try:
                self.verify(
                    child, "bottom-right-margin", "restart numeric placement", advanced=False, exact_position=False
                )
                assert child.state["document_path"] == str(self.sample)
                child.close()
            finally:
                child.stop()
        finally:
            app.stop()
        startup_deadline = time.monotonic() + STARTUP_OBSERVATION_TIMEOUT_SECONDS
        app = self.launch()
        try:
            if app.state["backend"] == "GdkX11Display":
                # The initial shown snapshot can precede the WM's maximize reply.
                # Reuse the startup observation budget and await protocol completion.
                app.state = wait_state(
                    app.folder,
                    app.process,
                    lambda state: state["initial_position_pending"] == "0",
                    timeout=max(0, startup_deadline - time.monotonic()),
                )
            # Startup overrides do not replace sticky history on restart/exit.
            assert app.state["maximized"] == "1", app.state["maximized"]
            app.close()
        finally:
            app.stop()

    def displays(self):
        # Real logical RandR monitors belong only to this private X11 server.
        assert os.environ.get("DISPLAY") not in (None, ":0", ":0.0") and os.environ.get("XAUTHORITY")

        def run(*args):
            return subprocess.run(args, check=True, capture_output=True, text=True)

        run("xrandr", "--setmonitor", "AdvancedLeft", "540/143x1000/265+0+0", "none")
        run("xrandr", "--setmonitor", "AdvancedRight", "1050/278x1000/265+540+0", "none")
        try:
            assert run("xrandr", "--listmonitors").stdout.splitlines()[0] == "Monitors: 3"
            app = self.launch(("-pos", "850,40,640,480,0"))
            try:
                prepare_geometry(app, (640, 480))
                assert native_rectangle(app) == (850, 40, 640, 480)
                app.choose(menu_id(app.state, "Sticky Window Position"))
                stored = read_settings(self.config)
                assert "Window Position 1050x1000" in stored
                history = dict(stored["Window Position 1050x1000"])
                app.close()
            finally:
                app.stop()
            # The physical primary overlaps these logical test monitors. Its
            # default rectangle fits their native WM bounds, while its x=616
            # differs from the secondary monitor's x=606 default rectangle.
            app = self.launch(("-posd",))
            try:
                self.verify(app, "default-right", "primary layout despite secondary sticky history")
                app.close()
            except BaseException as error:
                retain_position_failure(error, app)
                raise
            finally:
                app.stop()
            assert dict(read_settings(self.config)["Window Position 1050x1000"]) == history
        finally:
            run("xrandr", "--delmonitor", "AdvancedLeft")
            run("xrandr", "--delmonitor", "AdvancedRight")
        app = self.launch()
        try:
            self.verify(app, "default-right", "removed monitor history")
            app.close()
        finally:
            app.stop()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--language", type=int, choices=(1033, 2052, 1028), default=1033)
    parser.add_argument(
        "--scenario",
        choices=(
            "matrix",
            "localized",
            "lifecycle",
            "displays",
            "full-area",
            "margin",
            "default-left",
            "system",
            "numeric-colon",
        ),
        default="matrix",
    )
    parser.add_argument("--evidence", type=Path)
    args = parser.parse_args()
    if args.evidence:
        os.environ.setdefault("WXNOTEPAD_DISPLAY_LOG_DIR", str(args.evidence))
    if os.environ.get("GDK_BACKEND") == "wayland":
        if (
            os.environ.get("DISPLAY") in (None, ":0", ":0.0")
            or not os.environ.get("XAUTHORITY")
            or not os.environ.get("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS")
        ):
            raise RuntimeError("Placement pointer preparation requires the private test display")
        # Keep toolbar command help from replacing the placement feedback.
        subprocess.run(["xdotool", "mousemove", "--sync", "0", "0"], check=True, timeout=2)
    if sys.platform == "win32":
        user = c.WinDLL("user32", use_last_error=True)
        user.SetProcessDpiAwarenessContext.argtypes = [w.HANDLE]
        assert user.SetProcessDpiAwarenessContext(w.HANDLE(-4))
    if args.scenario == "displays" and (sys.platform != "linux" or os.environ.get("GDK_BACKEND") != "x11"):
        return 77
    with tempfile.TemporaryDirectory(prefix="wxnotepad-advanced-position-") as temporary:
        root = Path(temporary).resolve()
        fixture = Fixture(args.executable.resolve(), root, args.language)
        try:
            if args.scenario == "lifecycle":
                fixture.lifecycle()
            elif args.scenario == "displays":
                fixture.displays()
            else:
                if args.scenario == "localized":
                    cases = (("RBM", "bottom-right-margin"), ("SL", "default-left"), ("o", "system"))
                else:
                    cases = (
                        FORMS
                        if args.scenario == "matrix"
                        else tuple(case for case in FORMS if case[1] == args.scenario)[:1]
                    )
                fixture.cases(cases)
            if args.evidence:
                args.evidence.mkdir(parents=True, exist_ok=False)
                (args.evidence / "records.json").write_text(json.dumps(fixture.records, indent=2), encoding="utf-8")
        except BaseException:
            report = (
                args.evidence
                or Path(os.environ.get("WXNOTEPAD_DISPLAY_LOG_DIR", args.executable.parent / "Testing/Temporary"))
                / f"advanced-placement-failure-{os.getpid()}"
            )
            shutil.copytree(root, report, dirs_exist_ok=True)
            raise
    print(f"PASS: advanced placement {args.scenario}, language {args.language}", flush=True)


if __name__ == "__main__":
    sys.exit(main())
