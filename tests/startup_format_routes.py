"""Current format through real routed and multi-file executable requests."""

import argparse
import faulthandler
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from types import SimpleNamespace

from localization_native import Dialogs, plain
from resource_process import native_edit, wait_state
from startup_multifile_process import launch_list
from startup_options_process import pending_start, start, summary, unreadable
from support.app_package import bundle_application, environment, menu_id, settings
from window_routing_process import SAVE_FRAGMENTS, SAVE_TITLES, answer_save

PREFERENCE = {"en": 1033, "zh_CN": 2052, "zh_TW": 1028}
UNDO = {"en": "Undo", "zh_CN": "撤销(U)", "zh_TW": "復原(U)"}
ERROR = {
    "en": ("Could not open file", "Could not open the file for reading."),
    "zh_CN": ("无法打开文件", "无法打开文件以读取。"),
    "zh_TW": ("無法開啟檔案", "無法開啟檔案進行讀取。"),
}
SAVE_STACK_DUMP_SECONDS = 60  # Diagnostic only; CTest retains the 120-second case timeout.
SAVE_FAILURE_CAPTURE_SECONDS = 15
EM_SETSEL = 0x00B1
EM_REPLACESEL = 0x00C2


def save_progress(message):
    print(f"[startup-format-saves {time.monotonic():.3f}] {message}", flush=True)


def retain_save_failure(app, error):
    if sys.platform != "win32":
        return
    import ctypes

    destination = Path("Testing/Temporary/failure-evidence") / f"startup-format-saves-{app.process.pid}"
    try:
        destination.mkdir(parents=True, exist_ok=True)
        (destination / "state.txt").write_bytes((app.folder / "state").read_bytes())
        user = ctypes.WinDLL("user32")
        user.GetForegroundWindow.restype = ctypes.c_void_p
        with (destination / "capture.log").open("wb") as output:
            result = subprocess.run(
                [
                    sys.executable,
                    "-X",
                    "utf8",
                    str(Path(__file__).with_name("startup_save_failure.py")),
                    "--pid",
                    str(app.process.pid),
                    "--output",
                    str(destination),
                    "--before-foreground",
                    str(user.GetForegroundWindow() or 0),
                ],
                stdout=output,
                stderr=subprocess.STDOUT,
                timeout=SAVE_FAILURE_CAPTURE_SECONDS,
                check=False,
                creationflags=subprocess.CREATE_NO_WINDOW,
            )
        error.add_note(f"Owned Save Copy failure capture: {destination}; helper exit={result.returncode}")
    except Exception as capture_error:
        error.add_note(f"Save Copy failure capture: {capture_error!r}; output={destination}")


def routing(executable, root, code):
    config = executable.parent / "wxnotepad.ini"
    settings(config, PREFERENCE[code], "WordWrap=0\nFileWatchingMode=0\n")
    config.write_text(config.read_text(encoding="utf-16") + "ReuseWindow=1\nSingleFileInstance=0\n", encoding="utf-16")
    dialogs = Dialogs(root / "dialogs")
    env = environment(executable, root / "children", code)
    original = root / "original.txt"
    original.write_bytes(b"original\r\nunchanged\r\n")
    source = root / "source 中文.txt"
    source_bytes = b"caf\xe9\r\nnext\r\n"
    source.write_bytes(source_bytes)
    app = start(executable, root / "receiver", env, arguments=("-n", str(original)), cwd=root)
    requesters = []

    def incoming(arguments):
        requester = pending_start(executable, root / f"incoming-{len(requesters)}", env, arguments, root)
        requesters.append(requester)
        return requester

    try:
        requester = incoming(("-r", "-e", "windows-1252", "-utf16be", "-lf", "-g", "2,2", str(source)))
        assert requester.process.wait(timeout=5) == 0
        app.send("snapshot")
        assert app.state["encoding"] == "UTF-16BE" and app.state["bom"] == "1", summary(app.state)
        assert app.state["eol_mode"] == "2" and app.state["length"] == "11", summary(app.state)
        assert app.state["caret_position"] == "7" and app.state["dirty"] == "1", summary(app.state)
        assert app.state["can_undo"] == "1" and source.read_bytes() == source_bytes
        saved = root / "routed-saved.txt"
        app.send("save", str(saved))
        assert saved.read_bytes() == b"\xfe\xff" + "café\nnext\n".encode("utf-16-be")
        assert original.read_bytes() == b"original\r\nunchanged\r\n"

        # SFI and fileless requests activate without changing current format.
        for arguments in (("-ns", "-utf8", "-cr", str(saved)), ("-r", "-w", "-cr")):
            requester = incoming(arguments)
            assert requester.process.wait(timeout=5) == 0
            app.send("snapshot")
            assert app.state["encoding"] == "UTF-16BE" and app.state["bom"] == "1", summary(app.state)
            assert app.state["eol_mode"] == "2" and app.state["length"] == "11", summary(app.state)
            assert app.state["dirty"] == "0" and saved.read_bytes() == b"\xfe\xff" + "café\nnext\n".encode("utf-16-be")

        # A failed replacement must preserve current encoding, EOL and disk.
        with unreadable(source):
            requester = incoming(("-r", "-e", "windows-1252", "-utf8bom", "-cr", str(source)))
            title, message = ERROR[code]
            window = dialogs.wait(app.process, title, message=message)
            dialogs.answer(app.process, "ok", window=window)
            assert requester.process.wait(timeout=5) == 0, (
                "A receiver-acknowledged failure is handled without duplicate opening"
            )
        app.send("snapshot")
        assert app.state["encoding"] == "UTF-16BE" and app.state["eol_mode"] == "2", summary(app.state)
        assert app.state["length"] == "11" and app.state["dirty"] == "0", summary(app.state)

        native_edit(app.process, app.state)
        app.state = wait_state(app.folder, app.process, lambda state: state["dirty"] == "1")
        before = dict(app.state)
        requester = incoming(("-r", "-e", "windows-1252", "-utf8bom", "-cr", "-g", "2,2", str(source)))
        window = dialogs.wait(app.process, SAVE_TITLES[code], message=SAVE_FRAGMENTS[code])
        answer_save(SimpleNamespace(dialogs=dialogs), app, code, "cancel", window)
        assert requester.process.wait(timeout=5) == 0
        app.send("snapshot")
        for key in ("document_path", "encoding", "bom", "eol_mode", "length", "dirty", "can_undo"):
            assert app.state[key] == before[key], (key, before, summary(app.state))
        assert app.state["caret_position"] == "7", summary(app.state)
        assert source.read_bytes() == source_bytes
        assert saved.read_bytes() == b"\xfe\xff" + "café\nnext\n".encode("utf-16-be")
        app.choose(menu_id(app.state, UNDO[code]))
        assert app.state["dirty"] == "0", summary(app.state)
        app.close()
    finally:
        app.stop()
        for requester in requesters:
            requester.stop()
    print(
        f"PASS: {code} IPC source/current/EOL, activation gating, failed load and dirty Cancel with retained goto",
        flush=True,
    )


