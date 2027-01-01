"""Keep ISO-2022 CLI outputs inside the invocation directory before processing inputs."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOLS = (
    "capture_iso2022_kr_cn_api.py",
    "generate_iso2022_decode_mappings.py",
    "generate_iso2022_kr_cn_mappings.py",
)


class Iso2022ToolPaths(unittest.TestCase):
    def setUp(self):
        self.directory = Path(self.enterContext(tempfile.TemporaryDirectory(prefix="iso2022-paths-"))).resolve()
        self.work = self.directory / "work"
        self.work.mkdir()
        self.outside = self.directory / "outside"
        self.outside.mkdir()
        self.sentinel = self.outside / "retained"
        self.sentinel.write_bytes(b"preserve external bytes\0\xff")

    def assert_rejected(self, tool, output):
        arguments = [output] if tool.startswith("capture") else [self.directory / "missing-input", output]
        result = subprocess.run(
            [sys.executable, str(ROOT / "tests/reference_capture" / tool), *map(str, arguments)],
            cwd=self.work,
            capture_output=True,
            text=True,
            encoding="utf-8",
            timeout=15,
        )
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("Report path must stay within the working directory", result.stderr)
        self.assertEqual(self.sentinel.read_bytes(), b"preserve external bytes\0\xff")
        self.assertEqual(list(self.outside.iterdir()), [self.sentinel])

    def symlink(self, link, target, *, directory=False):
        try:
            link.symlink_to(target, target_is_directory=directory)
        except OSError as error:
            if getattr(error, "winerror", None) == 1314:
                self.skipTest("Creating symlinks requires Windows privileges")
            raise

    def test_parent_absolute_and_sibling_prefix_outputs_fail_before_inputs_are_used(self):
        sibling = self.directory / "work-sibling"
        for output in (Path("../outside/new-output"), self.outside / "new-output", sibling / "new-output"):
            for tool in TOOLS:
                with self.subTest(tool=tool, output=output):
                    self.assert_rejected(tool, output)
                    self.assertFalse(sibling.exists())

    def test_file_and_directory_symlinks_preserve_external_targets(self):
        file_link = self.work / "linked-file"
        directory_link = self.work / "linked-directory"
        self.symlink(file_link, self.sentinel)
        self.symlink(directory_link, self.outside, directory=True)
        for output in (file_link, directory_link / "new-output"):
            for tool in TOOLS:
                with self.subTest(tool=tool, output=output):
                    self.assert_rejected(tool, output)
        self.assertTrue(file_link.is_symlink())
        self.assertTrue(directory_link.is_symlink())

    def test_dangling_output_symlinks_cannot_create_external_files(self):
        link = self.work / "missing-target"
        self.symlink(link, self.outside / "missing")
        for tool in TOOLS:
            with self.subTest(tool=tool):
                self.assert_rejected(tool, link)
                self.assertFalse((self.outside / "missing").exists())


if __name__ == "__main__":
    unittest.main()
