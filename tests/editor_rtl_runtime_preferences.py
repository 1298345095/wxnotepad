"""Independent RTL runtime preferences, Save0 normal close and explicit fresh launch."""

import argparse
import configparser
import ctypes
import shutil
import sys
from ctypes import wintypes as w
from dataclasses import asdict, dataclass
from pathlib import Path

from editor_rtl_gdi import DOCUMENT_FIELDS, GWL_EXSTYLE, WS_EX_LAYOUTRTL, caption
from editor_rtl_startup import FILE_BYTES, UTF8, Native, record
from localization_layout import screenshot_windows
from localization_package import menu_id, menus
from style_theme_process import ThemeAcceptance
from temporary_directory import TemporaryDirectory

LEGACY_GDI = 0
DIRECT2D = 1
BIDI_DISABLED = 0
BIDI_LTR = 1
BIDI_RTL = 2
RENDERING_GROUP = "Rendering Technology"
GDI_GROUP = "RTL Layout (GDI)"
BIDI_GROUP = "Bidirectional (Direct2D)"
DISK_PREFERENCES = {"EditLayoutRTL": 1, "RenderingTechnology": 1, "Bidirectional": 2, "SaveSettings": 0}
CANONICAL_GROUPS = {
    RENDERING_GROUP: ("Legacy GDI", "Direct2D"),
    GDI_GROUP: ("Edit Window", "Other Window"),
    BIDI_GROUP: ("None", "Left to Right", "Right to Left"),
}


@dataclass(frozen=True)
class Stage:
    name: str
    technology: int
    edit_rtl: bool
    remembered_bidi: int
    mirror: bool
    command: tuple[str, str] | None = None


STAGES = (
    Stage("01-startup", DIRECT2D, True, BIDI_RTL, False),
    Stage("02-gdi-imported", LEGACY_GDI, True, BIDI_RTL, True, (RENDERING_GROUP, "Legacy GDI")),
    Stage("03-gdi-edit-off", LEGACY_GDI, False, BIDI_RTL, False, (GDI_GROUP, "Edit Window")),
    Stage("04-dwrite-restores-rtl", DIRECT2D, False, BIDI_RTL, False, (RENDERING_GROUP, "Direct2D")),
    Stage("05-dwrite-choose-ltr", DIRECT2D, False, BIDI_LTR, False, (BIDI_GROUP, "Left to Right")),
    Stage("06-gdi-keeps-edit-off", LEGACY_GDI, False, BIDI_LTR, False, (RENDERING_GROUP, "Legacy GDI")),
    Stage("07-dwrite-restores-ltr", DIRECT2D, False, BIDI_LTR, False, (RENDERING_GROUP, "Direct2D")),
)


def canonical_menus(state):
    """Resolve actual canonical Settings/Advanced groups, including child slots."""
    entries = menus(state)
    advanced = entries[menu_id(state, "Advanced Settings")]
    root = advanced["path"].split("/")[0]
    assert state[f"menu_top.{root}.label"].replace("&", "") == "Settings", advanced
    result = {}
    for group_name, labels in CANONICAL_GROUPS.items():
        group = entries[menu_id(state, group_name)]
        assert group["path"].rsplit("/", 1)[0] == advanced["path"], group
        children = {
            item["path"]: {"identity": identity, **item}
            for identity, item in entries.items()
            if item["path"].rsplit("/", 1)[0] == group["path"]
        }
        assert len(children) == len(labels), (group_name, children)
        result[group_name] = {}
        for index, label in enumerate(labels):
            item = children[group["path"] + f"/{index}"]
            assert caption(item) == label, (group_name, index, item)
            result[group_name][label] = item
    return result


def disk_preferences(path):
    # Read the actual UTF-16 INI independently of the product settings loader.
    parser = configparser.ConfigParser(interpolation=None)
    parser.read_string(path.read_text(encoding="utf-16"))
    return {key: parser.getint("Settings", key) for key in DISK_PREFERENCES}


