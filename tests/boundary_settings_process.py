"""Original Alt keypad boundary, modeline and settings save/restart lifecycle."""

import os
import shutil
import subprocess
import sys
from pathlib import Path

from english_settings import english_settings
from temporary_directory import TemporaryDirectory


def main():
    source = Path(sys.argv[1]).resolve()
    with TemporaryDirectory(prefix="wxnotepad-boundary-settings-", cleanup_timeout_seconds=10.0) as name:
        folder = Path(name)
        executable = folder / source.name
        shutil.copy2(source, executable)
        config = folder / "wxnotepad.ini"
        environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
        base = "; retained\n[Settings]\n"

        def seed(column, visible=True, save=True):
            config.write_text(
                english_settings(
                    base + f"SaveSettings={int(save)}\nUnrelated=keep\nWarnLineEndings=0\nFileWatchingMode=0\n"
                    f"LongLinesLimit={column}\nMarkLongLines={int(visible)}\nLongLineMode=2\n"
                ),
                encoding="utf-16",
                # The normal INI writer always serializes CRLF and writes the
                # SaveSettings flag first even when preference saving is off.
                newline="\r\n",
            )

        def run(mode, column, action, after, modeline=False):
            arguments = [str(executable), "--preferences", str(mode), str(column), action, str(after)]
            if modeline:
                path = folder / "modeline.py"
                path.write_bytes(b"# fill-column: 22\nvalue = 123\n")
                arguments.append(str(path))
            result = subprocess.run(
                arguments, env=environment, capture_output=True, text=True, encoding="utf-8", timeout=20
            )
            assert result.returncode == 0, result.stdout + result.stderr
            saved = config.read_text(encoding="utf-16")
            assert "; retained" in saved and "Unrelated=keep" in saved, saved
            if modeline:
                assert path.read_bytes() == b"# fill-column: 22\nvalue = 123\n"
            return saved

        for action in ("increase", "decrease"):
            seed(91, visible=False)
            saved = run(0, 22, action, 22, modeline=True)
            assert "LongLinesLimit=91" in saved and "MarkLongLines=1" in saved, saved
            run(2, 91, "keep", 91)
        for action, expected in (("increase", 92), ("decrease", 90)):
            seed(91)
            saved = run(2, 22, action, expected, modeline=True)
            assert f"LongLinesLimit={expected}" in saved, saved
            run(2, expected, "keep", expected)
            run(2, 22, "keep", 22, modeline=True)
        for column, action in ((0, "decrease"), (4096, "increase")):
            seed(column)
            run(2, column, action, column)
            run(2, column, "keep", column)
        seed(81)
        saved = run(2, 81, "decrease", 80)
        assert "LongLinesLimit=" not in saved, "restoring the original default omits its INI key"
        run(2, 80, "keep", 80)
        seed(91, save=False)
        before = config.read_bytes()
        run(2, 91, "increase", 92)
        assert config.read_bytes() == before, "disabled exit save preserves original settings bytes"
        saved = run(2, 91, "explicit", 92)
        assert "LongLinesLimit=92" in saved and "SaveSettings=0" in saved, saved
        run(2, 92, "keep", 92)
    print("PASS: Alt keypad enable, original global boundary, modeline reload, bounds, explicit/exit save and restart")


if __name__ == "__main__":
    main()
