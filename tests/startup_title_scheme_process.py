"""Original title excerpts and quick schemes through real executable processes."""

import argparse
import json
import shutil
import sys
import tempfile
import time
from pathlib import Path
from types import SimpleNamespace

from current_file_window_process import native_alt_zero
from localization_native import Dialogs
from resource_process import native_edit, wait_state
from startup_csv_process import snapshot_styled_caret
from startup_multifile_process import launch_list
from startup_options_process import pending_start
from support.app_package import bundle_application, environment, menu_id, menus, settings
from support.observed_app import Process, wait_child

NATIVE_OBSERVATION_TIMEOUT_SECONDS = 15  # Existing shown-application observation budget.


def settled_snapshot(app, label, deadline):
    (app.folder / (label + "-before.json")).write_text(json.dumps(app.state, ensure_ascii=False), encoding="utf-8")
    app.begin("snapshot")
    app.state = wait_state(
        app.folder,
        app.process,
        lambda state: state["sequence"] == str(app.sequence),
        timeout=max(0, deadline - time.monotonic()),
    )
    assert app.state["result"] == "ok", app.state["result"]
    (app.folder / (label + "-settled.json")).write_text(json.dumps(app.state, ensure_ascii=False), encoding="utf-8")


def startup(executable, root):
    original = b'<html><body id="sample">text</body></html>\r\n'
    target = root / "markup 中文.html"
    target.write_bytes(original)
    config = executable.parent / "wxnotepad.ini"
    for code, preference, quote in (("en", 1033, '"%s"'), ("zh_CN", 2052, "“%s”"), ("zh_TW", 1028, "「%s」")):
        before = settings(config, preference)
        app = Process(
            executable,
            root / code,
            environment(executable, root / "children", code),
            arguments=("-t", "  标题 摘錄 😀  ", "-h", "-g", "1,2", str(target)),
            cwd=root,
        )
        try:
            snapshot_styled_caret(app)
            assert app.state["title"] == quote % "标题 摘錄 😀" + " - wxnotepad", app.state["title"]
            assert (app.state["lexer"], app.state["style_at_caret"]) == ("4", "1"), app.state
            assert app.state["dirty"] == "0" and app.state["can_undo"] == "0"
            assert target.read_bytes() == original
            app.close()
        finally:
            app.stop()
        assert config.read_bytes() == before
    print("PASS: real CLI Unicode/quotes/whitespace title, HTML lexer output, untouched bytes/config in three locales")


def routing(executable, root):
    config = executable.parent / "wxnotepad.ini"
    before_config = settings(config, 1033)
    previous = root / "previous.txt"
    previous.write_bytes(b"previous document\r\n")
    target = root / "forwarded.txt"
    original = b"<html><body>alpha</body></html>\r\n"
    target.write_bytes(original)
    env = environment(executable, root / "children")
    dialogs = Dialogs(root / "dialogs")
    app = Process(executable, root / "app", env, arguments=("-t", "OLD", "-d", str(previous)), cwd=root)
    count = 0

    def request(arguments, choice=None):
        nonlocal count
        count += 1
        incoming = pending_start(executable, root / f"request-{count}", env, arguments, root)
        try:
            if choice:
                window = dialogs.wait(app.process, "Save changes?", message="before opening another file?")
                dialogs.answer(app.process, choice, window=window)
            assert incoming.process.wait(timeout=5) == 0
            app.send("snapshot")
        finally:
            incoming.stop()

    try:
        deadline = time.monotonic() + NATIVE_OBSERVATION_TIMEOUT_SECONDS
        native_edit(app.process, app.state)
        app.state = wait_state(
            app.folder, app.process, lambda state: state["dirty"] == "1", timeout=max(0, deadline - time.monotonic())
        )
        # The native edit queues the frame's title/state notification. Observe
        # a completed public snapshot before comparing activation/cancel state.
        settled_snapshot(app, "native-edit", deadline)
        before = dict(app.state)
        preserved = (
            "title",
            "document_path",
            "length",
            "lexer",
            "caret_position",
            "selection_start",
            "selection_end",
            "dirty",
            "can_undo",
            "can_redo",
        )
        request(("-rs", "-t", "IGNORED", "-h", str(previous)))
        assert all(app.state[key] == before[key] for key in preserved), {
            key: (before[key], app.state[key]) for key in preserved
        }
        request(("-r", "-t", "IGNORED", "-x"))
        assert all(app.state[key] == before[key] for key in preserved), {
            key: (before[key], app.state[key]) for key in preserved
        }
        request(("-r", "-t", "CANCELLED", "-x", str(target)), "cancel")
        assert all(app.state[key] == before[key] for key in preserved), {
            key: (before[key], app.state[key]) for key in preserved
        }
        assert previous.read_bytes() == b"previous document\r\n" and target.read_bytes() == original
        # Unlike a new process's FileLoad equality gate, original WM_COPYDATA
        # selects the remaining named /s unconditionally after a successful load.
        request(("-r", "-t", "NEW 中文😀", "-d", "-s", "html", "-g", "1,2", str(target)), "no")
        snapshot_styled_caret(app)
        assert app.state["title"] == '"NEW 中文😀" - wxnotepad', app.state["title"]
        assert (app.state["lexer"], app.state["style_at_caret"]) == ("4", "1")
        assert app.state["dirty"] == "0" and app.state["can_undo"] == "0" and app.state["can_redo"] == "0"
        request(("-r", "-t", "SAME FILE", "-d", str(target)))
        assert app.state["title"] == '"SAME FILE" - wxnotepad' and app.state["lexer"] == "1"
        app.send("save")
        assert target.read_bytes() == original and previous.read_bytes() == b"previous document\r\n"
        app.close()
    finally:
        app.stop()
    assert config.read_bytes() == before_config
    print(
        "PASS: same-file/fileless activation, cancelled dirty replacement, successful replacement and same-file /r title/styles"
    )


