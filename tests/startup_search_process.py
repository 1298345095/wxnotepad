"""Startup searches use the real executable, editor selection and saved bytes."""

import argparse
import ctypes
import sys
import tempfile
from pathlib import Path
from types import SimpleNamespace

from csv_process import accept
from localization_native import Dialogs
from localization_process import PREFERENCE, TEXT
from resource_process import native_edit, wait_state
from startup_multifile_process import launch_list
from startup_options_process import finish_start, pending_start
from support.app_package import bundle_application, environment, menu_id, menus, read_settings, settings
from support.observed_app import Process
from window_routing_process import SAVE_FRAGMENTS, SAVE_TITLES, answer_save


def assert_match(app, start, end):
    assert app.state["selection_start"] == str(start), app.state
    assert app.state["selection_end"] == app.state["caret_position"] == str(end), app.state
    assert app.state["dirty"] == app.state["can_undo"] == app.state["can_redo"] == "0", app.state
    first = int(app.state["first_visible_line"])
    visible = int(app.state["caret_visible_line"])
    assert first <= visible < first + int(app.state["lines_on_screen"]), app.state


def forms(executable, root):
    target = root / "forms.html"
    original = b"alpha\r\nmid\r\nalpha\r\n"
    target.write_bytes(original)
    # Literal spans independently captured from pinned Notepad4 in capture-03.
    cases = (
        (("m", "alpha"), 0, 5),
        (("m", ""), 0, 0),
        (("m-", "alpha"), 12, 17),
        (("MR", "a.ph."), 0, 5),
        (("mr-", "a.ph."), 12, 17),
        (("mb", r"mid\r\nalpha"), 7, 17),
        (("MB-", r"mid\r\nalpha"), 7, 17),
        (("g", "2,1", "m", "alpha"), 12, 17),
        (("m", "alpha", "G", "2,1"), 12, 17),
        (("g", "3,1", "m-", "alpha"), 0, 5),
        (("m-", "missing", "m", "alpha"), 0, 5),
    )
    prefixes = ("/", "-", "--") if sys.platform == "win32" else ("-", "--")
    for index, (parts, start, end) in enumerate(cases):
        prefix = prefixes[index % len(prefixes)]
        arguments = [prefix + value if i % 2 == 0 else value for i, value in enumerate(parts)]
        app = Process(
            executable,
            root / f"form-{index}",
            environment(executable, root / "children"),
            arguments=(*arguments, str(target)),
            cwd=root,
        )
        try:
            assert_match(app, start, end)
            assert app.state["first_visible_line"] == "0" and app.state["x_offset"] == "0", app.state
            app.send("save")
            assert target.read_bytes() == original
            app.close()
        finally:
            app.stop()
    for index, (data, extra, query, start, end, encoding) in enumerate(
        (
            (b"head\r\ncaf\xe9\r\nlast\r\n", ("-e", "cp1252", "-s", "cpp", "-g", "2,1"), "café", 6, 11, "CP1252"),
            ('prefix  "中文"  suffix'.encode(), (), '  "中文"  ', 6, 18, "UTF-8"),
            (b"line\r\n" * 100 + b"alpha", (), "alpha", 600, 605, "UTF-8"),
        )
    ):
        target.write_bytes(data)
        app = Process(
            executable,
            root / f"ordered-{index}",
            environment(executable, root / "children"),
            arguments=(*extra, "-m", query, str(target)),
            cwd=root,
        )
        try:
            assert_match(app, start, end)
            assert app.state["encoding"] == encoding, app.state
            if index == 0:
                assert "C++" in app.state["document_status"], app.state
            if index == 2:
                assert int(app.state["first_visible_line"]) > 0, app.state
            app.send("save")
            assert target.read_bytes() == data
            app.close()
        finally:
            app.stop()
    for index, filename in enumerate((None, root / "empty.txt")):
        if filename:
            filename.write_bytes(b"")
        app = Process(
            executable,
            root / f"empty-{index}",
            environment(executable, root / "children"),
            arguments=("-m", "alpha", *([str(filename)] if filename else [])),
            cwd=root,
        )
        try:
            assert_match(app, 0, 0)
            assert app.state["length"] == "0", app.state
            app.close()
        finally:
            app.stop()
    print("PASS: startup match forms, prefixes, jump order, last request, empty documents and unchanged bytes")


