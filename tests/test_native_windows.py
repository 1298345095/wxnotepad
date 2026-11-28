"""Keep native clipboard transport Unicode-safe and release acquired resources."""

import ctypes
import unittest
from unittest.mock import Mock, call, patch

import native_windows


class UnicodeClipboard(unittest.TestCase):
    def setUp(self):
        self.text = ctypes.create_unicode_buffer("owned native text 中文😀")
        self.user = Mock()
        self.kernel = Mock()
        self.user.OpenClipboard.return_value = True
        self.user.GetClipboardData.return_value = 123
        self.kernel.GlobalLock.return_value = ctypes.addressof(self.text)
        self.cleanup = Mock()
        self.cleanup.attach_mock(self.kernel.GlobalUnlock, "unlock")
        self.cleanup.attach_mock(self.user.CloseClipboard, "close")

    def test_reads_unicode_with_callers_owner_and_releases_lock_before_clipboard(self):
        owner = 456
        self.assertEqual(native_windows.read_unicode_clipboard(self.user, self.kernel, owner), self.text.value)
        self.user.OpenClipboard.assert_called_once_with(owner)
        self.user.GetClipboardData.assert_called_once_with(13)
        self.assertEqual(self.cleanup.mock_calls, [call.unlock(123), call.close()])

    def test_failed_open_leaves_unacquired_resources_alone(self):
        self.user.OpenClipboard.return_value = False
        with self.assertRaises(AssertionError):
            native_windows.read_unicode_clipboard(self.user, self.kernel)
        self.user.GetClipboardData.assert_not_called()
        self.assertEqual(self.cleanup.mock_calls, [])

    def test_missing_offer_or_failed_lock_closes_clipboard_without_unlocking(self):
        for missing_offer in (True, False):
            with self.subTest(missing_offer=missing_offer):
                self.user.GetClipboardData.return_value = 0 if missing_offer else 123
                self.kernel.GlobalLock.return_value = 0
                self.cleanup.reset_mock()
                with self.assertRaises(AssertionError):
                    native_windows.read_unicode_clipboard(self.user, self.kernel)
                self.assertEqual(self.cleanup.mock_calls, [call.close()])

    def test_read_failure_preserves_exception_and_releases_both_resources(self):
        failure = OSError("controlled native text read failure")
        with patch.object(native_windows.c, "wstring_at", side_effect=failure):
            with self.assertRaises(OSError) as caught:
                native_windows.read_unicode_clipboard(self.user, self.kernel)
        self.assertIs(caught.exception, failure)
        self.assertEqual(self.cleanup.mock_calls, [call.unlock(123), call.close()])


if __name__ == "__main__":
    unittest.main()
