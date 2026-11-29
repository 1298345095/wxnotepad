"""Capture CP932/CP949 Open and Save bytes from an owned original application."""

import json
import sys
from hashlib import sha256
from pathlib import Path

from encoding_capture import capture_codepage, prepare_capture
from original_host import Original, user


def main():
    source, output = (Path(item).resolve() for item in sys.argv[1:3])
    executable, desktop, desktop_name = prepare_capture(source, output, "japanese-korean-reference-")
    rows = []
    # NUL separators keep each independently supplied one/two-byte input distinct.
    all_bytes = b"".join(bytes([value]) + b"\0" for value in range(256))
    all_bytes += b"".join(value.to_bytes(2, "big") + b"\0" for value in range(65536))
    try:
        for page in (932, 949):
            path = output / f"cp{page}.input.bin"
            path.write_bytes(all_bytes)
            original = Original(path, executable, desktop, desktop_name, f"cp{page}")
            try:
                sample = ("ｶ髙" if page == 932 else "가갂") + "¥😀\r\n"
                capture_codepage(original, path, page, all_bytes, sample, rows, write_loss_file=False)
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
