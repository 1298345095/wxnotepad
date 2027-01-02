"""Keep the original failure and its native evidence beyond temporary cleanup."""

import json
import os
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

import shebang_settings_process as shebang


class ShebangFailureEvidence(unittest.TestCase):
    def setUp(self):
        self.directory = Path(self.enterContext(tempfile.TemporaryDirectory(prefix="shebang-failure-evidence-")))
        self.reports = self.directory / "reports"
        self.error = AssertionError("Native dialog 'Select Scheme' not ready")
        self.app = SimpleNamespace(
            folder=self.directory / "owned-app",
            state={"sequence": "4", "scheme_override": "Python"},
            process=SimpleNamespace(pid=os.getpid(), poll=lambda: None, args=["owned-app/wxnotepad"]),
        )

    def test_native_snapshots_and_observer_context_survive_temporary_cleanup(self):
        expected = {
            "state": b"sequence\t4\nbackend\tGdkWaylandDisplay\n",
            "command": b"5\nmenu\n20001\n",
            "wxnotepad.ini": b"[Styles]\nAutoSelect=1suffix\n",
            "script": b"#!/usr/bin/env python3\r\nreturn 42\n",
            "native-wait-123-1.json": b'{"expected":"Select Scheme","windows":[]}',
            "native-wait-123-1.scene.txt": b"Owned failing Weston scene\n",
        }
        with tempfile.TemporaryDirectory(dir=self.directory) as folder:
            self.app.folder = Path(folder)
            for name, data in expected.items():
                (self.app.folder / name).write_bytes(data)
            (self.app.folder / "wxnotepad").write_bytes(b"owned executable")
            (self.app.folder / "state.tmp").write_bytes(b"unfinished atomic write")
            with mock.patch.dict(os.environ, WXNOTEPAD_DISPLAY_LOG_DIR=str(self.reports)):
                shebang.retain_failure(self.error, self.app)
        self.assertFalse(self.app.folder.exists())
        report = self.reports / f"shebang-settings-{os.getpid()}"
        for name, data in expected.items():
            self.assertEqual((report / name).read_bytes(), data)
        self.assertFalse((report / "wxnotepad").exists())
        self.assertFalse((report / "state.tmp").exists())
        retained = json.loads((report / "failure.json").read_text(encoding="utf-8"))
        self.assertEqual(retained["assertion"], list(self.error.args))
        self.assertEqual(retained["last_ack"], self.app.state)
        self.assertEqual(retained["processes"][0]["pid"], os.getpid())
        self.assertEqual(retained["processes"][0]["files"]["state"], expected["state"].decode())
        self.assertIn(str(report), self.error.__notes__[0])

    def test_capture_error_only_annotates_the_original_failure(self):
        self.app.folder.mkdir()
        with (
            mock.patch.dict(os.environ, WXNOTEPAD_DISPLAY_LOG_DIR=str(self.reports)),
            mock.patch.object(shebang.shutil, "copytree", side_effect=OSError("owned capture failure")),
        ):
            shebang.retain_failure(self.error, self.app)
        self.assertEqual(self.error.args, ("Native dialog 'Select Scheme' not ready",))
        self.assertIn("owned capture failure", self.error.__notes__[0])

    def test_without_a_display_report_directory_no_capture_is_attempted(self):
        with mock.patch.dict(os.environ, clear=True), mock.patch.object(shebang.shutil, "copytree") as copy:
            shebang.retain_failure(self.error, self.app)
        copy.assert_not_called()
        self.assertFalse(hasattr(self.error, "__notes__"))


if __name__ == "__main__":
    unittest.main()
