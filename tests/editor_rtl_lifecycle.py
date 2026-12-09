"""Editor direction preferences through actual independent application processes."""

import argparse
import json
import shutil
from pathlib import Path

from other_window_rtl_process import DOCUMENT_FIELDS, EDITED_BYTES, ORIGINAL_BYTES
from resource_process import native_edit, wait_state
from style_theme_process import ThemeAcceptance, close
from support.app_package import menu_id, menus, read_settings, settings
from support.observed_app import wait_child
from temporary_directory import TemporaryDirectory

CAPTIONS = ("None", "Left to Right", "Right to Left")


def direction(app, mode):
    entries = menus(app.state)
    groups = [item["path"] for item in entries.values() if item["label"].replace("&", "") == "Bidirectional"]
    assert len(groups) == 1, groups
    found = [
        identity
        for identity, item in entries.items()
        if item["path"].rsplit("/", 1)[0] == groups[0] and item["label"].replace("&", "") == CAPTIONS[mode]
    ]
    assert len(found) == 1, (mode, found)
    return found[0]


def checked(app, mode):
    entries = menus(app.state)
    for option in range(len(CAPTIONS)):
        item = entries[direction(app, option)]
        assert item["checked"] == str(int(option == mode)) and item["enabled"] == "1", (mode, option, item)


def select(fixture, app, mode):
    before = {field: app.state[field] for field in DOCUMENT_FIELDS}
    saved = fixture.config.read_bytes()
    app.choose(direction(app, mode))
    checked(app, mode)
    assert {field: app.state[field] for field in DOCUMENT_FIELDS} == before, (before, app.state)
    assert fixture.config.read_bytes() == saved, "A direction choice applies live without implicitly saving preferences"


def disk(fixture, mode):
    values = read_settings(fixture.config)
    assert values["Settings"].getint("Bidirectional", fallback=0) == mode, values
    assert values["Settings"]["UnrelatedSetting"] == "keep", values
    assert values["Settings"].getboolean("EditLayoutRTL"), "Linux must preserve the inactive Windows GDI preference"


def child(fixture, parent, mode):
    previous = {path.name for path in fixture.observation.iterdir()}
    saved = fixture.config.read_bytes()
    parent.choose(menu_id(parent.state, "New Window"))
    app = wait_child(fixture.observation, previous)
    try:
        assert app.process.pid != parent.process.pid and parent.process.poll() is None
        checked(app, mode)
        assert app.state["length"] == "0" and fixture.config.read_bytes() == saved
    finally:
        close(app)


def lifecycle(fixture):
    document = fixture.directory / "Mixed RTL independent bytes.txt"
    document.write_bytes(ORIGINAL_BYTES)
    settings(fixture.config, 1033, "Bidirectional=1\nEditLayoutRTL=1\nFileWatchingMode=0\n")
    app = fixture.launch(startup=document)
    try:
        checked(app, 1)
        native_edit(app.process, app.state)
        app.state = wait_state(app.folder, app.process, lambda state: state["dirty"] == "1")
        app.choose(menu_id(app.state, "Undo"))
        assert app.state["can_redo"] == "1" and app.state["dirty"] == "0"
        select(fixture, app, 2)
        app.choose(menu_id(app.state, "Redo"))
        app.send("save")
        assert document.read_bytes() == EDITED_BYTES
        app.choose(menu_id(app.state, "Undo"))
        app.send("save")
        assert document.read_bytes() == ORIGINAL_BYTES
        app.choose(menu_id(app.state, "Redo"))
        app.send("save")
        assert document.read_bytes() == EDITED_BYTES
        disk(fixture, 1)
        child(fixture, app, 1)
        checked(app, 2)
        app.choose(menu_id(app.state, "Save Settings Now"))
        disk(fixture, 2)
        assert not read_settings(fixture.config)["Settings"].getboolean("SaveSettings")
        child(fixture, app, 2)
        select(fixture, app, 0)
        app.close()
    finally:
        app.stop()
    disk(fixture, 2)
    app = fixture.launch(startup=document)
    restarted = None
    try:
        checked(app, 2)
        select(fixture, app, 1)
        before = {field: app.state[field] for field in DOCUMENT_FIELDS}
        app.choose(menu_id(app.state, "Other Window"))
        checked(app, 1)
        assert {field: app.state[field] for field in DOCUMENT_FIELDS} == before
        app.choose(menu_id(app.state, "Save Settings On Exit"))
        previous = {path.name for path in fixture.observation.iterdir()}
        app.begin("menu", str(menu_id(app.state, "Restart")))
        assert app.process.wait(timeout=10) == 0
        restarted = wait_child(fixture.observation, previous)
        assert restarted.process.pid != app.process.pid
        checked(restarted, 1)
        disk(fixture, 1)
        assert restarted.state["encoding"] == "UTF-16LE" and restarted.state["bom"] == "1"
        assert restarted.state["document_path"] == str(document)
        assert document.read_bytes() == EDITED_BYTES
    finally:
        app.stop()
        if restarted is not None:
            close(restarted)
    (fixture.logs / "result.json").write_text(
        json.dumps({"saved_mode": 1, "saved_file_hex": document.read_bytes().hex()}, indent=2), encoding="utf-8"
    )
    print("PASS: direction live/disk independence, Save Now, exit-save off, restart, foreign GDI and Undo/Redo bytes")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", type=Path, required=True)
    parser.add_argument("--prebuilt-package", action="store_true")
    parser.add_argument("--evidence", type=Path, required=True)
    args = parser.parse_args()
    args.evidence = args.evidence.resolve()
    args.evidence.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix="editor-rtl-lifecycle-") as name:
        directory = Path(name).resolve()
        fixture = ThemeAcceptance(args, directory)
        try:
            lifecycle(fixture)
        except BaseException:
            shutil.copytree(directory, args.evidence / ("lifecycle-failure-" + directory.name))
            raise


if __name__ == "__main__":
    main()