def forward(executable, root):
    original = b"alpha\r\nmid\r\nalpha\r\n"
    previous, target = root / "previous.txt", root / "incoming.html"
    previous.write_bytes(original)
    target.write_bytes(original)
    for mode in ("same", "fileless", "other", "repeat", "dirty"):
        env = environment(executable, root / "children")
        app = Process(executable, root / mode, env, startup=previous)
        requester = None
        try:
            if mode == "dirty":
                native_edit(app.process, app.state)
                app.state = wait_state(app.folder, app.process, lambda state: state["dirty"] == "1")
            arguments = (
                ("-ns", "-ro", "-g", "2,1", "-m", "alpha", str(previous))
                if mode in ("same", "repeat", "dirty")
                else ("-r", "-g", "2,1", "-m", "alpha", *([str(target)] if mode == "other" else []))
            )
            for repeat in range(2 if mode == "repeat" else 1):
                requester = pending_start(executable, root / f"request-{mode}-{repeat}", env, arguments, root)
                assert requester.process.wait(timeout=5) == 0
                app.send("snapshot")
                if mode == "dirty":
                    assert app.state["selection_start"] == "13" and app.state["selection_end"] == "18", app.state
                    assert app.state["dirty"] == app.state["can_undo"] == "1", app.state
                else:
                    assert_match(app, 12, 17)
                assert Path(app.state["document_path"]) == (target if mode == "other" else previous)
                assert app.state["read_only"] == "0", app.state
                requester.stop()
                requester = None
            if mode == "dirty":
                app.choose(accelerator(app, "Ctrl+Z"))
                assert app.state["dirty"] == "0" and app.state["can_redo"] == "1", app.state
            app.send("save")
            assert previous.read_bytes() == target.read_bytes() == original
            app.close()
        finally:
            app.stop()
            if requester:
                requester.stop()
    print("PASS: same-file, fileless, another-file and repeated executable requests deliver one real search")


def find_query(dialogs, window):
    if sys.platform != "win32":
        return next(
            dialogs.atspi.Text.get_text(child, 0, -1)
            for child in dialogs.children(window)
            if child.get_role() in (dialogs.atspi.Role.TEXT, dialogs.atspi.Role.ENTRY)
            and child.get_name() == "Find what"
        )
    for child in dialogs.children(window):
        kind = ctypes.create_unicode_buffer(256)
        dialogs.user.GetClassNameW(child, kind, len(kind))
        if kind.value.lower() == "edit":
            value = ctypes.create_unicode_buffer(4096)
            dialogs.user.SendMessageW(child, 0x000D, len(value), ctypes.addressof(value))  # WM_GETTEXT.
            return value.value
    raise AssertionError("Find query native control absent")


def session(executable, root):
    config = executable.parent / "wxnotepad.ini"
    settings(config, 1033, "WordWrap=0\nSelectOption=0\nSaveFindReplace=1\nFindReplaceOption=2\n")
    target = root / "session.txt"
    target.write_bytes(b"alpha\r\nmid\r\nalpha\r\n")
    app = Process(
        executable,
        root / "session",
        environment(executable, root / "children"),
        arguments=("-mr", "a.ph.", str(target)),
        cwd=root,
    )
    dialogs = Dialogs(root / "dialogs")
    try:
        assert_match(app, 0, 5)
        app.choose(menu_id(app.state, "Save Settings Now"))
        stored = read_settings(config)
        # Independent original final-01: fresh regex flag 96 and no startup MRU.
        assert stored["Settings"]["FindReplaceFlag"] == "96", stored["Settings"]
        assert "Recent Find" not in stored, stored.sections()
        app.choose(menu_id(app.state, "Find..."))
        window = dialogs.wait(app.process, "Find")
        assert find_query(dialogs, window) == "a.ph.", dialogs.texts(window)
        dialogs.click(window, "Close")
        app.choose(menu_id(app.state, "Find Next"))
        assert_match(app, 12, 17)
        app.close()
        assert "Recent Find" not in read_settings(config)
    finally:
        app.stop()
    print("PASS: startup query is visible in Find, drives native Find Next and does not populate history")


def accelerator(app, suffix):
    return next(identity for identity, item in menus(app.state).items() if item["label"].endswith("\t" + suffix))


