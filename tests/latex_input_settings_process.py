"""LaTeX input method import, native menu state and persistence across real processes."""

import argparse
import os
import shutil
import tempfile
from pathlib import Path

from localization_package import Process, menus


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    source = args.executable.resolve()
    with tempfile.TemporaryDirectory(prefix="wxnotepad-latex-settings-") as name:
        folder = Path(name)
        executable = folder / source.name
        shutil.copy2(source, executable)
        environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
        config = folder / "Notepad4.ini"
        config.write_text(
            "[Settings]\nSaveSettings=0\nLaTeXInputMethod=1\nUnrelated=keep\n[Settings2]\nUILanguage=1033\n",
            encoding="utf-16",
        )
        before = config.read_bytes()
        app = Process(executable, folder / "run-1", environment)
        try:
            items = menus(app.state)
            found = [identity for identity, item in items.items() if item["label"] == "Enable LaTe&X Input Method"]
            assert len(found) == 1, "Settings exposes the original Enable LaTeX Input Method command"
            identity = found[0]
            assert items[identity]["checked"] == "1" and items[identity]["enabled"] == "1", items[identity]
            assert config.read_bytes() == before, "observing the menu does not write settings"
            app.choose(identity)
            assert menus(app.state)[identity]["checked"] == "0"
            assert config.read_bytes() == before, "the toggle follows the normal deferred settings lifecycle"
            app.close()
        finally:
            app.stop()
        assert config.read_bytes() == before
    print("PASS: original LaTeX menu imports actual state and toggles without eager settings writes")


if __name__ == "__main__":
    main()
