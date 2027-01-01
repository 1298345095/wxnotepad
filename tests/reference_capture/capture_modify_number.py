"""Capture increase/decrease number literals from the pinned original Windows process."""

import ctypes as c
import json
import subprocess
import sys
import tempfile
import threading
import time
from ctypes import wintypes as w
from pathlib import Path

from original_windows import capture_commands
from original_windows import find_editor_windows as find_editor_windows

PLAIN_TEXT_SAMPLE = "plain text"


def capture_conversions(user, frame, send, text, state, samples):
    return capture_commands(user, frame, send, text, state, samples, [("Increase", 40575), ("Decrease", 40576)])


def capture_selection_cases(user, frame, send, text, state, remote, results):
    for label, setup in [
        ("empty", lambda: send(2160, 3, 3)),
        ("multiple", lambda: (send(2160, 2, 0), send(2573, 7, 5))),
        ("read-only", lambda: (send(2160, 0, 2), send(2171, 1))),
    ]:
        text("12 a 34")
        setup()
        user.SendMessageW(frame, 0x111, 40575, 0)
        result = {"case": label, "after": state()}
        send(2171, 0)
        send(2176)
        result["undo"] = state()
        send(2011)
        result["redo"] = state()
        results.append(result)
    text(PLAIN_TEXT_SAMPLE)
    send(2001, 1, remote)
    send(2176)
    send(2160, 10, 0)
    user.SendMessageW(frame, 0x111, 40575, 0)
    results.append({"case": "unchanged-pending-redo", "after": state()})
    for increase in (True, False):
        capture_direction_selections(user, frame, send, text, state, remote, results, increase)


def capture_direction_selections(user, frame, send, text, state, remote, results, increase):
    command = 40575 if increase else 40576
    for reverse in (False, True):
        text("12 a 34")
        send(2160, 0, 2)
        send(2573, 5 if reverse else 7, 7 if reverse else 5)
        user.SendMessageW(frame, 0x111, command, 0)
        result = {"case": "multiple-history", "increase": increase, "reverse": reverse, "after": state()}
        send(2176)
        result["undo"] = state()
        send(2011)
        result["redo"] = state()
        results.append(result)
    for sample, anchor, caret, readonly in [
        ("0", 0, 1, False),
        ("4294967295", 10, 0, False),
        ("999", 0, 3, True),
        ("中009😀\r\n34\r56\n", 3, 6, False),
    ]:
        text(sample)
        send(2160, anchor, caret)
        send(2171, int(readonly))
        user.SendMessageW(frame, 0x111, command, 0)
        result = {
            "case": "special-selection",
            "increase": increase,
            "before": sample,
            "anchor": anchor,
            "caret": caret,
            "read_only": readonly,
            "after": state(),
        }
        send(2171, 0)
        send(2176)
        result["undo"] = state()
        send(2011)
        result["redo"] = state()
        results.append(result)
    for sample in ("0", "4294967295", PLAIN_TEXT_SAMPLE):
        text(sample)
        send(2001, 1, remote)
        send(2176)
        send(2160, len(sample), 0)
        user.SendMessageW(frame, 0x111, command, 0)
        results.append({"case": "pending-redo", "increase": increase, "before": sample, "after": state()})