def parsing(executable, root):
    config = executable.parent / "wxnotepad.ini"
    before_config = settings(config, 1033, "PathNameFormat=0\n")
    target = root / "fixture.html"
    original = b"<html><body>alpha</body></html>\r\n"
    target.write_bytes(original)
    env = environment(executable, root / "children")
    titles = (
        ("A" * 126 + "😀", "A" * 126 + "…"),
        ("A" * 126 + "😀TAIL", "A" * 126 + "…"),
        ("A" * 125 + "😀", "A" * 125 + "😀"),
        ("A" * 125 + "😀TAIL", "A" * 125 + "…"),
        ("A" * 128, "A" * 126 + "…"),
        ("A" * 127, "A" * 127),
        ('  标题 摘錄 😀 "quoted"  ', '标题 摘錄 😀 "quoted"'),
        ("\tTabbed\t", "\tTabbed\t"),
        ("", None),
    )
    for index, (value, expected) in enumerate(titles):
        app = Process(
            executable, root / f"title-{index}", env, arguments=("-t", "first", "-T", value, str(target)), cwd=root
        )
        try:
            wanted = f'"{expected}" - wxnotepad' if expected is not None else "fixture.html - wxnotepad"
            assert app.state["title"] == wanted, (index, app.state["title"], wanted)
            assert app.state["dirty"] == "0" and app.state["can_undo"] == "0"
            app.close()
        finally:
            app.stop()
    # Literal expectations follow pinned original capture03 (including the
    # numeric current-lexer equality gate) and its NP2LEX Text/HTML/XML IDs.
    cases = (
        (("-d",), "1", "0", "Text"),
        (("-h",), "4", "1", "Web Source Code"),
        (("-x",), "4", "1", "XML"),
        (("-d", "-s", "html"), "1", "0", "Text"),
        (("-s", "html", "-d"), "1", "0", "Text"),
        (("-h", "-s", "txt"), "1", "0", "Text"),
        (("-x", "-s", "html"), "4", "1", "Web Source Code"),
        (("-h", "-x"), "4", "1", "XML"),
        (("-x", "-h"), "4", "1", "Web Source Code"),
    )
    prefixes = ("/", "-", "--") if sys.platform == "win32" else ("-", "--")
    for index, (options, lexer, style, status) in enumerate(cases):
        prefix = prefixes[index % len(prefixes)]
        options = tuple(prefix + value[1:].upper() if value.startswith("-") else value for value in options)
        app = Process(
            executable, root / f"scheme-{index}", env, arguments=(*options, "-g", "1,2", str(target)), cwd=root
        )
        try:
            snapshot_styled_caret(app)
            assert (app.state["lexer"], app.state["style_at_caret"]) == (lexer, style), (options, app.state)
            assert status in app.state["document_status"], (options, app.state["document_status"])
            app.close()
        finally:
            app.stop()
    app = Process(executable, root / "fileless", env, arguments=("-d", "-s", "html", "-t", "EMPTY"), cwd=root)
    try:
        assert app.state["lexer"] == "4" and "Web Source Code" in app.state["document_status"]
        assert app.state["title"] == '"EMPTY" - wxnotepad' and app.state["document_path"] == ""
        app.close()
    finally:
        app.stop()
    variables = root / "variables.unknown"
    variable_bytes = b"# mode: python; tab-width: 7; indent-tabs-mode: true\r\n<html><body>alpha</body></html>\r\n"
    variables.write_bytes(variable_bytes)
    for option, lexer, style in (("-d", "1", "0"), ("-h", "4", "1"), ("-x", "4", "1")):
        app = Process(
            executable,
            root / ("variables-" + option[1:]),
            env,
            arguments=(option, "-g", "2,2", str(variables)),
            cwd=root,
        )
        try:
            snapshot_styled_caret(app)
            assert (app.state["lexer"], app.state["style_at_caret"]) == (lexer, style), app.state
            assert app.state["tab_width"] == "7" and app.state["use_tabs"] == "1", app.state
            app.close()
        finally:
            app.stop()
    assert variables.read_bytes() == variable_bytes
    assert config.read_bytes() == before_config and target.read_bytes() == original
    print(
        "PASS: bounded scalar titles, literal quotes, ASCII-only trimming, repeats/empty operand and actual quick-scheme priority"
    )


