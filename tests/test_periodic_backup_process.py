"""Exercise the create/write boundary seen by the packaged backup test."""

import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import periodic_backup_process


class BackupPublication(unittest.TestCase):
    def test_visible_filename_precedes_complete_bytes(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "backup.txt"
            path.touch()
            expected = b"Xpackaged\n"
            with patch.object(periodic_backup_process.time, "sleep", side_effect=lambda _: path.write_bytes(expected)):
                backup = periodic_backup_process.wait_for_backup(lambda: [path], expected)
            self.assertEqual(backup, path)
            self.assertEqual(backup.read_bytes(), expected)

    def test_wrong_bytes_still_fail_at_deadline(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "backup.txt"
            path.write_bytes(b"Ypackaged\n")
            with (
                patch.object(periodic_backup_process.time, "monotonic", side_effect=[0, 1, 6]),
                patch.object(periodic_backup_process.time, "sleep"),
                self.assertRaisesRegex(AssertionError, "expected one periodic backup"),
            ):
                periodic_backup_process.wait_for_backup(lambda: [path], b"Xpackaged\n")
