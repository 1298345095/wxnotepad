"""Current configuration access through real native keys, dialogs, files and child processes."""

import argparse
import ctypes
import json
import os
import shutil
import stat
import subprocess
import sys
import tempfile
import time
from contextlib import contextmanager
from pathlib import Path

from english_settings import english_settings
from localization_native import Dialogs
from localization_package import Process, menu_id, menus, wait_child
from resource_process import native_edit, observation_context, wait_state
from settings_access_process import shortcut

LANGUAGES = {
    "en": (1033, "&Open Notepad4.ini", "A&dvanced Settings", "Save Settings &Now", "Save changes?", "&Read Only Mode"),
    "zh_CN": (2052, "打开 Notepad4.ini(&O)", "高级设置(&D)", "立即保存设置(&N)", "保存修改？", "只读模式(&R)"),
    "zh_TW": (1028, "開啟 Notepad4.ini(&O)", "進階設定(&D)", "立即儲存設定(&N)", "儲存變更？", "唯讀模式(&R)"),
}
DOCUMENT_FIELDS = ("document_path", "length", "dirty", "encoding", "bom", "read_only", "caret_position", "can_undo")
EDIT_OBSERVATION_SECONDS = 15


def application(source, directory):
    directory.mkdir(parents=True, exist_ok=True)
    executable = directory / source.name
    shutil.copy2(source, executable)
    if (source.parent / "locale").exists():
        shutil.copytree(source.parent / "locale", directory / "locale")
    environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"], WXLANGUAGE="en")
    return executable, environment


def entry(app, label):
    return menu_id(app.state, label.replace("&", ""))


def dirty(app):
    length = int(app.state["length"])
    deadline = time.monotonic() + EDIT_OBSERVATION_SECONDS if app.state["backend"] == "GdkWaylandDisplay" else None
    try:
        if deadline is not None:
            app.state = wait_state(
                app.folder, app.process, lambda state: state["active"] == "1", timeout=EDIT_OBSERVATION_SECONDS
            )
        native_edit(app.process, app.state)
        timeout = max(0, deadline - time.monotonic()) if deadline is not None else EDIT_OBSERVATION_SECONDS
        app.state = wait_state(
            app.folder,
            app.process,
            lambda state: state["dirty"] == "1" and int(state["length"]) == length + 1,
            timeout=timeout,
        )
    except AssertionError as error:
        context = observation_context(app.folder, app.process)
        context["before"] = app.state
        context["expected_length"] = length + 1
        if sys.platform != "win32":
            context["native_queries"] = {}
            for query in (
                ("getwindowfocus", "getwindowname"),
                ("getwindowfocus", "getwindowpid"),
                ("getmouselocation", "--shell"),
            ):
                try:
                    result = subprocess.run(["xdotool", *query], capture_output=True, text=True, timeout=2)
                except subprocess.TimeoutExpired as capture_error:
                    context["native_queries"][" ".join(query)] = str(capture_error)
                    continue
                context["native_queries"][" ".join(query)] = {
                    "returncode": result.returncode,
                    "stdout": result.stdout,
                    "stderr": result.stderr,
                }
        evidence = Path(__file__).resolve().parents[1] / ".ci/reports" / f"settings-input-{app.process.pid}.json"
        evidence.parent.mkdir(parents=True, exist_ok=True)
        evidence.write_text(json.dumps(context, ensure_ascii=False, indent=2), encoding="utf-8")
        error.add_note(f"Expected dirty=1 and length={length + 1}; retained actual state at {evidence}")
        raise


def answer(dialogs, app, language, choice, window=None):
    window = window if window is not None else save_question(dialogs, app, language)
    if sys.platform == "win32" or language == "en":
        dialogs.answer(app.process, choice, window=window)
    else:
        captions = {
            "zh_CN": {"yes": "保存(S)", "no": "放弃(D)", "cancel": "取消(C)"},
            "zh_TW": {"yes": "儲存(S)", "no": "捨棄(D)", "cancel": "取消(C)"},
        }
        dialogs.click(window, captions[language][choice])


def save_question(dialogs, app, language):
    fragment = {"en": "before opening another file?", "zh_CN": "打开另一个文件前", "zh_TW": "開啟另一個檔案前"}[
        language
    ]
    return dialogs.wait(app.process, LANGUAGES[language][4], fragment)


