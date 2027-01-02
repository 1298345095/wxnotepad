"""Quiet creation and monitoring overrides through real packaged processes."""

import argparse
import ctypes
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from localization_native import Dialogs
from resource_process import native_edit, wait_state
from startup_multifile_process import launch_list
from startup_options_process import finish_start, native_ansi_page, pending_start, start, summary, unreadable
from support.app_package import bundle_application, environment, menu_id, menus, read_settings, settings

LANGUAGES = {"en": 1033, "zh_CN": 2052, "zh_TW": 1028}
ERROR_TITLES = {"en": "Could not open file", "zh_CN": "无法打开文件", "zh_TW": "無法開啟檔案"}
CREATE_ERRORS = {"en": "Could not create the file.", "zh_CN": "无法创建文件。", "zh_TW": "無法建立檔案。"}
READ_ERRORS = {
    "en": "Could not open the file for reading.",
    "zh_CN": "无法打开文件以读取。",
    "zh_TW": "無法開啟檔案進行讀取。",
}


def quiet_create(executable, root):
    settings(executable.parent / "wxnotepad.ini", 1033, "WordWrap=0\n")
    target = root / "quiet new 中文😀.txt"
    app = start(
        executable, root / "quiet", environment(executable, root / "children"), arguments=("-q", str(target)), cwd=root
    )
    try:
        assert target.read_bytes() == b"", "Quiet creation must create an actual empty disk file"
        assert Path(app.state["document_path"]) == target, summary(app.state)
        assert app.state["length"] == "0" and app.state["dirty"] == "0", summary(app.state)
        assert app.state["encoding"] == "UTF-8", summary(app.state)
        assert app.state["can_undo"] == app.state["can_redo"] == "0", summary(app.state)
        app.close()
    finally:
        app.stop()
    print(
        "PASS: quiet creation, independent empty bytes, document identity/current encoding/clean undo history",
        flush=True,
    )


def ansi_empty_files(executable, root):
    # Keep a legacy ANSI identity observable when the empty document's scheme is applied.
    settings(executable.parent / "wxnotepad.ini", 1033, "LoadANSIasUTF8=0\nLoadASCIIasUTF8=0\n")
    env = environment(executable, root / "children")
    options = ("-q", "-e", "ANSI")
    page = native_ansi_page()

    def check(app, path, created):
        assert Path(app.state["document_path"]) == path and path.read_bytes() == b"", summary(app.state)
        assert app.state["encoding"] == ("UTF-8" if page == 65001 else f"CP{page}"), summary(app.state)
        status = [text for key, text in app.state.items() if key.startswith("status.") and key.endswith(".text")]
        assert status and any(text.startswith("ANSI (") for text in status) == (created and page != 65001), (
            path,
            status,
        )

    for created in (True, False):
        case = "created" if created else "existing"
        startup = root / f"startup-{case}.txt"
        routed = root / f"routed-{case}.txt"
        if not created:
            startup.touch()
            routed.touch()
        app = start(executable, root / f"startup-{case}", env, arguments=("-n", *options, str(startup)), cwd=root)
        try:
            check(app, startup, created)
            subprocess.run([executable, "-r", *options, str(routed)], cwd=root, env=env, check=True, timeout=10)
            app.send("snapshot")
            check(app, routed, created)
            app.close()
        finally:
            app.stop()


def external_write(target, data):
    subprocess.run(
        [
            sys.executable,
            "-c",
            "import pathlib,sys; pathlib.Path(sys.argv[1]).write_bytes(bytes.fromhex(sys.argv[2]))",
            str(target),
            data.hex(),
        ],
        check=True,
        timeout=5,
    )


