"""Exercise split reference builds and per-host capture with real child processes."""

import hashlib
import importlib.util
import io
import json
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location(
    "native_original_reference", ROOT / "tests/reference_capture/native_original_reference.py"
)
REFERENCE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(REFERENCE)


class ReferenceBuildModes(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="wxnotepad reference 测试 ")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.build = self.root / "reference build"
        self.executable = self.build / "cmake/native_original_viewport.exe"
        self.receipt = self.build / "reference-build.json"
        self.output = self.root / "evidence/viewport.tsv"
        self.wrap = self.root / "evidence/word-wrap"
        self.archive = self.root / "original.tar"
        with tarfile.open(self.archive, "w") as archive:
            info = tarfile.TarInfo("pinned.txt")
            info.size = len(b"untouched source\n")
            archive.addfile(info, io.BytesIO(b"untouched source\n"))
        self.archive_hash = hashlib.sha256(self.archive.read_bytes()).hexdigest()
        (self.root / "patches").mkdir()
        (self.root / "patches/source.sha256").write_text(self.archive_hash + "\n", encoding="utf-8")
        self.control = self.root / "control.py"
        self.control.write_text(
            "import json,os,sys,time\nfrom pathlib import Path\n"
            "args=sys.argv[1:]\noutput=Path(args[-1])\n"
            "mode=output.name if args[0]=='--word-wrap' else 'viewport'\n"
            "entry={'args':args,'mode':mode,'compat':os.environ.get('__COMPAT_LAYER')}\n"
            "with (Path(__file__).parent.parent/'captures.jsonl').open('a',encoding='utf-8') as log:\n"
            "    log.write(json.dumps(entry)+'\\n')\n"
            "if os.environ.get('REFERENCE_FAILURE')==mode: raise SystemExit(9)\n"
            "if os.environ.get('REFERENCE_SLEEP')==mode: time.sleep(10)\n"
            "if mode=='viewport': output.write_text('viewport evidence\\n',encoding='utf-8')\n"
            "else:\n"
            "    output.mkdir(parents=True,exist_ok=True)\n"
            "    (output/'reference.tsv').write_text(mode,encoding='utf-8')\n",
            encoding="utf-8",
        )
        helper = self.root / ".github/scripts/ci.py"
        helper.parent.mkdir(parents=True)
        helper.write_text(
            "import sys\nfrom pathlib import Path\n"
            "ROOT=Path(__file__).resolve().parents[2]\n"
            "(ROOT/'compiler-imported').touch()\n"
            "def compiler_launcher_arguments(enabled):\n"
            "    return ['-DCMAKE_CXX_COMPILER_LAUNCHER=sccache'] if enabled else []\n"
            "def cmake_command(arguments):\n"
            "    return [sys.executable,str(ROOT/'compiler.py'),str(ROOT),*map(str,arguments)]\n",
            encoding="utf-8",
        )
        (self.root / "compiler.py").write_text(
            "import json,shutil,sys\nfrom pathlib import Path\n"
            "root=Path(sys.argv[1])\nargs=sys.argv[2:]\n"
            "configure='-S' in args\n"
            "build=Path(args[args.index('-B')+1] if configure else args[1])\n"
            "build.mkdir(parents=True,exist_ok=True)\n"
            "with (build.parent/'compiler-commands.jsonl').open('a',encoding='utf-8') as log:\n"
            "    log.write(json.dumps(args)+'\\n')\n"
            "if not configure:\n"
            "    target=args[args.index('--target')+1]\n"
            "    shutil.copyfile(root/'control.py',build/(target+'.exe'))\n",
            encoding="utf-8",
        )
        self.commands = []
        self.real_run = subprocess.run

    def expected_receipt(self):
        return {
            "schema_version": 1,
            "target": "native_original_viewport",
            "archive_sha256": self.archive_hash,
            "executable_sha256": hashlib.sha256(self.executable.read_bytes()).hexdigest(),
        }

    def ready_build(self):
        self.executable.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(self.control, self.executable)
        self.receipt.write_text(json.dumps(self.expected_receipt()), encoding="utf-8")

    def launch(self, command, **options):
        self.commands.append(([str(arg) for arg in command], options.copy()))
        if Path(command[0]) == self.executable:
            # The control fixture is a Python program; preserve the production
            # command's arguments while launching a real child on either host.
            command = [sys.executable, *command]
            if os.environ.get("REFERENCE_SLEEP"):
                options["timeout"] = 0.05
        return self.real_run(command, **options)

    def invoke(self, *arguments):
        with (
            mock.patch.object(REFERENCE, "ROOT", self.root),
            mock.patch.object(REFERENCE.sys, "platform", "win32"),
            mock.patch.object(REFERENCE.subprocess, "run", side_effect=self.launch),
        ):
            return REFERENCE.main(
                [
                    "--archive",
                    str(self.archive),
                    "--build-dir",
                    str(self.build),
                    "--output",
                    str(self.output),
                    "--word-wrap-output-dir",
                    str(self.wrap),
                    *arguments,
                ]
            )

    def records(self, name):
        return [json.loads(line) for line in (self.build / name).read_text(encoding="utf-8").splitlines()]

    def test_run_only_captures_this_host_without_extracting_or_loading_compiler_helpers(self):
        self.ready_build()
        with mock.patch.dict(os.environ, {"__COMPAT_LAYER": "fixture-layer"}):
            self.invoke("--run-only")
        self.assertFalse((self.build / "original-source").exists())
        self.assertFalse((self.root / "compiler-imported").exists())
        self.assertFalse((self.build / "compiler-commands.jsonl").exists())
        captures = self.records("captures.jsonl")
        self.assertEqual([item["mode"] for item in captures], ["viewport", "current", "dpi96"])
        self.assertEqual([item["compat"] for item in captures[:2]], ["fixture-layer", "fixture-layer"])
        # Windows canonicalizes recognized compatibility layers in the child environment.
        self.assertEqual(captures[2]["compat"].casefold(), "dpiunaware")
        self.assertEqual(self.commands[2][1]["env"]["__COMPAT_LAYER"], "DPIUNAWARE")
        self.assertEqual(captures[0]["args"], [str(self.output)])
        for item, variant in zip(captures[1:], ("current", "dpi96"), strict=True):
            self.assertEqual(item["args"], ["--word-wrap", str(self.root / "tests/data"), str(self.wrap / variant)])
        self.assertEqual([options["timeout"] for _, options in self.commands], [120, 90, 90])
        self.assertTrue(all(options["check"] for _, options in self.commands))
        self.assertEqual(self.output.read_text(encoding="utf-8"), "viewport evidence\n")

    def test_build_only_records_the_binary_and_pinned_archive_without_capturing(self):
        self.invoke("--build-only", "--compiler-cache")
        self.assertEqual(json.loads(self.receipt.read_text(encoding="utf-8")), self.expected_receipt())
        self.assertEqual((self.build / "original-source/pinned.txt").read_text(encoding="utf-8"), "untouched source\n")
        commands = self.records("compiler-commands.jsonl")
        self.assertEqual(len(commands), 2)
        self.assertIn("-DCMAKE_CXX_COMPILER_LAUNCHER=sccache", commands[0])
        self.assertIn("-DCMAKE_BUILD_TYPE=Release", commands[0])
        self.assertEqual(commands[1][-4:], ["--target", "native_original_viewport", "--parallel", "8"])
        self.assertFalse(self.output.exists())
        self.assertFalse((self.build / "captures.jsonl").exists())

    def test_default_mode_still_builds_then_captures(self):
        self.invoke()
        self.assertEqual(len(self.records("compiler-commands.jsonl")), 2)
        self.assertEqual([item["mode"] for item in self.records("captures.jsonl")], ["viewport", "current", "dpi96"])
        self.assertEqual(json.loads(self.receipt.read_text(encoding="utf-8")), self.expected_receipt())

    def test_default_manual_shell_controls_keep_their_target_and_evidence(self):
        output = self.root / "shell evidence"

        def helpers(upstream, build):
            self.assertEqual(upstream, self.root / ".ci/build/upstream")
            (build / "pinned-Helpers.json").write_text("{}\n", encoding="utf-8")
            helper = build / "pinned-open-folder.inc"
            helper.write_text("pinned helper\n", encoding="utf-8")
            return helper

        with (
            mock.patch.object(REFERENCE, "pinned_helpers", side_effect=helpers),
            mock.patch.object(REFERENCE, "open_target_controls", return_value=True) as controls,
            self.assertRaises(SystemExit) as result,
        ):
            self.invoke("--open-targets-output-dir", str(output))
        self.assertEqual(result.exception.code, 0)
        commands = self.records("compiler-commands.jsonl")
        self.assertIn(f"-DNOTEPAD4_OPEN_FOLDER={(self.build / 'pinned-open-folder.inc').as_posix()}", commands[0])
        self.assertIn("native_original_open_target", commands[1])
        controls.assert_called_once_with(self.build / "cmake/native_original_open_target.exe", output)
        self.assertEqual((output / "pinned-open-folder.inc").read_text(encoding="utf-8"), "pinned helper\n")
        self.assertEqual((output / "pinned-Helpers.json").read_text(encoding="utf-8"), "{}\n")
        self.assertFalse(self.receipt.exists())

    def test_run_only_rejects_missing_malformed_or_mismatched_receipts_and_binaries(self):
        for condition in ("missing", "malformed", "schema", "target", "archive", "binary", "missing-binary"):
            with self.subTest(condition=condition):
                self.ready_build()
                receipt = self.expected_receipt()
                if condition == "missing":
                    self.receipt.unlink()
                elif condition == "malformed":
                    self.receipt.write_text("{", encoding="utf-8")
                elif condition == "schema":
                    receipt["schema_version"] = 2
                elif condition == "target":
                    receipt["target"] = "native_original_open_target"
                elif condition == "archive":
                    receipt["archive_sha256"] = "0" * 64
                elif condition == "binary":
                    self.executable.write_bytes(b"changed binary")
                else:
                    self.executable.unlink()
                if condition in ("schema", "target", "archive"):
                    self.receipt.write_text(json.dumps(receipt), encoding="utf-8")
                with self.assertRaisesRegex(SystemExit, "Invalid original reference build"):
                    self.invoke("--run-only")
        self.assertEqual(self.commands, [])

    def test_changed_archive_fails_before_building_or_running(self):
        self.ready_build()
        self.archive.write_bytes(b"different archive")
        for mode in ("--build-only", "--run-only"):
            with self.subTest(mode=mode), self.assertRaisesRegex(SystemExit, "pinned source hash"):
                self.invoke(mode)
        self.assertEqual(self.commands, [])

    def test_run_only_preserves_nonzero_exit_and_stops_later_captures(self):
        self.ready_build()
        for mode, expected_count in (("viewport", 1), ("current", 2), ("dpi96", 3)):
            with self.subTest(mode=mode), mock.patch.dict(os.environ, {"REFERENCE_FAILURE": mode}):
                self.commands.clear()
                with self.assertRaises(subprocess.CalledProcessError) as failure:
                    self.invoke("--run-only")
                self.assertEqual(failure.exception.returncode, 9)
                self.assertEqual(len(self.commands), expected_count)

    def test_run_only_propagates_child_timeout_with_the_original_guard(self):
        self.ready_build()
        with mock.patch.dict(os.environ, {"REFERENCE_SLEEP": "viewport"}):
            with self.assertRaises(subprocess.TimeoutExpired):
                self.invoke("--run-only")
        self.assertEqual(len(self.commands), 1)
        self.assertEqual(self.commands[0][1]["timeout"], 120)

    def test_split_modes_are_exclusive_and_reject_manual_shell_controls(self):
        for arguments in (
            ("--build-only", "--run-only"),
            ("--build-only", "--open-targets-output-dir", str(self.root / "shell")),
            ("--run-only", "--open-targets-output-dir", str(self.root / "shell")),
        ):
            with self.subTest(arguments=arguments), self.assertRaises(SystemExit) as failure:
                self.invoke(*arguments)
            self.assertEqual(failure.exception.code, 2)
        self.assertEqual(self.commands, [])


if __name__ == "__main__":
    unittest.main()
