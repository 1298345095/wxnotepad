"""Capture the pinned original deletion menu and editing results on an owned desktop."""

import ctypes as c
import hashlib
import json
import os
import shutil
import sys
from ctypes import wintypes as w
from enum import IntEnum
from pathlib import Path

from original_host import Original, user


class Command(IntEnum):
    UNDO = 40300
    REDO = 40301
    DELETE_LINE_LEFT = 40319
    DELETE_LINE_RIGHT = 40320
    DELETE_WORD_LEFT = 40553
    DELETE_WORD_RIGHT = 40554


class Message(IntEnum):
    GET_SELECTION_MODE = 2423
    GET_MAIN_SELECTION = 2575
    GET_SELECTION_N_ANCHOR = 2579
    GET_SELECTION_N_CARET = 2577
    GET_SELECTION_N_ANCHOR_VIRTUAL_SPACE = 2583
    GET_SELECTION_N_CARET_VIRTUAL_SPACE = 2581
    GET_SELECTIONS = 2570
    GET_MODIFY = 2159
    CAN_UNDO = 2174
    CAN_REDO = 2016
    GET_LINE_VISIBLE = 2228
    GET_LINE_COUNT = 2154
    SHOW_LINES = 2226
    SET_MULTIPLE_SELECTION = 2563
    SET_ADDITIONAL_SELECTION_TYPING = 2565
    SET_SELECTION_MODE = 2422
    SET_RECTANGULAR_SELECTION_ANCHOR = 2590
    SET_RECTANGULAR_SELECTION_CARET = 2588
    SET_SELECTION = 2572
    ADD_SELECTION = 2573
    SET_FOLD_LEVEL = 2222
    FOLD_LINE = 2237
    SET_READ_ONLY = 2171


class Setup(IntEnum):
    STREAM = 0
    RECTANGLE = 1
    MULTIPLE_CARETS = 2
    MULTIPLE_RANGES = 3
    FOLDED = 4


WM_INITMENU = 0x116
MF_BYPOSITION = 0x400
MF_GRAYED = 1
MF_DISABLED = 2
DESKTOP_SPECIFIC_RIGHTS = 0x1FF
FOLD_LEVEL_BASE = 0x400
FOLD_LEVEL_HEADER = 0x2000
FOLD_ACTION_CONTRACT = 0
SELECTION_MODE_RECTANGLE = 1
PINNED_ORIGINAL_SHA256 = "c4ae363348fe833b39c9d9b77f1f0b85565f140f7c5e52c51a0b91cf896227d9"
COMMANDS = [Command.DELETE_LINE_LEFT, Command.DELETE_LINE_RIGHT, Command.DELETE_WORD_LEFT, Command.DELETE_WORD_RIGHT]
CASES = [
    ("empty", "", 0, 0, Setup.STREAM, False),
    ("word", "one two", 5, 5, Setup.STREAM, False),
    ("indent", " \t word\r\nnext", 3, 3, Setup.STREAM, False),
    ("line-start", "first\r\nnext", 7, 7, Setup.STREAM, False),
    ("line-end", "first\r\nnext", 5, 5, Setup.STREAM, False),
    ("empty-line", "first\r\n\r\nlast", 7, 7, Setup.STREAM, False),
    ("mixed-unicode", "中文😀 one\r\nnext\rlast\n", 11, 11, Setup.STREAM, False),
    ("reverse", "one two\r\nlast", 7, 1, Setup.STREAM, False),
    ("rectangle", "one two\r\nabc def", 1, 11, Setup.RECTANGLE, False),
    ("multiple-carets", "one two\r\nabc def", 2, 2, Setup.MULTIPLE_CARETS, False),
    ("multiple-ranges", "one two\r\nabc def", 1, 3, Setup.MULTIPLE_RANGES, False),
    ("folded", "head\r\n  hidden word\r\ntail", 4, 4, Setup.FOLDED, False),
    ("readonly-caret", "one two", 5, 5, Setup.STREAM, True),
    ("readonly-reverse", "one two", 7, 1, Setup.STREAM, True),
]


