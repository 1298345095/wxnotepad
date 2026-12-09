"""Original /i startup through real processes, native tray publication and routing."""

import argparse
import ctypes
import json
import os
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes
from pathlib import Path

from localization_process import PREFERENCE, Acceptance
from minimize_to_tray_process import exit_app, native_publication
from resource_process import wait_state
from startup_multifile_process import package_pids
from startup_options_process import pending_start
from support.app_package import environment, menu_id, menus, read_settings, settings
from support.observed_app import Child, Process
from window_routing_process import incoming

CAPTIONS = {
    "en": ("Minimize to Tray", "Exit"),
    "zh_CN": ("最小化到托盘(Z)", "退出(X)"),
    "zh_TW": ("最小化到狀態列(Z)", "結束(X)"),
}


def native_hidden(app, deadline=None):
    if sys.platform == "win32":
        user = ctypes.WinDLL("user32")
        user.IsWindowVisible.argtypes = [wintypes.HWND]
        user.GetForegroundWindow.restype = wintypes.HWND
        handle = int(app.state["frame_handle"])
        assert not user.IsWindowVisible(handle), "Tray startup withdraws the actual native/taskbar window"
        assert user.GetForegroundWindow() != handle, "Tray startup does not own foreground focus"
    elif app.state["backend"] == "GdkX11Display":
        native = subprocess.check_output(["xwininfo", "-id", app.state["frame_x11_window"]], text=True, timeout=2)
        assert "Map State: IsUnMapped" in native, native
    elif app.state["backend"] == "GdkWaylandDisplay":
        from weston_scene import mapped_toplevel

        scene = subprocess.check_output(["weston-debug", "scene-graph"], text=True, timeout=2)
        # The hidden flag can precede Wayland's unmap commit. Reuse only the
        # caller's existing observation budget before the same native assertion.
        # Callers without a deadline retain their original single-snapshot check.
        while (
            deadline is not None
            and mapped_toplevel(scene, app.process.pid)
            and (remaining := deadline - time.monotonic()) > 0
        ):
            time.sleep(min(0.01, remaining))
            if (remaining := deadline - time.monotonic()) <= 0:
                break
            scene = subprocess.check_output(["weston-debug", "scene-graph"], text=True, timeout=min(2, remaining))
        assert not mapped_toplevel(scene, app.process.pid), "Tray startup withdraws the actual compositor window"


def startup(fixture):
    settings(fixture.config, 1033, "MinimizeToTray=0\nFullScreenMode=1\n", save=True)
    app = pending_start(
        fixture.executable,
        fixture.directory / "tray-empty",
        environment(fixture.executable, fixture.observation),
        ("-i",),
        fixture.working,
    )
    requester = None
    try:
        hidden_deadline = time.monotonic() + 4
        app.state = wait_state(app.folder, app.process, lambda state: state["shown"] == "0", timeout=4)
        assert native_publication(app), "Original /i publishes a real native restoration entry"
        native_hidden(app, hidden_deadline)
        assert app.state["length"] == "0" and app.state["document_path"] == ""
        assert menus(app.state)[menu_id(app.state, "Minimize to Tray")]["checked"] == "0"
        requester = incoming(fixture, ("-r",))
        assert requester.process.wait(timeout=4) == 0
        app.state = wait_state(app.folder, app.process, lambda state: state["shown"] == "1", timeout=4)
        assert not native_publication(app), "Normal reuse restores the tray instance"
        if app.state["backend"] == "GdkX11Display":
            native = subprocess.check_output(
                ["xprop", "-id", app.state["frame_x11_window"], "_NET_WM_STATE"], text=True, timeout=2
            )
            assert "_NET_WM_STATE_FULLSCREEN" not in native, "Pinned /i skips the persisted startup fullscreen policy"
        elif sys.platform == "win32":
            user = ctypes.WinDLL("user32")
            user.GetWindowLongW.argtypes = [wintypes.HWND, ctypes.c_int]
            window_style_index = -16  # GWL_STYLE.
            caption_style = 0x00C00000
            assert (
                user.GetWindowLongW(int(app.state["frame_handle"]), window_style_index) & caption_style == caption_style
            ), "Pinned /i restores the ordinary captioned window"
        exit_app(app)
        assert not read_settings(fixture.config).getboolean("Settings", "MinimizeToTray", fallback=False)
        assert read_settings(fixture.config).getint("Settings", "FullScreenMode") == 1
    finally:
        app.stop()
        if requester:
            requester.stop()
    print("PASS: empty /i native startup, public reuse restoration and transient preference", flush=True)


