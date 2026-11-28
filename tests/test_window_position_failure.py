"""Geometry failure capture preserves the assertion and surviving evidence."""

import json
import os
import subprocess
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

import localization_package
import window_position_process as position


class WindowPositionFailure(unittest.TestCase):
    def setUp(self):
        self.directory = Path(self.enterContext(tempfile.TemporaryDirectory(prefix="window-position-failure-")))
        self.reports = self.directory / "reports"
        self.folder = self.directory / "owned-app"
        self.folder.mkdir()
        self.raw = "sequence\t4\nframe_height\t1819\ninitial_position_pending\t0\n"
        (self.folder / "state").write_text(self.raw, encoding="utf-8")
        log = self.enterContext((self.folder / "stderr.log").open("wb"))
        log.write(b"owned app stdout and stderr\n")
        log.flush()
        self.app = SimpleNamespace(
            folder=self.folder,
            state={"backend": "GdkX11Display", "frame_x11_window": "0x1234", "frame_height": "1819"},
            process=SimpleNamespace(pid=os.getpid(), poll=lambda: None),
            log=log,
        )
        self.report = self.reports / f"window-position-{os.getpid()}"
        self.enterContext(mock.patch.dict(os.environ, WXNOTEPAD_DISPLAY_LOG_DIR=str(self.reports)))
        self.enterContext(mock.patch.object(position, "native_rectangle", return_value=(40, 0, 1560, 1844)))
        self.enterContext(mock.patch.object(position, "native_work_area", return_value=(0, 0, 1600, 1000)))

    def query(self, arguments, *, stdout, **_kwargs):
        stdout.write((" ".join(arguments) + "\nretained native output\n").encode())
        return SimpleNamespace(returncode=0)

    def assert_original_failure(self):
        with self.assertRaises(AssertionError) as caught:
            position.within_work_area(self.app)
        self.assertEqual(caught.exception.args, (((40, 0, 1560, 1844), (0, 0, 1600, 1000)),))
        return caught.exception

    def test_failure_retains_original_measurements_raw_state_log_and_native_queries(self):
        with mock.patch.object(position.subprocess, "run", side_effect=self.query):
            error = self.assert_original_failure()
        geometry = json.loads((self.report / "geometry-failure.json").read_text(encoding="utf-8"))
        self.assertEqual(geometry["assertion"], [[[40, 0, 1560, 1844], [0, 0, 1600, 1000]]])
        self.assertEqual(geometry["observed_state"], self.app.state)
        context = json.loads((self.report / "startup-failure.json").read_text(encoding="utf-8"))[0]
        self.assertEqual(context["files"]["state"], self.raw)
        self.assertEqual(context["pid"], os.getpid())
        self.assertIsNone(context["returncode"])
        self.assertEqual((self.report / "stderr.log").read_bytes(), b"owned app stdout and stderr\n")
        self.assertIn("WM_NORMAL_HINTS", (self.report / "window-properties.log").read_text())
        self.assertIn("_NET_WORKAREA", (self.report / "root-properties.log").read_text())
        self.assertIn("xwininfo", (self.report / "window-tree.log").read_text())
        self.assertIn("--listmonitors", (self.report / "monitors.log").read_text())
        self.assertIn("--current", (self.report / "display.log").read_text())
        self.assertTrue(any(str(self.report) in note for note in error.__notes__))

    def test_incomplete_queries_keep_original_failure_and_other_evidence(self):
        def query(arguments, **kwargs):
            if arguments[0] == "xwininfo":
                raise subprocess.TimeoutExpired(arguments, position.FAILURE_QUERY_TIMEOUT_SECONDS)
            if arguments[-1] == "--listmonitors":
                return SimpleNamespace(returncode=1)
            return self.query(arguments, **kwargs)

        with mock.patch.object(position.subprocess, "run", side_effect=query):
            error = self.assert_original_failure()
        self.assertTrue((self.report / "startup-failure.json").exists())
        self.assertIn("_NET_WORKAREA", (self.report / "root-properties.log").read_text())
        self.assertIn("--current", (self.report / "display.log").read_text())
        self.assertTrue(any("TimeoutExpired" in note for note in error.__notes__))
        self.assertTrue(any("query exited 1" in note for note in error.__notes__))

    def test_unwritable_destination_keeps_original_failure(self):
        self.reports.write_text("occupied", encoding="utf-8")
        error = self.assert_original_failure()
        self.assertTrue(any("failure capture:" in note for note in error.__notes__))

    def test_log_copy_failure_keeps_geometry_and_native_evidence(self):
        with (
            mock.patch.object(localization_package.shutil, "copy2", side_effect=OSError("log copy")),
            mock.patch.object(position.subprocess, "run", side_effect=self.query),
        ):
            error = self.assert_original_failure()
        self.assertTrue((self.report / "geometry-failure.json").exists())
        self.assertIn("--current", (self.report / "display.log").read_text())
        self.assertTrue(any("log copy" in note for note in error.__notes__))

    def test_success_does_not_capture_or_issue_extra_native_queries(self):
        with (
            mock.patch.object(position, "native_rectangle", return_value=(616, 16, 968, 968)),
            mock.patch.object(position.subprocess, "run") as query,
        ):
            position.within_work_area(self.app)
        query.assert_not_called()
        self.assertFalse(self.reports.exists())

    def test_no_report_destination_or_non_x11_keeps_original_failure_without_capture(self):
        for backend, destination in (("GdkX11Display", ""), ("Windows", str(self.reports))):
            with self.subTest(backend=backend), mock.patch.dict(os.environ, WXNOTEPAD_DISPLAY_LOG_DIR=destination):
                self.app.state["backend"] = backend
                with mock.patch.object(position.subprocess, "run") as query:
                    self.assert_original_failure()
                query.assert_not_called()
        self.assertFalse(self.reports.exists())


if __name__ == "__main__":
    unittest.main()
