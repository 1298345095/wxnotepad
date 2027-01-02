"""One-shot clipboard startup through real packaged editors and a native publisher."""

import argparse
import ctypes
import json
import shutil
import subprocess
import sys
import tempfile
import time
from contextlib import contextmanager
from pathlib import Path

from localization_native import Dialogs
from resource_process import native_edit, wait_state
from startup_multifile_process import launch_list
from startup_options_process import finish_start, pending_start, summary, unreadable
from support.app_package import bundle_application, environment, menu_id, menus, settings
from support.observed_app import Child, Process, wait_child
from support.package_processes import package_pids

PEER_TIMEOUT_SECONDS = 5
MAXIMUM_STARTUP_FILES = 32


@contextmanager
def publisher(executable, folder):
    folder.mkdir()
    if sys.platform == "win32":
        grant_foreground = ctypes.WinDLL("user32", use_last_error=True).AllowSetForegroundWindow
        grant_foreground.argtypes = [ctypes.c_ulong]
    with (folder / "peer.log").open("wb") as log:
        peer = subprocess.Popen([str(executable), str(folder)], stdout=log, stderr=log)

        def request(command, text=None):
            if command == "utility-offer":
                command = "startup-offer"
            if text is not None:
                (folder / "offer.txt").write_bytes(text.encode("utf-8"))
            (folder / "response").unlink(missing_ok=True)
            pending = folder / "request.tmp"
            pending.write_text(command, encoding="utf-8")
            if sys.platform == "win32" and command not in ("ready", "quit", "hold", "release"):
                # The editor may have taken focus since the preceding offer.
                # Grant only this publisher permission to request activation.
                # The peer still verifies its foreground window and text focus.
                assert peer.poll() is None, ("Native publisher exited before request", peer.returncode)
                if not grant_foreground(peer.pid):
                    print(
                        f"Publisher foreground grant failed for {peer.pid}: {ctypes.get_last_error()}", file=sys.stderr
                    )
            pending.replace(folder / "request")
            deadline = time.monotonic() + PEER_TIMEOUT_SECONDS
            while time.monotonic() < deadline:
                try:
                    response = (folder / "response").read_text(encoding="utf-8")
                except FileNotFoundError, PermissionError:
                    assert peer.poll() is None, ("Native publisher exited before response", peer.returncode)
                    time.sleep(0.01)
                    continue
                expected = {"quit": "bye", "hold": "held", "release": "released"}.get(command, "ready")
                assert response == expected, response
                return
            raise AssertionError("Native publisher did not complete " + command)

        try:
            request("ready")
            yield request
            request("quit")
            assert peer.wait(timeout=PEER_TIMEOUT_SECONDS) == 0
        finally:
            if peer.poll() is None:
                peer.terminate()
                peer.wait(timeout=PEER_TIMEOUT_SECONDS)


def startup(executable, peer, root):
    settings(executable.parent / "wxnotepad.ini", 1033, "AutoIndent=1\nDefaultEncoding=3\n")
    with publisher(peer, root / "publisher") as offer:
        offer("utility-offer", "中文😀\nsecond")
        app = Process(executable, root / "empty", environment(executable, root / "children"), arguments=("-c",))
        try:
            expected = "中文😀\r\nsecond\r\n".encode()
            assert app.state["length"] == str(len(expected)), app.state
            assert (app.state["dirty"], app.state["can_undo"], app.state["can_redo"]) == ("1", "1", "0")
            app.choose(menu_id(app.state, "Undo"))
            assert (app.state["length"], app.state["dirty"], app.state["can_undo"], app.state["can_redo"]) == (
                "0",
                "0",
                "0",
                "1",
            ), app.state
            app.choose(menu_id(app.state, "Redo"))
            target = root / "saved.txt"
            app.send("save", str(target))
            assert target.read_bytes() == expected
            app.close()
        finally:
            app.stop()
    print("PASS: real -c imports Unicode once with original trailing newline and one Undo/Redo group")


