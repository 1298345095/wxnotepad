"""Exercise Clear Document through the shown application's original Edit menu."""

import argparse
import os
import shutil
import tempfile
from pathlib import Path

from support.app_package import menus
from support.observed_app import Process

TEXT = {
    "en": (1033, "Clear Docu&ment", "Clear Clip&board", "Select All", "Undo", "Redo"),
    "zh_CN": (2052, "清空文档(&M)", "清空剪贴板(&B)", "全选(A)", "撤销(U)", "重做(R)"),
    "zh_TW": (1028, "清空檔案(&M)", "清除剪貼簿(&B)", "全選(A)", "復原(U)", "重做(R)"),
}


def state(app, length, dirty, undo, redo):
    expected = tuple(map(str, (length, dirty, undo, redo)))
    assert tuple(app.state[key] for key in ("length", "dirty", "can_undo", "can_redo")) == expected, app.state


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--language", choices=TEXT, default="en")
    args = parser.parse_args()
    language, clear, clipboard, select, undo, redo = TEXT[args.language]
    source = args.executable.resolve()
    with tempfile.TemporaryDirectory(prefix="wxnotepad-clear-document-") as name:
        folder = Path(name)
        executable = folder / source.name
        shutil.copy2(source, executable)
        if (source.parent / "locale").exists():
            shutil.copytree(source.parent / "locale", folder / "locale")
        (folder / "wxnotepad.ini").write_text(
            f"[Settings]\nSaveSettings=0\nWarnLineEndings=0\nFileWatchingMode=0\n[Settings2]\nUILanguage={language}\n",
            encoding="utf-16",
        )
        original = b"first\r\nsecond\nlast"
        path = folder / "document.txt"
        path.write_bytes(original)
        environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
        app = Process(executable, folder / "observe", environment, path)
        try:
            state(app, len(original), 0, 0, 0)
            items = menus(app.state)
            found = [identity for identity, item in items.items() if item["label"] == clear]
            assert len(found) == 1, "Edit exposes the original localized Clear Document command"
            identity = found[0]
            clear_path = items[identity]["path"]
            clipboard_path = next(item["path"] for item in items.values() if item["label"] == clipboard)
            assert clear_path.startswith("1/") and clipboard_path == f"1/{int(clear_path.split('/')[-1]) + 1}"

            def edit_command(caption):
                found = [
                    command
                    for command, item in menus(app.state).items()
                    if item["path"].rsplit("/", 1)[0] == clear_path.rsplit("/", 1)[0]
                    and item["label"].split("\t", 1)[0].replace("&", "") == caption
                ]
                assert len(found) == 1, (caption, found)
                app.choose(found[0])

            edit_command(select)
            app.choose(identity)
            state(app, 0, 1, 1, 0)
            assert app.state["selection_start"] == app.state["selection_end"] == "0", app.state
            edit_command(undo)
            state(app, len(original), 0, 0, 1)
            edit_command(redo)
            state(app, 0, 1, 1, 0)
            edit_command(undo)
            app.close()
        finally:
            app.stop()
        assert path.read_bytes() == original, "Clear/Undo must leave the independent disk bytes unchanged"
    print("PASS: Clear Document menu, whole-document deletion, Undo/Redo and dirty state")


if __name__ == "__main__":
    main()
