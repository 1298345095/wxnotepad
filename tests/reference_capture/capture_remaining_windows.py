"""Capture Windows-1253–1258 and Windows-874 Open and Save bytes from an owned original application."""

import ctypes as c
import json
import sys
from hashlib import sha256
from pathlib import Path

from encoding_capture import capture_codepage, prepare_capture
from original_host import CALLBACK, Original, user


def main(pages=(1253, 1254, 1255, 1256, 1257, 1258, 874), aliases=None, default_encoding=None):
    names = aliases or tuple(f"cp{page}" for page in pages)
    source, output = (Path(item).resolve() for item in sys.argv[1:3])
    executable, desktop, desktop_name = prepare_capture(source, output, "remaining-windows-reference-")
    if default_encoding is not None:
        config = executable.parent / "Notepad4.ini"
        config.write_text(
            config.read_text(encoding="utf-16").replace(
                "[Settings]", "[Settings]" + chr(10) + f"DefaultEncoding={default_encoding}"
            ),
            encoding="utf-16",
        )
    rows = []
    all_bytes = bytes(range(256))
    (output / "all256.bin").write_bytes(all_bytes)
    try:
        for page, alias in zip(pages, names, strict=True):
            path = output / f"cp{page}.input.bin"
            path.write_bytes(all_bytes)
            original = Original(path, executable, desktop, desktop_name, alias)
            try:
                sample = "A€∞Ā中😀" + chr(0xE000) + chr(13) + chr(10)
                capture_codepage(original, path, page, all_bytes, sample, rows, write_loss_file=True)
            finally:
                original.close()
        config = executable.parent / "Notepad4.ini"
        config.write_text(config.read_text(encoding="utf-16").replace("MsgConv3=1", "MsgConv3=0"), encoding="utf-16")
        for page, alias in zip(pages, names, strict=True):
            path = output / f"cp{page}.cancel.bin"
            path.write_bytes(b"unchanged")
            original = Original(path, executable, desktop, desktop_name, alias)
            try:
                original.reset(b"unchanged", anchor=0, caret=len(b"unchanged"))
                original.send(2170, 0, original.put(sample.encode() + bytes([0])))
                original.send(2001, 1, original.put(b"x"))
                original.send(2176)  # SCI_UNDO: retain both history directions.
                original.send(2160, len(sample.encode()), 1)
                before = original.state()
                encountered = {}

                def answer(button):
                    def response(hwnd):
                        text = c.create_unicode_buffer(1024)
                        user.GetDlgItemTextW(hwnd, 102, text, len(text))
                        visible = bool(user.IsWindowVisible(hwnd))
                        shell_view = []

                        def child(control, _):
                            if user.GetDlgCtrlID(control) == 1121:
                                shell_view.append(control)
                            return True

                        user.EnumChildWindows(hwnd, CALLBACK(child), 0)
                        kind = (
                            "loss"
                            if text.value.startswith("Certain characters in the current text")
                            else "save-as"
                            if shell_view
                            else "other"
                        )
                        encountered[hwnd] = {"visible": visible, "message": text.value, "kind": kind}
                        if visible and kind == "loss":
                            return 0x111, button, 0
                        if visible and kind == "save-as" and button == 2:
                            return 0x111, 2, 0
                        return None

                    return response

                dialogs = original.command_dialogs(40004, desktop, answer(2), "loss Cancel returned")
                cancelled = original.state()
                (output / f"cp{page}.cancel.json").write_text(
                    json.dumps(
                        {
                            "dialogs": dialogs,
                            "encountered": encountered,
                            "before": before,
                            "after": cancelled,
                            "disk": path.read_bytes().hex(),
                        },
                        indent=2,
                    ),
                    encoding="utf-8",
                )
                assert [encountered[dialog]["kind"] for dialog in dialogs] == ["loss", "save-as"]
                assert cancelled == before and path.read_bytes() == b"unchanged"
                dialogs = original.command_dialogs(40004, desktop, answer(1), "loss OK returned")
                assert len(dialogs) == 1
                assert path.read_bytes() == (output / f"cp{page}.loss.bin").read_bytes()
                after = original.state()
                for field in ("hex", "anchor", "caret", "undo", "redo", "readonly", "eol"):
                    assert after[field] == before[field], (page, field, before, after)
                rows.append({"page": page, "cancel_before": before, "accepted_after": after})
            finally:
                original.close()
        declarations = []
        for alias in aliases or (
            "Windows-1253",
            "Windows-1254",
            "Windows-1255",
            "Windows-1256",
            "Windows-1257",
            "Windows-1258",
            "Windows-874",
            "tis620",
            "iso885911",
        ):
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
