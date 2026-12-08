"""One GDI mirror geometry slice: independent SDK positions and real physical input."""

import argparse
import ctypes
import hashlib
import json
import shutil
import subprocess
import sys
import time
from ctypes import wintypes as w
from pathlib import Path

from editor_rtl_gdi import DOCUMENT_FIELDS, GWL_EXSTYLE, WS_EX_LAYOUTRTL
from editor_rtl_startup import (
    BYTE_BOUNDARIES,
    CARET_ROUNDING_TOLERANCE_PIXELS,
    FILE_BYTES,
    NATIVE_DEADLINE_SECONDS,
    UTF8,
    GuiInfo,
    Input,
    Mouse,
    Native,
    record,
    text_viewport,
)
from localization_layout import screenshot_windows
from localization_package import menu_id, menus
from native_windows import read_unicode_clipboard
from style_theme_process import ThemeAcceptance
from temporary_directory import TemporaryDirectory

MOUSEEVENTF_LEFTDOWN = 0x0002
MOUSEEVENTF_LEFTUP = 0x0004
LAYOUT_RTL = 0x00000001


class MirroredNative(Native):
    """Keep raw caret coordinates separate from mapped physical screen points."""

    def __init__(self, fixture, app):
        super().__init__(fixture, app)
        self.user.MapWindowPoints.argtypes = [w.HWND, w.HWND, ctypes.POINTER(w.POINT), w.UINT]
        self.user.MapWindowPoints.restype = ctypes.c_int
        self.user.GetWindowLongPtrW.argtypes = [w.HWND, ctypes.c_int]
        self.user.GetWindowLongPtrW.restype = w.LPARAM
        self.initial_editor = self.editor

    def same_mirrored_editor(self):
        assert int(self.app.state["editor_handle"]) == self.initial_editor, "Renderer retains the actual editor HWND"
        ctypes.set_last_error(0)
        style = self.user.GetWindowLongPtrW(self.editor, GWL_EXSTYLE)
        if not style and ctypes.get_last_error():
            raise ctypes.WinError(ctypes.get_last_error())
        assert style & WS_EX_LAYOUTRTL, "Observe the actual mirrored editor HWND"
        assert self.app.state["editor_layout_direction"] == "rtl", self.app.state
        assert self.app.state["technology"] == "0" and self.app.state["bidirectional"] == "0", self.app.state
        return style

    def screen_point(self, x, y):
        point = w.POINT(x, y)
        ctypes.set_last_error(0)
        result = self.user.MapWindowPoints(self.editor, None, ctypes.byref(point), 1)
        if not result and ctypes.get_last_error():
            raise ctypes.WinError(ctypes.get_last_error())
        return {"x": point.x, "y": point.y}

    def physical_client(self):
        bounds = w.RECT()
        assert self.user.GetClientRect(self.editor, ctypes.byref(bounds))
        near = self.screen_point(bounds.left, bounds.top)
        far = self.screen_point(bounds.right, bounds.bottom)
        assert near["x"] > far["x"], ("Mirrored client x increases physically left", near, far)
        assert near["x"] - far["x"] == bounds.right, (bounds.right, near, far)
        return {
            "left": min(near["x"], far["x"]),
            "top": min(near["y"], far["y"]),
            "width": bounds.right,
            "height": bounds.bottom,
            "mapped_near": near,
            "mapped_far": far,
        }

    def physical_caret(self):
        self.same_mirrored_editor()
        info = GuiInfo()
        info.size = ctypes.sizeof(info)
        thread = self.user.GetWindowThreadProcessId(self.editor, None)
        assert self.user.GetGUIThreadInfo(thread, ctypes.byref(info))
        assert info.focus == self.editor and info.caret == self.editor, "Read the actual owned editor caret"
        raw = info.bounds
        near = self.screen_point(raw.left, raw.top)
        far = self.screen_point(raw.right, raw.bottom)
        client_to_screen = w.POINT(raw.left, raw.top)
        assert self.user.ClientToScreen(self.editor, ctypes.byref(client_to_screen))
        return {
            "raw_logical_rect": [raw.left, raw.top, raw.right, raw.bottom],
            "mapped_logical_left_top": near,
            "mapped_logical_right_bottom": far,
            "physical_rect": [
                min(near["x"], far["x"]),
                min(near["y"], far["y"]),
                max(near["x"], far["x"]),
                max(near["y"], far["y"]),
            ],
            "client_to_screen_left_top": [client_to_screen.x, client_to_screen.y],
        }

    def click_screen(self, x, y):
        # Coordinates already came from the independent mirrored SDK HWND.
        # Calling the inherited client click helper here would transform twice.
        assert self.user.SetCursorPos(x, y)
        events = []
        for flags in (MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_LEFTUP):
            event = Input(kind=0)
            event.payload.mouse = Mouse(0, 0, 0, flags, 0, 0)
            events.append(event)
        self.packet(events)


