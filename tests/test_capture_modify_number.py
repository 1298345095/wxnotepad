"""Check reference-capture protocols without sending input to a real desktop."""

import ctypes
import itertools
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, call, patch

sys.path.insert(0, str(Path(__file__).resolve().parent / "reference_capture"))
import capture_modify_number as capture
import capture_number_radix as radix
import original_windows


def recorded_state(text="009", **changes):
    result = {
        "text": text,
        "anchor": 0,
        "caret": len(text.encode("utf-8")),
        "modified": 0,
        "undo": 0,
        "redo": 0,
        "selections": 1,
        "main_selection": 0,
        "zoom": 100,
        "ranges": [{"anchor": 0, "caret": 3, "anchor_virtual_space": 0, "caret_virtual_space": 0}],
    }
    result.update(changes)
    return result


class CaptureProtocols(unittest.TestCase):
    def test_editor_lookup_keeps_owned_frame_and_child(self):
        user, process, callback = Mock(), Mock(pid=42), Mock()
        with patch.object(original_windows, "find_frames", return_value=[100, 101]) as frames:
            with patch.object(original_windows, "find_editors", return_value=[200, 201]) as editors:
                self.assertEqual(capture.find_editor_windows(user, process, callback), (100, 200))
        frames.assert_called_once_with(user, process, callback)
        editors.assert_called_once_with(user, 100, callback)
        with patch.object(original_windows, "find_frames", return_value=[]):
            with self.assertRaisesRegex(RuntimeError, "window was not found"):
                capture.find_editor_windows(user, process, callback)

    def test_conversions_capture_both_directions_and_each_history_state(self):
        for module, commands in (
            (capture, [("Increase", 40575), ("Decrease", 40576)]),
            (radix, [("To Hexadecimal", 40394), ("To Decimal", 40392), ("To Binary", 40391), ("To Octet", 40393)]),
        ):
            with self.subTest(capture=module.__name__):
                user, send, text = Mock(), Mock(return_value=7), Mock()
                states = [{"sequence": index} for index in range(12 * len(commands))]
                results = module.capture_conversions(
                    user, 100, send, text, Mock(side_effect=states), ["中009", "12\0tail"]
                )
                self.assertEqual(
                    [(item["command"], item["before"], item["reverse"]) for item in results],
                    list(itertools.product([name for name, command in commands], ("中009", "12\0tail"), (False, True))),
                )
                for index, result in enumerate(results):
                    self.assertEqual(
                        [result[key] for key in ("after", "undo", "redo")], states[index * 3 : index * 3 + 3]
                    )
                self.assertEqual(
                    user.SendMessageW.call_args_list,
                    [call(100, 0x111, command, 0) for name, command in commands for _ in range(4)],
                )
                self.assertEqual(
                    text.call_args_list,
                    [call(value) for value in ["中009", "中009", "12\0tail", "12\0tail"] * len(commands)],
                )
                self.assertEqual(send.call_args_list.count(call(2160, 0, 7)), 2 * len(commands))
                self.assertEqual(send.call_args_list.count(call(2160, 7, 0)), 2 * len(commands))
                self.assertEqual(send.call_args_list.count(call(2176)), 4 * len(commands))
                self.assertEqual(send.call_args_list.count(call(2011)), 4 * len(commands))

    def test_selection_cases_preserve_readonly_unicode_and_pending_redo_inputs(self):
        user, send, text = Mock(), Mock(), Mock()
        snapshots = itertools.count()
        results = []
        capture.capture_selection_cases(user, 100, send, text, lambda: {"sequence": next(snapshots)}, 900, results)
        self.assertEqual(
            [item["case"] for item in results[:4]], ["empty", "multiple", "read-only", "unchanged-pending-redo"]
        )
        multiple = [item for item in results if item["case"] == "multiple-history"]
        self.assertEqual(
            [(item["increase"], item["reverse"]) for item in multiple],
            list(itertools.product((True, False), (False, True))),
        )
        special = [item for item in results if item["case"] == "special-selection"]
        self.assertEqual(len(special), 8)
        self.assertEqual([item["read_only"] for item in special], [False, False, True, False] * 2)
        self.assertEqual(
            [(item["before"], item["anchor"], item["caret"]) for item in special[3::4]],
            [("中009😀\r\n34\r56\n", 3, 6)] * 2,
        )
        pending = [item for item in results if item["case"] == "pending-redo"]
        self.assertEqual(
            [(item["increase"], item["before"]) for item in pending],
            list(itertools.product((True, False), ("0", "4294967295", "plain text"))),
        )
        for item in results:
            if "undo" in item:
                self.assertEqual(item["undo"]["sequence"], item["after"]["sequence"] + 1)
                self.assertEqual(item["redo"]["sequence"], item["after"]["sequence"] + 2)
        self.assertEqual(send.call_args_list.count(call(2001, 1, 900)), 7)
        self.assertEqual(send.call_args_list.count(call(2171, 0)), 17)


