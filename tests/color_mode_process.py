"""Unified color modes through the real relocated packaged application."""

import argparse
import ctypes
import json
import struct
import subprocess
import sys
import tempfile
import zlib
from ctypes import wintypes
from pathlib import Path

from localization_layout import capture_and_check, owned_topmost, screenshot_windows
from style_theme_process import DOCUMENT_FIELDS, ThemeAcceptance, checked, close, record, theme_id
from support.app_package import environment, menu_id, read_settings
from support.observed_app import Process, wait_child


def capture(fixture, app, name):
    if sys.platform == "win32":
        window = int(app.state["frame_handle"])
        with owned_topmost(fixture.dialogs, app.process, window):
            screenshot_windows(fixture.dialogs.user, window, fixture.logs / (name + ".png"), presented=True)


def basic(fixture):
    # An existing INI with omitted StyleTheme is a legacy Light preference.
    # Use the application's canonical UTF-16/BOM/CRLF file format so closing
    # the child exercises preference persistence without first normalizing LF.
    fixture.config.write_text(
        "[Settings]\nSaveSettings=0\n[Settings2]\nUILanguage=1033\n", encoding="utf-16", newline="\r\n"
    )
    document = fixture.directory / "color-mode.cpp"
    original = b"\xef\xbb\xbfint main() {\r\n  // color modes\r\n}\r\n"
    document.write_bytes(original)
    app = fixture.launch(startup=document)
    try:
        menu_id(app.state, "Color Mode")
        checked(app, "en", False)
        baseline = dict(app.state)
        for name, mode, background, native_dark in (
            ("dark", True, 0x1E1E1E, "1"),
            ("light", False, 0xFFFFFF, "0"),
            ("system", None, None, None),
        ):
            app.choose(theme_id(app.state, "en", mode))
            checked(app, "en", mode)
            if background is None:
                background = 0x1E1E1E if app.state["native_dark"] == "1" else 0xFFFFFF
            assert app.state["style_background_at_caret"] == str(background), app.state
            if native_dark is not None:
                assert app.state["native_dark"] == native_dark, app.state
            for field in (*DOCUMENT_FIELDS, "editor_handle", "can_undo", "can_redo", "fold_headers"):
                assert app.state[field] == baseline[field], (field, baseline[field], app.state[field])
            before = fixture.config.read_bytes()
            app.choose(theme_id(app.state, "en", mode))
            assert fixture.config.read_bytes() == before, "Selecting the same mode writes no settings"
            app.send("save")
            assert document.read_bytes() == original, "Color modes preserve actual saved document bytes"
            record(fixture, name, app)
            capture(fixture, app, name)
        assert not fixture.config.with_name("wxnotepad DarkTheme.ini").exists(), "Selection needs no user Dark file"
        previous = {path.name for path in fixture.observation.iterdir()}
        before = fixture.config.read_bytes()
        app.choose(menu_id(app.state, "New Window"))
        child = wait_child(fixture.observation, previous)
        try:
            checked(child, "en", None)
            assert child.state["native_dark"] == app.state["native_dark"], "New windows inherit unsaved System mode"
        finally:
            close(child)
        after = fixture.config.read_bytes()
        if after != before:
            (fixture.logs / "new-window-config-before.ini").write_bytes(before)
            (fixture.logs / "new-window-config-after.ini").write_bytes(after)
        assert after == before, "New Window does not save an unsaved mode preference"
        app.choose(menu_id(app.state, "Save Settings Now"))
        saved = read_settings(fixture.config)
        assert saved["wxnotepad"].getint("ColorMode") == 0, "System persists separately from effective StyleTheme"
    finally:
        close(app)
    app = fixture.launch(startup=document)
    try:
        checked(app, "en", None)
        record(fixture, "system-restart", app)
    finally:
        close(app)
    print("PASS: packaged native/editor modes, legacy migration, no-op, saved bytes and System restart", flush=True)


