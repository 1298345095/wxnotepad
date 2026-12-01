"""Exercise Windows runtime transfer with real Git, nested CTest and file checks."""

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
SPEC = importlib.util.spec_from_file_location("windows_test_bundle", ROOT / ".github/scripts/windows_test_bundle.py")
BUNDLE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(BUNDLE)


@unittest.skipUnless(shutil.which("cmake") and shutil.which("ctest"), "Requires real CMake and CTest")
class WindowsTestBundle(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="wxnotepad runtime bundle ")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        subprocess.run(["git", "init", "-q", self.root], check=True, capture_output=True)
        subprocess.run(
            [
                "git",
                "-c",
                "user.name=Fixture",
                "-c",
                "user.email=fixture@example.invalid",
                "commit",
                "--allow-empty",
                "-qm",
                "fixture",
            ],
            cwd=self.root,
            check=True,
            capture_output=True,
        )
        self.write(
            "po/languages.json",
            json.dumps(
                {"source_language": "en", "domain": "wxnotepad", "languages": [{"code": "en"}, {"code": "zh_CN"}]}
            ),
        )
        python = Path(sys.executable).as_posix()
        marker = (self.root / "observed").as_posix()
        self.write(
            "CMakeLists.txt",
            "cmake_minimum_required(VERSION 3.25)\nproject(RuntimeProbe NONE)\nenable_testing()\n"
            f'add_test(NAME native_diagnostic_probe COMMAND "{python}" "${{CMAKE_BINARY_DIR}}/wxnotepad.exe" "{marker}")\n'
            f'add_test(NAME original_open_targets COMMAND "{python}" "${{CMAKE_BINARY_DIR}}/open_targets.exe" "{marker}")\n'
            'add_subdirectory("nested tests")\n',
        )
        self.write(
            "nested tests/CMakeLists.txt",
            f'add_test(NAME nested_runtime COMMAND "{python}" "${{CMAKE_CURRENT_BINARY_DIR}}/probe.exe" "{marker}-nested")\n'
            'set_tests_properties(nested_runtime PROPERTIES ENVIRONMENT "OWNED_RUNTIME=restored" TIMEOUT 10)\n',
        )
        for tree in BUNDLE.TREES:
            subprocess.run(
                [
                    "cmake",
                    "-S",
                    self.root,
                    "-B",
                    self.root / tree,
                    f"-DPython3_EXECUTABLE={sys.executable}",
                    f"-DVCPKG_INSTALLED_DIR={self.root / '.ci/vcpkg/installed'}",
                ],
                check=True,
                capture_output=True,
                text=True,
                encoding="utf-8",
            )
            for name in ("wxnotepad", "editing_keys", "close_smoke", "open_targets"):
                self.write(
                    f"{tree}/{name}.exe",
                    'from pathlib import Path\nimport sys\nPath(sys.argv[1]).write_text("executed")\n',
                )
            self.write(
                f"{tree}/nested tests/probe.exe",
                'from pathlib import Path\nimport os,sys\nassert os.environ["OWNED_RUNTIME"] == "restored"\nassert Path.cwd().name == "nested tests"\nPath(sys.argv[1]).write_text("nested")\n',
            )
            self.write(f"{tree}/wxnotepad.pdb", "matching symbols")
            for domain in ("wxnotepad", "wxstd"):
                self.write(f"{tree}/locale/zh_CN/LC_MESSAGES/{domain}.mo", "catalog bytes")
            self.write(f"{tree}/discard.obj", "unneeded object")
            self.write(f"{tree}/discard.lib", "unneeded static library")
        self.write(".ci/build/cmake/CMakeFiles/CMakeConfigureLog.yaml", "events: []\n")
        self.write(".ci/build/cmake/compile_commands.json", "[]\n")
        self.write(".ci/build/original-core/wxnotepad-source.json", '{"revision":"fixture"}\n')
        self.write(".ci/build/notepad4-source.tar", "pinned original archive")
        self.write(".ci/original-reference/cmake/native_original_viewport.exe", "built original control")
        self.write(".ci/original-reference/reference-build.json", '{"schema_version":1}\n')
        for name in ("msgfmt.exe", "msgattrib.exe", "libintl.dll"):
            self.write(f"{BUNDLE.TRIPLET}/tools/gettext/bin/{name}", "gettext runtime")
        self.write(f"{BUNDLE.TRIPLET}/share/wxwidgets/copyright", "wxWidgets license")
        self.archive = self.root / ".ci/transport/windows-tests.tar.gz"

    def write(self, name, contents):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(contents, encoding="utf-8")

    def package(self):
        with mock.patch("sys.stdout", new=io.StringIO()):
            BUNDLE.pack(self.root, self.archive)

    def clear_runtime(self):
        for name in ("build", "vcpkg", "original-reference"):
            shutil.rmtree(self.root / ".ci" / name)

    def rewrite_archive(self, edit):
        with tarfile.open(self.archive, "r:gz") as source:
            entries = [(member, source.extractfile(member).read()) for member in source.getmembers()]
        edit(entries)
        with tarfile.open(self.archive, "w:gz") as target:
            for member, contents in entries:
                member.size = len(contents)
                target.addfile(member, io.BytesIO(contents))

    def assert_rejected_archive_source(self, source):
        with (
            mock.patch.object(BUNDLE.tarfile, "open", wraps=tarfile.open) as open_archive,
            mock.patch("sys.stdout", new=io.StringIO()),
        ):
            with self.assertRaises(ValueError):
                BUNDLE.restore(self.root, source)
        open_archive.assert_not_called()
        for name in ("build", "vcpkg", "original-reference", "reports"):
            self.assertFalse((self.root / ".ci" / name).exists())

    def test_roundtrip_executes_nested_registered_tests_and_restores_gettext(self):
        self.package()
        with tarfile.open(self.archive) as archive:
            names = archive.getnames()
            self.assertIn(".ci/build/cmake/nested tests/CTestTestfile.cmake", names)
            self.assertFalse(any(name.endswith((".obj", ".lib", "build.ninja")) for name in names))
        self.clear_runtime()
        environment = self.root / "github-env"
        with mock.patch.dict(os.environ, {"GITHUB_ENV": str(environment)}), mock.patch("sys.stdout", new=io.StringIO()):
            BUNDLE.restore(self.root, self.archive)
        result = subprocess.run(
            [
                "ctest",
                "--test-dir",
                self.root / BUNDLE.TREES[0],
                "-C",
                "Release",
                "--output-on-failure",
                "--no-tests=error",
            ],
            capture_output=True,
            text=True,
            encoding="utf-8",
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual((self.root / "observed-nested").read_text(), "nested")
        self.assertIn("WXNOTEPAD_GETTEXT_BIN=", environment.read_text())
        summary = json.loads((self.root / ".ci/reports/windows-test-bundle.json").read_text())
        self.assertEqual((summary["ordinary_tests"], summary["diagnostic_tests"]), (3, 2))
        self.assertGreater(summary["archive_bytes"], 0)
        manifest = json.loads((self.root / summary["manifest"]).read_text())
        self.assertEqual(manifest["files"], BUNDLE.runtime_files(self.root))
        self.assertEqual(manifest["tests"], BUNDLE.selections(self.root))

    def test_restore_rejects_archives_outside_ci_before_reading_or_writing(self):
        self.package()
        with tempfile.TemporaryDirectory(prefix="wxnotepad external runtime ") as folder:
            outside = Path(folder).resolve() / self.archive.name
            checkout_archive = self.root / self.archive.name
            contents = self.archive.read_bytes()
            outside.write_bytes(contents)
            checkout_archive.write_bytes(contents)
            self.clear_runtime()
            shutil.rmtree(self.root / ".ci/reports")
            for source in (
                outside,
                checkout_archive,
                self.root / ".ci" / ".." / checkout_archive.name,
                self.archive.parent / os.path.relpath(outside, self.archive.parent),
            ):
                with self.subTest(source=source):
                    self.assert_rejected_archive_source(source)
            self.assertEqual(outside.read_bytes(), contents)
            self.assertEqual(checkout_archive.read_bytes(), contents)

    def test_restore_rejects_symlink_escape_before_reading_or_writing(self):
        self.package()
        with tempfile.TemporaryDirectory(prefix="wxnotepad linked runtime ") as folder:
            outside = Path(folder).resolve() / self.archive.name
            contents = self.archive.read_bytes()
            outside.write_bytes(contents)
            linked_file = self.archive.with_name("linked-runtime.tar.gz")
            linked_directory = self.archive.parent / "linked-runtime"
            try:
                linked_file.symlink_to(outside)
                linked_directory.symlink_to(outside.parent, target_is_directory=True)
            except OSError as error:
                if getattr(error, "winerror", None) == 1314:
                    self.skipTest("Creating symlinks requires Windows privileges")
                raise
            self.clear_runtime()
            shutil.rmtree(self.root / ".ci/reports")
            for source in (linked_file, linked_directory / outside.name):
                with self.subTest(source=source):
                    self.assert_rejected_archive_source(source)
            self.assertEqual(outside.read_bytes(), contents)

    def test_missing_gettext_or_nested_executable_prevents_pack(self):
        paths = (f"{BUNDLE.TRIPLET}/tools/gettext/bin/msgfmt.exe", f"{BUNDLE.TREES[0]}/nested tests/probe.exe")
        for name in paths:
            with self.subTest(name=name):
                path = self.root / name
                contents = path.read_bytes()
                path.unlink()
                with self.assertRaisesRegex(ValueError, "Missing"):
                    self.package()
                path.write_bytes(contents)

    def test_changed_checkout_or_python_identity_is_rejected(self):
        for key in ("root", "commit", "python_executable", "python_version", "platform"):
            with self.subTest(key=key):
                self.package()

                def edit(entries):
                    for index, (member, contents) in enumerate(entries):
                        if member.name == BUNDLE.MANIFEST:
                            manifest = json.loads(contents)
                            manifest["identity"][key] = "different"
                            entries[index] = (member, json.dumps(manifest).encode())

                self.rewrite_archive(edit)
                with self.assertRaisesRegex(ValueError, f"{key} mismatch"):
                    BUNDLE.restore(self.root, self.archive)

    def test_corruption_is_rejected_before_replacing_runtime_files(self):
        self.package()
        target = self.root / f"{BUNDLE.TREES[0]}/wxnotepad.exe"
        original = target.read_bytes()

        def edit(entries):
            for index, (member, contents) in enumerate(entries):
                if member.name.endswith("/wxnotepad.exe"):
                    entries[index] = (member, b"x" * len(contents))
                    break

        self.rewrite_archive(edit)
        with self.assertRaisesRegex(ValueError, "checksum mismatch"):
            BUNDLE.restore(self.root, self.archive)
        self.assertEqual(target.read_bytes(), original)

    def test_traversal_and_symlink_members_are_rejected(self):
        for name, kind in (
            ("../escape", tarfile.REGTYPE),
            (".ci/../../escape", tarfile.REGTYPE),
            (".ci/shortcut", tarfile.SYMTYPE),
        ):
            with self.subTest(name=name):
                self.package()

                def edit(entries):
                    member = tarfile.TarInfo(name)
                    member.type = kind
                    member.linkname = "../../outside" if kind == tarfile.SYMTYPE else ""
                    entries.append((member, b""))

                self.rewrite_archive(edit)
                with self.assertRaisesRegex(ValueError, "Invalid runtime path|non-regular member"):
                    BUNDLE.restore(self.root, self.archive)

    def test_wrong_cmake_root_is_rejected(self):
        cache = self.root / BUNDLE.TREES[0] / "CMakeCache.txt"
        with cache.open("a", encoding="utf-8") as stream:
            stream.write("\nCMAKE_HOME_DIRECTORY:INTERNAL=/different/checkout\n")
        with self.assertRaisesRegex(ValueError, "CMake path mismatch"):
            self.package()

    def test_missing_duplicate_members_and_changed_test_selection_are_rejected(self):
        for change, message in (
            ("missing", "members differ"),
            ("duplicate", "unique members"),
            ("selection", "CTest selections differ"),
        ):
            with self.subTest(change=change):
                self.package()

                def edit(entries):
                    if change == "missing":
                        entries.pop(0)
                    elif change == "duplicate":
                        entries.append(entries[0])
                    else:
                        for index, (member, contents) in enumerate(entries):
                            if member.name == BUNDLE.MANIFEST:
                                manifest = json.loads(contents)
                                manifest["tests"]["ordinary"].remove("nested_runtime")
                                entries[index] = (member, json.dumps(manifest).encode())

                self.rewrite_archive(edit)
                with self.assertRaisesRegex(ValueError, message):
                    BUNDLE.restore(self.root, self.archive)


if __name__ == "__main__":
    unittest.main()
