"""Original Mac CJK configuration, CLI source and current encoding handoffs."""

import argparse
import json
import tempfile
from pathlib import Path

import single_byte_encoding_process as lifecycle
from localization_package import Process, bundle_application, environment, menu_id, settings, wait_child
from startup_multifile_process import package_pids, stop_scene

# Literal pinned-original Open and CP1252-default Unicode-current child observations.
CODECS = (
    (10008, "x-mac-chinesesimp", b"\xb0\xa1\xb0\xa2\r\n", "啊阿\r\n", "°¡°¢\r\n"),
    (10002, "x-mac-chinesetrad", b"\xa4\xa2\xa4\xa3\r\n", "丐不\r\n", "¤¢¤£\r\n"),
    (10001, "x-mac-japanese", b"\x82\xa0\x82\xa2\r\n", "あい\r\n", "‚\xa0‚¢\r\n"),
    (10003, "x-mac-korean", b"\xb0\xa1\xb0\xa2\r\n", "가각\r\n", "°¡°¢\r\n"),
)


def current(args):
    fixtures = Path(__file__).parent / "fixtures/encoding_320"
    observations = json.loads((fixtures / "current.json").read_text(encoding="utf-8"))
    args.evidence.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="mac-cjk-current-") as name:
        root = Path(name)
        executable = bundle_application(
            args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle", args.evidence / root.name / "bundle"
        )
        config = executable.parent / "Notepad4.ini"
        records = []
        for page, _, original_bytes, text, _ in CODECS:
            original = next(row for row in observations if row["page"] == page and row["kind"] == "legacy-current")
            source = text.encode()
            expected_text = (fixtures / f"cp{page}.current.utf8").read_bytes()
            expected_saved = (fixtures / f"cp{page}.current.saved.bin").read_bytes()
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
                        lifecycle.unchanged(before, app.state)
                    child = wait_child(children, previous)
                    assert child.state["encoding"] == f"CP{page}" and child.state["read_only"] == "1", child.state
                    assert child.state["length"] == str(len(expected_text)), child.state
                    assert child.state["dirty"] == "0" and child.state["bom"] == "0", child.state
                    assert child.state["eol_mode"] == str(original["child"]["eol"]), child.state
                    assert child.state["can_undo"] == "0" and child.state["can_redo"] == "0", child.state
                    assert path.read_bytes() == source
                    destination = root / f"saved-{page}-{transition}.txt"
                    child.send("save", str(destination))
                    assert destination.read_bytes() == expected_saved and path.read_bytes() == source
                    records.append({"page": page, "transition": transition, "parent": before, "child": child.state})
                    child.close()
                    if transition == "new-window":
                        destination = root / f"parent-{page}.txt"
                        app.send("save", str(destination))
                        assert destination.read_bytes() == original_bytes and path.read_bytes() == source
                        app.close()
                except BaseException as error:
                    failure = error
                    raise
                finally:
                    stop_scene(executable, previous_pids, (app, child), failure, "Owned Mac CJK current cleanup")
                print(f"PASS: CP{page} {transition} original current/source decoding and real Save bytes", flush=True)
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
        current(args)
    else:
        lifecycle.CODECS = CODECS
        lifecycle.run(args)
