"""Other Window RTL through original-format settings and real app processes."""

import argparse
import json
import shutil
import sys
from pathlib import Path

from localization_layout import capture_and_check
from localization_package import language_id
from localization_process import PREFERENCE, TEXT
from resource_process import native_edit, wait_state
from style_theme_process import ThemeAcceptance, close
from support.app_package import menu_id, menus, read_settings, settings
from support.observed_app import wait_child
from temporary_directory import TemporaryDirectory

(OTHER_WINDOW, MORE_ENCODINGS, SAVE_SETTINGS_NOW, NEW_WINDOW, RESTART, UNDO, REDO) = range(7)

# Reviewed original captions: Notepad4 89b8b36e Other Window resources.
CAPTIONS = {
    "en": ("Other Window", "More...", "Save Settings Now", "New Window", "Restart", "Undo", "Redo"),
    "zh_CN": (
        "其他窗口(O)",
        "更多(M)...",
        "立即保存设置(N)",
        "新建窗口(W)",
        "重新启动(T)",
        "撤销(U)",
        "重做(R)",
    ),
    "zh_TW": (
        "其他視窗(O)",
        "更多(M)...",
        "立即儲存設定(N)",
        "新增視窗(W)",
        "重新啟動(R)",
        "復原(U)",
        "重做(R)",
    ),
}
ENCODING_TITLE = {"en": "Select Encoding", "zh_CN": "选择编码", "zh_TW": "選擇編碼"}
DOCUMENT_FIELDS = (
    "length",
    "dirty",
    "document_path",
    "encoding",
    "bom",
    "eol_mode",
    "caret_position",
    "selection_start",
    "selection_end",
    "can_undo",
    "can_redo",
    "read_only",
)
ORIGINAL_TEXT = "abc אבג 123\r\nsecond 中文\r\n"
ORIGINAL_BYTES = b"\xff\xfe" + ORIGINAL_TEXT.encode("utf-16-le")
EDITED_BYTES = b"\xff\xfe" + ("X" + ORIGINAL_TEXT).encode("utf-16-le")


def identity(app, code, index):
    return menu_id(app.state, CAPTIONS[code][index])


def record(fixture, name, app):
    (fixture.logs / (name + ".json")).write_text(json.dumps(app.state, ensure_ascii=False, indent=2), encoding="utf-8")


def checked(app, code, rtl):
    assert menus(app.state)[identity(app, code, OTHER_WINDOW)]["checked"] == str(int(rtl)), (code, rtl, app.state)
    assert app.state["menu_top.0.label"] == TEXT[code]["file"], "RTL must preserve the selected UI language"
    assert menus(app.state)[language_id(app.state, PREFERENCE[code])]["checked"] == "1", app.state


def disk(fixture, rtl, code):
    saved = read_settings(fixture.config)
    assert saved["Settings"].getboolean("WindowLayoutRTL", fallback=False) == rtl, saved
    assert saved["Settings2"].getint("UILanguage") == PREFERENCE[code], saved
    assert saved["Settings"]["UnrelatedSetting"] == "keep", saved
    assert saved["Settings2"]["UnrelatedLanguage"] == "preserved", saved


def encoding_dialog(fixture, app, code, name, capture=False):
    before = {field: app.state[field] for field in DOCUMENT_FIELDS}
    app.begin("menu", str(identity(app, code, MORE_ENCODINGS)))
    window = fixture.dialogs.wait(app.process, ENCODING_TITLE[code])
    if capture:
        capture_and_check(fixture.dialogs, app, window, fixture.logs / (name + ".png"))
    # Cancel the actual newly created dialog; this never changes current encoding.
    if sys.platform == "win32":
        # This wx dialog has its own Cancel button; use the same native button
        # route as Acceptance.encoding, rather than a bare common-dialog IDCANCEL.
        fixture.dialogs.click(window, TEXT[code]["cancel"])
    else:
        fixture.dialogs.cancel(window)
    app.finish()
    assert {field: app.state[field] for field in DOCUMENT_FIELDS} == before, (before, app.state)
    record(fixture, name, app)


def toggle(fixture, app, code, rtl, name):
    before = {field: app.state[field] for field in DOCUMENT_FIELDS}
    saved = fixture.config.read_bytes()
    app.choose(identity(app, code, OTHER_WINDOW))
    checked(app, code, rtl)
    assert {field: app.state[field] for field in DOCUMENT_FIELDS} == before, (before, app.state)
    assert fixture.config.read_bytes() == saved, "Other Window changes live state without saving settings"
    encoding_dialog(fixture, app, code, name, capture=True)


def child_window(fixture, app, code, rtl, name):
    previous = {path.name for path in fixture.observation.iterdir()}
    saved = fixture.config.read_bytes()
    app.choose(identity(app, code, NEW_WINDOW))
    child = wait_child(fixture.observation, previous)
    try:
        assert app.process.poll() is None and child.process.pid != app.process.pid
        checked(child, code, rtl)
        assert child.state["document_path"] == "" and child.state["length"] == "0", child.state
        encoding_dialog(fixture, child, code, name)
        assert fixture.config.read_bytes() == saved, "New Window must read disk without saving the parent flag"
    finally:
        close(child)