def lifecycle(executable, root, code):
    settings(executable.parent / "wxnotepad.ini", PREFERENCE[code], "WordWrap=0\n")
    dialogs = Dialogs(root / "dialogs")
    previous, target = root / "previous.txt", root / "incoming.txt"
    original = b"alpha\r\nmid\r\nalpha\r\n"
    incoming = b"other\r\nmid\r\nalpha\r\n"
    env = environment(executable, root / "children", code)
    for choice in ("cancel", "no", "yes"):
        previous.write_bytes(original)
        target.write_bytes(incoming)
        app = Process(executable, root / f"dirty-{choice}", env, startup=previous)
        requester = None
        try:
            native_edit(app.process, app.state)
            app.state = wait_state(app.folder, app.process, lambda state: state["dirty"] == "1")
            requester = pending_start(
                executable, root / f"dirty-request-{choice}", env, ("-r", "-g", "2,1", "-m", "mid", str(target)), root
            )
            window = dialogs.wait(app.process, SAVE_TITLES[code], SAVE_FRAGMENTS[code])
            answer_save(SimpleNamespace(dialogs=dialogs), app, code, choice, window)
            assert requester.process.wait(timeout=5) == 0
            app.send("snapshot")
            if choice == "cancel":
                assert Path(app.state["document_path"]) == previous
                assert app.state["selection_start"] == app.state["selection_end"] == "8", app.state
                assert app.state["dirty"] == app.state["can_undo"] == "1", app.state
                assert app.state["length"] == "20", app.state
                app.choose(accelerator(app, "Ctrl+Z"))
                assert app.state["dirty"] == "0" and app.state["can_redo"] == "1", app.state
            else:
                assert Path(app.state["document_path"]) == target
                assert_match(app, 7, 10)
            assert previous.read_bytes() == (b"X" + original if choice == "yes" else original)
            assert target.read_bytes() == incoming
            app.close()
        finally:
            app.stop()
            if requester:
                requester.stop()
    # Modal receiver: decline leaves it unchanged; accept searches a new process.
    for choice in ("no", "yes"):
        app = Process(executable, root / f"busy-{choice}", env, startup=previous)
        requester = None
        try:
            app.begin("menu", str(accelerator(app, "Ctrl+G")))
            modal = dialogs.wait(app.process, TEXT[code]["goto"])
            requester = pending_start(
                executable, root / f"busy-request-{choice}", env, ("-r", "-m", "mid", str(target)), root
            )
            fragment = {
                "en": "busy or has an active dialog box",
                "zh_CN": "正忙或打开了对话框",
                "zh_TW": "忙碌中或開啟了對話方塊",
            }[code]
            prompt = dialogs.wait(requester.process, "wxnotepad", fragment)
            dialogs.answer(requester.process, choice, window=prompt)
            if choice == "yes":
                finish_start(requester)
                assert_match(requester, 7, 10)
                requester.close()
            else:
                assert requester.process.wait(timeout=5) == 0
                assert not (requester.folder / "state").exists()
            dialogs.click(modal, TEXT[code]["cancel"] if sys.platform == "win32" else "Cancel")
            app.finish()
            assert app.state["selection_start"] == app.state["selection_end"] == "0", app.state
            app.close()
        finally:
            app.stop()
            if requester:
                requester.stop()
    print(f"PASS: {code} real dirty Save/Discard/Cancel and modal decline/new-process search gates")


def multifile(executable, root):
    targets = (root / "one.txt", root / "two.txt")
    for target in targets:
        target.write_bytes(b"alpha\r\nmid\r\nalpha\r\n")
    with launch_list(
        executable, root / "dispatch", root, ("-g", "2,1", "-m", "alpha", "+", *map(str, targets)), 2
    ) as apps:
        assert {Path(app.state["document_path"]) for app in apps} == set(targets)
        for app in apps:
            assert_match(app, 12, 17)
            app.send("save")
        assert all(target.read_bytes() == b"alpha\r\nmid\r\nalpha\r\n" for target in targets)
    print("PASS: each real multi-file child applies one post-jump search and preserves bytes")


