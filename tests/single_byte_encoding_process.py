"""Four original single-byte identities in packaged config, CLI and process handoff."""

import argparse
import json
import shutil
import tempfile
from contextlib import contextmanager
from pathlib import Path

from localization_package import (
    Child,
    Process,
    _retain_startup_failure,
    bundle_application,
    environment,
    menu_id,
    settings,
    wait_child,
)
from startup_multifile_process import package_pids, stop_scene

# Last column: original New Window text when the parent uses -e, selects
# UTF-8 current encoding, and default remains CP1252. Original relaunch
# re-detects source; it does not replay the parent's -e.
CODECS = (
    (1250, "xcp1250", b"\x8a\xe8\r\n", "Šč\r\n", "Šè\r\n"),
    (1251, "wInDoWs_1251", b"\xcf\xf0\r\n", "Пр\r\n", "Ïð\r\n"),
    (28591, "latin1", b"\x80\xa3\r\n", "\u0080£\r\n", "€£\r\n"),
    (28605, "latin9", b"\xa4\xbc\r\n", "€Œ\r\n", "¤¼\r\n"),
)
LANGUAGES = (
    ("en", 1033, "Restart", "Open in New Window"),
    ("zh_CN", 2052, "重新启动(T)", "在新窗口中打开(I)"),
    ("zh_TW", 1028, "重新啟動(R)", "在新視窗中開啟(I)"),
)
FIELDS = (
    "document_path",
    "length",
    "encoding",
    "bom",
    "eol_mode",
    "dirty",
    "selection_start",
    "selection_end",
    "caret_position",
    "first_visible_line",
    "can_undo",
    "can_redo",
)


def unchanged(before, after, *, same_text=True):
    for field in FIELDS:
        if not same_text and field == "length":
            continue
        assert after[field] == before[field], (field, before, after)


@contextmanager
def retained_fixture(evidence):
    with tempfile.TemporaryDirectory(prefix="single-byte-package-") as name:
        root = Path(name)
        try:
            yield root
        except BaseException as error:
            # Core collection matches the removed temporary root's identity and
            # executable-relative path. Keep its exact package, symbols and logs.
            failure = evidence / f"single-byte-failure-{root.name}"
            try:
                shutil.copytree(root, failure)
            except Exception as capture_error:
                error.add_note(f"Single-byte fixture capture: {capture_error!r}")
            raise


