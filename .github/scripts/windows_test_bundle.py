"""Transfer the built Windows test runtime between jobs in the same workflow."""

import argparse
import hashlib
import io
import json
import os
import shutil
import stat
import subprocess
import sys
import tarfile
import tempfile
import time
from pathlib import Path, PurePosixPath

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from tools.common.cmake_cache import read_cmake_cache  # noqa: E402 -- Initialize the repository root path first.

MANIFEST = ".ci/windows-test-runtime.json"
TRIPLET = ".ci/vcpkg/installed/x64-windows-ci"
DIAGNOSTIC_TESTS = "(^native_diagnostic_|^original_open_targets$)"
TREES = (".ci/build/cmake", ".ci/build/diagnostic-cmake")


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def checked_path(root, name):
    parts = PurePosixPath(name).parts
    if not parts or parts[0] != ".ci" or any(part in (".", "..") for part in parts) or ":" in name or "\\" in name:
        raise ValueError(f"Invalid runtime path: {name!r}")
    if PurePosixPath(name).as_posix() != name:
        raise ValueError(f"Non-canonical runtime path: {name!r}")
    path = root
    for part in parts:
        path /= part
        if path.is_symlink():
            raise ValueError(f"Runtime path must not traverse a symlink: {name}")
    if not path.resolve().is_relative_to(root):
        raise ValueError(f"Runtime path escapes the checkout: {name}")
    return path


def identity(root):
    return {
        "commit": subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=root, text=True).strip(),
        "root": str(root),
        "platform": sys.platform,
        "python_executable": str(Path(sys.executable).resolve()),
        "python_version": sys.version,
    }


def test_names(root, tree, expression=None):
    directory = root / tree
    command = ["ctest", "--test-dir", str(directory), "-C", "Release", "--show-only=json-v1"]
    if expression:
        command += ["-R", expression]
    listing = subprocess.run(command, check=True, capture_output=True, text=True, encoding="utf-8")
    tests = json.loads(listing.stdout)["tests"]
    names = [item["name"] for item in tests]
    if not names or len(names) != len(set(names)):
        raise ValueError(f"Expected a nonempty, unique CTest selection in {tree}")
    for item in tests:
        command = item.get("command", [])
        if not command or not (Path(command[0]).is_file() or shutil.which(command[0])):
            raise ValueError(f"Missing executable for registered test {item['name']!r} in {tree}")
        for argument in command:
            path = Path(argument)
            if path.suffix.lower() == ".exe" and path.is_relative_to(root / ".ci/build") and not path.is_file():
                raise ValueError(f"Missing runtime executable for {item['name']!r}: {path}")
    return names


def selections(root):
    return {
        "ordinary": test_names(root, TREES[0]),
        "diagnostic": test_names(root, TREES[1], DIAGNOSTIC_TESTS),
    }


def runtime_tree_files(root, tree, languages):
    required = []
    cache = read_cmake_cache(root / tree)
    for key, expected in {
        "CMAKE_HOME_DIRECTORY": root,
        "CMAKE_CACHEFILE_DIR": root / tree,
        "VCPKG_INSTALLED_DIR": root / ".ci/vcpkg/installed",
        "Python3_EXECUTABLE": Path(sys.executable),
    }.items():
        if key not in cache or Path(cache[key]).resolve() != expected.resolve():
            raise ValueError(f"Runtime CMake path mismatch for {tree}: {key}")
    for language in languages["languages"]:
        if language["code"] != languages["source_language"]:
            required += [
                f"{tree}/locale/{language['code']}/LC_MESSAGES/{domain}.mo" for domain in (languages["domain"], "wxstd")
            ]
    return required


def runtime_files(root):
    required = [
        ".ci/build/original-core/wxnotepad-source.json",
        ".ci/build/notepad4-source.tar",
        ".ci/original-reference/reference-build.json",
        ".ci/original-reference/cmake/native_original_viewport.exe",
        f"{TRIPLET}/share/wxwidgets/copyright",
        f"{TRIPLET}/tools/gettext/bin/msgfmt.exe",
        f"{TRIPLET}/tools/gettext/bin/msgattrib.exe",
        ".ci/build/cmake/CMakeFiles/CMakeConfigureLog.yaml",
        ".ci/build/cmake/compile_commands.json",
    ]
    languages = json.loads((root / "po/languages.json").read_text(encoding="utf-8"))
    for tree in TREES:
        required += [f"{tree}/CMakeCache.txt", f"{tree}/CTestTestfile.cmake", f"{tree}/wxnotepad.exe"]
        required += runtime_tree_files(root, tree, languages)
    required += [f"{TREES[1]}/{name}.exe" for name in ("editing_keys", "close_smoke", "open_targets")]
    files = {checked_path(root, name) for name in required}
    for path in files:
        if not path.is_file():
            raise ValueError(f"Missing required runtime file: {path.relative_to(root)}")
    for tree in TREES:
        for path in (root / tree).rglob("*"):
            if path.suffix.lower() in (".exe", ".dll", ".pdb") or path.name == "CTestTestfile.cmake":
                files.add(path)
        files.update(path for path in (root / tree / "locale").rglob("*") if path.is_file())
    files.update(path for path in (root / TRIPLET / "tools/gettext").rglob("*") if path.is_file())
    files.update((root / TRIPLET / "share").glob("*/copyright"))
    reference_symbols = root / ".ci/original-reference/cmake/native_original_viewport.pdb"
    if reference_symbols.exists():
        files.add(reference_symbols)
    result = {}
    for path in sorted(files):
        name = path.relative_to(root).as_posix()
        checked_path(root, name)
        if not path.is_file():
            raise ValueError(f"Runtime member must be a regular file: {name}")
        result[name] = {"sha256": digest(path), "size": path.stat().st_size, "mode": stat.S_IMODE(path.stat().st_mode)}
    return result