def geometry(fixture, args):
    document = fixture.directory / "gdi-mirror.txt"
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
        assert app.state["editor_layout_direction"] == "ltr", app.state
        assert app.state["encoding"] == "UTF-16LE" and app.state["bom"] == "1", app.state
        assert app.state["length"] == str(len(UTF8)), app.state
        before = {field: app.state[field] for field in DOCUMENT_FIELDS}
        native = MirroredNative(fixture, app)
        native.menu(menu_id(app.state, "Legacy GDI"))
        native.state({"technology": 0, "bidirectional": 0})
        assert menus(app.state)[menu_id(app.state, "Legacy GDI")]["checked"] == "1", app.state
        assert {field: app.state[field] for field in DOCUMENT_FIELDS} == before, "Renderer choice preserves document"
        extended_style = native.same_mirrored_editor()
        assert app.state["font_name_at_caret"] == "Segoe UI" and app.state["font_size_fractional_at_caret"] == "1600"
        client = native.physical_client()
        text_left, text_width, margins = text_viewport(app.state, client["width"])
        native.trace("before-independent-gdi-reference")
        reference_run = subprocess.run(
            [
                str(args.reference.resolve()),
                app.state["dpi"],
                str(client["width"]),
                str(client["height"]),
                str(text_left),
                str(text_left + text_width),
                str(client["left"]),
                str(client["top"]),
            ],
            capture_output=True,
            text=True,
            encoding="utf-8",
            check=False,
            timeout=NATIVE_DEADLINE_SECONDS,
            creationflags=subprocess.CREATE_NO_WINDOW,
        )
        record(
            fixture.logs / "independent-gdi-process.json",
            {"returncode": reference_run.returncode, "stdout": reference_run.stdout, "stderr": reference_run.stderr},
        )
        native.trace("after-independent-gdi-reference")
        reference_run.check_returncode()
        reference = json.loads(reference_run.stdout)
        record(fixture.logs / "independent-gdi.json", reference)
        assert reference["hidden"] and reference["dc_layout"] & LAYOUT_RTL, reference
        assert len(reference["carets"]) == len(BYTE_BOUNDARIES), reference
        assert [row["utf16"] for row in reference["carets"]] == list(range(len(BYTE_BOUNDARIES)))
        assert [row["utf16"] for row in reference["probes"]] == list(range(len(BYTE_BOUNDARIES) - 1))
        record(
            fixture.logs / "oracle-input.json",
            {
                "file_hex": FILE_BYTES.hex(),
                "utf8_hex": UTF8.hex(),
                "byte_boundaries": BYTE_BOUNDARIES,
                "font": "Segoe UI",
                "points": 16,
                "dpi": app.state["dpi"],
                "client": client,
                "text_left": text_left,
                "text_width": text_width,
                "numbered_margins": margins,
                "reference_sha256": hashlib.sha256(args.reference.read_bytes()).hexdigest(),
                "caret_tolerance_pixels": CARET_ROUNDING_TOLERANCE_PIXELS,
                "native_editor_exstyle": extended_style,
                "initial_editor_handle": native.initial_editor,
                "expected_origin": "independent mirrored SDK HWND coordinates translated by physical client bounds; no caret fitting",
                "scope": "12 physical caret points, physical clicks, logical copy and exact save; no full pixel oracle",
                "ime_actions": "No IME composition, commit or cancel APIs/messages are sent by this fixture or reference",
            },
        )
        native.activate_editor()
        assert native.physical_client() == client, "Independent reference leaves the native viewport in place"
        native.key(0x24, 0x11)
        native.state({"caret_position": 0, "selection_start": 0, "selection_end": 0})
        observations = []
        for index, byte in enumerate(BYTE_BOUNDARIES):
            if index:
                native.key(0x27)
                native.state({"caret_position": byte, "selection_start": byte, "selection_end": byte})
            actual = native.physical_caret()
            expected_x = client["left"] + reference["carets"][index]["physical_x"]
            observations.append({"utf8_byte": byte, "actual": actual, "expected_physical_x": expected_x})
        record(fixture.logs / "native-physical-caret-geometry.json", observations)
        screenshot_windows(native.user, native.frame, fixture.logs / "gdi-mirror-native-layout.png", presented=True)
        assert all(
            abs(row["actual"]["mapped_logical_left_top"]["x"] - row["expected_physical_x"])
            <= CARET_ROUNDING_TOLERANCE_PIXELS
            for row in observations
        ), ("Native physical caret positions match independent mirrored GDI HWND/DC", observations)
        clicks = []
        for probe in reference["probes"]:
            byte = BYTE_BOUNDARIES[probe["utf16"]]
            x, y = client["left"] + probe["physical_x"], client["top"] + probe["physical_y"]
            native.click_screen(x, y)
            native.state({"caret_position": byte, "selection_start": byte, "selection_end": byte})
            native.same_mirrored_editor()
            clicks.append({"reference": probe, "screen": [x, y], "actual_byte": app.state["caret_position"]})
        record(fixture.logs / "native-physical-clicks.json", clicks)
        probe = next(probe for probe in reference["probes"] if probe["utf16"] == 4)
        native.click_screen(client["left"] + probe["physical_x"], client["top"] + probe["physical_y"])
        native.state({"caret_position": 4, "selection_start": 4, "selection_end": 4})
        for _ in range(3):
            native.key(0x27, 0x10)
        native.state({"selection_start": 4, "selection_end": 10})
        previous = native.user.GetClipboardSequenceNumber()
        native.key(ord("C"), 0x11)
        deadline = time.monotonic() + NATIVE_DEADLINE_SECONDS
        while native.user.GetClipboardSequenceNumber() == previous and time.monotonic() < deadline:
            time.sleep(0.02)
        assert native.user.GetClipboardSequenceNumber() != previous, "Native Ctrl+C publishes a fresh clipboard offer"
        copied = read_unicode_clipboard(native.user, native.kernel)
        assert copied == "\u05d0\u05d1\u05d2", ("Copy retains logical Hebrew order under GDI mirroring", copied)
        screenshot_windows(native.user, native.frame, fixture.logs / "gdi-mirror-native-selection.png", presented=True)
        native.key(ord("S"), 0x11)
        native.state()
        native.same_mirrored_editor()
        assert document.read_bytes() == FILE_BYTES, "Native Save retains exact UTF-16LE BOM and logical bytes"
        assert fixture.config.read_bytes() == imported_ini, "No implicit preference save"
        record(
            fixture.logs / "result.json",
            {
                "classification": "GDI_GEOMETRY_PASS",
                "native_physical_caret_points": len(observations),
                "physical_clicks": len(clicks),
                "copied": copied,
                "saved_hex": document.read_bytes().hex(),
                "same_editor_handle": native.initial_editor,
                "full_pixel_paint_validated": False,
                "active_ime_composition_preservation_validated": False,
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
            error.add_note(f"GDI geometry failure capture: {capture_error!r}")
        raise
    finally:
        app.stop()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--reference", type=Path, required=True)
    parser.add_argument("--cmake-dir", type=Path)
    parser.add_argument("--prebuilt-package", action="store_true")
    parser.add_argument("--evidence", type=Path, required=True)
    args = parser.parse_args()
    assert sys.platform == "win32", "GDI mirrored native HWND geometry is Windows-only"
    assert args.cmake_dir is not None or args.prebuilt_package
    args.evidence = args.evidence.resolve()
    args.evidence.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix="editor-rtl-gdi-geometry-", dir=args.evidence) as name:
        directory = Path(name).resolve()
        fixture = ThemeAcceptance(args, directory)
        try:
            geometry(fixture, args)
        except BaseException:
            shutil.copytree(directory, args.evidence / ("geometry-failure-" + directory.name))
            raise
    print(
        "PASS: independent mirrored GDI physical caret/click geometry, logical Hebrew copy and exact save", flush=True
    )


if __name__ == "__main__":
    main()