class RectangleNotification(unittest.TestCase):
    def setUp(self):
        self.enterContext(patch.object(capture.time, "sleep"))
        self.enterContext(patch.object(capture.time, "monotonic", side_effect=itertools.count()))
        self.command_thread = Mock()
        self.command_thread.is_alive.return_value = False
        self.enterContext(patch.object(capture.threading, "Thread", side_effect=self.command_worker))
        self.windows = {
            100: (42, "Notepad4", True, ""),
            300: (99, "#32770", True, "foreign notification"),
            301: (42, "#32770", False, "hidden notification"),
            302: (42, "#32770", True, ""),
            401: (42, "Static", True, "Rectangular selection is not supported."),
            402: (42, "Button", True, "OK"),
            403: (42, "Static", True, ""),
        }
        self.user = Mock()
        self.user.GetWindowThreadProcessId.side_effect = lambda hwnd, pointer: setattr(
            pointer._obj, "value", self.windows[hwnd][0]
        )
        self.user.GetClassNameW.side_effect = lambda hwnd, name, size: setattr(name, "value", self.windows[hwnd][1])
        self.user.IsWindowVisible.side_effect = lambda hwnd: self.windows[hwnd][2]
        self.user.GetWindowTextW.side_effect = lambda hwnd, value, size: setattr(value, "value", self.windows[hwnd][3])
        self.user.GetDlgCtrlID.side_effect = lambda hwnd: hwnd - 400
        self.user.EnumWindows.side_effect = lambda callback, value: [
            callback(hwnd, value) for hwnd in (300, 301, 100, 302)
        ]
        self.user.EnumChildWindows.side_effect = lambda hwnd, callback, value: [
            callback(child, value) for child in (401, 402, 403)
        ]
        self.send = Mock()
        self.results = []

    def command_worker(self, *, target):
        self.command_thread.start.side_effect = target
        return self.command_thread

    def capture(self):
        capture.capture_rectangle_notification(
            self.user, Mock(pid=42), lambda callback: callback, 100, self.send, lambda: {"text": "12\n34"}, self.results
        )

    def test_only_owned_visible_dialog_is_observed_and_real_button_is_clicked(self):
        self.capture()
        self.command_thread.start.assert_called_once_with()
        self.command_thread.join.assert_called_once_with(timeout=5)
        self.user.EnumChildWindows.assert_called_once()
        self.assertEqual(self.user.EnumChildWindows.call_args.args[0], 302)
        self.assertEqual(
            self.results[0],
            {
                "case": "rectangle-dialog",
                "message": ["Rectangular selection is not supported.", "OK"],
                "controls": [
                    {"text": "Rectangular selection is not supported.", "class": "Static", "id": 1},
                    {"text": "OK", "class": "Button", "id": 2},
                ],
            },
        )
        self.assertEqual(self.results[1]["after"], {"text": "12\n34"})
        self.assertIn(call(402, 0xF5, 0, 0), self.user.SendMessageW.call_args_list)
        self.assertEqual(self.send.call_args_list[-1], call(2422, 0))

    def test_missing_owned_dialog_fails_with_original_deadline(self):
        self.windows[302] = (99, "#32770", True, "foreign")
        with self.assertRaisesRegex(RuntimeError, "notification was not observed"):
            self.capture()
        self.user.EnumChildWindows.assert_not_called()

    def test_ambiguous_buttons_fail_before_clicking_any_button(self):
        self.windows[401] = (42, "Button", True, "Cancel")
        with self.assertRaisesRegex(RuntimeError, "one OK button"):
            self.capture()
        self.assertEqual(self.user.SendMessageW.call_args_list, [call(100, 0x111, 40575, 0)])

    def test_command_must_finish_before_capturing_state(self):
        thread = Mock()
        thread.is_alive.return_value = True
        with patch.object(capture.threading, "Thread", return_value=thread):
            with self.assertRaisesRegex(RuntimeError, "did not finish"):
                self.capture()
        thread.join.assert_called_once_with(timeout=5)
        self.assertEqual(len(self.results), 1)


