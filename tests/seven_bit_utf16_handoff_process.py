"""A seven-bit disk source keeps the selected BOM-less UTF-16 Save format in a real child."""

import argparse
import json
import tempfile
from pathlib import Path

from single_byte_encoding_process import unchanged
from support.app_package import bundle_application, environment, menu_id, settings
from support.observed_app import Process, wait_child
from support.package_processes import package_pids, stop_scene

FIXTURES = Path(__file__).parent / "fixtures/encoding_324/current.json"
# Original, independently captured ISO-2022-JP disk/text observation.
SOURCE_CASE = next(row for row in json.loads(FIXTURES.read_text(encoding="utf8")) if row["kind"] == "unicode-current")
# Persisted public format identities: 6 = UTF-16LE without BOM, 7 = UTF-16BE without BOM.
FORMATS = {"le": (6, "UTF-16LE"), "be": (7, "UTF-16BE")}
# The captured text is 日本カ followed by CRLF. These UTF-16 code units are literal spec expectations.
SAVED = {"le": bytes.fromhex("e5652c67ab300d000a00"), "be": bytes.fromhex("65e5672c30ab000d000a")}


def run(args):
    args.evidence.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="seven-bit-utf16-handoff-") as name:
        root = Path(name)
        executable = bundle_application(
            args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle", args.evidence / root.name / "bundle"
        )
        children = root / "children"
        children.mkdir()
        previous_pids = package_pids(executable)
        settings(executable.parent / "wxnotepad.ini", 1033, "DefaultEncoding=1252\nFileWatchingMode=0\n", save=True)
        source = root / "source.txt"
        source_bytes = bytes.fromhex(SOURCE_CASE["source"])
        source.write_bytes(source_bytes)
        setting, encoding = FORMATS[args.order]
        app = Process(
            executable,
            root / "parent",
            environment(executable, children, "en"),
            arguments=("-e", "iso2022jp", "--startup-encoding", str(setting), str(source)),
        )
        child = None
        failure = None
        try:
            before = dict(app.state)
            assert before["encoding"] == encoding and before["bom"] == "0", before
            assert before["length"] == str(len(bytes.fromhex(SOURCE_CASE["parent"]["hex"]))), before
            assert before["dirty"] == "0", before
            previous = {folder.name for folder in children.iterdir()}
            caption = "Restart" if args.transition == "restart" else "Open in New Window"
            if args.transition == "restart":
                app.begin("menu", str(menu_id(app.state, caption)))
                assert app.process.wait(timeout=10) == 0
            else:
                app.send("menu", str(menu_id(app.state, caption)))
                unchanged(before, app.state)
            child = wait_child(children, previous)
            destination = root / "child.txt"
            child_before = dict(child.state)
            child.send("save", str(destination))
            saved = destination.read_bytes()
            record = {
                "order": args.order,
                "transition": args.transition,
                "parent": before,
                "child": child_before,
                "source_hex": source_bytes.hex(),
                "expected_hex": SAVED[args.order].hex(),
                "saved_hex": saved.hex(),
            }
            (args.evidence / root.name / "handoff.json").write_text(json.dumps(record, indent=2), encoding="utf8")
            assert saved == SAVED[args.order], record
            unchanged(before, child_before)
            assert source.read_bytes() == source_bytes
            child.close()
            if args.transition == "new-window":
                destination = root / "parent.txt"
                app.send("save", str(destination))
                assert destination.read_bytes() == SAVED[args.order]
                assert source.read_bytes() == source_bytes
                app.close()
        except BaseException as error:
            failure = error
            raise
        finally:
            stop_scene(executable, previous_pids, (app, child), failure, "Owned BOM-less UTF-16 handoff cleanup")
    print(f"PASS: seven-bit source retains BOM-less {encoding} in {args.transition} and exact saved bytes", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    parser.add_argument("--order", required=True, choices=FORMATS)
    parser.add_argument("--transition", required=True, choices=("new-window", "restart"))
    run(parser.parse_args())
