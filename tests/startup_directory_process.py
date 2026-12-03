"""Routed directory selection and cancellation through the actual native chooser."""

import argparse
import ctypes
import sys
import tempfile
import time
from pathlib import Path

from localization_native import Dialogs, plain
from localization_package import bundle_application, environment, menu_id, settings
from resource_process import native_edit, wait_state
from startup_file_policy_process import external_write, wait_loaded
from startup_options_process import pending_start, start, summary


def choose_file(dialogs, app, window, target):
    if sys.platform == "win32":
        entries = []
        for child in dialogs.children(window):
            kind = ctypes.create_unicode_buffer(256)
            dialogs.user.GetClassNameW(child, kind, len(kind))
            if kind.value == "Edit":
                entries.append(child)
        assert len(entries) == 1, entries
        value = ctypes.create_unicode_buffer(str(target))
        dialogs.user.SendMessageW(entries[0], 0x00B1, 0, -1)  # EM_SETSEL.
        dialogs.user.SendMessageW(entries[0], 0x00C2, 1, ctypes.cast(value, ctypes.c_void_p).value)  # EM_REPLACESEL.
    else:
        dialogs.key(app, "ctrl+l", window)
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline:
            entries = [
                child
                for child in dialogs.children(window)
                if child.get_role() in (dialogs.atspi.Role.TEXT, dialogs.atspi.Role.ENTRY)
                and child.get_state_set().contains(dialogs.atspi.StateType.FOCUSED)
                and child.get_editable_text_iface()
            ]
            if entries:
                assert entries[0].get_editable_text_iface().set_text_contents(str(target))
                break
            time.sleep(0.03)
        else:
            raise AssertionError("Native chooser location entry did not become focused")
    captions = [plain(text) for text in dialogs.texts(window)]
    caption = next(
        text
        for text in captions
        if any(text == prefix or text.startswith(prefix + "(") for prefix in ("Open", "打开", "開啟"))
    )
    dialogs.click(window, caption)


def routed_directory(executable, root):
    config = executable.parent / "Notepad4.ini"
    env = environment(executable, root / "children")
    dialogs = Dialogs(root / "dialogs")
    directory = root / "directory 中文😀"
    directory.mkdir()
    original = b"receiver\r\nsecond\r\n"
    selected_bytes = b"caf\xe9\r\nsecond\r\n"
    selected = directory / "chosen 中文.txt"
    # First reproduce the clean-receiver route gap; then exercise native chooser
    # ordering before the dirty-document Save/Discard/Cancel confirmation.
    for choice in ("clean", "chooser-cancel", "cancel", "no", "yes"):
        settings(config, 1033, "WordWrap=0\nFileWatchingMode=0\nFileWatchingOption=1\n")
        config.write_text(
            config.read_text(encoding="utf-16") + "FileCheckInterval=20\nAutoReloadTimeout=50\n", encoding="utf-16"
        )
        source = root / f"receiver-{choice}.txt"
        source.write_bytes(original)
        selected.write_bytes(selected_bytes)
        app = start(executable, root / f"app-{choice}", env, arguments=("-n", "-t", "OLD", str(source)), cwd=root)
        request = None
        try:
            if choice != "clean":
                native_edit(app.process, app.state)
                app.state = wait_state(app.folder, app.process, lambda state: state["dirty"] == "1")
                app.send("snapshot")
            before = dict(app.state)
            request = pending_start(
                executable,
                root / f"request-{choice}",
                env,
                (
                    "-r",
                    "-q",
                    "-l",
                    "-t",
                    "NEW",
                    "-e",
                    "cp1252",
                    "-utf16be",
                    "-lf",
                    "-g",
                    "1,1",
                    "-m",
                    "second",
                    str(directory),
                ),
                root,
            )
            chooser = dialogs.wait(app.process, "Open file")
            if choice == "chooser-cancel":
                dialogs.cancel(chooser)
            else:
                choose_file(dialogs, app, chooser, selected)
                if choice != "clean":
                    prompt = dialogs.wait(app.process, "Save changes?", message="before opening another file?")
                    dialogs.answer(app.process, choice, window=prompt)
            assert request.process.wait(timeout=5) == 0, "Receiver-handled cancellation/load retains sender exit zero"
            app.send("snapshot")
            if choice in ("chooser-cancel", "cancel"):
                for field in (
                    "document_path",
                    "title",
                    "length",
                    "encoding",
                    "bom",
                    "eol_mode",
                    "dirty",
                    "can_undo",
                    "file_watching_mode",
                    "reset_file_watching",
                ):
                    assert app.state[field] == before[field], (choice, field, summary(app.state))
                assert app.state["selection_start"] == app.state["selection_end"] == app.state["caret_position"] == "0"
                app.choose(menu_id(app.state, "Undo"))
            else:
                assert Path(app.state["document_path"]) == selected, summary(app.state)
                assert app.state["title"] == '* "NEW" - wxnotepad', summary(app.state)
                assert (app.state["encoding"], app.state["bom"], app.state["eol_mode"]) == ("UTF-16BE", "1", "2")
                assert (app.state["selection_start"], app.state["selection_end"], app.state["caret_position"]) == (
                    "6",
                    "12",
                    "12",
                )
                assert app.state["file_watching_mode"] == "2" and app.state["reset_file_watching"] == "1"
                assert app.state["dirty"] == "1" and app.state["can_undo"] == "1"
                assert selected.read_bytes() == selected_bytes
                app.send("save")
                assert selected.read_bytes() == b"\xfe\xff" + "café\nsecond\n".encode("utf-16-be")
                changed = b"\xfe\xff" + "independent monitored replacement\n".encode("utf-16-be")
                external_write(selected, changed)
                wait_loaded(app, len(b"independent monitored replacement\n"))
                assert app.state["dirty"] == "0" and app.state["can_undo"] == "0"
                app.send("save")
                assert selected.read_bytes() == changed
            assert source.read_bytes() == (b"Xreceiver\r\nsecond\r\n" if choice == "yes" else original)
            if choice in ("chooser-cancel", "cancel"):
                assert selected.read_bytes() == selected_bytes
            app.close()
        finally:
            app.stop()
            if request:
                request.stop()
    print(
        "PASS: routed directory chooser precedes dirty confirmation; load/cancel gate title, search, format and real watch",
        flush=True,
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="wxnotepad-startup-directory-") as name:
        root = Path(name).resolve(strict=True)
        executable = bundle_application(args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle")
        routed_directory(executable, root)


if __name__ == "__main__":
    main()
