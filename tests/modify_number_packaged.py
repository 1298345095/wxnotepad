"""Exercise original numeric shortcuts through the real packaged native editor."""

import argparse
import ctypes
import json
import sys
import tempfile
import time
from ctypes import wintypes
from pathlib import Path

from localization_package import menu_id, menus
from localization_process import Acceptance
from resource_process import command, wait_state

KEYS = {"equal": 0xBB, "minus": 0xBD, "KP_Add": 0x6B, "KP_Subtract": 0x6D}
EFFECT_TIMEOUT_SECONDS = 15


def observed_effect(app, expected, latest):
    if "zoom" not in expected:

        def acknowledged(state):
            latest.update(state)
            return all(state[k] == value for k, value in expected.items())

        app.state = wait_state(app.folder, app.process, acknowledged, timeout=EFFECT_TIMEOUT_SECONDS)
        return
    # View-only changes do not trigger the observer's document/selection
    # publication condition. Request a fresh public snapshot within the same
    # effect deadline instead of waiting on an old serialized zoom value.
    deadline = time.monotonic() + EFFECT_TIMEOUT_SECONDS
    while time.monotonic() < deadline:
        app.sequence += 1
        sequence = str(app.sequence)
        command(app.folder, f"{sequence}\nsnapshot\n")
        app.state = wait_state(
            app.folder,
            app.process,
            lambda state: state["sequence"] == sequence,
            timeout=max(0, deadline - time.monotonic()),
        )
        latest.update(app.state)
        if all(app.state[k] == value for k, value in expected.items()):
            return
    raise AssertionError(f"Native effect expected {expected}; observed { {k: latest.get(k) for k in expected} }")


def key(fixture, app, name, expected, control=False, alt=False):
    if sys.platform != "win32":
        fixture.dialogs.key(app, ("ctrl+" if control else "") + ("alt+" if alt else "") + name)
        observed_effect(app, expected, {})
        return
    user = fixture.dialogs.user
    user.GetForegroundWindow.restype = wintypes.HWND
    user.MapVirtualKeyW.argtypes = [wintypes.UINT, wintypes.UINT]
    user.MapVirtualKeyW.restype = wintypes.UINT
    window = int(app.state["frame_handle"])
    if user.GetForegroundWindow() != window:
        fixture.dialogs.activate(window)
    assert user.GetForegroundWindow() == window, "Native input must target the owned packaged editor"
    modifiers = ([0x11] if control else []) + ([0x12] if alt else [])
    virtual_key = KEYS[name]

    class KeyboardInput(ctypes.Structure):
        _fields_ = [
            ("vk", wintypes.WORD),
            ("scan", wintypes.WORD),
            ("flags", wintypes.DWORD),
            ("time", wintypes.DWORD),
            ("extra", ctypes.c_size_t),
        ]

    class InputData(ctypes.Union):
        native_input_union_bytes = 32  # Win64 INPUT includes its 32-byte MOUSEINPUT member.
        _fields_ = [("keyboard", KeyboardInput), ("padding", ctypes.c_byte * native_input_union_bytes)]

    class Input(ctypes.Structure):
        _fields_ = [("kind", wintypes.DWORD), ("data", InputData)]

    user.SendInput.argtypes = [wintypes.UINT, ctypes.POINTER(Input), ctypes.c_int]
    user.SendInput.restype = wintypes.UINT
    events = [(modifier, 0) for modifier in modifiers] + [(virtual_key, 0), (virtual_key, 2)]
    events += [(modifier, 2) for modifier in reversed(modifiers)]
    packet = (Input * len(events))()
    for entry, (native_key, flags) in zip(packet, events):
        entry.kind = 1  # INPUT_KEYBOARD.
        entry.data.keyboard = KeyboardInput(native_key, user.MapVirtualKeyW(native_key, 0), flags, 0, 0)
    assert user.SendInput(len(packet), packet, ctypes.sizeof(Input)) == len(packet), ctypes.get_last_error()
    latest = {}

    try:
        observed_effect(app, expected, latest)
    except AssertionError:
        Path(app.log.name).with_name("native-" + name + "-failure.json").write_text(
            json.dumps({"expected": expected, "before": app.state, "latest": latest}, ensure_ascii=False, indent=2),
            encoding="utf-8",
        )
        raise


def accelerator(app, caption):
    found = [identity for identity, item in menus(app.state).items() if item["label"].partition("\t")[2] == caption]
    assert len(found) == 1, (caption, found)
    return found[0]


def saved(app, path, expected):
    app.send("save")
    assert path.read_bytes() == expected, (expected, path.read_bytes(), app.state)
    assert app.state["dirty"] == "0", app.state


def scenarios(fixture):
    for language, code in ((1033, "en"), (2052, "zh_CN"), (1028, "zh_TW")):
        path = fixture.directory / (code + ".txt")
        path.write_bytes(b"009")
        app = fixture.start(language, startup=path)
        records = []
        try:
            undo = accelerator(app, "Ctrl+Z")
            redo = accelerator(app, "Ctrl+Y")
            select_all = accelerator(app, "Ctrl+A")
            labels = [item["label"] for item in menus(app.state).values()]
            assert not any("Increase Number" in label or "Decrease Number" in label for label in labels)
            for name in KEYS:
                app.choose(select_all)
                key(fixture, app, name, {"dirty": "1"}, control=True, alt=True)
                assert app.state["selection_start"] == "0" and app.state["selection_end"] == "3", app.state
                assert app.state["can_undo"] == "1" and app.state["can_redo"] == "0", app.state
                expected = b"010" if name in ("equal", "KP_Add") else b"008"
                saved(app, path, expected)
                records.append({"key": name, "bytes": expected.decode(), "state": dict(app.state)})
                app.choose(undo)
                saved(app, path, b"009")
                app.choose(redo)
                saved(app, path, expected)
                app.choose(undo)
                saved(app, path, b"009")
            (fixture.logs / (code + "-number-keys.json")).write_text(
                json.dumps(records, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
            )
            for name, expected in (("equal", b"="), ("minus", b"-")):
                app.choose(select_all)
                key(fixture, app, name, {"dirty": "1"})
                saved(app, path, expected)
                app.choose(undo)
                saved(app, path, b"009")
            for name, difference in (("KP_Add", 10), ("KP_Subtract", -10)):
                zoom = int(app.state["zoom"])
                key(fixture, app, name, {"zoom": str(zoom + difference)}, control=True)
                assert app.state["dirty"] == "0" and path.read_bytes() == b"009", app.state
            if code == "en":
                for scheme in ("JSON", "Python", "C/C++", "Plain Text"):
                    app.choose(menu_id(app.state, scheme))
                    metadata = app.state["document_status"]
                    app.choose(select_all)
                    key(fixture, app, "equal", {"dirty": "1"}, control=True, alt=True)
                    saved(app, path, b"010")
                    assert app.state["document_status"] == metadata, (scheme, metadata, app.state)
                    app.choose(undo)
                    saved(app, path, b"009")
            app.close()
        finally:
            app.stop()
    print("PASS: packaged English/Simplified/Traditional native OEM/keypad numbers, saved Undo/Redo, typing and zoom")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    args = parser.parse_args()
    args.evidence.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="modify-number-package-") as name:
        scenarios(Acceptance(args, Path(name).resolve(strict=True)))


if __name__ == "__main__":
    main()