def shortcut(app, keys):
    identity = next(identity for identity, item in menus(app.state).items() if item["label"].endswith("\t" + keys))
    app.choose(identity)


def retain_import_length_failure(app, destination, original, expected, error):
    report = destination.with_name(destination.stem + "-length-failure.json")
    captured = destination.with_name(destination.stem + "-length-failure.bin")
    details = {
        "failed_state": dict(app.state),
        "original_hex": original.hex(),
        "expected_hex": expected.hex(),
        "original_failure": repr(error),
        "capture_method": "Save As after the original length assertion failed; pre-capture state is frozen above",
    }
    try:
        report.write_text(json.dumps(details, indent=2) + "\n", encoding="utf-8")
        app.send("save", str(captured))
        details["saved_hex"] = captured.read_bytes().hex()
        details["state_after_capture"] = dict(app.state)
    except Exception as capture_error:
        details["capture_error"] = repr(capture_error)
        error.add_note(f"Clipboard import length capture: {capture_error!r}")
    try:
        report.write_text(json.dumps(details, indent=2) + "\n", encoding="utf-8")
        error.add_note(f"Clipboard import length failure evidence: {report}")
    except Exception as capture_error:
        error.add_note(f"Clipboard import length report: {capture_error!r}")


def saved_history(app, destination, original, expected, caret=None):
    try:
        assert app.state["length"] == str(len(expected)), summary(app.state)
    except AssertionError as error:
        retain_import_length_failure(app, destination, original, expected, error)
        raise
    assert (app.state["dirty"], app.state["can_undo"], app.state["can_redo"]) == ("1", "1", "0"), summary(app.state)
    assert app.state["auto_indent"] == "1", summary(app.state)
    if caret is not None:
        assert (app.state["caret_position"], app.state["selection_start"], app.state["selection_end"]) == (
            str(caret),
        ) * 3
    shortcut(app, "Ctrl+Z")
    assert (app.state["length"], app.state["dirty"], app.state["can_undo"], app.state["can_redo"]) == (
        str(len(original)),
        "0",
        "0",
        "1",
    ), summary(app.state)
    assert (app.state["caret_position"], app.state["selection_start"], app.state["selection_end"]) == (
        str(len(original)),
    ) * 3, summary(app.state)
    shortcut(app, "Ctrl+Y")
    assert (app.state["caret_position"], app.state["selection_start"], app.state["selection_end"]) == (
        str(len(expected)),
    ) * 3, summary(app.state)
    app.send("save", str(destination))
    assert destination.read_bytes() == expected
    shortcut(app, "Ctrl+Z")
    app.send("save")
    assert destination.read_bytes() == original
    shortcut(app, "Ctrl+Y")
    app.send("save")
    assert destination.read_bytes() == expected


