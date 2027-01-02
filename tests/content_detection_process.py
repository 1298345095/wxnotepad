"""NoAutoDetection stages and load-only lifecycle through independently launched applications."""

import argparse
import csv
import json
import os
import shutil
import sys
import tempfile
import time
from pathlib import Path

from startup_csv_process import snapshot_styled_caret
from support.app_package import bundle_application, environment, menu_id
from support.observed_app import Process, wait_child

LANGUAGES = {"en": 1033, "zh_CN": 2052, "zh_TW": 1028}
JSON_BYTES = b'{\n  "key": 1\n}\n'
REFERENCE = Path(__file__).parent / "data/content_detection_reference.tsv"


def write_config(path, body="", language="en", save=False):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(
        "; retained content-detection settings\n"
        f"[Settings]\nSaveSettings={int(save)}\nWarnLineEndings=0\nFileWatchingMode=0\n"
        "UnrelatedSetting=保留\n[Settings2]\n"
        f"UILanguage={LANGUAGES[language]}\nUnrelatedFlag=keep\n" + body,
        encoding="utf-16",
        newline="\r\n",
    )


def observe(app, evidence, label, lexer, style, scheme=None, encoding="UTF-8", bom="0"):
    snapshot_styled_caret(app)
    state = {key: value for key, value in app.state.items() if not key.startswith("menu.")}
    (evidence / (label + ".json")).write_text(json.dumps(state, ensure_ascii=False, indent=2), encoding="utf-8")
    assert (state["lexer"], state["style_at_caret"]) == (str(lexer), str(style)), state
    assert (state["encoding"], state["bom"]) == (encoding, bom), state
    assert state["dirty"] == "0" and state["can_undo"] == "0" and state["can_redo"] == "0", state
    if scheme:
        assert f" | {scheme} | " in state["document_status"], state


def tracer(executable, root, evidence, scenario):
    body = "[Styles]\nAutoSelect=0\n" if scenario == "auto-select" else "NoAutoDetection=1\n"
    write_config(executable.parent / "wxnotepad.ini", body)
    original = b"# mode: python\nreturn 42\n" if scenario == "variables" else JSON_BYTES
    expected = {
        "tracer": (1, 0, "Plain Text"),
        "variables": (2, 1, "Python"),
        "auto-select": (120, 3, "JSON"),
        "dos": (1, 0, "ANSI Art"),
    }[scenario]
    target = root / ("mode.unknown" if scenario == "variables" else "json.unknown")
    target.write_bytes(original)
    app = Process(
        executable,
        root / "app",
        environment(executable, root / "children"),
        startup=target,
        arguments=("-e", "ibm437") if scenario == "dos" else (),
    )
    try:
        observe(app, evidence, scenario, *expected, encoding="CP437" if scenario == "dos" else "UTF-8")
        app.send("save")
        assert target.read_bytes() == original
        app.close()
    finally:
        app.stop()


def mode_association(executable, root, evidence):
    # Pinned original review capture: canonical Web Source Code, with JavaScript
    # style 70 on Response; filename associations may select another ASP dialect.
    write_config(executable.parent / "wxnotepad.ini", "NoAutoDetection=1\n")
    target = root / "mode.unknown"
    original = b'// mode: asp\n<% Response.Write("x") %>\n'
    target.write_bytes(original)
    app = Process(
        executable,
        root / "mode-association",
        environment(executable, root / "children"),
        startup=target,
        arguments=("-g", "2,4"),
    )
    try:
        observe(app, evidence, "mode-association", 4, 70, "Web Source Code")
        assert app.state["caret_position"] == "16" and app.state["scheme_override"] == ""
        app.send("save")
        assert target.read_bytes() == original
        app.close()
    finally:
        app.stop()


