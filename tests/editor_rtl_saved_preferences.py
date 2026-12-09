"""One explicit F7 Save Now and verified Tools Restart preference restoration flow."""

import argparse
import configparser
import shutil
import sys
import time
from pathlib import Path

from editor_rtl_runtime_preferences import (
    BIDI_LTR,
    DIRECT2D,
    LEGACY_GDI,
    RENDERING_GROUP,
    STAGES,
    RuntimeCycle,
    Stage,
)
from editor_rtl_startup import FILE_BYTES, NATIVE_DEADLINE_SECONDS, UTF8, record
from localization_layout import screenshot_windows
from style_theme_process import ThemeAcceptance
from support.app_package import menu_id, menus
from support.observed_app import wait_child
from temporary_directory import TemporaryDirectory

VK_F7 = 0x76
SAVE_OBSERVATION_INTERVAL_SECONDS = 0.01
SAVED_PREFERENCES = {
    "EditLayoutRTL": 0,
    "RenderingTechnology": LEGACY_GDI,
    "Bidirectional": BIDI_LTR,
    "SaveSettings": 0,
}


def top_level_leaf(state, root_label, leaf_label):
    entries = menus(state)
    identity = menu_id(state, leaf_label)
    item = entries[identity]
    path = item["path"].split("/")
    assert len(path) == 2, (root_label, leaf_label, item)
    assert state[f"menu_top.{path[0]}.label"].replace("&", "") == root_label, item
    assert not any(other["path"].startswith(item["path"] + "/") for other in entries.values()), item
    assert item["enabled"] == "1", item
    return identity, item


def saved_disk(fixture, name):
    parser = configparser.ConfigParser(interpolation=None)
    parser.read_string(fixture.config.read_text(encoding="utf-16"))
    # Original EditLayoutRTL=false is a default and may be omitted by Save Now.
    values = {"EditLayoutRTL": parser.getint("Settings", "EditLayoutRTL", fallback=0)}
    for key in ("RenderingTechnology", "Bidirectional", "SaveSettings"):
        values[key] = parser.getint("Settings", key)
    record(fixture.logs / (name + ".json"), {"disk_preferences": values})
    raw = fixture.config.read_bytes()
    (fixture.logs / (name + ".ini")).write_bytes(raw)
    assert values == SAVED_PREFERENCES, ("The explicit saved tuple remains GDI/Edit0/BidiLTR1/Save0", values)
    return raw


def save_now(fixture, cycle):
    native, app = cycle.native, cycle.app
    native.activate_editor()
    identity, item = top_level_leaf(app.state, "Settings", "Save Settings Now")
    assert item["label"].partition("\t")[2] == "F7", item
    assert app.process.poll() is None, "Only the original live process receives explicit F7"
    native.trace("verified-save-now-f7-intent", wx_id=identity, item=item, pid=cycle.pid)
    native.key(VK_F7)
    native.state()
    # Observe actual F7 completion within the existing native deadline.
    started = time.monotonic()
    deadline = started + NATIVE_DEADLINE_SECONDS
    observations = []
    while True:
        parser = configparser.ConfigParser(interpolation=None)
        parser.read_string(fixture.config.read_text(encoding="utf-16"))
        values = {"EditLayoutRTL": parser.getint("Settings", "EditLayoutRTL", fallback=0)}
        for key in ("RenderingTechnology", "Bidirectional", "SaveSettings"):
            values[key] = parser.getint("Settings", key)
        observations.append({"elapsed_seconds": time.monotonic() - started, "values": values})
        if values == SAVED_PREFERENCES or time.monotonic() >= deadline:
            break
        time.sleep(SAVE_OBSERVATION_INTERVAL_SECONDS)
    record(fixture.logs / "f7-completion-observation.json", observations)
    saved = saved_disk(fixture, "07-explicit-f7-disk")
    # Rebase only after this deliberate save has independently proved the tuple.
    # RuntimeCycle's unchanged checks still reject subsequent implicit writes.
    cycle.ini_before = saved
    cycle.check(Stage("08-after-explicit-f7", LEGACY_GDI, False, BIDI_LTR, False))


def intentional_restart(fixture, cycle):
    app, native = cycle.app, cycle.native
    assert app.process.poll() is None, "Restart intent must target the still-owned original process"
    identity, item = top_level_leaf(app.state, "Tools", "Restart")
    previous = {path.name for path in fixture.observation.iterdir()}
    record(
        fixture.logs / "09-verified-tools-restart-intent.json",
        {
            "pid": cycle.pid,
            "frame_handle": native.frame,
            "editor_handle": native.editor,
            "canonical_root": "Tools",
            "canonical_leaf": "Restart",
            "wx_id": identity,
            "item": item,
            "previous_observer_children": sorted(previous),
        },
    )
    # Only this explicit verified leaf skips the old PID's trailing state ACK.
    # Native.menu still verifies every MII/highlight/child/leaf ID before Enter.
    native.menu(identity, acknowledge=False)
    assert app.process.wait(timeout=NATIVE_DEADLINE_SECONDS) == 0, (
        "Verified Tools Restart exits the original PID normally"
    )
    # Existing lifecycle seam: only new PID folders in this case's observer root
    # after the verified action are eligible. Never follow an unexpected exit.
    restarted = wait_child(fixture.observation, previous)
    try:
        assert restarted.process.pid != cycle.pid, "Only verified Tools Restart permits a replacement PID"
        assert restarted.folder.parent == fixture.observation and restarted.folder.name == str(restarted.process.pid)
        assert restarted.folder.name not in previous, "The observed process is new to this owned restart action"
        assert restarted.state["shown"] == "1" and restarted.process.poll() is None, restarted.state
        record(
            fixture.logs / "10-tools-restart-handoff.json",
            {
                "old_pid": cycle.pid,
                "old_exit": app.process.returncode,
                "new_pid": restarted.process.pid,
                "observer_folder": str(restarted.folder),
                "new_frame_handle": restarted.state["frame_handle"],
                "new_editor_handle": restarted.state["editor_handle"],
                "state": restarted.state,
            },
        )
    except BaseException:
        restarted.stop()
        raise
    return restarted


