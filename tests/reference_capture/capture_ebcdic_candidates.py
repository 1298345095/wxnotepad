"""Capture original EBCDIC default/declaration validation separately from explicit Open."""

import json
import sys
from pathlib import Path

from capture_ebcdic import ALIASES, PAGES
from encoding_capture import prepare_capture
from original_host import Original, user

IDM_FILE_SAVE = 40004

if __name__ == "__main__":
    source, output = (Path(item).resolve() for item in sys.argv[1:3])
    executable, desktop, desktop_name = prepare_capture(source, output, "ebcdic-candidates-")
    config = executable.parent / "Notepad4.ini"
    initial = config.read_text(encoding="utf-16")
    rows = []
    try:
        for page, alias in zip(PAGES, ALIASES, strict=True):
            for kind in ("default", "declaration"):
                config.write_text(
                    initial.replace(
                        "[Settings]", "[Settings]\nDefaultEncoding=" + str(page if kind == "default" else 1252)
                    ),
                    encoding="utf-16",
                )
                data = (b"" if kind == "default" else f"# coding: {alias}\n".encode()) + bytes(range(256))
                path = output / f"cp{page}.{kind}.bin"
                path.write_bytes(data)
                app = Original(path, executable, desktop, desktop_name, "automatic")
                try:
                    (output / f"cp{page}.{kind}.utf8").write_bytes(app.text())
                    before = app.state()
                    app.command(IDM_FILE_SAVE)
                    (output / f"cp{page}.{kind}.saved.bin").write_bytes(path.read_bytes())
                    rows.append(
                        {"page": page, "kind": kind, "input": data.hex(), "before": before, "after": app.state()}
                    )
                    print(f"Captured original CP{page} all-byte {kind} validation", flush=True)
                finally:
                    app.close()
    finally:
        user.CloseDesktop(desktop)
        (output / "observations.json").write_text(json.dumps(rows, ensure_ascii=True, indent=2), encoding="utf-8")
