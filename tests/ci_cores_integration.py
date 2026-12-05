"""Exercise crash evidence collection with an actual native process and core."""

import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class NativeCoreEvidence(unittest.TestCase):
    def test_crashed_process_keeps_its_matching_binary_core_and_source_backtrace(self):
        self.collect_crash(cleanup=False)

    def test_cleaned_temporary_process_uses_its_retained_failure_binary(self):
        self.collect_crash(cleanup=True)

    def test_cleaned_packaged_process_uses_its_separate_debug_file(self):
        self.collect_crash(cleanup=True, split_debug=True)

    def collect_crash(self, cleanup, split_debug=False):
        with tempfile.TemporaryDirectory(prefix="wxnotepad core evidence ") as folder:
            directory = Path(folder)
            source = directory / "probe.cpp"
            fixture = directory / "restart-owned"
            executable = fixture / "bundle/artifact/crash-probe"
            executable.parent.mkdir(parents=True)
            source.write_text(
                "#include <csignal>\n"
                'extern "C" void owned_ci_crash() { std::raise(SIGSEGV); }\n'
                "int main() { owned_ci_crash(); }\n",
                encoding="utf-8",
            )
            subprocess.run(
                ["g++", "-g1", "-O0", source, "-o", executable],
                check=True,
                capture_output=True,
                text=True,
                encoding="utf-8",
            )
            if split_debug:
                debug_file = fixture / "bundle/symbols/.debug/crash-probe.debug"
                debug_file.parent.mkdir(parents=True)
                subprocess.run(["objcopy", "--only-keep-debug", executable, debug_file], check=True)
                subprocess.run(["strip", "--strip-unneeded", executable], check=True)
                subprocess.run(["objcopy", f"--add-gnu-debuglink={debug_file}", executable], check=True)
                original_debug = debug_file.read_bytes()
            cores = directory / "cores"
            cores.mkdir()
            core = cores / ("core.123." + str(executable).replace("/", "!"))
            capture = subprocess.run(
                ["gdb", "--batch", "--nx", "-ex", "run", "-ex", f"generate-core-file {core}", "--args", executable],
                capture_output=True,
                text=True,
                encoding="utf-8",
            )
            self.assertEqual(capture.returncode, 0, capture.stdout + capture.stderr)
            self.assertTrue(core.is_file(), capture.stdout + capture.stderr)
            original_core = core.read_bytes()
            original_executable = executable.read_bytes()
            evidence = directory / "evidence"
            evidence.mkdir()
            if cleanup:
                shutil.copytree(fixture, evidence / ("restart-failure-" + fixture.name))
                shutil.rmtree(fixture)

            result = subprocess.run(
                [
                    sys.executable,
                    ROOT / ".github/scripts/collect_cores.py",
                    "--core-dir",
                    cores,
                    "--evidence-dir",
                    evidence,
                ],
                capture_output=True,
                text=True,
                encoding="utf-8",
            )
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            report = (cores / "backtrace-123.txt").read_text(encoding="utf-8")
            self.assertIn("owned_ci_crash", report)
            self.assertIn("probe.cpp:2", report)
            self.assertEqual((cores / "executable-123-crash-probe").read_bytes(), original_executable)
            self.assertEqual(core.read_bytes(), original_core)
            if split_debug:
                self.assertEqual((cores / ".debug/crash-probe.debug").read_bytes(), original_debug)


if __name__ == "__main__":
    unittest.main()
