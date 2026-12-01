"""Independently observe and activate the real KDE host's rendered application icon."""

import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

from localization_native import Dialogs
from localization_package import Child


def main():
    driver = Dialogs()
    from gi.repository import GLib

    host = Child(int(sys.argv[1]))
    deadline = time.monotonic() + 10
    observed = []
    while time.monotonic() < deadline:
        if not Path(os.environ["WXNOTEPAD_KDE_NATIVE_READY"]).exists():
            time.sleep(0.01)
            continue
        observed = []
        for window in driver.windows(host):
            for item in driver.children(window):
                name = item.get_name()
                observed.append((item.get_role_name(), name))
                if "wxnotepad" not in name:
                    continue
                state = item.get_state_set()
                if not state.contains(driver.atspi.StateType.SHOWING):
                    continue
                component = item.get_component_iface()
                if component is None:
                    continue
                rectangle = component.get_extents(driver.atspi.CoordType.SCREEN)
                if rectangle.width <= 0 or rectangle.height <= 0:
                    continue
                action = item.get_action_iface()
                if action is None:
                    continue
                names = [action.get_action_name(index) for index in range(action.get_n_actions())]
                print(
                    "KDE rendered icon:",
                    name,
                    item.get_role_name(),
                    (rectangle.x, rectangle.y, rectangle.width, rectangle.height),
                    names,
                    flush=True,
                )
                if shutil.which("import"):
                    capture = Path.cwd() / "Testing/Temporary" / f"kde-tray-host-{host.pid}.png"
                    capture.parent.mkdir(parents=True, exist_ok=True)
                    subprocess.run(
                        ["import", "-display", os.environ["DISPLAY"], "-window", "root", str(capture)],
                        check=True,
                        timeout=2,
                    )
                    print("Actual private tray screenshot:", capture, flush=True)
                    if os.environ.get("GDK_BACKEND") == "wayland":
                        scene = subprocess.check_output(["weston-debug", "scene-graph"], text=True, timeout=2)
                        capture.with_suffix(".scene.txt").write_text(scene, encoding="utf-8")
                        print(
                            "Actual Qt accessible top-level and local icon extents:",
                            window.get_name(),
                            window.get_component_iface().get_extents(driver.atspi.CoordType.SCREEN),
                            component.get_extents(driver.atspi.CoordType.WINDOW),
                            flush=True,
                        )
                if sys.argv[2] == "nativemenu":
                    mailbox = Path(os.environ["WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS"])
                    x, y = rectangle.x + rectangle.width // 2, rectangle.y + rectangle.height // 2
                    if os.environ.get("GDK_BACKEND") == "wayland":
                        local = component.get_extents(driver.atspi.CoordType.WINDOW)
                        client = window.get_component_iface().get_extents(driver.atspi.CoordType.WINDOW)
                        scene = subprocess.check_output(["weston-debug", "scene-graph"], text=True, timeout=2)
                        geometry = re.findall(
                            rf"role xdg_toplevel, PID {host.pid}, surface ID (\d+),[^\n]+\n\s*position: \((-?\d+), (-?\d+)\) -> \((-?\d+), (-?\d+)\)",
                            scene,
                        )
                        assert len(geometry) == 1, ("One owned actual KDE host surface", geometry)
                        surface, left, top, right, bottom = map(int, geometry[0])
                        border = (right - left - client.width) // 2
                        caption_height = bottom - top - client.height - border
                        x, y = (
                            left + border + local.x + local.width // 2,
                            top + caption_height + local.y + local.height // 2,
                        )
                        print(
                            "Actual compositor frame/client/icon mapping:",
                            (left, top, right, bottom),
                            (client.x, client.y, client.width, client.height),
                            (local.x, local.y, local.width, local.height),
                            "pointer",
                            (x, y),
                            flush=True,
                        )
                        expiry = time.monotonic_ns() // 1000 + 4_000_000
                        mailbox.write_text(f"prepare:{host.pid}:{surface}:{expiry}", encoding="utf-8")
                        while mailbox.read_text(encoding="utf-8") and time.monotonic_ns() // 1000 < expiry:
                            time.sleep(0.01)
                        assert not mailbox.read_text(encoding="utf-8"), (
                            "the real compositor releases its startup input curtain"
                        )
                        mailbox.write_text(
                            f"pointer:{host.pid}:{surface}:{x - left}:{y - top}:{expiry}", encoding="utf-8"
                        )
                        while mailbox.read_text(encoding="utf-8") and time.monotonic_ns() // 1000 < expiry:
                            time.sleep(0.01)
                        assert not mailbox.read_text(encoding="utf-8"), (
                            "owned native surface pointer mapping is acknowledged"
                        )
                        weston_log = (Path(os.environ["XDG_RUNTIME_DIR"]) / "weston.log").read_text(encoding="utf-8")
                        weston_window = re.search(r"x11 output .* window id (\d+)", weston_log).group(1)
                        native = subprocess.check_output(
                            ["xdotool", "getwindowgeometry", "--shell", weston_window], text=True
                        )
                        viewport = dict(line.split("=", 1) for line in native.splitlines())
                        expected = x + int(viewport["X"]), y + int(viewport["Y"])
                        while time.monotonic_ns() // 1000 < expiry:
                            actual = dict(
                                line.split("=", 1)
                                for line in subprocess.check_output(
                                    ["xdotool", "getmouselocation", "--shell"], text=True
                                ).splitlines()
                            )
                            if (int(actual["X"]), int(actual["Y"])) == expected:
                                break
                            time.sleep(0.01)
                        assert (int(actual["X"]), int(actual["Y"])) == expected, (
                            "Actual physical pointer reaches the owned rendered icon",
                            actual,
                            expected,
                        )
                        print("Actual native pointer:", actual, flush=True)
                        subprocess.run(["xdotool", "click", "3"], check=True, timeout=2)
                    else:
                        mailbox.write_text(f"click:{x},{y},3", encoding="utf-8")
                    if shutil.which("import"):
                        subprocess.run(
                            [
                                "import",
                                "-display",
                                os.environ["DISPLAY"],
                                "-window",
                                "root",
                                str(capture.with_name(capture.stem + "-menu.png")),
                            ],
                            check=True,
                            timeout=2,
                        )
                    menu_deadline = time.monotonic() + 4
                    observed_menu = []
                    while time.monotonic() < menu_deadline:
                        observed_menu = []
                        try:
                            for popup in driver.windows(host):
                                for child in driver.children(popup):
                                    caption = child.get_name()
                                    observed_menu.append((child.get_role_name(), caption))
                                    if caption == "Open wxnotepad" and child.get_role() == driver.atspi.Role.MENU_ITEM:
                                        assert child.get_state_set().contains(driver.atspi.StateType.SHOWING), (
                                            "KDE tray menu is actually visible"
                                        )
                                        assert child.get_action_iface().do_action(0), (
                                            "Activate the actual rendered KDE Open menu item"
                                        )
                                        print(
                                            "PASS: native pointer opens the actual KDE tray menu and its rendered Open action restores",
                                            observed_menu,
                                            flush=True,
                                        )
                                        return
                        except GLib.GError as error:
                            if (
                                error.domain != "atspi_error"
                                or error.code != 1
                                or "No such object path" not in error.message
                            ):
                                raise
                        time.sleep(0.05)
                    raise AssertionError(
                        ("No actual KDE tray context menu after the native right click", observed_menu)
                    )
                activation = next(
                    (index for index, label in enumerate(names) if label.casefold() in ("press", "click", "activate")),
                    None,
                )
                if activation is None:
                    raise AssertionError(("Actual KDE icon has no activation action", names))
                assert action.do_action(activation), "Actual KDE accessible icon activation succeeds"
                print("PASS: actual KDE host rendered an icon and accepted its native accessibility action", flush=True)
                return
        time.sleep(0.05)
    raise AssertionError(("No visible, actionable application icon in the actual KDE host", observed))


if __name__ == "__main__":
    main()
