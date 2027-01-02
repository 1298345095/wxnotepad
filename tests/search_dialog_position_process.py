"""Observe native Find/Replace geometry across actual INI saves and fresh processes."""

import re
import subprocess
import sys
import tempfile
from pathlib import Path

executable = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(prefix="wxnotepad-search-position-") as name:
    config = Path(name) / "wxnotepad.ini"
    config.write_text(
        "[Settings]\nSelectOption=0\nSaveSettings=0\n"
        "[Window Position 1x1]\nFindReplaceDlgPosX=10000\nFindReplaceDlgPosY=-10000\n"
        "FindReplaceDlgSizeX=999\nUnrelatedDialogSize=keep\n",
        encoding="utf-16",
    )

    def run(mode, width=0):
        result = subprocess.run(
            [str(executable), str(config), mode, str(width)],
            check=False,
            capture_output=True,
            text=True,
            encoding="utf-8",
            timeout=25,
        )
        print(result.stdout, end="")
        print(result.stderr, file=sys.stderr, end="")
        result.check_returncode()
        return result.stdout

    output = run("capture")
    match = re.search(r"CLIENT_WIDTH=(\d+)", output)
    if match:
        width = int(match[1])
        section = re.search(r"POSITION_SECTION=(Window Position \d+x\d+)", output)[1]
        run("restore", width)
        saved = config.read_text(encoding="utf-16")
        assert "UnrelatedDialogSize=keep" in saved, saved
        run("reset", width)
        saved = config.read_text(encoding="utf-16")
        assert "FindReplaceDlgPosX=" not in saved and "FindReplaceDlgPosY=" not in saved, saved
        run("shared-width")
        run("width-only")
        if "COORDINATES=1" in output:
            config.write_text(
                saved + f"\n[{section}]\nWindowPosX=100000\nWindowPosY=-100000\nWindowSizeX=800\nWindowSizeY=600\n"
                "FindReplaceDlgPosX=100000\nFindReplaceDlgPosY=-100000\n",
                encoding="utf-16",
            )
            run("offscreen")
print("Find/Replace geometry lifecycle passed")
