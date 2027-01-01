"""Independently observe and activate the real KDE host's rendered application icon."""

import os
import re
import subprocess
import sys
import time
from pathlib import Path

from localization_native import Dialogs
from support.observed_app import Child
from tools.runtime.weston_scene import mapped_toplevel


def restore_native_window():
    process = int(sys.argv[1])
    surface = None if sys.argv[3] == "any" else int(sys.argv[3])
    mailbox = Path(os.environ["WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS"])
    diagnostics = Path(str(mailbox) + ".diagnostics")
    deadline = time.monotonic() + 4

    def key(phase, name):
        sequence = time.monotonic_ns()
        mailbox.write_text(f"trace:{sequence}:{phase}:{name}", encoding="utf-8")
        completed = f"\tevent=driver.inject-complete\tgesture={sequence}\t"
        while time.monotonic() < deadline:
            if diagnostics.exists() and completed in diagnostics.read_text(encoding="utf-8"):
                return
            time.sleep(0.01)
        raise AssertionError(("Owned native switcher key completes within the observation budget", phase, name))

    try:
        key("keydown", "Super_L")
        key("keydown", "Tab")
        key("keyup", "Tab")
        while time.monotonic() < deadline:
            scene = subprocess.check_output(["weston-debug", "scene-graph"], text=True, timeout=2)
            if mapped_toplevel(scene, process, surface):
                if surface is None:
                    matches = re.findall(rf"role xdg_toplevel, PID {process}, surface ID (\d+),", scene)
                    assert len(matches) == 1, ("One actual owned fallback window in the native switcher", matches)
                    surface = int(matches[0])
                break
            time.sleep(0.01)
        assert mapped_toplevel(scene, process, surface), "Native switcher exposes the actual minimized editor"

        def selection(snapshot):
            views, selected = [], []
            for section in re.split(r"(?=^\tView )", snapshot, flags=re.MULTILINE):
                identity = re.match(r"\tView \d+ \(role xdg_toplevel, PID (\d+), surface ID (\d+),", section)
                if identity is None:
                    continue
                view = tuple(map(int, identity.groups()))
                if not mapped_toplevel(snapshot, *view):
                    continue
                views.append(view)
                # The actual switcher dims every unselected native view to
                # alpha .25; its selected view retains alpha 1 (omitted).
                if not re.search(r"^\s*alpha:", section, re.MULTILINE):
                    selected.append(view)
            assert len(selected) == 1, ("Actual native switcher has one visibly selected view", selected)
            return views, selected[0]

        views, selected = selection(scene)
        for _ in views:
            if selected == (process, surface):
                break
            previous = selected
            key("keydown", "Tab")
            key("keyup", "Tab")
            while time.monotonic() < deadline:
                scene = subprocess.check_output(["weston-debug", "scene-graph"], text=True, timeout=2)
                _, selected = selection(scene)
                if selected != previous:
                    break
                time.sleep(0.01)
        assert selected == (process, surface), "The actual native switcher visibly selects the owned editor"
        print("Native switcher views and visibly selected owned editor:", views, selected, flush=True)
        key("keyup", "Super_L")
    finally:
        subprocess.run(["xdotool", "keyup", "Super_L"], check=True, timeout=2)


def main():
    if sys.argv[2] == "restore":
        restore_native_window()
        return
    driver = Dialogs()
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
                    menu_deadline = time.monotonic() + 4
                    while time.monotonic() < menu_deadline:
                        if os.environ.get("GDK_BACKEND") == "x11":
                            candidates = subprocess.run(
                                ["xdotool", "search", "--onlyvisible", "--pid", str(host.pid)],
                                capture_output=True,
                                text=True,
                                timeout=2,
                            )
                            for identity in candidates.stdout.splitlines():
                                kind = subprocess.check_output(
                                    ["xprop", "-id", identity, "_NET_WM_WINDOW_TYPE"], text=True, timeout=2
                                )
                                if "_NET_WM_WINDOW_TYPE_POPUP_MENU" not in kind:
                                    continue
                                native = subprocess.check_output(
                                    ["xdotool", "getwindowgeometry", "--shell", identity], text=True, timeout=2
                                )
                                bounds = dict(line.split("=", 1) for line in native.splitlines())
                                menu_x = int(bounds["X"]) + int(bounds["WIDTH"]) // 2
                                menu_y = int(bounds["Y"]) + int(bounds["HEIGHT"]) // 4
                                subprocess.run(
                                    ["xdotool", "mousemove", "--sync", str(menu_x), str(menu_y)], check=True, timeout=2
                                )
                                subprocess.run(["xdotool", "click", "1"], check=True, timeout=2)
                                print(
                                    "PASS: actual owned X11 popup menu and native Open row click",
                                    bounds,
                                    (menu_x, menu_y),
                                    flush=True,
                                )
                                return
                        if os.environ.get("GDK_BACKEND") == "wayland":
                            menu_scene = subprocess.check_output(["weston-debug", "scene-graph"], text=True, timeout=2)
                            popups = re.findall(
                                rf"role xdg_popup, PID {host.pid},[^\n]+\n\s*position: \((-?\d+), (-?\d+)\) -> \((-?\d+), (-?\d+)\)",
                                menu_scene,
                            )
                            if len(popups) == 1:
                                menu_left, menu_top, menu_right, menu_bottom = map(int, popups[0])
                                assert menu_right > menu_left and menu_bottom > menu_top, (
                                    "actual owned native menu has visible bounds"
                                )
                                # The pinned tray menu's first action is Open;
                                # choose its row inside the actual popup, away from borders/shadows.
                                menu_x = (menu_left + menu_right) // 2 + int(viewport["X"])
                                menu_y = menu_top + (menu_bottom - menu_top) // 4 + int(viewport["Y"])
                                subprocess.run(
                                    ["xdotool", "mousemove", "--sync", str(menu_x), str(menu_y)], check=True, timeout=2
                                )
                                subprocess.run(["xdotool", "click", "1"], check=True, timeout=2)
                                print(
                                    "PASS: actual KDE xdg_popup and native Open row click",
                                    (menu_left, menu_top, menu_right, menu_bottom),
                                    (menu_x, menu_y),
                                    flush=True,
                                )
                                return
                        time.sleep(0.05)
                    raise AssertionError("No actual KDE tray context menu after the native right click")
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
