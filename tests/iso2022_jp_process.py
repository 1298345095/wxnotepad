"""Three original ISO-2022-JP variants in real config, CLI and source/current handoffs."""

import argparse
import json
import tempfile
from pathlib import Path

from single_byte_encoding_process import unchanged
from support.app_package import bundle_application, environment, menu_id, settings
from support.observed_app import Process, wait_child
from support.package_processes import package_pids, stop_scene

FIXTURES = Path(__file__).parent / "fixtures/encoding_324"
# Independently observed original source-current buffer and actual disk bytes.
OBSERVATIONS = json.loads((FIXTURES / "current.json").read_text(encoding="utf8"))
ALIASES = {50220: "iso2022jp", 50221: "csiso2022jp", 50222: "iso2022jpsio"}
LANGUAGES = (
    ("en", 1033, "Restart", "Open in New Window"),
    ("zh_CN", 2052, "重新启动(T)", "在新窗口中打开(I)"),
    ("zh_TW", 1028, "重新啟動(R)", "在新視窗中開啟(I)"),
)


def run(args):
    args.evidence.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="iso2022-jp-package-") as name:
        root = Path(name)
        executable = bundle_application(
            args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle", args.evidence / root.name / "bundle"
        )
        config = executable.parent / "wxnotepad.ini"
        records = []
        for language, preference, restart, new_window in LANGUAGES:
            for case in (row for row in OBSERVATIONS if row["kind"] == "unicode-current"):
                page = case["page"]
                source = bytes.fromhex(case["source"])
                text = bytes.fromhex(case["parent"]["hex"])
                for transition, caption in (("new-window", new_window), ("restart", restart)):
                    children = root / f"children-{language}-{page}-{transition}"
                    children.mkdir()
                    previous_pids = package_pids(executable)
                    settings(
                        config,
                        preference,
                        f"DefaultEncoding={page}\nLoadASCIIasUTF8=0\nFileWatchingMode=0\n",
                        save=True,
                    )
                    path = root / f"{language}-{page}-{transition}.txt"
                    path.write_bytes(source)
                    app = Process(
                        executable,
                        root / f"app-{language}-{page}-{transition}",
                        environment(executable, children, language),
                        path,
                    )
                    child = None
                    failure = None
                    try:
                        assert app.state["encoding"] == f"CP{page}" and app.state["length"] == str(len(text)), app.state
                        assert app.state["dirty"] == "0" and app.state["bom"] == "0", app.state
                        before = dict(app.state)
                        previous = {folder.name for folder in children.iterdir()}
                        if transition == "restart":
                            app.begin("menu", str(menu_id(app.state, caption)))
                            assert app.process.wait(timeout=10) == 0
                        else:
                            app.send("menu", str(menu_id(app.state, caption)))
                            unchanged(before, app.state)
                        child = wait_child(children, previous)
                        unchanged(before, child.state)
                        assert child.process.pid != app.process.pid and path.read_bytes() == source
                        child.send("save")
                        assert path.read_bytes() == source
                        records.append(
                            {
                                "language": language,
                                "page": page,
                                "transition": transition,
                                "parent": before,
                                "child": dict(child.state),
                            }
                        )
                        child.close()
                        if transition == "new-window":
                            app.close()
                        saved = config.read_text(encoding="utf-16")
                        assert f"DefaultEncoding={page}" in saved and "UnrelatedSetting=keep" in saved
                    except BaseException as error:
                        failure = error
                        raise
                    finally:
                        stop_scene(
                            executable, previous_pids, (app, child), failure, "Owned ISO-2022-JP default cleanup"
                        )
                    print(f"PASS: {language} CP{page} persisted default {transition} and exact disk Save", flush=True)

        for case in (row for row in OBSERVATIONS if row["kind"] == "unicode-current"):
            page = case["page"]
            source = bytes.fromhex(case["source"])
            text = bytes.fromhex(case["parent"]["hex"])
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
                arguments=("-e", ALIASES[page], "--startup-encoding", "3", str(path)),
            )
            child = None
            failure = None
            try:
                before = dict(app.state)
                assert before["encoding"] == "UTF-8" and before["length"] == str(len(text)), before
                assert before["title"].startswith("*") and before["dirty"] == "0"
                previous = {folder.name for folder in children.iterdir()}
                app.send("menu", str(menu_id(app.state, "Open in New Window")))
                child = wait_child(children, previous)
                unchanged(before, app.state)
                unchanged(before, child.state, same_text=False)
                # Approved internal handoff carries the actual ISO disk source
                # separately before restoring the UTF-8 current Save format.
                assert child.state["length"] == str(len(text)), child.state
                destination = root / f"cli-{page}-child.txt"
                child.send("save", str(destination))
                assert destination.read_bytes() == text and path.read_bytes() == source
                child.close()
                destination = root / f"cli-{page}-parent.txt"
                app.send("save", str(destination))
                assert destination.read_bytes() == text and path.read_bytes() == source
                app.close()
                records.append({"page": page, "alias": ALIASES[page], "parent": before, "child": dict(child.state)})
            except BaseException as error:
                failure = error
                raise
            finally:
                stop_scene(executable, previous_pids, (app, child), failure, "Owned ISO-2022-JP CLI cleanup")
            print(f"PASS: original {ALIASES[page]} explicit source and separate UTF-8 current handoff", flush=True)
        (args.evidence / root.name / "processes.json").write_text(json.dumps(records, indent=2), encoding="utf8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    run(parser.parse_args())