@contextmanager
def unreadable(path):
    if sys.platform == "win32":
        from ctypes import wintypes

        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.CreateFileW.argtypes = [
            wintypes.LPCWSTR,
            wintypes.DWORD,
            wintypes.DWORD,
            ctypes.c_void_p,
            wintypes.DWORD,
            wintypes.DWORD,
            wintypes.HANDLE,
        ]
        kernel.CreateFileW.restype = wintypes.HANDLE
        kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        generic_read, file_share_write, open_existing = 0x80000000, 2, 3
        file_share_read, file_share_delete = 1, 4
        error_sharing_violation = 32
        invalid_handle = ctypes.c_void_p(-1).value
        # A real reader participates in sharing checks; a zero-access query
        # handle does not prevent another reader from opening the file.
        handle = kernel.CreateFileW(str(path), generic_read, file_share_write, None, open_existing, 0, None)
        assert handle != invalid_handle, ctypes.WinError(ctypes.get_last_error())
        try:
            probe = kernel.CreateFileW(
                str(path),
                generic_read,
                file_share_read | file_share_write | file_share_delete,
                None,
                open_existing,
                0,
                None,
            )
            error = ctypes.get_last_error()
            if probe != invalid_handle:
                assert kernel.CloseHandle(probe)
                raise AssertionError("The owned Windows fixture must deny an independent read before testing the app")
            assert error == error_sharing_violation, ctypes.WinError(error)
            yield
        finally:
            assert kernel.CloseHandle(handle)
    else:
        mode = stat.S_IMODE(path.stat().st_mode)
        path.chmod(0)
        try:
            yield
        finally:
            path.chmod(mode)


def lifecycle(source, directory, language):
    executable, environment = application(source, directory)
    preference, open_label, advanced_label, save_label, _, read_only_label = LANGUAGES[language]
    dialogs = Dialogs(directory)
    config = directory / "selected 中文.ini"
    portable = directory / "Notepad4.ini"
    portable.write_text(english_settings("[Settings]\nSaveSettings=0\nTabWidth=3\n"), encoding="utf-16")
    decoy = portable.read_bytes()
    document = directory / "current.txt"
    original_document = b"current document\r\n"
    for saving in (0, 1):
        document.write_bytes(original_document)
        config.write_text(
            f"; preserved comment\n[Settings]\nSaveSettings={saving}\nSaveRecentFiles=65\nWarnLineEndings=0\n"
            f"TabWidth=7\n[Settings2]\nUILanguage={preference}\n",
            encoding="utf-16",
        )
        original = config.read_bytes()
        app = Process(
            executable, directory / f"policy-{saving}", environment, document, ("--config", config.name), directory
        )
        try:
            entries = menus(app.state)
            opening, advanced, save_now = entry(app, open_label), entry(app, advanced_label), entry(app, save_label)
            assert entries[opening]["label"] == open_label + "\tCtrl+F7"
            assert entries[save_now]["label"] == save_label + "\tF7"
            assert entries[opening]["path"].rsplit("/", 1)[0] == entries[advanced]["path"]
            siblings = [
                item["path"] for item in entries.values() if item["path"].rsplit("/", 1)[0] == entries[advanced]["path"]
            ]
            assert int(entries[opening]["path"].rsplit("/", 1)[1]) == max(
                int(path.rsplit("/", 1)[1]) for path in siblings
            )
            assert app.state["tab_width"] == "7"
            dirty(app)
            before = dict(app.state)
            shortcut(dialogs, app, control=True)
            window = save_question(dialogs, app, language)
            assert config.read_bytes() == original, "Ctrl+F7 never writes settings before the current-document question"
            assert portable.read_bytes() == decoy
            answer(dialogs, app, language, "cancel", window)
            app.send("snapshot")
            assert all(app.state[field] == before[field] for field in DOCUMENT_FIELDS), (before, app.state)
            assert config.read_bytes() == original and document.read_bytes() == original_document
            app.begin("menu", str(opening))
            answer(dialogs, app, language, "yes" if saving else "no")
            app.finish()
            assert document.read_bytes() == (b"X" + original_document if saving else original_document)
            assert Path(app.state["document_path"]) == config and app.state["dirty"] == "0"
            assert (app.state["encoding"], app.state["bom"]) == ("UTF-16LE", "1")
            assert config.read_bytes() == original, "configuration loading itself leaves disk bytes intact"
            dirty(app)
            app.send("save")
            assert config.read_bytes() == original[:2] + b"X\x00" + original[2:], (
                "ordinary Save retains UTF-16LE BOM and exact edited text"
            )
            undo = {"en": "Undo", "zh_CN": "撤销(U)", "zh_TW": "復原(U)"}[language]
            redo = {"en": "Redo", "zh_CN": "重做(R)", "zh_TW": "重做(R)"}[language]
            app.choose(menu_id(app.state, undo))
            assert app.state["dirty"] == "1" and app.state["can_redo"] == "1"
            app.choose(menu_id(app.state, redo))
            assert app.state["dirty"] == "0", "normal undo/redo retains the configuration save point"
            app.choose(entry(app, read_only_label))
            before = dict(app.state)
            native_edit(app.process, app.state)
            app.send("snapshot")
            assert app.state["read_only"] == "1" and all(app.state[field] == before[field] for field in DOCUMENT_FIELDS)
            app.choose(entry(app, read_only_label))
            wrap = [identity for identity, item in menus(app.state).items() if item["label"].endswith("\tCtrl+Shift+W")]
            assert len(wrap) == 1
            app.choose(wrap[0])
            assert app.state["wrap_mode"] == "0"
            shortcut(dialogs, app)
            deadline = time.monotonic() + 10
            while "\nWordWrap=0\n" not in config.read_text(encoding="utf-16") and time.monotonic() < deadline:
                time.sleep(0.03)
            assert "\nWordWrap=0\n" in config.read_text(encoding="utf-16"), (
                "localized F7 explicitly saves the selected configuration"
            )
            app.close()
            stored = config.read_text(encoding="utf-16")
            assert "[Recent Files]" in stored and config.name in stored and document.name in stored
            assert portable.read_bytes() == decoy
        finally:
            app.stop()
    print(
        f"PASS: {language} exact menu positions, native Ctrl+F7 Cancel/Save/Discard, no implicit write, UTF-16 save, readonly and history"
    )