def monitoring(executable, root):
    for option, saved, expected in (("-l", 0, 2), ("-l0", 2, 0)):
        config = executable.parent / "wxnotepad.ini"
        settings(config, 1033, f"FileWatchingMode={saved}\nFileWatchingOption=1\n")
        config.write_text(
            config.read_text(encoding="utf-16") + "FileCheckInterval=20\nAutoReloadTimeout=50\n", encoding="utf-16"
        )
        target = root / (option + ".txt")
        original = b"initial file\r\n"
        changed = b"independent writer changed the file\r\n"
        target.write_bytes(original)
        app = start(
            executable,
            root / option,
            environment(executable, root / "children"),
            arguments=(option, str(target)),
            cwd=root,
        )
        try:
            assert app.state["file_watching_mode"] == str(expected), summary(app.state)
            assert app.state["reset_file_watching"] == "1", summary(app.state)
            assert app.state["file_watching_option"] == "1", summary(app.state)
            external_write(target, changed)
            if expected == 2:
                wait_loaded(app, len(changed))
            else:
                time.sleep(0.3)
                app.send("snapshot")
            expected_bytes = changed if expected == 2 else original
            assert app.state["length"] == str(len(expected_bytes)), summary(app.state)
            assert app.state["dirty"] == "0" and app.state["can_undo"] == "0", summary(app.state)
            destination = root / (option + "-observed.txt")
            app.send("save", str(destination))
            assert destination.read_bytes() == expected_bytes and target.read_bytes() == changed
            assert app.state["file_watching_mode"] == "0", "Original override resets monitoring on Save As"
            app.close()
        finally:
            app.stop()
    print(
        "PASS: startup monitoring overrides saved preferences, real external-process writes and Save As reset",
        flush=True,
    )


def routed_creation_failure(executable, root):
    settings(executable.parent / "wxnotepad.ini", 1033, "FileWatchingMode=0\n")
    source = root / "unchanged.txt"
    source.write_bytes(b"unchanged receiver\r\n")
    target = root / "missing parent" / "missing.txt"
    env = environment(executable, root / "children")
    app = start(executable, root / "receiver", env, arguments=("-n", str(source)), cwd=root)
    requester = None
    try:
        before = dict(app.state)
        requester = pending_start(executable, root / "requester", env, ("-r", "-q", "-l", str(target)), root)
        dialogs = Dialogs(root / "dialogs")
        window = dialogs.wait(app.process, "Could not open file", message="Could not create the file.")
        dialogs.answer(app.process, "ok", window=window)
        assert requester.process.wait(timeout=5) == 0, (
            "An acknowledged error is handled once by the existing IPC protocol"
        )
        app.send("snapshot")
        for field in (
            "document_path",
            "length",
            "dirty",
            "encoding",
            "can_undo",
            "file_watching_mode",
            "reset_file_watching",
        ):
            assert app.state[field] == before[field], (field, summary(app.state))
        assert not target.exists() and not target.parent.exists()
        assert source.read_bytes() == b"unchanged receiver\r\n"
        unreadable_target = root / "routed unreadable.txt"
        unreadable_target.write_bytes(b"unreadable target stays unchanged\r\n")
        with unreadable(unreadable_target):
            requester.stop()
            requester = pending_start(
                executable, root / "read-requester", env, ("-r", "-q", "-l", str(unreadable_target)), root
            )
            window = dialogs.wait(app.process, "Could not open file", message="Could not open the file for reading.")
            dialogs.answer(app.process, "ok", window=window)
            assert requester.process.wait(timeout=5) == 0
            app.send("snapshot")
            for field in (
                "document_path",
                "length",
                "dirty",
                "encoding",
                "can_undo",
                "file_watching_mode",
                "reset_file_watching",
            ):
                assert app.state[field] == before[field], (field, summary(app.state))
        assert unreadable_target.read_bytes() == b"unreadable target stays unchanged\r\n"
        app.close()
    finally:
        app.stop()
        if requester:
            requester.stop()
    print("PASS: routed quiet creation failure reports failure and preserves receiver/watch state", flush=True)


