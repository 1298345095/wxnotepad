"""Exercise analyzer sharding, retained reports and real native diagnostics."""

import importlib.util
import json
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("native_checks", ROOT / ".github/scripts/checks.py")
CHECKS = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(CHECKS)


@unittest.skipUnless(sys.platform == "linux", "The canonical analyzer workflow runs on Linux")
class TidyShards(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="wxnotepad tidy shards ")
        self.addCleanup(temporary.cleanup)
        self.directory = Path(temporary.name).resolve()
        self.script = self.directory / ".github/scripts/checks.py"
        self.script.parent.mkdir(parents=True)
        shutil.copy2(ROOT / ".github/scripts/checks.py", self.script)
        self.analyzer = self.directory / "stub-analyzer"
        self.analyzer.write_text(
            "#!/usr/bin/env python3\n"
            "import json, sys\n"
            "from pathlib import Path\n"
            "source = Path(sys.argv[-1])\n"
            "with source.with_suffix('.invocations').open('a', encoding='utf-8') as output:\n"
            "    output.write(json.dumps(sys.argv[1:]) + '\\n')\n"
            "fixes = next(arg.split('=', 1)[1] for arg in sys.argv if arg.startswith('--export-fixes='))\n"
            "Path(fixes).write_text('---\\nDiagnostics: []\\n', encoding='utf-8')\n"
            "failed = 'FAIL' in source.read_text(encoding='utf-8')\n"
            "print('stub analyzer failure' if failed else 'stub analyzer success')\n"
            "raise SystemExit(7 if failed else 0)\n",
            encoding="utf-8",
        )
        self.analyzer.chmod(0o755)
        self.files = [
            "tests/gamma.cpp",
            "src/zeta.cpp",
            "src/alpha.cpp",
            "tests/alpha.cpp",
            "src/nested/beta.cpp",
            "tests/delta.cxx",
            "src/case.c",
            "src/eta.cc",
            "tests/omega.cpp",
            "src/three.cpp",
        ]
        self.ignored = ["external/vendor.cpp", "src/include.h"]
        self.records = []
        for relative in self.files + self.ignored:
            source = self.directory / relative
            source.parent.mkdir(parents=True, exist_ok=True)
            source.write_text("FAIL\n" if relative in self.ignored else "int probe();\n", encoding="utf-8")
            self.records.append(
                {"directory": str(self.directory), "file": str(source), "arguments": ["c++", "-c", str(source)]}
            )
        self.records.append(self.records[0].copy())
        self.database = self.directory / ".ci/build/cmake/compile_commands.json"
        self.database.parent.mkdir(parents=True)
        self.write_database()
        self.reports = self.directory / ".ci/reports"

    def write_database(self):
        self.database.write_text(json.dumps(self.records), encoding="utf-8")

    def run_checks(self, *arguments):
        return subprocess.run(
            [sys.executable, str(self.script), "tidy", "--executable", str(self.analyzer), "--jobs", "2", *arguments],
            cwd=self.directory,
            capture_output=True,
            text=True,
            encoding="utf-8",
            check=False,
        )

    def read_reports(self):
        return (
            json.loads((self.reports / "tidy-summary.json").read_text(encoding="utf-8")),
            json.loads((self.reports / "tidy-run.json").read_text(encoding="utf-8")),
        )

    def test_four_shards_cover_each_source_once_in_stable_order(self):
        for pass_index in range(2):
            seen = []
            for shard in range(1, 5):
                with self.subTest(pass_index=pass_index, shard=shard):
                    result = self.run_checks("--shard-index", str(shard), "--shard-count", "4")
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    records, run = self.read_reports()
                    selected = [record["file"] for record in records]
                    self.assertEqual(selected, sorted(self.files)[shard - 1 :: 4])
                    self.assertEqual(run["shard_index"], shard)
                    self.assertEqual(run["shard_count"], 4)
                    self.assertEqual(run["all_count"], len(self.files))
                    self.assertEqual(run["selected_count"], len(selected))
                    self.assertEqual(run["workers"], 2)
                    self.assertGreaterEqual(run["seconds"], 0)
                    for record in records:
                        self.assertEqual(record["exit_code"], 0)
                        self.assertGreaterEqual(record["seconds"], 0)
                    seen.extend(selected)
            self.assertEqual(sorted(seen), sorted(self.files))
            for relative in self.files:
                invocations = (self.directory / relative).with_suffix(".invocations").read_text(encoding="utf-8")
                self.assertEqual(len(invocations.splitlines()), pass_index + 1)
            for relative in self.ignored:
                self.assertFalse((self.directory / relative).with_suffix(".invocations").exists())
            self.records.reverse()
            self.write_database()

    def test_each_shard_keeps_failure_and_success_evidence(self):
        failing = sorted(self.files)[:4]
        for relative in failing:
            (self.directory / relative).write_text("FAIL\n", encoding="utf-8")
        for shard in range(1, 5):
            with self.subTest(shard=shard):
                result = self.run_checks("--shard-index", str(shard), "--shard-count", "4")
                self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
                self.assertIn("clang-tidy compiler/analyzer errors", result.stderr)
                records, run = self.read_reports()
                self.assertEqual([record["file"] for record in records], sorted(self.files)[shard - 1 :: 4])
                self.assertEqual(run["selected_count"], len(records))
                self.assertEqual(sum(record["exit_code"] == 7 for record in records), 1)
                self.assertTrue(any(record["exit_code"] == 0 for record in records))
                for record in records:
                    log = self.directory / record["log"]
                    self.assertTrue(log.with_suffix(".yaml").is_file())
                    message = "stub analyzer failure" if record["exit_code"] else "stub analyzer success"
                    self.assertIn(message, log.read_text(encoding="utf-8"))

    def test_default_shard_still_analyzes_every_maintained_source(self):
        result = self.run_checks()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        records, run = self.read_reports()
        self.assertEqual([record["file"] for record in records], sorted(self.files))
        self.assertEqual((run["shard_index"], run["shard_count"]), (1, 1))
        self.assertEqual(run["selected_count"], run["all_count"])

    def test_valid_empty_shard_reports_zero_selected_sources(self):
        count = str(len(self.files) + 1)
        result = self.run_checks("--shard-index", count, "--shard-count", count)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        records, run = self.read_reports()
        self.assertEqual(records, [])
        self.assertEqual(run["selected_count"], 0)
        self.assertEqual(run["all_count"], len(self.files))

    def test_invalid_arguments_are_rejected_before_analyzing(self):
        for arguments, message in (
            (("--shard-count", "0"), "--shard-count must be positive"),
            (("--shard-count", "-1"), "--shard-count must be positive"),
            (("--shard-index", "0"), "--shard-index must be between 1 and --shard-count"),
            (("--shard-index", "-1"), "--shard-index must be between 1 and --shard-count"),
            (("--shard-index", "2"), "--shard-index must be between 1 and --shard-count"),
            (("--shard-index", "5", "--shard-count", "4"), "--shard-index must be between 1 and --shard-count"),
            (("--jobs", "0"), "--jobs must be positive"),
        ):
            with self.subTest(arguments=arguments):
                result = self.run_checks(*arguments)
                self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
                self.assertIn(message, result.stderr)
        self.assertFalse(self.reports.exists())
        self.assertFalse(list(self.directory.rglob("*.invocations")))