def failures(source, directory):
    executable, environment = application(source, directory)
    config = directory / "missing selected.ini"
    document = directory / "current.txt"
    document.write_bytes(b"current document\r\n")
    app = Process(executable, directory / "failure", environment, document, ("--config", str(config)))
    dialogs = Dialogs(directory)
    try:
        assert not config.exists(), "a missing explicitly selected configuration is not created at startup"
        before = dict(app.state)
        shortcut(dialogs, app, control=True)
        window = dialogs.wait(app.process, "Could not open file", "Choose an existing file to open.")
        dialogs.answer(app.process, "ok", window=window)
        app.send("snapshot")
        assert not config.exists() and all(app.state[field] == before[field] for field in DOCUMENT_FIELDS)
        shortcut(dialogs, app)
        deadline = time.monotonic() + 10
        while not config.exists() and time.monotonic() < deadline:
            time.sleep(0.03)
        assert config.read_bytes().startswith(b"\xff\xfe"), "F7 explicitly creates the selected configuration"
        original = config.read_bytes()
        with unreadable(config):
            app.begin("menu", str(menu_id(app.state, "Open Notepad4.ini")))
            window = dialogs.wait(app.process, "Could not open file", "Could not open the file for reading.")
            dialogs.answer(app.process, "ok", window=window)
            app.finish()
            assert all(app.state[field] == before[field] for field in DOCUMENT_FIELDS)
            shortcut(dialogs, app)
            if sys.platform == "win32":
                # wxFFile logs its denied read before the existing F7 handler
                # reports the failed settings save. Match both observed errors
                # against this exact owned configuration before responding.
                window = dialogs.wait(app.process, "Wxnotepad Error")
                expected = f"can't open file '{config}' (error 32: "
                assert any(text.startswith(expected) and text.endswith(")") for text in dialogs.texts(window))
                dialogs.answer(app.process, "ok", window=window)
                window = dialogs.wait(app.process, "Could not save settings")
                assert f"Could not write {config}" in dialogs.texts(window)
                dialogs.answer(app.process, "ok", window=window)
            else:
                dialogs.answer(app.process, "ok", "Could not save settings")
            app.send("snapshot")
            assert all(app.state[field] == before[field] for field in DOCUMENT_FIELDS)
        assert config.read_bytes() == original
        app.close()
    finally:
        app.stop()
    print(
        "PASS: missing/read-failed configuration preserves the document and disk; explicit F7 creates or reports save failure"
    )