def multifile(executable, root):
    settings(executable.parent / "wxnotepad.ini", 1033, "WordWrap=0\n")
    sources = [root / f"source {index} 中文.txt" for index in range(2)]
    for source in sources:
        source.write_bytes(b"caf\xe9\r\nnext\r\n")
    with launch_list(
        executable,
        root / "multi",
        root,
        ["-rs", "-e", "windows-1252", "-w", "-lf", "-g", "2,2", "+", *(str(source) for source in sources)],
        2,
    ) as apps:
        assert {Path(app.state["document_path"]) for app in apps} == set(sources)
        for index, app in enumerate(apps):
            assert app.state["encoding"] == "UTF-16LE" and app.state["bom"] == "1", summary(app.state)
            assert app.state["eol_mode"] == "2" and app.state["length"] == "11", summary(app.state)
            assert app.state["dirty"] == "1" and app.state["can_undo"] == "1", summary(app.state)
            assert app.state["caret_position"] == "7", summary(app.state)
            saved = root / f"child-saved-{index}.txt"
            app.send("save", str(saved))
            assert saved.read_bytes() == b"\xff\xfe" + "café\nnext\n".encode("utf-16-le")
    assert all(source.read_bytes() == b"caf\xe9\r\nnext\r\n" for source in sources)
    print("PASS: real multifile children inherit independent source/current/EOL and last routing override", flush=True)


