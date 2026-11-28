"""Freeze untouched pinned script-language controls on an owned private desktop."""

import argparse
import ctypes as c
import hashlib
import json
import shutil
from ctypes import wintypes as w
from pathlib import Path

import original_host as host

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--exe", type=Path, required=True)
parser.add_argument("--output", type=Path, required=True)
args = parser.parse_args()
output = args.output.resolve()
output.mkdir(parents=True, exist_ok=True)
portable = output / "original-portable"
portable.mkdir()
executable = portable / "Notepad4.exe"
shutil.copy2(args.exe, executable)
(portable / "Notepad4.ini").write_text(
    "[Settings]\nSaveSettings=0\nWordWrap=0\nDetectIndentation=0\n"
    "AutoCompleteOption=7\nAutoCIgnoreCase=0\nLaTeXInputMethod=0\n",
    encoding="utf-16",
)

fixtures = [
    (
        "complete.swift",
        "/* outer 界 /* nested */ end */\n#if DEBUG\n@available(iOS 17, *)\n"
        "struct Box<T: Equatable> {\n    let value: T\n    func show(_ name: String) {\n"
        '        let text = "hello ' + chr(92) + '(name) 界"\n'
        '        let raw = #"raw ' + chr(92) + '#(name)"#\n'
        '        let multi = """\nhello 界\n"""\n'
        "        let expr = /[a-z]+/\n        let rawExpr = #/a+b/#\n"
        "        print(text)\n    }\n}\n#endif\n",
        "/* nested",
    ),
    ("incomplete.swift", 'struct Sample {\n    let text = #"unfinished 界 ' + chr(92) + "#(name\n", '#"'),
    (
        "complete.zig",
        "//! top documentation 界\n/// function documentation\n"
        'const std = @import("std");\nconst Item = struct {\n    value: u32,\n'
        "    fn run() void {\n        const text = "
        + chr(92) * 2
        + "multiline 界\n            "
        + chr(92) * 2
        + "continued\n;\n"
        "        const letter = '" + chr(92) + "x41';\n        const n: u32 = 0xFF + 1_000;\n"
        '        std.debug.print("{s} {d:0>4} {{}}", .{text, n});\n    }\n};\n',
        "@import",
    ),
    ("incomplete.zig", 'fn run() void {\n    const text = "unfinished ' + chr(92) + "u{12\n界\n", '"unfinished'),
]
completions = [
    ("Swift Source", "swift", "prin", 0),
    ("Swift Source", "swift", "@avai", 0),
    ("Swift Source", "swift", "#avail", 0),
    ("Swift Source", "swift", "Equat", 0),
    ("Swift Source", "swift", "pri", ord("n")),
    ("Zig Source", "zig", "@impo", 0),
    ("Zig Source", "zig", "prin", 0),
    ("Zig Source", "zig", "compt", 0),
    ("Zig Source", "zig", "pri", ord("n")),
]
characters = [
    ("Swift Source", "swift", "let value = ", ord("(")),
    ("Swift Source", "swift", "let value = ", ord('"')),
    ("Swift Source", "swift", "let value: Array", ord("<")),
    ("Swift Source", "swift", 'let value = #"raw' + chr(92), ord('"')),
    ("Swift Source", "swift", "func run() {", 13),
    ("Swift Source", "swift", "/*", 13),
    ("Swift Source", "swift", "/* outer /* nested */", 13),
    ("Zig Source", "zig", "const value = ", ord("(")),
    ("Zig Source", "zig", "const value = ", ord('"')),
    ("Zig Source", "zig", "const value = ", ord("'")),
    ("Zig Source", "zig", "const value = " + chr(92) * 2 + "raw" + chr(92), ord('"')),
    ("Zig Source", "zig", "fn run() void {", 13),
    ("Zig Source", "zig", "// comment", 13),
]

user = host.user
user.CreateDesktopW.argtypes = [w.LPCWSTR, w.LPCWSTR, c.c_void_p, w.DWORD, w.DWORD, c.c_void_p]
user.CreateDesktopW.restype = w.HANDLE
user.CloseDesktop.argtypes = [w.HANDLE]
user.GetMenu.argtypes = [w.HWND]
user.GetMenu.restype = w.HMENU
user.GetMenuState.argtypes = [w.HMENU, w.UINT, w.UINT]
desktop_name = "wxnotepad-original-swift-zig-304"
desktop = user.CreateDesktopW(desktop_name, None, None, 0, 0x10000000, None)
assert desktop


def candidates(app):
    words = []
    previous = -1
    while app.send(2102):
        index = app.send(2445)
        if index == previous:
            break
        previous = index
        size = app.send(2610, 0, app.memory)
        buffer = c.create_string_buffer(size + 1)
        assert host.kernel.ReadProcessMemory(app.handle, app.memory, buffer, size + 1, None)
        words.append(buffer.value)
        user.SendMessageW(app.editor, 0x100, 0x28, 0)
    return words