def external_theme(fixture):
    fixture.config.write_text(
        "[Settings]\nSaveSettings=0\n[Settings2]\nUILanguage=1033\n", encoding="utf-16", newline="\r\n"
    )
    document = fixture.directory / "forced-theme.cpp"
    document.write_bytes(b"int main() {}\r\n")
    before = fixture.config.read_bytes()
    app = fixture.launch(startup=document, overrides={"GTK_THEME": "Adwaita"})
    try:
        checked(app, "en", False)
        original = dict(app.state)
        app.begin("menu", str(theme_id(app.state, "en", True)))
        # GTK exposes the native error alert's accessible name as "Error";
        # the exact application-owned body remains the feedback oracle.
        title = "Could not change color mode" if sys.platform == "win32" else "Error"
        try:
            window = fixture.dialogs.wait(
                app.process, title, message="The current desktop appearance prevents changing the color mode."
            )
        except AssertionError:
            observed = [
                {"title": fixture.dialogs.title(window), "texts": fixture.dialogs.texts(window)}
                for window in fixture.dialogs.windows(app.process)
            ]
            (fixture.logs / "native-refusal-dialogs.json").write_text(json.dumps(observed, indent=2), encoding="utf-8")
            for window in fixture.dialogs.windows(app.process):
                if fixture.dialogs.title(window) == "Error":
                    fixture.dialogs.answer(app.process, "ok", "Error", window=window)
            raise
        assert "The current desktop appearance prevents changing the color mode." in fixture.dialogs.texts(window)
        fixture.dialogs.answer(app.process, "ok", title, window=window)
        app.finish()
        checked(app, "en", False)
        for field in (*DOCUMENT_FIELDS, "native_dark", "style_background_at_caret", "editor_handle"):
            assert app.state[field] == original[field], (field, original[field], app.state[field])
        assert fixture.config.read_bytes() == before, "A rejected native switch does not persist a false choice"
        record(fixture, "external-theme-refusal", app)
    finally:
        close(app)
    print("PASS: GTK_THEME refusal is visible and retains native/editor mode and preference", flush=True)


def startup_refusal(fixture):
    fixture.config.write_text(
        "[Settings]\nSaveSettings=0\nFileWatchingMode=0\n[Settings2]\nUILanguage=1033\n"
        "[wxnotepad]\nColorMode=2\n[Styles]\nStyleTheme=1\n"
        "[Global Styles]\nDefault Code Style=font:$(Code); size:13\n",
        encoding="utf-16",
        newline="\r\n",
    )
    dark = fixture.config.with_name("wxnotepad DarkTheme.ini")
    dark.write_text(
        "[Global Styles]\nDefault Code Style=font:$(Code); size:14; fore:#D4D4D4; back:#1E1E1E\n",
        encoding="utf-16",
        newline="\r\n",
    )
    profiles = {path: path.read_bytes() for path in (fixture.config, dark)}
    document = fixture.directory / "startup-refusal.cpp"
    original = b"int main() {}\r\n"
    document.write_bytes(original)
    folder = fixture.directory / "startup-observer"
    folder.mkdir()
    child_environment = environment(fixture.executable, fixture.observation)
    child_environment["GTK_THEME"] = "Adwaita"
    app = None
    with (fixture.logs / "startup-stderr.log").open("wb") as output:
        process = subprocess.Popen(
            [str(fixture.executable), "--observe", str(folder), "--startup-file", str(document)],
            env=child_environment,
            cwd=fixture.working,
            stdout=output,
            stderr=output,
        )
        try:
            title = "Error"
            message = "The current desktop appearance prevents changing the color mode."
            window = fixture.dialogs.wait(process, title, message=message)
            assert message in fixture.dialogs.texts(window)
            fixture.dialogs.answer(process, "ok", title, window=window)
            app = Process.attach(folder, process, lambda state: state["sequence"] == "0")
            checked(app, "en", True)
            assert app.state["native_dark"] == "0", app.state
            assert app.state["style_background_at_caret"] == str(0xFFFFFF), app.state
            assert app.state["font_size_fractional"] == "1300", app.state
            for path, before in profiles.items():
                assert path.read_bytes() == before, "Rejected startup preserves the desired mode and both profiles"
            assert document.read_bytes() == original
            record(fixture, "startup-native-refusal", app)
        finally:
            if app is not None:
                close(app)
            elif process.poll() is None:
                process.terminate()
                process.wait(timeout=10)
    for path, before in profiles.items():
        assert path.read_bytes() == before, "SaveSettings=0 retains the desired preference after fallback startup"
    print(
        "PASS: startup refusal is visible, native/editor appearance is coherent and desired profiles remain unchanged",
        flush=True,
    )