def report(root, action, archive, started, manifest):
    output = checked_path(root, ".ci/reports/windows-test-bundle.json")
    output.parent.mkdir(parents=True, exist_ok=True)
    manifest_output = checked_path(root, ".ci/reports/windows-test-runtime.json")
    manifest_output.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    result = {
        "action": action,
        "archive": str(archive),
        "archive_bytes": archive.stat().st_size,
        "runtime_bytes": sum(item["size"] for item in manifest["files"].values()),
        "file_count": len(manifest["files"]),
        "ordinary_tests": len(manifest["tests"]["ordinary"]),
        "diagnostic_tests": len(manifest["tests"]["diagnostic"]),
        "identity": manifest["identity"],
        "manifest": manifest_output.relative_to(root).as_posix(),
        "seconds": round(time.monotonic() - started, 3),
    }
    output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result, indent=2), flush=True)


def pack(root, output):
    root = root.resolve()
    started = time.monotonic()
    output = checked_path(root, output.resolve().relative_to(root).as_posix())
    manifest = {
        "schema_version": 1,
        "identity": identity(root),
        "tests": selections(root),
        "files": runtime_files(root),
    }
    output.parent.mkdir(parents=True, exist_ok=True)
    pending = output.with_name(output.name + ".tmp")
    try:
        with tarfile.open(pending, "w:gz", compresslevel=1, dereference=True) as archive:
            for name in manifest["files"]:
                archive.add(root / name, arcname=name, recursive=False)
            contents = (json.dumps(manifest, indent=2) + "\n").encode("utf-8")
            member = tarfile.TarInfo(MANIFEST)
            member.size = len(contents)
            member.mode = 0o644
            archive.addfile(member, io.BytesIO(contents))
        pending.replace(output)
    finally:
        pending.unlink(missing_ok=True)
    report(root, "pack", output, started, manifest)


def checked_runtime_manifest(archive, root):
    members = archive.getmembers()
    names = [member.name for member in members]
    if len(names) != len(set(names)) or MANIFEST not in names:
        raise ValueError("Runtime archive must contain unique members and its manifest")
    for member in members:
        checked_path(root, member.name)
        if not member.isfile():
            raise ValueError(f"Runtime archive contains a non-regular member: {member.name}")
    manifest_member = archive.getmember(MANIFEST)
    if manifest_member.size > 4 * 1024 * 1024:
        raise ValueError("Runtime manifest is unexpectedly large")
    manifest = json.load(archive.extractfile(manifest_member))
    if not isinstance(manifest, dict) or manifest.get("schema_version") != 1:
        raise ValueError("Unsupported runtime manifest version")
    recorded_identity = manifest.get("identity")
    if not isinstance(recorded_identity, dict):
        raise ValueError("Runtime manifest has no identity")
    current = identity(root)
    for key, value in current.items():
        if recorded_identity.get(key) != value:
            raise ValueError(f"Runtime {key} mismatch: archive={recorded_identity.get(key)!r}, current={value!r}")
    files = manifest.get("files", {})
    if not isinstance(files, dict) or not files or set(names) != {*files, MANIFEST}:
        raise ValueError("Runtime archive members differ from its manifest")
    return manifest, files


def restore(root, source):
    root = root.resolve()
    started = time.monotonic()
    source = checked_path(root, source.resolve().relative_to(root).as_posix())
    checked_path(root, ".ci/reports/windows-test-bundle.json").parent.mkdir(parents=True, exist_ok=True)
    with tarfile.open(source, "r:gz") as archive:
        manifest, files = checked_runtime_manifest(archive, root)
        with tempfile.TemporaryDirectory(prefix="windows-runtime-", dir=root / ".ci") as staging:
            staging = Path(staging)
            for name, record in files.items():
                member = archive.getmember(name)
                if not isinstance(record, dict) or record.get("size") != member.size:
                    raise ValueError(f"Runtime size mismatch: {name}")
                target = staging / name
                target.parent.mkdir(parents=True, exist_ok=True)
                with archive.extractfile(member) as incoming, target.open("wb") as output:
                    shutil.copyfileobj(incoming, output)
                if digest(target) != record.get("sha256"):
                    raise ValueError(f"Runtime checksum mismatch: {name}")
                target.chmod(member.mode & 0o777)
            for name in files:
                target = checked_path(root, name)
                target.parent.mkdir(parents=True, exist_ok=True)
                (staging / name).replace(target)
    actual_files = runtime_files(root)
    if actual_files != files:
        raise ValueError("Restored runtime differs from its manifest")
    if selections(root) != manifest.get("tests"):
        raise ValueError("Restored CTest selections differ from the producer")
    if "GITHUB_ENV" in os.environ:
        with open(os.environ["GITHUB_ENV"], "a", encoding="utf-8") as output:
            output.write(f"WXNOTEPAD_GETTEXT_BIN={root / TRIPLET / 'tools/gettext/bin'}\n")
    report(root, "restore", source, started, manifest)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    creation = commands.add_parser("pack")
    creation.add_argument("--output", type=Path, default=ROOT / ".ci/transport/windows-tests.tar.gz")
    extraction = commands.add_parser("restore")
    extraction.add_argument("--archive", type=Path, default=ROOT / ".ci/transport/windows-tests.tar.gz")
    arguments = parser.parse_args()
    try:
        if arguments.command == "pack":
            pack(ROOT, arguments.output)
        else:
            restore(ROOT, arguments.archive)
    except (OSError, ValueError, KeyError, tarfile.TarError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"Windows test runtime: {error}\n")


if __name__ == "__main__":
    main()
