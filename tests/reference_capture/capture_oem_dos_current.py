"""Capture original OEM/DOS source/current handoffs through F9 and New Window."""

import json
import sys
from pathlib import Path

from capture_remaining_windows_current import choose_current, new_child
from encoding_capture import prepare_capture
from original_host import Original, user

# Original all-256 observations specify these independent repertoire samples.
SAMPLES = (
    (850, b"\x80\x82", "Çé"),
    (858, b"\x80\x82", "Çé"),
    (852, b"\x80\x82", "Çé"),
    (720, b"\xa0\xa1", "بة"),
    (864, b"\xc7\xc8", "ﺍﺑ"),
    (775, b"\x80\x82", "Ćé"),
    (855, b"\x80\x82", "ђѓ"),
    (866, b"\x80\x82", "АВ"),
    (863, b"\x80\x82", "Çé"),
    (737, b"\x80\x82", "ΑΓ"),
    (869, b"\x86\x9b", "Άά"),
    (862, b"\x80\x82", "אג"),
    (861, b"\x80\x82", "Çé"),
    (865, b"\x80\x82", "Çé"),
    (860, b"\x80\x82", "Çé"),
    (857, b"\x80\x82", "Çé"),
)


def main():
    source, output = (Path(item).resolve() for item in sys.argv[1:3])
    executable, desktop, desktop_name = prepare_capture(source, output, "oem-dos-current-")
    config = executable.parent / "Notepad4.ini"
    config.write_text(
        config.read_text(encoding="utf-16").replace(
            "SaveSettings=0", "SaveSettings=0\nDefaultEncoding=1252\nSaveBeforeRunningTools=0"
        ),
        encoding="utf-16",
    )
    rows = []
    try:
        for index, (page, legacy, text) in enumerate(SAMPLES, 46):
            for kind in ("unicode-current", "legacy-current"):
                data = legacy + b"\r\n" if kind == "unicode-current" else (text + "\r\n").encode()
                path = output / f"cp{page}-{kind}.txt"
                path.write_bytes(data)
                parent = Original(
                    path, executable, desktop, desktop_name, f"cp{page}" if kind == "unicode-current" else "utf-8"
                )
                child = None
                try:
                    if kind == "unicode-current":
                        assert parent.text() == (text + "\r\n").encode()
                        parent.command(40103)
                    else:
                        choose_current(parent, desktop, page, catalog_index=index)
                    before = parent.state()
                    child = new_child(parent, desktop)
                    after = child.state()
                    assert parent.state() == before and path.read_bytes() == data
                    child.command(40004)
                    rows.append(
                        {
                            "page": page,
                            "kind": kind,
                            "source": data.hex(),
                            "parent": before,
                            "child": after,
                            "saved": path.read_bytes().hex(),
                        }
                    )
                    print(f"Captured original CP{page} {kind} source/current handoff", flush=True)
                finally:
                    if child:
                        child.close()
                    parent.close()
    finally:
        user.CloseDesktop(desktop)
        (output / "observations.json").write_text(json.dumps(rows, ensure_ascii=True, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
