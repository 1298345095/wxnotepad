"""DefaultDirectory across real portable relocation and user/custom configuration."""

import argparse
import configparser
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

RELOCATION_TIMEOUT_SECONDS = 5.0
RELOCATION_POLL_SECONDS = 0.05


def relocate_portable(source, destination):
    deadline = time.monotonic() + RELOCATION_TIMEOUT_SECONDS
    while True:
        try:
            source.rename(destination)
            return
        except PermissionError as error:
            if os.name != "nt" or getattr(error, "winerror", None) not in (5, 32):
                raise
            remaining = deadline - time.monotonic()
            if remaining > 0:
                time.sleep(min(RELOCATION_POLL_SECONDS, remaining))
                if time.monotonic() < deadline:
                    continue
            error.add_note("Portable relocation exceeded the 5-second Windows sharing retry deadline.")
            raise


def configuration(path, value, language=1033):
    field = "" if value is None else f"DefaultDirectory={value}\n"
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(
        "[Settings]\nSaveSettings=0\nDefaultEncoding=0\nWarnLineEndings=0\n"
        f"[Settings2]\nUILanguage={language}\n{field}",
        encoding="utf-16",
    )


def observe(executable, cwd, expected, config, value, environment, selected=False):
    arguments = [str(executable), "--configuration", str(expected)]
    if selected:
        arguments.append(str(config))
    subprocess.run(arguments, cwd=cwd, env=environment, check=True, timeout=60)
    after = configparser.RawConfigParser()
    after.read(config, encoding="utf-16")
    assert after.get("Settings2", "DefaultDirectory", fallback=None) == value, "load-only original value survives saves"
    if value is not None:
        assert f"DefaultDirectory={value}" in config.read_text(encoding="utf-16"), "raw quoting/relative form retained"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    source = args.executable.resolve()
    with tempfile.TemporaryDirectory(prefix="wxnotepad-default-directory-") as name:
        root = Path(name).resolve()
        portable = root / "portable first"
        portable.mkdir()
        executable = portable / source.name
        shutil.copy2(source, executable)
        if (source.parent / "locale").is_dir():
            shutil.copytree(source.parent / "locale", portable / "locale")
        caller = root / "caller"
        caller.mkdir()
        relative = "资料 目錄"
        (portable / relative).mkdir()
        config = portable / "wxnotepad.ini"
        configuration(config, f'"{relative}"')
        environment = dict(os.environ, WXLANGUAGE="en", PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
        observe(executable, caller, portable / relative, config, f'"{relative}"', environment)
        moved = root / "portable moved"
        assert portable.resolve().parent == root and moved.resolve().parent == root
        relocate_portable(portable, moved)
        executable = moved / source.name
        config = moved / "wxnotepad.ini"
        observe(executable, caller, moved / relative, config, f'"{relative}"', environment)
        print("PASS: quoted relative DefaultDirectory follows the moved portable executable, independent of cwd")

        selected = root / "user config" / "selected.ini"
        configuration(selected, f'"{relative}"', 2052)
        original_portable = config.read_bytes()
        observe(executable, caller, moved / relative, selected, f'"{relative}"', environment, selected=True)
        assert config.read_bytes() == original_portable, "selected user configuration preserves portable decoy"
        configuration(selected, None)
        observe(executable, caller, caller, selected, None, environment, selected=True)
        print("PASS: custom user configuration uses executable-relative paths; missing load-only key stays missing")

        if sys.platform != "win32":
            installed_parent = Path("/opt/wxnotepad-file-workflows-test")
            assert installed_parent.is_dir() and os.access(installed_parent, os.W_OK), (
                "owned installed-test parent is required"
            )
            with tempfile.TemporaryDirectory(prefix="default-directory-", dir=installed_parent) as installed_name:
                installed = Path(installed_name)
                installed_executable = installed / source.name
                shutil.copy2(source, installed_executable)
                if (source.parent / "locale").is_dir():
                    shutil.copytree(source.parent / "locale", installed / "locale")
                (installed / relative).mkdir()
                user_config = root / "xdg" / "wxnotepad" / "wxnotepad.ini"
                configuration(user_config, relative, 1028)
                decoy = installed / "wxnotepad.ini"
                configuration(decoy, str(caller))
                decoy_before = decoy.read_bytes()
                environment["XDG_CONFIG_HOME"] = str(user_config.parent.parent)
                observe(installed_executable, caller, installed / relative, user_config, relative, environment)
                assert decoy.read_bytes() == decoy_before, "installed system-user mode preserves adjacent decoy"
            print(
                "PASS: installed executable reads XDG user config and resolves DefaultDirectory from its program directory"
            )


if __name__ == "__main__":
    main()