def saves(executable, root):
    save_progress("prepare source and start application")
    settings(
        executable.parent / "wxnotepad.ini",
        1033,
        "WordWrap=0\nFileWatchingMode=0\nAutoSaveOption=9\nAutoSavePeriod=150\n",
    )
    source = root / "source.txt"
    disk = b"caf\xe9\r\nnext\r\n"
    source.write_bytes(disk)
    app = start(
        executable,
        root / "saves",
        environment(executable, root / "children"),
        arguments=("-e", "windows-1252", "-utf16be", "-lf", str(source)),
        cwd=root,
    )
    dialogs = Dialogs(root / "dialogs")
    expected = b"\xfe\xff" + "café\nnext\n".encode("utf-16-be")

    def file_action(window, prefixes):
        # Stock file-chooser buttons follow the host's language on Windows.
        save_progress(f"read chooser captions for {prefixes!r}")
        captions = [plain(text) for text in dialogs.texts(window)]
        caption = next(
            (text for text in captions if any(text == prefix or text.startswith(prefix + "(") for prefix in prefixes)),
            None,
        )
        assert caption, (prefixes, captions)
        save_progress(f"click chooser button {caption!r}")
        # Posting lets the existing app.finish() deadline observe real save completion.
        dialogs.click(window, caption, posted=sys.platform == "win32" and prefixes[0] == "Save")
        save_progress("chooser button call returned")

    try:
        save_progress("create manual backup")
        manual_pattern = "source.txt ???????? ??????.txt"
        periodic_pattern = f"source.txt ???????? ?????? ???{app.process.pid}.txt"
        app.choose(menu_id(app.state, "Save Backup"))
        startup_periodic = set(root.glob(periodic_pattern))
        manual_backups = list(root.glob(manual_pattern))
        assert len(manual_backups) == 1
        assert manual_backups[0].read_bytes() == "café\nnext\n".encode()
        assert all(backup.read_bytes() == "café\nnext\n".encode() for backup in startup_periodic)
        assert source.read_bytes() == disk
        save_progress("make native edit and observe periodic backup")
        native_edit(app.process, app.state)
        app.state = wait_state(app.folder, app.process, lambda state: state["length"] == "12")
        expected = b"\xfe\xff" + "Xcafé\nnext\n".encode("utf-16-be")
        deadline = time.monotonic() + 5
        backups = []
        while not backups and time.monotonic() < deadline:
            backups = sorted(set(root.glob(periodic_pattern)) - startup_periodic)
            if not backups:
                time.sleep(0.01)
        assert backups, "A real native edit with the startup current format must create a periodic backup"
        # Original backups retain raw editor bytes; current save encoding/BOM
        # must not change that established recovery-file format.
        assert all(backup.read_bytes() == "Xcafé\nnext\n".encode() for backup in backups)
        assert source.read_bytes() == disk, "A periodic recovery copy is not an automatic Save"
        before = dict(app.state)
        identity = menu_id(app.state, "Save Copy...")
        save_progress("open Save Copy for Cancel")
        app.begin("menu", str(identity))
        window = dialogs.wait(app.process, "Save Copy")
        file_action(window, ("Cancel", "取消"))
        save_progress("wait for Cancel completion")
        app.finish()
        assert Path(app.state["document_path"]) == source and source.read_bytes() == disk

        copy = root / "copied.txt"
        save_progress("open Save Copy for write")
        app.begin("menu", str(identity))
        window = dialogs.wait(app.process, "Save Copy")
        save_progress("set copy filename")
        if sys.platform == "win32":
            import ctypes

            edits = []
            for child in dialogs.children(window):
                kind = ctypes.create_unicode_buffer(256)
                dialogs.user.GetClassNameW(child, kind, len(kind))
                if kind.value == "Edit":
                    edits.append(child)
            assert len(edits) == 1, edits
            value = ctypes.create_unicode_buffer(str(copy))
            # A genuine edit invalidates the Shell's cached filename when extensions are hidden.
            dialogs.user.SendMessageW(edits[0], EM_SETSEL, 0, -1)
            dialogs.user.SendMessageW(edits[0], EM_REPLACESEL, 1, ctypes.cast(value, ctypes.c_void_p).value)
        else:
            entries = [
                child
                for child in dialogs.children(window)
                if child.get_role() in (dialogs.atspi.Role.TEXT, dialogs.atspi.Role.ENTRY)
                and child.get_state_set().contains(dialogs.atspi.StateType.SHOWING)
                and child.get_editable_text_iface()
            ]
            assert len(entries) == 1, [(child.get_role_name(), child.get_name()) for child in dialogs.children(window)]
            assert entries[0].get_editable_text_iface().set_text_contents(copy.name)
        file_action(window, ("Save", "保存", "儲存", "储存"))
        save_progress("wait for Save Copy completion")
        app.finish()
        assert copy.read_bytes() == expected
        for key in ("document_path", "encoding", "bom", "eol_mode", "dirty", "can_undo"):
            assert app.state[key] == before[key], (key, before, summary(app.state))
        assert source.read_bytes() == disk
        save_progress("save current document")
        app.send("save")
        assert source.read_bytes() == expected and app.state["dirty"] == "0", summary(app.state)
        destination = root / "save-as.txt"
        save_progress("save document to new path")
        app.send("save", str(destination))
        assert destination.read_bytes() == expected
        assert Path(app.state["document_path"]) == destination
        assert all(backup.read_bytes() == "Xcafé\nnext\n".encode() for backup in backups)
        assert manual_backups[0].read_bytes() == "café\nnext\n".encode()
        save_progress("close application")
        app.close()
    except Exception as error:
        retain_save_failure(app, error)
        raise
    finally:
        save_progress("clean up application")
        app.stop()
        save_progress("application cleanup returned")
    print(
        "PASS: startup current format reaches real Save/Save As/Save Copy, chooser Cancel and raw-byte periodic backup",
        flush=True,
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", type=Path, required=True)
    parser.add_argument("--language", choices=tuple(PREFERENCE), default="en")
    parser.add_argument("--scenario", choices=("routing", "multifile", "saves"), default="routing")
    args = parser.parse_args()
    if args.scenario == "saves":
        faulthandler.dump_traceback_later(SAVE_STACK_DUMP_SECONDS)
        save_progress("bundle application")
    try:
        with tempfile.TemporaryDirectory(prefix="wxnotepad-startup-format-route-") as name:
            root = Path(name).resolve()
            executable = bundle_application(args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle")
            if args.scenario == "multifile":
                multifile(executable, root)
            elif args.scenario == "saves":
                saves(executable, root)
            else:
                routing(executable, root, args.language)
    finally:
        if args.scenario == "saves":
            faulthandler.cancel_dump_traceback_later()


if __name__ == "__main__":
    main()