def gtk_high_contrast(fixture):
    assert sys.platform != "win32", "This scenario exercises native GTK HighContrast variants"
    document = fixture.directory / "contrast.txt"
    original = b"Readable native high contrast\r\n"
    document.write_bytes(original)
    variants = {}
    for label, theme in (("light", "HighContrast"), ("inverse", "HighContrast:dark")):
        # Deliberately unreadable user styles make the temporary accessibility
        # override observable. They must remain exactly as saved on disk.
        fixture.config.write_text(
            "[Settings]\nSaveSettings=0\nFileWatchingMode=0\n[Settings2]\nUILanguage=1033\n"
            "[wxnotepad]\nColorMode=1\n[Global Styles]\n"
            "Default Text Style=font:$(Text); size:13; fore:#FFFFFF; back:#FFFFFF\n"
            "Default Code Style=font:$(Code); size:13; fore:#FFFFFF; back:#FFFFFF\n",
            encoding="utf-16",
            newline="\r\n",
        )
        before = fixture.config.read_bytes()
        app = fixture.launch(startup=document, overrides={"GTK_THEME": theme})
        try:
            checked(app, "en", False)
            assert app.state["style_foreground_at_caret"] == app.state["native_window_foreground"], app.state
            assert app.state["style_background_at_caret"] == app.state["native_window_background"], app.state
            assert app.state["style_foreground_at_caret"] != app.state["style_background_at_caret"], app.state
            assert app.state["font_size_fractional"] == "1300", app.state
            app.choose(menu_id(app.state, "No Blink"))
            assert app.state["caret_period"] == "0", app.state
            assert fixture.config.read_bytes() == before, "Temporary native HC colors do not overwrite custom styles"
            assert document.read_bytes() == original
            record(fixture, "gtk-high-contrast-" + label, app)
            # The app can acknowledge No Blink before AT-SPI publishes its frame.
            frame = fixture.dialogs.wait(app.process, app.state["title"])
            capture_and_check(
                fixture.dialogs, app, frame, fixture.logs / ("gtk-hc-" + label + ".png"), system_dialog=True
            )
            variants[theme] = {
                "native_dark": app.state["native_dark"],
                "foreground": app.state["native_window_foreground"],
                "background": app.state["native_window_background"],
            }
        finally:
            close(app)
    (fixture.logs / "gtk-hc-variants.json").write_text(json.dumps(variants, indent=2), encoding="utf-8")
    print(
        "PASS: actual GTK HighContrast colors override unreadable styles without saving them; inverse availability recorded",
        flush=True,
    )


