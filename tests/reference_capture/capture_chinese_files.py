"""Capture original mapped bodies and independently encode saved-byte fixtures.

The original supplies every mapped UTF-8 body. Python standard codecs encode
known UTF-8/UTF-16/GBK/GB18030/Big5 literals; no application helper supplies the
expected file bytes. Loss rows record explicit replacement bytes separately.
"""

import ctypes as c
import hashlib
import json
import os
import shutil
import sys
from ctypes import wintypes as w
from pathlib import Path

from capture_chinese_conversion import UnavailableEls
from original_host import Original, user

FORMATS = (
    ("utf8", "Utf8", "utf-8", b"\xef\xbb\xbf"),
    ("utf8-nobom", "Utf8", "utf-8", b""),
    ("utf16le", "Utf16Le", "utf-16-le", b"\xff\xfe"),
    ("utf16le-nobom", "Utf16Le", "utf-16-le", b""),
    ("utf16be", "Utf16Be", "utf-16-be", b"\xfe\xff"),
    ("utf16be-nobom", "Utf16Be", "utf-16-be", b""),
    ("gbk", "Gbk", "gbk", b""),
    ("gb18030", "Gb18030", "gb18030", b""),
    ("big5", "Big5", "big5", b""),
)


def capture(original, capability):
    rows = []
    for command in (40213, 40214):
        formats = list(FORMATS)
        if command == 40213:
            formats.append(("big5-loss", "Big5", "big5", b""))
        for name, encoding, codec, bom in formats:
            before = "漢" if command == 40213 else "汉"
            if name == "big5":
                before = "裡" if command == 40213 else "台"
            before += " A\r\n"
            if codec.startswith("utf-") or codec == "gb18030":
                before += "😀\r\n"
            original.reset(before.encode(), 0, len(before.encode()))
            original.command(command)
            after = original.text().decode()
            loss = name.endswith("-loss")
            rows.append(
                dict(
                    capability=capability,
                    command=command,
                    name=name,
                    encoding=encoding,
                    before_utf8=before.encode().hex(),
                    after_utf8=after.encode().hex(),
                    before=(bom + before.encode(codec)).hex(),
                    after=(bom + after.encode(codec, errors="replace" if loss else "strict")).hex(),
                    loss=loss,
                )
            )
    return rows


def run(executable, output):
    output.mkdir(parents=True, exist_ok=True)
    host = output / "original-portable"
    host.mkdir()
    owned = host / "Notepad4.exe"
    shutil.copy2(executable, owned)
    (host / "Notepad4.ini").write_text("[Notepad4]\n[Settings]\nSaveSettings=0\n", encoding="utf-8")
    user.CreateDesktopW.argtypes = [w.LPCWSTR, w.LPCWSTR, c.c_void_p, w.DWORD, w.DWORD, c.c_void_p]
    user.CreateDesktopW.restype = w.HANDLE
    user.CloseDesktop.argtypes = [w.HANDLE]
    name = f"wxnotepad-chinese-files-{os.getpid()}"
    desktop = user.CreateDesktopW(name, None, None, 0, 0x1FF, None)
    assert desktop
    original = fallback = None
    try:
        original = Original(None, owned, desktop, name)
        rows = capture(original, "els")
        fallback = UnavailableEls(original)
        rows.extend(capture(original, "nls-fallback"))
        (output / "original.json").write_text(
            json.dumps(
                dict(
                    revision="89b8b36e0ee2c23f73be922315f17261ccfbbe1a",
                    executable_sha256=hashlib.sha256(owned.read_bytes()).hexdigest(),
                    cases=rows,
                ),
                ensure_ascii=False,
                indent=2,
            )
            + "\n",
            encoding="utf-8",
        )
        with (output / "chinese-files.tsv").open("w", encoding="utf-8", newline="\n") as stream:
            stream.write("# capability command name encoding before_hex after_hex before_utf8 after_utf8 loss\n")
            for row in rows:
                stream.write(
                    "\t".join(
                        str(row[key])
                        for key in (
                            "capability",
                            "command",
                            "name",
                            "encoding",
                            "before",
                            "after",
                            "before_utf8",
                            "after_utf8",
                            "loss",
                        )
                    )
                    + "\n"
                )
        print(f"Captured {len(rows)} original mapped bodies and independently encoded file fixtures", flush=True)
    finally:
        if fallback:
            fallback.close()
        if original:
            original.close()
        user.CloseDesktop(desktop)


if __name__ == "__main__":
    run(*map(Path, sys.argv[1:3]))
