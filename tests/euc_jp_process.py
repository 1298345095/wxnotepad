"""Original CP20932 packaged numeric config, CLI and source/current process handoffs."""

import argparse
import json
import tempfile
from pathlib import Path

import single_byte_encoding_process as lifecycle
from localization_package import Process, bundle_application, environment, menu_id, settings, wait_child
from single_byte_encoding_process import unchanged
from startup_multifile_process import package_pids, stop_scene

# Independent original Open/Save and New Window observations, encoding_318.
CODECS = (
    (
        20932,
        "euc-jp",
        bytes.fromhex("c6fccbdc8eb60d0a"),
        bytes.fromhex("e697a5e69cacefbdb60d0a").decode(),
        bytes.fromhex("c386c3bcc38bc39cc5bdc2b60d0a").decode(),
    ),
)


def run_current(args):
    args.evidence.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="remaining-windows-current-") as name:
        root = Path(name)
        executable = bundle_application(
            args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle", args.evidence / root.name / "bundle"
        )
        config = executable.parent / "Notepad4.ini"
        fixtures = Path(__file__).parent / "fixtures/encoding_318"
        records = []
        for page, _, original_bytes, text, _ in CODECS:
            source = text.encode()
            child_text = (fixtures / "legacy-current.child.utf8").read_bytes().decode()
            child_saved = (fixtures / "legacy-current.child.saved.bin").read_bytes()
            for transition, caption in (("new-window", "Open in New Window"), ("restart", "Restart")):
                children = root / f"children-{page}-{transition}"
                children.mkdir()
                previous_pids = package_pids(executable)
                settings(
                    config,
                    1033,
                    "DefaultEncoding=1252\nFileWatchingMode=0\n[Suppressed Messages]\nMsgConv3=1\n",
                    save=True,
                )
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
                    assert child.state["eol_mode"] == "0", child.state
                    assert child.state["can_undo"] == "0" and child.state["can_redo"] == "0", child.state
                    assert path.read_bytes() == source
                    destination = root / f"saved-{page}-{transition}.txt"
                    child.send("save", str(destination))
                    assert destination.read_bytes() == child_saved and path.read_bytes() == source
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
    parser.add_argument("--current", action="store_true")
    args = parser.parse_args()
    if args.current:
        run_current(args)
    else:
        lifecycle.CODECS = CODECS
        lifecycle.run(args)
