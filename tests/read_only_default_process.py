"""Read original load-only protection through native input and fresh GUI processes."""

import ctypes
import os
import shutil
import subprocess
import sys
import tempfile
from contextlib import ExitStack
from pathlib import Path


def check(source, installed_directory=None):
    with ExitStack() as stack:
        root = Path(stack.enter_context(tempfile.TemporaryDirectory(prefix="wxnotepad-readonly-default-")))
        binary_folder = root
        config_folder = root
        environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
        if installed_directory:
            binary_folder = Path(stack.enter_context(tempfile.TemporaryDirectory(dir=installed_directory)))
            if sys.platform == "win32":
                assert "WinGet" in str(binary_folder) or str(binary_folder).startswith("C:\\Program Files")
                native = ctypes.create_unicode_buffer(32768)
                local_app_data = 0x1C
                assert ctypes.windll.shell32.SHGetFolderPathW(None, local_app_data, None, 0, native) == 0
                config_folder = Path(native.value) / "wxnotepad"
                assert not (config_folder / "wxnotepad.ini").exists(), (
                    "installed Windows tests require an isolated profile"
                )
                if not config_folder.exists():
                    config_folder.mkdir(parents=True)
                    stack.callback(config_folder.rmdir)
                stack.callback((config_folder / "wxnotepad.ini").unlink, missing_ok=True)
            else:
                environment["XDG_CONFIG_HOME"] = str(root / "config")
                config_folder = root / "config" / "wxnotepad"
                config_folder.mkdir(parents=True)
        executable = binary_folder / source.name
        shutil.copy2(source, executable)
        if (source.parent / "locale").is_dir():
            shutil.copytree(source.parent / "locale", binary_folder / "locale")
        config = config_folder / "wxnotepad.ini"
        cases = [
            (raw, expected, 1033, "exit")
            for raw, expected in [
                (None, False),
                ("0", False),
                ("1", True),
                ("2", False),
                ("-1", False),
                ("true", False),
                ("1suffix", True),
            ]
        ]
        cases += [
            ("1", True, language, action) for language in (1033, 2052, 1028) for action in ("disabled", "explicit")
        ]
        cases += [("0", False, language, "exit") for language in (2052, 1028)]
        for raw, expected, language, action in cases:
            field = "" if raw is None else f"ReadOnlyMode={raw}\n"
            seed = (
                f"[Settings]\nSaveSettings={int(action == 'exit')}\nWarnLineEndings=0\n"
                "ReadOnlyMode=1\nUnrelated=保留\n"
                f"[Settings2]\nUILanguage={language}\n{field}readonlymode=1\n"
                "Keep364=literal\n[Other]\nReadOnlyMode=1\n"
            )
            config.write_text(seed, encoding="utf-16")
            for restart in range(2):
                result = subprocess.run(
                    [str(executable), "--settings", str(int(expected)), action],
                    env=environment,
                    capture_output=True,
                    text=True,
                    timeout=30,
                )
                assert result.returncode == 0, (raw, language, action, restart, result.stdout, result.stderr)
                saved = config.read_text(encoding="utf-16").replace("\r\n", "\n")
                section = saved.split("[Settings2]\n", 1)[1].split("[", 1)[0]
                actual = [line for line in section.splitlines() if line.startswith("ReadOnlyMode=")]
                assert actual == ([] if raw is None else [f"ReadOnlyMode={raw}"]), saved
                for retained in ("Unrelated=保留", "readonlymode=1", "Keep364=literal", "[Other]\nReadOnlyMode=1\n"):
                    assert retained in saved, saved
            print(f"PASS: {raw!r} language={language} save={action} config/restart/native F10", flush=True)


if __name__ == "__main__":
    source = Path(sys.argv[1]).resolve()
    check(source)
    installed = os.environ.get("WXNOTEPAD_INSTALLED_TEST_DIR")
    if installed:
        check(source, installed)