def selected_glyph_pixels(path, selected_bgr, line_height):
    data = Path(path).read_bytes()
    width, height = struct.unpack_from(">II", data, 16)
    offset, chunks = 8, []
    while offset < len(data):
        length = struct.unpack_from(">I", data, offset)[0]
        if data[offset + 4 : offset + 8] == b"IDAT":
            chunks.append(data[offset + 8 : offset + 8 + length])
        offset += length + 12
    rows = zlib.decompress(b"".join(chunks))
    stride = width * 3 + 1
    background = (selected_bgr & 255, (selected_bgr >> 8) & 255, (selected_bgr >> 16) & 255)

    def pixel(x, y):
        assert rows[y * stride] == 0
        start = y * stride + 1 + x * 3
        return tuple(rows[start : start + 3])

    def same_background(rgb):
        return max(abs(a - b) for a, b in zip(rgb, background)) <= 3

    # Night Sky's selection rectangle is distinct from the title bar. Require a
    # continuous selected row across the first line's text area, away from margins.
    first = next(y for y in range(min(height, 400)) if sum(same_background(pixel(x, y)) for x in range(100, 400)) > 280)

    def luminance(rgb):
        def linear(value):
            value /= 255
            return value / 12.92 if value <= 0.04045 else ((value + 0.055) / 1.055) ** 2.4

        return sum(weight * linear(value) for weight, value in zip((0.2126, 0.7152, 0.0722), rgb))

    back_luma = luminance(background)
    count = 0
    for y in range(first + 4, first + line_height - 4):
        for x in range(100, 400):
            fore_luma = luminance(pixel(x, y))
            ratio = (max(fore_luma, back_luma) + 0.05) / (min(fore_luma, back_luma) + 0.05)
            count += ratio >= 4.5
    return count


def high_contrast(fixture):
    assert sys.platform == "win32", "This native high-contrast scenario requires the approved Windows VM"
    user = fixture.dialogs.user

    class HighContrast(ctypes.Structure):
        _fields_ = [("size", wintypes.UINT), ("flags", wintypes.DWORD), ("scheme", wintypes.LPWSTR)]

    contrast = HighContrast(size=ctypes.sizeof(HighContrast))
    assert user.SystemParametersInfoW(0x42, contrast.size, ctypes.byref(contrast), 0) and contrast.flags & 1, (
        "Enable high contrast manually before this scenario"
    )
    document = fixture.directory / "contrast.cpp"
    original = b"int main() {\r\n  // selected text must remain visible\r\n}\r\n"
    document.write_bytes(original)
    for technology, label in ((0, "gdi"), (1, "direct2d")):
        fixture.config.write_text(
            f"[Settings]\nSaveSettings=0\nFileWatchingMode=0\nRenderingTechnology={technology}\n[Settings2]\nUILanguage=1033\n[wxnotepad]\nColorMode=2\n",
            encoding="utf-16",
        )
        before = fixture.config.read_bytes()
        app = fixture.launch(startup=document)
        try:
            checked(app, "en", True)
            assert int(app.state["style_background_at_caret"]) == user.GetSysColor(5), app.state
            assert int(app.state["style_foreground_at_caret"]) == user.GetSysColor(8), app.state
            app.send("menu", "Edit\tSelect All")
            assert app.state["selection_start"] == "0" and int(app.state["selection_end"]) == len(original)
            app.choose(menu_id(app.state, "No Blink"))
            capture(fixture, app, label + "-selection")
            count = selected_glyph_pixels(
                fixture.logs / (label + "-selection.png"), user.GetSysColor(13), int(app.state["line_height"])
            )
            assert count > 0, (label, "Selected glyphs must retain readable native contrast")
            assert fixture.config.read_bytes() == before, "High contrast does not rewrite the profile or preference"
            assert document.read_bytes() == original
            record(fixture, label + "-high-contrast", app)
            print(
                f"PASS: actual {label} high-contrast selected glyph pixels with readable contrast: {count}", flush=True
            )
        finally:
            close(app)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", type=Path)
    parser.add_argument("--prebuilt-package", action="store_true")
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument(
        "--scenario",
        choices=("basic", "external-theme", "startup-refusal", "gtk-high-contrast", "high-contrast"),
        default="basic",
    )
    args = parser.parse_args()
    args.evidence.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="wxnotepad-color-mode-") as directory:
        fixture = ThemeAcceptance(args, Path(directory))
        {
            "basic": basic,
            "external-theme": external_theme,
            "startup-refusal": startup_refusal,
            "gtk-high-contrast": gtk_high_contrast,
            "high-contrast": high_contrast,
        }[args.scenario](fixture)


if __name__ == "__main__":
    main()