def saved_preferences(fixture):
    document = fixture.directory / "saved-preferences.txt"
    document.write_bytes(FILE_BYTES)
    fixture.config.write_text(
        "[Settings]\nSaveSettings=0\nWarnLineEndings=0\nFileWatchingMode=0\nWordWrap=0\n"
        "ShowLineNumbers=0\nShowBookmarkMargin=0\nShowCodeFolding=0\n"
        "EditLayoutRTL=1\nRenderingTechnology=1\nBidirectional=2\n"
        "[Settings2]\nUILanguage=1033\n[Styles]\nStyleTheme=0\n"
        "[Global Styles]\nDefault Text Style=font:Segoe UI; size:16; fore:#000000; back:#FFFFFF\n",
        encoding="utf-16",
        newline="\r\n",
    )
    imported_ini = fixture.config.read_bytes()
    apps = []
    current = None
    try:
        current = fixture.launch(startup=document)
        apps.append(current)
        assert current.state["encoding"] == "UTF-16LE" and current.state["bom"] == "1", current.state
        assert current.state["length"] == str(len(UTF8)), current.state
        first = RuntimeCycle(fixture, current, document)
        assert first.ini_before == imported_ini, "Startup does not implicitly save imported preferences"
        first.check(STAGES[0])
        # GDI/EditOFF -> Direct2D/RTL2 -> LTR1 -> GDI0, remembering EditOFF/LTR1.
        for stage in STAGES[1:6]:
            first.choose(stage)
        save_now(fixture, first)
        current = intentional_restart(fixture, first)
        apps.append(current)
        saved_disk(fixture, "11-restarted-disk")
        restarted = RuntimeCycle(fixture, current, document)
        assert restarted.document_before == first.document_before, (
            "Actual Restart preserves document/encoding/history state"
        )
        restarted.check(Stage("12-restarted-gdi-edit-off-remembers-ltr", LEGACY_GDI, False, BIDI_LTR, False))
        restarted.choose(
            Stage("13-dwrite-restores-saved-ltr", DIRECT2D, False, BIDI_LTR, False, (RENDERING_GROUP, "Direct2D"))
        )
        saved_disk(fixture, "14-live-dwrite-does-not-save-over-gdi")
        assert current.process.poll() is None, (
            "The restarted child remains the same process until explicit normal close"
        )
        current.close()  # Save0: live Direct2D must not replace saved GDI0.
        saved_disk(fixture, "15-save0-normal-close-keeps-selected-gdi")
        assert document.read_bytes() == FILE_BYTES, "Restart and normal close preserve exact UTF-16LE BOM file bytes"
        record(
            fixture.logs / "result.json",
            {
                "classification": "RTL_SAVED_PREFERENCES_PASS",
                "save_action": "verified F7 Save Settings Now",
                "restart_action": "verified real Tools/Restart leaf; no observer menu invocation",
                "old_pid": first.pid,
                "old_exit": first.app.process.returncode,
                "restarted_pid": restarted.pid,
                "restarted_normal_exit": current.process.returncode,
                "saved_preferences": SAVED_PREFERENCES,
                "final_live_technology_before_close": DIRECT2D,
                "document_hex": document.read_bytes().hex(),
            },
        )
    except BaseException as error:
        if current is not None:
            try:
                screenshot_windows(
                    fixture.dialogs.user,
                    int(current.state["frame_handle"]),
                    fixture.logs / "failure-native.png",
                    presented=True,
                )
                record(fixture.logs / "failure-state.json", current.state)
            except Exception as capture_error:
                error.add_note(f"Saved preference failure capture: {capture_error!r}")
        raise
    finally:
        for app in apps:
            app.stop()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", type=Path)
    parser.add_argument("--prebuilt-package", action="store_true")
    parser.add_argument("--evidence", type=Path, required=True)
    args = parser.parse_args()
    assert sys.platform == "win32", "Explicit GDI/Direct2D Save Now and Tools Restart preferences are Windows-only"
    assert args.cmake_dir is not None or args.prebuilt_package
    args.evidence = args.evidence.resolve()
    args.evidence.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix="editor-rtl-saved-preferences-", dir=args.evidence) as name:
        directory = Path(name).resolve()
        fixture = ThemeAcceptance(args, directory)
        try:
            saved_preferences(fixture)
        except BaseException:
            shutil.copytree(directory, args.evidence / ("saved-preferences-failure-" + directory.name))
            raise
    print(
        "PASS: explicit F7 saves the selected GDI tuple, real Tools Restart restores it, Save0 retains it", flush=True
    )


if __name__ == "__main__":
    main()