def capture_rectangle_notification(user, process, callback, frame, send, state, results):
    send(2422, 1)
    send(2590, 0)
    send(2588, 5)
    command_thread = threading.Thread(target=lambda: user.SendMessageW(frame, 0x111, 40575, 0))
    command_thread.start()
    dialogs = []

    def dialog(hwnd, _):
        pid = w.DWORD()
        user.GetWindowThreadProcessId(hwnd, c.byref(pid))
        name = c.create_unicode_buffer(128)
        user.GetClassNameW(hwnd, name, 128)
        if pid.value == process.pid and name.value == "#32770" and user.IsWindowVisible(hwnd):
            dialogs.append(hwnd)
        return True

    deadline = time.monotonic() + 5
    while not dialogs and time.monotonic() < deadline:
        user.EnumWindows(callback(dialog), 0)
        time.sleep(0.02)
    if not dialogs:
        raise RuntimeError("original rectangle notification was not observed")
    messages = []
    buttons = []
    controls = []
    user.GetWindowTextW.argtypes = [w.HWND, w.LPWSTR, c.c_int]
    user.GetDlgCtrlID.argtypes = [w.HWND]

    def child_text(hwnd, _):
        value = c.create_unicode_buffer(2048)
        user.GetWindowTextW(hwnd, value, len(value))
        if value.value:
            messages.append(value.value)
            name = c.create_unicode_buffer(256)
            user.GetClassNameW(hwnd, name, len(name))
            controls.append({"text": value.value, "class": name.value, "id": user.GetDlgCtrlID(hwnd)})
            if name.value == "Button" and user.IsWindowVisible(hwnd):
                buttons.append(hwnd)
        return True

    user.EnumChildWindows(dialogs[0], callback(child_text), 0)
    results.append({"case": "rectangle-dialog", "message": messages, "controls": controls})
    if len(buttons) != 1:
        raise RuntimeError("owned rectangle notification must expose one OK button", controls)
    user.SendMessageW(buttons[0], 0xF5, 0, 0)  # BM_CLICK sends the real button notification.
    command_thread.join(timeout=5)
    if command_thread.is_alive():
        raise RuntimeError("original rectangular-selection notification did not finish")
    results.append({"case": "rectangle-notification", "message": messages, "after": state()})
    send(2422, 0)


class GuiThreadInfo(c.Structure):
    _fields_ = (
        [("size", w.DWORD), ("flags", w.DWORD)]
        + [(name, w.HWND) for name in ("active", "focus", "capture", "menu", "move", "caret")]
        + [("caret_rectangle", w.RECT)]
    )