def command(app, identifier, rectangle):
    if not rectangle:
        app.command(identifier)
        return 0
    dialogs = app.command_dialogs(
        identifier, desktop, host.visible_dialog_button, "original rectangle command completed"
    )
    return len(dialogs)


states = []
operations = []
try:
    for filename, text, token in fixtures:
        raw = text.encode("utf-8")
        path = portable / filename
        path.write_bytes(raw)
        app = host.Original(path, executable, desktop, desktop_name)
        try:
            position = raw.index(token.encode())
            for stage in ["base", "edit", "undo", "redo"]:
                if stage == "edit":
                    app.send(2175)
                    app.send(2645, position, 1)
                elif stage == "undo":
                    app.send(2176)
                elif stage == "redo":
                    app.send(2011)
                app.send(4003, 0, -1)
                data = app.text()
                states.append(
                    [
                        filename,
                        stage,
                        str(position),
                        data.hex(),
                        bytes(app.send(2038, index) & 255 for index in range(len(data))).hex(),
                        ",".join(str(app.send(2223, line)) for line in range(app.send(2154))),
                        ",".join(str(app.send(2093, line)) for line in range(app.send(2154))),
                    ]
                )
        finally:
            app.close()
    cases = [("completion", *case, None, False, 0) for case in completions]
    cases += [("character", *case, None, False, 0) for case in characters]
    for scheme, extension in [("Swift Source", "swift"), ("Zig Source", "zig")]:
        for kind in ["Toggle Line Comment", "Toggle Block Comment"]:
            for readonly, mode in [(False, 0), (True, 0), (False, 1)]:
                cases.append((kind, scheme, extension, "call()\nnext()\n", 0, 0, readonly, mode))
    for kind, scheme, extension, before, character, anchor, readonly, mode in cases:
        caret = len(before.partition("|")[0].encode("utf-8"))
        before = before.replace("|", "", 1)
        if anchor is not None:
            caret = 6
        else:
            anchor = caret
        path = portable / ("operation." + extension)
        path.write_bytes(b"\xef\xbb\xbf")
        app = host.Original(path, executable, desktop, desktop_name)
        try:
            raw = before.encode("utf-8")
            app.reset(raw, anchor, caret)
            app.send(2422, mode)
            if mode:
                app.send(2590, anchor)
                app.send(2588, caret)
            app.send(2171, int(readonly))
            app.send(4003, 0, -1)
            notices = 0
            enabled = True
            if character == 13:
                app.send(2329)  # SCI_NEWLINE is the actual Enter editing command.
            elif character:
                user.SendMessageW(app.editor, 0x102, character, 0)
            else:
                identifier = {"completion": 40373, "Toggle Line Comment": 40354, "Toggle Block Comment": 40355}[kind]
                menu = user.GetMenu(app.hwnd)
                user.SendMessageW(app.hwnd, 0x116, menu, 0)  # WM_INITMENU updates the original command state.
                enabled = not (user.GetMenuState(menu, identifier, 0) & 3)
                if enabled:
                    notices = command(app, identifier, bool(mode))
            changed = app.state()
            items = candidates(app)
            if items and kind == "completion":
                app.send(2108, 0, app.put(items[0] + b"\0"))
                user.SendMessageW(app.editor, 0x100, 0x0D, 0)
            confirmed = app.state()
            app.send(2101)
            app.send(2176)
            undo = app.state()
            app.send(2011)
            redo = app.state()
            operations.append(
                [
                    scheme,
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
            )
            print(scheme, kind, repr(before), character, [item.decode() for item in items], flush=True)
        finally:
            app.close()
finally:
    user.CloseDesktop(desktop)

for name, rows in [("swift_zig_reference.tsv", states), ("swift_zig_operations_reference.tsv", operations)]:
    (output / name).write_text(
        "# Frozen untouched Notepad4 89b8b36; capture_swift_zig.py.\n"
        + "\n".join("\t".join(row) for row in rows)
        + "\n",
        encoding="utf-8",
        newline="\n",
    )
(output / "provenance.json").write_text(
    json.dumps(
        {
            "revision": "89b8b36e0ee2c23f73be922315f17261ccfbbe1a",
            "executable": str(args.exe.resolve()),
            "executable_sha256": hashlib.sha256(executable.read_bytes()).hexdigest(),
            "capture_sha256": hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
            "style_states": len(states),
            "operations": len(operations),
        },
        indent=2,
    )
    + "\n",
    encoding="utf-8",
)
print("PASS: captured", len(states), "original style/fold states and", len(operations), "operations")
