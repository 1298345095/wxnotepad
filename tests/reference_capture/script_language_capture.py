"""Freeze untouched pinned script-language controls on an owned private desktop."""

import argparse
import ctypes as c
import hashlib
import json
import shutil
from ctypes import wintypes as w
from pathlib import Path


def candidates(host, app):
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
        host.user.SendMessageW(app.editor, 0x100, 0x28, 0)
    return words


def command(host, app, identifier, rectangle, desktop):
    if not rectangle:
        app.command(identifier)
        return 0
    dialogs = app.command_dialogs(
        identifier, desktop, host.visible_dialog_button, "original rectangle command completed"
    )
    return len(dialogs)


def capture_language_reference(
    source_file,
    fixtures,
    completions,
    characters,
    schemes,
    *,
    desktop_name,
    style_reference,
    operations_reference,
    include_line_states,
):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()

    import original_host as host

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

    user = host.user
    user.CreateDesktopW.argtypes = [w.LPCWSTR, w.LPCWSTR, c.c_void_p, w.DWORD, w.DWORD, c.c_void_p]
    user.CreateDesktopW.restype = w.HANDLE
    user.CloseDesktop.argtypes = [w.HANDLE]
    user.GetMenu.argtypes = [w.HWND]
    user.GetMenu.restype = w.HMENU
    user.GetMenuState.argtypes = [w.HMENU, w.UINT, w.UINT]
    desktop = user.CreateDesktopW(desktop_name, None, None, 0, 0x10000000, None)
    assert desktop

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
                    row = [
                        filename,
                        stage,
                        str(position),
                        data.hex(),
                        bytes(app.send(2038, index) & 255 for index in range(len(data))).hex(),
                        ",".join(str(app.send(2223, line)) for line in range(app.send(2154))),
                    ]
                    if include_line_states:
                        row.append(",".join(str(app.send(2093, line)) for line in range(app.send(2154))))
                    states.append(row)
            finally:
                app.close()
        cases = [("completion", *case, None, False, 0) for case in completions]
        cases += [("character", *case, None, False, 0) for case in characters]
        for scheme, extension in schemes:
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
                    identifier = {"completion": 40373, "Toggle Line Comment": 40354, "Toggle Block Comment": 40355}[
                        kind
                    ]
                    menu = user.GetMenu(app.hwnd)
                    user.SendMessageW(app.hwnd, 0x116, menu, 0)  # WM_INITMENU updates the original command state.
                    enabled = not (user.GetMenuState(menu, identifier, 0) & 3)
                    if enabled:
                        notices = command(host, app, identifier, bool(mode), desktop)
                changed = app.state()
                items = candidates(host, app)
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

    for name, rows in [(style_reference, states), (operations_reference, operations)]:
        (output / name).write_text(
            f"# Frozen untouched Notepad4 89b8b36; {Path(source_file).name}.\n"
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
                "capture_sha256": hashlib.sha256(Path(source_file).read_bytes()).hexdigest(),
                "capture_helper_sha256": hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
                "style_states": len(states),
                "operations": len(operations),
            },
            indent=2,
        )
        + "\n",
        encoding="utf-8",
    )
    print("PASS: captured", len(states), "original style/fold states and", len(operations), "operations")
