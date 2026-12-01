"""Exercise native file actions with an isolated user desktop and association."""

import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from localization_native import Dialogs


def terminate(process):
    if process is not None and process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)


def run(executable, mode, manager, evidence):
    with tempfile.TemporaryDirectory(prefix="wxnotepad-file-actions-") as temporary:
        root = Path(temporary)
        home, config, data = root / "home", root / "config", root / "data"
        desktop = home / "Desktop 中文 space"
        for directory in (home, config, data / "applications"):
            directory.mkdir(parents=True, exist_ok=True)
        if mode not in ("missing-desktop", "disabled-desktop-slash"):
            desktop.mkdir()
        configured_desktop = str(desktop) if mode not in ("missing-desktop", "disabled-desktop-slash") else "$HOME"
        if mode == "disabled-desktop-slash":
            configured_desktop = "$HOME/"
        (config / "user-dirs.dirs").write_text(f'XDG_DESKTOP_DIR="{configured_desktop}"\n', encoding="utf-8")
        handler = Path(__file__).with_name("file_properties_link_handler.py").resolve()
        (data / "applications" / "wxnotepad-file-action.desktop").write_text(
            "[Desktop Entry]\nType=Application\nName=Owned file action handler\n"
            f'Exec="{sys.executable}" "{handler}" %f\nMimeType=text/plain;\n',
            encoding="utf-8",
        )
        (config / "mimeapps.list").write_text(
            "[Default Applications]\ntext/plain=wxnotepad-file-action.desktop;\n", encoding="utf-8"
        )
        environment = dict(
            os.environ,
            HOME=str(home),
            XDG_CONFIG_HOME=str(config),
            XDG_DATA_HOME=str(data),
            XDG_CACHE_HOME=str(root / "cache"),
            WXNOTEPAD_FILE_ACTION_ROOT=str(root),
        )
        if mode != "properties":
            environment["DBUS_SESSION_BUS_ADDRESS"] = "unix:path=" + str(root / "absent-session-bus")
            environment["NO_AT_BRIDGE"] = "1"
        service = child = None
        logs = []
        try:
            if mode == "properties":
                manager_environment = dict(environment, LC_ALL="C.UTF-8")
                prefix = os.environ.get("WXNOTEPAD_THUNAR_PREFIX")
                if prefix:
                    library = str(Path(prefix) / "usr/lib/x86_64-linux-gnu")
                    manager_environment["LD_LIBRARY_PATH"] = library + ":" + environment.get("LD_LIBRARY_PATH", "")
                    manager_environment["XDG_DATA_DIRS"] = str(Path(prefix) / "usr/share") + ":/usr/share"
                output = (root / "manager.log").open("w", encoding="utf-8")
                logs.append(output)
                service = subprocess.Popen([manager, "--daemon"], env=manager_environment, stdout=output, stderr=output)
                deadline = time.monotonic() + 10
                while time.monotonic() < deadline:
                    result = subprocess.run(
                        [
                            "gdbus",
                            "call",
                            "--session",
                            "--dest",
                            "org.freedesktop.DBus",
                            "--object-path",
                            "/org/freedesktop/DBus",
                            "--method",
                            "org.freedesktop.DBus.NameHasOwner",
                            "org.freedesktop.FileManager1",
                        ],
                        capture_output=True,
                        text=True,
                        check=True,
                        timeout=2,
                    )
                    if "true" in result.stdout:
                        break
                    assert service.poll() is None, "owned actual file manager remains running"
                    time.sleep(0.05)
                else:
                    raise AssertionError("actual file manager registers FileManager1")
            output = (root / "application.log").open("w", encoding="utf-8")
            logs.append(output)
            child = subprocess.Popen(
                [str(executable), "--native", str(root), mode], env=environment, stdout=output, stderr=output
            )
            if mode == "properties":
                observer = Dialogs()
                deadline = time.monotonic() + 12
                observed = []
                while time.monotonic() < deadline and child.poll() is None:
                    observed = [observer.title(window) for window in observer.windows(service)]
                    if any("Properties" in title and "wxnotepad331 current" in title for title in observed):
                        break
                    time.sleep(0.05)
                else:
                    raise AssertionError(f"actual Thunar Properties window appears: {observed}")
                print("Actual native Properties windows:", observed, flush=True)
                (root / "properties-observed").write_text(json.dumps(observed), encoding="utf-8")
            assert child.wait(timeout=35) == 0, "native file action fixture passes"
            if mode not in ("missing-desktop", "disabled-desktop-slash"):
                record = json.loads((root / "opened.json").read_text(encoding="utf-8"))
                source = root / "wxnotepad331 current 中文 space.txt"
                assert Path(record["target"]) == source
                assert record["hex"] == "6469736b20736f757263652062797465730d0a"
                assert (desktop / source.name).is_symlink()
                assert (desktop / source.name).resolve() == source
                print("Actual native link open:", record, flush=True)
        finally:
            terminate(child)
            terminate(service)
            for output in logs:
                output.close()
            for log in root.glob("*.log"):
                print(log.name + ":\n" + log.read_text(encoding="utf-8"), flush=True)
            if evidence:
                shutil.copytree(root, evidence / mode, symlinks=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--properties", action="store_true")
    parser.add_argument("--evidence", type=Path)
    args = parser.parse_args()
    manager = os.environ.get("WXNOTEPAD_THUNAR", shutil.which("thunar"))
    if args.properties:
        assert manager, "native Properties validation requires test-only Thunar"
    modes = ("properties",) if args.properties else ("absent-properties", "missing-desktop", "disabled-desktop-slash")
    for mode in modes:
        run(args.executable.resolve(), mode, manager, args.evidence)


if __name__ == "__main__":
    main()