def children(source, directory):
    executable, environment = application(source, directory)
    root = directory / "children"
    root.mkdir()
    environment["WXNOTEPAD_OBSERVE_ROOT"] = str(root)
    config = directory / "selected settings.ini"
    config.write_text(english_settings("[Settings]\nSaveSettings=0\nTabWidth=7\n"), encoding="utf-16")
    portable = directory / "Notepad4.ini"
    portable.write_text(english_settings("[Settings]\nSaveSettings=0\nTabWidth=3\n"), encoding="utf-16")
    decoy = portable.read_bytes()
    document = directory / "current.txt"
    document.write_bytes(b"current document\r\n")
    app = Process(executable, directory / "parent", environment, document, ("--config", config.name), directory)
    child = None
    try:
        previous = set(path.name for path in root.iterdir())
        app.choose(menu_id(app.state, "New Window"))
        child = wait_child(root, previous)
        assert child.state["tab_width"] == "7", "New Window reloads the same selected configuration"
        child.choose(menu_id(child.state, "Open Notepad4.ini"))
        assert Path(child.state["document_path"]) == config
        child.close()
        child.stop()
        previous = set(path.name for path in root.iterdir())
        app.choose(menu_id(app.state, "Open in New Window"))
        child = wait_child(root, previous)
        assert child.state["tab_width"] == "7" and Path(child.state["document_path"]) == document
        child.choose(menu_id(child.state, "Open Notepad4.ini"))
        assert Path(child.state["document_path"]) == config
        child.close()
        child.stop()
        previous = set(path.name for path in root.iterdir())
        app.begin("menu", str(menu_id(app.state, "Restart")))
        assert app.process.wait(timeout=10) == 0
        child = wait_child(root, previous)
        assert child.state["tab_width"] == "7", "Restart reloads the same selected configuration"
        child.choose(menu_id(child.state, "Open Notepad4.ini"))
        assert Path(child.state["document_path"]) == config
        assert portable.read_bytes() == decoy
        child.close()
    finally:
        app.stop()
        if child:
            child.stop()
    print(
        "PASS: real New Window, Open in New Window and Restart children retain the resolved custom configuration path"
    )


def installed(source, directory):
    parent = Path("/opt/wxnotepad-file-workflows-test")
    assert parent.is_dir() and os.access(parent, os.W_OK), "owned installed-app parent comes from GUI dependency setup"
    with tempfile.TemporaryDirectory(prefix="settings-access-", dir=parent) as name:
        executable, environment = application(source, Path(name))
        config = directory / "user-config" / "Notepad4" / "Notepad4.ini"
        config.parent.mkdir(parents=True)
        config.write_text(english_settings("[Settings]\nSaveSettings=0\nTabWidth=7\n"), encoding="utf-16")
        original = config.read_bytes()
        decoy = executable.parent / "Notepad4.ini"
        decoy.write_text(english_settings("[Settings]\nSaveSettings=0\nTabWidth=3\n"), encoding="utf-16")
        decoy_bytes = decoy.read_bytes()
        environment["XDG_CONFIG_HOME"] = str(config.parent.parent)
        app = Process(executable, directory / "installed", environment)
        try:
            assert app.state["tab_width"] == "7"
            shortcut(Dialogs(directory), app, control=True)
            app.state = wait_state(app.folder, app.process, lambda state: state["document_path"] == str(config))
            assert config.read_bytes() == original and decoy.read_bytes() == decoy_bytes
            app.close()
        finally:
            app.stop()
    print("PASS: installed application Ctrl+F7 uses actual XDG user configuration and preserves the adjacent decoy")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--scenario", choices=("lifecycle", "failures", "children", "installed"), required=True)
    parser.add_argument("--language", choices=tuple(LANGUAGES), default="en")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="wxnotepad-settings-lifecycle-") as name:
        source, directory = args.executable.resolve(), Path(name).resolve()
        if args.scenario == "lifecycle":
            lifecycle(source, directory, args.language)
        else:
            {"failures": failures, "children": children, "installed": installed}[args.scenario](source, directory)


if __name__ == "__main__":
    main()