def quiet_matrix(executable, root, language):
    config = executable.parent / "wxnotepad.ini"
    prefixes = ("/", "-", "--") if sys.platform == "win32" else ("-", "--")
    for index, prefix in enumerate(prefixes):
        settings(config, LANGUAGES[language], "SaveRecentFiles=65\n")
        target = root / f"quiet-{index} 中文😀.txt"
        env = environment(executable, root / "children", language)
        app = start(
            executable,
            root / f"new-{index}",
            env,
            arguments=("-n", prefix + "Q", "-e", "cp1252", str(target)),
            cwd=root,
        )
        try:
            assert target.read_bytes() == b"" and Path(app.state["document_path"]) == target
            for key, expected in (
                ("length", "0"),
                ("dirty", "0"),
                ("can_undo", "0"),
                ("can_redo", "0"),
                ("encoding", "CP1252"),
            ):
                assert app.state[key] == expected, (key, summary(app.state))
            app.close()
        finally:
            app.stop()
        history = read_settings(config)["Recent Files"]
        assert any(Path(value.strip('"')).name == target.name for value in history.values()), dict(history)
        original = b"caf\xe9\r\n"
        target.write_bytes(original)
        app = start(
            executable,
            root / f"existing-{index}",
            env,
            arguments=("-n", prefix + "q", "-e", "cp1252", str(target)),
            cwd=root,
        )
        try:
            assert app.state["length"] == "7" and app.state["encoding"] == "CP1252", summary(app.state)
            assert app.state["dirty"] == app.state["can_undo"] == "0", summary(app.state)
            app.send("save")
            assert target.read_bytes() == original, "Quiet create must not truncate an existing file"
            app.close()
        finally:
            app.stop()
    print(
        f"PASS: {language} all public quiet prefixes, source encoding, unchanged existing bytes and saved file history",
        flush=True,
    )


def quiet_errors(executable, root, language):
    config = executable.parent / "wxnotepad.ini"
    settings(config, LANGUAGES[language], "FileWatchingMode=0\nSaveRecentFiles=65\n")
    env = environment(executable, root / "children", language)
    dialogs = Dialogs(root / "dialogs")
    missing = root / "absent parent" / "missing.txt"
    app = pending_start(executable, root / "missing-parent", env, ("-q", "-l", str(missing)), root)
    try:
        window = dialogs.wait(app.process, ERROR_TITLES[language], message=CREATE_ERRORS[language])
        dialogs.answer(app.process, "ok", window=window)
        finish_start(app)
        assert app.state["document_path"] == "" and app.state["length"] == "0", summary(app.state)
        assert app.state["dirty"] == app.state["can_undo"] == "0", summary(app.state)
        assert app.state["file_watching_mode"] == app.state["reset_file_watching"] == "0", summary(app.state)
        assert not missing.exists() and not missing.parent.exists()
        app.close()
    finally:
        app.stop()
    target = root / "unreadable.txt"
    original = b"unchanged unreadable\r\n"
    target.write_bytes(original)
    with unreadable(target):
        app = pending_start(executable, root / "unreadable", env, ("-q", "-l", str(target)), root)
        try:
            window = dialogs.wait(app.process, ERROR_TITLES[language], message=READ_ERRORS[language])
            dialogs.answer(app.process, "ok", window=window)
            finish_start(app)
            assert app.state["document_path"] == "" and app.state["dirty"] == "0", summary(app.state)
            assert app.state["file_watching_mode"] == app.state["reset_file_watching"] == "0", summary(app.state)
            app.close()
        finally:
            app.stop()
    assert target.read_bytes() == original
    saved = read_settings(config)
    assert "Recent Files" not in saved, "Failed targets must not enter saved file history"
    directory = root / "directory 中文😀"
    directory.mkdir()
    app = pending_start(executable, root / "directory-target", env, ("-q", "-l", str(directory)), root)
    try:
        title = {"en": "Open file", "zh_CN": "打开文件", "zh_TW": "開啟檔案"}[language]
        chooser = dialogs.wait(app.process, title)
        dialogs.cancel(chooser)
        finish_start(app)
        assert app.state["document_path"] == "" and app.state["dirty"] == "0", summary(app.state)
        assert app.state["file_watching_mode"] == app.state["reset_file_watching"] == "0", summary(app.state)
        assert directory.is_dir() and not list(directory.iterdir())
        app.close()
    finally:
        app.stop()
    print(
        f"PASS: {language} quiet creation/read failures retain real native errors, clean fallback and old watch/history",
        flush=True,
    )