def lifecycle(fixture):
    code = "en"
    document = fixture.directory / "RTL independent bytes 中文.txt"
    document.write_bytes(ORIGINAL_BYTES)
    settings(fixture.config, PREFERENCE[code], "WindowLayoutRTL=0\nFileWatchingMode=0\n")
    app = fixture.launch(startup=document)
    try:
        checked(app, code, False)
        assert app.state["encoding"] == "UTF-16LE" and app.state["bom"] == "1", app.state
        encoding_dialog(fixture, app, code, "import-off")
        native_edit(app.process, app.state)
        app.state = wait_state(app.folder, app.process, lambda state: state["dirty"] == "1")
        assert app.state["can_undo"] == "1", app.state
        app.choose(identity(app, code, UNDO))
        assert app.state["can_redo"] == "1" and app.state["dirty"] == "0", app.state
        toggle(fixture, app, code, True, "toggle-on-redo-available")
        app.choose(identity(app, code, REDO))
        fixture.dialogs.key(
            app,
            "ctrl+a",
            expected_state={"selection_start": "0", "selection_end": str(len(("X" + ORIGINAL_TEXT).encode("utf-8")))},
        )
        toggle(fixture, app, code, False, "toggle-off-selected")
        toggle(fixture, app, code, True, "toggle-on-selected")
        app.send("save")
        assert document.read_bytes() == EDITED_BYTES, "Layout retains actual UTF-16LE BOM, text order and CRLF bytes"
        app.choose(identity(app, code, UNDO))
        app.send("save")
        assert document.read_bytes() == ORIGINAL_BYTES, "Undo after flag changes restores the original document"
        app.choose(identity(app, code, REDO))
        app.send("save")
        assert document.read_bytes() == EDITED_BYTES, "Redo after flag changes restores the exact edited bytes"
        disk(fixture, False, code)
        child_window(fixture, app, code, False, "unsaved-parent-on-child-off")
        checked(app, code, True)
        app.choose(identity(app, code, SAVE_SETTINGS_NOW))
        disk(fixture, True, code)
        assert not read_settings(fixture.config)["Settings"].getboolean("SaveSettings"), (
            "Explicit save keeps auto-save off"
        )
        child_window(fixture, app, code, True, "explicit-save-parent-on-child-on")
        toggle(fixture, app, code, False, "unsaved-off-before-exit")
        app.close()
    finally:
        app.stop()
    disk(fixture, True, code)
    app = fixture.launch(startup=document)
    try:
        checked(app, code, True)
        toggle(fixture, app, code, False, "reloaded-saved-on")
        app.choose(menu_id(app.state, "Save Settings On Exit"))
        app.close()
    finally:
        app.stop()
    disk(fixture, False, code)
    app = fixture.launch(startup=document)
    child = None
    try:
        checked(app, code, False)
        toggle(fixture, app, code, True, "save-on-exit-restart")
        previous = {path.name for path in fixture.observation.iterdir()}
        app.begin("menu", str(identity(app, code, RESTART)))
        assert app.process.wait(timeout=10) == 0
        child = wait_child(fixture.observation, previous)
        assert child.process.pid != app.process.pid
        checked(child, code, True)
        disk(fixture, True, code)
        assert child.state["document_path"] == str(document), child.state
        assert child.state["encoding"] == "UTF-16LE" and child.state["bom"] == "1", child.state
        encoding_dialog(fixture, child, code, "restart-child-saved-on")
        assert document.read_bytes() == EDITED_BYTES
    finally:
        app.stop()
        if child is not None:
            close(child)
    print(
        "PASS: disk/live child state, explicit save with auto-save off, exit off/on, restart and document history/bytes",
        flush=True,
    )


def localized(fixture):
    # Focused localized persistence slices; the English case owns the full lifecycle.
    for code in ("zh_CN", "zh_TW"):
        settings(fixture.config, PREFERENCE[code], "WindowLayoutRTL=1\nFileWatchingMode=0\n")
        document = fixture.directory / (code + " 文本.txt")
        document.write_bytes(ORIGINAL_BYTES)
        app = fixture.launch(startup=document)
        try:
            checked(app, code, True)
            encoding_dialog(fixture, app, code, code + "-import-on", capture=True)
            toggle(fixture, app, code, False, code + "-toggle-off")
            app.choose(identity(app, code, SAVE_SETTINGS_NOW))
            disk(fixture, False, code)
            child_window(fixture, app, code, False, code + "-saved-off-child")
            app.send("save")
            assert document.read_bytes() == ORIGINAL_BYTES
            app.close()
        finally:
            app.stop()
        disk(fixture, False, code)
        print(
            f"PASS: {code} original RTL import, real toggle/dialog/save/new child, unchanged language and saved bytes",
            flush=True,
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", type=Path)
    parser.add_argument("--prebuilt-package", action="store_true")
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument("--scenario", choices=("lifecycle", "localized"), default="lifecycle")
    args = parser.parse_args()
    assert args.cmake_dir is not None or args.prebuilt_package
    args.evidence = args.evidence.resolve()
    args.evidence.mkdir(parents=True, exist_ok=True)
    temporary_parent = args.evidence if sys.platform == "win32" else None
    with TemporaryDirectory(prefix="other-window-rtl-", dir=temporary_parent) as name:
        # Native Windows expands 8.3 temporary aliases before reporting document paths.
        directory = Path(name).resolve()
        fixture = ThemeAcceptance(args, directory)
        try:
            {"lifecycle": lifecycle, "localized": localized}[args.scenario](fixture)
        except BaseException:
            shutil.copytree(directory, args.evidence / (args.scenario + "-failure-" + directory.name))
            raise


if __name__ == "__main__":
    main()
