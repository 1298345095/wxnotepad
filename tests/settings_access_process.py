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
from support.app_package import menu_id, menus, read_settings
from support.observed_app import Process


def custom_configuration(source, folder):
    executable = folder / source.name
    shutil.copy2(source, executable)
    config = folder / "selected settings.ini"
    config.write_text(english_settings("[Settings]\nSaveSettings=0\nTabWidth=7\n"), encoding="utf-16")
    portable = folder / "wxnotepad.ini"
    portable.write_text(english_settings("[Settings]\nSaveSettings=0\nTabWidth=3\n"), encoding="utf-16")
    decoy = portable.read_bytes()
    environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
    app = Process(executable, folder / "custom", environment, arguments=("--config", config.name), cwd=folder)
    try:
        assert app.state["tab_width"] == "7", "--config resolves against the caller working directory"
        app.choose(menu_id(app.state, "Word Wrap"))
        app.choose(menu_id(app.state, "Save Settings Now"))
        assert not read_settings(config).getboolean("Settings", "WordWrap"), "explicit save uses selected config"
        assert portable.read_bytes() == decoy, "another portable INI must remain untouched"
        app.close()
    finally:
        app.stop()
    print("PASS: --config resolves a relative selected file and explicit saving preserves the decoy INI")
    if os.name != "nt":
        selected = folder / "real" / portable.name
        (selected.parent / "child").mkdir(parents=True)
        alias = folder / "alias"
        alias.symlink_to(selected.parent / "child", target_is_directory=True)
        selected.write_text(english_settings("[Settings]\nSaveSettings=0\nTabWidth=6\n"), encoding="utf-16")
        app = Process(executable, folder / "linked", environment, arguments=("--config", alias / ".." / portable.name))
        try:
            assert app.state["tab_width"] == "6", "--config must follow the directory link before '..'"
            app.choose(menu_id(app.state, "Word Wrap"))
            app.choose(menu_id(app.state, "Save Settings Now"))
            assert not read_settings(selected).getboolean("Settings", "WordWrap")
            assert portable.read_bytes() == decoy, "the other INI must not receive the settings"
            app.close()
        finally:
            app.stop()


def open_configuration(source, folder):
    executable = folder / source.name
    shutil.copy2(source, executable)
    config = folder / "wxnotepad.ini"
    config.write_text(english_settings("; keep comment\n[Settings]\nSaveSettings=1\nTabWidth=7\n"), encoding="utf-16")
    original = config.read_bytes()
    document = folder / "current.txt"
    document.write_bytes(b"current document\r\n")
    environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
    app = Process(executable, folder / "open", environment, document)
    try:
        identity = menu_id(app.state, "Open wxnotepad.ini")
        assert menus(app.state)[identity]["label"].endswith("\tCtrl+F7")
        app.choose(identity)
        assert Path(app.state["document_path"]) == config
        assert app.state["encoding"] == "UTF-16LE" and app.state["bom"] == "1"
        assert config.read_bytes() == original, "opening the configuration does not implicitly save settings"
        app.close()
    finally:
        app.stop()
    print("PASS: configuration menu opens the actual UTF-16 INI through normal loading without saving settings")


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
    parser.add_argument("--scenario", choices=("save", "config", "open", "all"), default="all")
    args = parser.parse_args()
    source = args.executable.resolve()
    with tempfile.TemporaryDirectory(prefix="wxnotepad-settings-access-") as name:
        folder = Path(name).resolve()
        if args.scenario in ("config", "all"):
            custom = folder / "config"
            custom.mkdir()
            custom_configuration(source, custom)
        if args.scenario == "config":
            return
        if args.scenario in ("open", "all"):
            opening = folder / "opening"
            opening.mkdir()
            open_configuration(source, opening)
        if args.scenario == "open":
            return
        executable = folder / source.name
        shutil.copy2(source, executable)
        environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
        config = folder / "wxnotepad.ini"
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
            while time.monotonic() < deadline and not read_settings(config).getboolean(
                "Settings", "WordWrap", fallback=True
            ):
                time.sleep(0.03)
            saved = read_settings(config)
            assert saved.getboolean("Settings", "WordWrap", fallback=True), "F7 explicitly persists the current setting"
            assert "WordWrap=" not in config.read_text(encoding="utf-16"), "F7 omits the restored default"
            assert not saved.getboolean("Settings", "SaveSettings"), "F7 works with exit saving disabled"
            assert "; keep comment" in config.read_text(encoding="utf-16") and saved["Settings"]["Custom"] == "retained"
            app.choose(menu_id(app.state, "Word Wrap"))
            app.choose(identity)
            assert not read_settings(config).getboolean("Settings", "WordWrap"), (
                "menu save persists the changed setting"
            )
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
