"""Real -b startup, foreign native clipboard and document/save/history lifecycle."""

import argparse
import ctypes
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes
from pathlib import Path

from localization_native import Dialogs
from resource_process import native_edit, wait_state
from startup_clipboard_process import publisher, shortcut
from startup_options_process import summary
from support.app_package import bundle_application, environment, settings
from support.observed_app import Process

REFERENCE = json.loads((Path(__file__).parent / "data/paste_board_reference.json").read_text(encoding="utf-8"))
OBSERVATIONS = {row["name"]: row for row in REFERENCE["cases"]}
LABELS = {1033: "Paste Board", 2052: "粘贴板", 1028: "貼上板"}
UNAVAILABLE = {
    1033: "Paste Board unavailable on Wayland",
    2052: "Wayland 上无法使用粘贴板",
    1028: "Wayland 上無法使用貼上板",
}
SETTLE_SECONDS = 0.6  # Original >200ms settling plus its 100ms timer tick.


def original(name):
    return bytes.fromhex(OBSERVATIONS[name]["hex"])


def captured(app, expected):
    app.state = wait_state(app.folder, app.process, lambda state: state["length"] == str(len(expected)))
    assert app.state["auto_indent"] == "1", summary(app.state)
    assert (app.state["caret_position"], app.state["selection_start"], app.state["selection_end"]) == (
        str(len(expected)),
    ) * 3, summary(app.state)
    first = int(app.state["first_visible_line"])
    assert first <= int(app.state["caret_visible_line"]) < first + int(app.state["lines_on_screen"]), summary(app.state)


def unchanged(app, expected):
    time.sleep(SETTLE_SECONDS)
    app.send("snapshot")
    assert app.state["length"] == str(len(expected)), summary(app.state)


def activate_wayland(app):
    focus = Path(os.environ["WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS"])
    pending = focus.with_suffix(".paste-board")
    pending.write_text("front:" + app.state["title"], encoding="utf-8")
    pending.replace(focus)
    app.state = wait_state(app.folder, app.process, lambda state: state["active"] == "1")


def unavailable(app, offer, root, language):
    assert UNAVAILABLE[language] in app.state["title"], summary(app.state)
    samples = []
    for text in ("foreign first 中文", "foreign second 繁體😀"):
        offer("utility-offer", text)
        app.state = wait_state(app.folder, app.process, lambda state: state["active"] == "0")
        unchanged(app, b"")
        samples.append({"published": text, "state": summary(app.state)})
    (root / "wayland-offers.json").write_text(json.dumps(samples, ensure_ascii=False, indent=2), encoding="utf-8")
    activate_wayland(app)
    shortcut(app, "Ctrl+V")
    expected = "foreign second 繁體😀".encode()
    captured(app, expected)
    target = root / "ordinary-paste.txt"
    app.send("save", str(target))
    assert target.read_bytes() == expected
    assert UNAVAILABLE[language] in app.state["title"]
    app.close()


def minimize(app):
    if sys.platform == "win32":
        user = ctypes.WinDLL("user32", use_last_error=True)
        user.ShowWindow.argtypes = [wintypes.HWND, ctypes.c_int]
        show_minimized = 6
        user.ShowWindow(int(app.state["frame_handle"]), show_minimized)
    else:
        subprocess.run(["xdotool", "windowminimize", app.state["frame_x11_window"]], check=True)
    app.state = wait_state(app.folder, app.process, lambda state: state["shown"] == "0")


def restore(app):
    if sys.platform == "win32":
        user = ctypes.WinDLL("user32", use_last_error=True)
        user.ShowWindow.argtypes = [wintypes.HWND, ctypes.c_int]
        show_restored = 9
        user.ShowWindow(int(app.state["frame_handle"]), show_restored)
    else:
        subprocess.run(["xdotool", "windowmap", app.state["frame_x11_window"]], check=True)
        subprocess.run(["xdotool", "windowactivate", "--sync", app.state["frame_x11_window"]], check=True)
    app.state = wait_state(app.folder, app.process, lambda state: state["shown"] == "1")


