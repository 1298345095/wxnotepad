"""Shared Win32 transport used by independent native observations."""

import ctypes as c
from ctypes import wintypes as w

CF_UNICODETEXT = 13


def read_unicode_clipboard(user, kernel, owner=None):
    """Read the current native text offer, releasing both acquired resources."""
    user.OpenClipboard.argtypes = [w.HWND]
    user.GetClipboardData.argtypes = [w.UINT]
    user.GetClipboardData.restype = w.HANDLE
    kernel.GlobalLock.argtypes = [w.HANDLE]
    kernel.GlobalLock.restype = w.LPVOID
    kernel.GlobalUnlock.argtypes = [w.HANDLE]
    assert user.OpenClipboard(owner)
    try:
        memory = user.GetClipboardData(CF_UNICODETEXT)
        assert memory
        pointer = kernel.GlobalLock(memory)
        assert pointer
        try:
            return c.wstring_at(pointer)
        finally:
            kernel.GlobalUnlock(memory)
    finally:
        user.CloseClipboard()
