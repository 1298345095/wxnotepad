"""True RTL startup through the packaged app, real Windows input and an SDK oracle."""

import argparse
import ctypes
import hashlib
import json
import shutil
import struct
import subprocess
import sys
import time
import zlib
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
PAINT_RASTER_TOLERANCE_PIXELS = 1
PAINT_DARK_CHANNEL_THRESHOLD = 128
KEYEVENTF_EXTENDEDKEY = 0x0001
KEYEVENTF_KEYUP = 0x0002
# These are the dedicated navigation keys, rather than the numeric keypad aliases.
EXTENDED_NAVIGATION_KEYS = frozenset((0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x2D, 0x2E))
MODIFIER_KEYS = {"shift": 0x10, "control": 0x11, "alt": 0x12, "left_windows": 0x5B, "right_windows": 0x5C}
MIIM_STATE, MIIM_ID, MIIM_SUBMENU, MIIM_FTYPE = 0x0001, 0x0002, 0x0004, 0x0100
MFT_SEPARATOR, MFS_DISABLED, MFS_HILITE = 0x0800, 0x0003, 0x0080
WIN32_MENU_ID_MASK = 0xFFFF  # wxMenuItem::GetMSWId casts leaf IDs to unsigned short.


def record(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def text_viewport(state, client_width):
    margins = [int(state[f"margin.{index}.width"]) for index in range(int(state["margin_count"]))]
    left = sum(margins) + int(state["margin_left"])
    right = client_width - int(state["margin_right"])
    assert all(width == 0 for width in margins), ("This plain-text slice hides all numbered margins", margins)
    assert 0 <= left < right <= client_width, (left, right, client_width)
    return left, right - left, margins


def captured_rgb(path):
    """Decode the RGB/filter-0 PNG produced by our existing native capture helper."""
    png = path.read_bytes()
    assert png[:8] == b"\x89PNG\r\n\x1a\n"
    position, compressed = 8, bytearray()
    width = height = 0
    while position < len(png):
        length = int.from_bytes(png[position : position + 4], "big")
        kind = png[position + 4 : position + 8]
        data = png[position + 8 : position + 8 + length]
        position += length + 12
        if kind == b"IHDR":
            width, height, depth, colour, compression, filtering, interlace = struct.unpack(">IIBBBBB", data)
            assert (depth, colour, compression, filtering, interlace) == (8, 2, 0, 0, 0)
        elif kind == b"IDAT":
            compressed.extend(data)
    pixels = zlib.decompress(compressed)
    stride = width * 3 + 1
    assert len(pixels) == height * stride and all(pixels[row * stride] == 0 for row in range(height))
    return width, height, pixels, stride


def compare_paint(native, reference, text_left, text_width, client_width):
    state = native.state()
    assert state["technology"] == "1" and state["bidirectional"] == "2", "Actual DirectWrite RTL agrees with menus"
    assert state["first_visible_line"] == "0" and state["x_offset"] == "0" and state["wrap_mode"] == "0", state
    assert state["selection_start"] == state["selection_end"], "Measure unselected black glyphs"
    assert state["style_foreground_at_caret"] == "0" and state["style_background_at_caret"] == "16777215", state
    assert state["font_name_at_caret"] == "Segoe UI" and state["font_size_fractional_at_caret"] == "1600", state
    capture = native.fixture.logs / "true-rtl-native-editor-paint.png"
    screenshot_windows(native.user, native.editor, capture, presented=True)
    width, height, pixels, stride = captured_rgb(capture)
    origin, window = w.POINT(), w.RECT()
    assert native.user.ClientToScreen(native.editor, ctypes.byref(origin))
    assert native.user.GetWindowRect(native.editor, ctypes.byref(window))
    client_dx, client_dy = origin.x - window.left, origin.y - window.top
    assert width >= client_dx + client_width and height >= client_dy + int(state["line_height"]), (width, height, state)
    actual = set()
    for x in range(text_left, text_left + text_width):
        for y in range(int(state["line_height"])):
            offset = (y + client_dy) * stride + 1 + (x + client_dx) * 3
            if min(pixels[offset : offset + 3]) < PAINT_DARK_CHANNEL_THRESHOLD:
                actual.add(x)
                break
    paint = reference["paint"]
    assert paint["pixels_per_dip"] == 1 and paint["width"] == text_width
    assert paint["dark_channel_threshold"] == PAINT_DARK_CHANNEL_THRESHOLD
    expected = {text_left + x for x in paint["ink_columns"]}
    # Native caret pixels are an overlay, not glyph ink. Remove exactly the
    # observed caret rectangle plus the same one-pixel raster edge on both sides.
    caret = native.caret()
    excluded = set(
        range(
            max(text_left, caret["x"] - PAINT_RASTER_TOLERANCE_PIXELS),
            min(text_left + text_width, caret["x"] + caret["width"] + PAINT_RASTER_TOLERANCE_PIXELS),
        )
    )
    actual_unmasked, expected_unmasked = actual - excluded, expected - excluded

    def unmatched(columns, other):
        return sorted(
            x
            for x in columns
            if not any(
                x + delta in other for delta in range(-PAINT_RASTER_TOLERANCE_PIXELS, PAINT_RASTER_TOLERANCE_PIXELS + 1)
            )
        )

    missing = unmatched(expected_unmasked, actual_unmasked)
    unexpected = unmatched(actual_unmasked, expected_unmasked)
    result = {
        "source": "SDK-only DirectWrite glyph raster vs actual owned editor screen pixels",
        "text_left_from_public_margins": text_left,
        "text_width": text_width,
        "capture_client_offset": [client_dx, client_dy],
        "absolute_alignment": "explicit RTL leading edge at viewport right",
        "tolerance_pixels": PAINT_RASTER_TOLERANCE_PIXELS,
        "dark_channel_threshold": PAINT_DARK_CHANNEL_THRESHOLD,
        "actual_ink_columns": sorted(actual),
        "reference_ink_columns_in_client": sorted(expected),
        "caret_mask_columns": sorted(excluded),
        "missing_reference_columns": missing,
        "unexpected_actual_columns": unexpected,
    }
    record(native.fixture.logs / "independent-paint-comparison.json", result)
    assert actual_unmasked and expected_unmasked, "Both actual and independent glyph rasters must contain visible ink"
    assert not missing and not unexpected, ("Actual glyph paint must match independent RTL raster ink columns", result)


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


class MenuItemInfo(ctypes.Structure):
    _fields_ = [
        ("size", w.UINT),
        ("mask", w.UINT),
        ("kind", w.UINT),
        ("state", w.UINT),
        ("identity", w.UINT),
        ("submenu", w.HMENU),
        ("checked_bitmap", w.HBITMAP),
        ("unchecked_bitmap", w.HBITMAP),
        ("item_data", ctypes.c_size_t),
        ("text", w.LPWSTR),
        ("text_length", w.UINT),
        ("item_bitmap", w.HBITMAP),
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
        self.user.GetMenuItemCount.argtypes = [w.HMENU]
        self.user.GetMenuItemCount.restype = ctypes.c_int
        self.user.GetMenuItemInfoW.argtypes = [w.HMENU, w.UINT, w.BOOL, ctypes.POINTER(MenuItemInfo)]
        self.user.GetMenuItemInfoW.restype = w.BOOL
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
        return {
            "x": info.bounds.left,
            "y": info.bounds.top,
            "width": info.bounds.right - info.bounds.left,
            "height": info.bounds.bottom - info.bounds.top,
        }

    def menu_items(self, menu):
        count = self.user.GetMenuItemCount(menu)
        if count < 0:
            raise RuntimeError(f"Could not read the owned native menu {menu}: {ctypes.get_last_error()}")
        result = []
        for position in range(count):
            item = MenuItemInfo()
            item.size = ctypes.sizeof(item)
            item.mask = MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_SUBMENU
            if not self.user.GetMenuItemInfoW(menu, position, True, ctypes.byref(item)):
                raise RuntimeError(f"Could not read native menu {menu} position {position}: {ctypes.get_last_error()}")
            result.append(
                {
                    "hmenu": menu,
                    "position": position,
                    "native_id": item.identity,
                    "submenu": item.submenu,
                    "fType": item.kind,
                    "fState": item.state,
                }
            )
        return result

    @staticmethod
    def selectable(items):
        return [
            item["position"]
            for item in items
            if not item["fType"] & MFT_SEPARATOR and not item["fState"] & MFS_DISABLED
        ]

    @staticmethod
    def navigable(items):
        # Native keyboard focus can stop on a grayed item. Activation remains
        # guarded separately by the original enabled-only selectable() list.
        return [item["position"] for item in items if not item["fType"] & MFT_SEPARATOR]

    def menu_highlight(self, menu, position, path, stage):
        deadline = time.monotonic() + NATIVE_DEADLINE_SECONDS
        latest = []
        while time.monotonic() < deadline:
            if self.app.process.poll() is not None:
                raise RuntimeError(f"Owned menu process exited before {stage}: {self.app.process.returncode}")
            latest = self.menu_items(menu)
            highlighted = [item["position"] for item in latest if item["fState"] & MFS_HILITE]
            if highlighted == [position]:
                self.trace(
                    "menu-highlight-verified", stage_name=stage, path=path, target=latest[position], items=latest
                )
                return latest[position]
            time.sleep(0.01)
        self.trace("menu-highlight-failed", stage_name=stage, path=path, expected_position=position, items=latest)
        raise RuntimeError(f"Native menu {path} did not highlight target position {position} during {stage}")

    def menu(self, identity, *, acknowledge=True):
        """Navigate the observed public hierarchy with real keyboard input; no WM_COMMAND."""
        path = [int(part) for part in menus(self.app.state)[identity]["path"].split("/")]
        menu = self.user.GetMenu(self.frame)
        self.trace("menu-intent", wx_id=identity, expected_native_id=identity & WIN32_MENU_ID_MASK, path=path)
        rect = w.RECT()
        assert self.user.GetMenuItemRect(self.frame, menu, path[0], ctypes.byref(rect))
        assert self.user.SetCursorPos((rect.left + rect.right) // 2, (rect.top + rect.bottom) // 2)
        events = []
        for flags in (2, 4):
            event = Input(kind=0)
            event.payload.mouse = Mouse(0, 0, 0, flags, 0, 0)
            events.append(event)
        self.packet(events)
        self.menu_highlight(menu, path[0], str(path[0]), "root-popup")
        for depth, position in enumerate(path[1:]):
            menu = self.user.GetSubMenu(menu, path[depth])
            assert menu
            prefix = "/".join(str(value) for value in path[: depth + 1])
            items = self.menu_items(menu)
            selectable = self.selectable(items)
            navigable = self.navigable(items)
            if position not in selectable:
                raise RuntimeError(f"Native target {prefix}/{position} must be enabled and not a separator")
            if depth == 0:
                highlighted = [item["position"] for item in items if item["fState"] & MFS_HILITE]
                self.trace("root-popup-selection", path=prefix, highlighted=highlighted, items=items)
                if not highlighted:
                    # The standard Win32 menu interface defines Down to open a
                    # menu/select its first item. Home is not specified there.
                    self.key(0x28)
                elif highlighted != [navigable[0]]:
                    raise RuntimeError(f"Native root popup {prefix} has an unexpected initial selection: {highlighted}")
            # A child popup already passed child-opened after its parent's Right.
            self.menu_highlight(menu, navigable[0], prefix + "/" + str(navigable[0]), "first-item")
            for next_position in navigable[1 : navigable.index(position) + 1]:
                self.key(0x28)  # Down.
                self.menu_highlight(menu, next_position, prefix + "/" + str(next_position), "down")
            target = self.menu_highlight(menu, position, prefix + "/" + str(position), "before-activation")
            if depth < len(path) - 2:
                child = self.user.GetSubMenu(menu, position)
                if not child or child != target["submenu"]:
                    raise RuntimeError(f"Verified native target {prefix}/{position} must open the intended submenu")
                self.key(0x27)  # Right opens this verified submenu.
                child_selectable = self.selectable(self.menu_items(child))
                if not child_selectable:
                    raise RuntimeError(f"Native target submenu {prefix}/{position} must have an enabled item")
                child_navigable = self.navigable(self.menu_items(child))
                self.menu_highlight(child, child_navigable[0], prefix + "/" + str(position), "child-opened")
            else:
                if target["submenu"] or target["native_id"] != identity & WIN32_MENU_ID_MASK:
                    raise RuntimeError(f"Native leaf differs from intended wx ID {identity}: {target}")
                self.trace("menu-leaf-verified", wx_id=identity, path=path, target=target)
                self.key(0x0D)  # Enter activates only the verified intended leaf.
        if acknowledge:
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
        assert app.state["font_name_at_caret"] == "Segoe UI" and app.state["font_size_fractional_at_caret"] == "1600", (
            app.state
        )
        assert app.state["editor_layout_direction"] == "ltr", "DirectWrite has no independent GDI viewport mirror"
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
        text_left, text_width, margins = text_viewport(app.state, bounds.right)
        native.trace("before-independent-reference")
        reference_run = subprocess.run(
            [str(args.reference.resolve()), app.state["dpi"], str(text_width)],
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
                "text_viewport": {
                    "left": text_left,
                    "width": text_width,
                    "numbered_margins": margins,
                    "left_padding": app.state["margin_left"],
                    "right_padding": app.state["margin_right"],
                },
                "dpi": app.state["dpi"],
                "font": "Segoe UI",
                "points": 16,
                "caret_rounding_tolerance_pixels": CARET_ROUNDING_TOLERANCE_PIXELS,
                "paint_raster_tolerance_pixels": PAINT_RASTER_TOLERANCE_PIXELS,
                "actual_style_font": app.state["font_name_at_caret"],
                "actual_style_size_fractional": app.state["font_size_fractional_at_caret"],
                "technology": app.state["technology"],
                "bidirectional": app.state["bidirectional"],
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
            observations.append(
                {
                    "utf8_byte": byte,
                    "actual": actual,
                    "expected_x": expected_x,
                    "expected_absolute_x": text_left + reference["carets"][index]["x"],
                }
            )
        record(fixture.logs / "native-caret-geometry.json", observations)
        screenshot_windows(native.user, native.frame, fixture.logs / "true-rtl-native-layout.png", presented=True)
        assert all(
            abs(item["actual"]["x"] - item["expected_x"]) <= CARET_ROUNDING_TOLERANCE_PIXELS for item in observations
        ), ("Native caret geometry must match independent explicit base RTL", observations)
        assert all(
            abs(item["actual"]["x"] - item["expected_absolute_x"]) <= CARET_ROUNDING_TOLERANCE_PIXELS
            for item in observations
        ), (
            "Absolute native caret geometry must match the public viewport and independent explicit base RTL",
            observations,
        )
        compare_paint(native, reference, text_left, text_width, bounds.right)
        clicks = []
        for probe in reference["probes"]:
            byte = BYTE_BOUNDARIES[probe["utf16"]]
            native.click(text_left + probe["x"], anchor["y"] + anchor["height"] / 2)
            native.state({"caret_position": byte, "selection_start": byte, "selection_end": byte})
            clicks.append({"reference": probe, "actual_byte": app.state["caret_position"]})
        record(fixture.logs / "native-reference-clicks.json", clicks)
        # Select the independent literal Hebrew logical slice from a reference-derived click.
        probe = next(probe for probe in reference["probes"] if probe["utf16"] == 4)
        native.click(text_left + probe["x"], anchor["y"] + anchor["height"] / 2)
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
                "paint": "independent SDK glyph ink columns match the absolute text viewport within one pixel",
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
        "PASS: true RTL startup, independent geometry/absolute glyph paint/clicks, logical copy and exact saved bytes",
        flush=True,
    )


if __name__ == "__main__":
    main()
