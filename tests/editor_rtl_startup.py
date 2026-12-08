"""True RTL startup through the packaged app, real Windows input and an SDK oracle."""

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

from localization_layout import screenshot_windows
from localization_package import menu_id, menus
from native_windows import read_unicode_clipboard
from resource_process import wait_state
from style_theme_process import ThemeAcceptance
from temporary_directory import TemporaryDirectory

# Independently specified code points and bytes; never taken from product text/layout.
TEXT = "abc \u05d0\u05d1\u05d2 123"
UTF8 = bytes.fromhex("61 62 63 20 d7 90 d7 91 d7 92 20 31 32 33")
FILE_BYTES = bytes.fromhex("ff fe 61 00 62 00 63 00 20 00 d0 05 d1 05 d2 05 20 00 31 00 32 00 33 00")
BYTE_BOUNDARIES = (0, 1, 2, 3, 4, 6, 8, 10, 11, 12, 13, 14)
NATIVE_DEADLINE_SECONDS = 10
CARET_ROUNDING_TOLERANCE_PIXELS = 2
KEYEVENTF_EXTENDEDKEY = 0x0001
KEYEVENTF_KEYUP = 0x0002
# These are the dedicated navigation keys, rather than the numeric keypad aliases.
EXTENDED_NAVIGATION_KEYS = frozenset((0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x2D, 0x2E))
MODIFIER_KEYS = {"shift": 0x10, "control": 0x11, "alt": 0x12, "left_windows": 0x5B, "right_windows": 0x5C}


