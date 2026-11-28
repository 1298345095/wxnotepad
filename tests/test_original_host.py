"""Preserve owned-dialog responses and the original capture command budget."""

import ctypes
import importlib.util
import sys
import threading
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock, patch


class OriginalCommandDialogs(unittest.TestCase):
    def setUp(self):
        self.user, self.kernel = Mock(), Mock()
        path = Path(__file__).parent / "reference_capture" / "original_host.py"
        spec = importlib.util.spec_from_file_location("tested_original_host", path)
        self.host = importlib.util.module_from_spec(spec)
        with (
            patch.object(
                ctypes,
                "WinDLL",
                side_effect=lambda name, **_: self.user if name == "user32" else self.kernel,
                create=True,
            ),
            patch.object(ctypes, "WINFUNCTYPE", return_value=lambda callback: callback, create=True),
            patch.dict(sys.modules, {"private_desktop": SimpleNamespace(Process=Mock())}),
        ):
            spec.loader.exec_module(self.host)
        self.app = self.host.Original.__new__(self.host.Original)
        self.app.process = SimpleNamespace(pid=42)
        self.app.command = Mock()
        self.windows = {100: (42, "#32770"), 101: (99, "#32770"), 102: (42, "Notepad4")}

        def owner(hwnd, pid):
            pid._obj.value = self.windows[hwnd][0]

        def class_name(hwnd, name, size):
            name.value = self.windows[hwnd][1]

        self.user.GetWindowThreadProcessId.side_effect = owner
        self.user.GetClassNameW.side_effect = class_name

    def test_real_command_worker_responds_once_to_owned_dialog_only(self):
        released, finished = threading.Event(), threading.Event()

        def command(identifier):
            try:
                released.wait()
            finally:
                finished.set()

        self.app.command.side_effect = command
        self.user.EnumDesktopWindows.side_effect = lambda desktop, callback, unused: [
            callback(hwnd, unused) for hwnd in (101, 102, 100, 100)
        ]
        self.user.PostMessageW.side_effect = lambda *arguments: released.set()
        response = Mock(return_value=(0x10, 0, 0))
        try:
            dialogs = self.app.command_dialogs(1234, 55, response, "owned command completed")
        finally:
            released.set()
            self.assertTrue(finished.wait(timeout=1), "Owned command worker must finish")
        self.assertEqual(dialogs, [100])
        self.app.command.assert_called_once_with(1234)
        response.assert_called_once_with(100)
        self.user.PostMessageW.assert_called_once_with(100, 0x10, 0, 0)

    def test_unready_owned_dialog_is_revisited_without_changing_reply(self):
        self.user.EnumDesktopWindows.side_effect = lambda desktop, callback, unused: callback(100, unused)
        worker = Mock()
        worker.is_alive.side_effect = [True, True, False, False]
        response = Mock(side_effect=[None, (0x111, 1, 0)])
        with (
            patch.object(self.host.threading, "Thread", return_value=worker),
            patch.object(self.host.time, "monotonic", side_effect=[0, 0, 0.01]),
            patch.object(self.host.time, "sleep"),
        ):
            self.assertEqual(self.app.command_dialogs(1234, 55, response, "owned command completed"), [100])
        self.assertEqual(response.call_count, 2)
        self.user.PostMessageW.assert_called_once_with(100, 0x111, 1, 0)
        worker.join.assert_called_once_with(timeout=1)

    def test_five_second_poll_budget_one_second_join_and_original_failure(self):
        worker = Mock()
        worker.is_alive.return_value = True
        with (
            patch.object(self.host.threading, "Thread", return_value=worker) as thread,
            patch.object(self.host.time, "monotonic", side_effect=[10, 10, 15]),
            patch.object(self.host.time, "sleep") as sleep,
        ):
            with self.assertRaisesRegex(AssertionError, "original rectangle command completed"):
                self.app.command_dialogs(1234, 55, Mock(), "original rectangle command completed")
        thread.assert_called_once_with(target=self.app.command, args=(1234,))
        self.user.EnumDesktopWindows.assert_called_once()
        sleep.assert_called_once_with(0.01)
        worker.join.assert_called_once_with(timeout=1)

    def test_visible_language_dialog_preserves_actual_ok_or_cancel_button(self):
        for visible, ok, cancel, expected in (
            (True, 200, 201, (0x111, 1, 0)),
            (True, 0, 201, (0x111, 2, 0)),
            (False, 200, 201, None),
            (True, 0, 0, None),
        ):
            with self.subTest(visible=visible, ok=ok, cancel=cancel):
                self.user.GetDlgItem.side_effect = lambda hwnd, identity: ok if identity == 1 else cancel
                self.user.IsWindowVisible.return_value = visible
                self.user.GetDlgCtrlID.side_effect = lambda button: 1 if button == 200 else 2
                self.assertEqual(self.host.visible_dialog_button(100), expected)
        self.assertEqual(self.user.PostMessageW.call_args_list, [])


if __name__ == "__main__":
    unittest.main()
