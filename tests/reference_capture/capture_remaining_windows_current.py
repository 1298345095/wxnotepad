"""Capture original source/current encoding handoffs through real F9 and New Window."""

import ctypes as c
import json
import sys
import time
from ctypes import wintypes as w
from pathlib import Path

from encoding_capture import prepare_capture
from original_host import CALLBACK, Original, kernel, user


class TreeItem(c.Structure):
    _fields_ = [
        ("mask", w.UINT),
        ("item", c.c_void_p),
        ("state", w.UINT),
        ("state_mask", w.UINT),
        ("text", c.c_void_p),
        ("text_capacity", c.c_int),
        ("image", c.c_int),
        ("selected_image", c.c_int),
        ("children", c.c_int),
        ("parameter", c.c_ssize_t),
    ]


def choose_current(original, desktop, page, *, catalog_index=None):
    if catalog_index is None:
        catalog_index = {1253: 13, 1254: 14, 1255: 15, 1256: 16, 1257: 17, 1258: 18, 874: 19}[page]
    selected = []

    def answer(hwnd):
        tree = user.GetDlgItem(hwnd, 102)
        kind = c.create_unicode_buffer(100)
        user.GetClassNameW(tree, kind, len(kind))
        if kind.value != "SysTreeView32" or not user.IsWindowVisible(hwnd):
            return None

        def visit(item):
            while item:
                value = TreeItem(mask=4, item=item)
                address = original.put(bytes(value))
                assert user.SendMessageW(tree, 0x113E, 0, address)
                assert kernel.ReadProcessMemory(original.handle, address, c.byref(value), c.sizeof(value), None)
                if value.parameter == 1 + catalog_index:
                    user.SendMessageW(tree, 0x110B, 9, item)
                    selected.append(page)
                    return True
                if visit(user.SendMessageW(tree, 0x110A, 4, item)):
                    return True
                item = user.SendMessageW(tree, 0x110A, 1, item)
            return False

        assert visit(user.SendMessageW(tree, 0x110A, 0, 0))
        return 0x111, 1, 0

    dialogs = original.command_dialogs(40105, desktop, answer, "original F9 choice returned")
    assert len(dialogs) == 1 and selected == [page]


class AttachedProcess:
    def __init__(self, pid):
        self.pid = pid
        self.handle = kernel.OpenProcess(0x100000 | 0x1000, False, pid)
        assert self.handle

    def wait(self, timeout=10):
        assert kernel.WaitForSingleObject(self.handle, timeout * 1000) == 0
        kernel.CloseHandle(self.handle)
        return 0


def new_child(parent, desktop):
    found = []
    parent.command(40012)
    deadline = time.monotonic() + 15
    while not found and time.monotonic() < deadline:

        def window(hwnd, _):
            pid = w.DWORD()
            user.GetWindowThreadProcessId(hwnd, c.byref(pid))
            if pid.value == parent.process.pid:
                return True

            def control(handle, _):
                name = c.create_unicode_buffer(100)
                user.GetClassNameW(handle, name, len(name))
                if name.value == "Scintilla":
                    child = Original.__new__(Original)
                    child.hwnd, child.editor = hwnd, handle
                    child.process = AttachedProcess(pid.value)
                    found.append(child)
                return True

            user.EnumChildWindows(hwnd, CALLBACK(control), 0)
            return True

        user.EnumDesktopWindows(desktop, CALLBACK(window), 0)
        time.sleep(0.03)
    assert len(found) == 1
    child = found[0]
    assert user.WaitForInputIdle(child.process.handle, 15000) == 0
    child.open_editor_memory()
    return child


def main(samples=None, *, desktop_prefix="remaining-current-", assert_source_text=False):
    source, output = (Path(item).resolve() for item in sys.argv[1:3])
    executable, desktop, desktop_name = prepare_capture(source, output, desktop_prefix)
    config = executable.parent / "Notepad4.ini"
    config.write_text(
        config.read_text(encoding="utf-16").replace(
            "SaveSettings=0", "SaveSettings=0\nDefaultEncoding=1252\nSaveBeforeRunningTools=0"
        ),
        encoding="utf-16",
    )
    if samples is None:
        # Literal independent original byte samples used by the process acceptance.
        samples = (
            (1253, b"\xc1\xe1", "Αα"),
            (1254, b"\xd0\xfd", "Ğı"),
            (1255, b"\xe0\xfa", "את"),
            (1256, b"\xc7\xe1", "ال"),
            (1257, b"\xc0\xe0", "Ąą"),
            (1258, b"\xd5\xf5", "Ơơ"),
            (874, b"\xa1\xa2", "กข"),
        )
        samples = tuple((page, f"cp{page}", legacy + b"\r\n", text + "\r\n", None) for page, legacy, text in samples)
    rows = []
    try:
        for page, alias, legacy, text, catalog_index in samples:
            for kind in ("unicode-current", "legacy-current"):
                data = legacy if kind == "unicode-current" else text.encode()
                path = output / f"cp{page}-{kind}.txt"
                path.write_bytes(data)
                parent = Original(
                    path, executable, desktop, desktop_name, alias if kind == "unicode-current" else "utf-8"
                )
                child = None
                try:
                    if kind == "unicode-current":
                        if assert_source_text:
                            assert parent.text() == text.encode()
                        parent.command(40103)
                    else:
                        choose_current(parent, desktop, page, catalog_index=catalog_index)
                    before = parent.state()
                    child = new_child(parent, desktop)
                    after = child.state()
                    assert parent.state() == before and path.read_bytes() == data
                    child.command(40004)
                    rows.append(
                        {
                            "page": page,
                            "kind": kind,
                            "source": data.hex(),
                            "parent": before,
                            "child": after,
                            "saved": path.read_bytes().hex(),
                        }
                    )
                    print(f"Captured original CP{page} {kind} source/current handoff", flush=True)
                finally:
                    if child:
                        child.close()
                    parent.close()
    finally:
        user.CloseDesktop(desktop)
        (output / "observations.json").write_text(json.dumps(rows, ensure_ascii=True, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
