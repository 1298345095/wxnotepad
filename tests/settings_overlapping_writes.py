"""Hold a loaded INI update open while a second process saves a different key."""

import subprocess
import sys
import tempfile
import time
from contextlib import ExitStack
from pathlib import Path


def wait_for(file, process):
    deadline = time.monotonic() + 10
    while not file.exists():
        if process.poll() is not None or time.monotonic() >= deadline:
            raise AssertionError(f"{process.args} did not reach {file.name}, exit={process.poll()}")
        time.sleep(0.01)


executable = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(prefix="wxnotepad-overlapping-ini-") as scratch:
    folder = Path(scratch)
    ini = folder / "shared.ini"
    ini.write_text("[Other]\nKeep=value\n", encoding="utf-16")
    with ExitStack() as peers:
        first = peers.enter_context(subprocess.Popen([executable, "hold-update"], cwd=folder))
        try:
            wait_for(folder / "first-loaded", first)
            second = peers.enter_context(subprocess.Popen([executable, "suppress-message"], cwd=folder))
            wait_for(folder / "second-ready", second)
            try:
                second.wait(timeout=0.5)
            except subprocess.TimeoutExpired:
                pass
            else:
                raise AssertionError("second process finished while the first still held its update")
        finally:
            (folder / "release-first").touch()
        assert first.wait(timeout=10) == 0
        assert second.wait(timeout=10) == 0
    fields = ini.read_text(encoding="utf-16").splitlines()
    assert all(field in fields for field in ("First=1", "Second=1", "Keep=value")), fields