class RuntimeCycle:
    def __init__(self, fixture, app, document):
        self.fixture, self.app, self.document = fixture, app, document
        self.native = Native(fixture, app)
        self.pid = app.process.pid
        self.document_before = {key: app.state[key] for key in DOCUMENT_FIELDS}
        self.ini_before = fixture.config.read_bytes()
        self.native.user.GetWindowLongPtrW.argtypes = [w.HWND, ctypes.c_int]
        self.native.user.GetWindowLongPtrW.restype = w.LPARAM
        self.native.user.GetWindowThreadProcessId.argtypes = [w.HWND, ctypes.POINTER(w.DWORD)]
        self.native.user.GetWindowThreadProcessId.restype = w.DWORD

    def check(self, stage):
        app, native = self.app, self.native
        assert app.process.poll() is None, "A runtime menu transition must not exit or replace the owned process"
        effective_bidi = BIDI_DISABLED if stage.technology == LEGACY_GDI else stage.remembered_bidi
        native.state({"technology": stage.technology, "bidirectional": effective_bidi})
        assert app.process.pid == self.pid and app.process.poll() is None, "No implicit relaunch or child following"
        assert int(app.state["editor_handle"]) == native.editor, "Runtime cycle retains the editor HWND"
        assert int(app.state["frame_handle"]) == native.frame, "Runtime cycle retains the frame HWND"
        owner = w.DWORD()
        assert native.user.GetWindowThreadProcessId(native.editor, ctypes.byref(owner))
        assert owner.value == self.pid, "The native editor still belongs to the original process"
        ctypes.set_last_error(0)
        style = native.user.GetWindowLongPtrW(native.editor, GWL_EXSTYLE)
        if not style and ctypes.get_last_error():
            raise ctypes.WinError(ctypes.get_last_error())
        items = canonical_menus(app.state)
        record(
            self.fixture.logs / (stage.name + ".json"),
            {
                "expected": asdict(stage),
                "pid": self.pid,
                "native_editor_exstyle": style,
                "menus": items,
                "state": app.state,
            },
        )
        assert bool(style & WS_EX_LAYOUTRTL) == stage.mirror, (stage, style)
        assert app.state["editor_layout_direction"] == ("rtl" if stage.mirror else "ltr"), app.state
        assert int(app.state["technology"]) == stage.technology, app.state
        assert int(app.state["bidirectional"]) == effective_bidi, app.state
        for technology, label in ((LEGACY_GDI, "Legacy GDI"), (DIRECT2D, "Direct2D")):
            item = items[RENDERING_GROUP][label]
            assert item["enabled"] == "1" and item["checked"] == str(int(technology == stage.technology)), item
        edit = items[GDI_GROUP]["Edit Window"]
        assert edit["enabled"] == str(int(stage.technology == LEGACY_GDI)), edit
        assert edit["checked"] == str(int(stage.edit_rtl)), edit
        for mode, label in ((BIDI_DISABLED, "None"), (BIDI_LTR, "Left to Right"), (BIDI_RTL, "Right to Left")):
            item = items[BIDI_GROUP][label]
            assert item["enabled"] == str(int(stage.technology == DIRECT2D)), item
            # GDI has effective bidi0 but keeps its independent remembered radio.
            assert item["checked"] == str(int(mode == stage.remembered_bidi)), item
        save = menus(app.state)[menu_id(app.state, "Save Settings On Exit")]
        assert save["checked"] == "0", "This case always has Save Settings On Exit disabled"
        assert {key: app.state[key] for key in DOCUMENT_FIELDS} == self.document_before, (
            "Renderer and mode choices preserve document state",
            app.state,
        )
        assert self.document.read_bytes() == FILE_BYTES, "Runtime choices preserve exact UTF-16LE BOM file bytes"
        assert self.fixture.config.read_bytes() == self.ini_before, "Runtime choices do not implicitly save the INI"

    def choose(self, stage):
        group, label = stage.command
        item = canonical_menus(self.app.state)[group][label]
        assert item["enabled"] == "1", (stage, item)
        assert self.app.process.poll() is None, "Only the original owned process may receive the verified menu action"
        self.native.menu(item["identity"])
        self.check(stage)

    def close(self, name):
        assert self.app.process.poll() is None, "Normal close must be requested explicitly"
        self.app.close()  # Existing normal-close path waits 10s and requires exit0.
        preferences = disk_preferences(self.fixture.config)
        record(
            self.fixture.logs / (name + ".json"),
            {
                "pid": self.pid,
                "exit_code": self.app.process.returncode,
                "disk_preferences": preferences,
                "policy": "Save0 preserves the original three preferences; window-position INI writes are independent",
            },
        )
        (self.fixture.logs / (name + ".ini")).write_bytes(self.fixture.config.read_bytes())
        assert preferences == DISK_PREFERENCES, ("Save0 normal close does not persist runtime preferences", preferences)
        assert self.document.read_bytes() == FILE_BYTES, "Normal close preserves the original document bytes"


def runtime_preferences(fixture):
    document = fixture.directory / "runtime-preferences.txt"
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
        assert first.ini_before == imported_ini, "Startup must not save imported preferences implicitly"
        first.check(STAGES[0])
        for stage in STAGES[1:]:
            first.choose(stage)
        first.close("08-save0-normal-close")

        # A new process is expected only at this explicit launch after exit0.
        # No Tools Restart command or replacement-child discovery is involved.
        current = fixture.launch(startup=document)
        apps.append(current)
        assert current.process.pid != first.pid, "This fixture explicitly starts a fresh process after normal close"
        relaunched = RuntimeCycle(fixture, current, document)
        assert relaunched.document_before == first.document_before, "Fresh launch restores the original document state"
        relaunched.check(Stage("09-explicit-launch-original-prefs", DIRECT2D, True, BIDI_RTL, False))
        relaunched.close("10-relaunched-normal-close")
        record(
            fixture.logs / "result.json",
            {
                "classification": "RTL_RUNTIME_PREFERENCES_PASS",
                "runtime_stages": len(STAGES),
                "first_pid": first.pid,
                "explicit_fresh_pid": relaunched.pid,
                "disk_preferences": disk_preferences(fixture.config),
                "saved_document_hex": document.read_bytes().hex(),
                "tools_restart_validated": False,
                "save_now_validated": False,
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
                error.add_note(f"Runtime preference failure capture: {capture_error!r}")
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
    assert sys.platform == "win32", "Independent GDI/Direct2D runtime preferences are Windows-only"
    assert args.cmake_dir is not None or args.prebuilt_package
    args.evidence = args.evidence.resolve()
    args.evidence.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix="editor-rtl-runtime-preferences-", dir=args.evidence) as name:
        directory = Path(name).resolve()
        fixture = ThemeAcceptance(args, directory)
        try:
            runtime_preferences(fixture)
        except BaseException:
            shutil.copytree(directory, args.evidence / ("preferences-failure-" + directory.name))
            raise
    print("PASS: independent RTL runtime preferences and Save0 normal-close/explicit-launch restoration", flush=True)


if __name__ == "__main__":
    main()
