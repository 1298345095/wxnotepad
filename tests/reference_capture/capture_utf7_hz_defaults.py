"""Capture actual no-/e original startup default precedence for seven-bit files."""

import json
import sys
from pathlib import Path

import original_host
from encoding_capture import prepare_capture
from original_host import Original, user


def main():
    source, output = (Path(item).resolve() for item in sys.argv[1:3])
    executable, desktop, desktop_name = prepare_capture(source, output, "utf7-hz-defaults-")
    native_process = original_host.Process

    def automatic(arguments, desktop_name):
        # The shared host normally supplies /e and its alias. These cases launch
        # the actual ordinary original command line with no encoding switch.
        assert arguments[3] == "/e"
        return native_process(arguments[:3] + arguments[5:], desktop_name)

    original_host.Process = automatic
    config = executable.parent / "Notepad4.ini"
    template = config.read_text(encoding="utf-16")
    rows = []
    try:
        for page, setting, data in (
            (65000, 8, b"+Ti1lhw-A\r\n"),
            (65000, 65000, b"+Ti1lhw-A\r\n"),
            (52936, 52936, b"~{VPND~}A\r\n"),
        ):
            for ascii_utf8 in (0, 1):
                config.write_text(
                    template.replace("[Settings]", f"[Settings]\nDefaultEncoding={setting}").replace(
                        "LoadASCIIasUTF8=0", f"LoadASCIIasUTF8={ascii_utf8}"
                    ),
                    encoding="utf-16",
                )
                path = output / f"cp{page}-{setting}-{ascii_utf8}.txt"
                path.write_bytes(data)
                app = Original(path, executable, desktop, desktop_name)
                try:
                    rows.append(
                        {
                            "page": page,
                            "setting": setting,
                            "LoadASCIIasUTF8": ascii_utf8,
                            "input": data.hex(),
                            "state": app.state(),
                        }
                    )
                finally:
                    app.close()
        print("Captured original UTF7/HZ default precedence without /e", flush=True)
    finally:
        user.CloseDesktop(desktop)
        (output / "observations.json").write_text(json.dumps(rows, indent=2), encoding="utf8")


if __name__ == "__main__":
    main()