class NativeKeyCapture:
    CONTROL, ALT, SHIFT, NUMLOCK = 0x11, 0x12, 0x10, 0x90
    KEYS = (("OEM_PLUS", 0xBB), ("OEM_MINUS", 0xBD), ("ADD", 0x6B), ("SUBTRACT", 0x6D))

    def __init__(self, user, frame, editor, send, text, state, results):
        self.user, self.frame, self.editor = user, frame, editor
        self.send, self.text, self.state, self.results = send, text, state, results
        user.GetForegroundWindow.restype = w.HWND
        user.SetForegroundWindow.argtypes = [w.HWND]
        user.GetKeyState.argtypes = [c.c_int]
        user.keybd_event.argtypes = [w.BYTE, w.BYTE, w.DWORD, c.c_size_t]
        self.initial_numlock = user.GetKeyState(self.NUMLOCK) & 1
        self.modifier_states = {
            str(key): user.GetAsyncKeyState(key) & 0x8000 for key in (self.CONTROL, self.ALT, self.SHIFT, 0x5B, 0x5C)
        }
        if any(self.modifier_states.values()):
            raise RuntimeError("original native keys require released physical modifiers", self.modifier_states)
        user.GetGUIThreadInfo.argtypes = [w.DWORD, c.POINTER(GuiThreadInfo)]
        user.IsWindowEnabled.argtypes = [w.HWND]
        user.GetWindowTextW.argtypes = [w.HWND, w.LPWSTR, c.c_int]

    def focus(self, thread):
        info = GuiThreadInfo()
        info.size = c.sizeof(info)
        if not self.user.GetGUIThreadInfo(thread, c.byref(info)):
            raise c.WinError(c.get_last_error())
        return info.focus

    def window_metadata(self, window):
        owner = w.DWORD()
        self.user.GetWindowThreadProcessId(window, c.byref(owner))
        name = c.create_unicode_buffer(256)
        self.user.GetClassNameW(window, name, len(name))
        return {
            "handle": window,
            "pid": owner.value,
            "class": name.value,
            "enabled": bool(self.user.IsWindowEnabled(window)),
        }

    def inject(self, key, flags=0):
        self.user.keybd_event(key, self.user.MapVirtualKeyW(key, 0), flags, 0)

    def press(self, key):
        self.inject(key)
        self.inject(key, 2)

    def toggle_numlock(self, enabled):
        if (self.user.GetKeyState(self.NUMLOCK) & 1) == enabled:
            return
        self.press(self.NUMLOCK)
        deadline = time.monotonic() + 3
        while (self.user.GetKeyState(self.NUMLOCK) & 1) != enabled and time.monotonic() < deadline:
            time.sleep(0.01)
        if (self.user.GetKeyState(self.NUMLOCK) & 1) != enabled:
            raise RuntimeError("Num Lock did not reach requested state")

    def foreground(self):
        if self.user.GetForegroundWindow() != self.frame:
            self.user.ShowWindow(self.frame, 5)
            self.user.SetForegroundWindow(self.frame)
        deadline = time.monotonic() + 3
        while self.user.GetForegroundWindow() != self.frame and time.monotonic() < deadline:
            time.sleep(0.01)
        if self.user.GetForegroundWindow() != self.frame:
            raise RuntimeError("original native input requires the owned foreground window")

    def desktop_name(self, desktop):
        name = c.create_unicode_buffer(256)
        size = w.DWORD()
        if not desktop or not self.user.GetUserObjectInformationW(desktop, 2, name, c.sizeof(name), c.byref(size)):
            raise c.WinError(c.get_last_error())
        return name.value

    def check_desktops(self, current, target):
        user = self.user
        user.GetThreadDesktop.argtypes = [w.DWORD]
        user.GetThreadDesktop.restype = w.HANDLE
        user.OpenInputDesktop.argtypes = [w.DWORD, w.BOOL, w.DWORD]
        user.OpenInputDesktop.restype = w.HANDLE
        user.CloseDesktop.argtypes = [w.HANDLE]
        user.GetUserObjectInformationW.argtypes = [w.HANDLE, c.c_int, c.c_void_p, w.DWORD, c.POINTER(w.DWORD)]
        input_desktop = user.OpenInputDesktop(0, False, 1)
        try:
            desktops = {
                "caller": self.desktop_name(user.GetThreadDesktop(current)),
                "original": self.desktop_name(user.GetThreadDesktop(target)),
                "input": self.desktop_name(input_desktop),
            }
        finally:
            if input_desktop:
                user.CloseDesktop(input_desktop)
        self.results.append({"case": "native-desktops", **desktops})
        if any(name != "Default" for name in desktops.values()):
            raise RuntimeError("physical original capture requires the Default input desktop", desktops)

    def prepare(self):
        self.foreground()
        kernel = c.WinDLL("kernel32", use_last_error=True)
        current = kernel.GetCurrentThreadId()
        target = self.user.GetWindowThreadProcessId(self.editor, None)
        self.check_desktops(current, target)
        before_focus = self.focus(target)
        deadline = time.monotonic() + 3
        while self.focus(target) != self.editor and time.monotonic() < deadline:
            time.sleep(0.01)
        after_focus = self.focus(target)
        self.results.append(
            {
                "case": "native-input-setup",
                "focus_before": before_focus,
                "focus_after": after_focus,
                "editor": self.editor,
                "modifier_states_before": self.modifier_states,
                "scan_codes": {label: self.user.MapVirtualKeyW(key, 0) for label, key in self.KEYS},
                "focused_window_before": self.window_metadata(before_focus),
                "focused_window_after": self.window_metadata(after_focus),
                "frame_enabled": bool(self.user.IsWindowEnabled(self.frame)),
                "editor_enabled": bool(self.user.IsWindowEnabled(self.editor)),
            }
        )
        if after_focus != self.editor:
            raise RuntimeError("native original shortcut requires its owned Scintilla focus", after_focus, self.editor)

    def number_key(self, lock, label, key):
        self.text("009")
        self.send(2160, 0, 3)
        if self.user.GetForegroundWindow() != self.frame:
            raise RuntimeError("owned original lost the foreground before native input")
        self.inject(self.CONTROL)
        self.inject(self.ALT)
        try:
            self.press(key)
        finally:
            self.inject(self.ALT, 2)
            self.inject(self.CONTROL, 2)
            self.inject(self.SHIFT, 2)
        expected = "010" if key in (0xBB, 0x6B) else "008"
        deadline = time.monotonic() + 3
        while self.state()["text"] != expected and time.monotonic() < deadline:
            time.sleep(0.01)
        observed = self.state()
        self.results.append({"case": "native-key", "key": label, "numlock": lock, "after": observed})
        if observed["text"] != expected:
            raise AssertionError((label, lock, observed))

    def zoom_key(self, label, key):
        self.text("009")
        self.send(2160, 0, 3)
        self.send(2373, 100)
        if self.user.GetForegroundWindow() != self.frame:
            raise RuntimeError("owned original lost foreground before native zoom control")
        self.inject(self.CONTROL)
        try:
            self.press(key)
        finally:
            self.inject(self.CONTROL, 2)
        expected = 110 if key in (0xBB, 0x6B) else 90
        deadline = time.monotonic() + 3
        while self.send(2374) != expected and time.monotonic() < deadline:
            time.sleep(0.01)
        observed = self.state()
        self.results.append({"case": "native-zoom-control", "key": label, "after": observed})
        if observed["text"] != "009" or observed["zoom"] != expected:
            raise AssertionError((label, expected, observed))

    def run(self):
        try:
            self.prepare()
            for lock in (0, 1):
                self.toggle_numlock(lock)
                for label, key in self.KEYS:
                    self.number_key(lock, label, key)
            for label, key in self.KEYS:
                self.zoom_key(label, key)
        finally:
            self.toggle_numlock(self.initial_numlock)


