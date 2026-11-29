"""Freeze all newly delivered schemes using the independent pinned GUI binary.

One private original editor is reused per scheme for its two syntax samples and
editing operations. Every base scheme is selected explicitly with /s; dialects
add the original Scheme command. No clipboard or host foreground is used.
"""

import argparse
import ctypes as c
import hashlib
import json
import shutil
from ctypes import wintypes as w
from pathlib import Path

from all_schemes_samples import DIALECTS, SAMPLES
from script_language_capture import candidates, command

REVISION = "89b8b36e0ee2c23f73be922315f17261ccfbbe1a"
EXECUTABLE_SHA256 = "c4ae363348fe833b39c9d9b77f1f0b85565f140f7c5e52c51a0b91cf896227d9"
GROUP_SIZE = 10

EXTRA_CHARACTERS = {
    11: [("var item:Vector", ord("<"))],
    7: [('auto text = r"escape\\', ord('"'))],
    41: [("value = 4_", ord("'"))],
    5: [("Vector", ord("<"))],
    40: [("function demo()", 13), ("if x", 13)],
    66: [("function demo()", 13)],
}

# Existing schemes whose shared indentation branches are extended by this batch.
INDENTATION = [
    (37, "Bash", "Shell Script", 40726, ["if test -f file; then", "for value in a b; do"]),
    (37, "C Shell", "Shell Script", 40727, ["if ( $value ) then"]),
    (46, "CMake", "CMake Script", 0, ["if(ENABLED)", "function(demo)"]),
    (34, "Lua", "Lua Script", 0, ["function demo()", "if value then"]),
    (28, "SQL Query", "SQL Query", 0, ["BEGIN TRANSACTION", "IF condition"]),
]

# Manual keywords and punctuation prefixes exercise original language lists.
PREFIXES = {
    78: ["*HEA"],
    11: ["funct"],
    55: [".cla"],
    77: ["*DO"],
    23: ["mo"],
    8: ["dra"],
    39: ["#incl", "@AutoItVer"],
    87: ["Tri"],
    51: ["BEG"],
    79: ["blockd"],
    85: ["@Over"],
    9: [".meth"],
    94: ["retu"],
    49: ["ServerNa"],
    7: ["#li", "@sa"],
    73: ["@over"],
    19: ["defm"],
    18: ["-mod"],
    22: ["#i", "/// <sum| "],
    41: ["prog"],
    72: ["execu"],
    16: ["implem"],
    53: ["digra", "digraph { a [label=<TAB| "],
    13: ["def"],
    84: ["modu"],
    12: ["#i", "/** @par| "],
    47: ["#i", "AppName={#| "],
    52: ["ru"],
    66: ["@ass"],
    42: ["\\beg"],
    58: ["defu"],
    60: ["defi"],
    64: ["Modu"],
    40: ["funct"],
    81: ["pro"],
    56: ["$INST"],
    83: ["modu"],
    24: ["prog"],
    29: ["<?php $GLOB", "<?php /** @par| "],
    20: ["#i"],
    63: ["funct"],
    74: ["#incl"],
    5: ["DIAL"],
    65: ["%mac"],
    14: ["@anno", "/** @par| "],
    57: ["@chap"],
    17: ["#le"],
    30: ["Func"],
    44: ["$disp", "`def"],
    43: ["`i", "signal'ev"],
    59: ["funct"],
    21: ["#I"],
    70: ["(mod"],
    86: ["Crea"],
}


def schemes():
    result = [
        dict(id=identity, name=name, complete=complete, incomplete=incomplete, command=0)
        for identity, name, complete, incomplete in SAMPLES
    ]
    result += [
        dict(id=identity, name=name, complete=complete, incomplete=incomplete, command=identifier)
        for identity, name, identifier, complete, incomplete in DIALECTS
    ]
    return result


def reset(app, raw, anchor, caret):
    # Match a fresh original editor's independent selection-history reset.
    history = app.send(2783)
    app.send(2782, 0)
    app.reset(raw, anchor, caret)
    app.send(2782, history)
    app.send(2031, 0)  # SCI_SETEOLMODE: CRLF as in a fresh Windows editor.


