"""Observe original Chinese CNS mixed newlines and malformed boundaries around NUL."""

import json
import sys
from pathlib import Path

from encoding_capture import prepare_capture
from original_host import Original, user

PAGES = ((20000, "x-Chinese-CNS"),)


def main():
    source, output = (Path(item).resolve() for item in sys.argv[1:3])
    executable, desktop, desktop_name = prepare_capture(source, output, "chinese-cns-controls-")
    rows = []
    try:
        for page, alias in PAGES:
            data = b"A\0B\r\nC\nD\r\xa1\0E\xa1\x20\xaa\xaf\xc9\xff"
            path = output / f"cp{page}.controls.bin"
            path.write_bytes(data)
            app = Original(path, executable, desktop, desktop_name, alias)
            try:
                before = app.state()
                (output / f"cp{page}.controls.utf8").write_bytes(app.text())
                app.command(40004)
                saved = path.read_bytes()
                (output / f"cp{page}.controls.saved.bin").write_bytes(saved)
                path.write_bytes(data)
                rows.append({"page": page, "before": before, "after": app.state(), "saved": saved.hex()})
            finally:
                app.close()
    finally:
        user.CloseDesktop(desktop)
        (output / "observations.json").write_text(json.dumps(rows, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
