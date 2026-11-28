"""Capture both Chinese commands and ELS/NLS capabilities from the owned original.

The fallback capture patches only the owned process's MappingGetServices export
page to return E_FAIL. The executable on disk and the host's DLL are untouched.
"""

import ctypes as c
import hashlib
import json
import os
import shutil
import sys
from ctypes import wintypes as w
from pathlib import Path

from capture_chinese_api import SAMPLES
from original_host import Original, user


class Module(c.Structure):
    _fields_ = [
        ("size", w.DWORD),
        ("id", w.DWORD),
        ("pid", w.DWORD),
        ("global_usage", w.DWORD),
        ("usage", w.DWORD),
        ("base", c.c_void_p),
        ("module_size", w.DWORD),
        ("module", w.HMODULE),
        ("name", w.WCHAR * 256),
        ("path", w.WCHAR * 260),
    ]


class UnavailableEls:
    def __init__(self, original):
        kernel = self.kernel = c.WinDLL("kernel32", use_last_error=True)
        kernel.CreateToolhelp32Snapshot.argtypes = [w.DWORD, w.DWORD]
        kernel.CreateToolhelp32Snapshot.restype = w.HANDLE
        kernel.Module32FirstW.argtypes = [w.HANDLE, c.POINTER(Module)]
        kernel.Module32NextW.argtypes = kernel.Module32FirstW.argtypes
        kernel.OpenProcess.argtypes = [w.DWORD, w.BOOL, w.DWORD]
        kernel.OpenProcess.restype = w.HANDLE
        kernel.CloseHandle.argtypes = [w.HANDLE]
        kernel.ReadProcessMemory.argtypes = [w.HANDLE, c.c_void_p, c.c_void_p, c.c_size_t, c.c_void_p]
        kernel.WriteProcessMemory.argtypes = kernel.ReadProcessMemory.argtypes
        kernel.VirtualProtectEx.argtypes = [w.HANDLE, c.c_void_p, c.c_size_t, w.DWORD, c.POINTER(w.DWORD)]
        kernel.FlushInstructionCache.argtypes = [w.HANDLE, c.c_void_p, c.c_size_t]
        local = c.WinDLL("elscore")
        offset = c.cast(local.MappingGetServices, c.c_void_p).value - local._handle
        snapshot = kernel.CreateToolhelp32Snapshot(0x18, original.process.pid)
        module = Module()
        module.size = c.sizeof(module)
        base = None
        try:
            ok = kernel.Module32FirstW(snapshot, c.byref(module))
            while ok:
                if module.name.lower() == "elscore.dll":
                    base = module.base
                    break
                ok = kernel.Module32NextW(snapshot, c.byref(module))
        finally:
            kernel.CloseHandle(snapshot)
        assert base, "original loaded the real system ELS before fallback capture"
        self.address = base + offset
        self.process = kernel.OpenProcess(0x38, False, original.process.pid)
        assert self.process
        self.saved = c.create_string_buffer(6)
        assert kernel.ReadProcessMemory(self.process, self.address, self.saved, 6, None)
        self.replace(b"\xb8\x05\x40\x00\x80\xc3")  # mov eax,E_FAIL; ret (Windows x64)

    def replace(self, data):
        old = w.DWORD()
        assert self.kernel.VirtualProtectEx(self.process, self.address, 6, 0x40, c.byref(old))
        try:
            assert self.kernel.WriteProcessMemory(self.process, self.address, data, 6, None)
            assert self.kernel.FlushInstructionCache(self.process, self.address, 6)
        finally:
            discarded = w.DWORD()
            assert self.kernel.VirtualProtectEx(self.process, self.address, 6, old.value, c.byref(discarded))

    def close(self):
        self.replace(self.saved)
        self.kernel.CloseHandle(self.process)


def capture(original, path):
    rows = []
    for command in (40213, 40214):
        for index, sample in enumerate(SAMPLES):
            data = sample.encode()
            for shape in ("forward", "reverse", "empty", "readonly", "multiple", "rectangle"):
                original.reset(
                    data, len(data) if shape == "reverse" else 0, 0 if shape in ("reverse", "empty") else len(data)
                )
                if shape == "multiple":
                    original.send(2563, 1)
                    first = len(sample[0].encode())
                    last = len(data) - len(sample[-1].encode())
                    original.send(2572, first, 0)
                    original.send(2573, last, len(data))
                elif shape == "rectangle":
                    original.send(2422, 1)
                    original.send(2590, 0)
                    original.send(2588, len(data))
                original.send(2282, 1, original.put(b"!"))
                original.send(2176)
                if shape == "readonly":
                    original.send(2171, 1)
                before = original.state()
                original.command(command)
                after = original.state()
                selections = [(original.send(2579, n), original.send(2577, n)) for n in range(after["selections"])]
                original.send(2171, 0)
                if after["undo"]:
                    original.send(2176)
                undo = original.state()
                if undo["redo"]:
                    original.send(2011)
                redo = original.state()
                rows.append(
                    dict(
                        path=path,
                        command=command,
                        sample=index,
                        shape=shape,
                        before=before,
                        after=after,
                        selections=selections,
                        undo=undo,
                        redo=redo,
                    )
                )
    return rows


def run(executable, output):
    output.mkdir(parents=True, exist_ok=True)
    host = output / "original-portable"
    host.mkdir()
    owned = host / "Notepad4.exe"
    shutil.copy2(executable, owned)
    (host / "Notepad4.ini").write_text("[Notepad4]\n[Settings]\nSaveSettings=0\n", encoding="utf-8")
    user.CreateDesktopW.argtypes = [w.LPCWSTR, w.LPCWSTR, c.c_void_p, w.DWORD, w.DWORD, c.c_void_p]
    user.CreateDesktopW.restype = w.HANDLE
    user.CloseDesktop.argtypes = [w.HANDLE]
    name = f"wxnotepad-chinese-{os.getpid()}"
    desktop = user.CreateDesktopW(name, None, None, 0, 0x1FF, None)
    assert desktop
    original = fallback = None
    try:
        original = Original(None, owned, desktop, name)
        rows = capture(original, "els")
        fallback = UnavailableEls(original)
        rows.extend(capture(original, "nls-fallback"))
        result = dict(
            revision="89b8b36e0ee2c23f73be922315f17261ccfbbe1a",
            executable_sha256=hashlib.sha256(owned.read_bytes()).hexdigest(),
            cases=rows,
        )
        (output / "original.json").write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        with (output / "chinese-reference.tsv").open("w", encoding="utf-8", newline="\n") as stream:
            stream.write(
                "# original path command sample shape before_hex; after/undo/redo states; selection endpoints\n"
            )
            for row in rows:
                fields = [row["path"], str(row["command"]), str(row["sample"]), row["shape"], row["before"]["hex"]]
                for key in ("after", "undo", "redo"):
                    fields += [str(value) for value in row[key].values()]
                fields += [str(value) for pair in row["selections"] for value in pair]
                stream.write("\t".join(fields) + "\n")
        print(f"Captured {len(rows)} independent original Chinese ELS/NLS scenes", flush=True)
    finally:
        if fallback:
            fallback.close()
        if original:
            original.close()
        user.CloseDesktop(desktop)


if __name__ == "__main__":
    run(*map(Path, sys.argv[1:3]))
