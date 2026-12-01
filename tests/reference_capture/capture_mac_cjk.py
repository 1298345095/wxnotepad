"""Capture the pinned original's four Macintosh CJK file conversions."""

import json
import sys
from hashlib import sha256
from pathlib import Path

from encoding_capture import capture_codepage, prepare_capture
from original_host import Original, user

PAGES = ((10008, "x-mac-chinesesimp"), (10002, "x-mac-chinesetrad"), (10001, "x-mac-japanese"), (10003, "x-mac-korean"))


def main():
    source, output = (Path(item).resolve() for item in sys.argv[1:3])
    executable, desktop, desktop_name = prepare_capture(source, output, "mac-cjk-reference-")
    all_bytes = b"".join(bytes([value]) + b"\0" for value in range(256))
    all_bytes += b"".join(value.to_bytes(2, "big") + b"\0" for value in range(65536))
    (output / "all-single-pairs.bin").write_bytes(all_bytes)
    rows = []
    try:
        for page, alias in PAGES:
            path = output / f"cp{page}.input.bin"
            path.write_bytes(all_bytes)
            original = Original(path, executable, desktop, desktop_name, alias)
            try:
                capture_codepage(original, path, page, all_bytes, "A€∞Ā中😀\ue000\r\n", rows, write_loss_file=True)
            finally:
                original.close()
    finally:
        user.CloseDesktop(desktop)
        (output / "original.json").write_text(
            json.dumps(
                {
                    "revision": "89b8b36e0ee2c23f73be922315f17261ccfbbe1a",
                    "executable_sha256": sha256(executable.read_bytes()).hexdigest(),
                    "cases": rows,
                },
                ensure_ascii=True,
                indent=2,
            )
            + "\n",
            encoding="utf-8",
        )


if __name__ == "__main__":
    main()