def snapshot(app):
    send = app.send
    return dict(
        text=app.text().decode("utf-8"),
        mode=send(Message.GET_SELECTION_MODE),
        main=send(Message.GET_MAIN_SELECTION),
        ranges=[
            [
                send(Message.GET_SELECTION_N_ANCHOR, i),
                send(Message.GET_SELECTION_N_CARET, i),
                send(Message.GET_SELECTION_N_ANCHOR_VIRTUAL_SPACE, i),
                send(Message.GET_SELECTION_N_CARET_VIRTUAL_SPACE, i),
            ]
            for i in range(send(Message.GET_SELECTIONS))
        ],
        modified=bool(send(Message.GET_MODIFY)),
        undo=bool(send(Message.CAN_UNDO)),
        redo=bool(send(Message.CAN_REDO)),
        visible="".join(str(send(Message.GET_LINE_VISIBLE, i)) for i in range(send(Message.GET_LINE_COUNT))),
    )


def literal(value):
    return json.dumps(value, ensure_ascii=False)


def state_literal(state):
    ranges = state["ranges"]
    assert len(ranges) <= 2
    values = [literal(state["text"]), str(state["mode"]), str(state["main"]), str(len(ranges))]
    values += [str(bool(state[key])).lower() for key in ("modified", "undo", "redo")]
    values += [literal(state["visible"])]
    values += [
        "{{"
        + ", ".join("{" + ", ".join(map(str, item)) + "}" for item in ranges + [[0, 0, 0, 0]] * (2 - len(ranges)))
        + "}}"
    ]
    return "{" + ", ".join(values) + "}"


def write_header(observations, header):
    lines = [
        "// Captured from Notepad4 89b8b36 by reference_capture/capture_delete_menu.py.",
        "#pragma once",
        "#include <array>",
        "namespace DeleteReference {",
        "struct Range { long anchor; long caret; long anchorVirtual; long caretVirtual; };",
        "struct State { const char* text; int mode; int main; int selections; bool modified; bool undo; bool redo; const char* visible; std::array<Range, 2> ranges; };",
        "struct Fixture { const char* name; const char* text; long anchor; long caret; int setup; bool readonly; int command; bool enabled; State before; State after; State undone; State redone; };",
        "// Share identical captured states without deriving any expected field.",
    ]
    states = {}
    phases = ("before", "after", "undone", "redone")
    for row in observations:
        for phase in phases:
            value = state_literal(row[phase])
            if value not in states:
                name = f"state{len(states)}"
                states[value] = name
                lines.append(f"inline constexpr State {name} = {value};")
    lines.append(f"inline constexpr std::array<Fixture, {len(observations)}> fixtures = {{{{")
    for row in observations:
        values = [
            literal(row["name"]),
            literal(row["text"]),
            str(row["anchor"]),
            str(row["caret"]),
            str(int(row["setup"])),
            str(bool(row["readonly"])).lower(),
            str(row["command"]),
            str(bool(row["enabled"])).lower(),
        ]
        values += [states[state_literal(row[key])] for key in phases]
        lines.append("    {" + ", ".join(values) + "},")
    lines += ["}};", "} // namespace DeleteReference", ""]
    header.write_bytes("\n".join(lines).encode("utf-8"))


