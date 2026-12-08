"""One Windows mixed-text None/LTR/RTL compatibility and long-line scenario."""

import argparse
import ctypes
import hashlib
import json
import math
import shutil
import subprocess
import sys
import time
from ctypes import wintypes as w
from pathlib import Path

from editor_rtl_runtime_preferences import BIDI_GROUP, canonical_menus
from editor_rtl_startup import (
    CARET_ROUNDING_TOLERANCE_PIXELS,
    NATIVE_DEADLINE_SECONDS,
    PAINT_DARK_CHANNEL_THRESHOLD,
    PAINT_RASTER_TOLERANCE_PIXELS,
    GuiInfo,
    Input,
    Keyboard,
    Mouse,
    Native,
    captured_rgb,
    record,
    text_viewport,
)
from localization_layout import screenshot_windows
from localization_package import menus
from native_windows import read_unicode_clipboard
from style_theme_process import ThemeAcceptance
from temporary_directory import TemporaryDirectory

# Fixed independently from the product and identical to the optional SDK sample.
GROUP = "\u05d0\u05d1\u05d2 \u0633\u0644\u0627\u0645 abc 123"
TEXT = " | ".join([GROUP] * 4)
UTF8 = TEXT.encode("utf-8")
FILE_BYTES = b"\xff\xfe" + TEXT.encode("utf-16-le")
BOUNDARIES = tuple(len(TEXT[:index].encode("utf-8")) for index in range(len(TEXT) + 1))
REPRESENTATIVES = (0, 1, 4, 7, 9, 10, len(TEXT))
PROBES = (0, 4, 9, len(TEXT) - 1)
NARROW_FRAME_WIDTH_DIPS = 400
STANDARD_DPI = 96
VK_HOME, VK_END, VK_RIGHT = 0x24, 0x23, 0x27
VK_CONTROL, VK_SHIFT = 0x11, 0x10
SWP_NOZORDER, SWP_NOACTIVATE = 0x0004, 0x0010
SB_HORZ, SIF_ALL = 0, 0x0017
OBJID_HSCROLL = -6
STATE_SYSTEM_INVISIBLE = 0x8000
MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_LEFTUP = 0x0002, 0x0004
KEYEVENTF_UNICODE, KEYEVENTF_KEYUP = 0x0004, 0x0002
DOCUMENT_FIELDS = ("length", "dirty", "encoding", "bom", "eol_mode", "can_undo", "can_redo")


class ScrollInfo(ctypes.Structure):
    _fields_ = [
        ("size", w.UINT),
        ("mask", w.UINT),
        ("minimum", ctypes.c_int),
        ("maximum", ctypes.c_int),
        ("page", w.UINT),
        ("position", ctypes.c_int),
        ("track", ctypes.c_int),
    ]


class ScrollbarInfo(ctypes.Structure):
    _fields_ = [
        ("size", w.DWORD),
        ("bounds", w.RECT),
        ("line_button", ctypes.c_int),
        ("thumb_start", ctypes.c_int),
        ("thumb_end", ctypes.c_int),
        ("reserved", ctypes.c_int),
        ("states", w.DWORD * 6),
    ]