class DesktopModel:
    """Win32 boundary model: retain keyboard, desktop and focus ownership."""

    def __init__(self):
        self.foreground = 100
        self.editor = 200
        self.numlock = 1
        self.keys = set()
        self.text = "009"
        self.zoom = 100
        self.desktop = "Default"
        self.activate = True
        self.input_enabled = True
        self.zoom_enabled = True
        self.toggle_enabled = True
        self.user = Mock()
        self.user.GetForegroundWindow.side_effect = lambda: self.foreground
        self.user.SetForegroundWindow.side_effect = self.set_foreground
        self.user.GetKeyState.side_effect = lambda key: self.numlock if key == 0x90 else 0
        self.user.GetAsyncKeyState.side_effect = lambda key: 0x8000 if key in self.keys else 0
        self.user.GetGUIThreadInfo.side_effect = self.thread_info
        self.user.GetWindowThreadProcessId.side_effect = self.window_thread
        self.user.GetClassNameW.side_effect = lambda window, text, size: setattr(
            text, "value", "Scintilla" if window == 200 else "Notepad4"
        )
        self.user.IsWindowEnabled.return_value = True
        self.user.MapVirtualKeyW.side_effect = lambda key, kind: key
        self.user.GetThreadDesktop.return_value = 501
        self.user.OpenInputDesktop.return_value = 502
        self.user.GetUserObjectInformationW.side_effect = self.desktop_name
        self.user.keybd_event.side_effect = self.key_event
        self.kernel = Mock()
        self.kernel.GetCurrentThreadId.return_value = 76

    def set_foreground(self, window):
        if self.activate:
            self.foreground = window

    def thread_info(self, thread, pointer):
        pointer._obj.focus = self.editor
        return True

    def window_thread(self, window, owner):
        if owner is not None:
            owner._obj.value = 42
        return 77

    def desktop_name(self, desktop, kind, text, size, required):
        text.value = self.desktop
        return True

    def key_event(self, key, scan, flags, extra):
        if flags & 2:
            self.keys.discard(key)
            return
        self.keys.add(key)
        if key == 0x90 and self.toggle_enabled:
            self.numlock ^= 1
        if key in (0xBB, 0xBD, 0x6B, 0x6D) and 0x11 in self.keys:
            increasing = key in (0xBB, 0x6B)
            if 0x12 in self.keys:
                if self.input_enabled:
                    self.text = "010" if increasing else "008"
            elif self.zoom_enabled:
                self.zoom += 10 if increasing else -10

    def set_text(self, value):
        self.text = value

    def send(self, message, first=0, second=0):
        if message == 2373:
            self.zoom = first
        if message == 2374:
            return self.zoom
        return 0

    def state(self):
        return {"text": self.text, "zoom": self.zoom}