def file_startup(fixture):
    target = fixture.working / "startup.py"
    target.write_bytes(b"first\r\nsecond\r\n")
    for code, language in PREFERENCE.items():
        preference = code == "zh_CN"
        settings(fixture.config, language, f"MinimizeToTray={int(preference)}\n", save=True)
        ordinary = fixture.launch(code, startup=target)
        before = dict(ordinary.state)
        tray = incoming(
            fixture,
            (
                "/I" if sys.platform == "win32" else "--I",
                {"en": "-r", "zh_CN": "-ns", "zh_TW": "-rs"}[code],
                "-e",
                "utf8",
                "-s",
                "python",
                "-g",
                "2,3",
                "-utf16",
                "-lf",
                str(target),
            ),
            code,
        )
        requester = None
        try:
            hidden_deadline = time.monotonic() + 4
            tray.state = wait_state(tray.folder, tray.process, lambda state: state["shown"] == "0", timeout=4)
            assert tray.process.pid != ordinary.process.pid and native_publication(tray)
            native_hidden(tray, hidden_deadline)
            ordinary.send("snapshot")
            for field in ("document_path", "length", "dirty", "encoding", "caret_position", "shown"):
                assert ordinary.state[field] == before[field], (field, ordinary.state, before)
            assert menus(tray.state)[menu_id(tray.state, CAPTIONS[code][0])]["checked"] == str(int(preference))
            # Close the independent ordinary editor before public -r restoration,
            # so receiver selection is unambiguous on both native backends.
            ordinary.begin("menu", str(menu_id(ordinary.state, CAPTIONS[code][1])))
            assert ordinary.process.wait(timeout=4) == 0
            if sys.platform == "linux":
                ready = fixture.directory / f"native-ready-{code}"
                ready.touch()
                env = dict(os.environ, WXNOTEPAD_KDE_NATIVE_READY=str(ready))
                subprocess.run(
                    [
                        sys.executable,
                        str(Path(__file__).with_name("tray_native_host.py")),
                        os.environ["WXNOTEPAD_KDE_HOST_PID"],
                        "native",
                    ],
                    env=env,
                    check=True,
                    timeout=12,
                )
            else:
                requester = incoming(fixture, ("-r",), code)
                assert requester.process.wait(timeout=4) == 0
            tray.state = wait_state(tray.folder, tray.process, lambda state: state["shown"] == "1", timeout=4)
            assert not native_publication(tray)
            assert Path(tray.state["document_path"]) == target
            assert (tray.state["encoding"], tray.state["bom"], tray.state["eol_mode"]) == ("UTF-16LE", "1", "2")
            assert tray.state["scheme_override"] == "Python" and tray.state["caret_position"] == "8", tray.state
            saved = fixture.working / f"saved-{code}.py"
            tray.send("save", str(saved))
            assert saved.read_bytes() == bytes.fromhex("fffe") + "first\nsecond\n".encode("utf-16-le")
            tray.begin("menu", str(menu_id(tray.state, CAPTIONS[code][1])))
            assert tray.process.wait(timeout=4) == 0
            stored = read_settings(fixture.config)
            assert stored.getboolean("Settings", "MinimizeToTray", fallback=False) == preference
            assert stored["Settings"]["UnrelatedSetting"] == "keep"
            assert stored["Settings2"]["UnrelatedLanguage"] == "preserved"
        finally:
            ordinary.stop()
            tray.stop()
            if requester:
                requester.stop()
    assert target.read_bytes() == b"first\r\nsecond\r\n"
    print(
        "PASS: English/Simplified/Traditional /i bypass, native restore, format/scheme/caret and saved preference",
        flush=True,
    )


