"""Capture Korean commands from the pinned original on an owned private desktop.

The unavailable paths replace only a restored private export page in the owned
process. No physical keys or clipboard operations are used.
"""

import ctypes as c
import hashlib
import json
import os
import shutil
import sys
from ctypes import wintypes as w
from pathlib import Path

from original_host import Original, user
from transliteration_capture import capture_command_history, prepare_selection

TH32CS_SNAPMODULE = 0x00000008
TH32CS_SNAPMODULE32 = 0x00000010
PROCESS_VM_OPERATION = 0x0008
PROCESS_VM_READ = 0x0010
PROCESS_VM_WRITE = 0x0020
PAGE_EXECUTE_READWRITE = 0x40

SAMPLES = (
    "漢字 大韓民國 韓國 한글 ABC 😀\r\n",
    "年初 年末 昨年 來年 立式 獨立 女子 女學生 少女 美女 不正 不得已 不便 不可能",
    "가각간갇갈감갑값갓강 까꺄괜 힣 한글",
    "각 ㄱㅏㄴ ﾡￂ ᄓᅶᇃ",
    "ABC 123 😀 é é 世界 𠀀",
    "漢\x00字 한\x00글",
    "A\x00漢字 한글",
    "\x00漢字 한글",
    "漢字\r\n한글\r\n",
    "漢",
    "힣",
)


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


class UnavailableApi:
    def __init__(self, original, library, function):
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
        local = c.WinDLL(library)
        offset = c.cast(getattr(local, function), c.c_void_p).value - local._handle
        snapshot = kernel.CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, original.process.pid)
        module = Module()
        module.size = c.sizeof(module)
        base = None
        try:
            ok = kernel.Module32FirstW(snapshot, c.byref(module))
            while ok:
                if module.name.lower() == library.lower() + ".dll":
                    base = module.base
                    break
                ok = kernel.Module32NextW(snapshot, c.byref(module))
        finally:
            kernel.CloseHandle(snapshot)
        assert base, f"original loaded {library} before unavailable capture"
        self.address = base + offset
        self.process = kernel.OpenProcess(
            PROCESS_VM_OPERATION | PROCESS_VM_READ | PROCESS_VM_WRITE, False, original.process.pid
        )
        assert self.process
        self.saved = c.create_string_buffer(6)
        assert kernel.ReadProcessMemory(self.process, self.address, self.saved, 6, None)
        self.replace(b"\xb8\x05\x40\x00\x80\xc3")  # mov eax,E_FAIL; ret (Windows x64)

    def replace(self, data):
        old = w.DWORD()
        assert self.kernel.VirtualProtectEx(self.process, self.address, 6, PAGE_EXECUTE_READWRITE, c.byref(old))
        try:
            assert self.kernel.WriteProcessMemory(self.process, self.address, data, 6, None)
            assert self.kernel.FlushInstructionCache(self.process, self.address, 6)
        finally:
            discarded = w.DWORD()
            assert self.kernel.VirtualProtectEx(self.process, self.address, 6, old.value, c.byref(discarded))

    def close(self):
        self.replace(self.saved)
        self.kernel.CloseHandle(self.process)


def capture(original, capability, commands):
    rows = []
    for command in commands:
        for index, sample in enumerate(SAMPLES):
            for shape in ("forward", "reverse", "empty", "readonly", "multiple", "rectangle"):
                prepare_selection(original, sample, shape)
                before = original.state()
                rows.append(
                    dict(
                        path=capability,
                        command=command,
                        sample=index,
                        shape=shape,
                        before=before,
                        **capture_command_history(original, command),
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
    name = f"wxnotepad-korean-{os.getpid()}"
    desktop = user.CreateDesktopW(name, None, None, 0, 0x1FF, None)
    assert desktop
    original = unavailable = None
    try:
        original = Original(None, owned, desktop, name)
        rows = capture(original, "available", (40221, 40222))
        unavailable = UnavailableApi(original, "elscore", "MappingGetServices")
        rows.extend(capture(original, "unavailable", (40221,)))
        unavailable.close()
        unavailable = UnavailableApi(original, "combase", "CoCreateInstance")
        rows.extend(capture(original, "unavailable", (40222,)))
        unavailable.close()
        unavailable = None
        result = dict(
            revision="89b8b36e0ee2c23f73be922315f17261ccfbbe1a",
            executable_sha256=hashlib.sha256(owned.read_bytes()).hexdigest(),
            samples=SAMPLES,
            cases=rows,
        )
        (output / "original.json").write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        with (output / "hangul-reference.tsv").open("w", encoding="utf-8", newline="\n") as stream:
            stream.write("# original path command sample shape before_hex; after/undo/redo states; endpoints\n")
            for row in rows:
                fields = [row["path"], str(row["command"]), str(row["sample"]), row["shape"], row["before"]["hex"]]
                for key in ("after", "undo", "redo"):
                    fields += [str(value) for value in row[key].values()]
                fields += [str(value) for pair in row["selections"] for value in pair]
                stream.write("\t".join(fields) + "\n")
        print(f"Captured {len(rows)} independent original Korean service scenes", flush=True)
    finally:
        if unavailable:
            unavailable.close()
        if original:
            original.close()
        user.CloseDesktop(desktop)


if __name__ == "__main__":
    run(*map(Path, sys.argv[1:3]))
