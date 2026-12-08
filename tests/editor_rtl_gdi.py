"""Entry slice: restore the saved GDI editor mirror after a real renderer choice."""

import argparse
import ctypes
import shutil
import sys
from ctypes import wintypes as w
from pathlib import Path

from editor_rtl_startup import FILE_BYTES, Native, record
from localization_layout import screenshot_windows
from localization_package import menu_id, menus
from style_theme_process import ThemeAcceptance
from temporary_directory import TemporaryDirectory

GWL_EXSTYLE = -20
WS_EX_LAYOUTRTL = 0x00400000
DOCUMENT_FIELDS = (
    "length",
    "dirty",
    "encoding",
    "bom",
    "document_path",
    "caret_position",
    "selection_start",
    "selection_end",
    "can_undo",
    "can_redo",
)


def caption(item):
    return item["label"].split("\t", 1)[0].replace("&", "")


def entry_red(fixture, state, reason):
    record(
        fixture.logs / "entry-result.json",
        {
            "scope": "GDI mirror entry only",
            "classification": "ENTRY_RED",
            "reason": reason,
            "state": state,
            "geometry_validated": False,
        },
    )
    raise AssertionError("ENTRY RED: " + reason)


def restore_entry(fixture):
    document = fixture.directory / "gdi-restore.txt"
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
    app = fixture.launch(startup=document)
    try:
        record(fixture.logs / "startup-dwrite.json", app.state)
        assert app.state["technology"] == "1" and app.state["bidirectional"] == "2", app.state
        assert app.state["editor_layout_direction"] == "ltr", "DirectWrite deactivates the saved GDI mirror"
        assert app.state["encoding"] == "UTF-16LE" and app.state["bom"] == "1", app.state
        before = {field: app.state[field] for field in DOCUMENT_FIELDS}
        native = Native(fixture, app)
        # Native.menu validates every highlighted target and the actual leaf ID.
        # It sends real keys; this slice never invokes the parent startup/raster scenario.
        native.menu(menu_id(app.state, "Legacy GDI"))
        native.state({"technology": 0, "bidirectional": 0})
        assert app.state["technology"] == "0" and app.state["bidirectional"] == "0", "Actual GDI has core bidi disabled"
        assert menus(app.state)[menu_id(app.state, "Legacy GDI")]["checked"] == "1", (
            "The actual renderer and native menu agree before checking the Edit Window entry"
        )
        record(fixture.logs / "after-native-gdi-choice.json", app.state)
        entries = menus(app.state)
        groups = [(identity, item) for identity, item in entries.items() if caption(item) == "RTL Layout (GDI)"]
        if len(groups) != 1:
            entry_red(fixture, app.state, "Advanced Settings must expose the canonical RTL Layout (GDI) group")
        _, group = groups[0]
        children = {item["path"]: item for item in entries.values() if item["path"].rsplit("/", 1)[0] == group["path"]}
        edits = [item for item in children.values() if caption(item) == "Edit Window"]
        if len(edits) != 1:
            entry_red(
                fixture, app.state, "RTL Layout (GDI) > Edit Window is missing after the native Legacy GDI choice"
            )
        edit = edits[0]
        # Pinned Notepad4 89b8b36e src/Notepad4.rc: Edit Window precedes Other Window.
        assert edit["path"] == group["path"] + "/0", "Edit Window occupies the first original RTL group slot"
        assert caption(children[group["path"] + "/1"]) == "Other Window", (
            "Other Window remains immediately after Edit Window"
        )
        assert edit["enabled"] == "1" and edit["checked"] == "1", "GDI restores the imported EditLayoutRTL=1 preference"
        native.user.GetWindowLongPtrW.argtypes = [w.HWND, ctypes.c_int]
        native.user.GetWindowLongPtrW.restype = w.LPARAM
        editor = int(app.state["editor_handle"])
        ctypes.set_last_error(0)
        extended_style = native.user.GetWindowLongPtrW(editor, GWL_EXSTYLE)
        if not extended_style and ctypes.get_last_error():
            raise ctypes.WinError(ctypes.get_last_error())
        assert extended_style & WS_EX_LAYOUTRTL, "Restored GDI Edit Window preference mirrors the actual native HWND"
        assert {field: app.state[field] for field in DOCUMENT_FIELDS} == before, (
            "Renderer choice retains document state"
        )
        assert document.read_bytes() == FILE_BYTES, "Renderer choice retains the exact original UTF-16LE BOM file bytes"
        assert fixture.config.read_bytes() == imported_ini, (
            "The real renderer choice does not implicitly save preferences"
        )
        screenshot_windows(native.user, native.frame, fixture.logs / "gdi-mirror-entry.png", presented=True)
        record(
            fixture.logs / "entry-result.json",
            {
                "scope": "GDI mirror entry only",
                "classification": "ENTRY_STATE_PASS",
                "native_editor_exstyle": extended_style,
                "geometry_validated": False,
                "hit_copy_save_validated": False,
                "state": app.state,
            },
        )
        app.close()
    except BaseException as error:
        try:
            screenshot_windows(
                fixture.dialogs.user,
                int(app.state["frame_handle"]),
                fixture.logs / "failure-native.png",
                presented=True,
            )
            record(fixture.logs / "failure-state.json", app.state)
        except Exception as capture_error:
            error.add_note(f"GDI entry failure capture: {capture_error!r}")
        raise
    finally:
        app.stop()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", type=Path)
    parser.add_argument("--prebuilt-package", action="store_true")
    parser.add_argument("--evidence", type=Path, required=True)
    args = parser.parse_args()
    assert sys.platform == "win32", "GDI Edit Window is a Windows native entry"
    assert args.cmake_dir is not None or args.prebuilt_package
    args.evidence = args.evidence.resolve()
    args.evidence.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix="editor-rtl-gdi-", dir=args.evidence) as name:
        directory = Path(name).resolve()
        fixture = ThemeAcceptance(args, directory)
        try:
            restore_entry(fixture)
        except BaseException:
            shutil.copytree(directory, args.evidence / ("entry-failure-" + directory.name))
            raise
    print("PASS: GDI entry and restored preference state only; independent mirror geometry remains pending", flush=True)


if __name__ == "__main__":
    main()
