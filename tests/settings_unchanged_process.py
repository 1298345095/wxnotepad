"""Keep a settled configuration untouched across an ordinary open/close cycle."""

import os
import shutil
import sys
import tempfile
from pathlib import Path

from english_settings import english_settings
from support.observed_app import Application

source = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(prefix="wxnotepad-unchanged-settings-") as name:
    folder = Path(name)
    executable = folder / source.name
    shutil.copy2(source, executable)
    configuration = folder / "wxnotepad.ini"
    configuration.write_text(english_settings("[Settings]\nSaveSettings=1\n"), encoding="utf-16")
    environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])

    def close_without_changes():
        app = Application(executable, folder, environment)
        try:
            app.close()
        finally:
            app.stop()

    # The first exit records initial native geometry and runtime defaults.
    close_without_changes()
    original = configuration.read_bytes()
    before = configuration.stat()
    old_modified_ns = 946684800_000000000  # 2000-01-01, away from the current timestamp.
    os.utime(configuration, ns=(before.st_atime_ns, old_modified_ns))
    observed_modified_ns = configuration.stat().st_mtime_ns
    close_without_changes()
    assert configuration.read_bytes() == original, "ordinary open/close changed settled INI bytes"
    assert configuration.stat().st_mtime_ns == observed_modified_ns, "ordinary open/close rewrote the settled INI"
    app = Application(executable, folder, environment)
    try:
        app.menu("Word Wrap")
        app.close()
    finally:
        app.stop()
    assert configuration.read_bytes() != original, "a real preference change was not saved on exit"
print("PASS: settled open/close skips the write; changed preferences still save on exit")