def files(executable, peer, root):
    settings(executable.parent / "wxnotepad.ini", 1033, "AutoIndent=1\nDefaultEncoding=3\n")
    prefixes = ("/", "-", "--") if sys.platform == "win32" else ("-", "--")
    # Literal UTF-8 results from the pinned original native observations.
    samples = (
        ("indented", b"  alpha", "中文😀\nsecond", "  alpha\r\n中文😀\r\nsecond\r\n".encode(), (), 29),
        ("trailing", b"alpha\r\n", "x", b"alpha\r\n\r\nx\r\n", (), 12),
        ("empty-text", b"alpha", "", b"alpha\r\n\r\n", (), 9),
        ("empty-file", b"", "x", b"x\r\n", (), 3),
        ("jump", b"alpha\r\nsecond", "x", b"alpha\r\nsecond\r\nx\r\n", ("-g", "3,1"), 15),
    )
    with publisher(peer, root / "publisher") as offer:
        for index, (label, original, text, expected, arguments, caret) in enumerate(samples):
            target = root / (label + " 中文.txt")
            target.write_bytes(original)
            offer("utility-offer", text)
            app = Process(
                executable,
                root / label,
                environment(executable, root / "children"),
                arguments=(prefixes[index % len(prefixes)] + "C", "-c", *arguments, str(target)),
                cwd=root,
            )
            try:
                assert Path(app.state["document_path"]) == target
                saved_history(app, root / (label + "-saved.txt"), original, expected, caret)
                assert target.read_bytes() == original
                offer("utility-offer", "later clipboard must not be captured")
                app.send("snapshot")
                assert app.state["length"] == str(len(expected)) and app.state["dirty"] == "0", summary(app.state)
                app.close()
            finally:
                app.stop()
        for label, command, text, options in (
            ("no-formats", "utility-empty", None, ()),
            ("nontext", "nontext", None, ()),
            ("readonly", "utility-offer", "x", ("-ro",)),
            ("disk-readonly", "utility-offer", "x", ()),
        ):
            target = root / (label + ".txt")
            target.write_bytes(b"alpha")
            permissions = target.stat().st_mode
            if label == "disk-readonly":
                target.chmod(permissions & ~0o222)
            protected_permissions = target.stat().st_mode
            offer(command, text)
            app = Process(
                executable,
                root / label,
                environment(executable, root / "children"),
                arguments=("-c", *options, str(target)),
                cwd=root,
            )
            try:
                assert (
                    app.state["length"],
                    app.state["dirty"],
                    app.state["can_undo"],
                    app.state["caret_position"],
                ) == ("5", "0", "0", "0"), summary(app.state)
                if options or label == "disk-readonly":
                    assert app.state["read_only"] == "1"
                    app.choose(menu_id(app.state, "Read Only Mode"))
                destination = root / (label + "-saved.txt")
                app.send("save", str(destination))
                assert destination.read_bytes() == b"alpha" and target.read_bytes() == b"alpha"
                assert target.stat().st_mode == protected_permissions
                app.close()
            finally:
                app.stop()
                if label == "disk-readonly":
                    target.chmod(permissions)
    print(
        "PASS: original file/newline/indent/empty/Unicode/prefix/jump/history behavior, no-text/read-only and no listener"
    )


def ordering(executable, peer, root):
    settings(executable.parent / "wxnotepad.ini", 1033, "AutoIndent=1\nDefaultEncoding=3\n")
    target = root / "target.txt"
    target.write_bytes(b"alpha")
    with publisher(peer, root / "publisher") as offer:
        offer("utility-offer", "x")
        app = Process(
            executable,
            root / "format",
            environment(executable, root / "children"),
            arguments=("-lf", "-c", str(target)),
            cwd=root,
        )
        try:
            assert app.state["eol_mode"] == "2" and app.state["length"] == "8", summary(app.state)
            shortcut(app, "Ctrl+Z")
            assert app.state["length"] == "10" and app.state["dirty"] == "1" and app.state["can_undo"] == "1"
            shortcut(app, "Ctrl+Z")
            assert app.state["length"] == "5" and app.state["dirty"] == "0" and app.state["can_undo"] == "0"
            shortcut(app, "Ctrl+Y")
            shortcut(app, "Ctrl+Y")
            destination = root / "lf-saved.txt"
            app.send("save", str(destination))
            assert destination.read_bytes() == b"alpha\nx\n" and target.read_bytes() == b"alpha"
            app.close()
        finally:
            app.stop()
        offer("utility-offer", "中文😀\nsecond")
        app = Process(
            executable,
            root / "search",
            environment(executable, root / "children"),
            arguments=("-m", "second", "-c"),
            cwd=root,
        )
        try:
            assert (app.state["length"], app.state["selection_start"], app.state["selection_end"]) == ("20", "12", "18")
            destination = root / "search-saved.txt"
            app.send("save", str(destination))
            assert destination.read_bytes() == "中文😀\r\nsecond\r\n".encode()
            app.close()
        finally:
            app.stop()
    print("PASS: clipboard import precedes separate EOL conversion undo action and startup search")