class NativeKeyProtocol(unittest.TestCase):
    def setUp(self):
        self.desktop = DesktopModel()
        self.results = []
        self.enterContext(patch.object(capture.time, "sleep"))
        self.enterContext(patch.object(capture.time, "monotonic", side_effect=itertools.count()))
        self.enterContext(
            patch.object(capture.c, "WinDLL", side_effect=lambda *args, **kwargs: self.desktop.kernel, create=True)
        )
        self.enterContext(
            patch.object(capture.c, "WinError", side_effect=lambda code: OSError(code, "Win32 failure"), create=True)
        )
        self.enterContext(patch.object(capture.c, "get_last_error", return_value=5, create=True))

    def capture(self):
        capture.capture_native_keys(
            self.desktop.user, 100, 200, self.desktop.send, self.desktop.set_text, self.desktop.state, self.results
        )

    def test_all_shortcuts_numlock_states_and_zoom_controls_preserve_keyboard(self):
        self.desktop.foreground = 0
        self.capture()
        self.desktop.user.SetForegroundWindow.assert_called_once_with(100)
        self.desktop.user.CloseDesktop.assert_called_once_with(502)
        self.assertEqual(
            self.results[0], {"case": "native-desktops", "caller": "Default", "original": "Default", "input": "Default"}
        )
        self.assertEqual(self.results[1]["focus_after"], 200)
        shortcuts = [item for item in self.results if item["case"] == "native-key"]
        self.assertEqual(
            [(item["numlock"], item["key"]) for item in shortcuts],
            list(itertools.product((0, 1), ("OEM_PLUS", "OEM_MINUS", "ADD", "SUBTRACT"))),
        )
        self.assertEqual([item["after"]["text"] for item in shortcuts], ["010", "008", "010", "008"] * 2)
        zoom = [item for item in self.results if item["case"] == "native-zoom-control"]
        self.assertEqual(
            [item["after"] for item in zoom], [{"text": "009", "zoom": value} for value in (110, 90, 110, 90)]
        )
        self.assertEqual(self.desktop.numlock, 1)
        self.assertEqual(self.desktop.keys, set())

    def test_held_physical_modifier_prevents_any_input(self):
        self.desktop.keys.add(0x10)
        with self.assertRaisesRegex(RuntimeError, "released physical modifiers"):
            self.capture()
        self.desktop.user.keybd_event.assert_not_called()

    def test_foreground_and_focus_ownership_are_required(self):
        for failure in ("foreground", "focus", "desktop"):
            with self.subTest(failure=failure):
                self.desktop = DesktopModel()
                if failure == "foreground":
                    self.desktop.foreground = 999
                    self.desktop.activate = False
                elif failure == "focus":
                    self.desktop.editor = 999
                else:
                    self.desktop.desktop = "Secure"
                with self.assertRaises(RuntimeError):
                    self.capture()
                self.desktop.user.keybd_event.assert_not_called()
                self.assertEqual(self.desktop.numlock, 1)

    def test_failed_shortcut_and_zoom_release_modifiers_and_restore_numlock(self):
        for kind in ("input_enabled", "zoom_enabled"):
            with self.subTest(kind=kind):
                self.desktop = DesktopModel()
                setattr(self.desktop, kind, False)
                with self.assertRaises(AssertionError):
                    self.capture()
                self.assertEqual(self.desktop.keys, set())
                self.assertEqual(self.desktop.numlock, 1)

    def test_numlock_must_reach_requested_state(self):
        self.desktop.toggle_enabled = False
        with self.assertRaisesRegex(RuntimeError, "Num Lock did not reach"):
            self.capture()
        self.assertEqual(self.desktop.keys, set())

    def test_win32_queries_propagate_failure_and_close_owned_desktop(self):
        for function in ("GetGUIThreadInfo", "GetUserObjectInformationW"):
            with self.subTest(function=function):
                self.desktop = DesktopModel()
                getattr(self.desktop.user, function).side_effect = None
                getattr(self.desktop.user, function).return_value = False
                with self.assertRaises(OSError):
                    self.capture()
                self.desktop.user.CloseDesktop.assert_called_once_with(502)
                self.desktop.user.keybd_event.assert_not_called()


