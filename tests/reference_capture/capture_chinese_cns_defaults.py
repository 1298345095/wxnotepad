"""Capture the original's numeric CNS default and UTF-8 detection precedence."""

import json
import sys
from pathlib import Path

from encoding_capture import prepare_capture
from original_host import Original, user


def main():
    source, output = (Path(item).resolve() for item in sys.argv[1:3])
    executable, desktop, desktop_name = prepare_capture(source, output, "chinese-cns-defaults-")
    config = executable.parent / "Notepad4.ini"
    config.write_text(
        config.read_text(encoding="utf-16").replace("[Settings]", "[Settings]\nDefaultEncoding=20000"),
        encoding="utf-16",
    )
    rows = []
    try:
        for sample, expected in (
            ("c4a1c4a30d0a", "c4a1c4a30d0a"),
            ("c4a1c4a3a1210d0a", "e4b880e4b881e4b9820d0a"),
        ):
            path = output / (sample + ".bin")
            path.write_bytes(bytes.fromhex(sample))
            # The original ignores an unknown /e alias, leaving its numeric
            # default and normal detection order in force.
            app = Original(path, executable, desktop, desktop_name, "unrecognized-source-alias")
            try:
                assert app.text().hex() == expected
                before = app.state()
                app.command(40004)
                assert path.read_bytes().hex() == sample
                rows.append({"input": sample, "before": before, "after": app.state(), "saved": sample})
            finally:
                app.close()
    finally:
        user.CloseDesktop(desktop)
        (output / "observations.json").write_text(json.dumps(rows, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