@unittest.skipUnless(sys.platform == "linux", "The canonical native analyzer runs on Linux")
class NativeChecks(unittest.TestCase):
    def test_default_analyzer_reports_success_and_propagates_real_errors(self):
        self.assertIsNotNone(shutil.which("clang-tidy-21"), "Requires the Ubuntu 26.04 native analyzer")
        for source_text, succeeds in (
            ("int probe() { return 42; }\n", True),
            ("int probe() { int* pointer = nullptr; return *pointer; }\n", False),
        ):
            with (
                self.subTest(succeeds=succeeds),
                tempfile.TemporaryDirectory(prefix="wxnotepad native check ") as folder,
            ):
                directory = Path(folder).resolve()
                source = directory / "src/probe.cpp"
                source.parent.mkdir()
                source.write_text(source_text, encoding="utf-8")
                build = directory / "build"
                build.mkdir()
                (build / "compile_commands.json").write_text(
                    json.dumps(
                        [
                            {
                                "directory": str(directory),
                                "file": str(source),
                                "arguments": ["c++", "-std=c++23", "-c", str(source)],
                            }
                        ]
                    ),
                    encoding="utf-8",
                )
                reports = directory / ".ci/reports"
                with (
                    mock.patch.multiple(CHECKS, ROOT=directory, REPORTS=reports),
                    mock.patch.object(sys, "argv", ["checks.py", "tidy", "--build-dir", str(build), "--jobs", "1"]),
                    mock.patch.object(CHECKS.subprocess, "run", wraps=subprocess.run) as analyzer,
                ):
                    if succeeds:
                        CHECKS.main()
                    else:
                        with self.assertRaisesRegex(SystemExit, "clang-tidy compiler/analyzer errors"):
                            CHECKS.main()
                self.assertEqual(analyzer.call_count, 1)
                self.assertEqual(analyzer.call_args.args[0][0], "clang-tidy-21")
                summary = json.loads((reports / "tidy-summary.json").read_text(encoding="utf-8"))
                self.assertEqual([record["file"] for record in summary], ["src/probe.cpp"])
                self.assertEqual(summary[0]["exit_code"] == 0, succeeds)
                if not succeeds:
                    self.assertIn(
                        "clang-analyzer-core.NullDereference",
                        (directory / summary[0]["log"]).read_text(encoding="utf-8"),
                    )