class ReferenceHeader(unittest.TestCase):
    def setUp(self):
        self.directory = Path(self.enterContext(tempfile.TemporaryDirectory(prefix="number capture 测试 ")))

    def test_header_keeps_utf8_lengths_history_multiple_ranges_and_nul(self):
        after = recorded_state("😀0", modified=1, undo=1)
        undo = recorded_state('中"\\\0\n', redo=1)
        redo = recorded_state("😀0", anchor=5, caret=0, modified=1, undo=1)
        results = [
            {"command": "Increase", "before": '中"\\\0\n', "reverse": True, "after": after, "undo": undo, "redo": redo},
            {"command": "Decrease", "before": "0", "reverse": False, "after": after, "undo": undo, "redo": redo},
            {
                "case": "special-selection",
                "increase": False,
                "before": "999",
                "anchor": 3,
                "caret": 0,
                "read_only": True,
                "after": after,
                "undo": undo,
                "redo": redo,
            },
            {
                "case": "multiple-history",
                "increase": True,
                "reverse": False,
                "after": after,
                "undo": undo,
                "redo": redo,
            },
            {"case": "pending-redo", "increase": False, "before": "plain text", "after": after},
            {"case": "rectangle-notification", "message": "ignored"},
        ]
        output = self.directory / "参考 header.h"
        capture.write_reference_header(output, results)
        header = output.read_text(encoding="utf-8")
        self.assertIn("std::array<Fixture, 2>", header)
        self.assertIn("std::array<SelectionFixture, 1>", header)
        self.assertIn("std::array<MultipleFixture, 1>", header)
        self.assertIn("std::array<PendingFixture, 1>", header)
        self.assertIn('{"中\\"\\\\\\0\\n", 7}', header)
        self.assertIn('{"😀0", 5}', header)
        self.assertIn("{{{0, 3, 0, 0}, {}}}", header)
        self.assertIn('{false, {"999", 3}, 3, 0, true,', header)
        self.assertNotIn("ignored", header)
        self.assertNotIn("\0", header)
        self.assertTrue(header.endswith("}};\n}\n"))

    def test_empty_capture_produces_four_empty_fixture_arrays(self):
        output = self.directory / "empty.h"
        capture.write_reference_header(output, [])
        header = output.read_text(encoding="utf-8")
        for kind in ("Fixture", "SelectionFixture", "MultipleFixture", "PendingFixture"):
            self.assertIn(f"std::array<{kind}, 0>", header)


