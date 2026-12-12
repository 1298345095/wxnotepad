"""Discover and clean up processes belonging to one disposable application package."""

import ctypes
import sys
from itertools import chain
from pathlib import Path

from support.observed_app import Child

PROCESS_QUERY_LIMITED_INFORMATION = 0x1000


def package_pids(executable):
    """Find only native processes running this exact disposable package."""
    pids = set()
    if sys.platform != "win32":
        for entry in Path("/proc").iterdir():
            if not entry.name.isdigit():
                continue
            try:
                if (entry / "exe").resolve(strict=True) == executable:
                    pids.add(int(entry.name))
            except FileNotFoundError, PermissionError, ProcessLookupError:
                # A process can exit between listing its PID and resolving /proc/<pid>/exe.
                pass
    else:
        from ctypes import wintypes

        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
        kernel.OpenProcess.restype = wintypes.HANDLE
        kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        kernel.QueryFullProcessImageNameW.argtypes = [
            wintypes.HANDLE,
            wintypes.DWORD,
            wintypes.LPWSTR,
            ctypes.POINTER(wintypes.DWORD),
        ]

        user = ctypes.WinDLL("user32", use_last_error=True)
        callback = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
        user.EnumWindows.argtypes = [callback, wintypes.LPARAM]
        user.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]

        @callback
        def visit(window, unused):
            pid = wintypes.DWORD()
            user.GetWindowThreadProcessId(window, ctypes.byref(pid))
            handle = kernel.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid.value)
            if handle:
                try:
                    path = ctypes.create_unicode_buffer(32768)
                    size = wintypes.DWORD(len(path))
                    if (
                        kernel.QueryFullProcessImageNameW(handle, 0, path, ctypes.byref(size))
                        and Path(path.value) == executable
                    ):
                        pids.add(pid.value)
                finally:
                    kernel.CloseHandle(handle)
            return True

        user.EnumWindows(visit, 0)
    return pids


def stop_scene(executable, previous_pids, peers, failure, cleanup_note, *, processes=()):
    cleanup_errors = []
    for peer in peers:
        if peer:
            try:
                peer.stop()
            except Exception as error:
                cleanup_errors.append(error)
    # A child can be alive before wait_child returns its attached observer.
    try:
        pending_pids = package_pids(executable) - previous_pids
    except Exception as error:
        cleanup_errors.append(error)
        pending_pids = set()
    # A dispatcher or a child without a visible window might never be enumerated.
    known = {process.pid: process for process in processes if process is not None}
    for pid in chain(pending_pids.difference(known), known):
        try:
            process = known.get(pid) or Child(pid)
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=5)
        except Exception as error:
            cleanup_errors.append(error)
    if cleanup_errors:
        error = failure if failure is not None else cleanup_errors.pop(0)
        for cleanup_error in cleanup_errors:
            error.add_note(f"{cleanup_note}: {cleanup_error!r}")
        if failure is None:
            raise error