def feedback(executable, root, code):
    settings(executable.parent / "wxnotepad.ini", PREFERENCE[code], "WordWrap=0\n")
    dialogs = Dialogs(root / "dialogs")
    env = environment(executable, root / "children", code)
    target = root / "feedback.txt"
    target.write_bytes(b"alpha\r\n")
    app = pending_start(executable, root / "notfound", env, ("-m", "missing", str(target)), root)
    try:
        message = {
            "en": "The specified text was not found.",
            "zh_CN": "未找到指定的文本。",
            "zh_TW": "找不到指定的文字。",
        }[code]
        window = dialogs.wait(app.process, "wxnotepad", message)
        if code == "en":
            requester = pending_start(executable, root / "startup-busy", env, ("-r", "-m", "alpha", str(target)), root)
            try:
                busy = dialogs.wait(requester.process, "wxnotepad", "busy or has an active dialog box")
                dialogs.answer(requester.process, "no", window=busy)
                assert requester.process.wait(timeout=5) == 0
                assert not (requester.folder / "state").exists()
            finally:
                requester.stop()
        accept(dialogs, window)
        finish_start(app)
        assert_match(app, 0, 0)
        app.close()
    finally:
        app.stop()
    # Both pinned original engines report invalid startup expressions through
    # the ordinary NotFound modal, independently captured in original-feedback-01.
    for preference in (2, 1):
        settings(executable.parent / "wxnotepad.ini", PREFERENCE[code], f"WordWrap=0\nFindReplaceOption={preference}\n")
        app = pending_start(executable, root / f"invalid-{preference}", env, ("-mr", "[", str(target)), root)
        try:
            window = dialogs.wait(app.process, "wxnotepad", message)
            accept(dialogs, window)
            finish_start(app)
            assert_match(app, 0, 0)
            app.close()
        finally:
            app.stop()
    for index, option in enumerate(("m", "mr", "mb", "m-", "mr-", "mb-")):
        prefix = "/" if sys.platform == "win32" else "-"
        app = pending_start(executable, root / f"missing-{index}", env, (prefix + option,), root)
        try:
            title = {"en": "Command Line Error", "zh_CN": "命令行错误", "zh_TW": "命令列錯誤"}[code]
            window = dialogs.wait(app.process, title, prefix + option)
            accept(dialogs, window)
            assert app.process.wait(timeout=5) == 2
            assert not (app.folder / "state").exists()
        finally:
            app.stop()
    assert target.read_bytes() == b"alpha\r\n"
    print(f"PASS: {code} actual no-match/invalid-expression UI and missing parameters for every search form")


def preferences(executable, root):
    config = executable.parent / "wxnotepad.ini"
    target = root / "preferences.txt"
    env = environment(executable, root / "children")
    transform = 8 << 10
    wildcard = 16 << 10
    boost_regex = 0xA0
    for index, (option, flags, data, query, start, end) in enumerate(
        (
            ("-mr", transform, b"a \ba", r"\ba", 0, 1),
            ("-mr", wildcard, b"axb a.b", "a.b", 0, 3),
            ("-m", wildcard, b"axb a?b", "a?b", 0, 3),
            ("-m", transform, b"alpha\r\nmid\r\nalpha\r\n", r"mid\r\nalpha", 7, 17),
            ("-m", 4, b"Alpha alpha", "alpha", 6, 11),
            ("-m", 2, b"alphabet alpha", "alpha", 9, 14),
        )
    ):
        settings(config, 1033, f"WordWrap=0\nSelectOption=0\nSaveFindReplace=1\nFindReplaceFlag={flags}\n")
        config.write_text(
            config.read_text(encoding="utf-16")
            + '\n[Recent Find]\n01="older"\n02="oldest"\n[Recent Replace]\n01="swap"\n',
            encoding="utf-16",
        )
        target.write_bytes(data)
        app = Process(executable, root / f"preferences-{index}", env, arguments=(option, query, str(target)), cwd=root)
        requester = None
        try:
            assert_match(app, start, end)
            requester = pending_start(
                executable, root / f"preferences-request-{index}", env, ("-ns", option, query, str(target)), root
            )
            assert requester.process.wait(timeout=5) == 0
            app.send("snapshot")
            assert_match(app, start, end)
            app.choose(menu_id(app.state, "Save Settings Now"))
            stored = read_settings(config)
            assert [stored["Recent Find"][key] for key in ("01", "02")] == ['"older"', '"oldest"']
            assert stored["Recent Replace"]["01"] == '"swap"'
            expected_flags = boost_regex if option == "-mr" else flags
            assert stored["Settings"]["FindReplaceFlag"] == str(expected_flags), stored["Settings"]
            app.send("save")
            assert target.read_bytes() == data
            app.close()
        finally:
            app.stop()
            if requester:
                requester.stop()
    print("PASS: startup and repeated IPC retain existing case/whole-word/backslash options and independent histories")