def mode_prefix(executable, root, evidence):
    # Pinned original captures resolve Power by original lexer order. ID20
    # favors PowerBuilder; ID38 reverses the choice to PowerShell.
    cases = (
        ("powerbuilder-favorite", "20", 214, 15, "PowerBuilder Source"),
        ("default-order", "", 214, 15, "PowerBuilder Source"),
        ("powershell-favorite", "38", 88, 21, "PowerShell Script"),
    )
    target = root / "power.unknown"
    original = b"// mode: Power\nreturn 42\n"
    target.write_bytes(original)
    for label, favorites, lexer, style, scheme in cases:
        write_config(
            executable.parent / "wxnotepad.ini",
            f"NoAutoDetection=1\n[Styles]\nFavoriteSchemes={favorites}\n",
        )
        app = Process(
            executable,
            root / label,
            environment(executable, root / "children"),
            startup=target,
            arguments=("-g", "2,1"),
        )
        try:
            observe(app, evidence, label, lexer, style, scheme)
            assert app.state["caret_position"] == "15" and app.state["scheme_override"] == ""
            app.send("save")
            assert target.read_bytes() == original
            app.close()
        finally:
            app.stop()


def stages(executable, root, evidence):
    with REFERENCE.open(encoding="utf-8") as stream:
        reference = list(csv.DictReader((line for line in stream if not line.startswith("#")), delimiter="\t"))
    for disabled in (False, True):
        rows = [row for row in reference if bool(int(row["no_auto"])) == disabled]
        write_config(executable.parent / "wxnotepad.ini", f"NoAutoDetection={int(disabled)}\n")
        target = root / rows[0]["filename"]
        target.write_bytes(bytes.fromhex(rows[0]["hex"]))
        app = Process(
            executable, root / f"stages-{disabled}", environment(executable, root / "children"), startup=target
        )
        try:
            for index, row in enumerate(rows):
                target = root / row["filename"]
                original = bytes.fromhex(row["hex"])
                target.write_bytes(original)
                if index:
                    app.send("open", str(target))
                observe(
                    app,
                    evidence,
                    f"stage-{disabled}-{index}",
                    row["lexer"],
                    bytes.fromhex(row["styles"])[0],
                    row["port_scheme"],
                )
                assert app.state["scheme_override"] == ""
                app.send("save")
                assert target.read_bytes() == original
            app.close()
        finally:
            app.stop()
    # Independent literal stage combinations from pinned Style_SetLexerFromFile.
    cases = (
        ("NoAutoDetection=1\nNoCGIGuess=1\n", "unknown", b"#!/usr/bin/env python3\nreturn 42\n", 1, 0),
        ("NoAutoDetection=1\nNoCGIGuess=1\n", "known.py", b"#!/usr/bin/env python3\nreturn 42\n", 2, 1),
        ("NoAutoDetection=1\nNoHTMLGuess=1\n", "markup.unknown", b"<root/>\n", 1, 0),
        ("NoAutoDetection=1\nNoHTMLGuess=1\n", "html.unknown", b"<html/>\n", 4, 1),
        ("NoAutoDetection=1\nNoFileVariables=1\n", "mode.unknown", b"# mode: python\nreturn 42\n", 1, 0),
        ("NoAutoDetection=1\nNoEncodingTags=1\n", "mode.unknown", b"# mode: python\nreturn 42\n", 2, 1),
        ("[Styles]\nAutoSelect=0\n", ".unknown", JSON_BYTES, 120, 3),
        ("NoAutoDetection=1\n[Styles]\nAutoSelect=0\n", ".unknown", JSON_BYTES, 1, 0),
        ("NoAutoDetection=1\n[Styles]\nAutoSelect=0\n", "mode.txt", b"# mode: python\nreturn 42\n", 2, 1),
    )
    for index, (body, filename, original, lexer, style) in enumerate(cases):
        write_config(executable.parent / "wxnotepad.ini", body)
        target = root / filename
        target.write_bytes(original)
        app = Process(
            executable, root / f"combined-{index}", environment(executable, root / "children"), startup=target
        )
        try:
            observe(app, evidence, f"combined-{index}", lexer, style)
            assert target.read_bytes() == original
            app.close()
        finally:
            app.stop()