def lifecycle(executable, root):
    config = executable.parent / "wxnotepad.ini"
    before_config = settings(config, 1033, "PathNameFormat=0\n")
    target = root / "current.txt"
    other = root / "other.html"
    original = b"<html><body>alpha</body></html>\r\n"
    target.write_bytes(original)
    other.write_bytes(original)
    observed = root / "children"
    observed.mkdir()
    env = environment(executable, observed)
    dialogs = Dialogs(root / "dialogs")

    def launch(name):
        return Process(executable, root / name, env, arguments=("-t", "CLI", "-h", "-g", "1,2", str(target)), cwd=root)

    app = launch("relaunch")
    try:
        app.choose(menu_id(app.state, "Read Only Mode"))
        assert app.state["title"] == '"CLI" (Read Only Mode) - wxnotepad'
        app.choose(menu_id(app.state, "Read Only Mode"))
        deadline = time.monotonic() + NATIVE_OBSERVATION_TIMEOUT_SECONDS
        native_edit(app.process, app.state)
        app.state = wait_state(
            app.folder, app.process, lambda state: state["dirty"] == "1", timeout=max(0, deadline - time.monotonic())
        )
        settled_snapshot(app, "native-edit", deadline)
        assert app.state["title"] == '* "CLI" - wxnotepad', app.state["title"]
        deadline = time.monotonic() + NATIVE_OBSERVATION_TIMEOUT_SECONDS
        app.choose(menu_id(app.state, "Undo"))
        settled_snapshot(app, "undo", deadline)
        assert app.state["title"] == '"CLI" - wxnotepad' and app.state["can_redo"] == "1", {
            key: app.state[key] for key in ("title", "length", "dirty", "can_undo", "can_redo")
        }
        deadline = time.monotonic() + NATIVE_OBSERVATION_TIMEOUT_SECONDS
        app.choose(menu_id(app.state, "Redo"))
        settled_snapshot(app, "redo", deadline)
        assert app.state["title"] == '* "CLI" - wxnotepad', app.state["title"]
        deadline = time.monotonic() + NATIVE_OBSERVATION_TIMEOUT_SECONDS
        app.choose(menu_id(app.state, "Undo"))
        settled_snapshot(app, "undo-before-revert", deadline)
        app.choose(menu_id(app.state, "Revert"))
        assert app.state["title"] == '"CLI" - wxnotepad' and app.state["lexer"] == "4"
        app.send("save")
        assert app.state["title"] == '"CLI" - wxnotepad' and target.read_bytes() == original
        previous = {entry.name for entry in observed.iterdir()} if observed.exists() else set()
        native_alt_zero(SimpleNamespace(dialogs=dialogs), app)
        child = wait_child(observed, previous)
        try:
            snapshot_styled_caret(child)
            assert child.process.pid != app.process.pid
            assert child.state["title"] == "current.txt - wxnotepad"
            assert (child.state["lexer"], child.state["style_at_caret"]) == ("4", "1")
            assert app.state["title"] == '"CLI" - wxnotepad'
            child.close()
        finally:
            child.stop()
        previous = {entry.name for entry in observed.iterdir()}
        app.begin("menu", str(menu_id(app.state, "Restart")))
        child = wait_child(observed, previous)
        try:
            snapshot_styled_caret(child)
            assert child.state["title"] == "current.txt - wxnotepad"
            assert (child.state["lexer"], child.state["style_at_caret"]) == ("4", "1")
            child.close()
        finally:
            child.stop()
        assert app.process.wait(timeout=15) == 0
    finally:
        app.stop()
    app = launch("menus")
    try:
        app.choose(menu_id(app.state, "File Name Only"))
        assert app.state["title"] == "current.txt - wxnotepad"
        app.choose(
            next(
                identity
                for identity, item in menus(app.state).items()
                if item["path"].startswith("1/") and item["label"].split("\t")[0].replace("&", "") == "Select All"
            )
        )
        app.choose(menu_id(app.state, "Text Excerpt"))
        assert app.state["title"] == '"<html><body>alpha</body></html> " - wxnotepad'
        app.send("open", str(target))
        assert app.state["title"] == '"<html><body>alpha</body></html> " - wxnotepad'
        app.send("open", str(other))
        assert app.state["title"] == "other.html - wxnotepad" and app.state["lexer"] == "4"
        app.choose(menu_id(app.state, "New"))
        assert app.state["title"] == "Untitled - wxnotepad" and app.state["lexer"] == "1"
        app.close()
    finally:
        app.stop()
    app = launch("save-as")
    try:
        saved = root / "saved.xml"
        app.send("save", str(saved))
        assert app.state["title"] == "saved.xml - wxnotepad" and app.state["lexer"] == "4"
        assert saved.read_bytes() == original and target.read_bytes() == original
        app.close()
    finally:
        app.stop()
    assert config.read_bytes() == before_config and other.read_bytes() == original
    print(
        "PASS: startup excerpt markers/history, Reload/Save, native Alt+0 and Restart children, manual title modes/New/Open/Save As"
    )


