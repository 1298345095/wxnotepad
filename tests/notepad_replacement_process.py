"""Original /z consumes the debugged Notepad path and opens the remaining Unicode filename."""

import os
import subprocess
import sys
import tempfile
from pathlib import Path

from localization_native import Dialogs
from support.observed_app import Process

assert sys.platform == "win32"
with tempfile.TemporaryDirectory(prefix="wxnotepad-notepad-replacement-") as directory:
    root = Path(directory)
    sample = root / "替代測試 含空格.txt"
    expected = "Notepad replacement opens this Unicode document.\r\n简体 繁體 🎨\r\n".encode()
    sample.write_bytes(expected)
    config = root / "wxnotepad.ini"
    config.write_text(
        "[Settings]\nWarnLineEndings=0\n[Settings2]\nUILanguage=1033\nMultiFileArg=1\n[Flags]\nShellUseSystemMRU=0\n",
        encoding="utf-16",
    )
    if len(sys.argv) > 2 and sys.argv[2] in ("/p", "/pt"):
        native = Dialogs()
        arguments = [
            str(Path(sys.argv[1]).resolve()),
            "--config",
            str(config),
            "/z",
            str(Path(os.environ["WINDIR"]) / "System32/notepad.exe"),
            sys.argv[2],
        ]
        if sys.argv[2] == "/pt":
            arguments.append(str(sample))
        with (root / "print-error.log").open("wb") as log:
            child = subprocess.Popen(arguments, stdout=log, stderr=log)
            try:
                dialog = native.wait(child, "Command Line Error")
                expected_error = (
                    'Option "/p" requires a parameter.'
                    if sys.argv[2] == "/p"
                    else "Use /pt <file> <printer> with two or four arguments."
                )
                assert expected_error in native.texts(dialog)
                native.click(dialog, "OK")
                assert child.wait(10) == 2
            finally:
                if child.poll() is None:
                    child.terminate()
                    child.wait(10)
        print(
            "PASS: invalid Notepad replacement printing arguments report precise feedback and exit failure", sys.argv[2]
        )
        raise SystemExit(0)
    app = Process(
        Path(sys.argv[1]).resolve(),
        root / "observed",
        dict(os.environ),
        arguments=(
            "--config",
            str(config),
            "/n",
            "/z",
            str(Path(os.environ["WINDIR"]) / "System32/notepad.exe"),
            str(sample),
        ),
    )
    try:
        assert Path(app.state["document_path"]).samefile(sample), app.state
        assert app.state["length"] == str(len(expected)) and app.state["dirty"] == "0", app.state
        copy = root / "readback.txt"
        app.send("save", str(copy))
        assert copy.read_bytes() == expected, "real document content survives replacement open and Save As"
        app.send("close")
        assert app.process.wait(10) == 0
    finally:
        app.stop()
print("PASS: /z skipped Notepad executable and opened exact Unicode file bytes in single-file mode")
