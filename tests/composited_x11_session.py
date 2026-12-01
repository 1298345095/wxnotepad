"""Run only transparency cases with a real compositor in the owned X11 session."""

import ctypes
import ctypes.util
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def main():
    if sys.platform != "linux" or os.environ.get("GDK_BACKEND") != "x11":
        return subprocess.call(sys.argv[1:])
    if os.environ.get("DISPLAY") in (None, ":0", ":0.0") or not os.environ.get("XAUTHORITY"):
        raise RuntimeError("Transparency tests require the existing private Xvfb session")
    executable = os.environ.get("WXNOTEPAD_PICOM") or shutil.which("picom")
    if not executable:
        raise RuntimeError("Whole-window X11 transparency tests require the test-only picom package")
    x11 = ctypes.CDLL(ctypes.util.find_library("X11"))
    x11.XOpenDisplay.argtypes = [ctypes.c_char_p]
    x11.XOpenDisplay.restype = ctypes.c_void_p
    x11.XDefaultScreen.argtypes = [ctypes.c_void_p]
    x11.XInternAtom.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int]
    x11.XInternAtom.restype = ctypes.c_ulong
    x11.XGetSelectionOwner.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
    x11.XGetSelectionOwner.restype = ctypes.c_ulong
    x11.XCloseDisplay.argtypes = [ctypes.c_void_p]
    display = x11.XOpenDisplay(None)
    if not display:
        raise RuntimeError("Owned X11 display is reachable")
    selection = x11.XInternAtom(display, f"_NET_WM_CM_S{x11.XDefaultScreen(display)}".encode(), False)
    if x11.XGetSelectionOwner(display, selection):
        raise RuntimeError("Transparency test must own its compositor")
    with tempfile.TemporaryDirectory(prefix="wxnotepad-picom-") as directory:
        config = Path(directory) / "picom.conf"
        config.write_text('backend = "xrender"; shadow = false; fading = false; vsync = false;\n', encoding="utf-8")
        with (Path(directory) / "picom.log").open("w+", encoding="utf-8") as log:
            compositor = subprocess.Popen([executable, "--config", str(config)], stdout=log, stderr=subprocess.STDOUT)
            try:
                deadline = time.monotonic() + 3
                while time.monotonic() < deadline:
                    if compositor.poll() is None and x11.XGetSelectionOwner(display, selection):
                        return subprocess.call(sys.argv[1:])
                    if compositor.poll() is not None:
                        break
                    time.sleep(0.01)
                raise RuntimeError("Owned picom must acquire the native X11 compositor selection within 3 seconds")
            finally:
                if compositor.poll() is None:
                    compositor.terminate()
                    try:
                        compositor.wait(timeout=3)
                    except subprocess.TimeoutExpired:
                        compositor.kill()
                        compositor.wait(timeout=3)
                x11.XCloseDisplay(display)
                log.seek(0)
                print(log.read(), end="")


if __name__ == "__main__":
    sys.exit(main())