def scroll_left_for_endpoint(native, name):
    # The End caret can be visible while its LTR digit cluster extends left.
    # One real thumb drag exposes the fixed SDK hit target without moving it.
    before = {
        key: native.app.state[key] for key in ("caret_position", "selection_start", "selection_end", *DOCUMENT_FIELDS)
    }
    user = native.user
    user.GetScrollBarInfo.argtypes = [w.HWND, w.LONG, ctypes.POINTER(ScrollbarInfo)]
    user.GetScrollBarInfo.restype = w.BOOL
    user.WindowFromPoint.argtypes = [w.POINT]
    user.WindowFromPoint.restype = w.HWND
    bar = ScrollbarInfo(size=ctypes.sizeof(ScrollbarInfo))
    assert user.GetScrollBarInfo(native.editor, OBJID_HSCROLL, ctypes.byref(bar))
    assert not bar.states[0] & STATE_SYSTEM_INVISIBLE and bar.thumb_end > bar.thumb_start, "Owned scrollbar is visible"
    bounds = bar.bounds
    start = w.POINT(bounds.left + (bar.thumb_start + bar.thumb_end) // 2, (bounds.top + bounds.bottom) // 2)
    finish = w.POINT(bounds.left + 1, start.y)
    assert user.WindowFromPoint(start) == native.editor, "Real thumb belongs to the owned editor"
    assert user.GetForegroundWindow() == native.frame
    scroll = ScrollInfo(size=ctypes.sizeof(ScrollInfo), mask=SIF_ALL)
    assert user.GetScrollInfo(native.editor, SB_HORZ, ctypes.byref(scroll))
    assert scroll.minimum == 0 and scroll.position > scroll.minimum, "Offscreen endpoint has real leftward scroll space"
    report = {
        "before": before,
        "public_offset_before": native.app.state["x_offset"],
        "native_position_before": scroll.position,
        "native_minimum": scroll.minimum,
        "bounds": [bounds.left, bounds.top, bounds.right, bounds.bottom],
        "thumb": [bar.thumb_start, bar.thumb_end],
        "from_screen": [start.x, start.y],
        "to_screen": [finish.x, finish.y],
    }
    record(native.fixture.logs / (name + "-scroll.json"), report)
    down, up = Input(kind=0), Input(kind=0)
    down.payload.mouse = Mouse(0, 0, 0, MOUSEEVENTF_LEFTDOWN, 0, 0)
    up.payload.mouse = Mouse(0, 0, 0, MOUSEEVENTF_LEFTUP, 0, 0)
    thread = user.GetWindowThreadProcessId(native.editor, None)
    info = GuiInfo(size=ctypes.sizeof(GuiInfo))
    deadline = time.monotonic() + NATIVE_DEADLINE_SECONDS
    assert user.SetCursorPos(start.x, start.y)
    native.packet([down])
    try:
        while time.monotonic() < deadline:
            assert user.GetGUIThreadInfo(thread, ctypes.byref(info))
            if info.capture == native.editor:
                break
            time.sleep(0.01)
        assert info.capture == native.editor, "Native thumb drag acquires the owned editor capture"
        assert user.SetCursorPos(finish.x, finish.y)
        while time.monotonic() < deadline:
            assert user.GetScrollInfo(native.editor, SB_HORZ, ctypes.byref(scroll))
            if scroll.track == scroll.minimum:
                break
            time.sleep(0.01)
        assert scroll.track == 0, "One real thumb drag reaches the native minimum"
    finally:
        native.packet([up])
    native.state()
    assert user.GetScrollInfo(native.editor, SB_HORZ, ctypes.byref(scroll))
    assert scroll.position == 0 and int(native.app.state["x_offset"]) == 0, (
        "Native and public scroll offsets reach zero"
    )
    after = {key: native.app.state[key] for key in before}
    assert after == before, "Scrollbar preparation preserves the endpoint caret, selection and document"
    report.update(
        {"after": after, "native_position_after": scroll.position, "public_offset_after": native.app.state["x_offset"]}
    )
    record(native.fixture.logs / (name + "-scroll.json"), report)
    native.trace("endpoint-thumb-drag-complete", native_scroll_position=scroll.position)


def viewport(native):
    bounds = w.RECT()
    assert native.user.GetClientRect(native.editor, ctypes.byref(bounds))
    left, width, margins = text_viewport(native.app.state, bounds.right)
    return left, width, bounds, margins


def reference(native, args, mode, width, name):
    run = subprocess.run(
        [str(args.reference.resolve()), native.app.state["dpi"], str(width), mode, "mixed"],
        capture_output=True,
        text=True,
        encoding="utf-8",
        check=True,
        timeout=NATIVE_DEADLINE_SECONDS,
        creationflags=subprocess.CREATE_NO_WINDOW,
    )
    result = json.loads(run.stdout)
    record(native.fixture.logs / (name + "-sdk.json"), result)
    assert result["base_direction"] == mode and result["sample"] == "mixed"
    assert result["utf16_length"] == len(TEXT), result
    native.activate_editor()
    return result


def seek(native, index):
    if index == len(TEXT):
        native.key(VK_END, VK_CONTROL)
    else:
        native.key(VK_HOME, VK_CONTROL)
        for _ in range(index):
            native.key(VK_RIGHT)
    byte = BOUNDARIES[index]
    native.state({"caret_position": byte, "selection_start": byte, "selection_end": byte})
    return native.caret()


def ink_columns(native, name):
    left, width, bounds, _ = viewport(native)
    path = native.fixture.logs / (name + "-paint.png")
    screenshot_windows(native.user, native.editor, path, presented=True)
    image_width, image_height, pixels, stride = captured_rgb(path)
    origin, window = w.POINT(), w.RECT()
    assert native.user.ClientToScreen(native.editor, ctypes.byref(origin))
    assert native.user.GetWindowRect(native.editor, ctypes.byref(window))
    dx, dy = origin.x - window.left, origin.y - window.top
    height = int(native.app.state["line_height"])
    assert image_width >= dx + bounds.right and image_height >= dy + height
    columns = set()
    for x in range(left, left + width):
        for y in range(height):
            offset = (y + dy) * stride + 1 + (x + dx) * 3
            if min(pixels[offset : offset + 3]) < PAINT_DARK_CHANNEL_THRESHOLD:
                columns.add(x)
                break
    return columns


def paint_check(native, sdk, name, errors):
    left, width, _, _ = viewport(native)
    actual = ink_columns(native, name)
    offset = int(native.app.state["x_offset"])
    expected = {left + column - offset for column in sdk["paint"]["ink_columns"]}
    caret = native.caret()
    tolerance = PAINT_RASTER_TOLERANCE_PIXELS
    mask = set(range(caret["x"] - tolerance, caret["x"] + caret["width"] + tolerance))
    actual, expected = actual - mask, expected - mask

    def unmatched(first, second):
        return sorted(x for x in first if not any(x + delta in second for delta in range(-tolerance, tolerance + 1)))

    missing, unexpected = unmatched(expected, actual), unmatched(actual, expected)
    record(
        native.fixture.logs / (name + "-paint.json"),
        {
            "actual": sorted(actual),
            "expected": sorted(expected),
            "caret_mask": sorted(mask),
            "missing": missing,
            "unexpected": unexpected,
            "text_left": left,
            "text_width": width,
            "x_offset": offset,
        },
    )
    if not actual or not expected or missing or unexpected:
        errors.append(name + ": actual glyph columns differ from independent SDK layout")


def copy_hebrew(native):
    seek(native, 0)
    for _ in range(3):
        native.key(VK_RIGHT, VK_SHIFT)
    native.state({"selection_start": 0, "selection_end": BOUNDARIES[3]})
    previous = native.user.GetClipboardSequenceNumber()
    native.key(ord("C"), VK_CONTROL)
    deadline = time.monotonic() + NATIVE_DEADLINE_SECONDS
    while native.user.GetClipboardSequenceNumber() == previous and time.monotonic() < deadline:
        time.sleep(0.02)
    assert native.user.GetClipboardSequenceNumber() != previous, "Real Ctrl+C publishes a fresh offer"
    copied = read_unicode_clipboard(native.user, native.kernel)
    assert copied == GROUP[:3], ("Copy keeps logical Hebrew order", copied)
    return copied


def wide_stage(native, args, mode, name, errors):
    native.state()
    assert native.app.state["font_name_at_caret"] == "Segoe UI"
    assert native.app.state["font_size_fractional_at_caret"] == "1600"
    assert native.app.state["style_foreground_at_caret"] == "0"
    assert native.app.state["style_background_at_caret"] == "16777215"
    left, width, _, _ = viewport(native)
    sdk = reference(native, args, mode, width, name) if mode else None
    if sdk:
        assert sdk["text_width"] < width, ("Fixed mixed sample must fit the wide viewport", width, sdk)
    rows = []
    for index in REPRESENTATIVES:
        actual = seek(native, index)
        offset = int(native.app.state["x_offset"])
        expected = left + sdk["carets"][index]["x"] - offset if sdk else None
        row = {
            "utf16": index,
            "byte": BOUNDARIES[index],
            "actual": actual,
            "x_offset": offset,
            "sdk_expected_x": expected,
        }
        if sdk:
            # Caret, paint and hit testing share the forced-base native layout.
            # Keep the measured old LTR shortcut as historical data.
            required = expected
            row["required_x"] = required
            row["rule"] = "SDK"
            if mode == "LTR" and index == 0:
                row["pinned_legacy_x"] = left - offset
            if abs(actual["x"] - required) > CARET_ROUNDING_TOLERANCE_PIXELS:
                errors.append(name + f": caret at UTF16 {index} differs from {row['rule']}")
        rows.append(row)
    record(native.fixture.logs / (name + "-carets.json"), rows)
    seek(native, len(TEXT))
    if sdk:
        paint_check(native, sdk, name, errors)
        clicks = []
        for index in PROBES:
            probe = next(item for item in sdk["probes"] if item["utf16"] == index)
            caret = native.caret()
            offset = int(native.app.state["x_offset"])
            x = left + probe["x"] - offset
            native.click(x, caret["y"] + caret["height"] / 2)
            native.state(
                {
                    "caret_position": BOUNDARIES[index],
                    "selection_start": BOUNDARIES[index],
                    "selection_end": BOUNDARIES[index],
                }
            )
            clicks.append(
                {
                    "reference": probe,
                    "x_offset": offset,
                    "client_x": x,
                    "actual_byte": native.app.state["caret_position"],
                }
            )
        record(native.fixture.logs / (name + "-hits.json"), clicks)
    else:
        # None is the disabled legacy path, not an independent UBA paragraph.
        caret = native.caret()
        tolerance = PAINT_RASTER_TOLERANCE_PIXELS
        mask = set(range(caret["x"] - tolerance, caret["x"] + caret["width"] + tolerance))
        rows.append({"ink_columns": sorted(ink_columns(native, name) - mask)})
    return rows


def narrow_rtl(native, args, wide_sdk, errors):
    rect = w.RECT()
    assert native.user.GetWindowRect(native.frame, ctypes.byref(rect))
    native.user.SetWindowPos.argtypes = [w.HWND, w.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, w.UINT]
    native.user.SetWindowPos.restype = w.BOOL
    width = round(NARROW_FRAME_WIDTH_DIPS * int(native.app.state["dpi"]) / STANDARD_DPI)
    assert native.user.SetWindowPos(
        native.frame, None, rect.left, rect.top, width, rect.bottom - rect.top, SWP_NOZORDER | SWP_NOACTIVATE
    )
    native.state()
    left, viewport_width, _, _ = viewport(native)
    assert viewport_width < wide_sdk["text_width"], (
        "The one real narrow frame must produce an overlong line",
        viewport_width,
    )
    # Native natural width defines the scrollable document extent; never fit it
    # from a product caret or allow an inaccessible negative document origin.
    extent = max(viewport_width, math.ceil(wide_sdk["text_width"]))
    sdk = reference(native, args, "RTL", extent, "04-narrow-natural-extent")
    native.user.GetScrollInfo.argtypes = [w.HWND, ctypes.c_int, ctypes.POINTER(ScrollInfo)]
    native.user.GetScrollInfo.restype = w.BOOL
    rows = []
    for index, probe_index in ((0, 0), (len(TEXT), len(TEXT) - 1)):
        caret = seek(native, index)
        offset = int(native.app.state["x_offset"])
        expected = left + sdk["carets"][index]["x"] - offset
        scroll = ScrollInfo(size=ctypes.sizeof(ScrollInfo), mask=SIF_ALL)
        has_scroll = bool(native.user.GetScrollInfo(native.editor, SB_HORZ, ctypes.byref(scroll)))
        row = {
            "utf16": index,
            "actual": caret,
            "expected_x": expected,
            "x_offset": offset,
            "viewport_width": viewport_width,
            "natural_width": wide_sdk["text_width"],
            "document_extent": extent,
            "native_scroll_info": {field: getattr(scroll, field) for field, _ in ScrollInfo._fields_}
            if has_scroll
            else None,
        }
        if abs(caret["x"] - expected) > CARET_ROUNDING_TOLERANCE_PIXELS:
            errors.append(f"narrow RTL endpoint {index}: document geometry differs from independent natural extent")
        if (
            not left - CARET_ROUNDING_TOLERANCE_PIXELS
            <= expected
            <= left + viewport_width + CARET_ROUNDING_TOLERANCE_PIXELS
        ):
            errors.append(f"narrow RTL endpoint {index}: real Home/End did not scroll the logical endpoint into view")
        probe = next(item for item in sdk["probes"] if item["utf16"] == probe_index)
        x = left + probe["x"] - offset
        row["independent_probe_x"] = x
        if not left <= x < left + viewport_width:
            scroll_left_for_endpoint(native, f"04-narrow-endpoint-{index}")
            offset = int(native.app.state["x_offset"])
            x = left + probe["x"] - offset
            row["hit_preparation"] = "One real owned scrollbar thumb drag to native minimum"
            row["hit_x_offset"] = offset
            row["prepared_independent_probe_x"] = x
        if left <= x < left + viewport_width:
            native.click(x, caret["y"] + caret["height"] / 2)
            native.state(
                {
                    "caret_position": BOUNDARIES[probe_index],
                    "selection_start": BOUNDARIES[probe_index],
                    "selection_end": BOUNDARIES[probe_index],
                }
            )
            row["hit_byte"] = native.app.state["caret_position"]
        else:
            errors.append(f"narrow RTL endpoint {index}: independent endpoint hit is unreachable inside viewport")
            row["hit_not_sent"] = "Independent point lies outside the owned editor text viewport"
        rows.append(row)
    record(native.fixture.logs / "04-narrow-reachability.json", rows)
    screenshot_windows(native.user, native.editor, native.fixture.logs / "04-narrow-paint.png", presented=True)
    assert native.user.SetWindowPos(
        native.frame,
        None,
        rect.left,
        rect.top,
        rect.right - rect.left,
        rect.bottom - rect.top,
        SWP_NOZORDER | SWP_NOACTIVATE,
    )
    native.state()


def modes(fixture, args):
    document = fixture.directory / "mixed-modes.txt"
    document.write_bytes(FILE_BYTES)
    fixture.config.write_text(
        "[Settings]\nSaveSettings=0\nWarnLineEndings=0\nFileWatchingMode=0\nWordWrap=0\n"
        "ShowLineNumbers=0\nShowBookmarkMargin=0\nShowCodeFolding=0\n"
        "EditLayoutRTL=0\nRenderingTechnology=1\nBidirectional=0\n"
        "[Settings2]\nUILanguage=1033\n[Styles]\nStyleTheme=0\n"
        "[Global Styles]\nDefault Text Style=font:Segoe UI; size:16; fore:#000000; back:#FFFFFF\n",
        encoding="utf-16",
        newline="\r\n",
    )
    imported = fixture.config.read_bytes()
    app = fixture.launch(startup=document)
    errors = []
    try:
        native = Native(fixture, app)
        assert app.state["technology"] == "1" and app.state["bidirectional"] == "0", app.state
        assert app.state["length"] == str(len(UTF8)) and app.state["encoding"] == "UTF-16LE" and app.state["bom"] == "1"
        original_hwnd, original_pid = native.editor, app.process.pid
        # Seed real redo history before any direction transition.
        seek(native, 0)
        events = []
        for flags in (KEYEVENTF_UNICODE, KEYEVENTF_UNICODE | KEYEVENTF_KEYUP):
            event = Input(kind=1)
            event.payload.keyboard = Keyboard(0, ord("X"), flags, 0, 0)
            events.append(event)
        native.packet(events)
        native.state({"length": len(UTF8) + 1, "can_undo": 1})
        native.key(ord("Z"), VK_CONTROL)
        native.state({"length": len(UTF8), "can_redo": 1, "dirty": 0})
        before = {key: app.state[key] for key in DOCUMENT_FIELDS}
        record(
            fixture.logs / "oracle-input.json",
            {
                "text": TEXT,
                "codepoints": [f"U+{ord(c):04X}" for c in TEXT],
                "utf8_hex": UTF8.hex(),
                "file_hex": FILE_BYTES.hex(),
                "representatives": REPRESENTATIVES,
                "reference_sha256": hashlib.sha256(args.reference.read_bytes()).hexdigest(),
                "legacy_source": "pin89b8 LocationFromPosition line-start shortcut; original326-clusters-01 line1/3",
                "painted_legacy_caret": "Native-layout path inferred from pinned DrawCarets source; no new original pixel capture",
            },
        )
        first_none = wide_stage(native, args, None, "01-none", errors)
        stages = (
            (("Left to Right", "LTR", 1, "02-ltr"),)
            if args.measure_only
            else (
                ("Left to Right", "LTR", 1, "02-ltr"),
                ("Right to Left", "RTL", 2, "03-rtl"),
                ("None", None, 0, "05-none"),
            )
        )
        for label, mode, value, name in stages:
            identity = canonical_menus(app.state)[BIDI_GROUP][label]["identity"]
            native.menu(identity)
            native.state({"bidirectional": value})
            assert menus(app.state)[identity]["checked"] == "1"
            assert int(app.state["editor_handle"]) == original_hwnd and app.process.pid == original_pid
            assert {key: app.state[key] for key in DOCUMENT_FIELDS} == before, app.state
            rows = wide_stage(native, args, mode, name, errors)
            if mode == "RTL":
                _, width, _, _ = viewport(native)
                sdk = reference(native, args, mode, width, "03-rtl-before-narrow")
                narrow_rtl(native, args, sdk, errors)
            if mode is None:
                assert rows == first_none, (
                    "Returning to None restores its initial disabled geometry and paint",
                    rows,
                    first_none,
                )
            copied = copy_hebrew(native)
            native.key(ord("S"), VK_CONTROL)
            native.state()
            assert document.read_bytes() == FILE_BYTES, "Real Save preserves exact UTF16LE BOM and logical order"
            assert fixture.config.read_bytes() == imported, "Direction choices do not save the INI implicitly"
            record(fixture.logs / (name + "-document.json"), {"copied": copied, "state": app.state})
        # Existing undo/redo survives the entire runtime mode sequence.
        native.key(ord("Y"), VK_CONTROL)
        native.state({"length": len(UTF8) + 1, "can_undo": 1})
        native.key(ord("S"), VK_CONTROL)
        native.state()
        assert document.read_bytes() == b"\xff\xfe" + ("X" + TEXT).encode("utf-16-le")
        native.key(ord("Z"), VK_CONTROL)
        native.state({"length": len(UTF8)})
        native.key(ord("S"), VK_CONTROL)
        native.state()
        assert document.read_bytes() == FILE_BYTES
        record(
            fixture.logs / "result.json",
            {
                "errors": errors,
                "measure_only": args.measure_only,
                "compatibility": "Native leading geometry; measured pinned LTR position0 discrepancy retained as data",
                "saved_hex": document.read_bytes().hex(),
                "state": app.state,
            },
        )
        app.close()
        assert not errors, errors
    except BaseException as error:
        if app.process.poll() is None:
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
    parser.add_argument(
        "--measure-only",
        action="store_true",
        help="Only initial None and explicit LTR; retain raw compatibility difference",
    )
    args = parser.parse_args()
    assert sys.platform == "win32"
    assert args.cmake_dir is not None or args.prebuilt_package
    args.evidence = args.evidence.resolve()
    args.evidence.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix="editor-modes-", dir=args.evidence) as name:
        directory = Path(name).resolve()
        fixture = ThemeAcceptance(args, directory)
        try:
            modes(fixture, args)
        except BaseException:
            shutil.copytree(directory, args.evidence / ("modes-failure-" + directory.name))
            raise
    print("PASS: fixed mixed-text mode compatibility, native editing and independent layout checks", flush=True)


if __name__ == "__main__":
    main()