def routing(executable, peer, root):
    settings(executable.parent / "wxnotepad.ini", 1033, "AutoIndent=1\nDefaultEncoding=3\n")
    target = root / "target.txt"
    target.write_bytes(b"alpha")
    env = environment(executable, root / "children")
    with publisher(peer, root / "publisher") as offer:
        offer("utility-offer", "once")
        existing = Process(executable, root / "existing", env, arguments=("-n", str(target)), cwd=root)
        try:
            native_edit(existing.process, existing.state)
            existing.state = wait_state(existing.folder, existing.process, lambda state: state["dirty"] == "1")
            existing.send("snapshot")
            before = dict(existing.state)
            fields = (
                "length",
                "document_path",
                "dirty",
                "can_undo",
                "can_redo",
                "caret_position",
                "selection_start",
                "selection_end",
            )
            for index, arguments in enumerate(
                (("-r", str(target)), ("-rs", str(target)), ("-ns", str(target)), ("-r",))
            ):
                app = Process(executable, root / f"incoming-{index}", env, arguments=("-c", *arguments), cwd=root)
                try:
                    assert app.process.pid != existing.process.pid
                    expected = b"alpha\r\nonce\r\n" if len(arguments) > 1 else b"once\r\n"
                    destination = root / f"new-{index}.txt"
                    app.send("save", str(destination))
                    assert destination.read_bytes() == expected
                    app.close()
                finally:
                    app.stop()
                existing.send("snapshot")
                assert all(existing.state[key] == before[key] for key in fields), summary(existing.state)
                assert target.read_bytes() == b"alpha"
            shortcut(existing, "Ctrl+Z")
            assert existing.state["dirty"] == "0"
            existing.close()
        finally:
            existing.stop()
    print("PASS: /c always owns its process for reuse/SFI/fileless requests; dirty existing document remains unchanged")


def dispatch(executable, peer, root):
    dialogs = Dialogs(root / "dialogs")
    backend = ""
    with publisher(peer, root / "publisher") as offer:
        for code, language in (("en", 1033), ("zh_CN", 2052), ("zh_TW", 1028)):
            before = settings(executable.parent / "wxnotepad.ini", language, "AutoIndent=1\nDefaultEncoding=3\n")
            targets = [root / f"{code}-{index}.txt" for index in range(2)]
            targets[0].write_bytes(b"first")
            targets[1].write_bytes(b"second")
            offer("utility-offer", "once")
            with launch_list(
                executable,
                root / code,
                root,
                ["-rs", "-c", "+", *(str(target) for target in targets)],
                2,
                language=code,
            ) as apps:
                backend = apps[0].state["backend"]
                assert {Path(app.state["document_path"]) for app in apps} == set(targets)
                for app in apps:
                    target = Path(app.state["document_path"])
                    original = b"first" if target == targets[0] else b"second"
                    saved_history(
                        app,
                        root / (target.stem + "-saved.txt"),
                        original,
                        b"first\r\nonce\r\n" if target == targets[0] else b"second\r\nonce\r\n",
                    )
            assert [target.read_bytes() for target in targets] == [b"first", b"second"]
            assert (executable.parent / "wxnotepad.ini").read_bytes() == before
            title, fragment = {
                "en": (
                    "Command Line Help",
                    "-c  Import clipboard text once after opening the optional file, in a new window.",
                ),
                "zh_CN": ("命令行帮助", "-c  打开可选文件后，在新窗口中一次性导入剪贴板文字。"),
                "zh_TW": ("命令列說明", "-c  開啟選用檔案後，在新視窗中一次匯入剪貼簿文字。"),
            }[code]
            with (root / (code + "-help.log")).open("wb") as log:
                process = subprocess.Popen(
                    [str(executable), "-?"],
                    cwd=root,
                    env=environment(executable, root / "children", code),
                    stdout=log,
                    stderr=log,
                )
                try:
                    window = dialogs.wait(process, title, message=fragment)
                    assert fragment in "\n".join(dialogs.texts(window))
                    dialogs.answer(process, "ok", window=window)
                    assert process.wait(timeout=10) == 0
                finally:
                    if process.poll() is None:
                        process.terminate()
                        process.wait(timeout=10)
            # Empty text is a real successful offer, distinct from the missing
            # payload caused by revoking a sibling's native clipboard offer.
            offer("utility-offer", "")
            with launch_list(
                executable,
                root / (code + "-empty"),
                root,
                ["-rs", "-c", "+", *(str(target) for target in targets)],
                2,
                language=code,
            ) as apps:
                assert {Path(app.state["document_path"]) for app in apps} == set(targets)
                for app in apps:
                    target = Path(app.state["document_path"])
                    original = b"first" if target == targets[0] else b"second"
                    saved_history(app, root / (target.stem + "-empty-saved.txt"), original, original + b"\r\n\r\n")
            assert [target.read_bytes() for target in targets] == [b"first", b"second"]
            assert (executable.parent / "wxnotepad.ini").read_bytes() == before
    print(
        "PASS: two-file parent exits, independent children import exactly once and preserve history/config in three locales"
    )
    deferred_dispatch(executable, peer, root / "deferred")
    if backend == "GdkWaylandDisplay":
        maximum_dispatch(executable, peer, root / "maximum")


