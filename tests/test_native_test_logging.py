"""Check that clipboard setup retries preserve the native logging deadline."""

import unittest
from pathlib import Path
from unittest.mock import Mock, patch

import native_test_logging_process as logging_process


class ClipboardSetup(unittest.TestCase):
    def setUp(self):
        self.now = 0.0
        self.directory = Path("owned-peer")
        self.peer = Mock()
        self.enterContext(patch.object(logging_process.time, "monotonic", side_effect=lambda: self.now))
        self.enterContext(patch.object(logging_process.time, "sleep", side_effect=self.advance))

    def advance(self, seconds):
        self.now += seconds

    def test_transient_contention_shares_one_deadline(self):
        with patch.object(logging_process, "request", side_effect=["failed", "failed", "held"]) as request:
            logging_process.hold_clipboard(self.directory, self.peer)
        self.assertEqual(request.call_count, 3)
        for call in request.call_args_list:
            self.assertEqual(call.args, (self.directory, self.peer, "hold", logging_process.PEER_TIMEOUT_SECONDS))

    def test_persistent_contention_expires_without_renewing_the_budget(self):
        with patch.object(logging_process, "request", return_value="failed") as request:
            with self.assertRaisesRegex(AssertionError, "The independent peer must hold the clipboard"):
                logging_process.hold_clipboard(self.directory, self.peer)
        self.assertEqual(self.now, logging_process.PEER_TIMEOUT_SECONDS)
        self.assertGreater(request.call_count, 1)
        self.assertTrue(all(call.args[-1] == logging_process.PEER_TIMEOUT_SECONDS for call in request.call_args_list))

    def test_unexpected_response_is_not_retried(self):
        with patch.object(logging_process, "request", return_value="bye") as request:
            with self.assertRaisesRegex(AssertionError, "The independent peer must hold the clipboard"):
                logging_process.hold_clipboard(self.directory, self.peer)
        request.assert_called_once()
        self.assertEqual(self.now, 0)


if __name__ == "__main__":
    unittest.main()
