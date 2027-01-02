"""Observe native F7 persistence with an independent INI byte decoder."""

import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path


def decode_ini(data):
    if data.startswith(b"\xff\xfe"):
        return data[2:].decode("utf-16-le")
    return data.decode("utf-8-sig")


def main():
    foreign = "  eDiTlAyOuTrTl = 1"
    unknown = "Unknown326=keep original value"
    initial = (
        f"[Settings]\nSaveSettings=0\nBidirectional=1\n{foreign}\n{unknown}\n[Settings2]\nUILanguage=1033\n"
    ).encode("utf-8")
    with tempfile.TemporaryDirectory(prefix="wxnotepad-pango-settings-") as directory:
        ini = Path(directory) / "wxnotepad.ini"
        ini.write_bytes(initial)
        result = subprocess.run([sys.argv[1], "--settings", str(ini)], check=False, timeout=45)
        saved = ini.read_bytes()
        text = decode_ini(saved)
        print(json.dumps({"native_exit": result.returncode, "initial_hex": initial.hex(), "saved_hex": saved.hex()}))
        if result.returncode:
            return result.returncode
        lines = text.splitlines()
        if not any(re.fullmatch(r"\s*Bidirectional\s*=\s*2\s*", line, re.IGNORECASE) for line in lines):
            raise AssertionError("native RTL choice plus F7 persists Bidirectional=2 instead of imported LTR=1")
        if foreign not in lines or unknown not in lines:
            raise AssertionError("Linux saves preserve inactive Windows EditLayoutRTL and unrelated unknown raw lines")
    print("PASS: native Pango RTL persistence and foreign Windows field roundtrip")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
