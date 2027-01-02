"""Exercise parallel CI partitions with real CTest processes and working directories."""

import contextlib
import importlib.util
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("ci_parallel", ROOT / ".github/scripts/ci.py")
CI = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(CI)


class ParallelCTest(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory(prefix="wxnotepad parallel ]=] 测试 ")
        self.addCleanup(self.folder.cleanup)
        self.directory = Path(self.folder.name)
        self.timings_directory = Path(self.enterContext(tempfile.TemporaryDirectory(prefix=".ci-timings-", dir=ROOT)))
        self.source = self.directory / "source"
        self.build = self.directory / "build"
        self.results = self.directory / "results"
        self.source.mkdir()
        self.results.mkdir()
        custom = self.source / "custom working directory"
        custom.mkdir()
        probe = self.source / "probe.py"
        probe.write_text(
            "from pathlib import Path\nimport sys,time\n"
            "root,index,partner,working=sys.argv[1:]\nroot=Path(root)\n"
            "assert Path.cwd().resolve()==Path(working).resolve(), str(Path.cwd())\n"
            '(root/(index+".started")).write_text("ready",encoding="utf-8")\n'
            "deadline=time.monotonic()+5\n"
            'while partner and not (root/(partner+".started")).exists():\n'
            '    assert time.monotonic()<deadline, "paired tests did not run concurrently"\n'
            "    time.sleep(.01)\n"
            'with (root/(index+".done")).open("x",encoding="utf-8") as output: output.write(index)\n',
            encoding="utf-8",
        )
        definitions = ["cmake_minimum_required(VERSION 3.25)", "project(ParallelProbe NONE)", "enable_testing()"]
        self.names = ["owned.[first]", "owned+(second)", "owned-custom"]
        for index, name in enumerate(self.names):
            working = custom if index == 2 else self.build
            values = [
                sys.executable,
                probe.as_posix(),
                self.results.as_posix(),
                str(index),
                str(1 - index) if index < 2 else "",
                working.as_posix(),
            ]
            arguments = " ".join(f"[==[{value}]==]" for value in values)
            definitions.append(f"add_test(NAME [==[{name}]==] COMMAND {arguments})")
            if index == 2:
                definitions.append(
                    f"set_tests_properties([==[{name}]==] PROPERTIES WORKING_DIRECTORY [==[{custom.as_posix()}]==])"
                )
        (self.source / "CMakeLists.txt").write_text("\n".join(definitions) + "\n", encoding="utf-8")
        subprocess.run(
            ["cmake", "-S", self.source, "-B", self.build], check=True, capture_output=True, text=True, encoding="utf-8"
        )

    def execute(self, shard):
        workspace, names = shard
        expression = "^(" + "|".join(re.escape(name) for name in names) + ")$"
        result = subprocess.run(
            [
                "ctest",
                "--test-dir",
                workspace,
                "-C",
                "Release",
                "--parallel",
                "1",
                "-R",
                expression,
                "--no-tests=error",
                "--output-on-failure",
                "--output-junit",
                workspace / "tests.xml",
            ],
            capture_output=True,
            text=True,
            encoding="utf-8",
        )
        return result

    def test_shards_execute_every_test_once_with_separate_logs_and_original_working_directories(self):
        shards = CI.test_shards(self.build, None, 2, self.directory / "reports")
        self.assertEqual(len(shards), 2)
        original_log = self.build / "Testing/Temporary/LastTest.log"
        listing_log = original_log.read_bytes()
        with ThreadPoolExecutor(max_workers=2) as workers:
            results = list(workers.map(self.execute, shards))
        for result in results:
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(
            sorted(path.read_text(encoding="utf-8") for path in self.results.glob("*.done")), ["0", "1", "2"]
        )
        for workspace, _ in shards:
            self.assertTrue((workspace / "tests.xml").is_file())
            self.assertTrue((workspace / "Testing/Temporary/LastTest.log").is_file())
        self.assertEqual(original_log.read_bytes(), listing_log)

    def test_filter_and_worker_limit_preserve_the_exact_selected_test(self):
        shards = CI.test_shards(self.build, "^owned-custom$", 8, self.directory / "reports")
        self.assertEqual([names for _, names in shards], [["owned-custom"]])
        result = self.execute(shards[0])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual([path.name for path in self.results.glob("*.done")], ["2.done"])

    def test_runner_shards_execute_the_complete_selection_exactly_once(self):
        with (self.source / "CMakeLists.txt").open("a", encoding="utf-8") as output:
            for index in range(3, 8):
                name = f"owned-extra-{index}"
                self.names.append(name)
                values = [sys.executable, self.source / "probe.py", self.results, index, "", self.build]
                arguments = " ".join(
                    f"[==[{Path(value).as_posix() if isinstance(value, Path) else value}]==]" for value in values
                )
                output.write(f"add_test(NAME {name} COMMAND {arguments})\n")
        subprocess.run(
            ["cmake", "-S", self.source, "-B", self.build], check=True, capture_output=True, text=True, encoding="utf-8"
        )
        shards = []
        plans = []
        for runner in range(1, 5):
            plan_path = self.directory / f"runner-{runner}.json"
            shards.extend(
                CI.test_shards(
                    self.build,
                    None,
                    1,
                    self.directory / f"runner-{runner}",
                    shard_index=runner,
                    shard_count=4,
                    timings={self.names[0]: 20 * runner, self.names[1]: 1 / runner},
                    plan_path=plan_path,
                )
            )
            plans.append(json.loads(plan_path.read_text(encoding="utf-8")))
        self.assertEqual([plan["runner_tests"] for plan in plans], [self.names[index::4] for index in range(4)])
        self.assertTrue(all(plan["selected_tests"] == self.names for plan in plans))
        with ThreadPoolExecutor(max_workers=4) as workers:
            results = list(workers.map(self.execute, shards))
        for result in results:
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(
            sorted(path.name for path in self.results.glob("*.done")), [f"{index}.done" for index in range(8)]
        )

    def test_timing_balanced_sessions_keep_registration_order_and_each_case(self):
        plan_path = self.directory / "weighted-plan.json"
        timings = dict(zip(self.names, [9.0, 8.0, 7.0], strict=True))
        shards = CI.test_shards(self.build, None, 2, self.directory / "weighted", timings=timings, plan_path=plan_path)
        plan = json.loads(plan_path.read_text(encoding="utf-8"))
        loads = [sum(timings[name] for name in names) for _, names in shards]
        self.assertLess(max(loads), max(sum(timings[name] for name in self.names[index::2]) for index in range(2)))
        self.assertEqual(plan["session_strategy"], "historical-duration")
        self.assertEqual(plan["known_durations"], 3)
        for _, names in shards:
            self.assertEqual(names, sorted(names, key=self.names.index))
        with ThreadPoolExecutor(max_workers=2) as workers:
            results = list(workers.map(self.execute, shards))
        for result in results:
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(sorted(path.name for path in self.results.glob("*.done")), ["0.done", "1.done", "2.done"])

    def test_unknown_durations_use_the_known_median_and_missing_history_keeps_round_robin(self):
        _, partial = CI.test_partitions(self.build, None, 2, timings={self.names[0]: 9, self.names[1]: 8})
        self.assertEqual(partial["default_seconds"], 8.5)
        self.assertEqual(partial["known_durations"], 2)
        for history in ({}, {"removed-test": 90}):
            with self.subTest(history=history):
                _, plan = CI.test_partitions(self.build, None, 2, timings=history)
                self.assertEqual(plan["session_strategy"], "registration-round-robin")
                self.assertEqual([item["tests"] for item in plan["sessions"]], [self.names[::2], self.names[1::2]])
                self.assertEqual(plan["default_seconds"], 1.0)

    def test_windows_runner_executes_only_its_partition_and_records_first_timings(self):
        reports = self.directory / "windows runner three"
        timings = self.timings_directory / "new history" / "times.json"
        with (
            mock.patch.object(CI, "WINDOWS", True),
            mock.patch.object(CI, "windows_desktop_names", return_value={"thread": "Default", "input": "Default"}),
        ):
            CI.test(
                "windows",
                self.build,
                None,
                1,
                report_directory=reports,
                shard_index=3,
                shard_count=3,
                timings=timings,
            )
        self.assertEqual([path.name for path in self.results.glob("*.done")], ["2.done"])
        plan = json.loads((reports / "windows-test-plan.json").read_text(encoding="utf-8"))
        self.assertEqual(plan["selected_tests"], self.names)
        self.assertEqual(plan["runner_tests"], [self.names[2]])
        recorded = json.loads(timings.read_text(encoding="utf-8"))
        self.assertEqual(list(recorded), [self.names[2]])
        self.assertGreater(recorded[self.names[2]], 0)

    def test_invalid_partition_arguments_fail_before_starting_tests(self):
        for arguments in (
            ["--shard-index", "0"],
            ["--shard-count", "0"],
            ["--shard-index", "3", "--shard-count", "2"],
            ["--jobs", "0"],
        ):
            with self.subTest(arguments=arguments):
                result = subprocess.run(
                    [sys.executable, ROOT / ".github/scripts/ci.py", "test", "--backend", "x11", *arguments],
                    capture_output=True,
                    text=True,
                    encoding="utf-8",
                )
                self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
                self.assertIn("must be", result.stderr)
        with self.assertRaisesRegex(SystemExit, "exceeds the 3 selected"):
            CI.test_shards(self.build, None, 1, self.directory / "too many runners", shard_count=4)
        self.assertEqual(list(self.results.glob("*.started")), [])

    def test_invalid_timing_history_fails_clearly_before_starting_tests(self):
        timings = self.timings_directory / "times.json"
        self.assertEqual(CI.load_test_timings(timings), {})
        for contents in (
            "{",
            "[]",
            '{"case": 0}',
            '{"case": -1}',
            '{"case": NaN}',
            '{"case": Infinity}',
            '{"case": true}',
            '{"case": "1"}',
            '{"": 1}',
        ):
            with self.subTest(contents=contents):
                timings.write_text(contents, encoding="utf-8")
                with self.assertRaisesRegex(SystemExit, "Invalid test timings.*times.json"):
                    CI.test(
                        "windows" if CI.WINDOWS else "x11",
                        self.build,
                        None,
                        1,
                        timings=timings,
                        report_directory=self.directory / "invalid-history reports",
                    )
        self.assertFalse((self.directory / "invalid-history reports").exists())
        self.assertEqual(list(self.results.glob("*.started")), [])

    def test_nested_registered_test_executes_with_its_original_directory_and_environment(self):
        nested = self.source / "nested tests" / "deep"
        nested.mkdir(parents=True)
        probe = nested / "child.py"
        probe.write_text(
            "from pathlib import Path\nimport os,sys\n"
            "assert Path.cwd().resolve()==Path(sys.argv[1]).resolve(), str(Path.cwd())\n"
            'assert os.environ["WXNOTEPAD_CHILD_VALUE"]=="registered"\n'
            'Path(sys.argv[2]).write_text("nested",encoding="utf-8")\n',
            encoding="utf-8",
        )
        (nested.parent / "CMakeLists.txt").write_text("add_subdirectory(deep)\n", encoding="utf-8")
        arguments = " ".join(
            f"[==[{value}]==]"
            for value in [
                sys.executable,
                probe.as_posix(),
                (self.build / "nested tests/deep").as_posix(),
                (self.results / "nested.done").as_posix(),
            ]
        )
        (nested / "CMakeLists.txt").write_text(
            f"add_test(NAME owned-child COMMAND {arguments})\n"
            'set_tests_properties(owned-child PROPERTIES TIMEOUT 3 ENVIRONMENT "WXNOTEPAD_CHILD_VALUE=registered")\n',
            encoding="utf-8",
        )
        with (self.source / "CMakeLists.txt").open("a", encoding="utf-8") as output:
            output.write("add_subdirectory([==[nested tests]==])\n")
        subprocess.run(
            ["cmake", "-S", self.source, "-B", self.build], check=True, capture_output=True, text=True, encoding="utf-8"
        )
        shards = CI.test_shards(self.build, "^owned-child$", 2, self.directory / "nested reports")
        result = self.execute(shards[0])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual((self.results / "nested.done").read_text(encoding="utf-8"), "nested")
        self.assertEqual([path.name for path in self.results.glob("*.done")], ["nested.done"])
        registrations = json.loads(
            subprocess.check_output(
                ["ctest", "--test-dir", shards[0][0], "-C", "Release", "--show-only=json-v1", "-R", "^owned-child$"],
                text=True,
                encoding="utf-8",
            )
        )["tests"]
        self.assertEqual([item["name"] for item in registrations], ["owned-child"])
        self.assertIn({"name": "TIMEOUT", "value": 3.0}, registrations[0]["properties"])

    def test_registered_timeout_fails_and_still_updates_timing_history(self):
        probe = self.source / "timeout.py"
        probe.write_text(
            "import os,time\nfrom pathlib import Path\n"
            'assert Path.cwd().name=="custom working directory"\n'
            'assert os.environ["WXNOTEPAD_TIMEOUT_VALUE"]=="retained"\n'
            'print("owned timeout probe reached its wait",flush=True)\n'
            "time.sleep(20)\n",
            encoding="utf-8",
        )
        custom = self.source / "custom working directory"
        with (self.source / "CMakeLists.txt").open("a", encoding="utf-8") as output:
            output.write(
                f"add_test(NAME owned-timeout COMMAND [==[{sys.executable}]==] [==[{probe.as_posix()}]==])\n"
                "set_tests_properties(owned-timeout PROPERTIES TIMEOUT 0.5 "
                'ENVIRONMENT "WXNOTEPAD_TIMEOUT_VALUE=retained" '
                f"WORKING_DIRECTORY [==[{custom.as_posix()}]==])\n"
            )
        subprocess.run(
            ["cmake", "-S", self.source, "-B", self.build], check=True, capture_output=True, text=True, encoding="utf-8"
        )
        reports = self.directory / "timeout evidence"
        timings = self.timings_directory / "timings.json"
        timings.write_text('{"untouched": 7}', encoding="utf-8")
        shards = CI.test_shards(self.build, "^owned-timeout$", 1, reports)
        result = self.execute(shards[0])
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("Timeout", result.stdout)
        self.assertIn("owned timeout probe reached its wait", result.stdout)
        junit = shards[0][0] / "tests.xml"
        case = ET.parse(junit).find("testcase")
        self.assertIsNotNone(case.find("failure"))
        CI.update_test_timings(timings, CI.load_test_timings(timings), [junit])
        recorded = json.loads(timings.read_text(encoding="utf-8"))
        self.assertEqual(recorded["untouched"], 7)
        self.assertGreater(recorded["owned-timeout"], 0)

    def test_skipped_and_zero_time_results_preserve_earlier_timings(self):
        junit = self.directory / "mixed-results.xml"
        junit.write_text(
            '<testsuite><testcase name="passed" time="0.7"/>'
            '<testcase name="failed" time="0.9"><failure message="failed"/></testcase>'
            '<testcase name="skipped" time="5"><skipped/></testcase>'
            '<testcase name="zero" time="0"/>'
            '<testcase name="invalid" time="NaN"/></testsuite>',
            encoding="utf-8",
        )
        timings = self.timings_directory / "timings.json"
        CI.update_test_timings(timings, {"skipped": 3, "zero": 4, "untouched": 7}, [junit])
        self.assertEqual(
            CI.load_test_timings(timings), {"passed": 0.7, "failed": 0.9, "skipped": 3, "zero": 4, "untouched": 7}
        )

    def test_empty_selection_is_a_failure(self):
        with self.assertRaisesRegex(SystemExit, "No CTest tests match"):
            CI.test_shards(self.build, "^missing-test$", 4, self.directory / "reports")

    @unittest.skipUnless(sys.platform == "linux", "Private Linux sessions")
    def test_non_deps_cmake_probe_runs_without_a_glib_helper(self):
        reports = self.directory / "non-deps evidence"
        CI.test("x11", self.build, "^owned-custom$", 1, report_directory=reports)
        self.assertEqual((self.results / "2.done").read_text(encoding="utf-8"), "2")
        self.assertIn("100% tests passed", (reports / "x11-shard-1-ctest.log").read_text(encoding="utf-8"))

    @unittest.skipUnless(sys.platform == "linux", "Linux session timing aggregation")
    def test_linux_failed_session_retains_its_junit_timing_and_exit_failure(self):
        reports = self.directory / "failed linux evidence"
        timings = self.timings_directory / "linux timings.json"
        (self.results / "2.done").write_text("earlier attempt", encoding="utf-8")
        execute = CI.run

        def without_display(command, log, env=None, check=True):
            # This probe has no native UI. Replace only the display startup;
            # the selected CTest processes, logs and JUnit files remain real.
            return execute(command[command.index("ctest") :], log, env, check)

        with mock.patch.object(CI, "run", side_effect=without_display):
            with self.assertRaisesRegex(SystemExit, "Private x11 test shards failed"):
                CI.test("x11", self.build, "^owned-custom$", 2, report_directory=reports, timings=timings)
        self.assertTrue((reports / "x11/shard-1/tests.xml").is_file())
        self.assertIn("FileExistsError", (reports / "x11-shard-1-ctest.log").read_text(encoding="utf-8"))
        self.assertGreater(CI.load_test_timings(timings)["owned-custom"], 0)

    @unittest.skipUnless(sys.platform == "linux", "Linux GLib runtime provisioning")
    def test_selected_deps_missing_helper_fails_before_starting_any_session(self):
        with (self.build / "CMakeCache.txt").open("a", encoding="utf-8") as output:
            output.write(
                f"\nVCPKG_INSTALLED_DIR:PATH={self.directory / 'missing deps'}\n"
                "VCPKG_TARGET_TRIPLET:STRING=x64-linux-ci\n"
            )
        reports = self.directory / "missing-helper evidence"
        with self.assertRaisesRegex(FileNotFoundError, "Required executable GLib desktop launch helper"):
            CI.test("x11", self.build, "^owned-custom$", 1, report_directory=reports)
        self.assertFalse((self.results / "2.done").exists())
        self.assertFalse((reports / "x11-shard-1-ctest.log").exists())

    @unittest.skipUnless(sys.platform == "linux", "Linux GLib runtime provisioning")
    def test_incomplete_deps_or_application_cache_is_not_treated_as_ctest_only(self):
        cache = self.build / "CMakeCache.txt"
        original = cache.read_text(encoding="utf-8")
        for name, metadata in (
            ("partial-deps", "VCPKG_INSTALLED_DIR:PATH=/missing-deps"),
            ("application", "CMAKE_PROJECT_NAME:STATIC=wxnotepad"),
        ):
            with self.subTest(name=name):
                cache.write_text(original + "\n" + metadata + "\n", encoding="utf-8")
                with self.assertRaises(KeyError):
                    CI.test(
                        "x11", self.build, "^owned-custom$", 1, report_directory=self.directory / (name + " evidence")
                    )
                self.assertFalse((self.results / "2.done").exists())

    def test_windows_run_retains_reports_and_refuses_to_overwrite_a_previous_attempt(self):
        reports = self.directory / "windows evidence"
        with (
            mock.patch.object(CI, "WINDOWS", True),
            mock.patch.object(CI, "windows_desktop_names", return_value={"thread": "Default", "input": "Default"}),
        ):
            CI.test("windows", self.build, "^owned-custom$", 1, report_directory=reports)
            junit = (reports / "windows-tests.xml").read_bytes()
            log = (reports / "windows-ctest.log").read_bytes()
            with self.assertRaisesRegex(SystemExit, "Report directory already exists"):
                CI.test("windows", self.build, "^owned-custom$", 1, report_directory=reports)
        self.assertIn(b"100% tests passed", log)
        self.assertEqual((reports / "windows-tests.xml").read_bytes(), junit)
        self.assertEqual((reports / "windows-ctest.log").read_bytes(), log)
        self.assertTrue((reports / "windows-desktop.json").is_file())
        self.assertTrue((reports / "windows-ctest/LastTest.log").is_file())

    def test_windows_private_desktop_fails_before_starting_any_test(self):
        reports = self.directory / "rejected desktop"
        with (
            mock.patch.object(CI, "WINDOWS", True),
            mock.patch.object(
                CI, "windows_desktop_names", return_value={"thread": "owned-private", "input": "Default"}
            ),
        ):
            with self.assertRaisesRegex(SystemExit, "Default input desktop"):
                CI.test("windows", self.build, "^owned-custom$", 1, report_directory=reports)
        self.assertEqual(list(self.results.glob("*.started")), [])
        self.assertTrue((reports / "windows-desktop.json").is_file())
        self.assertFalse((reports / "windows-tests.xml").exists())

    def test_windows_child_failure_keeps_its_nonzero_status_and_junit(self):
        reports = self.directory / "failed windows evidence"
        timings = self.timings_directory / "failed timings.json"
        (self.results / "2.done").write_text("earlier attempt", encoding="utf-8")
        with (
            mock.patch.object(CI, "WINDOWS", True),
            mock.patch.object(CI, "windows_desktop_names", return_value={"thread": "Default", "input": "Default"}),
        ):
            with self.assertRaises(SystemExit) as failure:
                CI.test("windows", self.build, "^owned-custom$", 1, report_directory=reports, timings=timings)
        self.assertNotEqual(failure.exception.code, 0)
        self.assertTrue((reports / "windows-tests.xml").is_file())
        self.assertIn("FileExistsError", (reports / "windows-ctest.log").read_text(encoding="utf-8"))
        self.assertIn(b"FileExistsError", (reports / "windows-ctest/LastTest.log").read_bytes())
        self.assertGreater(CI.load_test_timings(timings)["owned-custom"], 0)

    def test_child_failures_return_to_workers_and_default_commands_still_fail(self):
        previous_reports = CI.REPORTS
        CI.REPORTS = self.directory / "command reports"
        self.addCleanup(setattr, CI, "REPORTS", previous_reports)

        def child(code):
            return CI.run(
                [sys.executable, "-c", f'import sys; print("owned exit {code}"); sys.exit({code})'],
                f"child-{code}.log",
                check=False,
            )

        with ThreadPoolExecutor(max_workers=2) as workers:
            self.assertEqual(list(workers.map(child, [9, 0])), [9, 0])
        self.assertIn("owned exit 9", (CI.REPORTS / "child-9.log").read_text(encoding="utf-8"))
        self.assertIn("owned exit 0", (CI.REPORTS / "child-0.log").read_text(encoding="utf-8"))
        with self.assertRaises(SystemExit) as failure:
            CI.run([sys.executable, "-c", "import sys; sys.exit(9)"], "default-failure.log")
        self.assertEqual(failure.exception.code, 9)


class TestTimingPaths(unittest.TestCase):
    def setUp(self):
        self.directory = Path(self.enterContext(tempfile.TemporaryDirectory(prefix=".ci-timings-", dir=ROOT)))
        self.outside = Path(
            self.enterContext(tempfile.TemporaryDirectory(prefix=ROOT.name + "-outside-", dir=ROOT.parent))
        )
        self.junit = self.directory / "tests.xml"
        self.junit.write_text('<testsuite><testcase name="passed" time="0.7"/></testsuite>', encoding="utf-8")

    def symlink(self, link, target, *, directory=False):
        try:
            link.symlink_to(target, target_is_directory=directory)
        except OSError as error:
            if getattr(error, "winerror", None) == 1314:
                self.skipTest("Creating symlinks requires Windows privileges")
            raise

    def assert_rejected(self, path):
        for operation in (lambda: CI.load_test_timings(path), lambda: CI.update_test_timings(path, {}, [self.junit])):
            with self.subTest(path=path, operation=operation):
                with self.assertRaisesRegex(SystemExit, "Test timings must be a file inside the checkout"):
                    operation()

    def test_relative_and_absolute_checkout_paths_read_and_update(self):
        timings = self.directory / "new history" / "times.json"
        with contextlib.chdir(ROOT):
            for path in (timings.relative_to(ROOT), timings):
                with self.subTest(path=path):
                    CI.update_test_timings(path, {"earlier": 7}, [self.junit])
                    self.assertEqual(CI.load_test_timings(path), {"earlier": 7, "passed": 0.7})

    def test_outside_absolute_parent_and_missing_paths_are_rejected(self):
        timings = self.outside / "times.json"
        original = '{"outside": 8}\n'
        timings.write_text(original, encoding="utf-8")
        missing = self.outside / "new history" / "times.json"
        for path in (timings, self.directory / os.path.relpath(timings, self.directory), missing):
            self.assert_rejected(path)
        self.assertEqual(timings.read_text(encoding="utf-8"), original)
        self.assertFalse(missing.parent.exists())

    def test_file_directory_and_dangling_symlinks_cannot_escape_checkout(self):
        timings = self.outside / "times.json"
        original = '{"outside": 8}\n'
        timings.write_text(original, encoding="utf-8")
        linked_file = self.directory / "linked.json"
        linked_directory = self.directory / "linked directory"
        dangling = self.directory / "missing.json"
        self.symlink(linked_file, timings)
        self.symlink(linked_directory, self.outside, directory=True)
        self.symlink(dangling, self.outside / "missing.json")
        for path in (linked_file, linked_directory / timings.name, dangling):
            self.assert_rejected(path)
        self.assertEqual(timings.read_text(encoding="utf-8"), original)
        self.assertFalse((self.outside / "missing.json").exists())

    def test_write_revalidates_a_parent_changed_since_loading(self):
        parent = self.directory / "history"
        parent.mkdir()
        timings = parent / "times.json"
        timings.write_text('{"earlier": 7}', encoding="utf-8")
        history = CI.load_test_timings(timings)
        parent.rename(self.directory / "previous")
        self.symlink(parent, self.outside, directory=True)
        with self.assertRaisesRegex(SystemExit, "Test timings must be a file inside the checkout"):
            CI.update_test_timings(timings, history, [self.junit])
        self.assertFalse((self.outside / timings.name).exists())
        self.assertEqual((self.directory / "previous/times.json").read_text(encoding="utf-8"), '{"earlier": 7}')

    def test_update_ignores_a_preexisting_temporary_symlink(self):
        timings = self.directory / "times.json"
        sentinel = self.outside / "sentinel.json"
        sentinel.write_text("outside sentinel", encoding="utf-8")
        planted = timings.with_name(timings.name + ".tmp")
        self.symlink(planted, sentinel)
        CI.update_test_timings(timings, {"earlier": 7}, [self.junit])
        self.assertEqual(CI.load_test_timings(timings), {"earlier": 7, "passed": 0.7})
        self.assertEqual(sentinel.read_text(encoding="utf-8"), "outside sentinel")
        self.assertTrue(planted.is_symlink())
        self.assertFalse(timings.is_symlink())

    def test_failed_publication_preserves_history_and_removes_temporary_file(self):
        timings = self.directory / "times.json"
        original = '{"earlier": 7}\n'
        timings.write_text(original, encoding="utf-8")
        before = set(self.directory.iterdir())
        with mock.patch.object(Path, "replace", side_effect=OSError("publication failed")):
            with self.assertRaisesRegex(OSError, "publication failed"):
                CI.update_test_timings(timings, {"earlier": 7}, [self.junit])
        self.assertEqual(timings.read_text(encoding="utf-8"), original)
        self.assertEqual(set(self.directory.iterdir()), before)

    def test_cli_rejects_external_history_before_creating_reports(self):
        reports = self.directory / "unused reports"
        result = subprocess.run(
            [
                sys.executable,
                ROOT / ".github/scripts/ci.py",
                "test",
                "--backend",
                "windows" if CI.WINDOWS else "x11",
                "--cmake-dir",
                self.outside / "unused build",
                "--report-dir",
                reports,
                "--timings",
                self.outside / "missing.json",
            ],
            capture_output=True,
            text=True,
            encoding="utf-8",
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Test timings must be a file inside the checkout", result.stderr)
        self.assertFalse(reports.exists())


if __name__ == "__main__":
    unittest.main()