def dispatch(executable, root):
    config = executable.parent / "wxnotepad.ini"
    dialogs = Dialogs(root / "dialogs")
    for code, preference, quote, error, message in (
        ("en", 1033, '"%s"', "Command Line Error", 'Option "-t" requires a parameter.'),
        ("zh_CN", 2052, "“%s”", "命令行错误", "选项“-t”需要参数。"),
        ("zh_TW", 1028, "「%s」", "命令列錯誤", "選項「-t」需要參數。"),
    ):
        before_config = settings(config, preference)
        incoming = pending_start(
            executable, root / (code + "-missing"), environment(executable, root / "unused", code), ("-t",), root
        )
        try:
            window = dialogs.wait(incoming.process, error, message=message)
            dialogs.answer(incoming.process, "ok", window=window)
            assert incoming.process.wait(timeout=10) != 0
            assert not (incoming.folder / "state").exists()
        finally:
            incoming.stop()
        targets = [root / f"{code}-file-{index} 中文.txt" for index in range(2)]
        original = b"<html><body>alpha</body></html>\r\n"
        for target in targets:
            target.write_bytes(original)
        with launch_list(
            executable,
            root / (code + "-dispatch"),
            root,
            ["-rs", "-t", 'Multi 中文😀 "quoted"', "-h", "-g", "1,2", "+", *(str(target) for target in targets)],
            2,
            language=code,
        ) as apps:
            assert {Path(app.state["document_path"]) for app in apps} == set(targets)
            for app in apps:
                snapshot_styled_caret(app)
                assert app.state["title"] == quote % 'Multi 中文😀 "quoted"' + " - wxnotepad"
                assert (app.state["lexer"], app.state["style_at_caret"]) == ("4", "1")
                assert app.state["dirty"] == "0" and app.state["can_undo"] == "0"
        assert config.read_bytes() == before_config
        assert all(target.read_bytes() == original for target in targets)
    print(
        "PASS: localized missing-title errors and independent multifile title/HTML propagation with literal Unicode quotes"
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument(
        "--scenario", choices=("startup", "routing", "parsing", "lifecycle", "dispatch"), default="startup"
    )
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="wxnotepad-title-scheme-") as name:
        root = Path(name).resolve()
        executable = bundle_application(args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle")
        evidence = args.cmake_dir / "Testing/Temporary/startup-title-scheme" / f"{args.scenario}-{time.time_ns()}"
        try:
            {"startup": startup, "routing": routing, "parsing": parsing, "lifecycle": lifecycle, "dispatch": dispatch}[
                args.scenario
            ](executable, root)
        except BaseException as error:
            error.add_note(f"Retained owned process states/logs/fixtures/config: {evidence}")
            raise
        finally:
            shutil.copytree(root, evidence, ignore=shutil.ignore_patterns("bundle"))
            shutil.copy2(executable.parent / "wxnotepad.ini", evidence / "wxnotepad.ini")
            print(f"Retained owned process evidence: {evidence}", flush=True)


if __name__ == "__main__":
    main()