def operation(
    host, app, desktop, scheme, kind, before, character=0, anchor=None, readonly=False, mode=0, selection=None
):
    caret = len(before.partition("|")[0].encode("utf-8"))
    raw = before.replace("|", "", 1).encode("utf-8")
    if anchor is None:
        anchor = caret
    else:
        caret = 6
    if selection is not None:
        anchor, caret = selection
    app.send(2101)
    reset(app, raw, anchor, caret)
    app.send(2422, mode)
    if mode:
        app.send(2590, anchor)
        app.send(2588, caret)
    app.send(2171, int(readonly))
    app.send(4003, 0, -1)
    notices = 0
    enabled = True
    if character == 13:
        app.send(2329)
    elif character:
        host.user.SendMessageW(app.editor, 0x102, character, 0)
    else:
        identifier = {"completion": 40373, "Toggle Line Comment": 40354, "Toggle Block Comment": 40355}[kind]
        menu = host.user.GetMenu(app.hwnd)
        host.user.SendMessageW(app.hwnd, 0x116, menu, 0)
        enabled = not (host.user.GetMenuState(menu, identifier, 0) & 3)
        if enabled:
            notices = command(host, app, identifier, bool(mode), desktop)
    changed = app.state()
    items = candidates(host, app)
    if items and kind == "completion":
        app.send(2108, 0, app.put(items[0] + b"\0"))
        host.user.SendMessageW(app.editor, 0x100, 0x0D, 0)
    confirmed = app.state()
    app.send(2101)
    app.send(2176)
    undo = app.state()
    app.send(2011)
    redo = app.state()
    return [
        scheme["name"],
        kind,
        raw.hex(),
        str(character),
        changed["hex"],
        str(changed["anchor"]),
        str(changed["caret"]),
        ",".join(item.hex() for item in items),
        confirmed["hex"],
        str(confirmed["anchor"]),
        str(confirmed["caret"]),
        undo["hex"],
        redo["hex"],
        str(caret),
        str(anchor),
        str(int(readonly)),
        str(mode),
        str(notices),
        str(int(enabled)),
        str(undo["anchor"]),
        str(undo["caret"]),
        str(redo["anchor"]),
        str(redo["caret"]),
    ]


