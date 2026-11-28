"""Unified color modes through the real relocated packaged application."""

import argparse
import sys
import tempfile
from pathlib import Path

from localization_layout import owned_topmost, screenshot_windows
from localization_package import menu_id, read_settings, wait_child
from style_theme_process import DOCUMENT_FIELDS, ThemeAcceptance, checked, close, record, theme_id


def capture(fixture, app, name):
    if sys.platform == "win32":
        window = int(app.state["frame_handle"])
        with owned_topmost(fixture.dialogs, app.process, window):
            screenshot_windows(fixture.dialogs.user, window, fixture.logs / (name + ".png"), presented=True)


def basic(fixture):
    # An existing INI with omitted StyleTheme is a legacy Light preference.
    fixture.config.write_text("[Settings]\nSaveSettings=0\n[Settings2]\nUILanguage=1033\n", encoding="utf-16")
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
        assert not fixture.config.with_name("Notepad4 DarkTheme.ini").exists(), "Selection needs no user Dark file"
        previous = {path.name for path in fixture.observation.iterdir()}
        before = fixture.config.read_bytes()
        app.choose(menu_id(app.state, "New Window"))
        child = wait_child(fixture.observation, previous)
        try:
            checked(child, "en", None)
            assert child.state["native_dark"] == app.state["native_dark"], "New windows inherit unsaved System mode"
        finally:
            close(child)
        assert fixture.config.read_bytes() == before, "New Window does not save an unsaved mode preference"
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
    fixture.config.write_text("[Settings]\nSaveSettings=0\n[Settings2]\nUILanguage=1033\n", encoding="utf-16")
    document = fixture.directory / "forced-theme.cpp"
    document.write_bytes(b"int main() {}\r\n")
    before = fixture.config.read_bytes()
    app = fixture.launch(startup=document, overrides={"GTK_THEME": "Adwaita"})
    try:
        checked(app, "en", False)
        original = dict(app.state)
        app.begin("menu", str(theme_id(app.state, "en", True)))
        title = "Could not change color mode"
        window = fixture.dialogs.wait(app.process, title)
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


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", type=Path)
    parser.add_argument("--prebuilt-package", action="store_true")
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument("--scenario", choices=("basic", "external-theme"), default="basic")
    args = parser.parse_args()
    args.evidence.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="wxnotepad-color-mode-") as directory:
        fixture = ThemeAcceptance(args, Path(directory))
        (basic if args.scenario == "basic" else external_theme)(fixture)


if __name__ == "__main__":
    main()
