"""Explicit settings shortcuts through a shown application and independent INI bytes."""

import argparse
import os
import shutil
import sys
import tempfile
import time
from pathlib import Path

from english_settings import english_settings
from localization_native import Dialogs
from localization_package import Process, menu_id, menus, read_settings


def shortcut(dialogs, app, control=False):
    if sys.platform != "win32":
        dialogs.key(app, "ctrl+F7" if control else "F7")
        return
    user = dialogs.user
    frame = int(app.state["frame_handle"])
    dialogs.activate(frame)
    assert user.GetForegroundWindow() == frame, "F7 targets the owned settings window"
    vk_control, vk_f7, key_up = 0x11, 0x76, 2
    if control:
        user.keybd_event(vk_control, 0, 0, 0)
    try:
        user.keybd_event(vk_f7, 0, 0, 0)
        user.keybd_event(vk_f7, 0, key_up, 0)
    finally:
        if control:
            user.keybd_event(vk_control, 0, key_up, 0)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    source = args.executable.resolve()
    with tempfile.TemporaryDirectory(prefix="wxnotepad-settings-access-") as name:
        folder = Path(name).resolve()
        executable = folder / source.name
        shutil.copy2(source, executable)
        environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
        config = folder / "Notepad4.ini"
        config.write_text(
            english_settings("; keep comment\n[Settings]\nSaveSettings=0\nWordWrap=0\nCustom=retained\n"),
            encoding="utf-16",
        )
        dialogs = Dialogs(folder)
        app = Process(executable, folder / "first", environment)
        try:
            identity = menu_id(app.state, "Save Settings Now")
            assert menus(app.state)[identity]["label"].endswith("\tF7"), "Save Settings Now exposes F7"
            app.choose(menu_id(app.state, "Word Wrap"))
            assert app.state["wrap_mode"] != "0"
            shortcut(dialogs, app)
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline and not read_settings(config).getboolean("Settings", "WordWrap"):
                time.sleep(0.03)
            saved = read_settings(config)
            assert saved.getboolean("Settings", "WordWrap"), "F7 explicitly persists the current setting"
            assert not saved.getboolean("Settings", "SaveSettings"), "F7 works with exit saving disabled"
            assert "; keep comment" in config.read_text(encoding="utf-16") and saved["Settings"]["Custom"] == "retained"
            app.choose(menu_id(app.state, "Word Wrap"))
            app.choose(identity)
            assert "WordWrap=" not in config.read_text(encoding="utf-16"), "menu save omits the restored default"
            shortcut(dialogs, app)
            app.close()
        finally:
            app.stop()
        app = Process(executable, folder / "restart", environment)
        try:
            assert app.state["wrap_mode"] == "0", "ordinary restart consumes explicitly saved defaults"
            app.close()
        finally:
            app.stop()
    print("PASS: F7 shares explicit menu saving, disabled exit, default omission, comment retention and restart")


if __name__ == "__main__":
    main()
