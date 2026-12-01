"""Capture pinned-original UTF-7/HZ public Open/Save state and disk bytes."""

import json
import sys
from hashlib import sha256
from pathlib import Path

from encoding_capture import prepare_capture
from original_host import Original, user

PAGES = ((65000, "utf7"), (52936, "hz"))


def samples(page):
    if page == 65000:
        return [
            b"A+--+Ti0-+ZYc-\r\nA\0B\nC\r",
            b"+",
            b"+-",
            b"++",
            b"+A",
            b"+AA",
            b"+AAA",
            b"+AAAA",
            b"+AAAA-",
            b"+AEE",
            b"+AEE!",
            b"+AEE\0X",
            b"+2AA-",
            b"+3gA-",
            b"+2D3eAA-",
            b"\xff\x80+//8-",
            b"+AEE-B+AEE-C",
            b"+A!",
            b"+AA!",
            b"+AAA!",
        ]
    return [
        b"A~~B~{VPND~}\r\nA\0B\nC\r",
        b"~",
        b"~~",
        b"~x",
        b"~{",
        b"~}",
        b"~{VP",
        b"~{VP~}",
        b"~{V",
        b"~{V\0P",
        b"~\nX",
        b"~\r\nX",
        b"~{VP\nVP",
        b"~{VP\r\nVP",
        b"~{VP~\nVP",
        b"~{! !~}",
        b"~{\x80\x80~}",
        b"~{~~~}",
        b"~{~x~}",
        b"~{~{VP~}",
        b"\xff\x80",
        b"~{VP\0ND~}",
    ]


def main():
    source, output = (Path(item).resolve() for item in sys.argv[1:3])
    executable, desktop, desktop_name = prepare_capture(source, output, "utf7-hz-reference-")
    report = {
        "revision": "89b8b36e0ee2c23f73be922315f17261ccfbbe1a",
        "executable_sha256": sha256(executable.read_bytes()).hexdigest(),
        "pages": [],
    }
    try:
        for page, alias in PAGES:
            path = output / f"cp{page}.input.bin"
            rows = []
            for data in samples(page):
                path.write_bytes(data)
                app = Original(path, executable, desktop, desktop_name, alias)
                try:
                    before = app.state()
                    app.command(40004)
                    rows.append(
                        {"input": data.hex(), "before": before, "after": app.state(), "saved": path.read_bytes().hex()}
                    )
                finally:
                    app.close()
            # Original application independently encodes every BMP scalar, NUL and mixed EOL.
            path.write_bytes(b"ASCII\r\n")
            app = Original(path, executable, desktop, desktop_name, alias)
            try:
                bmp = "".join(chr(value) for value in range(65536) if not 0xD800 <= value <= 0xDFFF).encode()
                app.reset(bmp)
                app.command(40004)
                (output / f"cp{page}.bmp.utf8").write_bytes(bmp)
                (output / f"cp{page}.bmp.bin").write_bytes(path.read_bytes())
                app.reset("A+~中😀\r\nA\0B\nC\r".encode())
                before = app.state()
                app.command(40004)
                (output / f"cp{page}.loss.bin").write_bytes(path.read_bytes())
                report["pages"].append(
                    {
                        "page": page,
                        "samples": rows,
                        "loss_before": before,
                        "loss_after": app.state(),
                        "loss_saved": path.read_bytes().hex(),
                    }
                )
            finally:
                app.close()
            print(f"Captured original CP{page} state/NUL/invalid/BMP/Save", flush=True)
    finally:
        user.CloseDesktop(desktop)
        (output / "original.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf8")


if __name__ == "__main__":
    main()
