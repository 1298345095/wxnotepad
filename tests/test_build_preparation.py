"""Exercise pinned-source preparation against real Git archives and local config."""

import hashlib
import importlib.util
import os
import subprocess
import sys
import tempfile
import unittest
from functools import partial
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("core_build", ROOT / "tools/build.py")
BUILD = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(BUILD)
CI_SPEC = importlib.util.spec_from_file_location("preparation_ci", ROOT / ".github/scripts/ci.py")
CI = importlib.util.module_from_spec(CI_SPEC)
CI_SPEC.loader.exec_module(CI)


class PreparationTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="wxnotepad-prepare-test-")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.source = self.root / "source"
        self.source.mkdir()
        self.git("init")
        for key, value in [
            ("core.autocrlf", "false"),
            ("core.eol", "lf"),
            ("user.name", "Preparation fixture"),
            ("user.email", "fixture@example.invalid"),
        ]:
            self.git("config", key, value)
        (self.source / ".gitattributes").write_bytes(b"* text=auto\n")
        (self.source / "scintilla").mkdir()
        (self.source / "scintilla/fixture.txt").write_bytes(b"before\n")
        (self.source / "License.txt").write_bytes(b"Fixture license\n")
        self.git("add", ".")
        tree = self.git("write-tree").strip()
        self.revision = self.git("commit-tree", "--no-gpg-sign", tree, "-m", "Create preparation fixture").strip()
        self.reference = self.root / "reference.tar"
        self.git("archive", "--format=tar", f"--output={self.reference}", self.revision, "scintilla", "License.txt")
        patches = self.root / "patches"
        patches.mkdir()
        (patches / "source.sha256").write_text(
            hashlib.sha256(self.reference.read_bytes()).hexdigest() + "\n", encoding="utf-8"
        )
        (patches / "original-core.patch").write_text(
            "--- a/scintilla/fixture.txt\n+++ b/scintilla/fixture.txt\n@@ -1 +1 @@\n-before\n+after\n",
            encoding="utf-8",
            newline="\n",
        )
        self.enterContext(patch.object(BUILD, "ROOT", self.root))
        self.enterContext(patch.object(BUILD, "REVISION", self.revision))

    def git(self, *arguments):
        result = subprocess.run(["git", "-C", str(self.source), *arguments], capture_output=True, text=True, check=True)
        return result.stdout

    def test_local_line_ending_settings_preserve_verified_archive(self):
        cases = [("true", "lf"), ("false", "crlf"), ("input", "native")]
        for index, (autocrlf, eol) in enumerate(cases):
            with self.subTest(autocrlf=autocrlf, eol=eol):
                self.git("config", "core.autocrlf", autocrlf)
                self.git("config", "core.eol", eol)
                destination = self.root / f"build-{index}"
                destination.mkdir()
                staged = BUILD.prepare(destination, self.source, None)
                self.assertEqual((destination / "notepad4-source.tar").read_bytes(), self.reference.read_bytes())
                self.assertEqual((staged / "scintilla/fixture.txt").read_bytes(), b"after\n")
                self.assertEqual(self.git("config", "core.autocrlf").strip(), autocrlf)
                self.assertEqual(self.git("config", "core.eol").strip(), eol)

    def test_corrupt_supplied_archive_is_rejected(self):
        corrupt = self.root / "corrupt.tar"
        corrupt.write_bytes(self.reference.read_bytes() + b"corrupted")
        with self.assertRaisesRegex(RuntimeError, "SHA-256 does not match"):
            BUILD.prepare(self.root / "bad-build", None, corrupt)

    def test_interrupted_stamp_is_rebuilt_from_verified_archive(self):
        staged = BUILD.prepare(self.root, None, self.reference)
        stamp = staged / "wxnotepad-source.json"
        expected = stamp.read_bytes()
        for broken in (b'{"revision":', b"\xff"):
            with self.subTest(broken=broken):
                stamp.write_bytes(broken)
                (staged / "scintilla/fixture.txt").write_bytes(b"incomplete\n")
                self.assertEqual(BUILD.prepare(self.root, None, self.reference), staged)
                self.assertEqual(stamp.read_bytes(), expected)
                self.assertEqual((staged / "scintilla/fixture.txt").read_bytes(), b"after\n")

    def test_incomplete_prepared_tree_is_rebuilt_despite_matching_stamp(self):
        staged = BUILD.prepare(self.root, None, self.reference)
        for name in ("License.txt", "scintilla/fixture.txt"):
            with self.subTest(name=name):
                target = staged / name
                expected = target.read_bytes()
                target.unlink()
                self.assertEqual(BUILD.prepare(self.root, None, self.reference), staged)
                self.assertTrue(target.is_file(), name)
                self.assertEqual(target.read_bytes(), expected)

    def test_stale_or_extra_sources_do_not_survive_a_cache_hit(self):
        staged = BUILD.prepare(self.root, None, self.reference)
        patched = staged / "scintilla/fixture.txt"
        patched.write_bytes(b"stale\n")
        BUILD.prepare(self.root, None, self.reference)
        self.assertEqual(patched.read_bytes(), b"after\n")
        extra = staged / "scintilla/obsolete.cxx"
        extra.write_bytes(b"int obsolete;\n")
        BUILD.prepare(self.root, None, self.reference)
        self.assertFalse(extra.exists())

    def test_patch_conflict_preserves_last_prepared_core(self):
        staged = BUILD.prepare(self.root, None, self.reference)
        stamp = staged / "wxnotepad-source.json"
        expected = stamp.read_bytes()
        patch_path = self.root / "patches/original-core.patch"
        original = patch_path.read_bytes()
        patch_path.write_bytes(original.replace(b"-before", b"-obsolete"))
        with self.assertRaises(subprocess.CalledProcessError):
            BUILD.prepare(self.root, None, self.reference)
        self.assertEqual((staged / "scintilla/fixture.txt").read_bytes(), b"after\n")
        self.assertEqual(stamp.read_bytes(), expected)
        patch_path.write_bytes(original.replace(b"+after", b"+updated"))
        self.assertEqual(BUILD.prepare(self.root, None, self.reference), staged)
        self.assertEqual((staged / "scintilla/fixture.txt").read_bytes(), b"updated\n")

    def test_failed_publish_restores_previous_core(self):
        staged = BUILD.prepare(self.root, None, self.reference)
        patch_path = self.root / "patches/original-core.patch"
        patch_path.write_bytes(patch_path.read_bytes().replace(b"+after", b"+updated"))
        rename = Path.rename
        refused = False

        def refuse_once(source, destination):
            nonlocal refused
            if destination == staged and not refused:
                refused = True
                raise PermissionError("busy directory")
            return rename(source, destination)

        with patch.object(Path, "rename", refuse_once), self.assertRaisesRegex(PermissionError, "busy directory"):
            BUILD.prepare(self.root, None, self.reference)
        self.assertEqual((staged / "scintilla/fixture.txt").read_bytes(), b"after\n")
        self.assertEqual(BUILD.prepare(self.root, None, self.reference), staged)
        self.assertEqual((staged / "scintilla/fixture.txt").read_bytes(), b"updated\n")

    def test_removed_patch_rebuilds_ninja_lexer_and_unchanged_stamp_stays_incremental(self):
        # A removed catalogue restriction must restore the enabled original
        # engine in the executable, even though Git's archive timestamp is old.
        lexer = self.source / "scintilla/LexerModule.cxx"
        lexer.write_bytes(b"int EnabledLexer() { return 61; }\n")
        self.git("add", ".")
        tree = self.git("write-tree").strip()
        revision = self.git("commit-tree", "--no-gpg-sign", tree, "-m", "Add original lexer catalogue").strip()
        self.git("archive", "--format=tar", f"--output={self.reference}", revision, "scintilla", "License.txt")
        self.enterContext(patch.object(BUILD, "REVISION", revision))
        (self.root / "patches/source.sha256").write_text(
            hashlib.sha256(self.reference.read_bytes()).hexdigest() + "\n", encoding="utf-8"
        )
        patch_path = self.root / "patches/original-core.patch"
        retained_patch = patch_path.read_text(encoding="utf-8")
        patch_path.write_text(
            retained_patch + "--- a/scintilla/LexerModule.cxx\n+++ b/scintilla/LexerModule.cxx\n@@ -1 +1 @@\n"
            "-int EnabledLexer() { return 61; }\n+int EnabledLexer() { return 1; }\n",
            encoding="utf-8",
            newline="\n",
        )
        destination = self.root / "incremental preparation"
        destination.mkdir()
        staged = BUILD.prepare(destination, self.source, None)
        driver = self.root / "native driver"
        driver.mkdir()
        (driver / "main.cpp").write_text(
            "int EnabledLexer();\nint main() { return EnabledLexer(); }\n", encoding="utf-8"
        )
        (driver / "CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.25)\nproject(PreparedLexer LANGUAGES CXX)\n"
            f'add_executable(lexer_probe main.cpp "{staged.as_posix()}/scintilla/LexerModule.cxx")\n',
            encoding="utf-8",
        )
        build = self.root / "native build"

        def cmake(*arguments):
            result = subprocess.run(CI.cmake_command(arguments), capture_output=True, text=True, encoding="utf-8")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

        cmake("-S", driver, "-B", build, "-G", "Ninja")
        cmake("--build", build)
        executable = build / ("lexer_probe.exe" if sys.platform == "win32" else "lexer_probe")
        self.assertEqual(subprocess.run([executable]).returncode, 1)
        patch_path.write_text(retained_patch, encoding="utf-8", newline="\n")
        BUILD.prepare(destination, self.source, None)
        self.assertEqual((staged / "scintilla/LexerModule.cxx").read_bytes(), lexer.read_bytes())
        cmake("--build", build)
        self.assertEqual(subprocess.run([executable]).returncode, 61)
        previous_source_time = (staged / "scintilla/LexerModule.cxx").stat().st_mtime_ns
        previous_binary_time = executable.stat().st_mtime_ns
        BUILD.prepare(destination, self.source, None)
        cmake("--build", build)
        self.assertEqual((staged / "scintilla/LexerModule.cxx").stat().st_mtime_ns, previous_source_time)
        self.assertEqual(executable.stat().st_mtime_ns, previous_binary_time)

    def test_process_line_ending_settings_preserve_patched_source(self):
        for index, (autocrlf, eol) in enumerate([("true", "lf"), ("false", "crlf")]):
            # Keep the config local to Git. Clearing process-wide environment
            # variables on Windows can leave a partial config for the next test.
            env = {
                **os.environ,
                "GIT_CONFIG_COUNT": "2",
                "GIT_CONFIG_KEY_0": "core.autocrlf",
                "GIT_CONFIG_VALUE_0": autocrlf,
                "GIT_CONFIG_KEY_1": "core.eol",
                "GIT_CONFIG_VALUE_1": eol,
            }
            with (
                self.subTest(autocrlf=autocrlf, eol=eol),
                patch.object(subprocess, "run", partial(subprocess.run, env=env)),
            ):
                destination = self.root / f"global-build-{index}"
                destination.mkdir()
                staged = BUILD.prepare(destination, self.source, None)
                self.assertEqual((staged / "scintilla/fixture.txt").read_bytes(), b"after\n")


if __name__ == "__main__":
    unittest.main()