def watch_matrix(executable, root, language):
    cases = [
        (("-l",), 0, 2, 0, 0),
        (("--L",), 1, 2, 1, 1),
        (("-l0",), 2, 0, 2, 0),
        (("--l-",), 1, 0, 3, 1),
        (("-lO",), 2, 0, 0, 0),
        (("-l", "-lo"), 2, 0, 1, 0),
        (("--l0", "-L"), 0, 2, 2, 1),
    ]
    if sys.platform == "win32":
        cases += [(("/L",), 0, 2, 3, 0), (("/l0",), 2, 0, 0, 0), (("/l-",), 2, 0, 1, 0), (("/lO",), 2, 0, 2, 0)]
    for index, (arguments, saved, expected, flags, reset) in enumerate(cases):
        config = executable.parent / "wxnotepad.ini"
        settings(
            config,
            LANGUAGES[language],
            f"FileWatchingMode={saved}\nFileWatchingOption={flags}\nResetFileWatching={reset}\n",
        )
        config.write_text(
            config.read_text(encoding="utf-16") + "FileCheckInterval=20\nAutoReloadTimeout=50\n", encoding="utf-16"
        )
        target = root / f"watch-{index}.txt"
        target.write_bytes(b"before\r\n")
        env = environment(executable, root / "children", language)
        app = start(executable, root / f"watch-app-{index}", env, arguments=("-n", *arguments, str(target)), cwd=root)
        try:
            assert (app.state["file_watching_mode"], app.state["reset_file_watching"]) == (str(expected), "1"), summary(
                app.state
            )
            assert (
                app.state["file_watching_option"],
                app.state["file_check_interval"],
                app.state["auto_reload_timeout"],
            ) == (str(flags), "20", "50"), summary(app.state)
            changed = b"independent changed text\r\n"
            external_write(target, changed)
            if expected == 2:
                wait_loaded(app, len(changed))
            else:
                deadline = time.monotonic() + 0.3
                while time.monotonic() < deadline:
                    time.sleep(0.02)
                    app.send("snapshot")
            expected_bytes = changed if expected == 2 else b"before\r\n"
            assert app.state["length"] == str(len(expected_bytes)), summary(app.state)
            assert app.state["dirty"] == app.state["can_undo"] == "0" and app.state["encoding"] == "UTF-8", summary(
                app.state
            )
            assert Path(app.state["document_path"]) == target
            destination = root / f"watch-saved-{index}.txt"
            app.send("save", str(destination))
            assert destination.read_bytes() == expected_bytes and target.read_bytes() == changed
            app.close()
        finally:
            app.stop()
    print(
        f"PASS: {language} monitor aliases/last option, saved modes/reset and all option bits with actual external writes",
        flush=True,
    )


