"""Keep search feedback fixtures' private pointer clear of application toolbar help."""

import os
import subprocess
import sys

if os.environ.get("GDK_BACKEND") in ("wayland", "x11"):
    if (
        os.environ.get("DISPLAY") in (None, ":0", ":0.0")
        or not os.environ.get("XAUTHORITY")
        or not os.environ.get("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS")
    ):
        raise RuntimeError("Navigation pointer preparation requires the private test display")
    subprocess.run(["xdotool", "mousemove", "--sync", "0", "0"], check=True, timeout=2)

os.execv(sys.argv[1], sys.argv[1:])