def combined(executable, root):
    original = b"alpha\r\nmid\r\nalpha\r\n"
    target, previous = root / "combined.txt", root / "previous.txt"
    target.write_bytes(original)
    previous.write_bytes(b"previous\r\n")
    env = environment(executable, root / "children")
    arguments = ("-e", "cp1252", "-s", "cpp", "-g", "3,1", "-utf8bom", "-lf", "-m-", "alpha", str(target))
    for forwarded in (False, True):
        app = Process(
            executable,
            root / f"combined-{forwarded}",
            env,
            startup=previous if forwarded else None,
            arguments=() if forwarded else arguments,
            cwd=root,
        )
        requester = None
        try:
            if forwarded:
                requester = pending_start(executable, root / "combined-request", env, ("-r", *arguments), root)
                assert requester.process.wait(timeout=5) == 0
                app.send("snapshot")
            # Original capture-03 match-eol-order: the backward hit after /g
            # and EOL conversion is the first alpha, not the one at line three.
            assert app.state["selection_start"] == "0" and app.state["selection_end"] == "5", app.state
            assert app.state["encoding"] == "UTF-8" and app.state["bom"] == "1", app.state
            assert app.state["eol_mode"] == "2" and "C++" in app.state["document_status"], app.state
            assert app.state["dirty"] == app.state["can_undo"] == "1" and app.state["can_redo"] == "0", app.state
            assert target.read_bytes() == original and previous.read_bytes() == b"previous\r\n"
            saved = root / f"combined-saved-{forwarded}.txt"
            app.send("save", str(saved))
            assert saved.read_bytes() == b"\xef\xbb\xbfalpha\nmid\nalpha\n"
            app.close()
        finally:
            app.stop()
            if requester:
                requester.stop()
    print("PASS: combined source/current-format/EOL/scheme/jump/search through new and IPC processes")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument(
        "--scenario",
        choices=(
            "plain",
            "forms",
            "forward",
            "session",
            "lifecycle",
            "multifile",
            "feedback",
            "preferences",
            "combined",
        ),
        default="plain",
    )
    parser.add_argument("--language", choices=tuple(PREFERENCE), default="en")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="wxnotepad-startup-search-") as name:
        root = Path(name).resolve()
        executable = bundle_application(args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle")
        config = executable.parent / "wxnotepad.ini"
        config_bytes = settings(config, 1033, "WordWrap=0\n")
        if args.scenario == "combined":
            combined(executable, root)
            return
        if args.scenario == "preferences":
            preferences(executable, root)
            return
        if args.scenario == "feedback":
            feedback(executable, root, args.language)
            return
        if args.scenario == "lifecycle":
            lifecycle(executable, root, args.language)
            return
        if args.scenario == "multifile":
            multifile(executable, root)
            return
        if args.scenario == "session":
            session(executable, root)
            return
        if args.scenario in ("forms", "forward"):
            {"forms": forms, "forward": forward}[args.scenario](executable, root)
            assert config.read_bytes() == config_bytes
            return
        target = root / "search 中文.txt"
        original = b"first needle\nsecond needle\n"
        target.write_bytes(original)
        app = Process(
            executable,
            root / "plain",
            environment(executable, root / "children"),
            arguments=("-m", "needle", str(target)),
            cwd=root,
        )
        try:
            assert app.state["selection_start"] == "6" and app.state["selection_end"] == "12", app.state
            assert app.state["caret_position"] == "12", app.state
            assert app.state["dirty"] == app.state["can_undo"] == app.state["can_redo"] == "0", app.state
            app.send("save")
            assert target.read_bytes() == original
            app.close()
        finally:
            app.stop()
        assert config.read_bytes() == config_bytes
    print("PASS: startup plain match selects original literal span without byte/history changes", flush=True)


if __name__ == "__main__":
    main()
