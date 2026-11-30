"""Exercise Clear Document through the shown application's original Edit menu."""

import os
import shutil
import sys
import tempfile
from pathlib import Path

from english_settings import english_settings
from settings_process import Application


def state(app, length, dirty, undo, redo):
    expected = tuple(map(str, (length, dirty, undo, redo)))
    assert tuple(app.state[key] for key in ("length", "dirty", "can_undo", "can_redo")) == expected, app.state


def main():
    source = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="wxnotepad-clear-document-") as name:
        folder = Path(name)
        executable = folder / source.name
        shutil.copy2(source, executable)
        (folder / "Notepad4.ini").write_text(
            english_settings("[Settings]\nSaveSettings=0\nWarnLineEndings=0\nFileWatchingMode=0\n"), encoding="utf-16"
        )
        original = b"first\r\nsecond\nlast"
        path = folder / "document.txt"
        path.write_bytes(original)
        environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
        app = Application(executable, folder, environment, path)
        try:
            state(app, len(original), 0, 0, 0)
            app.named_menu("Edit", "Select All")
            app.named_menu("Edit", "Clear Document")
            state(app, 0, 1, 1, 0)
            assert app.state["selection_start"] == app.state["selection_end"] == "0", app.state
            app.named_menu("Edit", "Undo")
            state(app, len(original), 0, 0, 1)
            app.named_menu("Edit", "Redo")
            state(app, 0, 1, 1, 0)
            app.named_menu("Edit", "Undo")
            app.close()
        finally:
            app.stop()
        assert path.read_bytes() == original, "Clear/Undo must leave the independent disk bytes unchanged"
    print("PASS: Clear Document menu, whole-document deletion, Undo/Redo and dirty state")


if __name__ == "__main__":
    main()