def record(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


class Keyboard(ctypes.Structure):
    _fields_ = [("vk", w.WORD), ("scan", w.WORD), ("flags", w.DWORD), ("time", w.DWORD), ("extra", ctypes.c_size_t)]


class Mouse(ctypes.Structure):
    _fields_ = [
        ("x", w.LONG),
        ("y", w.LONG),
        ("data", w.DWORD),
        ("flags", w.DWORD),
        ("time", w.DWORD),
        ("extra", ctypes.c_size_t),
    ]


class Payload(ctypes.Union):
    _fields_ = [("keyboard", Keyboard), ("mouse", Mouse)]


class Input(ctypes.Structure):
    _fields_ = [("kind", w.DWORD), ("payload", Payload)]


class GuiInfo(ctypes.Structure):
    _fields_ = [
        ("size", w.DWORD),
        ("flags", w.DWORD),
        ("active", w.HWND),
        ("focus", w.HWND),
        ("capture", w.HWND),
        ("menu", w.HWND),
        ("move", w.HWND),
        ("caret", w.HWND),
        ("bounds", w.RECT),
    ]


class Native:
    def __init__(self, fixture, app):
        self.fixture, self.app = fixture, app
        self.user = fixture.dialogs.user
        self.kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        self.frame, self.editor = int(app.state["frame_handle"]), int(app.state["editor_handle"])
        self.user.SendInput.argtypes = [w.UINT, ctypes.POINTER(Input), ctypes.c_int]
        self.user.SendInput.restype = w.UINT
        self.user.SetCursorPos.argtypes = [ctypes.c_int, ctypes.c_int]
        self.user.ClientToScreen.argtypes = [w.HWND, ctypes.POINTER(w.POINT)]
        self.user.GetClientRect.argtypes = [w.HWND, ctypes.POINTER(w.RECT)]
        self.user.GetGUIThreadInfo.argtypes = [w.DWORD, ctypes.POINTER(GuiInfo)]
        self.user.GetAsyncKeyState.argtypes = [ctypes.c_int]
        self.user.GetAsyncKeyState.restype = w.SHORT
        self.user.MapVirtualKeyW.argtypes = [w.UINT, w.UINT]
        self.user.MapVirtualKeyW.restype = w.UINT
        self.user.GetMenu.argtypes = [w.HWND]
        self.user.GetMenu.restype = w.HMENU
        self.user.GetSubMenu.argtypes = [w.HMENU, ctypes.c_int]
        self.user.GetSubMenu.restype = w.HMENU
        self.user.GetMenuState.argtypes = [w.HMENU, w.UINT, w.UINT]
        self.user.GetMenuItemRect.argtypes = [w.HWND, w.HMENU, w.UINT, ctypes.POINTER(w.RECT)]
        fixture.dialogs.activate(self.frame)
        assert self.user.GetForegroundWindow() == self.frame, "Preparation requires the owned app foreground"

    def context(self):
        info = GuiInfo()
        info.size = ctypes.sizeof(info)
        thread = self.user.GetWindowThreadProcessId(self.editor, None)
        assert self.user.GetGUIThreadInfo(thread, ctypes.byref(info))
        return {
            "foreground": self.user.GetForegroundWindow(),
            "frame": self.frame,
            "editor": self.editor,
            "thread_active": info.active,
            "focus": info.focus,
            "caret": info.caret,
            "menu_owner": info.menu,
            "gui_flags": info.flags,
            "async_modifiers": {
                name: bool(self.user.GetAsyncKeyState(code) & 0x8000) for name, code in MODIFIER_KEYS.items()
            },
        }

    def trace(self, stage, **details):
        with (self.fixture.logs / "native-input-context.jsonl").open("a", encoding="utf-8") as stream:
            stream.write(json.dumps({"stage": stage, "context": self.context(), **details}, ensure_ascii=False) + "\n")

    def activate_editor(self):
        self.trace("reference-returned-before-activation")
        self.fixture.dialogs.activate(self.frame)
        context = self.context()
        self.trace("reference-returned-after-activation")
        assert context["foreground"] == self.frame, "Reference completion must leave the owned app foreground"
        assert context["focus"] == self.editor and context["caret"] == self.editor, "Native input requires editor focus"
        assert not any(context["async_modifiers"].values()), (
            "Native input requires released physical modifiers",
            context,
        )

    def packet(self, events):
        packet = (Input * len(events))(*events)
        assert self.user.SendInput(len(packet), packet, ctypes.sizeof(Input)) == len(packet), ctypes.get_last_error()

    def key(self, vk, *modifiers):
        self.trace("before-key", virtual_key=vk, modifiers=modifiers)
        assert self.user.GetForegroundWindow() == self.frame, "SendInput must target the owned foreground app"
        events = []
        for code, flags in (
            [(value, 0) for value in modifiers]
            + [(vk, 0), (vk, KEYEVENTF_KEYUP)]
            + [(value, KEYEVENTF_KEYUP) for value in reversed(modifiers)]
        ):
            event = Input(kind=1)  # INPUT_KEYBOARD.
            if code in EXTENDED_NAVIGATION_KEYS:
                flags |= KEYEVENTF_EXTENDEDKEY
            scan = self.user.MapVirtualKeyW(code, 0)  # MAPVK_VK_TO_VSC.
            event.payload.keyboard = Keyboard(code, scan, flags, 0, 0)
            events.append(event)
        self.packet(events)
        self.trace(
            "key-enqueued",
            events=[
                {
                    "vk": event.payload.keyboard.vk,
                    "scan": event.payload.keyboard.scan,
                    "flags": event.payload.keyboard.flags,
                }
                for event in events
            ],
        )

    def click(self, x, y):
        point = w.POINT(round(x), round(y))
        assert self.user.ClientToScreen(self.editor, ctypes.byref(point))
        assert self.user.SetCursorPos(point.x, point.y)
        events = []
        for flags in (2, 4):  # MOUSEEVENTF_LEFTDOWN/LEFTUP.
            event = Input(kind=0)
            event.payload.mouse = Mouse(0, 0, 0, flags, 0, 0)
            events.append(event)
        self.packet(events)

    def state(self, expected=None):
        # A fresh timer acknowledgement follows queued native input. An existing
        # matching state file alone would not prove that input was processed.
        self.app.send("snapshot")
        if expected:
            try:
                self.app.state = wait_state(
                    self.app.folder,
                    self.app.process,
                    lambda state: all(state[key] == str(value) for key, value in expected.items()),
                    timeout=NATIVE_DEADLINE_SECONDS,
                )
            except AssertionError as error:
                try:
                    self.trace("state-wait-failed", expected=expected, acknowledged=self.app.state)
                except Exception as capture_error:
                    error.add_note(f"Native input context capture: {capture_error!r}")
                raise
        return self.app.state

    def caret(self):
        info = GuiInfo()
        info.size = ctypes.sizeof(info)
        thread = self.user.GetWindowThreadProcessId(self.editor, None)
        assert self.user.GetGUIThreadInfo(thread, ctypes.byref(info))
        assert info.focus == self.editor and info.caret == self.editor, "Read the actual native editor caret"
        return {"x": info.bounds.left, "y": info.bounds.top, "height": info.bounds.bottom - info.bounds.top}

    def menu(self, identity):
        """Navigate the observed public hierarchy with real keyboard input; no WM_COMMAND."""
        path = [int(part) for part in menus(self.app.state)[identity]["path"].split("/")]
        menu = self.user.GetMenu(self.frame)
        rect = w.RECT()
        assert self.user.GetMenuItemRect(self.frame, menu, path[0], ctypes.byref(rect))
        assert self.user.SetCursorPos((rect.left + rect.right) // 2, (rect.top + rect.bottom) // 2)
        events = []
        for flags in (2, 4):
            event = Input(kind=0)
            event.payload.mouse = Mouse(0, 0, 0, flags, 0, 0)
            events.append(event)
        self.packet(events)
        for depth, position in enumerate(path[1:]):
            menu = self.user.GetSubMenu(menu, path[depth])
            assert menu
            self.key(0x24)  # Home selects the first enabled, non-separator item.
            selectable_before = sum(
                not (self.user.GetMenuState(menu, index, 0x400) & 0x803) for index in range(position)
            )
            for _ in range(selectable_before):
                self.key(0x28)  # Down.
            self.key(0x27 if depth < len(path) - 2 else 0x0D)  # Right opens submenu; Enter activates leaf.
        self.state()


def startup(fixture, args):
    document = fixture.directory / "mixed-rtl.txt"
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
    imported = fixture.config.read_bytes()
    app = fixture.launch(startup=document)
    try:
        record(fixture.logs / "startup.json", app.state)
        assert app.state["encoding"] == "UTF-16LE" and app.state["bom"] == "1"
        assert app.state["length"] == str(len(UTF8))
        assert app.state["font_name"] == "Segoe UI" and app.state["font_size_fractional"] == "1600", app.state
        native = Native(fixture, app)
        # Missing menus are an entry RED only; all geometry below is still required for GREEN.
        entry_errors = []
        try:
            # Pinned Notepad4.rc: canonical leaf under Bidirectional (Direct2D).
            rtl = menu_id(app.state, "Right to Left")
            assert menus(app.state)[rtl]["checked"] == "1", "Imported 1/1/2 selects true RTL on DirectWrite"
            assert menus(app.state)[menu_id(app.state, "Direct2D")]["checked"] == "1", (
                "Remembered GDI mirror must not override saved DirectWrite"
            )
            native.menu(rtl)
            assert menus(app.state)[rtl]["checked"] == "1"
        except AssertionError as error:
            entry_errors.append(str(error))
        record(fixture.logs / "menu-entry.json", {"errors": entry_errors, "state": app.state})
        bounds = w.RECT()
        assert native.user.GetClientRect(native.editor, ctypes.byref(bounds))
        native.trace("before-independent-reference")
        reference_run = subprocess.run(
            [str(args.reference.resolve()), app.state["dpi"], str(bounds.right)],
            capture_output=True,
            text=True,
            encoding="utf-8",
            check=True,
            timeout=NATIVE_DEADLINE_SECONDS,
            creationflags=subprocess.CREATE_NO_WINDOW,
        )
        reference = json.loads(reference_run.stdout)
        record(fixture.logs / "independent-dwrite.json", reference)
        record(
            fixture.logs / "oracle-input.json",
            {
                "text": TEXT,
                "codepoints": [f"U+{ord(value):04X}" for value in TEXT],
                "utf8_hex": UTF8.hex(),
                "file_hex": FILE_BYTES.hex(),
                "byte_boundaries": BYTE_BOUNDARIES,
                "reference_sha256": hashlib.sha256(args.reference.read_bytes()).hexdigest(),
                "viewport": [bounds.right, bounds.bottom],
                "dpi": app.state["dpi"],
                "font": "Segoe UI",
                "points": 16,
                "caret_rounding_tolerance_pixels": CARET_ROUNDING_TOLERANCE_PIXELS,
            },
        )
        native.activate_editor()
        native.key(0x24, 0x11)  # Ctrl+Home: actual native logical document start.
        native.state({"caret_position": 0, "selection_start": 0, "selection_end": 0})
        anchor = native.caret()
        origin_x = anchor["x"] - reference["carets"][0]["x"]
        observations = []
        for index, byte in enumerate(BYTE_BOUNDARIES):
            if index:
                native.key(0x27)  # Right through the editor's native key map.
                native.state({"caret_position": byte})
            actual = native.caret()
            expected_x = origin_x + reference["carets"][index]["x"]
            observations.append({"utf8_byte": byte, "actual": actual, "expected_x": expected_x})
        record(fixture.logs / "native-caret-geometry.json", observations)
        screenshot_windows(native.user, native.frame, fixture.logs / "true-rtl-native-layout.png", presented=True)
        assert all(
            abs(item["actual"]["x"] - item["expected_x"]) <= CARET_ROUNDING_TOLERANCE_PIXELS for item in observations
        ), ("Native caret geometry must match independent explicit base RTL", observations)
        clicks = []
        for probe in reference["probes"]:
            byte = BYTE_BOUNDARIES[probe["utf16"]]
            native.click(origin_x + probe["x"], anchor["y"] + anchor["height"] / 2)
            native.state({"caret_position": byte, "selection_start": byte, "selection_end": byte})
            clicks.append({"reference": probe, "actual_byte": app.state["caret_position"]})
        record(fixture.logs / "native-reference-clicks.json", clicks)
        # Select the independent literal Hebrew logical slice from a reference-derived click.
        probe = next(probe for probe in reference["probes"] if probe["utf16"] == 4)
        native.click(origin_x + probe["x"], anchor["y"] + anchor["height"] / 2)
        native.state({"caret_position": 4, "selection_start": 4, "selection_end": 4})
        for _ in range(3):
            native.key(0x27, 0x10)  # Shift+Right, three logical Hebrew characters.
        native.state({"selection_start": 4, "selection_end": 10})
        previous = native.user.GetClipboardSequenceNumber()
        native.key(ord("C"), 0x11)
        deadline = time.monotonic() + NATIVE_DEADLINE_SECONDS
        while native.user.GetClipboardSequenceNumber() == previous and time.monotonic() < deadline:
            time.sleep(0.02)
        assert native.user.GetClipboardSequenceNumber() != previous, (
            "Actual Ctrl+C must publish a fresh clipboard offer"
        )
        copied = read_unicode_clipboard(native.user, native.kernel)
        assert copied == "\u05d0\u05d1\u05d2", ("Copy retains logical order", copied)
        screenshot_windows(native.user, native.frame, fixture.logs / "true-rtl-native-selection.png", presented=True)
        native.key(ord("S"), 0x11)
        native.state()
        assert document.read_bytes() == FILE_BYTES, "Native Save retains exact UTF-16LE BOM and logical bytes"
        assert fixture.config.read_bytes() == imported, (
            "Selecting the imported mode must not save preferences implicitly"
        )
        record(
            fixture.logs / "result.json",
            {
                "copied": copied,
                "saved_hex": document.read_bytes().hex(),
                "selection": [4, 10],
                "geometry": "independent DirectWrite RTL caret and cluster click checks passed",
            },
        )
        assert not entry_errors, ("Native RTL menu/startup entry is required in addition to geometry", entry_errors)
        app.close()
    except BaseException as error:
        # Preserve the native window before owned process teardown.
        try:
            screenshot_windows(
                fixture.dialogs.user,
                int(app.state["frame_handle"]),
                fixture.logs / "failure-native.png",
                presented=True,
            )
            record(fixture.logs / "failure-state.json", app.state)
        except Exception as capture_error:
            error.add_note(f"Native failure capture: {capture_error!r}")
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
    assert sys.platform == "win32", "Windows SDK geometry slice; Linux Pango acceptance is separate"
    assert args.cmake_dir is not None or args.prebuilt_package
    args.evidence = args.evidence.resolve()
    args.evidence.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix="editor-rtl-", dir=args.evidence) as name:
        directory = Path(name).resolve()
        fixture = ThemeAcceptance(args, directory)
        try:
            startup(fixture, args)
        except BaseException:
            shutil.copytree(directory, args.evidence / ("startup-failure-" + directory.name))
            raise
    print(
        "PASS: true RTL 1/1/2 startup, independent native geometry/clicks, logical selection/copy and exact saved bytes",
        flush=True,
    )


if __name__ == "__main__":
    main()