def capture(args):
    import original_host as host

    assert hashlib.sha256(args.exe.read_bytes()).hexdigest() == EXECUTABLE_SHA256, "exact pinned original binary"
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    portable = output / "original-portable"
    portable.mkdir()
    executable = portable / "Notepad4.exe"
    shutil.copy2(args.exe, executable)
    (portable / "Notepad4.ini").write_text(
        "[Settings]\nSaveSettings=0\nWordWrap=0\nDetectIndentation=0\n"
        "AutoCompleteOption=7\nAutoCIgnoreCase=0\nLaTeXInputMethod=0\n",
        encoding="utf-16",
    )
    user = host.user
    user.CreateDesktopW.argtypes = [w.LPCWSTR, w.LPCWSTR, c.c_void_p, w.DWORD, w.DWORD, c.c_void_p]
    user.CreateDesktopW.restype = w.HANDLE
    user.CloseDesktop.argtypes = [w.HANDLE]
    user.GetMenu.argtypes = [w.HWND]
    user.GetMenu.restype = w.HMENU
    user.GetMenuState.argtypes = [w.HMENU, w.UINT, w.UINT]
    desktop_name = "wxnotepad-original-all-schemes"
    desktop = user.CreateDesktopW(desktop_name, None, None, 0, 0x10000000, None)
    assert desktop
    groups = [([], []) for _ in range((len(schemes()) + GROUP_SIZE - 1) // GROUP_SIZE)]
    observed = []
    try:
        for index, scheme in enumerate(schemes()):
            styles, operations = groups[index // GROUP_SIZE]
            base = next(sample for sample in SAMPLES if sample[0] == scheme["id"])
            app = host.Original(None, executable, desktop, desktop_name, arguments=("/s", base[1]))
            try:
                if scheme["command"]:
                    app.command(scheme["command"])
                observed.append(
                    {
                        "scheme_id": scheme["id"],
                        "name": scheme["name"],
                        "original_s_argument": base[1],
                        "original_command": scheme["command"],
                        "lexer": app.send(4002),
                        "group": index // GROUP_SIZE,
                    }
                )
                print("Capturing", scheme["id"], scheme["name"], "lexer", app.send(4002), flush=True)
                for sample in ["complete", "incomplete"]:
                    raw = scheme[sample].encode("utf-8")
                    position = next(n for n, value in enumerate(raw) if value < 128)
                    # Delete an ASCII syntax byte, never part of a UTF-8 scalar.
                    reset(app, raw, 0, 0)
                    for stage in ["base", "edit", "undo", "redo"]:
                        if stage == "edit":
                            app.send(2645, position, 1)
                        elif stage == "undo":
                            app.send(2176)
                        elif stage == "redo":
                            app.send(2011)
                        app.send(4003, 0, -1)
                        data = app.text()
                        styles.append(
                            [
                                f"{scheme['id']}|{scheme['name']}|{sample}",
                                stage,
                                str(position),
                                data.hex(),
                                bytes(app.send(2038, n) & 255 for n in range(len(data))).hex(),
                                ",".join(str(app.send(2223, n)) for n in range(app.send(2154))),
                                ",".join(str(app.send(2093, n)) for n in range(app.send(2154))),
                            ]
                        )
                for prefix in PREFIXES.get(scheme["id"], ["sampleValue sampleV"]):
                    operations.append(operation(host, app, desktop, scheme, "completion", prefix))
                for before, character in [
                    ("value = ", ord('"')),
                    ("call", ord("(")),
                    (scheme["complete"].rstrip().rsplit("\n", 1)[0], 13),
                ]:
                    operations.append(operation(host, app, desktop, scheme, "character", before, character))
                for before, character in EXTRA_CHARACTERS.get(scheme["id"], []):
                    operations.append(operation(host, app, desktop, scheme, "character", before, character))
                for kind in ["Toggle Line Comment", "Toggle Block Comment"]:
                    for readonly, mode in [(False, 0), (True, 0), (False, 1)]:
                        operations.append(
                            operation(
                                host,
                                app,
                                desktop,
                                scheme,
                                kind,
                                "call()\nnext()\n",
                                anchor=0,
                                readonly=readonly,
                                mode=mode,
                            )
                        )
                if scheme["id"] in {39, 42, 74, 57, 40}:
                    added = operation(host, app, desktop, scheme, "Toggle Block Comment", "alpha\n", selection=(0, 6))
                    operations.append(added)
                    operations.append(
                        operation(
                            host,
                            app,
                            desktop,
                            scheme,
                            "Toggle Block Comment",
                            bytes.fromhex(added[4]).decode("utf-8"),
                            selection=(int(added[5]), int(added[6])),
                        )
                    )
            finally:
                app.close()
        for identity, name, original_name, identifier, inputs in INDENTATION:
            app = host.Original(None, executable, desktop, desktop_name, arguments=("/s", original_name))
            try:
                if identifier:
                    app.command(identifier)
                for before in inputs:
                    groups[-1][1].append(operation(host, app, desktop, {"name": name}, "character", before, 13))
            finally:
                app.close()
    finally:
        user.CloseDesktop(desktop)
    files = {}
    for group, (styles, operations) in enumerate(groups):
        for kind, rows in [("styles", styles), ("operations", operations)]:
            name = f"all_schemes_{kind}_{group}.tsv"
            data = (
                f"# Frozen independent Notepad4 {REVISION}; capture_all_schemes.py.\n"
                + "\n".join("\t".join(row) for row in rows)
                + "\n"
            )
            (output / name).write_text(data, encoding="utf-8", newline="\n")
            files[name] = {"rows": len(rows), "sha256": hashlib.sha256(data.encode()).hexdigest()}
    provenance = {
        "revision": REVISION,
        "executable": str(args.exe.resolve()),
        "executable_sha256": EXECUTABLE_SHA256,
        "schemes": observed,
        "files": files,
        "sources": {
            path.name: hashlib.sha256(path.read_bytes()).hexdigest()
            for path in [
                Path(__file__),
                Path(__file__).with_name("all_schemes_samples.py"),
                Path(host.__file__),
                Path(__file__).with_name("script_language_capture.py"),
            ]
        },
    }
    (output / "all_schemes_provenance.json").write_text(json.dumps(provenance, indent=2) + "\n", encoding="utf-8")
    print("PASS:", len(observed), "explicitly selected original schemes captured", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    capture(parser.parse_args())