def capture_native_keys(user, frame, editor, send, text, state, results):
    """Requires exclusive ownership of the shared input desktop."""
    NativeKeyCapture(user, frame, editor, send, text, state, results).run()


def write_reference_header(path, results):
    def literal(value):
        return json.dumps(value, ensure_ascii=False).replace(r"\u0000", r"\0")

    def view(value):
        return "{" + literal(value) + ", " + str(len(value.encode("utf-8"))) + "}"

    def state(value):
        fields = [view(value["text"])]
        fields += [str(value[key]) for key in ("anchor", "caret", "modified", "undo", "redo", "selections")]
        return "{" + ", ".join(fields) + "}"

    cases = [result for result in results if "command" in result]
    rows = [
        "// Captured from pinned Notepad4 89b8b36 by tests/reference_capture/capture_modify_number.py.",
        "// Original Windows process; WM_COMMAND and public Scintilla messages.",
        "#pragma once",
        "#include <array>",
        "#include <cstdint>",
        "#include <string_view>",
        "namespace ModifyNumberReference {",
        "struct State { std::string_view text; intptr_t anchor, caret, modified, undo, redo, selections; };",
        "struct Fixture { bool increase; std::string_view before; bool reverse; State after, undo, redo; };",
        f"inline constexpr std::array<Fixture, {len(cases)}> fixtures = {{{{",
    ]
    for result in cases:
        fields = [str(result["command"] == "Increase").lower(), view(result["before"]), str(result["reverse"]).lower()]
        fields += [state(result[key]) for key in ("after", "undo", "redo")]
        rows.append("    {" + ", ".join(fields) + "},")
    rows += [
        "}};",
        "struct SelectionFixture { bool increase; std::string_view before; intptr_t anchor, caret; "
        "bool readOnly; State after, undo, redo; };",
    ]
    selections = [result for result in results if result.get("case") == "special-selection"]
    rows.append(f"inline constexpr std::array<SelectionFixture, {len(selections)}> selectionFixtures = {{{{")
    for result in selections:
        fields = [
            str(result["increase"]).lower(),
            view(result["before"]),
            str(result["anchor"]),
            str(result["caret"]),
            str(result["read_only"]).lower(),
        ]
        fields += [state(result[key]) for key in ("after", "undo", "redo")]
        rows.append("    {" + ", ".join(fields) + "},")
    rows += [
        "}};",
        "struct Range { intptr_t anchor, caret, anchorVirtualSpace, caretVirtualSpace; };",
        "struct MultiState { State primary; intptr_t main; std::array<Range, 2> ranges; };",
        "struct MultipleFixture { bool increase, reverse; MultiState after, undo, redo; };",
    ]
    multiple = [result for result in results if result.get("case") == "multiple-history"]
    rows.append(f"inline constexpr std::array<MultipleFixture, {len(multiple)}> multipleFixtures = {{{{")

    def multi_state(value):
        ranges = [
            "{"
            + ", ".join(str(item[key]) for key in ("anchor", "caret", "anchor_virtual_space", "caret_virtual_space"))
            + "}"
            for item in value["ranges"]
        ]
        ranges += ["{}"] * (2 - len(ranges))
        return "{" + state(value) + ", " + str(value["main_selection"]) + ", {{" + ", ".join(ranges) + "}}}"

    for result in multiple:
        fields = [str(result["increase"]).lower(), str(result["reverse"]).lower()]
        fields += [multi_state(result[key]) for key in ("after", "undo", "redo")]
        rows.append("    {" + ", ".join(fields) + "},")
    rows += ["}};", "struct PendingFixture { bool increase; std::string_view before; State after; };"]
    pending = [result for result in results if result.get("case") == "pending-redo"]
    rows.append(f"inline constexpr std::array<PendingFixture, {len(pending)}> pendingFixtures = {{{{")
    for result in pending:
        fields = [str(result["increase"]).lower(), view(result["before"]), state(result["after"])]
        rows.append("    {" + ", ".join(fields) + "},")
    rows.extend(["}};", "}", ""])
    Path(path).write_text("\n".join(rows), encoding="utf-8")