def settings_lifecycle(executable, root, evidence, language):
    config = executable.parent / "wxnotepad.ini"
    target = root / "settings.unknown"
    target.write_bytes(JSON_BYTES)
    (root / "children").mkdir()
    env = environment(executable, root / "children", language)
    # Obtain command identities from a real English menu, then use those same
    # menu commands in each delivered language.
    write_config(config)
    app = Process(executable, root / "english-commands", env, startup=target)
    try:
        identities = {name: menu_id(app.state, name) for name in ("Save Settings Now", "Restart")}
        app.close()
    finally:
        app.stop()
    for index, (body, lexer, style) in enumerate(
        (
            ("", 120, 3),
            ("NoAutoDetection=1\n", 1, 0),
            ("NoAutoDetection=0suffix\n", 120, 3),
            ("NoAutoDetection=1suffix\n", 1, 0),
            ("NoAutoDetection=invalid\n", 120, 3),
            ("NoAutoDetection=2\n", 120, 3),
            ("[Settings]\nNoAutoDetection=1\n", 120, 3),
        )
    ):
        write_config(config, body, language)
        app = Process(executable, root / f"boolean-{index}", env, startup=target)
        try:
            observe(app, evidence, f"boolean-{index}", lexer, style)
            if language == "zh_CN":
                assert "文件" in app.state["menu_top.0.label"]
            elif language == "zh_TW":
                assert "檔案" in app.state["menu_top.0.label"]
            app.choose(identities["Save Settings Now"])
            app.close()
        finally:
            app.stop()
        saved = config.read_text(encoding="utf-16")
        assert "UnrelatedSetting=保留" in saved and "UnrelatedFlag=keep" in saved, saved
        assert ("NoAutoDetection=" in saved) == ("NoAutoDetection=" in body), saved
        if body:
            assert body.strip() in saved.replace("\r\n", "\n"), saved
        app = Process(executable, root / f"boolean-reopen-{index}", env, startup=target)
        try:
            observe(app, evidence, f"boolean-reopen-{index}", lexer, style)
            app.close()
        finally:
            app.stop()
    # Actual default-file import and Restart retain original load-only fields.
    config.unlink()
    seed = executable.parent / "wxnotepad.ini-default"
    body = "NoAutoDetection=1suffix\nNoCGIGuess=1suffix\nNoHTMLGuess=1suffix\nNoFileVariables=0suffix\n"
    write_config(seed, body, language, save=True)
    app = Process(executable, root / "import", env, startup=target)
    child = None
    try:
        observe(app, evidence, "import", 1, 0)
        app.choose(identities["Save Settings Now"])
        before = set(folder.name for folder in (root / "children").iterdir())
        app.begin("menu", str(identities["Restart"]))
        assert app.process.wait(timeout=10) == 0
        child = wait_child(root / "children", before)
        observe(child, evidence, "restart", 1, 0)
        assert Path(child.state["document_path"]) == target
        child.close()
    finally:
        app.stop()
        if child:
            child.stop()
    saved = config.read_text(encoding="utf-16")
    for line in body.splitlines():
        assert line in saved, saved
    assert target.read_bytes() == JSON_BYTES


def installed(executable, root, evidence, windows=False):
    if sys.platform == "win32":
        assert windows, "the Windows installed scenario runs only in the explicitly selected disposable user/VM"
        parent = root / "WinGet-installed"
        parent.mkdir()
        config = Path(os.environ["LOCALAPPDATA"]) / "wxnotepad/wxnotepad.ini"
        assert not config.exists(), "the isolated Windows user starts without a wxnotepad.ini"
    else:
        parent = Path("/opt/wxnotepad-file-workflows-test")
        assert parent.is_dir() and os.access(parent, os.W_OK), "existing isolated installed-app test prefix is required"
        config = root / "xdg/wxnotepad/wxnotepad.ini"
    with tempfile.TemporaryDirectory(prefix="content-detection-", dir=parent) as name:
        package = Path(name) / "artifact"
        shutil.copytree(executable.parent, package)
        installed_executable = package / executable.name
        adjacent = package / "wxnotepad.ini"
        write_config(adjacent, "NoAutoDetection=0\n")
        decoy = adjacent.read_bytes()
        write_config(package / "wxnotepad.ini-default", "NoAutoDetection=1suffix\n")
        env = environment(installed_executable, root / "children")
        if sys.platform != "win32":
            env["XDG_CONFIG_HOME"] = str(config.parent.parent)
        target = root / "installed.unknown"
        target.write_bytes(JSON_BYTES)
        for index in range(2):
            app = Process(installed_executable, root / f"installed-{index}", env, startup=target)
            try:
                observe(app, evidence, f"installed-{index}", 1, 0)
                app.choose(menu_id(app.state, "Open wxnotepad.ini"))
                assert Path(app.state["document_path"]) == config, app.state["document_path"]
                app.send("open", str(target))
                observe(app, evidence, f"installed-reopen-{index}", 1, 0)
                app.choose(menu_id(app.state, "Save Settings Now"))
                app.close()
            finally:
                app.stop()
            assert adjacent.read_bytes() == decoy
            saved = config.read_text(encoding="utf-16")
            assert "NoAutoDetection=1suffix" in saved and "UnrelatedFlag=keep" in saved
        assert target.read_bytes() == JSON_BYTES
        (evidence / "user-config.ini").write_bytes(config.read_bytes())
        if sys.platform == "win32":
            config.unlink()