def multiple_files(fixture):
    before_settings = settings(fixture.config, 1033, "MinimizeToTray=0\n")
    targets = [fixture.working / f"multi-{index}.txt" for index in range(2)]
    for index, target in enumerate(targets):
        target.write_bytes(f"A{index}\r\nB{index}\r\n".encode())
    observed = fixture.directory / "multi-children"
    observed.mkdir()
    apps = []
    before_processes = package_pids(fixture.executable)
    env = environment(fixture.executable, observed)
    with (fixture.logs / "multi-parent.log").open("wb") as log:
        parent = subprocess.Popen(
            [str(fixture.executable), "-i", "-rs", "-g", "2,2", "+", *map(str, targets)],
            cwd=fixture.working,
            env=env,
            stdout=log,
            stderr=log,
        )
        try:
            assert parent.wait(timeout=5) == 0, "Multi-file dispatcher exits before creating an empty editor"
            deadline = time.monotonic() + 15
            while len(apps) < 2 and time.monotonic() < deadline:
                folders = [
                    folder for folder in observed.iterdir() if folder.name.isdigit() and (folder / "state").exists()
                ]
                assert len(folders) <= 2, ("No extra hidden parent editor", folders)
                known = {app.process.pid for app in apps}
                for folder in folders:
                    if int(folder.name) not in known:
                        apps.append(
                            Process.attach(folder, Child(int(folder.name)), lambda state: state["shown"] == "0")
                        )
                if len(apps) < 2:
                    time.sleep(0.01)
            assert len(apps) == 2 and len({app.process.pid for app in apps}) == 2
            assert all(app.process.pid != parent.pid and native_publication(app) for app in apps)
            assert package_pids(fixture.executable) - before_processes == {app.process.pid for app in apps}
            assert {Path(app.state["document_path"]) for app in apps} == set(targets)
            for app in apps:
                native_hidden(app, deadline)
                requester = incoming(fixture, ("-ns", app.state["document_path"]))
                try:
                    assert requester.process.wait(timeout=4) == 0
                    app.state = wait_state(app.folder, app.process, lambda state: state["shown"] == "1", timeout=4)
                    assert app.state["caret_position"] == "5" and app.state["dirty"] == "0"
                    exit_app(app)
                finally:
                    requester.stop()
            assert len(list(observed.iterdir())) == 2, "Dispatcher never creates a hidden blank parent"
        finally:
            for app in apps:
                app.stop()
            for pid in package_pids(fixture.executable) - before_processes - {parent.pid}:
                child = Child(pid)
                child.terminate()
                child.wait(timeout=5)
            if parent.poll() is None:
                parent.terminate()
                parent.wait(timeout=5)
    assert fixture.config.read_bytes() == before_settings, "Temporary /i preserves the saved configuration"
    print("PASS: /i multi-file creates exactly two recoverable native tray processes and no blank parent", flush=True)


def fallback(fixture):
    settings(fixture.config, 1033, "MinimizeToTray=0\n")
    target = fixture.working / "fallback.txt"
    target.write_bytes(b"reachable\r\nsecond\r\n")
    app = incoming(fixture, ("-i", "-g", "2,3", str(target)))
    requester = None
    try:
        app.state = wait_state(
            app.folder,
            app.process,
            lambda state: (
                state["sequence"] == "0" and (state["backend"] == "GdkWaylandDisplay" or state["shown"] == "0")
            ),
            timeout=4,
        )
        try:
            published = native_publication(app)
        except subprocess.CalledProcessError:
            published = False
        assert not published, "Missing host/rejected registration never publishes a restoration entry"
        if app.state["backend"] == "GdkX11Display":
            state = subprocess.check_output(
                ["xprop", "-id", app.state["frame_x11_window"], "WM_STATE", "_NET_WM_STATE"],
                text=True,
                timeout=2,
            )
            assert "Iconic" in state and "_NET_WM_STATE_SKIP_TASKBAR" not in state, state
        if app.state["backend"] == "GdkWaylandDisplay":
            from weston_scene import mapped_toplevel

            deadline = time.monotonic() + 4
            while time.monotonic() < deadline:
                scene = subprocess.check_output(["weston-debug", "scene-graph"], text=True, timeout=2)
                if not mapped_toplevel(scene, app.process.pid):
                    break
                time.sleep(0.01)
            assert not mapped_toplevel(scene, app.process.pid), "Fallback minimizes the actual compositor window"
        requester = incoming(fixture, ("-r",))
        assert requester.process.wait(timeout=4) == 0
        if app.state["backend"] == "GdkWaylandDisplay":
            subprocess.run(
                [
                    sys.executable,
                    str(Path(__file__).with_name("tray_native_host.py")),
                    str(app.process.pid),
                    "restore",
                    "any",
                ],
                check=True,
                timeout=12,
            )
        app.state = wait_state(app.folder, app.process, lambda state: state["shown"] == "1", timeout=4)
        assert Path(app.state["document_path"]) == target and app.state["caret_position"] == "13", app.state
        output = fixture.working / "fallback-saved.txt"
        app.send("save", str(output))
        assert output.read_bytes() == target.read_bytes()
        exit_app(app)
    except AssertionError:
        from resource_process import observation_context

        report = fixture.logs / "fallback-failure"
        report.mkdir(parents=True, exist_ok=True)
        (report / "context.json").write_text(
            json.dumps(observation_context(app.folder, app.process), indent=2), encoding="utf-8"
        )
        if os.environ.get("GDK_BACKEND") == "wayland":
            scene = subprocess.check_output(["weston-debug", "scene-graph"], text=True, timeout=2)
            (report / "scene.txt").write_text(scene, encoding="utf-8")
        raise
    finally:
        app.stop()
        if requester:
            requester.stop()
    print(
        "PASS: /i no-host/rejected native taskbar fallback and normal restoration retain actual file/caret", flush=True
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument("--fallback", action="store_true")
    args = parser.parse_args()
    args.evidence.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="start-in-tray-") as name:
        fixture = Acceptance(args, Path(name).resolve())
        if args.fallback:
            fallback(fixture)
        else:
            startup(fixture)
            file_startup(fixture)
            multiple_files(fixture)


if __name__ == "__main__":
    main()