def main():
    user = c.WinDLL("user32", use_last_error=True)
    kernel = c.WinDLL("kernel32", use_last_error=True)
    user.SendMessageW.argtypes = [w.HWND, w.UINT, c.c_size_t, c.c_ssize_t]
    user.SendMessageW.restype = c.c_ssize_t
    user.GetWindowThreadProcessId.argtypes = [w.HWND, c.POINTER(w.DWORD)]
    user.GetClassNameW.argtypes = [w.HWND, w.LPWSTR, c.c_int]
    user.IsWindowVisible.argtypes = [w.HWND]
    callback = c.WINFUNCTYPE(w.BOOL, w.HWND, c.c_ssize_t)
    user.EnumWindows.argtypes = [callback, c.c_ssize_t]
    user.EnumChildWindows.argtypes = [w.HWND, callback, c.c_ssize_t]
    kernel.OpenProcess.argtypes = [w.DWORD, w.BOOL, w.DWORD]
    kernel.OpenProcess.restype = w.HANDLE
    kernel.VirtualAllocEx.argtypes = [w.HANDLE, c.c_void_p, c.c_size_t, w.DWORD, w.DWORD]
    kernel.VirtualAllocEx.restype = c.c_void_p
    kernel.WriteProcessMemory.argtypes = [w.HANDLE, c.c_void_p, c.c_void_p, c.c_size_t, c.c_void_p]
    kernel.ReadProcessMemory.argtypes = [w.HANDLE, c.c_void_p, c.c_void_p, c.c_size_t, c.c_void_p]
    kernel.VirtualFreeEx.argtypes = [w.HANDLE, c.c_void_p, c.c_size_t, w.DWORD]
    kernel.CloseHandle.argtypes = [w.HANDLE]
    output = Path(sys.argv[2])
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="modify-number-original-") as temp:
        path = Path(temp) / "fixture.txt"
        startup_text = "original number fixture ready"
        path.write_text("\ufeff" + startup_text, encoding="utf-8")
        process = subprocess.Popen([sys.argv[1], "/n", str(path)])
        frame, editor = find_editor_windows(user, process, callback)
        handle = kernel.OpenProcess(0x38, False, process.pid)
        remote = kernel.VirtualAllocEx(handle, None, 65536, 0x3000, 4)
        if not remote:
            raise c.WinError(c.get_last_error())

        def send(message, first=0, second=0):
            return user.SendMessageW(editor, message, first, second)

        def text(value):
            encoded = value.encode("utf-8") + b"\0"
            if not kernel.WriteProcessMemory(handle, remote, encoded, len(encoded), None):
                raise c.WinError(c.get_last_error())
            send(2004)
            send(2001, len(encoded) - 1, remote)
            send(2175)
            send(2014)

        def state():
            length = send(2006)
            send(2182, length + 1, remote)
            data = c.create_string_buffer(length + 1)
            if not kernel.ReadProcessMemory(handle, remote, data, length + 1, None):
                raise c.WinError(c.get_last_error())
            return {
                "text": data.raw[:length].decode("utf-8"),
                "anchor": send(2009),
                "caret": send(2008),
                "modified": send(2159),
                "undo": send(2174),
                "redo": send(2016),
                "selections": send(2570),
                "main_selection": send(2575),
                "zoom": send(2374),
                "ranges": [
                    {
                        "anchor": send(2579, index),
                        "caret": send(2577, index),
                        "anchor_virtual_space": send(2583, index),
                        "caret_virtual_space": send(2581, index),
                    }
                    for index in range(send(2570))
                ],
            }

        samples = [
            "0",
            "1",
            "009",
            "999",
            "4294967295",
            "4294967296",
            "4294967297",
            "-1",
            "-2",
            "-4294967295",
            "-4294967296",
            "+12",
            " 12",
            "	12",
            "12tail",
            "12x",
            "12X",
            "0x00ff",
            "0X00FF",
            "0xff",
            "0XFF",
            "0x0",
            "0X0",
            "0xFFFFFFFF",
            "0x100000000",
            "ff",
            "x12",
            " 0x01",
            "+0x01",
            "-0x01",
            "12.5",
            "1_000",
            "",
            "plain text",
            "0" * 30 + "1",
            "0" * 31 + "1",
            "1" * 31,
            "1" * 32,
            "12\0tail",
        ]
        results = []
        try:
            deadline = time.monotonic() + 10
            while state()["text"] != startup_text and time.monotonic() < deadline:
                time.sleep(0.02)
            if state()["text"] != startup_text:
                raise RuntimeError("original startup document did not finish loading")
            results = capture_conversions(user, frame, send, text, state, samples)
            capture_selection_cases(user, frame, send, text, state, remote, results)
            text("12\n34")
            capture_rectangle_notification(user, process, callback, frame, send, state, results)
            if "--native-keys" in sys.argv[4:]:
                capture_native_keys(user, frame, editor, send, text, state, results)
            if len(sys.argv) > 3:
                write_reference_header(sys.argv[3], results)
            print(f"Captured {len(results)} original runtime cases")
        finally:
            send(2171, 0)
            send(2014)
            kernel.VirtualFreeEx(handle, remote, 0, 0x8000)
            kernel.CloseHandle(handle)
            user.SendMessageW(frame, 0x10, 0, 0)
            process.wait(timeout=10)
            (output / "original-fixtures.json").write_text(
                json.dumps(
                    {"revision": "89b8b36e0ee2c23f73be922315f17261ccfbbe1a", "fixtures": results},
                    ensure_ascii=False,
                    indent=2,
                )
                + "\n",
                encoding="utf-8",
            )


if __name__ == "__main__":
    main()