def encodings(executable, root, evidence):
    text = '{\n  "key": "café"\n}\n'
    formats = (
        ("utf8-bom", b"\xef\xbb\xbf" + text.encode("utf-8"), "UTF-8", "1", ()),
        ("utf16", b"\xff\xfe" + text.encode("utf-16-le"), "UTF-16LE", "1", ()),
        ("cp1252", text.encode("cp1252"), "CP1252", "0", ("-e", "windows1252")),
    )
    for disabled in (False, True):
        write_config(executable.parent / "wxnotepad.ini", f"NoAutoDetection={int(disabled)}\n")
        for name, original, encoding, bom, source in formats:
            target = root / (name + ".unknown")
            target.write_bytes(original)
            app = Process(
                executable,
                root / f"encoding-{disabled}-{name}",
                environment(executable, root / "children"),
                startup=target,
                arguments=source,
            )
            try:
                observe(
                    app,
                    evidence,
                    f"encoding-{disabled}-{name}",
                    1 if disabled else 120,
                    0 if disabled else 3,
                    encoding=encoding,
                    bom=bom,
                )
                assert app.state["length"] == str(len(text.encode("utf-8")))
                app.send("save")
                assert target.read_bytes() == original
                app.close()
            finally:
                app.stop()
        target = root / "explicit.unknown"
        original = formats[1][1]
        target.write_bytes(original)
        app = Process(
            executable,
            root / f"explicit-{disabled}",
            environment(executable, root / "children"),
            startup=target,
            arguments=("-s", "python"),
        )
        try:
            observe(app, evidence, f"explicit-{disabled}", 2, 10, encoding="UTF-16LE", bom="1")
            assert app.state["scheme_override"] == "Python"
            app.send("save")
            assert target.read_bytes() == original
            app.close()
        finally:
            app.stop()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", type=Path)
    parser.add_argument("--prebuilt-package", action="store_true")
    parser.add_argument("--windows-installed", action="store_true")
    parser.add_argument("--evidence", type=Path)
    parser.add_argument(
        "--scenario",
        choices=(
            "tracer",
            "variables",
            "auto-select",
            "dos",
            "mode-association",
            "mode-prefix",
            "stages",
            "settings",
            "installed",
            "encodings",
        ),
        default="tracer",
    )
    parser.add_argument("--language", choices=tuple(LANGUAGES), default="en")
    args = parser.parse_args()
    if not args.prebuilt_package and args.cmake_dir is None:
        parser.error("--cmake-dir is required unless consuming a frozen --prebuilt-package")
    report_root = args.cmake_dir or args.executable.resolve().parent
    evidence = (
        args.evidence or report_root / "Testing/Temporary/content-detection" / f"{args.scenario}-{time.time_ns()}"
    )
    evidence.mkdir(parents=True, exist_ok=False)
    with tempfile.TemporaryDirectory(prefix="wxnotepad-content-detection-") as name:
        root = Path(name).resolve()
        if args.prebuilt_package:
            package = root / "bundle/artifact"
            shutil.copytree(args.executable.resolve().parent, package)
            executable = package / args.executable.name
        else:
            executable = bundle_application(args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle")
        if args.scenario == "mode-association":
            mode_association(executable, root, evidence)
        elif args.scenario == "mode-prefix":
            mode_prefix(executable, root, evidence)
        elif args.scenario == "stages":
            stages(executable, root, evidence)
        elif args.scenario == "settings":
            settings_lifecycle(executable, root, evidence, args.language)
        elif args.scenario == "installed":
            installed(executable, root, evidence, args.windows_installed)
        elif args.scenario == "encodings":
            encodings(executable, root, evidence)
        else:
            tracer(executable, root, evidence, args.scenario)
    print(f"PASS: NoAutoDetection {args.scenario}/{args.language} selection, actual styles, bytes and lifecycle")


if __name__ == "__main__":
    main()