def maximum_dispatch(executable, peer, root):
    root.mkdir()
    settings(executable.parent / "wxnotepad.ini", 1033, "AutoIndent=1\nDefaultEncoding=3\n")
    targets = [root / f"source-{index}.txt" for index in range(MAXIMUM_STARTUP_FILES)]
    for target in targets:
        target.write_bytes(b"second")
    with publisher(peer, root / "publisher") as offer:
        offer("utility-offer", "once")
        with launch_list(
            executable, root / "launch", root, ["-c", "+", *map(str, targets)], MAXIMUM_STARTUP_FILES
        ) as apps:
            assert {Path(app.state["document_path"]) for app in apps} == set(targets)
            for app in apps:
                destination = root / f"saved-{app.process.pid}.txt"
                saved_history(app, destination, b"second", b"second\r\nonce\r\n")
        assert all(target.read_bytes() == b"second" for target in targets)
    print("PASS: maximum32-file dispatcher exits within5seconds; every independent child imports once with history")


def deferred_dispatch(executable, peer, root):
    root.mkdir()
    settings(executable.parent / "wxnotepad.ini", 1033, "AutoIndent=1\nDefaultEncoding=3\n")
    missing = root / "missing.txt"
    target = root / "second.txt"
    target.write_bytes(b"second")
    observed = root / "children"
    observed.mkdir()
    dialogs = Dialogs(root / "dialogs")
    apps = []
    with publisher(peer, root / "publisher") as offer:
        offer("utility-offer", "once")
        parent = pending_start(
            executable,
            root / "parent",
            environment(executable, observed),
            ("-c", "+", str(missing), str(target)),
            root,
        )
        try:
            assert parent.process.wait(timeout=5) == 0, "A pending child dialog does not retain the dispatcher"
            sibling = wait_child(observed)
            apps.append(sibling)
            assert Path(sibling.state["document_path"]) == target
            pending = package_pids(executable) - {sibling.process.pid}
            assert len(pending) == 1, pending
            blocked = Child(pending.pop())
            window = dialogs.wait(blocked, "Create file?", message=missing.name)
            saved_history(sibling, root / "second-saved.txt", b"second", b"second\r\nonce\r\n")
            assert not missing.exists() and target.read_bytes() == b"second"
            dialogs.answer(blocked, "no", window=window)
            first = Process.attach(observed / str(blocked.pid), blocked, lambda state: state["shown"] == "1")
            apps.append(first)
            saved_history(first, root / "first-saved.txt", b"", b"once\r\n")
            assert len(list(observed.iterdir())) == 2
            assert not missing.exists() and target.read_bytes() == b"second"
            for app in apps:
                app.close()
        finally:
            for app in apps:
                app.stop()
            for pid in package_pids(executable) - {parent.process.pid}:
                child = Child(pid)
                child.terminate()
                child.wait(timeout=5)
            parent.stop()
    print("PASS: unanswered native dialog permits sibling import and parent exit; answering resumes one real import")


