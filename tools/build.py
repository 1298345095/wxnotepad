"""Prepare the pinned original core, build wxnotepad, and optionally run CTest."""

import argparse
import ctypes
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

REVISION = "89b8b36e0ee2c23f73be922315f17261ccfbbe1a"
UPSTREAM = "https://github.com/zufuliu/notepad4.git"
ROOT = Path(__file__).resolve().parents[1]
LF_GIT = ("git", "-c", "core.autocrlf=false", "-c", "core.eol=lf")
SOURCE_STAMP = "wxnotepad-source.json"


def run(command, **kwargs):
    subprocess.run([str(item) for item in command], check=True, **kwargs)


def source_stamp(directory, record):
    # CMake globs some sources, so a missing or stray file can silently
    # change a build even when the archive and patch have not changed.
    digest = hashlib.sha256()
    files = (path for path in directory.rglob("*") if path.is_file() and path != directory / SOURCE_STAMP)
    for path in sorted(files, key=lambda item: item.relative_to(directory).as_posix()):
        digest.update(path.relative_to(directory).as_posix().encode("utf-8") + b"\0")
        digest.update(hashlib.sha256(path.read_bytes()).digest())
    stamp = {**record, "prepared_sha256": digest.hexdigest()}
    return (json.dumps(stamp, indent=2) + "\n").encode("utf-8")


def prepare(build, source, archive):
    patch = ROOT / "patches/original-core.patch"
    if not archive:
        if not source:
            source = build / "upstream"
            if not (source / ".git").exists():
                run(["git", "init", source])
                run(["git", "-C", source, "remote", "add", "origin", UPSTREAM])
            run(["git", "-C", source, "fetch", "--depth=1", "origin", REVISION])
        revision = subprocess.check_output(
            ["git", "-C", str(source), "rev-parse", f"{REVISION}^{{commit}}"], text=True
        ).strip()
        if revision != REVISION:
            raise RuntimeError("Original core revision does not match the pinned commit")
        archive = build / "notepad4-source.tar"
        # Hosted Windows Git enables autocrlf; archive conversion must not change
        # the bytes covered by the pinned source hash. Keep overrides per command.
        run(
            [
                *LF_GIT,
                "-C",
                source,
                "archive",
                "--format=tar",
                f"--output={archive}",
                REVISION,
                "scintilla",
                "License.txt",
            ]
        )
    # A supplied archive must be the exact git archive of the pinned paths.
    archive_digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    expected = (ROOT / "patches/source.sha256").read_text(encoding="utf-8").strip()
    if archive_digest != expected:
        raise RuntimeError(
            f"Original source archive SHA-256 does not match the pinned source: "
            f"expected {expected}, got {archive_digest}"
        )
    record = {
        "revision": REVISION,
        "archive_sha256": archive_digest,
        "patch_sha256": hashlib.sha256(patch.read_bytes()).hexdigest(),
        "preparation_sha256": hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
    }
    staged = build / "original-core"
    stamp = staged / SOURCE_STAMP
    if stamp.is_file() and stamp.read_bytes() == source_stamp(staged, record):
        return staged

    # Keep the last usable tree in place until the new patch has applied.
    work = Path(tempfile.mkdtemp(dir=build, prefix=".core-"))
    candidate = work / "new"
    previous = work / "old"
    try:
        candidate.mkdir()
        extract_and_patch(archive, patch, candidate)
        (candidate / stamp.name).write_bytes(source_stamp(candidate, record))
        if staged.exists():
            staged.rename(previous)
        try:
            candidate.rename(staged)
        except OSError:
            if previous.exists():
                previous.rename(staged)
            raise
        if previous.exists():
            shutil.rmtree(previous)
    finally:
        # If even rollback failed, leave the old tree available for recovery.
        if not previous.exists():
            shutil.rmtree(work)
    return staged


def extract_and_patch(archive, patch, staged):
    with tarfile.open(archive) as bundle:
        # This tree replaces the previous prepared sources. Restoring Git's
        # old archive times can hide changed bytes from Ninja when a patch is
        # removed, leaving a stale object linked into the new application.
        bundle.extractall(staged, filter=lambda member, path: tarfile.data_filter(member, path).replace(mtime=None))
    # Upstream mixes CRLF and LF. Canonicalize only existing patch targets so
    # git apply behaves identically under Windows and Linux Git defaults.
    for relative in re.findall(r"^--- a/(.+)$", patch.read_text(encoding="utf-8"), re.MULTILINE):
        target = staged / relative
        target.write_bytes(target.read_bytes().replace(b"\r\n", b"\n"))
    run([*LF_GIT, "apply", "--check", patch], cwd=staged)
    run([*LF_GIT, "apply", patch], cwd=staged)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, help="Existing original checkout (never modified)")
    parser.add_argument("--archive", type=Path, help="Pinned source archive, useful for native WSL builds")
    parser.add_argument("--build-dir", type=Path, default=ROOT / "build")
    parser.add_argument(
        "--vcpkg-root",
        type=Path,
        default=Path(
            os.environ.get("VCPKG_ROOT", "G:/vcpkg" if sys.platform == "win32" else str(Path.home() / "vcpkg"))
        ),
    )
    parser.add_argument("--test", action="store_true", help="Run real GUI CTest checks; requires a desktop")
    parser.add_argument("--prepare-only", action="store_true")
    args = parser.parse_args()
    build = args.build_dir.resolve()
    build.mkdir(parents=True, exist_ok=True)
    staged = prepare(
        build, args.source.resolve() if args.source else None, args.archive.resolve() if args.archive else None
    )
    if args.prepare_only:
        return
    configure = [
        "cmake",
        "-S",
        ROOT,
        "-B",
        build / "cmake",
        f"-DNOTEPAD4_SOURCE={staged}",
        f"-DCMAKE_TOOLCHAIN_FILE={args.vcpkg_root}/scripts/buildsystems/vcpkg.cmake",
        f"-DPython3_EXECUTABLE={sys.executable}",
        "-DVCPKG_MANIFEST_MODE=OFF",
    ]
    triplet = "x64-windows-static-md" if sys.platform == "win32" else "x64-linux"
    configure += [f"-DVCPKG_TARGET_TRIPLET={triplet}", f"-DVCPKG_HOST_TRIPLET={triplet}"]
    if sys.platform == "win32":
        # Keep CMake's cached /showIncludes prefix consistent with later builds.
        os.environ["VSLANG"] = "1033"
        # Localized MSVC output uses the console output code page, while CMake
        # decodes it using the input code page. No console needs no adjustment.
        if ctypes.windll.kernel32.GetConsoleCP():
            ctypes.windll.kernel32.SetConsoleCP(65001)
            ctypes.windll.kernel32.SetConsoleOutputCP(65001)
    else:
        configure += ["-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release"]
    run(configure)
    run(["cmake", "--build", build / "cmake", "--config", "Release", "--parallel", "8"])
    if args.test:
        run(["ctest", "--test-dir", build / "cmake", "-C", "Release", "--output-on-failure"])


if __name__ == "__main__":
    main()
