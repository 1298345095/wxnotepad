"""Shared packaged current/source handoffs for the three CJK codec suites."""

import json
import tempfile
from dataclasses import dataclass
from pathlib import Path

from single_byte_encoding_process import unchanged
from support.app_package import bundle_application, environment, menu_id, settings
from support.observed_app import Process, wait_child
from support.package_processes import package_pids, stop_scene


@dataclass(frozen=True)
class CurrentEncodingCase:
    page: int
    source: bytes
    parent_saved: bytes
    child_utf8: bytes
    child_saved: bytes
    child_eol_mode: str | None


def run_current_handoffs(args, cases, *, temporary_prefix, configuration, cleanup_message, success_message):
    args.evidence.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=temporary_prefix) as name:
        root = Path(name)
        executable = bundle_application(
            args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle", args.evidence / root.name / "bundle"
        )
        config = executable.parent / "wxnotepad.ini"
        records = []
        for case in cases:
            page = case.page
            source = case.source
            for transition, caption in (("new-window", "Open in New Window"), ("restart", "Restart")):
                children = root / f"children-{page}-{transition}"
                children.mkdir()
                previous_pids = package_pids(executable)
                settings(config, 1033, configuration, save=True)
                path = root / f"source-{page}-{transition}.txt"
                path.write_bytes(source)
                app = Process(
                    executable,
                    root / f"app-{page}-{transition}",
                    environment(executable, children, "en"),
                    arguments=("-e", "utf-8", "--startup-encoding", str(page), "-ro", str(path)),
                )
                child = None
                failure = None
                try:
                    before = dict(app.state)
                    assert before["encoding"] == f"CP{page}" and before["length"] == str(len(source)), before
                    assert before["title"].startswith("*") and before["read_only"] == "1", before
                    previous = {folder.name for folder in children.iterdir()}
                    if transition == "restart":
                        app.begin("menu", str(menu_id(app.state, caption)))
                        assert app.process.wait(timeout=10) == 0
                    else:
                        app.send("menu", str(menu_id(app.state, caption)))
                        unchanged(before, app.state)
                    child = wait_child(children, previous)
                    assert child.state["encoding"] == f"CP{page}" and child.state["read_only"] == "1", child.state
                    assert child.state["length"] == str(len(case.child_utf8)), child.state
                    assert child.state["dirty"] == "0" and child.state["bom"] == "0", child.state
                    if case.child_eol_mode is not None:
                        assert child.state["eol_mode"] == case.child_eol_mode, child.state
                    assert child.state["can_undo"] == "0" and child.state["can_redo"] == "0", child.state
                    assert path.read_bytes() == source
                    destination = root / f"saved-{page}-{transition}.txt"
                    child.send("save", str(destination))
                    assert destination.read_bytes() == case.child_saved and path.read_bytes() == source
                    records.append({"page": page, "transition": transition, "parent": before, "child": child.state})
                    child.close()
                    if transition == "new-window":
                        destination = root / f"parent-{page}.txt"
                        app.send("save", str(destination))
                        assert destination.read_bytes() == case.parent_saved
                        assert path.read_bytes() == source
                        app.close()
                except BaseException as error:
                    failure = error
                    raise
                finally:
                    stop_scene(executable, previous_pids, (app, child), failure, cleanup_message)
                print(success_message.format(page=page, transition=transition), flush=True)
        (args.evidence / root.name / "processes.json").write_text(
            json.dumps(records, ensure_ascii=False, indent=2), encoding="utf-8"
        )
