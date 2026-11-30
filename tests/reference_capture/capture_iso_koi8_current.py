"""Capture available original ISO/KOI8 source/current identities through F9 and New Window."""

import json
import sys
from pathlib import Path

from capture_remaining_windows_current import choose_current, new_child
from encoding_capture import prepare_capture
from original_host import Original, user

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from iso_koi8_encoding_process import CODECS  # noqa: E402 -- Literal samples from the shared fixture.

INDICES = {
    28592: 24,
    28593: 25,
    28594: 26,
    28595: 27,
    28596: 28,
    28597: 29,
    28598: 30,
    28599: 31,
    28603: 33,
    38598: 44,
    20866: 38,
    21866: 39,
}


def main():
    source, output = (Path(item).resolve() for item in sys.argv[1:3])
    executable, desktop, desktop_name = prepare_capture(source, output, "iso-koi8-current-")
    config = executable.parent / "Notepad4.ini"
    config.write_text(
        config.read_text(encoding="utf-16").replace(
            "SaveSettings=0", "SaveSettings=0\nDefaultEncoding=1252\nSaveBeforeRunningTools=0"
        ),
        encoding="utf-16",
    )
    rows = []
    try:
        for page, alias, legacy, text, _ in CODECS:
            if page not in INDICES:
                continue
            for kind in ("unicode-current", "legacy-current"):
                data = legacy if kind == "unicode-current" else text.encode()
                path = output / f"cp{page}-{kind}.txt"
                path.write_bytes(data)
                parent = Original(
                    path, executable, desktop, desktop_name, alias if kind == "unicode-current" else "utf-8"
                )
                child = None
                try:
                    if kind == "unicode-current":
                        parent.command(40103)
                    else:
                        choose_current(parent, desktop, page, catalog_index=INDICES[page])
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