def watch_persistence(executable, root):
    config = executable.parent / "wxnotepad.ini"
    target = root / "persisted.txt"
    target.write_bytes(b"unchanged persisted document\r\n")
    env = environment(executable, root / "children")
    for save in (False, True):
        settings(config, 1033, "FileWatchingMode=0\nFileWatchingOption=3\n", save=save)
        app = start(executable, root / f"persist-{save}", env, arguments=("-n", "-l", str(target)), cwd=root)
        try:
            assert app.state["file_watching_mode"] == "2" and app.state["reset_file_watching"] == "1"
            app.close()
        finally:
            app.stop()
        saved = read_settings(config)["Settings"]
        assert saved.getint("FileWatchingMode", fallback=2) == (2 if save else 0), dict(saved)
        assert saved.getint("ResetFileWatching", fallback=0) == int(save), dict(saved)
        assert saved.getint("FileWatchingOption") == 3, dict(saved)
        app = start(executable, root / f"restarted-{save}", env, arguments=("-n", str(target)), cwd=root)
        try:
            assert app.state["file_watching_mode"] == "0", summary(app.state)
            assert app.state["reset_file_watching"] == str(int(save)), summary(app.state)
            app.close()
        finally:
            app.stop()
    settings(config, 1033, "FileWatchingMode=0\nFileWatchingOption=3\n")
    app = start(executable, root / "explicit-save", env, arguments=("-n", "-l", str(target)), cwd=root)
    try:
        app.choose(menu_id(app.state, "Save Settings Now"))
        saved = read_settings(config)["Settings"]
        assert saved.getint("FileWatchingMode", fallback=2) == 2 and saved.getint("ResetFileWatching") == 1
        assert saved.getint("SaveSettings") == 0
        app.choose(menu_id(app.state, "Revert"))
        assert app.state["file_watching_mode"] == "2", summary(app.state)
        other = root / "different.txt"
        other.write_bytes(b"another real document\r\n")
        app.send("open", str(other))
        assert app.state["file_watching_mode"] == "0" and app.state["reset_file_watching"] == "1", summary(app.state)
        app.choose(menu_id(app.state, "Save Settings Now"))
        assert read_settings(config)["Settings"].getint("FileWatchingMode") == 0
        app.close()
    finally:
        app.stop()
    assert target.read_bytes() == b"unchanged persisted document\r\n"
    settings(config, 1033, "FileWatchingMode=0\n")
    app = start(executable, root / "reset-new", env, arguments=("-n", "-l", str(target)), cwd=root)
    try:
        app.choose(5002)  # Public stock File/New command.
        assert app.state["document_path"] == "" and app.state["file_watching_mode"] == "0"
        assert app.state["reset_file_watching"] == "1"
        app.close()
    finally:
        app.stop()
    for index, option in enumerate(("-l", "-lo")):
        settings(config, 1033, "FileWatchingMode=1\n")
        app = start(executable, root / f"no-file-{index}", env, arguments=("-n", option), cwd=root)
        try:
            assert app.state["document_path"] == "" and app.state["file_watching_mode"] == "1"
            assert app.state["reset_file_watching"] == "0", "No-file startup has no successful file load to override"
            app.close()
        finally:
            app.stop()
    print(
        "PASS: monitor persistence follows SaveSettings/explicit save, next-process reset, Reload and different Open",
        flush=True,
    )


def wait_loaded(app, length):
    deadline = time.monotonic() + 3
    while app.state["length"] != str(length) and time.monotonic() < deadline:
        time.sleep(0.02)
        app.send("snapshot")
    assert app.state["length"] == str(length), summary(app.state)


def routed_policy(executable, root, language):
    config = executable.parent / "wxnotepad.ini"
    settings(config, LANGUAGES[language], "FileWatchingMode=0\nFileWatchingOption=1\n")
    config.write_text(
        config.read_text(encoding="utf-16") + "FileCheckInterval=20\nAutoReloadTimeout=50\n", encoding="utf-16"
    )
    source = root / "receiver.txt"
    source.write_bytes(b"original receiver\r\n")
    target = root / "created through IPC 中文😀.txt"
    env = environment(executable, root / "children", language)
    app = start(executable, root / "receiver", env, arguments=("-n", str(source)), cwd=root)
    peers = []
    dialogs = Dialogs(root / "dialogs")
    try:
        request = pending_start(
            executable,
            root / "create-request",
            env,
            ("-r", "-q", "-l", "-t", "CREATED", "-e", "cp1252", str(target)),
            root,
        )
        peers.append(request)
        assert request.process.wait(timeout=5) == 0
        app.send("snapshot")
        assert Path(app.state["document_path"]) == target and target.read_bytes() == b""
        expected_title = {"en": '"CREATED"', "zh_CN": "“CREATED”", "zh_TW": "「CREATED」"}[language]
        assert app.state["title"] == expected_title + " - wxnotepad", summary(app.state)
        assert app.state["encoding"] == "CP1252" and app.state["dirty"] == app.state["can_undo"] == "0"
        assert app.state["file_watching_mode"] == "2" and app.state["reset_file_watching"] == "1"
        external_write(target, b"actually monitored IPC file\r\n")
        wait_loaded(app, len(b"actually monitored IPC file\r\n"))
        for index, arguments in enumerate((("-rs", "-lo", str(target)), ("-r", "-lo"))):
            request = pending_start(executable, root / f"activation-{index}", env, arguments, root)
            peers.append(request)
            assert request.process.wait(timeout=5) == 0
            app.send("snapshot")
            assert app.state["file_watching_mode"] == "2", "Activation-only requests must retain current monitoring"
        missing = root / "later missing.txt"
        request = pending_start(executable, root / "later-request", env, ("-r", "-lo", str(missing)), root)
        peers.append(request)
        title = {"en": "Create file?", "zh_CN": "创建文件？", "zh_TW": "建立檔案？"}[language]
        window = dialogs.wait(app.process, title, message=missing.name)
        dialogs.answer(app.process, "no", window=window)
        assert request.process.wait(timeout=5) == 0
        app.send("snapshot")
        assert not missing.exists() and Path(app.state["document_path"]) == target
        assert app.state["file_watching_mode"] == "2", "Quiet-create and monitoring must not leak into a later request"
        request = pending_start(executable, root / "same-reload", env, ("-r", "-lo", str(target)), root)
        peers.append(request)
        assert request.process.wait(timeout=5) == 0
        app.send("snapshot")
        assert app.state["file_watching_mode"] == "0"
        app.close()
    finally:
        app.stop()
        for peer in peers:
            peer.stop()
    assert source.read_bytes() == b"original receiver\r\n"
    print(
        f"PASS: {language} IPC quiet creation/actual monitoring, same-file and fileless activation, request-scoped flags",
        flush=True,
    )


