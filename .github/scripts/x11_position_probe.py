"""Candidate minimal replay of main CI's absent-monitor startup boundary."""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

source = Path(sys.argv[1]).resolve()
executable = Path(sys.argv[2]).resolve()
sys.path.insert(0, str(source / "tests"))
import window_position_process as fixture

original_within = fixture.within_work_area


def query(*arguments):
    try:
        return subprocess.check_output(arguments, text=True, timeout=2)
    except (OSError, subprocess.SubprocessError) as error:
        return f"unavailable: {error!r}"


def geometry(app, label):
    return {
        "label": label,
        "monotonic": time.monotonic(),
        "pid": app.process.pid,
        "native": fixture.native_rectangle(app),
        "work": fixture.native_work_area(app),
        "state": {
            key: value
            for key, value in app.state.items()
            if key.startswith(("frame_", "normal_", "initial_"))
            or key in ("dpi", "backend", "sequence", "maximized", "shown", "active")
        },
        "hints": query(
            "xprop", "-id", app.state["frame_x11_window"], "WM_NORMAL_HINTS", "_NET_FRAME_EXTENTS", "_NET_WM_PID"
        ),
        "root": query("xprop", "-root", "_NET_WORKAREA", "_NET_SUPPORTING_WM_CHECK", "_NET_CLIENT_LIST_STACKING"),
        "monitors": query("xrandr", "--listmonitors"),
        "tree": query("xwininfo", "-root", "-tree"),
    }


def checked_within(app):
    try:
        original_within(app)
    except AssertionError as failure:
        print(f"Original assertion: {failure!r}", flush=True)
        try:
            print(json.dumps(geometry(app, "original-failure"), indent=2), flush=True)
            for delay in (0.05, 0.15, 0.3):
                time.sleep(delay)
                app.send("snapshot")
                print(json.dumps(geometry(app, f"post-failure-plus-{delay}"), indent=2), flush=True)
        except Exception as capture_error:
            failure.add_note(f"Post-failure capture: {capture_error!r}")
        raise


fixture.within_work_area = checked_within

if len(sys.argv) > 3 and sys.argv[3] == "full":
    sys.argv = [str(source / "tests/window_position_process.py"), str(executable), *sys.argv[4:]]
    fixture.main()
    raise SystemExit(0)

with tempfile.TemporaryDirectory(prefix="wxnotepad-main-position-probe-") as name:
    folder = Path(name)
    application = folder / executable.name
    shutil.copy2(executable, application)
    if (executable.parent / "locale").exists():
        shutil.copytree(executable.parent / "locale", folder / "locale")
    config = folder / "Notepad4.ini"
    config.write_text(
        "[Settings]\nSaveSettings=0\nWindowPosX=100000\nWindowPosY=100000\n"
        "[Settings2]\nUILanguage=1033\n[Window Position 12345x6789]\n"
        "WindowPosX=100000\nWindowPosY=100000\nWindowSizeX=640\nWindowSizeY=480\n",
        encoding="utf-16",
    )
    environment = dict(os.environ, PATH=str(executable.parent) + os.pathsep + os.environ["PATH"])
    app = fixture.Process(application, folder / "observed", environment)
    try:
        fixture.prepare_geometry(app)
        result = geometry(app, "minimal-no-history")
        result["environment"] = {
            key: os.environ.get(key) for key in ("GDK_SCALE", "GDK_DPI_SCALE", "GTK_THEME")
        }
        print(json.dumps(result, ensure_ascii=False, indent=2), flush=True)
        fixture.within_work_area(app)
        app.close()
        print("PASS: original absent-monitor native containment assertion", flush=True)
    finally:
        app.stop()
