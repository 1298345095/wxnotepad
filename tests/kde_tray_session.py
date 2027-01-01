"""Run tray acceptance against KDE's real system-tray applet on the private display."""

import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.runtime.weston_scene import input_ready_toplevel  # noqa: E402 -- Reuse the native scene observer from tools.

HOST_READY_TIMEOUT_SECONDS = 12
HOST_QUERY_TIMEOUT_SECONDS = 2


def main():
    env = dict(os.environ)
    backend = env.get("GDK_BACKEND")
    if backend not in ("x11", "wayland"):
        raise RuntimeError("KDE tray acceptance requires the existing private X11 or Wayland session")
    prefix = Path(env["WXNOTEPAD_KDE_PREFIX"]) if env.get("WXNOTEPAD_KDE_PREFIX") else None
    with tempfile.TemporaryDirectory(prefix="wxnotepad-kde-tray-") as temporary:
        root = Path(temporary)
        for key, name in (
            ("HOME", "home"),
            ("XDG_CONFIG_HOME", "config"),
            ("XDG_CACHE_HOME", "cache"),
            ("XDG_DATA_HOME", "data"),
        ):
            folder = root / name
            folder.mkdir()
            env[key] = str(folder)
        app_env = dict(env)
        if prefix:
            library = prefix / "usr/lib/x86_64-linux-gnu"
            env.update(
                LD_LIBRARY_PATH=f"{library}:{library / 'libproxy'}",
                QT_PLUGIN_PATH=str(library / "qt6/plugins"),
                QML_IMPORT_PATH=str(library / "qt6/qml"),
                QML2_IMPORT_PATH=str(library / "qt6/qml"),
                XDG_DATA_DIRS=f"{prefix / 'usr/share'}:/usr/share",
            )
        env.update(
            QT_QPA_PLATFORM="wayland" if backend == "wayland" else "xcb",
            QT_QUICK_BACKEND="software",
            KDE_SESSION_VERSION="6",
            KDE_FULL_SESSION="true",
            QT_LINUX_ACCESSIBILITY_ALWAYS_ON="1",
            QT_ACCESSIBILITY="1",
            DBUS_SYSTEM_BUS_ADDRESS="unix:path=" + str(root / "no-system-bus"),
        )
        (root / "config/kded6rc").write_text("[Module-statusnotifierwatcher]\nautoload=true\n", encoding="utf-8")
        children = []
        logs = []
        try:
            for binary, arguments in (
                ("kded6", []),
                (
                    "plasmoidviewer",
                    [
                        "-c",
                        "org.kde.panel",
                        "-f",
                        "horizontal",
                        "-l",
                        "topedge",
                        "-a",
                        "org.kde.plasma.systemtray",
                        "-s",
                        "800x200",
                    ],
                ),
            ):
                executable = str(prefix / "usr/bin" / binary) if prefix else shutil.which(binary)
                if not executable:
                    raise RuntimeError(
                        "Actual KDE tray acceptance needs plasma-workspace, plasma-desktop and plasma-sdk"
                    )
                log = (root / f"{binary}.log").open("w+", encoding="utf-8")
                logs.append(log)
                children.append(
                    subprocess.Popen([executable, *arguments], env=env, stdout=log, stderr=subprocess.STDOUT)
                )
            deadline = time.monotonic() + HOST_READY_TIMEOUT_SECONDS
            while (remaining := deadline - time.monotonic()) > 0:
                try:
                    ready = subprocess.run(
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
                            "IsStatusNotifierHostRegistered",
                        ],
                        env=env,
                        capture_output=True,
                        text=True,
                        timeout=min(HOST_QUERY_TIMEOUT_SECONDS, remaining),
                    )
                except subprocess.TimeoutExpired:
                    ready = None
                if ready is not None and ready.returncode == 0 and "true" in ready.stdout:
                    if backend == "wayland":
                        scene = subprocess.check_output(["weston-debug", "scene-graph"], text=True, timeout=2)
                        surfaces = re.findall(rf"role xdg_toplevel, PID {children[1].pid}, surface ID (\d+),", scene)
                        panel_visible = any(
                            input_ready_toplevel(scene, children[1].pid, int(surface)) for surface in surfaces
                        )
                    else:
                        panel = subprocess.run(
                            ["xdotool", "search", "--onlyvisible", "--pid", str(children[1].pid)],
                            capture_output=True,
                            text=True,
                            timeout=2,
                        )
                        panel_visible = panel.returncode == 0 and panel.stdout.strip()
                    if not panel_visible:
                        time.sleep(0.05)
                        continue
                    print("Actual KDE system-tray host:", ready.stdout.strip(), flush=True)
                    app_env["WXNOTEPAD_KDE_HOST_PID"] = str(children[1].pid)
                    if sys.argv[-1] in ("native", "nativemenu"):
                        app_env["WXNOTEPAD_KDE_NATIVE_READY"] = str(root / "native-ready")
                        native = subprocess.Popen(
                            [
                                sys.executable,
                                str(Path(__file__).with_name("tray_native_host.py")),
                                str(children[1].pid),
                                sys.argv[-1],
                            ],
                            env=app_env,
                        )
                        children.append(native)
                        result = subprocess.call(sys.argv[1:], env=app_env)
                        native_result = native.wait(timeout=12)
                        return result or native_result
                    return subprocess.call(sys.argv[1:], env=app_env)
                if any(child.poll() is not None for child in children):
                    break
                time.sleep(0.05)
            raise RuntimeError("KDE's actual system-tray applet did not register a host")
        finally:
            for child in children:
                if child.poll() is None:
                    child.terminate()
            for child in children:
                try:
                    child.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    child.kill()
                    child.wait(timeout=3)
            for log in logs:
                log.seek(0)
                print(log.read(), end="")
                log.close()


if __name__ == "__main__":
    sys.exit(main())