def loads(executable, peer, root):
    dialogs = Dialogs(root / "dialogs")
    with publisher(peer, root / "publisher") as offer:
        for code, language, create, failure, cannot_read in (
            ("en", 1033, "Create file?", "Could not open file", "Could not open the file for reading."),
            ("zh_CN", 2052, "创建文件？", "无法打开文件", "无法打开文件以读取。"),
            ("zh_TW", 1028, "建立檔案？", "無法開啟檔案", "無法開啟檔案進行讀取。"),
        ):
            settings(executable.parent / "wxnotepad.ini", language, "DefaultEncoding=3\n")
            offer("utility-offer", "once")
            for choice in ("yes", "no", "cancel"):
                target = root / f"{code}-{choice}.txt"
                app = pending_start(
                    executable,
                    root / f"{code}-{choice}",
                    environment(executable, root / "children", code),
                    ("-c", str(target)),
                    root,
                )
                try:
                    window = dialogs.wait(app.process, create, message=target.name)
                    dialogs.answer(app.process, choice, window=window)
                    if choice == "cancel":
                        assert app.process.wait(timeout=10) == 0
                        assert not (app.folder / "state").exists() and not target.exists()
                    else:
                        finish_start(app)
                        assert app.state["document_path"] == (str(target) if choice == "yes" else "")
                        destination = root / f"{code}-{choice}-saved.txt"
                        saved_history(app, destination, b"", b"once\r\n", 6)
                        if choice == "yes":
                            assert target.read_bytes() == b""
                        else:
                            assert not target.exists()
                        app.close()
                finally:
                    app.stop()
            target = root / (code + "-unreadable.txt")
            target.write_bytes(b"original bytes")
            with unreadable(target):
                app = pending_start(
                    executable,
                    root / f"{code}-failed",
                    environment(executable, root / "children", code),
                    ("-c", str(target)),
                    root,
                )
                try:
                    window = dialogs.wait(app.process, failure, message=cannot_read)
                    dialogs.answer(app.process, "ok", window=window)
                    finish_start(app)
                    assert (
                        app.state["length"],
                        app.state["document_path"],
                        app.state["dirty"],
                        app.state["can_undo"],
                    ) == ("0", "", "0", "0"), summary(app.state)
                    app.close()
                finally:
                    app.stop()
            assert target.read_bytes() == b"original bytes"
    print(
        "PASS: approved missing Yes/No imports, Cancel exits and failed target load retains clean blank without import"
    )


def busy(executable, peer, root):
    dialogs = Dialogs(root / "dialogs")
    target = root / "existing.txt"
    target.write_bytes(b"alpha")
    with publisher(peer, root / "publisher") as offer:
        for code, language, title, message in (
            ("en", 1033, "Clipboard Error", "Could not read clipboard text. The document was not changed."),
            ("zh_CN", 2052, "剪贴板错误", "无法读取剪贴板文字。文档未更改。"),
            ("zh_TW", 1028, "剪貼簿錯誤", "無法讀取剪貼簿文字。文件未變更。"),
        ):
            settings(executable.parent / "wxnotepad.ini", language)
            offer("utility-offer", "once")
            offer("hold")
            app = pending_start(
                executable, root / code, environment(executable, root / "children", code), ("-c", str(target)), root
            )
            try:
                window = dialogs.wait(app.process, title, message=message)
                assert message in "\n".join(dialogs.texts(window))
                assert not (app.folder / "state").exists(), "Failed native read must not publish successful startup"
                offer("release")
                dialogs.answer(app.process, "ok", window=window)
                assert app.process.wait(timeout=10) != 0
                assert not (app.folder / "state").exists()
                assert target.read_bytes() == b"alpha"
            finally:
                app.stop()
    print("PASS: native text offer/read failure reports a localized error without successful import or readiness")


