"""Legacy current encoding handoffs reinterpret an independently UTF-8 source."""

import argparse
import json
import tempfile
from pathlib import Path

from remaining_windows_encoding_process import CODECS
from single_byte_encoding_process import unchanged
from support.app_package import bundle_application, environment, menu_id, settings
from support.observed_app import Process, wait_child
from support.package_processes import package_pids, stop_scene


def run(args, *, codecs=CODECS, fixtures=None, child_eol_mode=None):
    args.evidence.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="remaining-windows-current-") as name:
        root = Path(name)
        executable = bundle_application(
            args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle", args.evidence / root.name / "bundle"
        )
        config = executable.parent / "wxnotepad.ini"
        fixtures = fixtures or Path(__file__).parent / "fixtures/encoding_314"
        records = []
        for page, _, original_bytes, text, _ in codecs:
            mapping = (fixtures / f"cp{page}.utf8").read_bytes().decode()
            source = text.encode()
            # Literal original all-256 observations independently specify the
            # original child load; no platform codec computes the expected text.
            child_text = "".join(mapping[value] for value in source)
            for transition, caption in (("new-window", "Open in New Window"), ("restart", "Restart")):
                children = root / f"children-{page}-{transition}"
                children.mkdir()
                previous_pids = package_pids(executable)
                settings(config, 1033, "DefaultEncoding=1252\nFileWatchingMode=0\n", save=True)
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
                    assert child.state["length"] == str(len(child_text.encode())), child.state
                    assert child.state["dirty"] == "0" and child.state["bom"] == "0", child.state
                    if child_eol_mode is not None:
                        assert child.state["eol_mode"] == child_eol_mode, child.state
                    assert child.state["can_undo"] == "0" and child.state["can_redo"] == "0", child.state
                    assert path.read_bytes() == source
                    destination = root / f"saved-{page}-{transition}.txt"
                    child.send("save", str(destination))
                    assert destination.read_bytes() == source and path.read_bytes() == source
                    records.append({"page": page, "transition": transition, "parent": before, "child": child.state})
                    child.close()
                    if transition == "new-window":
                        destination = root / f"parent-{page}.txt"
                        app.send("save", str(destination))
                        assert destination.read_bytes() == original_bytes
                        assert path.read_bytes() == source
                        app.close()
                except BaseException as error:
                    failure = error
                    raise
                finally:
                    stop_scene(
                        executable, previous_pids, (app, child), failure, "Owned remaining-Windows current cleanup"
                    )
                print(
                    f"PASS: CP{page} {transition} original legacy-current source decoding, read-only and real bytes",
                    flush=True,
                )
        (args.evidence / root.name / "processes.json").write_text(
            json.dumps(records, ensure_ascii=False, indent=2), encoding="utf-8"
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    run(parser.parse_args())
