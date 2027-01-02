"""Keep a failed tray fixture available to the real native-core resolver."""

import importlib.util
import shutil
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import minimize_to_tray_process as tray

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("tray_core_collector", ROOT / ".github/scripts/collect_cores.py")
COLLECTOR = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(COLLECTOR)


class TrayFailureEvidence(unittest.TestCase):
    def run_failed_fixture(self, report, error):
        original = []

        def fail_after_bundling(args, directory):
            executable = directory / "bundle/artifact/wxnotepad"
            executable.parent.mkdir(parents=True)
            shutil.copy2(sys.executable, executable)
            (executable.parent / "wxnotepad.ini").write_bytes(b"[Settings]\nMinimizeToTray=1\n")
            original.append(executable)
            raise error

        arguments = [str(tray.__file__), sys.executable, "--cmake-dir", str(report.parent), "--evidence", str(report)]
        with (
            mock.patch.object(sys, "argv", arguments),
            mock.patch.object(tray, "Acceptance", side_effect=fail_after_bundling),
        ):
            with self.assertRaises(AssertionError) as caught:
                tray.main()
        self.assertIs(caught.exception, error)
        self.assertFalse(original[0].parents[2].exists(), "normal temporary cleanup must still complete")
        return original[0]

    def test_original_failure_keeps_the_exact_bundle_for_the_core_resolver(self):
        with tempfile.TemporaryDirectory() as name:
            report = Path(name) / "evidence"
            original = self.run_failed_fixture(report, AssertionError("tray child exit must be zero"))
            retained = COLLECTOR.crash_executable(original, report)
            self.assertEqual(retained.read_bytes(), Path(sys.executable).read_bytes())
            self.assertEqual((retained.parent / "wxnotepad.ini").read_bytes(), b"[Settings]\nMinimizeToTray=1\n")

    def test_capture_failure_keeps_the_original_assertion(self):
        with tempfile.TemporaryDirectory() as name:
            error = AssertionError("tray child exit must be zero")
            with mock.patch.object(shutil, "copytree", side_effect=OSError("owned capture failure")):
                self.run_failed_fixture(Path(name) / "evidence", error)
            self.assertIn("owned capture failure", "\n".join(error.__notes__))


if __name__ == "__main__":
    unittest.main()
