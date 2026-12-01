"""Observe original EBCDIC mixed controls, newline conversion and actual saved bytes."""

import json
import sys
from pathlib import Path

from capture_ebcdic import ALIASES, PAGES
from encoding_capture import prepare_capture
from original_host import Original, user

IDM_FILE_SAVE = 40004

if __name__ == "__main__":
    source, output = (Path(item).resolve() for item in sys.argv[1:3])
    executable, desktop, desktop_name = prepare_capture(source, output, "ebcdic-controls-")
    # Independent original input: NUL, TAB, space, EBCDIC CRLF/LF/CR,
    # EBCDIC NEL and the byte 0A (U+008E, never an ASCII LF).
    data = bytes.fromhex("c10005c240c30d25c425c50dc615c70ac8")
    (output / "controls.bin").write_bytes(data)
    rows = []
    try:
        for page, alias in zip(PAGES, ALIASES, strict=True):
            path = output / f"cp{page}.input.bin"
            path.write_bytes(data)
            app = Original(path, executable, desktop, desktop_name, alias)
            try:
                before = app.state()
                (output / f"cp{page}.controls.utf8").write_bytes(app.text())
                app.command(IDM_FILE_SAVE)
                (output / f"cp{page}.controls.saved.bin").write_bytes(path.read_bytes())
                assert path.read_bytes() == data
                app.command(40110)  # IDM_LINEENDINGS_LF
                (output / f"cp{page}.lf.utf8").write_bytes(app.text())
                app.command(IDM_FILE_SAVE)
                (output / f"cp{page}.lf.saved.bin").write_bytes(path.read_bytes())
                rows.append({"page": page, "before": before, "after_lf_save": app.state()})
                print(f"Captured original CP{page} mixed controls and LF conversion", flush=True)
            finally:
                app.close()
    finally:
        user.CloseDesktop(desktop)
        (output / "observations.json").write_text(json.dumps(rows, ensure_ascii=True, indent=2), encoding="utf-8")
