"""Round-trip original file-watching preferences through independent applications."""

import argparse
import os
import shutil
import sys
import tempfile
import time
from pathlib import Path

from english_settings import english_settings
from resource_process import wait_state
from support.observed_app import Application


def replace_bytes(target: Path, data: bytes, staging: Path):
    """Replace the watched file atomically so polling never sees an O_TRUNC 0-byte state."""
    staged = staging / target.name
    staged.write_bytes(data)
    deadline = time.monotonic() + 5.0
    while True:
        try:
            staged.replace(target)
            return
        except PermissionError as error:
            if (
                sys.platform != "win32"
                or getattr(error, "winerror", None) not in (5, 32)
                or time.monotonic() >= deadline
            ):
                raise
            time.sleep(0.02)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    source = args.executable.resolve()
    for mode, interval, delay, flags, reset in (
        (2, 1000, 1000, 0, 0),
        (0, 1373, 1459, 1, 1),
        (1, 1373, 1459, 2, 0),
        (2, 1373, 1459, 3, 1),
    ):
        with tempfile.TemporaryDirectory(prefix="wxnotepad-watch-settings-") as name:
            folder = Path(name)
            executable = folder / source.name
            shutil.copy2(source, executable)
            configuration = folder / "wxnotepad.ini"
            text = "[Settings]\nUnrelatedSetting=keep\n[Settings2]\nUnrelatedTimer=keep\n"
            if (interval, delay) != (1000, 1000):
                text = (
                    f"[Settings]\nFileWatchingMode={mode}\nFileWatchingOption={flags}\n"
                    f"ResetFileWatching={reset}\nUnrelatedSetting=keep\n"
                    f"[Settings2]\nFileCheckInterval={interval}\nAutoReloadTimeout={delay}\n"
                    "UnrelatedTimer=keep\n"
                )
            configuration.write_text(english_settings(text), encoding="utf-16")
            environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
            for _ in range(2):
                app = Application(executable, folder, environment)
                try:
                    observed = tuple(
                        int(app.state[key])
                        for key in (
                            "file_watching_mode",
                            "file_check_interval",
                            "auto_reload_timeout",
                            "file_watching_option",
                            "reset_file_watching",
                        )
                    )
                    assert observed == (mode, interval, delay, flags, reset), app.state
                    app.close()
                finally:
                    app.stop()
            saved = configuration.read_text(encoding="utf-16")
            assert "UnrelatedSetting=keep" in saved and "UnrelatedTimer=keep" in saved, saved
    with tempfile.TemporaryDirectory(prefix="wxnotepad-watch-startup-") as name:
        folder = Path(name)
        executable = folder / source.name
        shutil.copy2(source, executable)
        (folder / "wxnotepad.ini").write_text(
            english_settings("[Settings2]\nFileCheckInterval=20\nAutoReloadTimeout=50\n"), encoding="utf-16"
        )
        fixture = folder / "startup.txt"
        staging = folder / "staging"
        staging.mkdir()
        fixture.write_bytes(b"initial startup document\n")
        environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
        app = Application(executable, folder, environment, startup=fixture)
        try:
            expected = b"independently changed startup document\n"
            replace_bytes(fixture, expected, staging)
            app.state = wait_state(folder, app.process, lambda state: int(state["length"]) == len(expected))
            # Keep the byte count, caret and clean state fixed across the second reload.
            before = app.state["eol_mode"]
            expected = b"independently changed startup content\r\n"
            assert len(expected) == int(app.state["length"])
            replace_bytes(fixture, expected, staging)
            app.state = wait_state(folder, app.process, lambda state: state["eol_mode"] != before)
            assert int(app.state["length"]) == len(expected), app.state
            app.named_menu("File", "Save")
            assert fixture.read_bytes() == expected and int(app.state["length"]) == len(expected), app.state
            app.close()
        finally:
            app.stop()
    print(
        "PASS: original AutoReload/1000/1000/flags-clear/reset-off defaults, all modes and option bits survive restarts"
    )
    print("PASS: startup-file Open installs monitoring when the native event loop starts")


if __name__ == "__main__":
    main()
