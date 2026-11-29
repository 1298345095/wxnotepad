"""Capture CP1250/CP1251/ISO-8859-1/ISO-8859-15 Open and Save bytes from an owned original application."""

import json
import sys
from hashlib import sha256
from pathlib import Path

from encoding_capture import capture_codepage, prepare_capture
from original_host import Original, user


def main():
    source, output = (Path(item).resolve() for item in sys.argv[1:3])
    executable, desktop, desktop_name = prepare_capture(source, output, "single-byte-reference-")
    rows = []
    all_bytes = bytes(range(256))
    (output / "all256.bin").write_bytes(all_bytes)
    try:
        for page, alias in ((1250, "cp1250"), (1251, "cp1251"), (28591, "latin1"), (28605, "latin9")):
            path = output / f"cp{page}.input.bin"
            path.write_bytes(all_bytes)
            original = Original(path, executable, desktop, desktop_name, alias)
            try:
                sample = "A€∞Ā中😀" + chr(0xE000) + chr(13) + chr(10)
                capture_codepage(original, path, page, all_bytes, sample, rows, write_loss_file=True)
            finally:
                original.close()
        declarations = []
        for alias in ("Windows-1250", "Windows-1251", "ISO-8859-1", "latin1", "ISO-8859-15", "latin9"):
            path = output / (alias + ".declaration.txt")
            source_bytes = ("# coding: " + alias + "\n").encode() + bytes([0x80, 0xA4])
            path.write_bytes(source_bytes)
            # An unknown command-line name is CPI_NONE in the pinned original;
            # the file goes through ordinary detection and declaration parsing.
            original = Original(path, executable, desktop, desktop_name, "automatic")
            try:
                text = original.text()
                original.command(40004)
                declarations.append({"alias": alias, "utf8": text.hex(), "saved": path.read_bytes().hex()})
            finally:
                original.close()
        (output / "declarations.json").write_text(json.dumps(declarations, indent=2) + "\n", encoding="utf-8")
    finally:
        user.CloseDesktop(desktop)
        (output / "original.json").write_text(
            json.dumps(
                {
                    "revision": "89b8b36e0ee2c23f73be922315f17261ccfbbe1a",
                    "desktop": desktop_name,
                    "input": "owned private desktop; direct owned-window messages only; no host input or clipboard",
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