def main():
    source, output, header = map(Path, sys.argv[1:4])
    assert hashlib.sha256(source.read_bytes()).hexdigest() == PINNED_ORIGINAL_SHA256
    output.mkdir(parents=True, exist_ok=False)
    portable = output / "portable"
    portable.mkdir()
    executable = portable / "Notepad4.exe"
    shutil.copy2(source, executable)
    (portable / "Notepad4.ini").write_text(
        "[Settings]\nSaveSettings=0\nSelectOption=15\nWordWrap=0\nLineSelection=0\nTabWidth=4\n[Settings2]\nUILanguage=1033\n",
        encoding="utf-16",
    )
    user.CreateDesktopW.argtypes = [w.LPCWSTR, w.LPCWSTR, c.c_void_p, w.DWORD, w.DWORD, c.c_void_p]
    user.CreateDesktopW.restype = w.HANDLE
    user.CloseDesktop.argtypes = [w.HANDLE]
    user.GetMenu.argtypes = [w.HWND]
    user.GetMenu.restype = w.HMENU
    user.GetSubMenu.argtypes = [w.HMENU, c.c_int]
    user.GetSubMenu.restype = w.HMENU
    user.GetMenuStringW.argtypes = [w.HMENU, w.UINT, w.LPWSTR, c.c_int, w.UINT]
    user.GetMenuState.argtypes = [w.HMENU, w.UINT, w.UINT]
    name = "delete-menu-reference-" + str(os.getpid())
    desktop = user.CreateDesktopW(name, None, None, 0, DESKTOP_SPECIFIC_RIGHTS, None)
    assert desktop
    app = Original(None, executable, desktop, name)
    observations = []
    menus = []
    try:
        menu = user.GetMenu(app.hwnd)

        # Locate by command recursively; numeric submenu positions are not part of the probe.
        def find_menu(parent):
            for index in range(user.GetMenuItemCount(parent)):
                child = user.GetSubMenu(parent, index)
                if child:
                    found = find_menu(child)
                    if found:
                        return found
                elif user.GetMenuItemID(parent, index) == COMMANDS[0]:
                    return parent
            return None

        user.GetMenuItemCount.argtypes = [w.HMENU]
        user.GetMenuItemID.argtypes = [w.HMENU, c.c_int]
        special = find_menu(menu)
        assert special
        for index in range(user.GetMenuItemCount(special)):
            label = c.create_unicode_buffer(256)
            user.GetMenuStringW(special, index, label, len(label), MF_BYPOSITION)
            menus.append(dict(label=label.value, id=user.GetMenuItemID(special, index)))
        send = app.send
        for name, text, anchor, caret, setup, readonly in CASES:
            for command, identifier in enumerate(COMMANDS):
                app.reset(text.encode(), anchor, caret)
                send(Message.SHOW_LINES, 0, send(Message.GET_LINE_COUNT))
                send(Message.SET_MULTIPLE_SELECTION, 1)
                send(Message.SET_ADDITIONAL_SELECTION_TYPING, 1)
                if setup == Setup.RECTANGLE:
                    send(Message.SET_SELECTION_MODE, SELECTION_MODE_RECTANGLE)
                    send(Message.SET_RECTANGULAR_SELECTION_ANCHOR, anchor)
                    send(Message.SET_RECTANGULAR_SELECTION_CARET, caret)
                elif setup in (Setup.MULTIPLE_CARETS, Setup.MULTIPLE_RANGES):
                    send(Message.SET_SELECTION, caret, anchor)
                    secondary_anchor, secondary_caret = (11, 11) if setup == Setup.MULTIPLE_CARETS else (10, 12)
                    send(Message.ADD_SELECTION, secondary_caret, secondary_anchor)
                elif setup == Setup.FOLDED:
                    send(Message.SET_FOLD_LEVEL, 0, FOLD_LEVEL_BASE | FOLD_LEVEL_HEADER)
                    send(Message.SET_FOLD_LEVEL, 1, FOLD_LEVEL_BASE + 1)
                    send(Message.SET_FOLD_LEVEL, 2, FOLD_LEVEL_BASE)
                    send(Message.FOLD_LINE, 0, FOLD_ACTION_CONTRACT)
                send(Message.SET_READ_ONLY, int(readonly))
                user.SendMessageW(app.hwnd, WM_INITMENU, menu, 0)
                enabled = not bool(user.GetMenuState(menu, identifier, 0) & (MF_GRAYED | MF_DISABLED))
                before = snapshot(app)
                if setup in (Setup.MULTIPLE_CARETS, Setup.MULTIPLE_RANGES):
                    assert before["ranges"] == [[anchor, caret, 0, 0], [secondary_anchor, secondary_caret, 0, 0]]
                app.command(identifier)
                after = snapshot(app)
                if after["undo"]:
                    app.command(Command.UNDO)
                undo = snapshot(app)
                if undo["redo"]:
                    app.command(Command.REDO)
                redo = snapshot(app)
                observations.append(
                    dict(
                        name=name,
                        text=text,
                        anchor=anchor,
                        caret=caret,
                        setup=setup,
                        readonly=readonly,
                        command=command,
                        enabled=enabled,
                        before=before,
                        after=after,
                        undone=undo,
                        redone=redo,
                    )
                )
    finally:
        app.close()
        user.CloseDesktop(desktop)
    (output / "observations.json").write_text(
        json.dumps(
            dict(executable_sha256=hashlib.sha256(source.read_bytes()).hexdigest(), menu=menus, cases=observations),
            ensure_ascii=False,
            indent=2,
        )
        + "\n",
        encoding="utf-8",
    )
    write_header(observations, header)
    print(f"PASS: captured original Special menu and {len(observations)} deletion/history observations")


if __name__ == "__main__":
    main()
