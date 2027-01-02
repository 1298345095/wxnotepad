"""UTF7/HZ persisted numeric defaults, aliases and real current/source file handoffs."""

import argparse
import json
import tempfile
from pathlib import Path

from cjk_current_process_helpers import CurrentEncodingCase, run_current_handoffs
from single_byte_encoding_process import LANGUAGES, unchanged
from support.app_package import bundle_application, environment, menu_id, settings
from support.observed_app import Process, wait_child
from support.package_processes import package_pids, stop_scene

# Independent native CP65000/52936 observations; see encoding_323/README.md.
CODECS = (
    (65000, 8, "uTf_7", b"+Ti1lhw-A\r\n", b"+-Ti1lhw-A\r\n"),
    (52936, 52936, "hZ_gB_2312", b"~{VPND~}A\r\n", b"~~{VPND~~}A\r\n"),
)
TEXT = "中文A\r\n".encode()


def defaults_and_source(args):
    args.evidence.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="utf7-hz-process-") as name:
        root = Path(name)
        executable = bundle_application(
            args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle", args.evidence / root.name / "bundle"
        )
        config = executable.parent / "wxnotepad.ini"
        records = []
        for language, preference, restart, new_window in LANGUAGES:
            for page, setting, alias, source, _ in CODECS:
                for transition, caption in (("new-window", new_window), ("restart", restart)):
                    children = root / f"children-{language}-{page}-{transition}"
                    children.mkdir()
                    previous_pids = package_pids(executable)
                    settings(
                        config,
                        preference,
                        f"DefaultEncoding={setting}\nLoadASCIIasUTF8=0\nFileWatchingMode=0\n",
                        save=True,
                    )
                    path = root / f"{language}-{page}-{transition}.txt"
                    path.write_bytes(source)
                    app = Process(
                        executable,
                        root / f"app-{language}-{page}-{transition}",
                        environment(executable, children, language),
                        arguments=("-e", alias, str(path)) if transition == "new-window" else (str(path),),
                    )
                    child = None
                    failure = None
                    try:
                        before = dict(app.state)
                        assert before["encoding"] == f"CP{page}" and before["length"] == str(len(TEXT)), before
                        assert before["dirty"] == "0" and before["bom"] == "0", before
                        previous = {folder.name for folder in children.iterdir()}
                        if transition == "restart":
                            app.begin("menu", str(menu_id(app.state, caption)))
                            assert app.process.wait(timeout=10) == 0
                        else:
                            app.send("menu", str(menu_id(app.state, caption)))
                            unchanged(before, app.state)
                        child = wait_child(children, previous)
                        unchanged(before, child.state)
                        assert path.read_bytes() == source
                        child.send("save")
                        assert path.read_bytes() == source, (page, path.read_bytes().hex())
                        child.close()
                        if transition == "new-window":
                            app.close()
                        saved = config.read_text(encoding="utf-16")
                        assert f"DefaultEncoding={setting}" in saved and "UnrelatedSetting=keep" in saved, saved
                        records.append(
                            {
                                "language": language,
                                "page": page,
                                "transition": transition,
                                "parent": before,
                                "child": dict(child.state),
                            }
                        )
                    except BaseException as error:
                        failure = error
                        raise
                    finally:
                        stop_scene(executable, previous_pids, (app, child), failure, "Owned UTF7/HZ process cleanup")
                    print(
                        f"PASS: {language} CP{page} setting{setting} alias/default {transition} and disk Save",
                        flush=True,
                    )
        (args.evidence / root.name / "processes.json").write_text(json.dumps(records, indent=2), encoding="utf8")


def current(args):
    cases = [
        CurrentEncodingCase(
            page=page,
            source=source,
            parent_saved=parent_saved,
            child_utf8=source,
            child_saved=parent_saved,
            child_eol_mode="0",
        )
        for page, _, _, source, parent_saved in CODECS
    ]
    run_current_handoffs(
        args,
        cases,
        temporary_prefix="utf7-hz-current-",
        configuration="DefaultEncoding=1252\nLoadASCIIasUTF8=0\nFileWatchingMode=0\n",
        cleanup_message="Owned UTF7/HZ current cleanup",
        success_message="PASS: CP{page} {transition} distinct source/current and real Save bytes",
    )
    inverse_current(args)


def inverse_current(args):
    """Actual seven-bit disk source stays distinct from the selected UTF8 Save format."""
    with tempfile.TemporaryDirectory(prefix="utf7-hz-utf8-current-") as name:
        root = Path(name)
        executable = bundle_application(
            args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle", args.evidence / root.name / "bundle"
        )
        config = executable.parent / "wxnotepad.ini"
        records = []
        for page, _, alias, source, _ in CODECS:
            for transition, caption in (("new-window", "Open in New Window"), ("restart", "Restart")):
                children = root / f"children-{page}-{transition}"
                children.mkdir()
                previous_pids = package_pids(executable)
                settings(config, 1033, "DefaultEncoding=1252\nLoadASCIIasUTF8=1\nFileWatchingMode=0\n", save=True)
                path = root / f"source-{page}-{transition}.txt"
                path.write_bytes(source)
                app = Process(
                    executable,
                    root / f"app-{page}-{transition}",
                    environment(executable, children, "en"),
                    arguments=("-e", alias, "--startup-encoding", "3", "-ro", str(path)),
                )
                child = None
                failure = None
                try:
                    before = dict(app.state)
                    assert before["encoding"] == "UTF-8" and before["length"] == str(len(TEXT)), before
                    assert before["read_only"] == "1" and before["title"].startswith("*"), before
                    previous = {folder.name for folder in children.iterdir()}
                    if transition == "restart":
                        app.begin("menu", str(menu_id(app.state, caption)))
                        assert app.process.wait(timeout=10) == 0
                    else:
                        app.send("menu", str(menu_id(app.state, caption)))
                        unchanged(before, app.state)
                    child = wait_child(children, previous)
                    assert child.state["encoding"] == "UTF-8" and child.state["length"] == str(len(TEXT)), child.state
                    assert child.state["read_only"] == "1" and child.state["bom"] == "0", child.state
                    assert child.state["dirty"] == "0" and child.state["can_undo"] == "0", child.state
                    assert child.state["can_redo"] == "0" and path.read_bytes() == source, child.state
                    destination = root / f"saved-{page}-{transition}.txt"
                    child.send("save", str(destination))
                    assert destination.read_bytes() == TEXT and path.read_bytes() == source
                    records.append({"page": page, "transition": transition, "parent": before, "child": child.state})
                    child.close()
                    if transition == "new-window":
                        destination = root / f"parent-{page}.txt"
                        app.send("save", str(destination))
                        assert destination.read_bytes() == TEXT and path.read_bytes() == source
                        app.close()
                except BaseException as error:
                    failure = error
                    raise
                finally:
                    stop_scene(executable, previous_pids, (app, child), failure, "Owned UTF7/HZ UTF8-current cleanup")
                print(f"PASS: CP{page} source / UTF8 current {transition} and real Save bytes", flush=True)
        (args.evidence / root.name / "processes.json").write_text(json.dumps(records, indent=2), encoding="utf8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    parser.add_argument("--current", action="store_true")
    args = parser.parse_args()
    (current if args.current else defaults_and_source)(args)