def tray(executable, peer, root):
    from minimize_to_tray_process import native_publication
    from start_in_tray_process import native_hidden

    before = settings(executable.parent / "wxnotepad.ini", 1033, "MinimizeToTray=0\nDefaultEncoding=3\n")
    target = root / "target.txt"
    original = b"alpha\r\nsecond"
    target.write_bytes(original)
    env = environment(executable, root / "children")
    with publisher(peer, root / "publisher") as offer:
        for index, options in enumerate((("-c", "-i"), ("-i", "-c"))):
            offer("utility-offer", "once")
            app = pending_start(
                executable,
                root / f"tray-{index}",
                env,
                (*options, "-utf16", "-lf", "-g", "3,1", "-m", "once", str(target)),
                root,
            )
            requester = None
            try:
                app.state = wait_state(app.folder, app.process, lambda state: state["shown"] == "0")
                assert native_publication(app), "Combined clipboard startup publishes a real restoration entry"
                native_hidden(app)
                assert (app.state["length"], app.state["encoding"], app.state["bom"], app.state["eol_mode"]) == (
                    "18",
                    "UTF-16LE",
                    "1",
                    "2",
                ), summary(app.state)
                assert (app.state["selection_start"], app.state["selection_end"]) == ("13", "17"), summary(app.state)
                requester = pending_start(executable, root / f"restore-{index}", env, ("-r",), root)
                assert requester.process.wait(timeout=5) == 0
                app.state = wait_state(app.folder, app.process, lambda state: state["shown"] == "1")
                app.send("snapshot")
                assert not native_publication(app)
                shortcut(app, "Ctrl+Z")
                assert app.state["length"] == "21" and app.state["can_undo"] == "1"
                shortcut(app, "Ctrl+Z")
                assert app.state["length"] == "13" and app.state["dirty"] == "0" and app.state["can_undo"] == "0"
                shortcut(app, "Ctrl+Y")
                shortcut(app, "Ctrl+Y")
                destination = root / f"saved-{index}.txt"
                app.send("save", str(destination))
                assert destination.read_bytes() == b"\xff\xfe" + "alpha\nsecond\nonce\n".encode("utf-16-le")
                assert target.read_bytes() == original
                app.close()
            finally:
                app.stop()
                if requester:
                    requester.stop()
    assert (executable.parent / "wxnotepad.ini").read_bytes() == before
    print("PASS: /c+i in both orders imports, jumps, converts and searches before native tray hide/restoration")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("peer", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument(
        "--scenario",
        choices=("startup", "files", "ordering", "routing", "dispatch", "loads", "busy", "tray"),
        default="startup",
    )
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="wxnotepad-startup-clipboard-") as name:
        root = Path(name).resolve()
        executable = bundle_application(args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle")
        evidence = args.cmake_dir / "Testing/Temporary/startup-clipboard" / f"{args.scenario}-{time.time_ns()}"
        try:
            {
                "startup": startup,
                "files": files,
                "ordering": ordering,
                "routing": routing,
                "dispatch": dispatch,
                "loads": loads,
                "busy": busy,
                "tray": tray,
            }[args.scenario](executable, args.peer.resolve(), root)
        finally:
            shutil.copytree(root, evidence, ignore=shutil.ignore_patterns("bundle"))
            shutil.copy2(executable.parent / "wxnotepad.ini", evidence / "wxnotepad.ini")
            print(f"Retained owned clipboard startup evidence: {evidence}", flush=True)


if __name__ == "__main__":
    main()