class CaptureLifecycle(unittest.TestCase):
    def setUp(self):
        self.directory = Path(self.enterContext(tempfile.TemporaryDirectory(prefix="number CLI 测试 ")))
        self.output = self.directory / "external capture output"
        self.header = self.directory / "外部 header.h"
        self.executable = self.directory / "Original Editor (x64)" / "Notepad4.exe"
        self.user, self.kernel, self.process = Mock(), Mock(), Mock(pid=42)
        self.kernel.VirtualAllocEx.return_value = 900
        self.kernel.OpenProcess.return_value = 800
        self.document = "original number fixture ready"
        self.memory = b""
        self.user.SendMessageW.side_effect = self.send
        self.kernel.WriteProcessMemory.side_effect = self.write_memory
        self.kernel.ReadProcessMemory.side_effect = self.read_memory
        self.enterContext(patch.object(capture.c, "WinDLL", side_effect=[self.user, self.kernel], create=True))
        self.enterContext(patch.object(capture.c, "WINFUNCTYPE", return_value=lambda callback: callback, create=True))
        self.enterContext(
            patch.object(capture.c, "WinError", side_effect=lambda code: OSError(code, "Win32 failure"), create=True)
        )
        self.enterContext(patch.object(capture.c, "get_last_error", return_value=5, create=True))
        self.enterContext(patch.object(capture, "find_editor_windows", return_value=(100, 200)))
        self.launch = self.enterContext(patch.object(capture.subprocess, "Popen", return_value=self.process))
        self.conversions = self.enterContext(patch.object(capture, "capture_conversions", side_effect=self.convert))
        self.selection = self.enterContext(patch.object(capture, "capture_selection_cases"))
        self.rectangle = self.enterContext(patch.object(capture, "capture_rectangle_notification"))
        self.keys = self.enterContext(patch.object(capture, "capture_native_keys"))
        self.enterContext(patch.object(capture.time, "sleep"))
        self.enterContext(patch.object(capture.time, "monotonic", side_effect=itertools.count()))
        self.enterContext(
            patch.object(
                capture.sys,
                "argv",
                ["capture_modify_number.py", str(self.executable), str(self.output), str(self.header), "--native-keys"],
            )
        )
        self.enterContext(patch("builtins.print"))

    def send(self, window, message, first, second):
        if window == 100:
            return 0
        if message == 2006:
            return len(self.document.encode("utf-8"))
        if message == 2182:
            self.memory = self.document.encode("utf-8") + b"\0"
        elif message == 2004:
            self.document = ""
        elif message == 2001:
            self.document = self.memory[:first].decode("utf-8")
        return {
            2009: 0,
            2008: 3,
            2159: 1,
            2174: 1,
            2016: 0,
            2570: 1,
            2575: 0,
            2374: 100,
            2579: 0,
            2577: 3,
            2583: 0,
            2581: 0,
        }.get(message, 0)

    def write_memory(self, handle, remote, encoded, length, count):
        self.memory = encoded[:length]
        return True

    def read_memory(self, handle, remote, destination, length, count):
        ctypes.memmove(destination, self.memory, length)
        return True

    def convert(self, user, frame, send, text, state, samples):
        self.assertIn("4294967296", samples)
        self.assertIn("12\0tail", samples)
        text("中009\0tail😀")
        observed = state()
        self.assertEqual(observed["text"], "中009\0tail😀")
        return [
            {
                "command": "Increase",
                "before": "中009\0tail😀",
                "reverse": False,
                "after": observed,
                "undo": observed,
                "redo": observed,
            }
        ]

    def assert_cleanup(self):
        self.kernel.VirtualFreeEx.assert_called_once_with(800, 900, 0, 0x8000)
        self.kernel.CloseHandle.assert_called_once_with(800)
        self.process.wait.assert_called_once_with(timeout=10)
        self.assertEqual(
            self.user.SendMessageW.call_args_list[-3:],
            [call(200, 2171, 0, 0), call(200, 2014, 0, 0), call(100, 0x10, 0, 0)],
        )

    def test_cli_preserves_external_unicode_outputs_and_literal_executable_argument(self):
        capture.main()
        arguments = self.launch.call_args.args[0]
        self.assertEqual(arguments[:2], [str(self.executable), "/n"])
        self.assertEqual(self.launch.call_args.kwargs, {})
        self.assertFalse(Path(arguments[2]).exists())
        self.assert_cleanup()
        recorded = json.loads((self.output / "original-fixtures.json").read_text(encoding="utf-8"))
        self.assertEqual(recorded["revision"], "89b8b36e0ee2c23f73be922315f17261ccfbbe1a")
        self.assertEqual(recorded["fixtures"][0]["after"]["text"], "中009\0tail😀")
        self.assertTrue(self.header.is_file())
        self.keys.assert_called_once()
        self.selection.assert_called_once()
        self.rectangle.assert_called_once()

    def test_optional_header_and_native_keys_are_skipped_when_not_requested(self):
        with patch.object(capture.sys, "argv", capture.sys.argv[:3]):
            capture.main()
        self.assert_cleanup()
        self.keys.assert_not_called()
        self.assertFalse(self.header.exists())

    def test_capture_failure_preserves_partial_evidence_and_releases_resources(self):
        self.rectangle.side_effect = RuntimeError("owned dialog was lost")
        with self.assertRaisesRegex(RuntimeError, "owned dialog was lost"):
            capture.main()
        self.assert_cleanup()
        recorded = json.loads((self.output / "original-fixtures.json").read_text(encoding="utf-8"))
        self.assertEqual(len(recorded["fixtures"]), 1)
        self.keys.assert_not_called()

    def test_startup_timeout_still_saves_empty_evidence_and_closes_process(self):
        self.document = "not yet loaded"
        with self.assertRaisesRegex(RuntimeError, "startup document did not finish loading"):
            capture.main()
        self.assert_cleanup()
        self.assertEqual(
            json.loads((self.output / "original-fixtures.json").read_text(encoding="utf-8"))["fixtures"], []
        )
        self.conversions.assert_not_called()

    def test_read_failure_closes_process_and_keeps_original_error(self):
        self.kernel.ReadProcessMemory.side_effect = None
        self.kernel.ReadProcessMemory.return_value = False
        with self.assertRaises(OSError):
            capture.main()
        self.assert_cleanup()

    def test_write_failure_closes_process_and_keeps_original_error(self):
        self.kernel.WriteProcessMemory.side_effect = None
        self.kernel.WriteProcessMemory.return_value = False
        with self.assertRaises(OSError):
            capture.main()
        self.assert_cleanup()


if __name__ == "__main__":
    unittest.main()