def run(args, *, source_current_child_eol=None):
    args.evidence.mkdir(parents=True, exist_ok=True)
    with retained_fixture(args.evidence) as root:
        executable = bundle_application(
            args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle", args.evidence / root.name / "bundle"
        )
        config = executable.parent / "Notepad4.ini"
        records = []
        for code, preference, restart, new_window in LANGUAGES:
            for page, _, source, text, _ in CODECS:
                # Native PIDs can be reused after an earlier scene exits.
                children = root / f"children-{code}-{page}"
                children.mkdir()
                previous_pids = package_pids(executable)
                settings(config, preference, f"DefaultEncoding={page}\nFileWatchingMode=0\n", save=True)
                path = root / f"{code}-{page}.txt"
                path.write_bytes(source)
                app = Process(executable, root / f"app-{code}-{page}", environment(executable, children, code), path)
                child = None
                failure = None
                previous = set()
                archive = None
                transition = "new-window"
                try:
                    assert app.state["encoding"] == f"CP{page}" and app.state["length"] == str(len(text.encode())), (
                        app.state
                    )
                    assert app.state["dirty"] == "0" and app.state["bom"] == "0", app.state
                    before = dict(app.state)
                    previous = {folder.name for folder in children.iterdir()}
                    app.send("menu", str(menu_id(app.state, new_window)))
                    child = wait_child(children, previous)
                    unchanged(before, app.state)
                    unchanged(before, child.state)
                    assert child.process.pid != app.process.pid
                    assert path.read_bytes() == source, "new-window handoff must not rewrite source bytes"
                    child.send("save")
                    assert path.read_bytes() == source
                    new_window_state = dict(child.state)
                    child.close()
                    child.stop()
                    assert child.process.poll() is not None, "completed New Window child has exited before archival"
                    completed = child.folder.resolve()
                    archive = (root / f"completed-{code}-{page}-new-window").resolve()
                    assert completed.parent == children.resolve() and archive.parent == root.resolve()
                    # Preserve the completed observation outside discovery. A
                    # Restart may reuse this same PID within the current scene.
                    completed.rename(archive)
                    child = None
                    transition = "restart"
                    previous = {folder.name for folder in children.iterdir()}
                    app.begin("menu", str(menu_id(app.state, restart)))
                    assert app.process.wait(timeout=10) == 0
                    child = wait_child(children, previous)
                    unchanged(before, child.state)
                    child.send("save")
                    assert path.read_bytes() == source
                    records.append(
                        {
                            "language": code,
                            "page": page,
                            "parent": before,
                            "new_window": new_window_state,
                            "restart": dict(child.state),
                        }
                    )
                    child.close()
                    saved = config.read_text(encoding="utf-16")
                    assert f"DefaultEncoding={page}" in saved and "UnrelatedSetting=keep" in saved, saved
                except BaseException as error:
                    failure = error
                    error.add_note(
                        f"Child discovery: scene={code}-{page}, transition={transition}, root={children}, "
                        f"previous={sorted(previous)}, current={sorted(folder.name for folder in children.iterdir())}"
                    )
                    try:
                        processes = [(app.folder, app.process)]
                        processes += [
                            (children / str(pid), Child(pid))
                            for pid in package_pids(executable) - previous_pids - {app.process.pid}
                        ]
                        report = args.evidence / root.name / f"{code}-{page}-failure"
                        _retain_startup_failure(error, report, processes, Path(app.log.name))
                        if archive and archive.exists():
                            shutil.copytree(archive, report / "completed-new-window")
                    except Exception as capture_error:
                        error.add_note(f"Single-byte scene capture: {capture_error!r}")
                    raise
                finally:
                    stop_scene(executable, previous_pids, (app, child), failure, "Owned single-byte scene cleanup")
                print(f"PASS: packaged {code} CP{page} default/config, New Window, Restart and exact Save", flush=True)
        for page, alias, source, text, original_child in CODECS:
            children = root / f"children-cli-{page}"
            children.mkdir()
            previous_pids = package_pids(executable)
            settings(config, 1033, "DefaultEncoding=1252\nFileWatchingMode=0\n", save=True)
            path = root / f"cli-{page}.txt"
            path.write_bytes(source)
            app = Process(
                executable,
                root / f"cli-{page}",
                environment(executable, children, "en"),
                arguments=("-e", alias, "--startup-encoding", "3", str(path)),
            )
            child = None
            failure = None
            previous = set()
            try:
                assert app.state["encoding"] == "UTF-8" and app.state["dirty"] == "0", app.state
                assert app.state["title"].startswith("*"), "format-only changes retain the original title marker"
                assert app.state["length"] == str(len(text.encode())) and app.state["bom"] == "0", app.state
                before = dict(app.state)
                previous = {folder.name for folder in children.iterdir()}
                app.send("menu", str(menu_id(app.state, "Open in New Window")))
                child = wait_child(children, previous)
                unchanged(before, app.state)
                expected_child = (
                    before if source_current_child_eol is None else {**before, "eol_mode": source_current_child_eol}
                )
                unchanged(expected_child, child.state, same_text=False)
                assert child.state["length"] == str(len(original_child.encode())), child.state
                assert child.state["title"].startswith("*"), "child retains the separately selected current encoding"
                assert path.read_bytes() == source, "source/current handoff does not rewrite original disk bytes"
                destination = root / f"cli-{page}-utf8.txt"
                child.send("save", str(destination))
                assert destination.read_bytes() == original_child.encode() and path.read_bytes() == source, (
                    alias,
                    destination.read_bytes().hex(),
                    original_child.encode().hex(),
                    path.read_bytes().hex(),
                )
                child.close()
                records.append({"alias": alias, "page": page, "source_current": before, "child": dict(child.state)})
                parent_export = root / f"cli-{page}-parent-utf8.txt"
                app.send("save", str(parent_export))
                assert parent_export.read_bytes() == text.encode() and path.read_bytes() == source
                assert app.state["encoding"] == before["encoding"] and app.state["bom"] == before["bom"]
                app.close()
                assert "DefaultEncoding=1252" in config.read_text(encoding="utf-16")
            except BaseException as error:
                failure = error
                error.add_note(
                    f"CLI child discovery: scene={page}, root={children}, previous={sorted(previous)}, "
                    f"current={sorted(folder.name for folder in children.iterdir())}"
                )
                try:
                    processes = [(app.folder, app.process)]
                    processes += [
                        (children / str(pid), Child(pid))
                        for pid in package_pids(executable) - previous_pids - {app.process.pid}
                    ]
                    _retain_startup_failure(
                        error, args.evidence / root.name / f"cli-{page}-failure", processes, Path(app.log.name)
                    )
                except Exception as capture_error:
                    error.add_note(f"CLI scene capture: {capture_error!r}")
                raise
            finally:
                stop_scene(executable, previous_pids, (app, child), failure, "Owned single-byte scene cleanup")
            print(f"PASS: CLI {alias} parent Unicode export and original New Window source/current rules", flush=True)
        (args.evidence / root.name / "processes.json").write_text(
            json.dumps(records, ensure_ascii=False, indent=2), encoding="utf-8"
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    run(parser.parse_args())