def multifile_policy(executable, root, language):
    for enabled in (False, True):
        settings(
            executable.parent / "wxnotepad.ini",
            LANGUAGES[language],
            f"FileWatchingMode={0 if enabled else 2}\nFileWatchingOption=1\n",
        )
        config = executable.parent / "wxnotepad.ini"
        config.write_text(
            config.read_text(encoding="utf-16") + "FileCheckInterval=20\nAutoReloadTimeout=50\n", encoding="utf-16"
        )
        targets = [root / f"multi-{enabled}-{index} 中文😀.txt" for index in range(2)]
        arguments = ["-rs", "-q", "-l" if enabled else "-lo", "-e", "cp1252", "+", *(str(target) for target in targets)]
        with launch_list(executable, root / f"list-{enabled}", root, arguments, 2, language) as apps:
            assert {Path(app.state["document_path"]) for app in apps} == set(targets)
            for index, app in enumerate(apps):
                target = Path(app.state["document_path"])
                assert target.read_bytes() == b"" and app.state["encoding"] == "CP1252"
                assert app.state["dirty"] == app.state["can_undo"] == "0"
                assert app.state["file_watching_mode"] == ("2" if enabled else "0")
                assert app.state["reset_file_watching"] == "1"
                changed = f"independent child {index}\r\n".encode("ascii")
                external_write(target, changed)
                if enabled:
                    wait_loaded(app, len(changed))
                else:
                    time.sleep(0.3)
                    app.send("snapshot")
                    assert app.state["length"] == "0"
                destination = root / f"multi-saved-{enabled}-{index}.txt"
                app.send("save", str(destination))
                assert destination.read_bytes() == (changed if enabled else b"") and target.read_bytes() == changed
    print(
        f"PASS: {language} independent multi-file children inherit quiet creation, source encoding and both real watch modes",
        flush=True,
    )