class StructuralRules(unittest.TestCase):
    def _make_repo(self, files):
        temporary = tempfile.TemporaryDirectory(prefix="wxnotepad-rules-")
        self.addCleanup(temporary.cleanup)
        directory = Path(temporary.name).resolve()
        subprocess.run(["git", "init", "-q"], cwd=directory, check=True)
        for relative, content in files.items():
            target = directory / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(content, encoding="utf-8", newline="\n")
        subprocess.run(["git", "-c", "core.autocrlf=false", "add", "--", *files.keys()], cwd=directory, check=True)
        return directory

    def test_repository_passes_structural_rules(self):
        CHECKS.check_rules(ROOT)

    def test_rejects_each_real_violation_and_names_replacement(self):
        cases = (
            (
                "wxStopWatch in tests",
                {"tests/sample.cpp": "void f() { wxStopWatch w; }\n"},
                "tests/steady_stopwatch.h",
            ),
            (
                "wx/stopwatch.h include in tests",
                {"tests/sample.cpp": "#include <wx/stopwatch.h>\n"},
                "tests/steady_stopwatch.h",
            ),
            (
                "literal U+FFFD in C++ source",
                {"tests/sample.cpp": 'const char* s = "\ufffd";\n'},
                r"\\uFFFD",
            ),
            (
                "chrono::current_zone in tests",
                {"tests/sample.cpp": "auto z = std::chrono::current_zone();\n"},
                "std::mktime",
            ),
            (
                "app/ include from feature module",
                {"src/search/sample.cpp": '#include "app/editor_frame.h"\n'},
                "src/app/",
            ),
            (
                "wx dialog include from feature module",
                {"src/document/sample.cpp": "#include <wx/dialog.h>\n"},
                "src/app/",
            ),
            (
                "editor_core.h include outside src/editor/",
                {"src/search/sample.cpp": '#include "editor/editor_core.h"\n'},
                "EditorControl::Core",
            ),
            (
                "SettingsStore include from feature module",
                {"src/document/sample.cpp": '#include "settings/settings_store.h"\n'},
                "SettingsStore/IniDocument",
            ),
            (
                "Scintilla::Internal leaked into src/search/",
                {"src/search/sample.cpp": "Scintilla::Internal::Document* d = nullptr;\n"},
                "Scintilla::Internal",
            ),
            (
                "unpinned GitHub Action tag",
                {".github/workflows/sample.yml": "jobs:\n  t:\n    steps:\n      - uses: actions/checkout@v6\n"},
                "40-character commit SHA",
            ),
            (
                "broken local link in root/domain markdown",
                {"README.md": "See [missing](docs/does-not-exist.md).\n"},
                "broken local link",
            ),
        )
        for label, files, expected in cases:
            with self.subTest(case=label):
                repo = self._make_repo(files)
                with self.assertRaises(SystemExit) as raised:
                    CHECKS.check_rules(repo)
                self.assertRegex(str(raised.exception), expected)

    def test_allows_comment_mentions_and_documented_exceptions(self):
        repo = self._make_repo(
            {
                "tests/comment_only.cpp": "// Unix wxStopWatch uses UTC; use steady_stopwatch.h\n",
                "src/document/encoding/codec.cpp": "auto n = Scintilla::Internal::UTF8BytesOfLead(0);\n",
                "src/app/editor_print_job.cpp": "using Scintilla::Internal::PrintSurface;\n",
                ".github/workflows/sample.yml": (
                    "jobs:\n  t:\n    steps:\n"
                    "      - uses: ./local-action\n"
                    "      - uses: actions/checkout@d23441a48e516b6c34aea4fa41551a30e30af803 # v6\n"
                ),
            }
        )
        CHECKS.check_rules(repo)


if __name__ == "__main__":
    unittest.main()