def capture(executable, peer, root, language, focused):
    before_config = settings(executable.parent / "wxnotepad.ini", language, "AutoIndent=1\nDefaultEncoding=3\n")
    with publisher(peer, root / "publisher") as offer:
        offer("utility-offer", "initial must not be imported")
        prefix = "/" if sys.platform == "win32" and language == 1033 else "--" if language == 2052 else "-"
        env = environment(executable, root / "children")
        if os.environ.get("GDK_BACKEND") == "wayland":
            env["WAYLAND_DEBUG"] = "1"
        app = Process(executable, root / "app", env, arguments=(prefix + "B", "-b"))
        try:
            unchanged(app, b"")
            if app.state["backend"] == "GdkWaylandDisplay":
                unavailable(app, offer, root, language)
                return
            assert LABELS[language] in app.state["title"], summary(app.state)
            offer("utility-offer", "中文😀\nsecond")
            expected = original("empty-first")
            captured(app, expected)
            target = root / "captured.txt"
            app.send("save", str(target))
            assert target.read_bytes() == expected
            shortcut(app, "Ctrl+Z")
            assert app.state["length"] == "0" and app.state["can_redo"] == "1", summary(app.state)
            shortcut(app, "Ctrl+Y")
            app.send("save")
            assert target.read_bytes() == expected
            if focused:
                assert LABELS[language] in app.state["title"]
                app.close()
                return

            offer("utility-offer", "中文😀\nsecond")
            expected = original("empty-repeat")
            captured(app, expected)
            shortcut(app, "Ctrl+Z")
            assert app.state["length"] == str(len(original("empty-first"))), summary(app.state)
            shortcut(app, "Ctrl+Y")
            offer("utility-offer", "tail\n")
            expected = original("empty-ending-newline")
            captured(app, expected)
            offer("utility-offer", "")
            expected = original("empty-empty-text")
            captured(app, expected)
            offer("utility-offer-burst", "burst latest 中文")
            expected += "\r\nburst latest 中文\r\n".encode()
            captured(app, expected)
            app.send("save")
            assert target.read_bytes() == expected
            for command in ("nontext", "utility-empty"):
                offer(command)
                unchanged(app, expected)
                assert app.state["dirty"] == "0", summary(app.state)
            shortcut(app, "Ctrl+A")
            shortcut(app, "Ctrl+C")
            unchanged(app, expected)
            assert app.state["dirty"] == "0", summary(app.state)
            shortcut(app, "F10")
            offer("utility-offer", "read-only offer must be consumed")
            unchanged(app, expected)
            assert app.state["read_only"] == "1" and app.state["dirty"] == "0", summary(app.state)
            shortcut(app, "F10")
            unchanged(app, expected)
            native_edit(app.process, app.state)
            app.state = wait_state(app.folder, app.process, lambda state: state["length"] == "1")
            app.send("save")
            assert target.read_bytes() == b"X"
            shortcut(app, "Ctrl+Z")
            app.send("save")
            assert target.read_bytes() == expected
            shortcut(app, "Ctrl+N")
            assert app.state["length"] == "0" and app.state["dirty"] == "0", summary(app.state)
            offer("utility-offer", "new document")
            expected = original("empty-new-capture")
            captured(app, expected)
            app.send("save", str(root / "new.txt"))
            opened = root / "opened.txt"
            opened.write_bytes(b"  alpha")
            app.send("open", str(opened))
            unchanged(app, b"  alpha")
            offer("utility-offer", "中文😀\nsecond")
            expected = original("file-first")
            captured(app, expected)
            assert opened.read_bytes() == b"  alpha", "capture never saves automatically"
            app.send("save")
            assert opened.read_bytes() == expected
            minimize(app)
            offer("utility-offer", "minimized")
            expected += b"\r\nminimized\r\n"
            captured(app, expected)
            app.send("save")
            assert opened.read_bytes() == expected
            restore(app)
            offer("utility-offer", "cancel close")
            expected += b"\r\ncancel close\r\n"
            captured(app, expected)
            app.begin("close")
            dialogs = Dialogs(root / "close-dialog")
            question = dialogs.wait(app.process, "Save changes?")
            dialogs.answer(app.process, "cancel", window=question)
            app.finish()
            offer("utility-offer", "after cancellation")
            expected += b"\r\nafter cancellation\r\n"
            captured(app, expected)
            app.send("save")
            assert opened.read_bytes() == expected
            app.close()
            offer("utility-offer", "after exit")
            assert app.process.poll() == 0 and opened.read_bytes() == expected
        finally:
            app.stop()
    assert (executable.parent / "wxnotepad.ini").read_bytes() == before_config


def routing(executable, root):
    settings(executable.parent / "wxnotepad.ini", 1033)
    board = Process(executable, root / "board", environment(executable, root / "children"), arguments=("-b", "-rs"))
    try:
        ordinary = Process(executable, root / "ordinary", environment(executable, root / "children"), arguments=("-r",))
        try:
            assert board.process.poll() is None and ordinary.process.poll() is None
            board.send("snapshot")
            assert board.state["length"] == "0" and ordinary.state["length"] == "0"
            other_board = Process(
                executable, root / "other-board", environment(executable, root / "children"), arguments=("-r", "-b")
            )
            try:
                assert other_board.process.pid not in (ordinary.process.pid, board.process.pid)
                other_board.close()
            finally:
                other_board.stop()
            ordinary.close()
        finally:
            ordinary.stop()
        board.close()
    finally:
        board.stop()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("peer", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument("--scenario", choices=("capture", "routing", "localized"), default="capture")
    parser.add_argument("--language", choices=(1033, 2052, 1028), type=int, default=1033)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="wxnotepad-paste-board-") as name:
        root = Path(name).resolve()
        executable = bundle_application(args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle")
        evidence = (
            args.cmake_dir / "Testing/Temporary/paste-board" / f"{args.scenario}-{args.language}-{time.time_ns()}"
        )
        try:
            if args.scenario == "routing":
                routing(executable, root)
            else:
                capture(executable, args.peer.resolve(), root, args.language, args.scenario == "localized")
        finally:
            shutil.copytree(root, evidence, ignore=shutil.ignore_patterns("bundle"))
            print(f"Retained Paste Board evidence: {evidence}", flush=True)


if __name__ == "__main__":
    main()