def routed_decisions(executable, root):
    env = environment(executable, root / "children")
    dialogs = Dialogs(root / "dialogs")
    for choice in ("yes", "no", "cancel"):
        settings(executable.parent / "wxnotepad.ini", 1033, "FileWatchingMode=0\n")
        source = root / f"dirty-{choice}.txt"
        source.write_bytes(b"first\r\nsecond\r\n")
        target = root / f"quiet-{choice}.txt"
        app = start(executable, root / f"dirty-app-{choice}", env, arguments=("-n", str(source)), cwd=root)
        request = None
        try:
            native_edit(app.process, app.state)
            app.state = wait_state(
                app.folder, app.process, lambda state: state["dirty"] == "1" and state["length"] == "16"
            )
            before = dict(app.state)
            request = pending_start(
                executable, root / f"dirty-request-{choice}", env, ("-r", "-q", "-l", "-g", "2,1", str(target)), root
            )
            window = dialogs.wait(app.process, "Save changes?", message="before opening another file?")
            dialogs.answer(app.process, choice, window=window)
            assert request.process.wait(timeout=5) == 0
            app.send("snapshot")
            if choice == "cancel":
                for field in (
                    "document_path",
                    "length",
                    "dirty",
                    "encoding",
                    "can_undo",
                    "file_watching_mode",
                    "reset_file_watching",
                ):
                    assert app.state[field] == before[field], (field, summary(app.state))
                assert not target.exists() and app.state["caret_position"] == "8", summary(app.state)
                app.choose(menu_id(app.state, "Undo"))
            else:
                assert target.read_bytes() == b"" and Path(app.state["document_path"]) == target
                assert app.state["file_watching_mode"] == "2" and app.state["reset_file_watching"] == "1"
            assert source.read_bytes() == (b"Xfirst\r\nsecond\r\n" if choice == "yes" else b"first\r\nsecond\r\n")
            app.close()
        finally:
            app.stop()
            if request:
                request.stop()
    for choice in ("yes", "no"):
        settings(executable.parent / "wxnotepad.ini", 1033, "FileWatchingMode=0\n")
        target = root / f"modal-{choice}.txt"
        app = start(executable, root / f"modal-app-{choice}", env, arguments=("-n",), cwd=root)
        request = None
        try:
            goto = next(identity for identity, item in menus(app.state).items() if item["label"].endswith("\tCtrl+G"))
            app.begin("menu", str(goto))
            modal = dialogs.wait(app.process, "Go To Line")
            request = pending_start(
                executable, root / f"modal-request-{choice}", env, ("-r", "-q", "-l", str(target)), root
            )
            prompt = dialogs.wait(request.process, "wxnotepad", message="busy or has an active dialog box")
            dialogs.answer(request.process, choice, window=prompt)
            if choice == "yes":
                finish_start(request)
                assert target.read_bytes() == b"" and Path(request.state["document_path"]) == target
                assert request.state["file_watching_mode"] == "2" and request.state["reset_file_watching"] == "1"
                request.close()
            else:
                assert request.process.wait(timeout=5) == 0 and not target.exists()
            if sys.platform == "win32":
                # Record the actual wxDialog button identity for cancellation
                # diagnostics; native file choosers use a different ID.
                dialogs.user.GetDlgCtrlID.argtypes = [ctypes.c_void_p]
                dialogs.user.GetDlgCtrlID.restype = ctypes.c_int
                identities = [
                    dialogs.user.GetDlgCtrlID(child)
                    for child in dialogs.children(modal)
                    if dialogs.title(child).replace("&", "") == "Cancel"
                ]
                print(f"Native Go To Cancel button IDs: {identities}", flush=True)
            dialogs.click(modal, "Cancel")
            app.finish()
            assert app.state["document_path"] == "" and app.state["file_watching_mode"] == "0"
            app.close()
        finally:
            app.stop()
            if request:
                request.stop()
    print(
        "PASS: quiet/monitor forwarding respects dirty Save/Discard/Cancel, original post-cancel goto and modal Yes/No",
        flush=True,
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", type=Path, required=True)
    parser.add_argument(
        "--scenario",
        choices=(
            "quiet",
            "ansi-empty",
            "quiet-matrix",
            "quiet-errors",
            "watch",
            "watch-matrix",
            "watch-persistence",
            "route-error",
            "routing",
            "multifile",
            "decisions",
        ),
        default="quiet",
    )
    parser.add_argument("--language", choices=LANGUAGES, default="en")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="wxnotepad-file-policy-") as name:
        root = Path(name).resolve(strict=True)
        executable = bundle_application(args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle")
        if args.scenario in ("quiet-matrix", "quiet-errors", "watch-matrix", "routing", "multifile"):
            {
                "quiet-matrix": quiet_matrix,
                "quiet-errors": quiet_errors,
                "watch-matrix": watch_matrix,
                "routing": routed_policy,
                "multifile": multifile_policy,
            }[args.scenario](executable, root, args.language)
        else:
            {
                "quiet": quiet_create,
                "ansi-empty": ansi_empty_files,
                "watch": monitoring,
                "watch-persistence": watch_persistence,
                "route-error": routed_creation_failure,
                "decisions": routed_decisions,
            }[args.scenario](executable, root)


if __name__ == "__main__":
    main()
