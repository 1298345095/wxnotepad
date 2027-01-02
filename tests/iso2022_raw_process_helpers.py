"""Real ISO-2022 process handoffs with preserved Linux raw-byte origins."""

import json
import tempfile
from dataclasses import dataclass
from pathlib import Path

from single_byte_encoding_process import unchanged
from support.app_package import bundle_application, environment, menu_id, settings
from support.observed_app import Process, wait_child
from support.package_processes import package_pids, stop_scene


@dataclass(frozen=True)
class RawIsoCase:
    page: int
    alias: str
    source: bytes
    buffer: bytes
    saved: bytes


def run_raw_handoffs(args, cases):
    args.evidence.mkdir(parents=True, exist_ok=True)
    records = []
    with tempfile.TemporaryDirectory(prefix="iso2022-raw-process-") as name:
        root = Path(name)
        executable = bundle_application(
            args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle", args.evidence / root.name / "bundle"
        )
        config = executable.parent / "wxnotepad.ini"
        for case in cases:
            for transition, caption in (("new-window", "Open in New Window"), ("restart", "Restart")):
                children = root / f"children-{case.page}-{transition}"
                children.mkdir()
                previous_pids = package_pids(executable)
                settings(config, 1033, "DefaultEncoding=1252\nLoadASCIIasUTF8=0\nFileWatchingMode=0\n", save=True)
                source = root / f"raw-{case.page}-{transition}.bin"
                source.write_bytes(case.source)
                app = Process(
                    executable,
                    root / f"app-{case.page}-{transition}",
                    environment(executable, children, "en"),
                    arguments=("-e", case.alias, "-ro", str(source)),
                )
                child = None
                failure = None
                try:
                    before = dict(app.state)
                    assert before["encoding"] == f"CP{case.page}" and before["length"] == str(len(case.buffer)), before
                    assert before["read_only"] == "1" and before["dirty"] == "0", before
                    previous = {folder.name for folder in children.iterdir()}
                    if transition == "restart":
                        app.begin("menu", str(menu_id(app.state, caption)))
                        assert app.process.wait(timeout=10) == 0
                    else:
                        app.send("menu", str(menu_id(app.state, caption)))
                        unchanged(before, app.state)
                    child = wait_child(children, previous)
                    unchanged(before, child.state)
                    assert child.state["read_only"] == "1" and child.state["dirty"] == "0", child.state
                    assert source.read_bytes() == case.source
                    destination = root / f"saved-{case.page}-{transition}.bin"
                    child.send("save", str(destination))
                    assert destination.read_bytes() == case.saved and source.read_bytes() == case.source
                    records.append(
                        {"page": case.page, "transition": transition, "parent": before, "child": child.state}
                    )
                    child.close()
                    if transition == "new-window":
                        destination = root / f"parent-{case.page}.bin"
                        app.send("save", str(destination))
                        assert destination.read_bytes() == case.saved and source.read_bytes() == case.source
                        app.close()
                except BaseException as error:
                    failure = error
                    raise
                finally:
                    stop_scene(executable, previous_pids, (app, child), failure, "Owned ISO-2022 raw handoff cleanup")
                print(
                    f"PASS: CP{case.page} {transition} preserves actual raw fragments and read-only identity",
                    flush=True,
                )
        (args.evidence / root.name / "raw-processes.json").write_text(
            json.dumps(records, ensure_ascii=False, indent=2), encoding="utf8"
        )
